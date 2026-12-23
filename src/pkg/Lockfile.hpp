#pragma once

#include "Diagnostics.hpp"
#include "Locator.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace rook::pkg {

inline constexpr int kLockfileVersion = 1;

struct LockedRootDep {
    std::string id;   // Canonical Git package ID ("github:<lower_owner>/<lower_repo>")
    std::string spec; // Canonical manifest dependency specifier

    bool operator==(const LockedRootDep&) const = default;
};

struct LockedPackage {
    std::string id;        // Canonical Git package ID ("github:<lower_owner>/<lower_repo>")
    std::string source;    // Canonical repository source ("github:<Owner>/<Repo>")
    std::string version;   // Resolved SemVer string (or empty if pure commit SHA / non-SemVer tag)
    std::string rev;       // Requested revision/constraint summary
    std::string commit;    // Exact 40-lowercase-hex Git commit SHA
    std::string integrity; // "sha256:<64-lowercase-hex>"
    std::map<std::string, std::string> dependencies; // import_alias -> target canonical ID

    bool operator==(const LockedPackage&) const = default;
};

struct Lockfile {
    int lockfileVersion = kLockfileVersion;
    std::map<std::string, LockedRootDep> root;      // root import_alias -> LockedRootDep
    std::map<std::string, LockedPackage> packages;  // canonical package ID -> LockedPackage
    std::map<std::string, std::string> native; // component -> canonical metadata and source hash

    static Lockfile parseJson(std::string_view jsonText);
    static Lockfile loadFromFile(const std::filesystem::path& lockPath);

    // Returns nullopt if <projectRoot>/rook.lock does not exist; throws RPKG009 if present & invalid.
    static std::optional<Lockfile> tryLoadFromDir(const std::filesystem::path& projectRoot);

    const LockedPackage* findPackage(std::string_view canonicalId) const noexcept;

    // Checks whether a locked package satisfies a requested RevisionSpec without re-resolving mutable tags.
    static bool satisfiesRevision(const LockedPackage& pkg, const RevisionSpec& rev);

    // Deterministic sorted JSON output ending with '\n'.
    std::string toJsonString() const;
};

} // namespace rook::pkg
