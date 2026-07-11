#include "Cache.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <poll.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <sys/stat.h>
#include <system_error>
#include "compat.hpp"
#include "links.hpp"
#include <vector>

namespace rook::pkg {

namespace fs = std::filesystem;

namespace {

constexpr int kGitTimeoutMs = 60000;
constexpr std::size_t kMaxGitOutputBytes = 8ULL * 1024ULL * 1024ULL; // 8 MiB

std::string toLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool equalsCaseInsensitive(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) return false;
    }
    return true;
}

bool hasControlChars(std::string_view s) noexcept {
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}

std::string trimWhitespace(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' ||
                          s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' ||
                          s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return std::string(s);
}

std::string firstErrorLine(std::string_view stderrText) {
    std::string trimmed = trimWhitespace(stderrText);
    if (trimmed.empty()) return "git command failed";
    auto nl = trimmed.find('\n');
    if (nl != std::string::npos) trimmed.resize(nl);
    if (!trimmed.empty() && trimmed.back() == '\r') trimmed.pop_back();
    if (trimmed.size() > 240) trimmed.resize(240);
    return trimmed;
}

struct GitResult {
    int exitCode = -1;
    std::string stdoutBytes;
    std::string stderrBytes;
};

struct PipeFd {
    int fd = -1;
    ~PipeFd() { close(); }
    void close() noexcept {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

#if !defined(_WIN32)
// Keep Git's write side blocking even while the parent drains both streams.
int gitPipe(int (&fds)[2]) {
#ifdef __linux__
    if (::pipe2(fds, O_CLOEXEC) != 0) return -1;
#else
    if (::pipe(fds) != 0) return -1;
#endif
    if (::fcntl(fds[0], F_SETFD, FD_CLOEXEC) == 0 &&
        ::fcntl(fds[1], F_SETFD, FD_CLOEXEC) == 0 &&
        ::fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0)
        return 0;
    const int error = errno;
    ::close(fds[0]);
    ::close(fds[1]);
    errno = error;
    return -1;
}

GitResult runGitProcess(const std::vector<std::string>& gitArgs, bool allowFileProtocol,
                        const std::vector<std::pair<std::string, std::string>>& extraEnv = {}) {
    std::vector<std::string> fullArgs;
    fullArgs.reserve(gitArgs.size() + 14);
    fullArgs.emplace_back("git");
    fullArgs.emplace_back("-c");
#if defined(_WIN32)
    fullArgs.emplace_back("core.hooksPath=NUL");
#else
    fullArgs.emplace_back("core.hooksPath=/dev/null");
#endif
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("core.symlinks=false");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("submodule.recurse=false");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back(allowFileProtocol ? "protocol.file.allow=always"
                                            : "protocol.file.allow=never");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("protocol.ext.allow=never");
    for (const auto& arg : gitArgs) {
        fullArgs.push_back(arg);
    }

    int outPipeRaw[2] = {-1, -1};
    int errPipeRaw[2] = {-1, -1};
    if (gitPipe(outPipeRaw) != 0) {
        throw PkgError(ErrorCode::RPKG012, "Failed to create stdout pipe for git subprocess",
                       {{"reason", std::strerror(errno)}});
    }
    PipeFd outRead{outPipeRaw[0]};
    PipeFd outWrite{outPipeRaw[1]};

    if (gitPipe(errPipeRaw) != 0) {
        throw PkgError(ErrorCode::RPKG012, "Failed to create stderr pipe for git subprocess",
                       {{"reason", std::strerror(errno)}});
    }
    PipeFd errRead{errPipeRaw[0]};
    PipeFd errWrite{errPipeRaw[1]};

    std::vector<char*> argv;
    argv.reserve(fullArgs.size() + 1);
    for (auto& s : fullArgs) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    pid_t pid = ::fork();
    if (pid < 0) {
        throw PkgError(ErrorCode::RPKG012, "Failed to fork git subprocess",
                       {{"reason", std::strerror(errno)}});
    }

    if (pid == 0) {
        // Child process: isolate stdin, stdout, stderr, and git environment
        int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0) {
            (void)::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }
        if (::dup2(outWrite.fd, STDOUT_FILENO) < 0 || ::dup2(errWrite.fd, STDERR_FILENO) < 0) {
            _exit(127);
        }

        ::setenv("GIT_TERMINAL_PROMPT", "0", 1);
        ::setenv("GIT_ASKPASS", "/bin/false", 1);
        ::setenv("SSH_ASKPASS", "/bin/false", 1);
        ::setenv("GIT_CONFIG_NOSYSTEM", "1", 1);
        ::setenv("GIT_ATTR_NOSYSTEM", "1", 1);
        ::setenv("GIT_CONFIG_GLOBAL", "/dev/null", 1);
        ::setenv("LC_ALL", "C", 1);
        for (const auto& [k, v] : extraEnv) {
            ::setenv(k.c_str(), v.c_str(), 1);
        }

        ::execvp("git", argv.data());
        _exit(127);
    }

    outWrite.close();
    errWrite.close();

    GitResult result;
    const auto start = std::chrono::steady_clock::now();

    auto killAndReap = [&]() noexcept {
        (void)::kill(pid, SIGKILL);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    };

    char buf[16384];
    while (outRead.fd >= 0 || errRead.fd >= 0) {
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
        if (elapsedMs >= kGitTimeoutMs) {
            killAndReap();
            throw PkgError(ErrorCode::RPKG011, "Git operation timed out",
                           {{"timeout_ms", std::to_string(kGitTimeoutMs)}});
        }
        int remainingMs = static_cast<int>(kGitTimeoutMs - elapsedMs);

        pollfd pfds[2]{};
        nfds_t nfds = 0;
        int outIdx = -1;
        int errIdx = -1;
        if (outRead.fd >= 0) {
            outIdx = static_cast<int>(nfds);
            pfds[nfds++] = pollfd{outRead.fd, POLLIN | POLLHUP, 0};
        }
        if (errRead.fd >= 0) {
            errIdx = static_cast<int>(nfds);
            pfds[nfds++] = pollfd{errRead.fd, POLLIN | POLLHUP, 0};
        }

        int rc = ::poll(pfds, nfds, remainingMs);
        if (rc < 0) {
            if (errno == EINTR) continue;
            killAndReap();
            throw PkgError(ErrorCode::RPKG012, "poll() failed while waiting for git subprocess",
                           {{"reason", std::strerror(errno)}});
        }
        if (rc == 0) {
            killAndReap();
            throw PkgError(ErrorCode::RPKG011, "Git operation timed out",
                           {{"timeout_ms", std::to_string(kGitTimeoutMs)}});
        }

        auto drainFd = [&](PipeFd& pfd, std::string& target, const char* streamName) {
            for (;;) {
                ssize_t n = ::read(pfd.fd, buf, sizeof(buf));
                if (n > 0) {
                    if (target.size() + static_cast<std::size_t>(n) > kMaxGitOutputBytes) {
                        killAndReap();
                        throw PkgError(ErrorCode::RPKG011, "Git subprocess output exceeded 8 MiB limit",
                                       {{"stream", streamName}});
                    }
                    target.append(buf, static_cast<std::size_t>(n));
                } else if (n == 0) {
                    pfd.close();
                    break;
                } else {
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    pfd.close();
                    break;
                }
            }
        };

        if (outIdx >= 0 && (pfds[outIdx].revents & (POLLIN | POLLHUP | POLLERR))) {
            drainFd(outRead, result.stdoutBytes, "stdout");
        }
        if (errIdx >= 0 && (pfds[errIdx].revents & (POLLIN | POLLHUP | POLLERR))) {
            drainFd(errRead, result.stderrBytes, "stderr");
        }
    }

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        throw PkgError(ErrorCode::RPKG012, "waitpid() failed for git subprocess",
                       {{"reason", std::strerror(errno)}});
    }

