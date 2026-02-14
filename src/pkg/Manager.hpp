#pragma once

#include "Cache.hpp"
#include "Diagnostics.hpp"
#include "Locator.hpp"
#include "Lockfile.hpp"
#include "Manifest.hpp"
#include "rook/compiler.hpp"

#include <filesystem>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rook::pkg {
struct Release;

inline constexpr std::size_t kMaxGraphDepth = 64;
inline constexpr std::size_t kMaxGraphPackages = 256;

struct ManagerOptions {
    bool offline = false;
    bool frozen = false;
    // Used by LSP so editor diagnostics never block on network fetches; reads verified cache only.
    bool cacheOnlyNoFetch = false;
    std::vector<std::filesystem::path> sdkRoots;
    std::optional<std::filesystem::path> cacheRoot;
    std::filesystem::path bundles;
};

struct ResolvedNode {
    std::string id;          // "github:<lower_owner>/<lower_repo>" or "local:<canonical_path>"
    std::string displayName; // Manifest declared name
    std::string repoSlug;    // "<Owner>/<Repo>" for Git packages, relative/dir path for local
    std::string version;     // Resolved SemVer string (if available)
    std::string source;      // "github:<Owner>/<Repo>" or local path
    std::string revSummary;  // Constraint/tag/commit summary
    std::string commit;      // 40-hex commit SHA (Git packages)
    std::string integrity;   // "sha256:<64-hex>" (Git packages)
    bool isLocal = false;
    std::filesystem::path root;
    std::filesystem::path entry;
    Manifest manifest;
    std::map<std::string, std::string> imports; // import_alias -> target node id
};

struct ResolvedGraph {
    std::filesystem::path projectRoot;
    Manifest rootManifest;
    std::map<std::string, std::string> rootImports; // root import_alias -> target node id
    std::map<std::string, ResolvedNode> nodes;      // node id -> ResolvedNode
    std::vector<std::string> topologicalOrder;      // Bottom-up post-order (leaves first)
    bool hasGitPackages = false;
    Lockfile lockfile;
    NativeComponents native;
    bool needsLock() const { return hasGitPackages || !native.empty(); }

    // Populates CompileOptions::sdkRoots, packageGraph, rootPackages, and legacy direct packages.
    void populateCompileOptions(rook::CompileOptions& opts,
                                const std::vector<std::filesystem::path>& sdkRoots) const;
};

// Stages and fsyncs new file contents before changing the project. If a commit operation fails,
// restores files already replaced or removed before reporting the error. If rollback fails, the
// diagnostic identifies any retained backups needed for recovery.
void atomicCommitProjectFiles(
    const std::filesystem::path& projectRoot,
    const std::vector<std::pair<std::string, std::string>>& filesToWrite,
    const std::vector<std::string>& filesToRemove = {});

class PackageManager {
public:
    explicit PackageManager(ManagerOptions opts = {});

    const ManagerOptions& options() const noexcept { return opts_; }
    const PackageCache& cache() const noexcept { return cache_; }

    // Non-mutating graph resolution for build/run/check/test/bundle/lsp.
    // Respects rook.lock commit + integrity pinning without writing rook.lock.
    ResolvedGraph resolveProject(const std::filesystem::path& projectRoot,
                                 bool runCompilerAdmission = false) const;

    // `rook add <spec> [--as <alias>] [--offline]`
    void addDependency(const std::filesystem::path& projectRoot,
                       std::string_view spec,
                       std::optional<std::string> aliasOverride = std::nullopt) const;

    void addRelease(const std::filesystem::path& projectRoot, const Release& release,
                    std::optional<std::string> aliasOverride = std::nullopt) const;

    // `rook remove <alias_or_name>`
    void removeDependency(const std::filesystem::path& projectRoot,
                          std::string_view aliasOrName) const;

    // `rook list`
    void listDependencies(const std::filesystem::path& projectRoot,
                          std::ostream& out) const;

    // `rook install [--frozen] [--offline]`
    ResolvedGraph install(const std::filesystem::path& projectRoot) const;

    // `rook update [<alias>] [--offline]`
    ResolvedGraph update(const std::filesystem::path& projectRoot,
                         std::optional<std::string> targetAlias = std::nullopt) const;

    // `rook tree [--offline]`
    void printTree(const std::filesystem::path& projectRoot,
                   std::ostream& out) const;

    // `rook package verify [--offline]`
    void verifyPackage(const std::filesystem::path& packageRoot,
                       std::ostream& out) const;

private:
    void add(const std::filesystem::path&, std::string_view, std::optional<std::string>,
             const Release*) const;
    ManagerOptions opts_;
    PackageCache cache_;
};

} // namespace rook::pkg
