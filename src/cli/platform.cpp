#include "platform.hpp"
#include "os.hpp"
#include "plugins.hpp"
#include "rook/host.hpp"
#include "rook/plugin_contract.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <thread>

namespace rook::cli {
namespace {
#if defined(_WIN32)
constexpr const char* suffix = ".exe";
#else
constexpr const char* suffix = "";
#endif
constexpr std::string_view prefix = "rook-platform-";

std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

struct Stage {
    fs::path dir;
    Stage() {
        auto pattern = (fs::temp_directory_path() / "rook-stage-XXXXXX").string();
        if (!makeTempDir(pattern)) throw std::runtime_error("cannot create temporary directory");
        dir = pattern;
    }
    ~Stage() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

std::set<std::string> platforms() {
    std::set<std::string> found;
    std::error_code ec;
    for (auto& item : fs::directory_iterator(paths().platforms, ec)) {
        auto name = item.path().filename().string();
        if (!name.starts_with(prefix) || !name.ends_with(suffix)) continue;
        name = name.substr(prefix.size(),
                           name.size() - prefix.size() - std::string_view(suffix).size());
        if (isPlatform(name) && item.is_regular_file(ec)) found.insert(name);
    }
    return found;
}
std::string tool(const std::string& platform) {
    const auto found = platforms();
    if (found.contains(platform)) return (paths().platforms / (std::string(prefix) + platform + suffix)).string();
    std::string known;
    for (auto& name : found)
        known += (known.empty() ? "" : ", ") + name;
    throw std::runtime_error("this SDK has no '" + platform + "' platform (available: " +
                             (known.empty() ? "none" : known) + ")");
}
} // namespace

bool isPlatform(const std::string& target) {
    return !target.empty() && std::ranges::all_of(target, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    });
}

namespace {
// Packages go to other people, so they do not tell where this computer keeps its sources.
void shorten(std::vector<std::string>& files, const Project& proj) {
    const std::pair<fs::path, fs::path> homes[]{
        {proj.root, ""}, {paths().extraModules, "lib"}, {paths().lib, "lib"}};
    for (auto& name : files) {
        const auto file = fs::absolute(fs::path(std::u8string(name.begin(), name.end()))).lexically_normal();
        auto found = file.parent_path().filename() / file.filename();
        for (auto& [home, prefix] : homes) {
            if (home.empty()) continue;
            const auto inner = file.lexically_relative(fs::absolute(home).lexically_normal());
            if (inner.empty() || *inner.begin() == "..") continue;
            found = prefix / inner;
            break;
        }
        name = utf8(found.generic_string());
    }
}
} // namespace

int runPlatform(const std::string& command, const std::string& platform, const Project& proj,
                Program program, const PlatformOptions& options) {
    const auto executable = tool(platform);
    std::set<std::string> plugins;
    for (auto& fn : program.externals)
        if (fn.name.starts_with(plugin::prefix)) plugins.emplace(plugin::owner(fn.name));

    if (!options.update && options.tests.empty()) {
        strip(program);
        shorten(program.files, proj);
    }
    Stage stage;
    auto finish = [](std::ofstream& out, const fs::path& path) {
        out.close();
        if (!out) throw std::runtime_error("cannot write " + path.string());
    };
    const auto bytecode = stage.dir / "game.rbc", description = stage.dir / "project.json";
    std::ofstream rbc(bytecode, std::ios::binary);
    save(program, rbc);
    finish(rbc, bytecode);

    if (options.native) {
        const auto source = stage.dir / "game.c";
        std::ofstream c(source, std::ios::binary);
        emitC(program, c);
        finish(c, source);
    }
    // Without --trust-plugins the tool only learns their names.
    auto components = nlohmann::ordered_json::object();
    if (options.trusted && !plugins.empty())
        for (auto& [name, c] : stageSources(proj, program, stage.dir / "plugins"))
            components[name] = {{"sources", c.sources},
                                {"includes", c.includes},
                                {"defines", c.defines},
                                {"targets", c.targets}};
    const auto config = proj.platforms.find(platform);
    nlohmann::ordered_json json = {
        {"format", 1},
        {"rook", ROOK_VERSION},
        {"name", proj.name},
        {"version", proj.version},
        {"root", utf8(fs::absolute(proj.root))},
        {"assets", utf8(fs::absolute(proj.assets()))},
        {"output", options.output.empty() ? "" : utf8(fs::absolute(options.output))},
        {"release", options.release},
        {"offline", options.offline},
        {"watch", bool(options.update)},
        {"packing", nlohmann::ordered_json::parse(proj.packing)},
        {"unused", proj.unused},
        {"plugins", plugins},
        {"components", components},
        {"native", options.native},
        {"optimize", options.optimizeMore ? "-O3" : "-O2"},
        {"config", config == proj.platforms.end() ? nlohmann::ordered_json::object()
                                                  : nlohmann::ordered_json::parse(config->second)}};
    if (!options.tests.empty()) {
        json["tests"] = nlohmann::ordered_json::array();
        for (auto& [name, function] : options.tests)
            json["tests"].push_back({{"name", name}, {"function", function}});
    }
    std::ofstream out(description, std::ios::binary);
    out << json.dump(2) << "\n";
    finish(out, description);

    std::vector<std::string> args{executable, command, stage.dir.string()};
    args.insert(args.end(), options.args.begin(), options.args.end());
    if (!options.update) return runForeground(args);

    std::jthread watcher([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            try {
                auto update = options.update();
                if (!update) continue;
                const auto partial = stage.dir / "update.partial";
                std::ofstream file(partial, std::ios::binary);
                save(*update, file);
                finish(file, partial);
                fs::rename(partial, stage.dir / "update.rbc");
            } catch (const std::exception& e) {
                std::cerr << "[rook] keeping current code: " << e.what() << std::endl;
            }
        }
    });
    return runForeground(args);
}

