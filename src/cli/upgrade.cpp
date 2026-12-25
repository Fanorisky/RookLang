#include "upgrade.hpp"
#include "pkg/Semver.hpp"
#include "plugins.hpp"
#include "rook/host.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rook::cli {
namespace {
constexpr const char* current = ROOK_PRODUCT_VERSION;

// The installer unpacks each version into ROOT/versions and points ROOT/current at one of them.
fs::path installation() {
    std::error_code ec;
    const auto sdk = host::executablePath(ec).parent_path().parent_path();
    if (ec) return {};
    if (sdk.filename() != "current" && sdk.parent_path().filename() != "versions") return {};
    const auto root =
        sdk.filename() == "current" ? sdk.parent_path() : sdk.parent_path().parent_path();
    return fs::is_directory(root / "versions" / current, ec) ? root : fs::path{};
}
std::vector<std::string> installer(const fs::path& root) {
#if defined(_WIN32)
    return {"powershell.exe", "-NoProfile", "-ExecutionPolicy",
            "Bypass",         "-File",      (paths().lib / "install.ps1").string(),
            "-Dir",           root.string()};
#else
    return {"sh", (paths().lib / "install.sh").string(), "--dir", root.string()};
#endif
}
std::string option(const std::string& name) {
#if defined(_WIN32)
    return "-" + name;
#else
    return "--" + name;
#endif
}
std::optional<pkg::Version> latest(const fs::path& root) {
    std::ifstream in(root / "latest");
    std::string line;
    if (!std::getline(in, line)) return {};
    if (line.ends_with('\r')) line.pop_back();
    return pkg::tryParseVersion(line);
}
bool newer(const pkg::Version& version) {
    return version.compare(pkg::parseVersion(current)) > 0;
}
bool notifies(const std::string& command, const fs::path& root) {
    static const std::set<std::string> commands = {"new",   "run", "build",   "bundle", "test",
                                                   "check", "add", "install", "update", "doctor"};
    std::error_code ec;
    return commands.contains(command) && !root.empty() && !std::getenv("CI") &&
           !fs::exists(root / "quiet", ec);
}
bool terminal() {
#if defined(_WIN32)
    return _isatty(2);
#else
    return isatty(2);
#endif
}
} // namespace

int upgrade(const std::vector<std::string>& args) {
    const auto root = installation();
    if (root.empty())
        throw std::runtime_error("this " ROOK_PRODUCT_TITLE " was not set up by its installer, "
                                 "see " ROOK_PRODUCT_SITE);
    const bool named = args.size() == 3 && args[1] == "--version" && !args[2].starts_with("-");
    const bool notify =
        args.size() == 3 && args[1] == "--notify" && (args[2] == "on" || args[2] == "off");
    const bool check = args.size() == 2 && args[1] == "--check";
    if (args.size() != 1 && !named && !notify && !check)
        throw std::runtime_error(
            "usage: rook upgrade [--check | --version X.Y.Z | --notify on|off]");
    if (notify) {
        if (args[2] == "on")
            fs::remove(root / "quiet");
        else if (!std::ofstream(root / "quiet"))
            throw std::runtime_error("cannot write " + (root / "quiet").string());
        return 0;
    }
    auto command = installer(root);
    std::string version = named ? args[2] : "";
    if (!named) {
        auto refresh = command;
        refresh.push_back(option("refresh"));
        if (const int status = runForeground(refresh)) return status;
        const auto found = latest(root);
        if (!found) throw std::runtime_error("cannot read " + (root / "latest").string());
        if (!newer(*found)) {
            std::cout << ROOK_PRODUCT_TITLE " " << current << " is the newest version\n";
            return 0;
        }
        version = found->toString();
        if (check) {
            std::cout << ROOK_PRODUCT_TITLE " " << version << " is available, you have " << current
                      << ". Run rook upgrade.\n";
            return 0;
        }
    }
    command.insert(command.end(), {option("version"), version, option("force")});
#if defined(_WIN32)
    command.emplace_back("-NoPath");
#else
    command.emplace_back("--no-path");
#endif
    return runForeground(command);
}
void refreshLatest(const std::string& command) try {
    if (!terminal()) return;
    const auto root = installation();
    if (!notifies(command, root)) return;
    std::error_code ec;
    const auto file = root / "checked";
    const auto now = fs::file_time_type::clock::now();
    const auto last = fs::last_write_time(file, ec);
    if (!ec && now - last < std::chrono::hours(24)) return;
    if (!std::ofstream(file) || (fs::last_write_time(file, now, ec), ec)) return;
    auto refresh = installer(root);
    refresh.push_back(option("refresh"));
    runDetached(refresh);
} catch (const std::exception&) {
    // The command matters more than news about versions.
}
void announceLatest(const std::string& command) try {
    if (!terminal()) return;
    const auto root = installation();
    if (!notifies(command, root)) return;
    if (const auto found = latest(root); found && newer(*found))
        std::cerr << "\n" ROOK_PRODUCT_TITLE " " << found->toString() << " is available, you have "
                  << current << ". Run rook upgrade.\n";
} catch (const std::exception&) {
}
} // namespace rook::cli
