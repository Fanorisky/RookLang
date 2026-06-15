#include "plugins.hpp"
#include "links.hpp"
#include "pkg/Cache.hpp"
#include "rook/plugin_contract.hpp"
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include "os.hpp"
#include <sys/stat.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rook::cli {
std::string hostTarget() {
#if defined(__x86_64__)
    const std::string cpu = "x86_64";
#elif defined(__aarch64__)
    const std::string cpu = "aarch64";
#else
    const std::string cpu = "unknown";
#endif
#if defined(__CYGWIN__)
    return cpu + "-windows-cygwin";
#elif defined(_WIN32)
    return cpu + "-windows-gnu";
#elif defined(__APPLE__)
    return cpu + "-apple-darwin";
#elif defined(__linux__) && defined(__GLIBC__)
    return cpu + "-linux-gnu";
#else
    return "unsupported-host";
#endif
}

namespace {
const std::set<std::string> supported = {
    "x86_64-linux-gnu",         "aarch64-linux-gnu",      "x86_64-windows-gnu",
    "x86_64-windows-cygwin",
    "x86_64-apple-darwin",      "aarch64-apple-darwin",   "wasm32-web-emscripten",
    "aarch64-android-bionic28", "armv7-android-bionic28", "x86_64-android-bionic28"};

std::string mode(bool linked) {
    return linked ? "static" : "dynamic";
}
std::string target(const PluginOptions& opts) {
    return opts.target.empty() ? hostTarget() : opts.target;
}
// Test the compiler's built-in macros, not the architecture of the staging host.
// This also catches desktop ARM compilers passed to an Android staging tree.
void checkToolchain(std::ostream& cmake, const std::string& target) {
    std::string cpu = target.substr(0, target.find('-'));
    std::string arch =
        cpu == "armv7" ? "defined(__arm__) && __ARM_ARCH == 7" : "defined(__" + cpu + "__)";
    std::string os;
    if (target.ends_with("bionic28"))
        os = "defined(__ANDROID__) && defined(__BIONIC__) && __ANDROID_API__ == 28";
    else if (target.ends_with("emscripten"))
        os = "defined(__EMSCRIPTEN__)";
    else if (target.ends_with("windows-gnu"))
        os = "defined(_WIN32) && !defined(__CYGWIN__)";
    else if (target.ends_with("cygwin"))
        os = "defined(__CYGWIN__)";
    else if (target.ends_with("darwin"))
        os = "defined(__APPLE__) && defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__)";
    else
        os = "defined(__linux__) && defined(__GLIBC__)";
    cmake << "include(CheckSourceCompiles)\n"
             "foreach(lang IN ITEMS C CXX)\n"
             "  unset(ROOK_COMPONENT_${lang}_MATCH CACHE)\n"
             "  check_source_compiles(${lang} [=[\n#include <stdint.h>\n#if !("
          << arch << " && " << os << ")\n#error incompatible compiler target\n#endif\n"
          << "int main(void) { return 0; }\n]=] ROOK_COMPONENT_${lang}_MATCH)\n"
             "  if(NOT ROOK_COMPONENT_${lang}_MATCH)\n"
             "    message(FATAL_ERROR \"Expected plugin toolchain for "
          << target << " (${lang})\")\n  endif()\nendforeach()\n";
}
void write(const fs::path& path, const std::string& data) {
    std::ofstream file(path);
    if (!(file << data).flush()) throw std::runtime_error("cannot write " + path.string());
}
std::string compilerIdentity(const std::string& name) {
    auto path = fs::path(name);
    if (!path.has_parent_path()) {
        std::istringstream dirs(compiler("PATH", ""));
#ifdef _WIN32
        constexpr char pathSep = ';';
#else
        constexpr char pathSep = ':';
#endif
        for (std::string dir; std::getline(dirs, dir, pathSep);) {
            auto candidate = fs::path(dir) / path;
            if (fs::is_regular_file(candidate) && !access(candidate.string().c_str(), X_OK)) {
                path = candidate;
                break;
            }
        }
    }
    path = fs::canonical(path);
    return path.string() + ":" + pkg::sha256FileHex(path);
}
std::string artifact(const std::string& name, const std::string& t, bool linked) {
    return name + pkg::nativeExtension(t, linked);
}
} // namespace