void writePlayer(const Project& proj, Program program, const fs::path& output) {
#if defined(_WIN32)
    throw std::runtime_error("bundle --bytecode is not available on Windows");
#else
    for (auto& fn : program.externals)
        if (fn.name.starts_with(plugin::prefix))
            throw std::runtime_error("the program uses the plugin " + std::string(plugin::owner(fn.name)) +
                                     ", so it needs a bundle without --bytecode");
    std::error_code ec;
    const auto folder = output.parent_path(), machine = folder / "castlevm",
               source = host::executablePath(ec).parent_path() / "castlevm";
    if (output == machine) throw std::runtime_error("executable name conflicts with the bundled castlevm");
    if (!fs::is_regular_file(source)) throw std::runtime_error("this SDK has no castlevm: " + source.string());
    fs::copy_file(source, machine);
    copyLibraries(machine);
    strip(program);
    shorten(program.files, proj);
    const auto write = [](const fs::path& path, auto&& fill) {
        std::ofstream out(path, std::ios::binary);
        fill(out);
        out.close();
        if (!out) throw std::runtime_error("cannot write " + path.string());
    };
    write(folder / "game.rbc", [&](std::ostream& out) { save(program, out); });
    write(output, [](std::ostream& out) {
        out << "#!/bin/sh\n"
               "here=$(dirname \"$(readlink -f \"$0\")\")\n"
               "LD_LIBRARY_PATH=\"$here/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\" "
               "exec \"$here/castlevm\" \"$here/game.rbc\" \"$@\"\n";
    });
    fs::permissions(output, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add);
#endif
}

bool packAssets(const Project& proj, const fs::path& assets, const fs::path& output,
                const fs::path& patch) {
    const auto executable = paths().platforms / (std::string("rook-pack") + suffix);
    std::error_code ec;
    if (!fs::is_regular_file(executable, ec)) return false;
    Stage stage;
    const nlohmann::ordered_json json = {
        {"format", 1},
        {"rook", ROOK_VERSION},
        {"name", proj.name},
        {"root", utf8(fs::absolute(proj.root))},
        {"assets", utf8(fs::absolute(assets))},
        {"output", utf8(fs::absolute(output))},
        {"patch", patch.empty() ? "" : utf8(fs::absolute(patch))},
        {"unused", proj.unused},
        {"packing", nlohmann::ordered_json::parse(proj.packing)}};
    std::ofstream out(stage.dir / "project.json", std::ios::binary);
    out << json.dump(2) << "\n";
    out.close();
    if (!out) throw std::runtime_error("cannot write project.json");
    if (runForeground({executable.string(), stage.dir.string()}) != 0)
        throw std::runtime_error("packing the assets failed");
    return true;
}

int doctor(const std::string& platform) {
    if (!platform.empty()) return runForeground({tool(platform), "doctor"});
    std::cout << "Rook " << ROOK_VERSION << " (" << hostTarget() << ")" << std::endl;
    int result = 0;
    for (auto& name : platforms()) {
        std::cout << "\n" << name << std::endl;
        if (runForeground({tool(name), "doctor"}) != 0) result = 1;
    }
    return result;
}
} // namespace rook::cli
