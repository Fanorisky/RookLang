#pragma once
#include "project.hpp"
#include <set>

namespace rook::cli {
// Compares the files that a program names with its asset directory.
class AssetCheck {
    fs::path directory;
    bool readable = false, links = false;
    std::set<std::string> names;

  public:
    explicit AssetCheck(const fs::path& directory);
    const std::set<std::string>& files() const { return names; }
    // Returns an empty string if the file can be loaded.
    std::string problem(const AssetUse&) const;
};
// Collects what a compilation reports, and the problems of the asset directory with it.
struct AssetLog {
    std::vector<AssetUse> uses;
    std::set<std::string> known;
    void collect(CompileOptions& options) {
        options.asset = [this](const AssetUse& use) { uses.push_back(use); };
    }
    // Files that no text in the source names. The program may still build their names while it runs.
    std::vector<std::string> unused(const Program&, const fs::path& directory) const;
    // Compiles again if a use has a function that examines the file.
    std::vector<std::string> problems(const Project&, const Program&, const fs::path& directory) const;
    void require(const Project&, const Program&, const fs::path& directory) const;
    // Prints each problem once and forgets the uses.
    void warn(const Project&, const Program&, const fs::path& directory);
};
// Prints each warning of the compiler once.
class WarningLog {
    std::vector<Warning> found;
    std::set<std::string> known;

  public:
    void collect(CompileOptions& options, bool running = false) {
        options.warning = [this, running](const Warning& warning) {
            // A best-effort operation still runs. Keep its unused-result lint
            // out of application logs, but flag tasks that might never start.
            if (!running || warning.kind != Warning::Kind::UnusedResult) found.push_back(warning);
        };
    }
    void print(const Program&);
};
// Lets @generate read the files of a project.
void connectAssets(CompileOptions&, const fs::path& directory);
} // namespace rook::cli
