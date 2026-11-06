#pragma once
#include "rook/compiler.hpp"
#include "rook/vm.hpp"
#include <chrono>
#include <future>
#include <optional>
#include <set>

namespace rook::cli {
// Recompile a running program after its sources change.
class Watcher {
    using Stamp = std::optional<fs::file_time_type>;
    struct Version {
        SourceIdentity identity;
        std::set<fs::path> files;
        // Address of the first file name. It survives moving the program into the VM.
        const char* mark = nullptr;
    };
    // File indices in these reports only make sense for this program.
    // Keep them private until the version passes the reload checks.
    struct Build {
        Version version;
        Program program;
        std::vector<Warning> warnings;
        std::vector<AssetUse> assets;
        void report(const CompileOptions&) const;
    };
    fs::path entry;
    CompileOptions opts;
    std::chrono::milliseconds interval;
    std::chrono::steady_clock::time_point next{};
    std::map<fs::path, Stamp> stamps;
    std::set<fs::path> reached;
    Version running, candidate;
    std::vector<SourceIdentity> sent;
    bool background;
    // While it is valid, only the compiling thread touches `stamps` and `reached`.
    std::future<Build> building;
    bool changed();
    Build build();

  public:
    Watcher(fs::path entry, CompileOptions opts,
            std::chrono::milliseconds interval = std::chrono::milliseconds(150),
            bool background = false);
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;
    Program start();
    // In the background, a later call returns the program, so that the running one goes on.
    std::optional<Program> poll(const VM& vm);
    // The same for a program on another device, which does not report what it adopts.
    std::optional<Program> pollRemote();
};
} // namespace rook::cli
