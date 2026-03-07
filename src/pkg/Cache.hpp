#pragma once

#include "Diagnostics.hpp"
#include "Hash.hpp"
#include "Locator.hpp"
#include "Semver.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace rook::pkg {

// RAII exclusive flock lock on a lockfile path (never unlinks lockfile on release).
class FileLock {
public:
    explicit FileLock(const std::filesystem::path& lockFile);
    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock();

    void unlock() noexcept;

private:
    int fd_ = -1;
};

struct RemoteRefs {
    std::map<std::string, std::string> tags;         // tagName -> peeled 40-hex commit SHA
    std::map<std::string, std::string> headBranches; // branchName -> 40-hex commit SHA
};

struct ResolvedRevision {
    std::string commitSha;          // Exact 40-lowercase-hex commit SHA
    std::optional<Version> version; // Resolved SemVer version (if SemVer tag / constraint)
    std::string matchedTag;         // Matched Git tag name (empty for direct CommitSha)
};

struct CachedPackage {
    std::string canonicalId;      // "github:<lower_owner>/<lower_repo>"
    std::string commitSha;        // Exact 40-lowercase-hex commit SHA
    std::string integrity;        // "sha256:<64-lowercase-hex>"
    std::filesystem::path pkgDir; // <cache>/store/<key>/<commitSha40>/pkg
};

class PackageCache {
public:
    explicit PackageCache(std::filesystem::path cacheRoot = resolveCacheRoot(),
                          std::filesystem::path bundles = {});

    static std::filesystem::path resolveCacheRoot();
    static std::string cacheKeyForId(std::string_view canonicalId);

    const std::filesystem::path& root() const noexcept { return root_; }

    // Resolves remote Git URL using ROOK_GITHUB_BASE (default "https://github.com").
    // Validates ROOK_GITHUB_BASE strictly (only https://..., file:///..., or absolute path).
    std::string resolveRemoteUrl(std::string_view ownerRepo,
                                 bool* outAllowFileProtocol = nullptr) const;

    // Exclusive process locks stored cleanly under <cache>/locks/ and <cache>/project-locks/
    FileLock lockPackage(std::string_view canonicalId) const;
    FileLock lockProject(const std::filesystem::path& projectRoot) const;

    // Queries remote tags and heads via `git ls-remote --tags --heads` (online only; peels ^{}).
    // Throws RPKG010 immediately if offline == true (unless never called offline; never hits network).
    RemoteRefs listRemoteRefs(std::string_view canonicalId, std::string_view ownerRepo,
                              bool offline) const;

    // Resolves a RevisionSpec (DefaultLatestRelease, SemverConstraint, ExactTag, CommitSha)
    // to an exact 40-hex commit SHA. In offline mode, never invokes remote git commands (throws
    // RPKG010 if not resolvable purely from local cache).
    ResolvedRevision resolveRevision(std::string_view canonicalId, std::string_view ownerRepo,
                                     const RevisionSpec& rev, bool offline) const;

    // Returns verified immutable store checkout at <cache>/store/<key>/<commitSha40>/pkg.
    // Always verifies hashDirectoryTree(pkgDir) against integrity.txt and expectedIntegrity.
    // Enforces pre-extraction git ls-tree inspection (rejecting symlinks/submodules with RPKG003,
    // size/count limits with RPKG011) and strict offline/corruption policies (RPKG009 / RPKG010).
    CachedPackage checkoutCommit(std::string_view canonicalId, std::string_view ownerRepo,
                                 std::string_view commitSha40,
                                 std::optional<std::string> expectedIntegrity,
                                 bool offline) const;

    // Read-only cache lookup without fetching or extracting (returns nullopt if not present & valid).
    std::optional<CachedPackage> tryGetCachedCommit(
        std::string_view canonicalId, std::string_view commitSha40,
        std::optional<std::string> expectedIntegrity = std::nullopt) const;

    // Fetches index.json from a Git repository that may be served as static files.
    // Falls back to the last fetched copy, sets warning, and returns nullopt if there is none.
    std::optional<std::string> fetchCatalog(const std::string& url, std::string& warning) const;

private:
    std::filesystem::path root_, bundles_;
    std::filesystem::path bundledCommit(std::string_view canonicalId, std::string_view sha) const;
};

} // namespace rook::pkg
