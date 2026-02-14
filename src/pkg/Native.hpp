#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace rook::pkg {
struct ResolvedGraph;
struct NativeComponent {
    std::string id, version, root, integrity;
    std::filesystem::path directory;
    std::vector<std::string> sources, includes, defines;
    std::set<std::string> targets, linkage;
    std::map<std::string, std::string> requiresPlugins;
    struct Library {
        std::string version, path, integrity;
        bool operator==(const Library&) const = default;
    };
    std::map<std::string, Library> vendor;
    struct Prebuilt {
        std::string path, integrity;
    };
    std::map<std::string, Prebuilt> prebuilt;
    std::string metadata;
};
using NativeComponents = std::map<std::string, NativeComponent>;
std::string nativeExtension(const std::string& target, bool linked);
NativeComponents parseNative(const std::string& json,
                             const std::optional<std::filesystem::path>& root,
                             const std::string& version);
void resolveNative(ResolvedGraph&);
} // namespace rook::pkg
