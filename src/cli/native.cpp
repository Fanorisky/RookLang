#include "plugins.hpp"
#include "rook/host.hpp"
#include <cerrno>
#include <cstring>
#include <fstream>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace rook::cli {
void runTool(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (auto& s : args)
        argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);
    pid_t pid;
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions)) throw std::runtime_error("cannot set up tool I/O");
    int error = posix_spawn_file_actions_adddup2(&actions, STDERR_FILENO, STDOUT_FILENO);
    if (!error)
        error = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), host::environment());
    posix_spawn_file_actions_destroy(&actions);
    if (error) throw std::runtime_error(args[0] + ": " + std::strerror(error));
    int status;
    while (waitpid(pid, &status, 0) == -1)
        if (errno != EINTR) throw std::runtime_error("cannot wait for compiler");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        throw std::runtime_error("native tool failed: " + args[0]);
}
namespace {
struct Temp {
    fs::path dir;
    explicit Temp(const fs::path& parent) {
        auto pattern = (parent / ".rook-XXXXXX").string();
        if (!mkdtemp(pattern.data()))
            throw std::runtime_error("cannot create temporary directory in " + parent.string());
        dir = pattern;
    }
    ~Temp() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
} // namespace
void buildNative(const Program& p, const fs::path& output, const NativeOptions& native) {
    Temp temp(fs::absolute(output).parent_path());
    auto source = temp.dir / "program.c", object = temp.dir / "program.o",
         exe = temp.dir / "program";
    {
        std::ofstream out(source);
        emitC(p, out);
        out.close();
        if (!out) throw std::runtime_error("cannot write temporary source");
    }
    auto sdk = paths();
    auto env = [](const char* key, const char* fallback) {
        auto* s = std::getenv(key);
        return s ? s : fallback;
    };
    std::vector<std::string> cc = {env("CC", ROOK_CC),   "-std=c11", "-fexceptions",  "-I",
                                   sdk.include.string(), "-c",       source.string(), "-o",
                                   object.string()};
    std::vector<std::string> link = {env("CXX", ROOK_CXX), object.string()};
    // LTO repeats code generation in the linker. Keep target and floating-point
    // options identical across both passes.
    std::vector<std::string> flags = {native.optimizeMore ? "-O3" : "-O2", "-ffp-contract=off"};
    if (native.cpuNative) {
#if defined(__aarch64__) || defined(__arm__)
        flags.emplace_back("-mcpu=native");
#else
        flags.emplace_back("-march=native");
#endif
    }
    if (native.lto) {
        flags.emplace_back("-flto");
        link.insert(link.end(), flags.begin(), flags.end());
    }
    cc.insert(cc.end(), flags.begin(), flags.end());
    if (!native.pluginInclude.empty())
        cc.insert(cc.end(), {"-DROOK_STATIC_PLUGINS", "-I", native.pluginInclude.string()});
    for (auto& obj : native.objects)
        link.push_back(fs::absolute(obj).string());
    link.push_back(sdk.runtime.string());
    if (!sdk.platform.empty()) link.push_back(sdk.platform.string());
    std::istringstream options(ROOK_NATIVE_FLAGS);
    for (std::string flag; options >> flag;)
        link.push_back(flag);
    link.insert(link.end(), {"-pthread", "-o", exe.string()});
#if ROOK_SANITIZE
    cc.push_back("-fsanitize=address,undefined");
    link.push_back("-fsanitize=address,undefined");
#endif
#ifdef __linux__
    link.push_back("-ldl");
#endif
    runTool(cc);
    runTool(link);
    fs::rename(exe, output);
}
} // namespace rook::cli
