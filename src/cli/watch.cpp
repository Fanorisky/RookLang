#include "watch.hpp"
#include <stdexcept>

namespace rook::cli {
namespace {
std::optional<fs::file_time_type> stamp(const fs::path& file) {
    std::error_code ec;
    auto time = fs::last_write_time(file, ec);
    if (ec) return std::nullopt;
    return time;
}
} // namespace
Watcher::Watcher(fs::path entry, CompileOptions options, std::chrono::milliseconds interval)
    : entry(std::move(entry)), opts(std::move(options)), interval(interval) {
    // The compiler asks for an overlay before it reads a file and for every
    // import location without one, so failed compilations are tracked too.
    opts.overlay = [this](const fs::path& file) -> std::optional<std::string> {
        reached.insert(file);
        auto current = stamp(file);
        if (!current || !stamps.contains(file)) stamps[file] = current;
        return std::nullopt;
    };
}
std::pair<Watcher::Version, Program> Watcher::build() {
    Version version;
    reached.clear();
    opts.identity = &version.identity;
    auto program = compile(entry, opts);
    version.files = reached;
    version.mark = program.files.front().c_str();
    return {std::move(version), std::move(program)};
}
Program Watcher::start() {
    auto [version, program] = build();
    running = std::move(version);
    next = std::chrono::steady_clock::now();
    return std::move(program);
}
std::optional<Program> Watcher::poll(const VM& vm) {
    // The VM does not report its decision. It owns the candidate only if its
    // metadata now points into the candidate's file table.
    // A blocked candidate can be adopted later, so keep its mark until then.
    if (candidate.mark && vm.context().module.files[0] == candidate.mark) {
        running = std::move(candidate);
        candidate.mark = nullptr;
    }
    auto now = std::chrono::steady_clock::now();
    if (now < next) return std::nullopt;
    next = now + interval;
    bool changed = false;
    for (auto& [file, old] : stamps) {
        auto current = stamp(file);
        if (old == current) continue;
        old = current;
        // An editor may replace a file in two steps. Wait until it is back.
        if (current) changed = true;
    }
    if (!changed) return std::nullopt;
    // The VM drops a blocked candidate once the sources change, even if they do not compile.
    candidate.mark = nullptr;
    auto built = build();
    auto& files = built.first.files;
    std::erase_if(stamps, [&](auto& item) {
        return !files.contains(item.first) && !running.files.contains(item.first);
    });
    auto conflict = reloadConflict(running.identity, built.first.identity);
    if (!conflict.empty()) throw std::runtime_error(conflict);
    candidate = std::move(built.first);
    return std::move(built.second);
}
} // namespace rook::cli
