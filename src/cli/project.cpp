#include "project.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>

namespace rook::cli {
using Json = nlohmann::json;
namespace {
Json read(const fs::path& root) {
    auto file = root / "rook.json";
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    Json data;
    try {
        data = Json::parse(in);
        if (!data.at("name").is_string() || !data.at("entry").is_string() ||
            (data.contains("dependencies") && !data.at("dependencies").is_object()))
            throw std::runtime_error("expected name, entry and optional dependencies");
        auto name = data.at("name").get<std::string>();
        if (name.empty() || std::isdigit((unsigned char)name[0]) ||
            !std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '_'; }))
            throw std::runtime_error("name must be an identifier");
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    return data;
}
void write(const fs::path& path, const std::string& text) {
    std::ofstream out(path);
    if (!(out << text).flush()) throw std::runtime_error("cannot write " + path.string());
}
void dependencies(const fs::path& root, const Json& data, CompileOptions& opts,
                  std::set<std::string> visiting = {}) {
    if (!data.contains("dependencies")) return;
    if (visiting.size() >= 64) throw std::runtime_error("dependency graph too deep");
    visiting.insert(data.at("name").get<std::string>());
    for (auto& [name, dir] : data.at("dependencies").items()) {
        if (visiting.contains(name)) throw std::runtime_error("cyclic local dependency: " + name);
        auto path = fs::weakly_canonical(root / dir.get<std::string>());
        auto dep = read(path);
        auto entry = fs::weakly_canonical(path / dep.at("entry").get<std::string>());
        if (dep.at("name") != name || !fs::is_regular_file(entry))
            throw std::runtime_error("invalid local package " + name + " at " + path.string());
        auto [it, added] = opts.packages.emplace(name, entry);
        if (!added) {
            if (it->second != entry)
                throw std::runtime_error("conflicting local packages named " + name);
            continue;
        }
        dependencies(path, dep, opts, visiting);
    }
}
} // namespace
Paths paths() {
    auto installed = [](const fs::path& prefix) {
        auto lib = prefix / ROOK_LIBDIR;
        auto data = prefix / ROOK_DATADIR;
        auto platform = fs::path(ROOK_PLATFORM).filename();
        return Paths{prefix / "include",
                     lib / "libcastle_runtime.a",
                     data / "rook",
                     platform.empty() ? fs::path{} : lib / platform,
                     {},
                     data / "rook-templates/game.rook"};
    };
    if (auto* home = std::getenv("ROOK_HOME"); home && *home) return installed(home);
    std::error_code ec;
    auto exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && exe.parent_path() != fs::path(ROOK_BUILD_DIR))
        return installed(exe.parent_path().parent_path());
    return {ROOK_VM_INCLUDE, ROOK_RUNTIME,       fs::path(ROOK_SOURCE_DIR) / "lib",
            ROOK_PLATFORM,   ROOK_EXTRA_MODULES, ROOK_GAME_TEMPLATE};
}
Project project(fs::path input) {
    input = fs::absolute(input).lexically_normal();
    bool dir = fs::is_directory(input);
    auto root = dir ? input : input.parent_path();
    if (!dir && input.extension() == ".rbc") return {root, input, input.stem().string(), {}};
    if (!dir) {
        for (auto path = root;; path = path.parent_path()) {
            if (fs::is_regular_file(path / "rook.json")) {
                root = path;
                break;
            }
            if (path == path.root_path()) break;
        }
    }
    Project proj{root, input, input.stem().string(), {}};
    if (fs::is_regular_file(root / "rook.json")) {
        auto data = read(root);
        if (dir || input.filename() == "rook.json") {
            proj.name = data.at("name");
            proj.entry = root / data.at("entry").get<std::string>();
        }
        dependencies(root, data, proj.opts);
    } else if (dir) {
        proj.entry = root / "main.rook";
        proj.name = "main";
    }
    auto sdk = paths();
    proj.opts.roots = {root / "src", root, sdk.lib};
    if (!sdk.extraModules.empty()) proj.opts.roots.push_back(sdk.extraModules);
    return proj;
}
void init(const fs::path& dir, const std::string& kind) {
    if (fs::exists(dir) && !fs::is_empty(dir))
        throw std::runtime_error("project directory must be empty");
    auto name = fs::weakly_canonical(fs::absolute(dir)).filename().string();
    if (name.empty()) name = "game";
    for (auto& c : name)
        if (!std::isalnum((unsigned char)c)) c = '_';
    if (std::isdigit((unsigned char)name[0])) name = "_" + name;
    std::string gameTemplate;
    if (kind == "--game") {
        std::ifstream input(paths().gameTemplate);
        if (!input || !std::getline(input, gameTemplate, '\0'))
            throw std::runtime_error(
                "game template unavailable. Use the Rook CLI from the Castrel Engine SDK");
    }
    std::string entry = kind == "--lib" ? "src/lib.rook" : "src/main.rook";
    Json data = {{"name", name}, {"entry", entry}, {"dependencies", Json::object()}};
    fs::create_directories(dir / "src");
    write(dir / ".gitignore", "/out/\n");
    write(dir / "rook.json", data.dump(2) + "\n");
    if (kind == "--game") {
        fs::create_directories(dir / "assets");
        write(dir / entry, gameTemplate);
    } else {
        bool library = kind == "--lib";
        auto message = library ? "Hello from " + name + "!" : "Hello, Rook!";
        std::string code = library ? "" : "private ";
        code += "fn greeting() -> String { return \"" + message + "\" }\n";
        if (!library) code += "\nfn main() { print(greeting()) }\n";
        code += "\ntest \"greeting\" { assert(greeting() == \"" + message +
                "\", \"unexpected message\") }\n";
        write(dir / entry, code);
    }
    std::cout << "Created " << name << " in " << dir.string() << "\n";
}
void packages(const std::string& cmd, const std::string& arg) {
    auto root = fs::current_path();
    auto data = read(root);
    if (!data.contains("dependencies")) data["dependencies"] = Json::object();
    auto& deps = data["dependencies"];
    if (cmd == "list") {
        for (auto& [name, path] : deps.items())
            std::cout << name << " " << path.get<std::string>() << "\n";
        return;
    }
    if (cmd == "add") {
        auto path = fs::canonical(arg);
        auto pkg = read(path);
        std::string name = pkg.at("name");
        if (path == root || name == data.at("name").get<std::string>())
            throw std::runtime_error("cannot depend on self");
        if (deps.contains(name)) throw std::runtime_error("package already exists: " + name);
        deps[name] = fs::relative(path, root).generic_string();
    } else if (!deps.erase(arg))
        throw std::runtime_error("unknown dependency: " + arg);
    CompileOptions opts;
    dependencies(root, data, opts);
    auto tmp = root / "rook.json.tmp";
    if (fs::exists(tmp)) throw std::runtime_error("file exists: " + tmp.string());
    write(tmp, data.dump(2) + "\n");
    fs::rename(tmp, root / "rook.json");
}
} // namespace rook::cli
