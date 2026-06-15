#include "project.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rook::cli {
#if defined(_WIN32)
namespace {
// The names in the import table of an executable or DLL.
std::vector<std::string> imports(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string data{std::istreambuf_iterator<char>(in), {}};
    auto number = [&](size_t at, size_t bytes) {
        if (at + bytes > data.size()) throw std::runtime_error("cannot read " + path.string());
        size_t result = 0;
        for (size_t i = 0; i < bytes; ++i)
            result |= size_t(static_cast<unsigned char>(data[at + i])) << (8 * i);
        return result;
    };
    const auto header = number(0x3c, 4), sections = number(header + 6, 2),
               options = header + 24, table = options + number(header + 20, 2);
    if (number(options, 2) != 0x20b) throw std::runtime_error("cannot read " + path.string());
    auto offset = [&](size_t address) {
        for (size_t i = 0; i < sections; ++i) {
            const auto start = number(table + 40 * i + 12, 4), size = number(table + 40 * i + 16, 4);
            if (address >= start && address < start + size)
                return address - start + number(table + 40 * i + 20, 4);
        }
        throw std::runtime_error("cannot read " + path.string());
    };
    std::vector<std::string> result;
    const auto address = number(options + 120, 4);
    if (!address) return result;
    for (auto at = offset(address); const auto name = number(at + 12, 4); at += 20)
        result.emplace_back(data.c_str() + offset(name));
    return result;
}
} // namespace

void copyLibraries(const fs::path& program) {
    char own[MAX_PATH * 4];
    std::vector<fs::path> folders;
    if (const auto size = GetModuleFileNameA(nullptr, own, sizeof own); size && size < sizeof own)
        folders.push_back(fs::path(own).parent_path());
    // The compiler keeps its libraries next to itself.
    for (auto* tool : {"g++.exe", "x86_64-w64-mingw32-g++.exe"}) {
        char found[MAX_PATH * 4];
        if (const auto size = SearchPathA(nullptr, tool, nullptr, sizeof found, found, nullptr);
            size && size < sizeof found)
            folders.push_back(fs::path(found).parent_path());
    }
    std::vector<fs::path> pending{program};
    while (!pending.empty()) {
        const auto names = imports(pending.back());
        pending.pop_back();
        for (const auto& name : names) {
            const auto target = program.parent_path() / name;
            if (fs::exists(target)) continue;
            // Windows brings the others itself.
            for (const auto& folder : folders)
                if (fs::exists(folder / name)) {
                    fs::copy_file(folder / name, target);
                    pending.push_back(target);
                    break;
                }
        }
    }
}
#elif defined(__linux__)
void copyLibraries(const fs::path& program) {
    // These belong to the system of the player, like the drivers that use them.
    static const std::set<std::string> system{
        "ld-linux-x86-64", "ld-linux-aarch64", "ld-linux-armhf", "linux-vdso", "libc", "libm",
        "libdl", "libpthread", "librt", "libresolv", "libutil", "libstdc++", "libgcc_s", "libatomic",
        "libGL", "libEGL", "libGLX", "libGLdispatch", "libOpenGL", "libGLESv2", "libdrm", "libgbm",
        "libvulkan", "libasound", "libjack", "libudev", "libdbus-1", "libsystemd", "libz",
        "libexpat", "libfontconfig", "libfreetype", "libharfbuzz", "libfribidi", "libbrotlicommon",
        "libbrotlidec", "libbz2", "libbsd", "libmd"};
    static const std::vector<std::string> families{"libX", "libxcb", "libxkbcommon", "libwayland",
                                                   "libpulse", "libpipewire", "libglib", "libgobject"};
    std::string command = "ldd '", output;
    for (char c : fs::absolute(program).string())
        command += c == '\'' ? std::string("'\\''") : std::string(1, c);
    command += "' 2> /dev/null";
    auto* pipe = popen(command.c_str(), "r");
    if (!pipe) throw std::runtime_error("cannot run ldd");
    char part[4096];
    while (const auto size = fread(part, 1, sizeof part, pipe))
        output.append(part, size);
    // A static program is an error for ldd and needs no libraries.
    pclose(pipe);
    std::istringstream lines(output);
    for (std::string line; std::getline(lines, line);) {
        const auto arrow = line.find(" => ");
        if (arrow == std::string::npos) continue;
        const auto name = line.substr(line.find_first_not_of(" \t"), arrow - line.find_first_not_of(" \t"));
        const auto stem = name.substr(0, name.find(".so"));
        if (system.contains(stem) || std::ranges::any_of(families, [&](auto& family) {
                return stem.starts_with(family);
            }))
            continue;
        const auto path = line.substr(arrow + 4, line.rfind(" (") - arrow - 4);
        if (!path.starts_with("/")) throw std::runtime_error("cannot find library " + name);
        fs::create_directories(program.parent_path() / "lib");
        fs::copy_file(path, program.parent_path() / "lib" / name);
    }
}
#else
void copyLibraries(const fs::path&) {}
#endif
} // namespace rook::cli
