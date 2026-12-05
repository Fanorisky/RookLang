#include "project.hpp"
#include "assets.hpp"
#include "plugins.hpp"
#include "rook/host.hpp"
#include "pkg/Cache.hpp"
#include "pkg/Diagnostics.hpp"
#include "pkg/Locator.hpp"
#include "pkg/Manager.hpp"
#include "pkg/Manifest.hpp"
#include "pkg/Registry.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace rook::cli {
using Json = nlohmann::ordered_json;
namespace {
void write(const fs::path& path, const std::string& text) {
    std::ofstream out(path);
    if (!(out << text).flush()) throw std::runtime_error("cannot write " + path.string());
}

fs::path sdkRegistry() {
    const auto lib = paths().lib;
    const auto source = fs::path(ROOK_SOURCE_DIR);
    return (lib == source / "lib" ? source : lib) / "registry";
}

pkg::ManagerOptions makeManagerOptions(bool offline, bool frozen, bool cacheOnlyNoFetch = false) {
    pkg::ManagerOptions opts;
    opts.offline = offline;
    opts.frozen = frozen;
    opts.cacheOnlyNoFetch = cacheOnlyNoFetch;
    opts.sdkRoots = sdkRoots();
    opts.bundles = sdkRegistry() / "bundles";
    return opts;
}

fs::path findProjectRootForCommand() {
    auto cwd = fs::current_path();
    for (auto path = cwd;; path = path.parent_path()) {
        if (fs::is_regular_file(path / "rook.json")) return path;
        if (path == path.root_path()) break;
    }
    return cwd;
}
} // namespace

namespace {
Paths sdkPaths() {
    auto installed = [](const fs::path& prefix) {
        auto lib = prefix / ROOK_LIBDIR;
        auto data = prefix / ROOK_DATADIR;
        auto platform = fs::path(ROOK_PLATFORM).filename();
        return Paths{prefix / "include",
                     lib / "libcastle_runtime.a",
                     data / "rook",
                     platform.empty() ? fs::path{} : lib / platform,
                     {},
                     data / "rook-templates/game.rook",
                     prefix / ROOK_BINDIR};
    };
    if (auto* home = std::getenv("ROOK_HOME"); home && *home) return installed(home);
    std::error_code ec;
    auto exe = host::executablePath(ec);
    if (!ec && fs::weakly_canonical(exe.parent_path()) != fs::weakly_canonical(ROOK_BUILD_DIR)) {
        auto prefix = installed(exe.parent_path().parent_path());
        if (fs::is_directory(prefix.lib)) return prefix;
    }
    return {ROOK_VM_INCLUDE, ROOK_RUNTIME,       fs::path(ROOK_SOURCE_DIR) / "lib",
            ROOK_PLATFORM,   ROOK_EXTRA_MODULES, ROOK_GAME_TEMPLATE,
            ROOK_PLATFORM_TOOLS};
}
} // namespace

Paths paths() {
    // An override lets SDK builds and tests supply platform tools.
    auto sdk = sdkPaths();
    if (auto* tools = std::getenv("ROOK_PLATFORM_TOOLS"); tools && *tools) sdk.platforms = tools;
    return sdk;
}

std::vector<fs::path> sdkRoots() {
    auto sdk = paths();
    std::vector<fs::path> roots;
    if (!sdk.lib.empty()) roots.push_back(sdk.lib);
    if (!sdk.extraModules.empty()) roots.push_back(sdk.extraModules);
    return roots;
}

Project project(fs::path input) {
    // Detect if called without flags (default CLI or LSP).
    // Note: normal CLI commands call project(input, pkgOpts) directly;
    // lsp.cpp calls project(file) with 1 arg, so cacheOnlyNoFetch = true prevents LSP
    // from ever blocking on remote Git network calls!
    ProjectOptions opts;
    opts.cacheOnlyNoFetch = true;
    return project(std::move(input), opts);
}