    if (WIFEXITED(status)) {
        result.exitCode = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.exitCode = 128 + WTERMSIG(status);
    } else {
        result.exitCode = 128;
    }
    return result;
}
#else
std::wstring wideArg(const std::string& text) {
    if (text.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(size_t(size ? size - 1 : 0), L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}
std::wstring quoteArg(const std::wstring& argument) {
    // MSYS2 Git expands unquoted globs and braces, which turns SHA^{commit} into SHA^commit.
    if (!argument.empty() && argument.find_first_of(L" \t\"'*?[](){}~") == std::wstring::npos)
        return argument;
    std::wstring out = L"\"";
    for (size_t i = 0; i < argument.size(); ++i) {
        size_t slashes = 0;
        while (i < argument.size() && argument[i] == L'\\') {
            ++slashes;
            ++i;
        }
        if (i == argument.size()) {
            out.append(slashes * 2, L'\\');
            break;
        }
        if (argument[i] == L'"') {
            out.append(slashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(slashes, L'\\');
            out.push_back(argument[i]);
        }
    }
    out.push_back(L'"');
    return out;
}
void drainHandle(HANDLE pipe, std::string& target, const char* streamName, HANDLE process) {
    char buf[16384];
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) return;
        if (!available) return;
        DWORD count = 0;
        DWORD want = available < sizeof buf ? available : DWORD(sizeof buf);
        if (!ReadFile(pipe, buf, want, &count, nullptr) || !count) return;
        if (target.size() + count > kMaxGitOutputBytes) {
            TerminateProcess(process, 1);
            throw PkgError(ErrorCode::RPKG011, "Git subprocess output exceeded 8 MiB limit",
                           {{"stream", streamName}});
        }
        target.append(buf, count);
    }
}
GitResult runGitProcess(const std::vector<std::string>& gitArgs, bool allowFileProtocol,
                        const std::vector<std::pair<std::string, std::string>>& extraEnv = {}) {
    std::vector<std::string> fullArgs;
    fullArgs.reserve(gitArgs.size() + 14);
    fullArgs.emplace_back("git");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("core.hooksPath=NUL");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("core.symlinks=false");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("submodule.recurse=false");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back(allowFileProtocol ? "protocol.file.allow=always"
                                            : "protocol.file.allow=never");
    fullArgs.emplace_back("-c");
    fullArgs.emplace_back("protocol.ext.allow=never");
    for (const auto& arg : gitArgs) fullArgs.push_back(arg);

    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &inherit, 0) || !CreatePipe(&errRead, &errWrite, &inherit, 0))
        throw PkgError(ErrorCode::RPKG012, "Failed to create pipes for git subprocess", {});
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring line;
    for (size_t i = 0; i < fullArgs.size(); ++i) {
        if (i) line.push_back(L' ');
        line += quoteArg(wideArg(fullArgs[i]));
    }
    std::vector<wchar_t> mutableLine(line.begin(), line.end());
    mutableLine.push_back(L'\0');

    SetEnvironmentVariableA("GIT_TERMINAL_PROMPT", "0");
    SetEnvironmentVariableA("GIT_CONFIG_NOSYSTEM", "1");
    SetEnvironmentVariableA("GIT_CONFIG_GLOBAL", "NUL");
    SetEnvironmentVariableA("LC_ALL", "C");
    for (const auto& [key, value] : extraEnv) SetEnvironmentVariableA(key.c_str(), value.c_str());

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = outWrite;
    startup.hStdError = errWrite;
    PROCESS_INFORMATION info{};
    BOOL created = CreateProcessW(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, 0, nullptr,
                                  nullptr, &startup, &info);
    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (!created) {
        CloseHandle(outRead);
        CloseHandle(errRead);
        throw PkgError(ErrorCode::RPKG012, "Failed to start git subprocess", {});
    }
    CloseHandle(info.hThread);

    GitResult result;
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        drainHandle(outRead, result.stdoutBytes, "stdout", info.hProcess);
        drainHandle(errRead, result.stderrBytes, "stderr", info.hProcess);
        DWORD waited = WaitForSingleObject(info.hProcess, 10);
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - start)
                           .count();
        if (elapsed >= kGitTimeoutMs) {
            TerminateProcess(info.hProcess, 1);
            WaitForSingleObject(info.hProcess, INFINITE);
            CloseHandle(info.hProcess);
            CloseHandle(outRead);
            CloseHandle(errRead);
            throw PkgError(ErrorCode::RPKG011, "Git operation timed out",
                           {{"timeout_ms", std::to_string(kGitTimeoutMs)}});
        }
        if (waited == WAIT_OBJECT_0) {
            drainHandle(outRead, result.stdoutBytes, "stdout", info.hProcess);
            drainHandle(errRead, result.stderrBytes, "stderr", info.hProcess);
            break;
        }
    }
    DWORD status = 1;
    GetExitCodeProcess(info.hProcess, &status);
    CloseHandle(info.hProcess);
    CloseHandle(outRead);
    CloseHandle(errRead);
    result.exitCode = int(status);
    return result;
}
#endif

