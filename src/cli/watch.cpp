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
Watcher::Watcher(fs::path entry, CompileOptions options, std::chrono::milliseconds interval,
                 bool background)
    : entry(std::move(entry)), opts(std::move(options)), interval(interval), background(background) {
    // The compiler asks for an overlay before it reads a file and for every
    // import location without one, so failed compilations are tracked too.
    opts.overlay = [this](const fs::path& file) -> std::optional<std::string> {
        reached.insert(file);
        auto current = stamp(file);
        if (!current || !stamps.contains(file)) stamps[file] = current;
        return std::nullopt;
    };
}
void Watcher::Build::report(const CompileOptions& opts) const {
    for (const auto& asset : assets)
        opts.asset(asset);
    for (const auto& warning : warnings)
        opts.warning(warning);
}
Watcher::Build Watcher::build() {
    Build built;
    reached.clear();
    auto options = opts;
    options.identity = &built.version.identity;
    if (opts.warning)
        options.warning = [&](const Warning& warning) { built.warnings.push_back(warning); };
    if (opts.asset) options.asset = [&](const AssetUse& asset) { built.assets.push_back(asset); };
    built.program = compile(entry, options);
    built.version.files = reached;
    built.version.mark = built.program.files.front().c_str();
    return built;
}
Program Watcher::start() {
    auto built = build();
    built.report(opts);
    running = std::move(built.version);
    next = std::chrono::steady_clock::now();
    return std::move(built.program);
}
bool Watcher::changed() {
    auto now = std::chrono::steady_clock::now();
    if (now < next) return false;
    next = now + interval;
    bool result = false;
    for (auto& [file, old] : stamps) {
        auto current = stamp(file);
        if (old == current) continue;
        old = current;
        // An editor may replace a file in two steps. Wait until it is back.
        if (current) result = true;
    }
    return result;
}
std::optional<Program> Watcher::pollRemote() {
    if (!changed()) return std::nullopt;
    auto built = build();
    if (sent.empty()) sent.push_back(running.identity);
    // Any version sent so far may be the one that runs.
    for (auto& identity : sent)
        if (auto conflict = reloadConflict(identity, built.version.identity); !conflict.empty())
            throw std::runtime_error(conflict);
    built.report(opts);
    sent.push_back(std::move(built.version.identity));
    return std::move(built.program);
}
std::optional<Program> Watcher::poll(const VM& vm) {
    // The VM does not report its decision. It owns the candidate only if its
    // metadata now points into the candidate's file table.
    // A blocked candidate can be adopted later, so keep its mark until then.
    if (candidate.mark && vm.context().module.files[0] == candidate.mark) {
        running = std::move(candidate);
        candidate.mark = nullptr;
    }
    if (building.valid()) {
        if (building.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    } else {
        if (!changed()) return std::nullopt;
        if (background) {
            building = std::async(std::launch::async, [this] { return build(); });
            return std::nullopt;
        }
    }
    // The VM drops a blocked candidate once the sources change, even if they do not compile.
    candidate.mark = nullptr;
    auto built = building.valid() ? building.get() : build();
    auto& files = built.version.files;
    std::erase_if(stamps, [&](auto& item) {
        return !files.contains(item.first) && !running.files.contains(item.first);
    });
    auto conflict = reloadConflict(running.identity, built.version.identity);
    if (!conflict.empty()) throw std::runtime_error(conflict);
    built.report(opts);
    candidate = std::move(built.version);
    return std::move(built.program);
}
} // namespace rook::cli