namespace {
using Check = std::function<void(const std::string&, const pkg::NativeComponent&)>;
// The components a program calls, with everything they need themselves.
pkg::NativeComponents usedPlugins(const Project& proj, const Program& program, bool all,
                                  const Check& check) {
    pkg::NativeComponents selected;
    std::function<void(const std::string&)> require = [&](const std::string& name) {
        if (selected.contains(name)) return;
        auto it = proj.plugins.find(name);
        if (it == proj.plugins.end()) throw std::runtime_error("missing plugin component " + name);
        check(name, it->second);
        selected.emplace(name, it->second);
        for (auto& [dep, _] : it->second.requiresPlugins)
            require(dep);
    };
    for (auto& fn : program.externals) {
        if (!fn.name.starts_with(plugin::prefix)) continue;
        std::string name(plugin::owner(fn.name));
        // A standalone file may instead be linked or loaded by an embedding host.
        if (proj.plugins.contains(name) || all) require(name);
    }
    return selected;
}
void copyComponent(const std::string& name, const pkg::NativeComponent& c, const fs::path& to) {
    fs::create_directories(to.parent_path());
    if (pkg::hashDirectoryTree(c.directory) != c.integrity)
        throw std::runtime_error("native sources changed before staging: " + name);
    fs::copy(c.directory, to, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
    if (pkg::hashDirectoryTree(to) != c.integrity)
        throw std::runtime_error("native sources changed while staging: " + name);
}
std::string registrationHeader(const pkg::NativeComponents& plugins) {
    std::ostringstream header, registrations, options;
    header << "#pragma once\n#include <rook/castle.h>\n";
    for (auto& [name, c] : plugins) {
        auto symbol = "rook_plugin_" + name + "_v1";
        header << "ROOK_PLUGIN_EXTERN const RookPluginDescriptorV1* ROOK_PLUGIN_CALL " << symbol
               << "(void);\n";
        registrations << "    cv_plugin_static(ctx, \"" << name << "\", \"" << c.version << "\", "
                      << symbol << ");\n";
        options << "    options.plugins.push_back({\"" << name << "\", \"" << c.version
                << "\", {}, " << symbol << "});\n";
    }
    header << "static inline void rook_register_plugins(CvContext* ctx) {\n    (void)ctx;\n"
           << registrations.str() << "}\n#ifdef __cplusplus\n#include <rook/runtime.hpp>\n"
           << "static inline void rook_register_vm_plugins(rook::Options& options) {\n    "
              "(void)options;\n"
           << options.str() << "}\n#endif\n";
    return header.str();
}
} // namespace

pkg::NativeComponents stageSources(const Project& proj, const Program& program,
                                   const fs::path& output) {
    auto components = usedPlugins(proj, program, true, [](auto& name, auto& c) {
        if (!c.linkage.contains("static"))
            throw std::runtime_error("plugin " + name + " cannot be linked into an app");
    });
    for (auto& [name, c] : components)
        copyComponent(name, c, output / "components" / name);
    if (!components.empty())
        write(output / "rook_static_plugins.h", registrationHeader(components));
    return components;
}

pkg::NativeComponents selectedPlugins(const Project& proj, const Program& program,
                                      const PluginOptions& options, bool linked) {
    const auto t = target(options);
    if (!options.target.empty() && !supported.contains(t))
        throw std::runtime_error("unsupported target tuple: " + t);
    return usedPlugins(proj, program, !options.target.empty(), [&](auto& name, auto& c) {
        if (!supported.contains(t) || !c.targets.contains(t) || !c.linkage.contains(mode(linked)) ||
            (!linked && (t.ends_with("bionic28") || t.ends_with("emscripten"))))
            throw std::runtime_error("unsupported target/linkage for plugin " + name + ": " + t +
                                     "/" + mode(linked));
        if (options.prebuilt && !c.prebuilt.contains(t + "/" + mode(linked)))
            throw std::runtime_error("missing pinned prebuilt for " + name + " on " + t + "/" +
                                     mode(linked));
    });
}

void stagePlugins(const pkg::NativeComponents& plugins, const fs::path& output,
                  const PluginOptions& opts, bool linked) {
    if (!plugins.empty() && !opts.trusted)
        throw std::runtime_error("building native plugins requires --trust-plugins");
    const auto t = target(opts);
    if (isLink(output) ||
        (fs::exists(output) && (!fs::is_directory(output) || !fs::is_empty(output))))
        throw std::runtime_error("plugin staging directory must be empty: " + output.string());
    for (auto& [_, c] : plugins) {
        auto rel = fs::weakly_canonical(output).lexically_relative(fs::weakly_canonical(c.directory));
        // Different Windows drives have no relative path. That still means the
        // staging directory is outside the native sources.
        if (!rel.empty() && *rel.begin() != "..")
            throw std::runtime_error("plugin staging directory must be outside native sources");
    }
    auto sdk = paths().include;
    fs::create_directories(output / "include/rook");
    fs::copy_file(sdk / "rook/plugin.h", output / "include/rook/plugin.h");
    std::ostringstream cmake;
    cmake << "cmake_minimum_required(VERSION 3.20)\n"
             "project(RookComponents LANGUAGES C CXX)\n"
             "add_library(rook_components INTERFACE)\n"
             "target_include_directories(rook_components INTERFACE "
             "\"${CMAKE_CURRENT_SOURCE_DIR}\")\n";
    if (!plugins.empty()) checkToolchain(cmake, t);
    if (linked)
        cmake << "target_compile_definitions(rook_components INTERFACE ROOK_STATIC_PLUGINS)\n";
    for (auto& [name, c] : plugins) {
        const std::string tgt = "rook_component_" + name;
        auto source = output / "components" / name;
        copyComponent(name, c, source);
        if (opts.prebuilt) {
            auto& binary = c.prebuilt.at(t + "/" + mode(linked));
            if ("sha256:" + pkg::sha256FileHex(source / binary.path) != binary.integrity)
                throw std::runtime_error("prebuilt integrity mismatch: " + name);
            cmake << "add_library(" << tgt << " " << (linked ? "STATIC" : "SHARED")
                  << " IMPORTED)\n"
                  << "set_target_properties(" << tgt
                  << " PROPERTIES IMPORTED_LOCATION \"${CMAKE_CURRENT_SOURCE_DIR}/components/"
                  << name << "/" << binary.path << "\")\n";
        } else {
            cmake << "add_library(" << tgt << " " << (linked ? "STATIC" : "SHARED");
            for (const auto& file : c.sources)
                cmake << "\n  \"components/" << name << "/" << file << "\"";
            cmake
                << ")\nset_target_properties(" << tgt << " PROPERTIES POSITION_INDEPENDENT_CODE ON "
                << "C_STANDARD 17 C_STANDARD_REQUIRED ON CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON "
                << "C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden PREFIX \"\" "
                   "OUTPUT_NAME \""
                << name << "\" SUFFIX \"" << pkg::nativeExtension(t, linked) << "\")\n"
                << "target_include_directories(" << tgt << " PRIVATE include";
            for (const auto& inc : c.includes)
                cmake << " \"components/" << name << "/" << inc << "\"";
            cmake << ")\n";
            if (linked || !c.defines.empty()) {
                cmake << "target_compile_definitions(" << tgt << " PRIVATE";
                if (linked) cmake << " ROOK_PLUGIN_STATIC";
                for (auto& def : c.defines)
                    cmake << " " << def;
                cmake << ")\n";
            }
            if (t.ends_with("linux-gnu"))
                cmake << "target_link_libraries(" << tgt << " PRIVATE m ${CMAKE_DL_LIBS})\n";
        }
        if (linked) cmake << "target_link_libraries(rook_components INTERFACE " << tgt << ")\n";
    }
    write(output / "rook_static_plugins.h", registrationHeader(linked ? plugins : pkg::NativeComponents{}));
    write(output / "CMakeLists.txt", cmake.str());
}

void preparePlugins(const Project& proj, const Program& program, const PluginOptions& opts,
                    Options* runtime, NativeOptions* native) {
    bool linked = native != nullptr;
    auto components = selectedPlugins(proj, program, opts, linked);
    if (components.empty()) return;
    if (runtime && !runtime->plugins.empty())
        throw std::runtime_error(
            "use --plugin with standalone source or RBC, not a native package graph");
    if (!opts.trusted)
        throw std::runtime_error("native builds and loading require --trust-plugins");
    auto t = hostTarget();
    if (target(opts) != t)
        throw std::runtime_error("use stage-plugins and a target toolchain for " + target(opts));
    const auto cc = compiler("CC", ROOK_CC), cxx = compiler("CXX", ROOK_CXX);
    auto sdk = paths().include;
    pkg::Sha256 hash;
    auto add = [&](const std::string& data) {
        hash.update(data);
        hash.update("\0", 1);
    };
    add("rook-plugin-build-3");
    add(t);
    add(mode(linked));
    add(opts.prebuilt ? "prebuilt" : "source");
    add(pkg::sha256FileHex(sdk / "rook/plugin.h"));
    if (!opts.prebuilt) {
        add(compilerIdentity(cc));
        add(compilerIdentity(cxx));
        for (const auto* key :
             {"CFLAGS", "CXXFLAGS", "LDFLAGS", "SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "CPATH",
              "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "LIBRARY_PATH"})
            add(compiler(key, ""));
    }
    for (auto& [name, c] : components) {
        add(name);
        add(c.version);
        add(c.metadata);
        add(c.integrity);
    }
    auto key = hash.finalizeHex();
    auto cache = pkg::PackageCache::resolveCacheRoot() / "native";
    fs::create_directories(cache);
    pkg::FileLock guard(cache / (key + ".lock"));
    auto dir = cache / key;
    auto verify = [&] {
        if (isLink(dir) || !fs::is_directory(dir) || isLink(dir / "integrity") ||
            !fs::is_regular_file(dir / "integrity"))
            return false;
        std::ifstream info(dir / "integrity");
        std::string expected;
        return (info >> expected) && expected == pkg::hashDirectoryTree(dir / "artifacts");
    };
    if (!verify()) {
        if (fs::exists(dir))
            throw std::runtime_error("native cache integrity mismatch, remove " + dir.string());
        auto pattern = (cache / ".stage-XXXXXX").string();
        if (!makeTempDir(pattern)) throw std::runtime_error("cannot stage native plugins");
        const fs::path temp = pattern;
        struct Cleanup {
            fs::path temp;
            ~Cleanup() {
                std::error_code ec;
                fs::remove_all(temp, ec);
            }
        } cleanup{temp};
        auto src = temp / "src", build = temp / "build", out = temp / "complete/artifacts";
        fs::create_directories(out);
        stagePlugins(components, src, opts, linked);
        if (!opts.prebuilt) {
            runTool({"cmake", "-S", src.string(), "-B", build.string(), "-G", "Ninja",
                     "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_COMPILER=" + cc,
                     "-DCMAKE_CXX_COMPILER=" + cxx});
            runTool({"cmake", "--build", build.string(), "-j2"});
        }
        for (auto& [name, c] : components) {
            auto file = artifact(name, t, linked);
            auto origin = opts.prebuilt ? src / "components" / name /
                                              c.prebuilt.at(t + "/" + mode(linked)).path
                                        : build / file;
            fs::copy_file(origin, out / file);
#if defined(__CYGWIN__) || defined(_WIN32)
            // Git packages are extracted as data files. Windows checks execute
            // permission when mapping a DLL, including verified prebuilts.
            if (!linked) fs::permissions(out / file, fs::perms::owner_exec, fs::perm_options::add);
#endif
        }
        fs::copy_file(src / "rook_static_plugins.h", out / "rook_static_plugins.h");
        write(temp / "complete/integrity", pkg::hashDirectoryTree(out) + "\n");
        fs::rename(temp / "complete", dir);
    }
    auto out = dir / "artifacts";
    for (auto& [name, c] : components) {
        auto file = out / artifact(name, t, linked);
        if (opts.prebuilt &&
            "sha256:" + pkg::sha256FileHex(file) != c.prebuilt.at(t + "/" + mode(linked)).integrity)
            throw std::runtime_error("prebuilt integrity mismatch: " + name);
        if (linked)
            native->objects.emplace_back(file);
        else
            runtime->plugins.push_back({name, c.version, file});
    }
    if (linked)
        native->pluginInclude = out;
    else
        runtime->trustPlugins = true;
}
} // namespace rook::cli