Project project(fs::path input, const ProjectOptions& pkgOpts) {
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

    auto sdk = sdkRoots();
    Project proj{root, input, input.stem().string(), {}};
    if (fs::is_regular_file(root / "rook.json")) {
        try {
            pkg::PackageManager mgr(
                makeManagerOptions(pkgOpts.offline, pkgOpts.frozen, pkgOpts.cacheOnlyNoFetch));
            auto graph = mgr.resolveProject(root, false);
            if (dir || input.filename() == "rook.json") {
                proj.name = graph.rootManifest.name;
                proj.entry = graph.rootManifest.validateEntryOnDisk(root);
            }
            graph.populateCompileOptions(proj.opts, sdk);
            proj.plugins = std::move(graph.native);
            proj.version = graph.rootManifest.versionRaw.value_or("");
            proj.platforms = graph.rootManifest.platforms;
            if (!graph.rootManifest.assets.empty()) proj.packing = graph.rootManifest.assets;
        } catch (const std::exception&) {
            if (!pkgOpts.partial) throw;
            proj.opts.sdkRoots = sdk;
        }
    } else {
        if (dir) {
            proj.entry = root / "main.rook";
            proj.name = "main";
        }
        proj.opts.sdkRoots = sdk;
    }

    proj.opts.roots = {root / "src", root};
    proj.opts.roots.insert(proj.opts.roots.end(), sdk.begin(), sdk.end());
    connectAssets(proj.opts, proj.assets());
    return proj;
}

void init(const fs::path& dir, const std::string& kind) {
    if (fs::exists(dir) && !fs::is_empty(dir))
        throw std::runtime_error("project directory must be empty");
    auto rawBase = fs::weakly_canonical(fs::absolute(dir)).filename().string();
    const bool plugin = kind == "--plugin";
    const bool library = kind == "--lib" || plugin;
    std::string name;
    if (library) {
        name = rawBase.empty() ? "lib" : pkg::deriveLibraryName(rawBase);
    } else {
        name = rawBase.empty() ? "game" : rawBase;
        for (auto& c : name)
            if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
        if (std::isdigit(static_cast<unsigned char>(name[0]))) name = "_" + name;
        if (pkg::isReservedRookKeyword(name)) name += "_app";
    }

    std::string gameTemplate;
    if (kind == "--game") {
        std::ifstream input(paths().gameTemplate);
        if (!input || !std::getline(input, gameTemplate, '\0'))
            throw std::runtime_error(
                "game template unavailable. Use the Rook CLI from the Castrel Engine SDK");
    }

    std::string entry = library ? "src/lib.rook" : "src/main.rook";
    Json data = Json::object();
    data["name"] = name;
    if (library) {
        data["version"] = "1.0.0";
        data["type"] = "library";
    }
    data["entry"] = entry;
    data["dependencies"] = Json::object();
    if (plugin) {
        if (name.size() > 96) throw std::runtime_error("plugin id exceeds 96 bytes");
        data["native"] = Json::array({{
            {"id", name}, {"abi", "1.0"}, {"root", "native"},
            {"sources", Json::array({"plugin.c"})}, {"targets", Json::array({hostTarget()})},
            {"linkage", Json::array({"dynamic", "static"})}
        }});
    }

    fs::create_directories(dir / "src");
    write(dir / ".gitignore", "/out/\n");
    write(dir / "rook.json", data.dump(2) + "\n");
    if (plugin) {
        fs::create_directories(dir / "native");
        write(dir / entry, "namespace " + name + "\nextern plugin \"" + name +
                               "\" { fn answer() -> Int }\n"
                               "test \"answer\" { assert(answer() == 42, \"unexpected answer\") }\n");
        write(dir / "native/plugin.c", R"C(#include <rook/plugin.h>
static int32_t ROOK_PLUGIN_CALL answer(void* instance, const RookPluginValueV1* args,
        uint32_t count, RookPluginValueV1* out, RookPluginErrorV1* error) {
    (void)instance; (void)args; (void)error;
    if (count) return 1;
    out->tag = ROOK_PLUGIN_INT;
    out->value.integer = 42;
    return 0;
}
ROOK_PLUGIN_ENTRY()C" + name + R"C() {
    static const RookPluginFunctionV1 exports[] = {
        ROOK_PLUGIN_FUNCTION("answer", "Int()", answer)
    };
    static const RookPluginDescriptorV1 descriptor = {
        ROOK_PLUGIN_HEADER, ")C" + name + R"C(", "1.0.0", 1, exports, NULL, NULL, 0, NULL
    };
    return &descriptor;
}
)C");
    } else if (kind == "--game") {
        fs::create_directories(dir / "assets");
        write(dir / entry, gameTemplate);
    } else {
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

static pkg::Registry registry(bool offline) {
    const auto snapshot = sdkRegistry() / "index.json";
    std::string source = "https://fanorisky.github.io/RookLang/registry.git";
    if (auto* configured = std::getenv("ROOK_REGISTRY"); configured && *configured)
        source = configured;
    if (source.find("://") == source.npos) return pkg::Registry(fs::path(source));
    if (offline) return pkg::Registry(snapshot);

    std::string warning;
    auto text = pkg::PackageCache().fetchCatalog(source, warning);
    if (!warning.empty())
        std::cerr << "warning: cannot update the package registry, using "
                  << (text ? "the last downloaded copy" : "the SDK copy") << " (" << warning
                  << ")\n";
    return text ? pkg::Registry(*text) : pkg::Registry(snapshot);
}

void pkgSearch(const std::string& query, bool offline) {
    registry(offline).search(query, std::cout);
}

void pkgAdd(const std::string& spec, const std::optional<std::string>& alias, bool offline) {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(offline, false));
    try {
        if (spec.starts_with("registry:")) {
            auto index = registry(offline);
            mgr.addRelease(root, index.resolve(std::string_view(spec).substr(9)), alias);
        } else {
            mgr.addDependency(root, spec, alias);
        }
    } catch (const pkg::PkgError& e) {
        throw std::runtime_error(e.format() + "\n\nInstallation aborted.");
    }
}

void pkgRemove(const std::string& aliasOrName) {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(false, false));
    mgr.removeDependency(root, aliasOrName);
}

