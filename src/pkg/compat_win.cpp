#if defined(_WIN32)
#include "compat.hpp"
#undef open
#undef lstat
#undef fdopendir
#undef closedir
#undef fstatat
#undef flock

#include <cerrno>
#include <cstdarg>
#include <mutex>
#include <string>
#include <unordered_map>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>

namespace {
std::mutex pathsMutex;
std::unordered_map<int, std::wstring> directoryPaths;
std::unordered_map<DIR*, int> directoryFds;

std::wstring widen(const char* path) {
    if (!path) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (size <= 0) return {};
    std::wstring out(size_t(size - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path, -1, out.data(), size);
    return out;
}

bool reparse(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

void remember(int fd, std::wstring path) {
    std::lock_guard lock(pathsMutex);
    directoryPaths[fd] = std::move(path);
}

std::wstring remembered(int fd) {
    std::lock_guard lock(pathsMutex);
    auto found = directoryPaths.find(fd);
    return found == directoryPaths.end() ? std::wstring{} : found->second;
}

void forget(int fd) {
    std::lock_guard lock(pathsMutex);
    directoryPaths.erase(fd);
}
} // namespace

extern "C" int rook_lstat(const char* path, struct stat* st) {
    auto wide = widen(path);
    if (wide.empty() || !st) {
        errno = EINVAL;
        return -1;
    }
    if (reparse(wide)) {
        if (_wstat(wide.c_str(), reinterpret_cast<struct _stat*>(st)) != 0) {
            // Keep a symlink result even when the target is missing.
            st->st_mode = S_IFLNK;
            st->st_size = 0;
            return 0;
        }
        st->st_mode = (st->st_mode & ~S_IFMT) | S_IFLNK;
        return 0;
    }
    return _wstat(wide.c_str(), reinterpret_cast<struct _stat*>(st));
}

extern "C" int rook_open(const char* path, int flags, ...) {
    int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    auto wide = widen(path);
    if (wide.empty()) {
        errno = EINVAL;
        return -1;
    }
    DWORD attributes = GetFileAttributesW(wide.c_str());
    bool exists = attributes != INVALID_FILE_ATTRIBUTES;
    if ((flags & O_NOFOLLOW) && exists && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        errno = ELOOP;
        return -1;
    }
    if (exists && (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        if (!(flags & O_DIRECTORY) && (flags & (O_WRONLY | O_RDWR))) {
            errno = EISDIR;
            return -1;
        }
        HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            errno = EACCES;
            return -1;
        }
        int fd = _open_osfhandle(intptr_t(handle), _O_RDONLY);
        if (fd < 0) {
            CloseHandle(handle);
            return -1;
        }
        remember(fd, wide);
        return fd;
    }
    if (flags & O_DIRECTORY) {
        errno = exists ? ENOTDIR : ENOENT;
        return -1;
    }
    int crt = (flags & ~(O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) | _O_BINARY;
    return _wopen(wide.c_str(), crt, mode);
}

extern "C" DIR* rook_fdopendir(int fd) {
    auto path = remembered(fd);
    if (path.empty()) {
        errno = EBADF;
        return nullptr;
    }
    std::string narrow(path.begin(), path.end());
    DIR* dir = opendir(narrow.c_str());
    if (!dir) return nullptr;
    std::lock_guard lock(pathsMutex);
    directoryFds[dir] = fd;
    return dir;
}

extern "C" int rook_closedir(DIR* dir) {
    int fd = -1;
    {
        std::lock_guard lock(pathsMutex);
        auto found = directoryFds.find(dir);
        if (found != directoryFds.end()) {
            fd = found->second;
            directoryFds.erase(found);
        }
    }
    int result = closedir(dir);
    if (fd >= 0) {
        forget(fd);
        _close(fd);
    }
    return result;
}

extern "C" int rook_fstatat(int dirfd, const char* name, struct stat* st, int flags) {
    (void)flags;
    auto dir = remembered(dirfd);
    if (dir.empty() || !name) {
        errno = EBADF;
        return -1;
    }
    std::wstring child = dir;
    if (!child.empty() && child.back() != L'\\' && child.back() != L'/') child.push_back(L'\\');
    auto wideName = widen(name);
    child += wideName;
    int size = WideCharToMultiByte(CP_UTF8, 0, child.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string narrow(size_t(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, child.c_str(), -1, narrow.data(), size, nullptr, nullptr);
    if (!narrow.empty() && narrow.back() == '\0') narrow.pop_back();
    return rook_lstat(narrow.c_str(), st);
}

extern "C" int rook_link(const char* source, const char* linkPath) {
    auto from = widen(source);
    auto to = widen(linkPath);
    if (from.empty() || to.empty()) {
        errno = EINVAL;
        return -1;
    }
    if (!CreateHardLinkW(to.c_str(), from.c_str(), nullptr)) {
        errno = EEXIST;
        return -1;
    }
    return 0;
}

extern "C" int rook_rename(const char* source, const char* destination) {
    auto from = widen(source);
    auto to = widen(destination);
    if (from.empty() || to.empty()) {
        errno = EINVAL;
        return -1;
    }
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        errno = GetLastError() == ERROR_ALREADY_EXISTS ? EEXIST : EACCES;
        return -1;
    }
    return 0;
}

extern "C" int rook_flock(int fd, int operation) {
    HANDLE handle = HANDLE(_get_osfhandle(fd));
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    OVERLAPPED overlapped{};
    if (operation == LOCK_UN) {
        if (!UnlockFileEx(handle, 0, MAXDWORD, MAXDWORD, &overlapped)) {
            errno = EACCES;
            return -1;
        }
        return 0;
    }
    if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &overlapped)) {
        errno = EACCES;
        return -1;
    }
    return 0;
}
#endif
