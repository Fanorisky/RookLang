#pragma once
#include "project.hpp"
#include "rook/runtime.hpp"

namespace rook::cli {
struct PluginOptions {
    bool trusted = false;
    bool prebuilt = false;
    std::string target;
};
std::string hostTarget();
pkg::NativeComponents selectedPlugins(const Project&, const Program&, const PluginOptions&,
                                      bool linked);
void stagePlugins(const pkg::NativeComponents&, const fs::path& output, const PluginOptions&,
                  bool linked);
void preparePlugins(const Project&, const Program&, const PluginOptions&, Options*, NativeOptions*);
void runTool(const std::vector<std::string>& args);
// Share the terminal with the tool and return its exit code.
int runForeground(const std::vector<std::string>& args);
std::string compiler(const char* variable, const char* built);
// Start a tool without its output and leave it running.
void runDetached(const std::vector<std::string>& args);
} // namespace rook::cli
