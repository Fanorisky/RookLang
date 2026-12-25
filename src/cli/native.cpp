#include "plugins.hpp"
#include "os.hpp"
#include "rook/host.hpp"
#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <chrono>
#include <thread>
#else
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace rook::cli {
#if defined(_WIN32)
namespace {
std::string quote(const std::string& argument) {
    if (!argument.empty() && argument.find_first_of(" \t\"") == std::string::npos) return argument;
    std::string out = "\"";
    for (size_t i = 0; i < argument.size(); ++i) {
        size_t slashes = 0;
        while (i < argument.size() && argument[i] == '\\') {
            ++slashes;
            ++i;
        }
        if (i == argument.size()) {
            out.append(slashes * 2, '\\');
            break;
        }
        if (argument[i] == '"') {
            out.append(slashes * 2 + 1, '\\');
            out.push_back('"');
        } else {
            out.append(slashes, '\\');
            out.push_back(argument[i]);
        }
    }
    out.push_back('"');
    return out;
}
} // namespace
#endif
void runTool(const std::vector<std::string>& args) {
#if defined(_WIN32)
    auto wine = GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version") != nullptr;
    auto unixTool = wine || (!args.empty() && args[0].starts_with('/'));
    auto toolPath = [&](std::string argument) {
        // A Linux tool cannot open Wine drive paths. Native Windows toolchains
        // receive normal drive paths and are left unchanged.
        if (!unixTool) return argument;
        if (argument.starts_with("Z:\\")) argument = argument.substr(2);
        else if (argument.starts_with("C:\\")) {
            const char* prefix = std::getenv("WINEPREFIX");
            argument = std::string(prefix && *prefix ? prefix : "/root/.wine") + "/drive_c/" +
                       argument.substr(3);
        }
        else return argument;
        for (char& ch : argument)
            if (ch == '\\') ch = '/';
        return argument;
    };
    if (unixTool) {
        // Wine starts a Linux compiler from CreateProcess, then cannot wait on
        // that process. Record the exit status in a file and poll for it so the
        // temporary source stays in place until the compiler finishes.
        auto shQuote = [](const std::string& argument) {
            std::string out = "'";
            for (char ch : argument) {
                if (ch == '\'') out += "'\\''";
                else out.push_back(ch);
            }
            out.push_back('\'');
            return out;
        };
        std::string pattern = "/tmp/rook-tool-XXXXXX";
        if (!makeTempDir(pattern)) throw std::runtime_error(args[0] + ": cannot start tool");
        auto unixPath = [](std::string path) {
            if (path.starts_with("Z:\\")) path = path.substr(2);
            for (char& ch : path)
                if (ch == '\\') ch = '/';
            return path;
        };
        auto statusFile = unixPath((fs::path(pattern) / "status").string());
        std::string command;
        for (const auto& argument : args) {
            if (!command.empty()) command.push_back(' ');
            command += shQuote(toolPath(argument));
        }
        command += "; echo $? > " + shQuote(statusFile);
        std::string line = "/bin/sh -c " + quote(command);
        STARTUPINFOA startup{};
        startup.cb = sizeof startup;
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = GetStdHandle(STD_ERROR_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION info{};
        std::vector<char> mutableLine(line.begin(), line.end());
        mutableLine.push_back('\0');
        if (!CreateProcessA(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                            &startup, &info)) {
            fs::remove_all(pattern);
            throw std::runtime_error(args[0] + ": cannot start tool");
        }
        if (info.hThread) CloseHandle(info.hThread);
        if (info.hProcess) CloseHandle(info.hProcess);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        int status = -1;
        while (std::chrono::steady_clock::now() < deadline) {
            std::ifstream in(statusFile);
            if (in >> status) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        fs::remove_all(pattern);
        if (status != 0) throw std::runtime_error("native tool failed: " + args[0]);
        return;
    }
    std::string line;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) line.push_back(' ');
        line += quote(toolPath(args[i]));
    }
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_ERROR_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION info{};
    std::vector<char> mutableLine(line.begin(), line.end());
    mutableLine.push_back('\0');
    if (!CreateProcessA(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                        &startup, &info))
        throw std::runtime_error(args[0] + ": cannot start tool");
    CloseHandle(info.hThread);
    if (WaitForSingleObject(info.hProcess, INFINITE) != WAIT_OBJECT_0) {
        CloseHandle(info.hProcess);
        throw std::runtime_error(args[0] + ": cannot wait for tool");
    }
    DWORD status = 1;
    GetExitCodeProcess(info.hProcess, &status);
    CloseHandle(info.hProcess);
    if (status != 0) throw std::runtime_error("native tool failed: " + args[0]);
#else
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
#endif
}
std::string compiler(const char* variable, const char* built) {
    if (auto* value = std::getenv(variable); value && *value) return value;
    // An SDK from another machine names a compiler that may be elsewhere here.
    const fs::path path(built);
    return path.is_absolute() && !fs::exists(path) ? path.stem().string() : built;
}
void runDetached(const std::vector<std::string>& args) {
#if defined(_WIN32)
    std::string line;
    for (auto& argument : args)
        line += (line.empty() ? "" : " ") + quote(argument);
    line.push_back('\0');
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION info{};
    if (!CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &startup, &info))
        return;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
#else
    // The shell leaves at once, so the tool has no parent to wait for it.
    std::vector<std::string> command = {"sh", "-c", "\"$@\" < /dev/null > /dev/null 2>&1 &", "sh"};
    command.insert(command.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& s : command)
        argv.push_back(s.data());
    argv.push_back(nullptr);
    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), host::environment())) return;
    int status;
    while (waitpid(pid, &status, 0) == -1 && errno == EINTR) {}
