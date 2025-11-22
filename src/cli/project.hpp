#pragma once
#include "rook/compiler.hpp"
namespace rook::cli {
struct Paths {
    fs::path include, runtime, lib, platform, extraModules, gameTemplate;
};
Paths paths();
struct Project {
    fs::path root, entry;
    std::string name;
    CompileOptions opts;
    fs::path assets() const { return root / "assets"; }
};
Project project(fs::path input);
void init(const fs::path& dir, const std::string& kind);
void packages(const std::string& cmd, const std::string& arg);
int lsp();
void buildNative(const Program&, const fs::path& output, const std::vector<fs::path>& objects);
} // namespace rook::cli