void pkgList() {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(true, false));
    mgr.listDependencies(root, std::cout);
}

void pkgInstall(bool frozen, bool offline) {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(offline, frozen));
    try {
        auto graph = mgr.install(root);
        std::cout << "Installed " << graph.nodes.size() << " package(s) for "
                  << graph.rootManifest.name << "\n";
    } catch (const pkg::PkgError& e) {
        throw std::runtime_error(e.format() + "\n\nInstallation aborted.");
    }
}

void pkgUpdate(const std::optional<std::string>& alias, bool offline) {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(offline, false));
    try {
        auto graph = mgr.update(root, alias);
        std::cout << "Updated " << graph.nodes.size() << " package(s) for "
                  << graph.rootManifest.name << "\n";
    } catch (const pkg::PkgError& e) {
        throw std::runtime_error(e.format() + "\n\nUpdate aborted.");
    }
}

void pkgTree(bool offline) {
    auto root = findProjectRootForCommand();
    pkg::PackageManager mgr(makeManagerOptions(offline, false));
    mgr.printTree(root, std::cout);
}

void pkgVerify(const fs::path& dir, bool offline) {
    pkg::PackageManager mgr(makeManagerOptions(offline, false));
    mgr.verifyPackage(dir, std::cout);
}

void packages(const std::string& cmd, const std::string& arg) {
    if (cmd == "list") {
        pkgList();
    } else if (cmd == "add") {
        pkgAdd(arg, std::nullopt, false);
    } else if (cmd == "remove") {
        pkgRemove(arg);
    } else {
        throw std::runtime_error("unknown package command: " + cmd);
    }
}
} // namespace rook::cli