void removeTreeForcibly(const fs::path& target) noexcept {
    std::error_code ec;
    if (isLink(target)) {
        fs::remove(target, ec);
        return;
    }
    if (!fs::exists(target, ec)) return;
    // Ensure owner write permissions on directories before removal
    if (fs::is_directory(target, ec)) {
        fs::permissions(target, fs::perms::owner_all, fs::perm_options::add, ec);
        for (fs::recursive_directory_iterator it(target, fs::directory_options::none, ec), end;
             !ec && it != end; it.increment(ec)) {
#if defined(_WIN32)
            // Windows refuses to delete read-only files, such as Git objects.
            if (isLink(it->path())) {
                it.disable_recursion_pending();
                continue;
            }
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
#else
            if (it->is_directory(ec) && !it->is_symlink(ec)) {
                fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
            }
#endif
        }
    }
    fs::remove_all(target, ec);
}

void writeReceiptFileSync(const fs::path& path, std::string_view content) {
    int fd = ::open(path.string().c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        throw PkgError(ErrorCode::RPKG012, "Cannot write package cache integrity receipt",
                       {{"path", path.string()}, {"reason", std::strerror(errno)}});
    }
    const char* ptr = content.data();
    std::size_t rem = content.size();
    while (rem > 0) {
        ssize_t n = ::write(fd, ptr, rem);
        if (n < 0) {
            if (errno == EINTR) continue;
            int err = errno;
            ::close(fd);
            throw PkgError(ErrorCode::RPKG012, "Failed writing package cache integrity receipt",
                           {{"path", path.string()}, {"reason", std::strerror(err)}});
        }
        ptr += n;
        rem -= static_cast<std::size_t>(n);
    }
    (void)::fsync(fd);
    ::close(fd);
}

std::optional<std::string> readReceiptFile(const fs::path& path) {
    struct stat st {};
    if (::lstat(path.string().c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return std::nullopt;
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::string line;
    std::getline(in, line);
    return trimWhitespace(line);
}

bool hasCommitInBareRepo(const fs::path& bareDir, std::string_view sha40) {
    std::error_code ec;
    if (!fs::is_directory(bareDir, ec)) return false;
    auto res = runGitProcess(
        {"--git-dir=" + bareDir.string(), "cat-file", "-e", std::string(sha40) + "^{commit}"},
        false);
    return res.exitCode == 0;
}

void ensureBareRepoInitialized(const fs::path& bareDir) {
    std::error_code ec;
    if (fs::is_directory(bareDir / "objects", ec) && fs::is_regular_file(bareDir / "HEAD", ec)) {
        return;
    }
    fs::create_directories(bareDir, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG012, "Cannot create bare Git cache directory",
                       {{"path", bareDir.string()}, {"reason", ec.message()}});
    }
    auto res = runGitProcess({"init", "--bare", "--quiet", "--", bareDir.string()}, false);
    if (res.exitCode != 0) {
        throw PkgError(ErrorCode::RPKG012, "Failed to initialize bare Git cache repository",
                       {{"path", bareDir.string()}, {"reason", firstErrorLine(res.stderrBytes)}});
    }
}

void validateTreePath(std::string_view relPath, std::string_view ownerRepo,
                      std::string_view sha40) {
    if (relPath.empty() || relPath.front() == '/' || relPath.back() == '/' ||
        relPath.find('\\') != std::string_view::npos || hasControlChars(relPath)) {
        throw PkgError(ErrorCode::RPKG003, "Package contains invalid or unsafe file path",
                       {{"repository", std::string(ownerRepo)},
                        {"commit", std::string(sha40)},
                        {"path", std::string(relPath)}});
    }
    std::size_t depth = 0;
    std::size_t pos = 0;
    while (pos <= relPath.size()) {
        auto slash = relPath.find('/', pos);
        std::string_view comp =
            (slash == std::string_view::npos) ? relPath.substr(pos) : relPath.substr(pos, slash - pos);
        if (comp.empty() || comp == "." || comp == "..") {
            throw PkgError(ErrorCode::RPKG003, "Package contains path traversal entry",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)}});
        }
        if (equalsCaseInsensitive(comp, ".git")) {
            throw PkgError(ErrorCode::RPKG003, "Package contains forbidden .git path entry",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)}});
        }
        if (slash == std::string_view::npos) break;
        ++depth;
        if (depth > kMaxDirectoryDepth) {
            throw PkgError(ErrorCode::RPKG011, "Package directory tree exceeds maximum depth limit",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)}});
        }
        pos = slash + 1;
    }
}