#endif
}
int runForeground(const std::vector<std::string>& args) {
    // Ctrl+C stops the tool. Rook stays to clean up and report its result.
#if defined(_WIN32)
    std::string line;
    for (auto& argument : args)
        line += (line.empty() ? "" : " ") + quote(argument);
    std::vector<char> mutableLine(line.begin(), line.end());
    mutableLine.push_back('\0');
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION info{};
    const PHANDLER_ROUTINE ignore = [](DWORD) -> BOOL { return TRUE; };
    SetConsoleCtrlHandler(ignore, TRUE);
    if (!CreateProcessA(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                        &startup, &info)) {
        SetConsoleCtrlHandler(ignore, FALSE);
        throw std::runtime_error(args[0] + ": cannot start tool");
    }
    CloseHandle(info.hThread);
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD status = 1;
    GetExitCodeProcess(info.hProcess, &status);
    CloseHandle(info.hProcess);
    SetConsoleCtrlHandler(ignore, FALSE);
    return int(status);
#else
    std::vector<char*> argv;
    for (auto& s : args)
        argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);
    struct sigaction ignore{}, previous{};
    ignore.sa_handler = SIG_IGN;
    sigaction(SIGINT, &ignore, &previous);
    posix_spawnattr_t attributes;
    int error = posix_spawnattr_init(&attributes);
    pid_t pid = 0;
    if (!error) {
        sigset_t defaults;
        sigemptyset(&defaults);
        sigaddset(&defaults, SIGINT);
        posix_spawnattr_setsigdefault(&attributes, &defaults);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
        error = posix_spawnp(&pid, argv[0], nullptr, &attributes, argv.data(), host::environment());
        posix_spawnattr_destroy(&attributes);
    }
    int status = 0;
    if (!error)
        while (waitpid(pid, &status, 0) == -1)
            if (errno != EINTR) {
                error = errno;
                break;
            }
    sigaction(SIGINT, &previous, nullptr);
    if (error) throw std::runtime_error(args[0] + ": " + std::strerror(error));
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
}
namespace {
struct Temp {
    fs::path dir;
    explicit Temp(const fs::path& parent) {
        auto pattern = (parent / ".rook-XXXXXX").string();
        if (!makeTempDir(pattern))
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
    std::vector<std::string> cc = {compiler("CC", ROOK_CC), "-std=c11", "-fexceptions",  "-I",
                                   sdk.include.string(),    "-c",       source.string(), "-o",
                                   object.string()};
    std::vector<std::string> link = {compiler("CXX", ROOK_CXX), object.string()};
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
#if defined(_WIN32)
    link.insert(link.end(), {"-lws2_32", "-lbcrypt", "-lcrypt32"});
#endif
#if ROOK_SANITIZE
    cc.push_back("-fsanitize=address,undefined");
    link.push_back("-fsanitize=address,undefined");
#endif
#ifdef __linux__
    link.push_back("-ldl");
    // The older tag also applies to the libraries of the libraries.
    if (native.portable)
        link.insert(link.end(), {"-Wl,-rpath,$ORIGIN/lib", "-Wl,--disable-new-dtags"});
#endif
    runTool(cc);
    runTool(link);
    auto produced = exe;
#if defined(_WIN32)
    // MinGW writes program.exe when -o has no extension.
    if (!fs::exists(produced)) {
        auto withExe = fs::path(exe.string() + ".exe");
        if (fs::exists(withExe)) produced = std::move(withExe);
    }
#endif
    if (fs::exists(output)) fs::remove(output);
    std::error_code renameError;
    fs::rename(produced, output, renameError);
    if (renameError) {
        fs::copy_file(produced, output, fs::copy_options::overwrite_existing);
        fs::remove(produced);
    }
}
} // namespace rook::cli
