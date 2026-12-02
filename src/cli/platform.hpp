#pragma once
#include "project.hpp"
#include <functional>
#include <optional>

namespace rook::cli {
// A platform target such as "android" is built by a tool from the SDK. Host tuples have dashes.
bool isPlatform(const std::string& target);
struct PlatformOptions {
    bool release = false;
    fs::path output;
    std::vector<std::string> args{};
    bool offline = false;
    // Compile the program to machine code, and allow the code of its plugins.
    bool native = false, optimizeMore = false, trusted = false;
    // Returns a new version after the sources change. The tool gets it as update.rbc.
    std::function<std::optional<Program>()> update{};
    // The labels and functions of `rook test`. The tool starts the game once for each of them.
    std::vector<std::pair<std::string, int>> tests{};
};
int runPlatform(const std::string& command, const std::string& platform, const Project&,
                Program, const PlatformOptions&);
// Writes the bytecode with a copy of CastleVM and a script that starts it, for computers without a compiler.
void writePlayer(const Project&, Program, const fs::path& output);
// Puts the assets into game.pak beside the program with the SDK's own tool, or returns false if
// it has none. With `patch`, only the difference to that pack is written.
bool packAssets(const Project&, const fs::path& assets, const fs::path& output, const fs::path& patch);
int doctor(const std::string& platform);
} // namespace rook::cli