std::size_t inspectCommitTreePreExtract(const fs::path& bareDir, std::string_view ownerRepo,
                                        std::string_view sha40) {
    auto res = runGitProcess(
        {"--git-dir=" + bareDir.string(), "ls-tree", "-r", "-l", "-z", std::string(sha40), "--"},
        false);
    if (res.exitCode != 0) {
        throw PkgError(ErrorCode::RPKG006, "Failed to inspect Git commit tree",
                       {{"repository", std::string(ownerRepo)},
                        {"commit", std::string(sha40)},
                        {"reason", firstErrorLine(res.stderrBytes)}});
    }

    std::size_t fileCount = 0;
    std::uintmax_t totalBytes = 0;
    std::string_view out(res.stdoutBytes);
    std::size_t pos = 0;
    while (pos < out.size()) {
        auto nul = out.find('\0', pos);
        if (nul == std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG009, "Malformed git ls-tree output",
                           {{"repository", std::string(ownerRepo)}, {"commit", std::string(sha40)}});
        }
        std::string_view rec = out.substr(pos, nul - pos);
        pos = nul + 1;
        if (rec.empty()) continue;

        auto tab = rec.find('\t');
        if (tab == std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG009, "Malformed git ls-tree entry",
                           {{"repository", std::string(ownerRepo)}, {"commit", std::string(sha40)}});
        }
        std::string_view meta = rec.substr(0, tab);
        std::string_view relPath = rec.substr(tab + 1);

        // meta format: "<mode> <type> <object> <size_padded>"
        auto sp1 = meta.find(' ');
        if (sp1 == std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG009, "Malformed git ls-tree metadata",
                           {{"repository", std::string(ownerRepo)}, {"commit", std::string(sha40)}});
        }
        std::string_view mode = meta.substr(0, sp1);
        std::string_view rest1 = meta.substr(sp1 + 1);
        auto sp2 = rest1.find(' ');
        if (sp2 == std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG009, "Malformed git ls-tree object type",
                           {{"repository", std::string(ownerRepo)}, {"commit", std::string(sha40)}});
        }
        std::string_view objType = rest1.substr(0, sp2);
        std::string_view rest2 = rest1.substr(sp2 + 1);
        auto sp3 = rest2.find(' ');
        if (sp3 == std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG009, "Malformed git ls-tree object size",
                           {{"repository", std::string(ownerRepo)}, {"commit", std::string(sha40)}});
        }
        std::string_view sizeStr = rest2.substr(sp3 + 1);
        while (!sizeStr.empty() && sizeStr.front() == ' ') sizeStr.remove_prefix(1);

        if (mode == "120000" || objType == "symlink") {
            throw PkgError(ErrorCode::RPKG003, "Package contains forbidden symbolic link",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)},
                            {"reason", "git symlinks (mode 120000) are rejected"}});
        }
        if (mode == "160000" || objType == "commit") {
            throw PkgError(ErrorCode::RPKG003, "Package contains forbidden Git submodule",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)},
                            {"reason", "git submodules/gitlinks (mode 160000) are rejected"}});
        }
        if ((mode != "100644" && mode != "100755") || objType != "blob") {
            throw PkgError(ErrorCode::RPKG003, "Package contains unsupported Git tree entry mode",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)},
                            {"mode", std::string(mode)}});
        }

        validateTreePath(relPath, ownerRepo, sha40);

        ++fileCount;
        if (fileCount > kMaxPackageFiles) {
            throw PkgError(ErrorCode::RPKG011, "Package exceeds maximum file count limit (2048)",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"limit", std::to_string(kMaxPackageFiles)}});
        }

        std::uintmax_t blobSize = 0;
        auto [ptr, ec] = std::from_chars(sizeStr.data(), sizeStr.data() + sizeStr.size(), blobSize);
        if (ec != std::errc{} || ptr != sizeStr.data() + sizeStr.size()) {
            throw PkgError(ErrorCode::RPKG009, "Invalid blob size in git ls-tree",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)}});
        }
        if (blobSize > kMaxPackageFileBytes) {
            throw PkgError(ErrorCode::RPKG011, "Package file exceeds 16 MiB size limit",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"path", std::string(relPath)},
                            {"size", std::to_string(blobSize)}});
        }
        if (totalBytes + blobSize > kMaxPackageTotalBytes) {
            throw PkgError(ErrorCode::RPKG011, "Package exceeds 64 MiB total size limit",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", std::string(sha40)},
                            {"total_limit", std::to_string(kMaxPackageTotalBytes)}});
        }
        totalBytes += blobSize;
    }
    return fileCount;
}

std::optional<fs::path> findCaseInsensitiveChildDir(const fs::path& parent,
                                                    std::string_view target) {
    std::error_code ec;
    if (!fs::is_directory(parent, ec)) return std::nullopt;
    for (const auto& entry : fs::directory_iterator(parent, ec)) {
        if (ec) break;
        std::string fname = entry.path().filename().string();
        if (equalsCaseInsensitive(fname, target) && entry.is_directory(ec)) {
            return entry.path();
        }
    }
    return std::nullopt;
}

} // namespace

FileLock::FileLock(const fs::path& lockFile) {
    std::error_code ec;
    fs::create_directories(lockFile.parent_path(), ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG012, "Cannot create lockfile directory",
                       {{"path", lockFile.parent_path().string()}, {"reason", ec.message()}});
    }
    fd_ = ::open(lockFile.string().c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd_ < 0) {
        throw PkgError(ErrorCode::RPKG012, "Cannot open lockfile",
                       {{"path", lockFile.string()}, {"reason", std::strerror(errno)}});
    }
    while (::flock(fd_, LOCK_EX) != 0) {
        if (errno == EINTR) continue;
        int err = errno;
        ::close(fd_);
        fd_ = -1;
        throw PkgError(ErrorCode::RPKG012, "Cannot acquire exclusive file lock",
                       {{"path", lockFile.string()}, {"reason", std::strerror(err)}});
    }
}

FileLock::FileLock(FileLock&& other) noexcept : fd_(other.fd_) {
    other.fd_ = -1;
}

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    if (this != &other) {
        unlock();
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

FileLock::~FileLock() {
    unlock();
}

void FileLock::unlock() noexcept {
    if (fd_ >= 0) {
        (void)::flock(fd_, LOCK_UN);
        ::close(fd_);
        fd_ = -1;
    }
}

PackageCache::PackageCache(fs::path cacheRoot, fs::path bundles)
    : root_(fs::absolute(std::move(cacheRoot)).lexically_normal()), bundles_(std::move(bundles)) {}

fs::path PackageCache::bundledCommit(std::string_view canonicalId, std::string_view sha) const {
    if (bundles_.empty() || !isCommitSha40(sha)) return {};
    // Match the store's identity scheme. A known commit alone does not
    // establish that the requested Git repository published the package.
    const auto file = bundles_ / cacheKeyForId(canonicalId) / (std::string(sha) + ".bundle");
    std::error_code ec;
    return !isLink(file) && fs::is_regular_file(file, ec) ? file : fs::path{};
}

fs::path PackageCache::resolveCacheRoot() {
    if (const char* envCache = std::getenv("ROOK_PKG_CACHE"); envCache && *envCache) {
        return fs::absolute(fs::path(envCache)).lexically_normal();
    }
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) {
        return fs::absolute(fs::path(xdg) / "rook" / "pkg").lexically_normal();
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::absolute(fs::path(home) / ".cache" / "rook" / "pkg").lexically_normal();
    }
#if defined(_WIN32)
    if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
        return fs::absolute(fs::path(local) / "rook" / "pkg").lexically_normal();
    }
    return fs::temp_directory_path() / "rook-pkg-cache";
#else
    return fs::path("/tmp/rook-pkg-cache-" + std::to_string(::getuid()));
#endif
}

std::string PackageCache::cacheKeyForId(std::string_view canonicalId) {
    // Packages of one repository share its commits.
    return sha256Hex(toLowerAscii(canonicalId.substr(0, canonicalId.find('#'))));
}

