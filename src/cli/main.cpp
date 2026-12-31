#include "assets.hpp"
#include "platform.hpp"
#include "plugins.hpp"
#include "upgrade.hpp"
#include "watch.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <optional>
#include <set>

namespace rook::cli {
namespace {
// Platforms can read ROOK_RUN to offer tools for developers, and ROOK_WATCH to reload assets.
void announce(const char* name) {
#if defined(_WIN32)
    _putenv_s(name, "1");
#else
    setenv(name, "1", 1);
#endif
}
void usage() {
    std::cout << R"(Rook )" << ROOK_VERSION << R"( / CastleVM
  rook new DIR [--game | --lib | --plugin]  Create an app, game, library or native plugin
  rook stage-plugins [DIR] -o DIR --target TUPLE --trust-plugins   Stage static CMake inputs
  rook host-target                     Print the native host target tuple
  rook search [QUERY] [--offline]      Search the package registry
  rook add SPEC [--as ALIAS] [--offline]   Add registry:NAME@VERSION, GitHub or local library
  rook remove ALIAS                    Remove a dependency from rook.json
  rook list                            List direct dependencies
  rook install [--frozen] [--offline]  Fetch and verify locked dependencies
  rook update [ALIAS] [--offline]      Update dependencies within constraints
  rook tree [--offline]                Display resolved transitive dependency graph
  rook package verify [DIR] [--offline]    Verify a publishable Rook library
  rook check [FILE | DIR] [--frozen] [--offline]   Type-check source
  rook test [FILE | DIR] [--filter TEXT] [--limit N] [--frames N] [--frozen] [--offline]
  rook fmt [FILE | DIR]... [--check]   Format source, or list files that need it
  rook expand [FILE | DIR] [--type NAME]   Print the code that libraries generate
  rook doc [FILE | DIR] [-o DIR] [--frozen] [--offline]   Write HTML documentation
  rook run [FILE | DIR] [options]      Compile and run (also accepts .rbc)
  rook debug [FILE | DIR] [options]    Open the line debugger (--json for editors)
  rook build [FILE | DIR] [-o FILE] [--native] [--frozen] [--offline]
  rook build [DIR] --target PLATFORM [--release] [-o FILE] [-- ARG...]
  rook run [DIR] --target PLATFORM [--release] [-- ARG...]   Run on a device or in a browser
  rook test [DIR] --target PLATFORM [--filter TEXT] [-- ARG...]
  rook doctor [PLATFORM]               Check the tools a platform needs
  rook bundle [FILE | DIR] -o DIR [--bytecode] [--loose | --patch PAK] [--frozen] [--offline]
  rook emit-c [FILE | DIR] [-o FILE] [--frozen] [--offline]
  rook disasm [FILE | DIR] [--frozen] [--offline]
  rook api                             List built-in functions
  rook lsp                             Language server on stdin/stdout
  rook upgrade [--check | --version X.Y.Z]   Install the newest or the named version
  rook upgrade --notify on|off         Mention new versions (default: on)

Native build and bundle options: --link OBJ -O2 (default) -O3 --lto --cpu-native
Native plugins: --trust-plugins [--prebuilt]   Allow trusted native builds or loading
Direct loading: --plugin FILE --trust-plugins   Explicit library for run, debug or test
Run options: --watch --profile --limit N --interpret --headless --frames N --assets DIR
             --input REPLAY --screenshot FILE.png --renderer NAME --render-stats
             --frozen --offline [-- ARG...]
Without a file, Rook looks for rook.json, main.rk or main.rook in the current directory.
)";
}
void api() {
    for (auto& b : builtins()) {
        if (b.internal()) continue;
        std::cout << "fn " << b.name << "(";
        for (size_t i = 0; i < b.params.size(); ++i)
            std::cout << (i ? ", " : "") << b.params[i];
        std::cout << ") -> " << b.result << "\n";
    }
}
std::string laidOut(const Expansion& expansion) {
    if (expansion.type.empty()) return rook::format(expansion.path, expansion.code);
    std::istringstream lines(rook::format(expansion.path, "class Generated {\n" + expansion.code + "\n}"));
    std::string result, line;
    std::getline(lines, line);
    while (std::getline(lines, line))
        if (line != "}") result += line.substr(std::min<size_t>(4, line.size())) + "\n";
    return result;
}
int expand(Project& proj, const std::string& type) {
    size_t shown = 0;
    proj.opts.requireMain = false;
    proj.opts.expansion = [&](const Expansion& code) {
        if (!type.empty() && code.type != type) return;
        auto path = fs::path(code.path).lexically_relative(proj.root).generic_string();
        std::cout << (shown++ ? "\n" : "") << "// " << path << ":" << code.loc.line << " "
                  << code.annotation << (code.type.empty() ? "" : " " + code.type) << "\n"
                  << laidOut(code);
    };
    compile(proj.entry, proj.opts);
    if (!shown)
        throw std::runtime_error(type.empty() ? "no library generates code for this program"
                                              : "no library generates code for the type " + type);
    return 0;
}
// A loose source file may belong to assets elsewhere.
bool checksAssets(const Project& proj, const fs::path& directory) {
    return fs::is_directory(directory) || fs::is_regular_file(proj.root / "rook.json");
}
int runTests(Project proj, const std::string& filter, const std::vector<std::string>& flags,
             const PluginOptions& plugins, bool offline) {
    if (proj.entry.extension() == ".rbc") throw std::runtime_error("test requires Rook source");
    const bool platform = isPlatform(plugins.target);
    Options options;
    options.assets = proj.assets();
    options.headless = true;
    options.limit = 10000000;
    if (!platform) parseOptions(options, flags);

    std::vector<TestCase> tests;
    proj.opts.requireMain = false;
    proj.opts.test = [&](const TestCase& t) {
        if (t.name.find(filter) != std::string::npos) tests.push_back(t);
    };
    AssetLog named;
    named.collect(proj.opts);
    WarningLog warnings;
    warnings.collect(proj.opts);
    auto program = compile(proj.entry, proj.opts);
    warnings.print(program);
    if (checksAssets(proj, options.assets)) named.require(proj, program, options.assets);
    auto root = fs::weakly_canonical(proj.root);
    std::vector<std::pair<std::string, int>> cases;
    for (auto& test : tests) {
        auto path = fs::path(program.files.at(test.loc.file)).lexically_relative(root);
        if (test.loc.file != 0 && (path.empty() || *path.begin() == "..")) continue;
        cases.emplace_back(path.generic_string() + ":" + std::to_string(test.loc.line) + " " + test.name,
                           test.function);
    }
    if (cases.empty()) throw std::runtime_error("no matching tests in " + proj.entry.string());
    if (platform) {
        PlatformOptions target;
        target.offline = offline;
        target.trusted = plugins.trusted;
        if (!flags.empty()) target.args.assign(flags.begin() + 1, flags.end());
        program.entry = cases[0].second;
        target.tests = std::move(cases);
        return runPlatform("run", plugins.target, proj, program, target);
    }
    preparePlugins(proj, program, plugins, &options, nullptr);
    int passed = 0, failed = 0;
    for (auto& [label, function] : cases) {
        program.entry = function;
        try {
            VM vm(program, options);
            vm.run();
            ++passed;
            std::cout << "PASS " << label << "\n";
        } catch (const std::exception& e) {
            ++failed;
            std::cerr << "FAIL " << label << "\n" << e.what() << "\n";
        }
    }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
int execute(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
        usage();
        return 0;
    }
    auto cmd = args.front();
    if (cmd == "--version" || cmd == "version") {
        std::cout << "Rook " << ROOK_VERSION << " / CastleVM RBC " << bytecodeVersion << "\n";
        if (std::string_view(ROOK_PRODUCT_TITLE) != "Rook")
            std::cout << ROOK_PRODUCT_TITLE " " ROOK_PRODUCT_VERSION "\n";
        return 0;
    }
    if (cmd == "lsp") return lsp();
    if (cmd == "upgrade") return upgrade(args);
    if (cmd == "fmt") return formatFiles({args.begin() + 1, args.end()});
    if (cmd == "host-target" && args.size() == 1) {
        std::cout << hostTarget() << "\n";
        return 0;
    }
    if (cmd == "doctor") {
        if (args.size() > 2 || (args.size() == 2 && !isPlatform(args[1])))
            throw std::runtime_error("usage: rook doctor [PLATFORM]");
        return doctor(args.size() == 2 ? args[1] : "");
    }
    if (cmd == "api") {
        api();
        return 0;
    }
    if (cmd == "new") {
        if (args.size() < 2 || args.size() > 3 ||
            (args.size() == 3 && args[2] != "--game" && args[2] != "--lib" && args[2] != "--plugin"))
            throw std::runtime_error("usage: rook new DIR [--game | --lib | --plugin]");
        init(args[1], args.size() == 3 ? args[2] : "");
        return 0;
    }
    if (cmd == "search") {
        std::optional<std::string> query;
        bool offline = false;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--offline") {
                offline = true;
                continue;
            }
            if (query || args[i].starts_with("-"))
                throw std::runtime_error("usage: rook search [QUERY] [--offline]");
            query = args[i];
        }
        pkgSearch(query.value_or(""), offline);
        return 0;
    }
    if (cmd == "add") {
        std::string spec;
        std::optional<std::string> alias;
        bool offline = false;
        for (size_t i = 1; i < args.size(); ++i) {
            const auto& s = args[i];
            if (s == "--offline") {
                offline = true;
            } else if (s == "--as") {
                if (++i >= args.size()) throw std::runtime_error("missing value for --as");
                alias = args[i];
            } else if (!s.starts_with("-") && spec.empty()) {
                spec = s;
            } else {
                throw std::runtime_error("usage: rook add SPEC [--as ALIAS] [--offline]");
            }
        }
        if (spec.empty()) throw std::runtime_error("usage: rook add SPEC [--as ALIAS] [--offline]");
        pkgAdd(spec, alias, offline);
        return 0;
    }
    if (cmd == "remove") {
        if (args.size() != 2 || args[1].starts_with("-"))
            throw std::runtime_error("usage: rook remove ALIAS");
        pkgRemove(args[1]);
        return 0;
    }
    if (cmd == "list") {
        if (args.size() != 1) throw std::runtime_error("usage: rook list");
        pkgList();
        return 0;
    }
    if (cmd == "install") {
        bool frozen = false, offline = false;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--frozen")
                frozen = true;
            else if (args[i] == "--offline")
                offline = true;
            else
                throw std::runtime_error("usage: rook install [--frozen] [--offline]");
        }
        pkgInstall(frozen, offline);
        return 0;
    }
    if (cmd == "update") {
        std::optional<std::string> targetAlias;
        bool offline = false;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--offline") {
                offline = true;
            } else if (!args[i].starts_with("-") && !targetAlias.has_value()) {
                targetAlias = args[i];
            } else {
                throw std::runtime_error("usage: rook update [ALIAS] [--offline]");
            }
        }
        pkgUpdate(targetAlias, offline);
        return 0;
    }
    if (cmd == "tree") {
        bool offline = false;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--offline")
                offline = true;
            else
                throw std::runtime_error("usage: rook tree [--offline]");
        }
        pkgTree(offline);
        return 0;
    }
    if (cmd == "package") {
        if (args.size() < 2 || args[1] != "verify")
            throw std::runtime_error("usage: rook package verify [DIR] [--offline]");
        fs::path dir;
        bool offline = false;
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--offline") {
                offline = true;
            } else if (!args[i].starts_with("-") && dir.empty()) {
                dir = args[i];
            } else {
                throw std::runtime_error("usage: rook package verify [DIR] [--offline]");
            }
        }
        if (dir.empty()) dir = ".";
        pkgVerify(dir, offline);
        return 0;
    }

    bool run = cmd == "run" || cmd == "debug", bundle = cmd == "bundle", build = cmd == "build";
    bool testing = cmd == "test";
    bool staging = cmd == "stage-plugins";
    PluginOptions plugins;
    std::string filter, typeName;
    if (!testing && !run && !build && !bundle && cmd != "check" && cmd != "disasm" &&
        cmd != "emit-c" && cmd != "doc" && cmd != "expand" && !staging)
        throw std::runtime_error("unknown command '" + cmd + "', see rook --help");
    fs::path input, output;
    NativeOptions nativeOptions;
    ProjectOptions projOpts;
    std::string nativeFlag;
    bool native = bundle, watch = false, release = false, loose = false, player = false;
    fs::path patch;
    std::vector<std::string> runtime;
    for (size_t i = 1; i < args.size(); ++i) {
        auto& s = args[i];
        auto next = [&]() -> const std::string& {
            if (++i >= args.size()) throw std::runtime_error("missing value for " + s);
            return args[i];
        };
        if ((run || testing || build) && s == "--") {
            runtime.insert(runtime.end(), args.begin() + i, args.end());
            break;
        }
        if (s == "--offline")
            projOpts.offline = true;
        else if (s == "--frozen")
            projOpts.frozen = true;
        else if (s == "--trust-plugins") {
            plugins.trusted = true;
            if (testing || run) runtime.push_back(s);
        } else if (s == "--prebuilt")
            plugins.prebuilt = true;
        else if (bundle && s == "--loose")
            loose = true;
        else if (bundle && s == "--bytecode")
            player = true;
        else if (bundle && s == "--patch")
            patch = next();
        else if (s == "--target")
            plugins.target = next();
        else if ((testing || run) && s == "--plugin") {
            runtime.push_back(s);
            runtime.push_back(next());
        } else if (cmd == "expand" && s == "--type")
            typeName = next();
        else if (testing && s == "--filter")
            filter = next();
        else if ((testing || run) && (s == "--limit" || s == "--frames" || s == "--input" ||
                                      s == "--assets" || s == "--renderer")) {
            runtime.push_back(s);
            runtime.push_back(next());
        } else if (run && s == "--watch")
            watch = true;
        else if ((run || build) && s == "--release")
            release = true;
        else if ((build || run) && s == "--native")
            native = true;
        else if ((build || bundle) && (s == "--link" || s == "-O2" || s == "-O3" || s == "--lto" ||
                                       s == "--cpu-native")) {
            nativeFlag = s;
            if (s == "--link")
                nativeOptions.objects.emplace_back(next());
            else if (s == "--lto")
                nativeOptions.lto = true;
            else if (s == "--cpu-native")
                nativeOptions.cpuNative = true;
            else
                nativeOptions.optimizeMore = s == "-O3";
        } else if ((build || bundle || cmd == "emit-c" || cmd == "doc" || staging) && s == "-o")
            output = next();
        else if ((run && (s == "--profile" || s == "--interpret" || s == "--headless")) ||
                 ((run || testing) && s == "--render-stats") || (cmd == "debug" && s == "--json"))
            runtime.push_back(s);
        else if (run && s == "--screenshot") {
            runtime.push_back(s);
            runtime.push_back(next());
        } else if (!s.starts_with("-") && input.empty())
            input = s;
        else
            throw std::runtime_error("unexpected argument: " + s);
    }
    const bool platform = isPlatform(plugins.target);
    if (platform) {
        if (cmd != "build" && cmd != "run" && !testing)
            throw std::runtime_error("--target " + plugins.target + " requires build, run or test");
        const auto own = std::ranges::find(runtime, "--");
        runtime.erase(std::remove(runtime.begin(), own, "--trust-plugins"), own);
        if (plugins.prebuilt || !nativeOptions.objects.empty() || nativeOptions.lto ||
            nativeOptions.cpuNative || (!runtime.empty() && runtime[0] != "--"))
            throw std::runtime_error("option not supported with --target " + plugins.target);
    } else {
        if (release) throw std::runtime_error("--release requires --target PLATFORM");
        if (run && native) throw std::runtime_error("run --native requires --target PLATFORM");
        if (build && !runtime.empty()) throw std::runtime_error("unexpected argument: --");
    }
    if (player) {
        native = false;
        if (plugins.prebuilt) throw std::runtime_error("--prebuilt requires a bundle without --bytecode");
        if (!nativeFlag.empty()) throw std::runtime_error(nativeFlag + " requires a bundle without --bytecode");
    }
    if (!nativeFlag.empty() && !native) throw std::runtime_error(nativeFlag + " requires --native");
    if (staging && (plugins.target.empty() || output.empty()))
        throw std::runtime_error("stage-plugins requires --target TUPLE and -o DIR");
    if (!staging && !platform && !plugins.target.empty() && plugins.target != hostTarget() && cmd != "check")
        throw std::runtime_error("unsupported cross target for this command, use stage-plugins with Castrel");
    if (input.empty()) input = ".";
    Project proj = project(input, projOpts);
    if (testing) return runTests(std::move(proj), filter, runtime, plugins, projOpts.offline);
    if (cmd == "doc") return writeDocs(proj, output);
    proj.opts.requireMain = cmd != "check";
    auto shown = proj.assets();
    if (run && !platform)
        for (size_t i = 0; i + 1 < runtime.size() && runtime[i] != "--"; ++i)
            if (runtime[i] == "--assets") shown = runtime[i + 1];
    connectAssets(proj.opts, shown);
    if (cmd == "expand") return expand(proj, typeName);
    Program p;
    std::optional<Watcher> watcher;
    AssetLog named;
    if (cmd != "disasm" && cmd != "emit-c" && !staging) named.collect(proj.opts);
    WarningLog warnings;
    if (cmd != "disasm" && cmd != "emit-c" && !staging) warnings.collect(proj.opts, run);
    bool bytecode = proj.entry.extension() == ".rbc";
    if (bytecode) {
        std::ifstream in(proj.entry, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + proj.entry.string());
        p = load(in);
    } else if (watch) {
        watcher.emplace(proj.entry, proj.opts, std::chrono::milliseconds(150), true);
        p = watcher->start();
    } else
        p = compile(proj.entry, proj.opts);
    if (!checksAssets(proj, shown)) named.uses.clear();
    if (!bytecode) warnings.print(p);
    if ((bundle || platform) && !bytecode) proj.unused = named.unused(p, shown);
    if (run)
        named.warn(proj, p, shown);
    else
        named.require(proj, p, shown);
    auto refresh = [&](std::optional<Program> next) {
        if (next) warnings.print(*next);
        if (next && checksAssets(proj, shown)) named.warn(proj, *next, shown);
        named.uses.clear();
        return next;
    };
    if (platform) {
        PlatformOptions options{release, output, {}, projOpts.offline, native,
                                nativeOptions.optimizeMore, plugins.trusted, {}};
        if (watch && native) throw std::runtime_error("--watch reloads bytecode, so leave out --native");
        if (watcher) options.update = [&] { return refresh(watcher->pollRemote()); };
        else if (watch) throw std::runtime_error("--watch requires Rook source");
        if (!runtime.empty()) options.args.assign(runtime.begin() + 1, runtime.end());
        return runPlatform(cmd, plugins.target, proj, p, options);
    }
    if (staging) {
        stagePlugins(selectedPlugins(proj, p, plugins, true), fs::absolute(output), plugins, true);
        return 0;
    }
    if (cmd == "check") {
        if (!plugins.target.empty()) selectedPlugins(proj, p, plugins, true);
        std::cout << "OK: " << proj.entry.string() << "\n";
        return 0;
    }
    if (cmd == "disasm") {
        disassemble(p, std::cout);
        return 0;
    }
    const auto assets = bytecode ? defaultAssets(proj.entry) : proj.assets();
    if (run) {
        Options opts;
        opts.debug = cmd == "debug";
        opts.assets = assets;
        parseOptions(opts, runtime);
        preparePlugins(proj, p, plugins, &opts, nullptr);
        if (watch && bytecode) throw std::runtime_error("--watch requires Rook source");
        announce("ROOK_RUN");
        if (watch) announce("ROOK_WATCH");
        VM vm(std::move(p), opts);
        if (watch) vm.watch([&] { return refresh(watcher->poll(vm)); });
        return vm.run();
    }
    if (native) preparePlugins(proj, p, plugins, nullptr, &nativeOptions);
    if (bundle) {
        if (output.empty()) throw std::runtime_error("bundle requires -o DIR");
        if (loose && !patch.empty()) throw std::runtime_error("--loose and --patch exclude each other");
        if (!patch.empty() && !fs::is_regular_file(patch))
            throw std::runtime_error("cannot read " + patch.string());
        if (fs::exists(output) && !fs::is_empty(output))
            throw std::runtime_error("bundle directory must be empty");
        if (fs::is_directory(assets)) {
            if (proj.name == "assets")
                throw std::runtime_error("executable name conflicts with bundle assets directory");
            auto rel = fs::weakly_canonical(fs::absolute(output))
                           .lexically_relative(fs::canonical(assets));
            if (rel.empty() || *rel.begin() != "..")
                throw std::runtime_error("bundle must be outside assets");
        }
        if (proj.name == "lib") throw std::runtime_error("executable name conflicts with bundle library directory");
        fs::create_directories(output);
        output /= proj.name;
    }
    if (output.empty())
        output = proj.root / "out" / (proj.name + (native ? "" : cmd == "emit-c" ? ".c" : ".rbc"));
    if (fs::exists(output)) {
        if (!fs::is_regular_file(output) || fs::equivalent(proj.entry, output))
            throw std::runtime_error("invalid output: " + output.string());
        for (auto& file : p.files)
            if (fs::exists(file) && fs::equivalent(file, output))
                throw std::runtime_error("refusing to overwrite source");
    }
    fs::create_directories(fs::absolute(output).parent_path());
    if (native || player) {
        if (player)
            writePlayer(proj, std::move(p), output);
        else {
            nativeOptions.portable = bundle;
            buildNative(p, output, nativeOptions);
            if (bundle) copyLibraries(output);
        }
        if (bundle && (fs::is_directory(assets) || !patch.empty())) {
            if (loose || !packAssets(proj, assets, output.parent_path(), patch)) {
                if (!patch.empty()) throw std::runtime_error("--patch requires an SDK that packs assets");
                fs::copy(assets, output.parent_path() / "assets",
                         fs::copy_options::recursive | fs::copy_options::skip_symlinks);
            }
        }
    } else {
        std::ofstream out(output, std::ios::binary);
        if (cmd == "emit-c")
            emitC(p, out);
        else
            save(p, out);
        out.close();
        if (!out) throw std::runtime_error("cannot write " + output.string());
    }
    std::cout << output.string() << "\n";
    return 0;
}
} // namespace
} // namespace rook::cli
int main(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    int status = 1;
    try {
        rook::cli::refreshLatest(command);
        status = rook::cli::execute(argc, argv);
        rook::cli::announceLatest(command);
    } catch (const rook::Diagnostic& e) {
        std::cerr << e.what() << "\n";
        if (!e.from.empty())
            std::cerr << e.from << ":" << e.fromLoc.line << ":" << e.fromLoc.column
                      << ": note: requested here\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
    }
    return status;
}
