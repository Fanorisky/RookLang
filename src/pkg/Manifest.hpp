#pragma once

#include "Diagnostics.hpp"
#include "Locator.hpp"
#include "Native.hpp"
#include "Semver.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#ifndef ROOK_VERSION
#define ROOK_VERSION "0.2.0"
#endif

namespace rook::pkg {

inline constexpr std::uintmax_t kMaxManifestBytes = 1024ULL * 1024ULL; // 1 MiB

enum class ManifestRole {
    RootProject,     // Application, game, or library root being built/edited
    LocalDependency, // Relative local directory dependency (if "type" is present, must be "library")
    GitLibrary,      // Remote Git package or `rook package verify` (requires "type": "library" & SemVer "version")
};

bool isReservedRookKeyword(std::string_view text) noexcept;
bool isValidRookIdentifier(std::string_view text) noexcept;
bool isLexicallySafeRelativeRookPath(std::string_view relPath) noexcept;

struct DependencyDecl {
    std::string alias;
    std::string rawSpec;
    Locator locator;
};

struct Manifest {
    std::string name;
    std::string entry;
    std::optional<std::string> versionRaw;
    std::optional<Version> version;
    std::optional<std::string> type;
    std::optional<std::string> rookConstraintRaw;
    std::optional<Constraint> rookConstraint;
    std::map<std::string, DependencyDecl> dependencies;
    NativeComponents native;
    // Settings for each platform tool of the SDK, as JSON objects.
    std::map<std::string, std::string> platforms;
    // Settings for packing the assets, as JSON text. The SDK defines its fields.
    std::string assets;

    bool hasGitDependencies() const noexcept;

    static Manifest parseJson(
        std::string_view jsonText,
        ManifestRole role = ManifestRole::RootProject,
        const std::optional<std::filesystem::path>& manifestRoot = std::nullopt,
        std::string_view repoContext = {});

    static Manifest loadFromFile(
        const std::filesystem::path& manifestFile,
        ManifestRole role = ManifestRole::RootProject,
        std::string_view repoContext = {},
        bool checkEntryOnDisk = true,
        std::string* source = nullptr);

    static Manifest loadFromDir(
        const std::filesystem::path& packageRoot,
        ManifestRole role = ManifestRole::RootProject,
        std::string_view repoContext = {},
        bool checkEntryOnDisk = true,
        std::string* source = nullptr);

    // Verifies entry exists, is a regular .rk or .rook file, has no symlink components escaping
    // packageRoot, and resolves strictly inside canonical packageRoot (throws RPKG003 on failure).
    std::filesystem::path validateEntryOnDisk(
        const std::filesystem::path& packageRoot,
        std::string_view repoContext = {}) const;

    // Checks optional "rook" SemVer constraint against currentRookVersion (throws RPKG004 on mismatch).
    void checkToolchainCompatibility(
        std::string_view currentRookVersion = ROOK_VERSION,
        std::string_view repoContext = {}) const;

    // Deterministic 2-space indented JSON ending with '\n'.
    std::string toJsonString() const;
};

// Set or erase one entry of "dependencies" and keep every other field of the document in order.
std::string editDependency(std::string_view manifestJson, const std::string& alias,
                           const std::optional<std::string>& spec);

} // namespace rook::pkg