std::string PackageCache::resolveRemoteUrl(std::string_view ownerRepo,
                                           bool* outAllowFileProtocol) const {
    auto slash = ownerRepo.find('/');
    if (slash == std::string_view::npos || ownerRepo.find('/', slash + 1) != std::string_view::npos) {
        throw PkgError(ErrorCode::RPKG006, "Invalid repository slug",
                       {{"repository", std::string(ownerRepo)},
                        {"reason", "expected '<Owner>/<Repo>'"}});
    }
    std::string_view owner = ownerRepo.substr(0, slash);
    std::string_view repo = ownerRepo.substr(slash + 1);
    if (repo.size() >= 4 && repo.substr(repo.size() - 4) == ".git") {
        repo.remove_suffix(4);
    }
    if (!isValidOwnerOrRepo(owner) || !isValidOwnerOrRepo(repo)) {
        throw PkgError(ErrorCode::RPKG006, "Invalid repository owner or name",
                       {{"repository", std::string(ownerRepo)}});
    }

    const char* rawBase = std::getenv("ROOK_GITHUB_BASE");
    std::string_view base = (rawBase && *rawBase) ? std::string_view(rawBase)
                                                  : std::string_view("https://github.com");

    if (base.front() == '-' || hasControlChars(base) ||
        base.find("::") != std::string_view::npos) {
        throw PkgError(ErrorCode::RPKG006, "Unsafe ROOK_GITHUB_BASE environment configuration",
                       {{"base", std::string(base)}});
    }

    if (base.starts_with("https://")) {
        while (base.size() > 8 && base.back() == '/') base.remove_suffix(1);
        if (base.size() <= 8 || base.find_first_of(" \t?#") != std::string_view::npos) {
            throw PkgError(ErrorCode::RPKG006, "Invalid HTTPS URL in ROOK_GITHUB_BASE",
                           {{"base", std::string(base)}});
        }
        if (outAllowFileProtocol) *outAllowFileProtocol = false;
        return std::string(base) + "/" + std::string(owner) + "/" + std::string(repo) + ".git";
    }

    fs::path localBase;
    if (base.starts_with("file:///")) {
        auto path = base.substr(7); // keeps leading '/'
#if defined(_WIN32)
        if (path.size() > 2 && path[2] == ':') path.remove_prefix(1);
#endif
        localBase = fs::path(path);
    } else if (base.starts_with('/') || fs::path(base).is_absolute()) {
        localBase = fs::path(base);
    } else {
        throw PkgError(
            ErrorCode::RPKG006, "Invalid ROOK_GITHUB_BASE URL scheme",
            {{"base", std::string(base)},
             {"reason", "only https://..., file:///..., or absolute local path is permitted"}});
    }

    localBase = localBase.lexically_normal();
    if (!localBase.is_absolute()) {
        throw PkgError(ErrorCode::RPKG006, "ROOK_GITHUB_BASE local path must be absolute",
                       {{"base", std::string(base)}});
    }
    if (outAllowFileProtocol) *outAllowFileProtocol = true;

    std::string ownerStr(owner);
    std::string repoStr(repo);
    std::string lowerOwner = toLowerAscii(owner);
    std::string lowerRepo = toLowerAscii(repo);

    std::error_code ec;
    const fs::path candidates[] = {
        localBase / ownerStr / (repoStr + ".git"),
        localBase / ownerStr / repoStr,
        localBase / lowerOwner / (lowerRepo + ".git"),
        localBase / lowerOwner / lowerRepo,
    };
    for (const auto& cand : candidates) {
        if (fs::is_directory(cand, ec) && !ec) {
            return "file://" + cand.generic_string();
        }
    }

    // Case-insensitive directory fallback on case-sensitive Linux filesystems
    // so GitHub case-insensitive owner/repo deduplication works seamlessly with local git fixtures.
    if (auto ownerDir = findCaseInsensitiveChildDir(localBase, owner)) {
        if (auto repoGitDir = findCaseInsensitiveChildDir(*ownerDir, repoStr + ".git")) {
            return "file://" + repoGitDir->generic_string();
        }
        if (auto repoPlainDir = findCaseInsensitiveChildDir(*ownerDir, repoStr)) {
            return "file://" + repoPlainDir->generic_string();
        }
    }

    return "file://" + (localBase / ownerStr / (repoStr + ".git")).generic_string();
}

FileLock PackageCache::lockPackage(std::string_view canonicalId) const {
    return FileLock(root_ / "locks" / (cacheKeyForId(canonicalId) + ".lock"));
}

FileLock PackageCache::lockProject(const fs::path& projectRoot) const {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(fs::absolute(projectRoot), ec);
    if (ec) canon = fs::absolute(projectRoot).lexically_normal();
    return FileLock(root_ / "project-locks" / (sha256Hex(canon.string()) + ".lock"));
}

std::optional<std::string> PackageCache::fetchCatalog(const std::string& url,
                                                      std::string& warning) const {
    const bool file = url.starts_with("file:///");
    if ((!file && !url.starts_with("https://")) || hasControlChars(url) ||
        url.find("::") != std::string::npos)
        throw PkgError(ErrorCode::RPKG006, "Invalid registry URL",
                       {{"url", url}, {"reason", "expected https://... or file:///..."}});

    auto remote = url;
#if defined(_WIN32)
    // MSYS2 Git reads file:///C:/path as /C:/path, so use the form resolveRemoteUrl builds.
    if (file && url.size() > 9 && url[9] == ':') remote.erase(7, 1);
#endif
    try {
        const auto key = sha256Hex(url);
        FileLock lock(root_ / "locks" / (key + ".lock"));
        const auto bare = root_ / "git" / (key + ".git");
        ensureBareRepoInitialized(bare);
        const auto gitDir = "--git-dir=" + bare.string();
        try {
            auto fetched = runGitProcess({gitDir, "fetch", "--quiet", "--no-tags", "--", remote,
                                          "+HEAD:refs/heads/catalog"},
                                         file);
            if (fetched.exitCode != 0) warning = firstErrorLine(fetched.stderrBytes);
        } catch (const PkgError& e) {
            warning = e.what();
        }
        auto shown = runGitProcess({gitDir, "show", "refs/heads/catalog:index.json"}, false);
        if (shown.exitCode == 0) return std::move(shown.stdoutBytes);
        if (warning.empty()) warning = firstErrorLine(shown.stderrBytes);
    } catch (const PkgError& e) {
        warning = e.what();
    }
    return std::nullopt;
}

