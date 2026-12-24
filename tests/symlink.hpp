#pragma once
#include <filesystem>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// Windows needs Developer Mode or administrator rights to create a symlink.
inline void createSymlink(std::filesystem::path target, const std::filesystem::path& link) {
#ifdef _WIN32
    constexpr DWORD allowUnprivileged = 2;
    target.make_preferred();
    if (!CreateSymbolicLinkW(link.c_str(), target.c_str(), allowUnprivileged))
        throw std::system_error(int(GetLastError()), std::system_category(), "create symlink");
#else
    std::filesystem::create_symlink(target, link);
#endif
}
