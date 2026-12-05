#pragma once
#include "rook/compiler.hpp"
#include "pkg/Native.hpp"
#include <map>
#include <optional>
#include <vector>

namespace rook::cli {
struct Paths {
    fs::path include, runtime, lib, platform, extraModules, gameTemplate, platforms;
};
Paths paths();
std::vector<fs::path> sdkRoots();

struct ProjectOptions {
    bool offline = false;
    bool frozen = false;
    bool cacheOnlyNoFetch = false;
    // Goes on without the packages if one is missing.
    bool partial = false;
};

struct Project {
    fs::path root, entry;
    std::string name;
    CompileOptions opts;
    pkg::NativeComponents plugins{};
    std::string version{};
    std::map<std::string, std::string> platforms{};
    // The `assets` field of rook.json, for the tools that pack them.
    std::string packing = "{}";
    // Assets that no literal or constant in the code names.
    std::vector<std::string> unused{};
    fs::path assets() const { return root / "assets"; }
};
Project project(fs::path input);
Project project(fs::path input, const ProjectOptions& pkgOpts);

void init(const fs::path& dir, const std::string& kind);
void packages(const std::string& cmd, const std::string& arg);

void pkgSearch(const std::string& query, bool offline);
void pkgAdd(const std::string& spec, const std::optional<std::string>& alias, bool offline);
void pkgRemove(const std::string& aliasOrName);
void pkgList();
void pkgInstall(bool frozen, bool offline);
void pkgUpdate(const std::optional<std::string>& alias, bool offline);
void pkgTree(bool offline);
void pkgVerify(const fs::path& dir, bool offline);

int lsp();
int formatFiles(const std::vector<std::string>& args);
int writeDocs(const Project& proj, const fs::path& output);
struct NativeOptions {
    std::vector<fs::path> objects;
    fs::path pluginInclude;
    bool lto = false, cpuNative = false, optimizeMore = false;
    // Looks for shared libraries in "lib" next to the program.
    bool portable = false;
};
void buildNative(const Program&, const fs::path& output, const NativeOptions&);
// Puts the shared libraries that a player may not have next to a program.
void copyLibraries(const fs::path& program);
} // namespace rook::cli