RemoteRefs PackageCache::listRemoteRefs(std::string_view canonicalId, std::string_view ownerRepo,
                                        bool offline) const {
    (void)canonicalId;
    if (offline) {
        throw PkgError(ErrorCode::RPKG010, "Cannot query remote Git tags in offline mode",
                       {{"repository", std::string(ownerRepo)},
                        {"reason", "--offline forbids remote Git network queries"}});
    }

    bool allowFile = false;
    std::string remoteUrl = resolveRemoteUrl(ownerRepo, &allowFile);
    auto res = runGitProcess({"ls-remote", "--tags", "--heads", "--", remoteUrl}, allowFile);
    if (res.exitCode != 0) {
        throw PkgError(ErrorCode::RPKG006, "Cannot reach Git package repository",
                       {{"repository", std::string(ownerRepo)},
                        {"reason", firstErrorLine(res.stderrBytes)}});
    }

    RemoteRefs refs;
    std::map<std::string, std::string> peeledTags;

    std::string_view out(res.stdoutBytes);
    std::size_t pos = 0;
    while (pos < out.size()) {
        auto nl = out.find('\n', pos);
        std::string_view line =
            (nl == std::string_view::npos) ? out.substr(pos) : out.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        pos = (nl == std::string_view::npos) ? out.size() : (nl + 1);
        if (line.empty()) continue;

        auto tab = line.find('\t');
        if (tab == std::string_view::npos) continue;
        std::string_view shaPart = line.substr(0, tab);
        std::string_view refPart = line.substr(tab + 1);
        if (shaPart.size() != 40) continue;
        std::string sha = toLowerAscii(shaPart);
        if (!isCommitSha40(sha)) continue;

        if (refPart.starts_with("refs/tags/")) {
            std::string_view tagPart = refPart.substr(10);
            if (tagPart.size() > 3 && tagPart.substr(tagPart.size() - 3) == "^{}") {
                std::string baseTag(tagPart.substr(0, tagPart.size() - 3));
                peeledTags[baseTag] = sha;
                refs.tags[baseTag] = sha;
            } else {
                std::string tagName(tagPart);
                if (!peeledTags.contains(tagName)) {
                    refs.tags[tagName] = sha;
                }
            }
        } else if (refPart.starts_with("refs/heads/")) {
            std::string branch(refPart.substr(11));
            if (!branch.empty()) {
                refs.headBranches[branch] = sha;
            }
        }
    }
    return refs;
}

ResolvedRevision PackageCache::resolveRevision(std::string_view canonicalId,
                                               std::string_view ownerRepo,
                                               const RevisionSpec& rev, bool offline) const {
    if (rev.kind == RevisionKind::CommitSha) {
        std::string sha = normalizeCommitSha40(rev.commitSha);
        if (offline) {
            if (!bundledCommit(canonicalId, sha).empty() ||
                tryGetCachedCommit(canonicalId, sha).has_value()) {
                return ResolvedRevision{sha, std::nullopt, {}};
            }
            auto lock = lockPackage(canonicalId);
            const std::string key = cacheKeyForId(canonicalId);
            const fs::path bareDir = root_ / "git" / (key + ".git");
            if (!hasCommitInBareRepo(bareDir, sha)) {
                throw PkgError(ErrorCode::RPKG010, "Package commit not available in offline cache",
                               {{"repository", std::string(ownerRepo)}, {"commit", sha}});
            }
        }
        return ResolvedRevision{sha, std::nullopt, {}};
    }

    RemoteRefs refs = listRemoteRefs(canonicalId, ownerRepo, offline);

    if (rev.kind == RevisionKind::ExactTag) {
        auto it = refs.tags.find(rev.tag);
        if (it == refs.tags.end()) {
            throw PkgError(ErrorCode::RPKG006, "Requested Git tag does not exist",
                           {{"repository", std::string(ownerRepo)},
                            {"tag", rev.tag},
                            {"reason", "tag not found in remote repository"}});
        }
        return ResolvedRevision{it->second, tryParseTagVersion(rev.tag), rev.tag};
    }

    struct TagCandidate {
        Version version;
        std::string tag;
        std::string sha;
    };
    std::vector<TagCandidate> semverTags;
    semverTags.reserve(refs.tags.size());
    for (const auto& [tagName, sha] : refs.tags) {
        if (auto ver = tryParseTagVersion(tagName)) {
            semverTags.push_back(TagCandidate{std::move(*ver), tagName, sha});
        }
    }

    auto isBetterSameVersionTag = [](std::string_view candidateTag,
                                     std::string_view currentTag) noexcept {
        // Deterministically prefer standard 'v'-prefixed tag if both "1.0.0" and "v1.0.0" exist
        const bool candV = !candidateTag.empty() && candidateTag.front() == 'v';
        const bool curV = !currentTag.empty() && currentTag.front() == 'v';
        if (candV != curV) return candV;
        return candidateTag < currentTag;
    };

    if (rev.kind == RevisionKind::DefaultLatestRelease) {
        const TagCandidate* best = nullptr;
        for (const auto& cand : semverTags) {
            if (cand.version.isPrerelease()) continue;
            if (!best || cand.version.compare(best->version) > 0 ||
                (cand.version.compare(best->version) == 0 &&
                 isBetterSameVersionTag(cand.tag, best->tag))) {
                best = &cand;
            }
        }
        if (!best) {
            throw PkgError(
                ErrorCode::RPKG006, "Repository has no SemVer release tags",
                {{"repository", std::string(ownerRepo)},
                 {"reason", "no stable SemVer tags (e.g. v1.0.0) found in remote repository"}});
        }
        return ResolvedRevision{best->sha, best->version, best->tag};
    }

    // RevisionKind::SemverConstraint
    const Constraint constraint =
        rev.constraint.has_value() ? *rev.constraint : Constraint::parse(rev.raw, ErrorCode::RPKG006);

    const TagCandidate* bestStable = nullptr;
    const TagCandidate* bestAny = nullptr;
    for (const auto& cand : semverTags) {
        if (!constraint.matches(cand.version)) continue;
        if (!cand.version.isPrerelease()) {
            if (!bestStable || cand.version.compare(bestStable->version) > 0 ||
                (cand.version.compare(bestStable->version) == 0 &&
                 isBetterSameVersionTag(cand.tag, bestStable->tag))) {
                bestStable = &cand;
            }
        }
        if (!bestAny || cand.version.compare(bestAny->version) > 0 ||
            (cand.version.compare(bestAny->version) == 0 &&
             isBetterSameVersionTag(cand.tag, bestAny->tag))) {
            bestAny = &cand;
        }
    }

    const TagCandidate* chosen = (!constraint.hasPrerelease() && bestStable) ? bestStable : bestAny;
    if (!chosen) {
        throw PkgError(ErrorCode::RPKG006, "No matching SemVer tag found",
                       {{"repository", std::string(ownerRepo)},
                        {"constraint", constraint.raw()},
                        {"reason", semverTags.empty()
                                       ? "repository has no SemVer tags"
                                       : "no remote SemVer tag satisfies constraint"}});
    }
    return ResolvedRevision{chosen->sha, chosen->version, chosen->tag};
}

std::optional<CachedPackage> PackageCache::tryGetCachedCommit(
    std::string_view canonicalId, std::string_view commitSha40,
    std::optional<std::string> expectedIntegrity) const {
    if (!isCommitSha40(commitSha40)) return std::nullopt;
    if (expectedIntegrity && !isValidIntegrityHash(*expectedIntegrity)) return std::nullopt;

    const std::string key = cacheKeyForId(canonicalId);
    const fs::path entryDir = root_ / "store" / key / std::string(commitSha40);
    const fs::path pkgDir = entryDir / "pkg";
    const fs::path receiptFile = entryDir / "integrity.txt";

    struct stat st {};
    if (::lstat(entryDir.string().c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return std::nullopt;
    if (::lstat(pkgDir.string().c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return std::nullopt;

    auto receipt = readReceiptFile(receiptFile);
    if (!receipt || !isValidIntegrityHash(*receipt)) return std::nullopt;

    try {
        std::string actual = hashDirectoryTree(pkgDir, false);
        if (actual != *receipt) return std::nullopt;
        if (expectedIntegrity && actual != *expectedIntegrity) return std::nullopt;
        return CachedPackage{toLowerAscii(canonicalId), std::string(commitSha40),
                             std::move(actual), pkgDir};
    } catch (const PkgError&) {
        return std::nullopt;
    }
}

CachedPackage PackageCache::checkoutCommit(std::string_view canonicalId,
                                           std::string_view ownerRepo,
                                           std::string_view commitSha40,
                                           std::optional<std::string> expectedIntegrity,
                                           bool offline) const {
    const std::string sha = normalizeCommitSha40(commitSha40);
    const std::string canonId = toLowerAscii(canonicalId);
    if (expectedIntegrity.has_value() && !isValidIntegrityHash(*expectedIntegrity)) {
        throw PkgError(ErrorCode::RPKG009, "Invalid expected package integrity hash format",
                       {{"package", canonId},
                        {"commit", sha},
                        {"integrity", *expectedIntegrity}});
    }

    auto lock = lockPackage(canonId);
    const std::string key = cacheKeyForId(canonId);
    const fs::path entryDir = root_ / "store" / key / sha;
    const fs::path pkgDir = entryDir / "pkg";
    const fs::path receiptFile = entryDir / "integrity.txt";
    const fs::path bareDir = root_ / "git" / (key + ".git");

    std::error_code ec;
    const bool hadStoreEntry = fs::exists(entryDir, ec) || isLink(entryDir);
    bool storeWasCorrupted = false;

    if (hadStoreEntry) {
        struct stat stEntry {};
        struct stat stPkg {};
        const bool validDirs = (::lstat(entryDir.string().c_str(), &stEntry) == 0 && S_ISDIR(stEntry.st_mode)) &&
                               (::lstat(pkgDir.string().c_str(), &stPkg) == 0 && S_ISDIR(stPkg.st_mode));
        auto receipt = validDirs ? readReceiptFile(receiptFile) : std::nullopt;
        if (validDirs && receipt && isValidIntegrityHash(*receipt)) {
            std::optional<std::string> actual;
            try {
                actual = hashDirectoryTree(pkgDir, false);
            } catch (const PkgError&) {
                actual = std::nullopt;
            }
            if (actual && *actual == *receipt) {
                if (expectedIntegrity && *actual != *expectedIntegrity) {
                    throw PkgError(ErrorCode::RPKG009,
                                   "Cached package integrity does not match lockfile",
                                   {{"repository", std::string(ownerRepo)},
                                    {"commit", sha},
                                    {"expected", *expectedIntegrity},
                                    {"actual", *actual}});
                }
                return CachedPackage{canonId, sha, std::move(*actual), pkgDir};
            }
        }

        // Store directory or receipt was tampered/corrupted — purge immediately!
        storeWasCorrupted = true;
        removeTreeForcibly(entryDir);
    }

    auto fetchIntoBareRepo = [&](bool forceRecreateBare) {
        if (forceRecreateBare) {
            removeTreeForcibly(bareDir);
        }
        ensureBareRepoInitialized(bareDir);
        if (!forceRecreateBare && hasCommitInBareRepo(bareDir, sha)) {
            return;
        }

        bool allowFile = false;
        std::string remoteUrl = resolveRemoteUrl(ownerRepo, &allowFile);

        // 1. Fast shallow fetch of the exact 40-hex commit SHA
        auto shallowRes = runGitProcess(
            {"--git-dir=" + bareDir.string(), "fetch", "--quiet", "--no-tags", "--depth=1", "--",
             remoteUrl, sha},
            allowFile);

        if (shallowRes.exitCode == 0 && hasCommitInBareRepo(bareDir, sha)) {
            return;
        }

        // 2. Fallback: fetch all heads and tags (needed if commit is an ancestor of a branch/tag
        //    on a server that doesn't advertise unadvertised SHA-1 fetch directly).
        auto fullRes = runGitProcess({"--git-dir=" + bareDir.string(), "fetch", "--quiet", "--",
                                      remoteUrl, "+refs/heads/*:refs/remotes/origin/*",
                                      "+refs/tags/*:refs/tags/*"},
                                     allowFile);
        if (fullRes.exitCode != 0) {
            throw PkgError(ErrorCode::RPKG006, "Failed to fetch from package repository",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", sha},
                            {"reason", firstErrorLine(fullRes.stderrBytes.empty()
                                                          ? shallowRes.stderrBytes
                                                          : fullRes.stderrBytes)}});
        }

        if (!hasCommitInBareRepo(bareDir, sha)) {
            if (expectedIntegrity.has_value()) {
                throw PkgError(
                    ErrorCode::RPKG009, "Locked commit not found in package repository",
                    {{"repository", std::string(ownerRepo)},
                     {"commit", sha},
                     {"reason", "commit pinned in rook.lock is missing or rewritten upstream"}});
            }
            throw PkgError(ErrorCode::RPKG006, "Commit not found in package repository",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", sha},
                            {"reason", "requested commit SHA does not exist in remote repository"}});
        }
    };

    // A shipped Git bundle is just another local source of immutable objects.
    // Import under the package lock, then use the usual admission and receipt checks.
    const auto bundle = bundledCommit(canonId, sha);
    if (!bundle.empty()) {
        ensureBareRepoInitialized(bareDir);
        if (!hasCommitInBareRepo(bareDir, sha)) {
            auto result = runGitProcess({"--git-dir=" + bareDir.string(), "bundle", "unbundle",
                                         bundle.string()}, false);
            if (result.exitCode != 0 || !hasCommitInBareRepo(bareDir, sha))
                throw PkgError(ErrorCode::RPKG009, "Invalid SDK package bundle", {{"commit", sha}});
        }
    } else if (offline) {
        if (storeWasCorrupted && !expectedIntegrity.has_value()) {
            throw PkgError(
                ErrorCode::RPKG009, "Corrupt cached package detected in offline mode",
                {{"repository", std::string(ownerRepo)},
                 {"commit", sha},
                 {"reason", "cached store files failed SHA-256 integrity verification"}});
        }
        if (!hasCommitInBareRepo(bareDir, sha)) {
            if (storeWasCorrupted) {
                throw PkgError(
                    ErrorCode::RPKG009, "Corrupt cached package cannot be recovered offline",
                    {{"repository", std::string(ownerRepo)},
                     {"commit", sha},
                     {"reason", "cached store was modified and bare git object is unavailable"}});
            }
            throw PkgError(ErrorCode::RPKG010, "Package commit not found in offline cache",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", sha},
                            {"reason", "run without --offline to populate cache"}});
        }
        if (!storeWasCorrupted && !expectedIntegrity.has_value()) {
            // Unextracted bare object without an integrity receipt in offline mode
            throw PkgError(ErrorCode::RPKG010, "Extracted package store entry missing in offline cache",
                           {{"repository", std::string(ownerRepo)}, {"commit", sha}});
        }
    } else {
        fetchIntoBareRepo(false);
    }

    auto extractAndCommit = [&]() -> CachedPackage {
        const std::size_t fileCount = inspectCommitTreePreExtract(bareDir, ownerRepo, sha);

        static std::atomic<std::uint64_t> sStageSeq{0};
        const std::string suffix = std::to_string(::getpid()) + "-" +
                                   std::to_string(++sStageSeq);
        const fs::path tmpRoot = root_ / "tmp";
        const fs::path stageDir = tmpRoot / ("stage-" + key.substr(0, 12) + "-" + suffix);
        const fs::path stagePkgDir = stageDir / "pkg";
        const fs::path tempIndex = tmpRoot / ("idx-" + key.substr(0, 12) + "-" + suffix);

        struct StageCleanup {
            fs::path dir;
            fs::path idx;
            bool committed = false;
            ~StageCleanup() {
                std::error_code ignored;
                fs::remove(idx, ignored);
                if (!committed) removeTreeForcibly(dir);
            }
        } cleanup{stageDir, tempIndex, false};

        removeTreeForcibly(stageDir);
        fs::create_directories(stagePkgDir, ec);
        if (ec) {
            throw PkgError(ErrorCode::RPKG012, "Cannot create package cache staging directory",
                           {{"path", stagePkgDir.string()}, {"reason", ec.message()}});
        }

        if (fileCount > 0) {
            const std::vector<std::pair<std::string, std::string>> idxEnv = {
                {"GIT_INDEX_FILE", tempIndex.string()},
            };
            auto rtRes = runGitProcess(
                {"--git-dir=" + bareDir.string(), "read-tree", sha}, false, idxEnv);
            if (rtRes.exitCode != 0) {
                throw PkgError(ErrorCode::RPKG009, "Failed reading Git tree from bare cache",
                               {{"repository", std::string(ownerRepo)},
                                {"commit", sha},
                                {"reason", firstErrorLine(rtRes.stderrBytes)}});
            }

            auto coRes = runGitProcess({"-c", "core.autocrlf=false",
                                        "--git-dir=" + bareDir.string(),
                                        "--work-tree=" + stagePkgDir.string(),
                                        "checkout-index", "--all", "--force"},
                                       false, idxEnv);
            if (coRes.exitCode != 0) {
                throw PkgError(ErrorCode::RPKG009, "Failed extracting Git blobs into cache staging",
                               {{"repository", std::string(ownerRepo)},
                                {"commit", sha},
                                {"reason", firstErrorLine(coRes.stderrBytes)}});
            }
        }

        std::string computedIntegrity = hashDirectoryTree(stagePkgDir, false);
        if (expectedIntegrity.has_value() && computedIntegrity != *expectedIntegrity) {
            throw PkgError(ErrorCode::RPKG009, "Package integrity verification failed",
                           {{"repository", std::string(ownerRepo)},
                            {"commit", sha},
                            {"expected", *expectedIntegrity},
                            {"actual", computedIntegrity}});
        }

        writeReceiptFileSync(stageDir / "integrity.txt", computedIntegrity + "\n");

        fs::create_directories(entryDir.parent_path(), ec);
        if (ec) {
            throw PkgError(ErrorCode::RPKG012, "Cannot create package cache store directory",
                           {{"path", entryDir.parent_path().string()}, {"reason", ec.message()}});
        }
        removeTreeForcibly(entryDir);
#if defined(_WIN32)
        if (rook_rename(stageDir.string().c_str(), entryDir.string().c_str()) != 0) {
#else
        if (::rename(stageDir.string().c_str(), entryDir.string().c_str()) != 0) {
#endif
            throw PkgError(ErrorCode::RPKG012, "Failed to atomically commit extracted package to cache",
                           {{"path", entryDir.string()}, {"reason", std::strerror(errno)}});
        }
        cleanup.committed = true;
        return CachedPackage{canonId, sha, std::move(computedIntegrity), pkgDir};
    };

    if (!offline && bundle.empty() && storeWasCorrupted) {
        // If bareDir was also damaged alongside the store, allow one clean re-fetch of bareDir
        // (except on deterministic security/tree rejections RPKG003 / RPKG011).
        try {
            return extractAndCommit();
        } catch (const PkgError& e) {
            if (e.kind == ErrorCode::RPKG003 || e.kind == ErrorCode::RPKG011) throw;
            fetchIntoBareRepo(true);
            return extractAndCommit();
        }
    }

    return extractAndCommit();
}

} // namespace rook::pkg
