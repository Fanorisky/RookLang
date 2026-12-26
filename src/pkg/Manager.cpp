#include "Manager.hpp"
#include "Hash.hpp"
#include "ProjectFiles.hpp"
#include "Registry.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <iostream>
#include <queue>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include "compat.hpp"

namespace rook::pkg {

namespace fs = std::filesystem;

namespace {

std::string summarizeRevision(const RevisionSpec& rev) {
    switch (rev.kind) {
    case RevisionKind::DefaultLatestRelease:
        return "latest";
    case RevisionKind::SemverConstraint:
        return rev.raw;
    case RevisionKind::ExactTag:
        return rev.tag;
    case RevisionKind::CommitSha:
        return rev.commitSha;
    }
    return rev.raw;
}

std::string canonicalLocalNodeId(const fs::path& canonicalDir) {
    return "local:" + canonicalDir.generic_string();
}

void fsyncDirectoryBestEffort(const fs::path& dir) noexcept {
    int dfd = ::open(dir.string().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        (void)::fsync(dfd);
        ::close(dfd);
    }
}

struct RequirementRecord {
    std::string requesterLabel; // e.g. "mygame" or "physics@2.0.0"
    std::string chain;          // e.g. "mygame -> physics@2.0.0 -> math@^1.0.0"
    std::string alias;
    Locator locator;
};

struct ChosenCandidate {
    std::string canonicalId;
    std::string ownerRepo;       // "<Owner>/<Repo>" display casing
    std::string canonicalSource; // "github:<Owner>/<Repo>"
    std::string commitSha;
    std::optional<Version> resolvedVersion;
    std::string versionStr;
    std::string revSummary;
    std::optional<std::string> expectedIntegrity;
    bool fromLockfile = false;
};

} // namespace

static void requirePackageName(const Locator& locator, const Manifest& manifest) {
    if (locator.package.empty() || locator.package == manifest.name) return;
    throw PkgError(ErrorCode::RPKG002, "The commit holds another package",
                   {{"dependency", locator.formatManifestSpec()}, {"package", manifest.name}});
}

// Resolution can take a while, so an editor may have saved the manifest since it was read.
static void requireUnchangedManifest(const fs::path& projectRoot, const std::string& source) {
    const auto file = projectRoot / "rook.json";
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in || text != source)
        throw PkgError(ErrorCode::RPKG001,
                       "rook.json changed while dependencies were resolved, run the command again",
                       {{"path", file.string()}});
}

void atomicCommitProjectFiles(
    const fs::path& projectRoot,
    const std::vector<std::pair<std::string, std::string>>& filesToWrite,
    const std::vector<std::string>& filesToRemove) {
    const detail::ProjectFileOperations operations{
        [](const fs::path& source, const fs::path& link) {
            return ::link(source.string().c_str(), link.string().c_str());
        },
        [](const fs::path& source, const fs::path& destination) {
#if defined(_WIN32)
            return rook_rename(source.string().c_str(), destination.string().c_str());
#else
            return ::rename(source.string().c_str(), destination.string().c_str());
#endif
        },
        [](const fs::path& path) { return ::unlink(path.string().c_str()); },
    };
    detail::commitProjectFiles(projectRoot, filesToWrite, filesToRemove, operations);
}

namespace detail {
void commitProjectFiles(
    const fs::path& projectRoot,
    const std::vector<std::pair<std::string, std::string>>& filesToWrite,
    const std::vector<std::string>& filesToRemove,
    const ProjectFileOperations& operations) {
    static std::atomic<std::uint64_t> sCounter{0};
    const std::string suffix =
        ".tmp." + std::to_string(::getpid()) + "." + std::to_string(++sCounter);

    struct TransactionFile {
        fs::path tempPath;
        fs::path finalPath;
        fs::path backupPath;
        bool hasNewContents = false;
        bool hadOriginal = false;
        bool applied = false;
        bool ownsTemp = false;
        bool ownsBackup = false;
    };
    std::vector<TransactionFile> files;
    files.reserve(filesToWrite.size() + filesToRemove.size());
    std::set<fs::path> destinations;

    struct CleanupGuard {
        std::vector<TransactionFile>& files;
        std::set<fs::path> preserveBackups;
        ~CleanupGuard() {
            for (const auto& file : files) {
                std::error_code ec;
                if (file.ownsTemp) fs::remove(file.tempPath, ec);
                if (file.ownsBackup && !preserveBackups.contains(file.backupPath))
                    fs::remove(file.backupPath, ec);
            }
        }
    } guard{files, {}};

    for (const auto& [relName, content] : filesToWrite) {
        fs::path finalPath = (projectRoot / relName).lexically_normal();
        if (!destinations.insert(finalPath).second) {
            throw PkgError(ErrorCode::RPKG012, "Duplicate project file in transaction",
                           {{"path", finalPath.string()}});
        }
        fs::path tempPath = finalPath;
        tempPath += suffix + ".new";
        files.push_back({tempPath, finalPath, {}, true, false, false, false, false});

        int fd = ::open(tempPath.string().c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        0644);
        if (fd < 0) {
            throw PkgError(ErrorCode::RPKG012, "Failed creating temporary project file",
                           {{"path", tempPath.string()}, {"reason", std::strerror(errno)}});
        }
        files.back().ownsTemp = true;

        auto closeAndThrow = [&](const char* operation, int error) -> void {
            (void)::close(fd);
            throw PkgError(ErrorCode::RPKG012, std::string("Failed ") + operation,
                           {{"path", tempPath.string()}, {"reason", std::strerror(error)}});
        };
        const char* ptr = content.data();
        std::size_t rem = content.size();
        while (rem > 0) {
            ssize_t written = ::write(fd, ptr, rem);
            if (written < 0) {
                if (errno == EINTR) continue;
                closeAndThrow("writing temporary project file", errno);
            }
            if (written == 0) {
                closeAndThrow("writing temporary project file", EIO);
            }
            ptr += written;
            rem -= static_cast<std::size_t>(written);
        }
        if (::fsync(fd) != 0) {
            closeAndThrow("syncing temporary project file", errno);
        }
        if (::close(fd) != 0) {
            throw PkgError(ErrorCode::RPKG012, "Failed closing temporary project file",
                           {{"path", tempPath.string()}, {"reason", std::strerror(errno)}});
        }
    }

    for (const auto& relName : filesToRemove) {
        fs::path finalPath = (projectRoot / relName).lexically_normal();
        if (!destinations.insert(finalPath).second) {
            throw PkgError(ErrorCode::RPKG012, "Duplicate project file in transaction",
                           {{"path", finalPath.string()}});
        }
        files.push_back({{}, finalPath, {}, false, false, false, false, false});
    }

    for (auto& file : files) {
        struct stat st {};
        if (::lstat(file.finalPath.string().c_str(), &st) != 0) {
            if (errno == ENOENT) continue;
            throw PkgError(ErrorCode::RPKG012, "Failed inspecting project file before commit",
                           {{"path", file.finalPath.string()}, {"reason", std::strerror(errno)}});
        }
        file.backupPath = file.finalPath;
        file.backupPath += suffix + ".backup";
        if (operations.hardLink(file.finalPath, file.backupPath) != 0) {
            throw PkgError(ErrorCode::RPKG012, "Failed backing up project file before commit",
                           {{"path", file.finalPath.string()}, {"reason", std::strerror(errno)}});
        }
        file.hadOriginal = true;
        file.ownsBackup = true;
    }

    try {
        for (auto& file : files) {
            if (file.hasNewContents) {
                if (operations.rename(file.tempPath, file.finalPath) != 0) {
                    throw PkgError(ErrorCode::RPKG012, "Failed committing project file",
                                   {{"path", file.finalPath.string()},
                                    {"reason", std::strerror(errno)}});
                }
                file.ownsTemp = false;
                file.applied = true;
            } else if (file.hadOriginal) {
                if (operations.unlink(file.finalPath) != 0) {
                    throw PkgError(ErrorCode::RPKG012, "Failed removing project file",
                                   {{"path", file.finalPath.string()},
                                    {"reason", std::strerror(errno)}});
                }
                file.applied = true;
            }
        }
    } catch (const PkgError& commitError) {
        std::vector<std::string> rollbackErrors;
        for (auto it = files.rbegin(); it != files.rend(); ++it) {
            if (!it->applied) continue;
            if (it->hadOriginal) {
                if (operations.rename(it->backupPath, it->finalPath) != 0) {
                    guard.preserveBackups.insert(it->backupPath);
                    rollbackErrors.push_back(it->finalPath.string() + " from " +
                                             it->backupPath.string() + ": " +
                                             std::strerror(errno));
                } else {
                    it->ownsBackup = false;
                }
            } else if (operations.unlink(it->finalPath) != 0 && errno != ENOENT) {
                rollbackErrors.push_back(it->finalPath.string() + ": " + std::strerror(errno));
            }
        }
        if (rollbackErrors.empty()) throw;

        std::string rollbackDetail;
        for (const auto& error : rollbackErrors) {
            if (!rollbackDetail.empty()) rollbackDetail += "; ";
            rollbackDetail += error;
        }
        throw PkgError(ErrorCode::RPKG012, "Project file commit failed and rollback was incomplete",
                       {{"commit_error", commitError.what()},
                        {"rollback_error", std::move(rollbackDetail)}});
    }

    for (auto& file : files) {
        if (!file.ownsBackup) continue;
        std::error_code ec;
        if (fs::remove(file.backupPath, ec)) file.ownsBackup = false;
    }
    fsyncDirectoryBestEffort(projectRoot);
}
} // namespace detail

void ResolvedGraph::populateCompileOptions(rook::CompileOptions& opts,
                                           const std::vector<fs::path>& sdkRoots) const {
    opts.sdkRoots = sdkRoots;
    opts.packageGraph.clear();
    opts.rootPackages.clear();
    opts.packages.clear();
    opts.nativeOwners.emplace();
    for (const auto& [id, _] : rootManifest.native) opts.nativeOwners->emplace(id, "");

    for (const auto& [id, node] : nodes) {
        for (const auto& [component, _] : node.manifest.native)
            opts.nativeOwners->emplace(component, id);
        rook::PackageContext ctx;
        ctx.root = node.root;
        ctx.entry = node.entry;
        ctx.declaredName = node.manifest.name;
        ctx.imports = node.imports;
        ctx.identity = node.isLocal ? "local:" + node.manifest.name : id;
        opts.packageGraph.emplace(id, std::move(ctx));
    }

    for (const auto& [alias, targetId] : rootImports) {
        opts.rootPackages.emplace(alias, targetId);
        if (auto it = nodes.find(targetId); it != nodes.end()) {
            opts.packages.emplace(alias, it->second.entry);
        }
    }
}

namespace {

class GraphSolver {
public:
    GraphSolver(const PackageCache& cache, const ManagerOptions& opts,
                std::optional<Lockfile> existingLock, std::set<std::string> updateIds,
                bool updateAll, bool runAdmission)
        : cache_(cache), opts_(opts), existingLock_(std::move(existingLock)),
          updateIds_(std::move(updateIds)), updateAll_(updateAll),
          runAdmission_(runAdmission) {}

    ResolvedGraph solve(const fs::path& projectRoot, const Manifest& rootManifest,
                        ManifestRole rootRole = ManifestRole::RootProject) {
        std::error_code ec;
        rootCanonicalDir_ = fs::canonical(projectRoot, ec);
        if (ec) {
            rootCanonicalDir_ = fs::weakly_canonical(fs::absolute(projectRoot));
        }
        rootManifest_ = rootManifest;
        rootRole_ = rootRole;

        if (opts_.frozen) {
            validateFrozenPreconditions();
        }

        // Fixed-point single-version resolution loop:
        // In almost all graphs (including diamonds), 1 or 2 passes converge immediately.
        // Upper bound prevents infinite oscillation on pathological graphs.
        for (int iteration = 0; iteration < 32; ++iteration) {
            requirements_.clear();
            nodes_.clear();
            rootImports_.clear();
            localNamesToId_.clear();
            gitNamesToId_.clear();
            topologicalOrder_.clear();
            visitingStack_.clear();
            visitState_.clear();

            // Seed root requirements and traverse graph DFS in deterministic sorted alias order
            bool needsReconverge = false;
            expandDependencies(
                /*ownerId=*/"",
                /*ownerLabel=*/rootManifest_.name,
                /*ownerChain=*/rootManifest_.name,
                /*ownerDir=*/rootCanonicalDir_,
                rootManifest_,
                /*depth=*/0,
                needsReconverge);

            if (!needsReconverge) {
                break;
            }
            if (iteration == 31) {
                throw PkgError(ErrorCode::RPKG007,
                               "Dependency version solver failed to converge within limit");
            }
        }

        if (opts_.frozen) {
            validateFrozenGraphMatchesLock();
        }

        ResolvedGraph graph;
        graph.projectRoot = rootCanonicalDir_;
        graph.rootManifest = rootManifest_;
        graph.rootImports = std::move(rootImports_);
        graph.nodes = std::move(nodes_);
        graph.topologicalOrder = std::move(topologicalOrder_);
        resolveNative(graph);
        if (opts_.frozen && (existingLock_ ? existingLock_->native != graph.lockfile.native
                                         : !graph.lockfile.native.empty()))
            throw PkgError(ErrorCode::RPKG009, "Native metadata or sources differ from rook.lock (--frozen)");

        for (const auto& [_, node] : graph.nodes) {
            if (!node.isLocal) {
                graph.hasGitPackages = true;
                break;
            }
        }

        // Build deterministic Lockfile representation for all resolved Git packages
        graph.lockfile.lockfileVersion = kLockfileVersion;
        for (const auto& [alias, decl] : rootManifest_.dependencies) {
            if (decl.locator.isGit()) {
                graph.lockfile.root.emplace(
                    alias, LockedRootDep{decl.locator.canonicalId(),
                                         decl.locator.formatManifestSpec()});
            }
        }
        for (const auto& [id, node] : graph.nodes) {
            if (node.isLocal) continue;
            LockedPackage lp;
            lp.id = node.id;
            lp.source = node.source;
            lp.version = node.version;
            lp.rev = node.revSummary;
            lp.commit = node.commit;
            lp.integrity = node.integrity;
            for (const auto& [impAlias, targetId] : node.imports) {
                lp.dependencies.emplace(impAlias, targetId);
            }
            graph.lockfile.packages.emplace(lp.id, std::move(lp));
        }

        // Step 9 & 10: Static compiler admission in bottom-up topological order (leaves first!)
        if (runAdmission_) {
            runBottomUpCompilerAdmission(graph);
        }

        return graph;
    }

private:
    const PackageCache& cache_;
    const ManagerOptions& opts_;
    std::optional<Lockfile> existingLock_;
    std::set<std::string> updateIds_;
    bool updateAll_ = false;
    bool runAdmission_ = false;

    fs::path rootCanonicalDir_;
    Manifest rootManifest_;
    ManifestRole rootRole_ = ManifestRole::RootProject;

    // Accumulated requirements per canonical Git ID across passes
    std::map<std::string, std::vector<RequirementRecord>> requirements_;
    // Selected candidate per canonical Git ID across passes
    std::map<std::string, ChosenCandidate> chosenGit_;
    // Remote refs memoization within a single solve operation
    std::map<std::string, RemoteRefs> remoteRefsMemo_;
    // Checked-out package memoization (canonicalId + "@" + commitSha -> CachedPackage)
    std::map<std::string, CachedPackage> checkoutMemo_;

    std::map<std::string, ResolvedNode> nodes_;
    std::map<std::string, std::string> rootImports_;
    std::map<std::string, std::string> localNamesToId_;
    std::map<std::string, std::string> gitNamesToId_;
    std::vector<std::string> topologicalOrder_;

    std::vector<std::pair<std::string, std::string>> visitingStack_; // (nodeId, label)
    std::map<std::string, int> visitState_; // 1 = visiting, 2 = done

    void validateFrozenPreconditions() const {
        const bool hasGitDeps = rootManifest_.hasGitDependencies();
        if (!hasGitDeps && !existingLock_.has_value()) {
            return;
        }
        if (hasGitDeps && !existingLock_.has_value()) {
            throw PkgError(ErrorCode::RPKG009,
                           "Missing rook.lock in --frozen mode",
                           {{"reason", "rook.json declares Git dependencies but rook.lock does not exist"}});
        }
        if (!existingLock_.has_value()) return;

        // Check exact root Git dependency map correspondence against rook.lock
        std::map<std::string, LockedRootDep> expectedRoot;
        for (const auto& [alias, decl] : rootManifest_.dependencies) {
            if (decl.locator.isGit()) {
                expectedRoot.emplace(alias,
                                     LockedRootDep{decl.locator.canonicalId(),
                                                   decl.locator.formatManifestSpec()});
            }
        }
        if (existingLock_->root != expectedRoot) {
            throw PkgError(
                ErrorCode::RPKG009,
                "rook.lock is out of sync with rook.json (--frozen)",
                {{"reason", "direct Git dependencies in rook.json do not match rook.lock root mapping"}});
        }
    }

    void validateFrozenGraphMatchesLock() const {
        if (!existingLock_.has_value()) return;

        // Every resolved Git node must exist in existingLock_ with identical commit, integrity, and deps
        std::size_t gitNodeCount = 0;
        for (const auto& [id, node] : nodes_) {
            if (node.isLocal) continue;
            ++gitNodeCount;
            const auto* locked = existingLock_->findPackage(id);
            if (!locked) {
                throw PkgError(ErrorCode::RPKG009,
                               "Transitive package missing from rook.lock (--frozen)",
                               {{"package", id}});
            }
            if (locked->commit != node.commit || locked->integrity != node.integrity) {
                throw PkgError(ErrorCode::RPKG009,
                               "Resolved package does not match rook.lock (--frozen)",
                               {{"package", id},
                                {"expected_commit", locked->commit},
                                {"actual_commit", node.commit}});
            }
            if (locked->dependencies != node.imports) {
                throw PkgError(ErrorCode::RPKG009,
                               "Package transitive dependencies in rook.lock are out of sync (--frozen)",
                               {{"package", id}});
            }
        }
        if (existingLock_->packages.size() != gitNodeCount) {
            throw PkgError(ErrorCode::RPKG009,
                           "rook.lock contains stale or extra packages not reachable from rook.json (--frozen)");
        }
    }

    const RemoteRefs& getRemoteRefs(const std::string& canonicalId,
                                    const std::string& ownerRepo) {
        auto it = remoteRefsMemo_.find(canonicalId);
        if (it != remoteRefsMemo_.end()) return it->second;
        auto refs = cache_.listRemoteRefs(canonicalId, ownerRepo, opts_.offline);
        auto [ins, _] = remoteRefsMemo_.emplace(canonicalId, std::move(refs));
        return ins->second;
    }

    bool shouldUseLockFor(const std::string& canonicalId) const {
        if (!existingLock_.has_value()) return false;
        if (opts_.frozen) return true;
        if (updateAll_) return false;
        if (updateIds_.contains(canonicalId)) return false;
        return existingLock_->findPackage(canonicalId) != nullptr;
    }

    bool candidateSatisfiesAll(const ChosenCandidate& cand,
                               const std::vector<RequirementRecord>& reqs) const {
        for (const auto& r : reqs) {
            const auto& rev = r.locator.revision;
            switch (rev.kind) {
            case RevisionKind::DefaultLatestRelease:
                if (!cand.resolvedVersion.has_value() || cand.resolvedVersion->isPrerelease()) {
                    return false;
                }
                break;
            case RevisionKind::SemverConstraint:
                if (!cand.resolvedVersion.has_value() || !rev.constraint.has_value() ||
                    !rev.constraint->matches(*cand.resolvedVersion)) {
                    return false;
                }
                break;
            case RevisionKind::ExactTag:
                if (cand.fromLockfile) {
                    const auto* locked = existingLock_ ? existingLock_->findPackage(cand.canonicalId)
                                                       : nullptr;
                    if (!locked) return false;
                    if (locked->rev != rev.tag) {
                        if (!(rev.tagVersion.has_value() && cand.resolvedVersion.has_value() &&
                              *rev.tagVersion == *cand.resolvedVersion)) {
                            return false;
                        }
                    }
                } else {
                    if (cand.revSummary != rev.tag) {
                        // Also check if remote tag resolves to exact same commitSha
                        auto refsIt = remoteRefsMemo_.find(cand.canonicalId);
                        if (refsIt == remoteRefsMemo_.end()) return false;
                        auto tagIt = refsIt->second.tags.find(rev.tag);
                        if (tagIt == refsIt->second.tags.end() || tagIt->second != cand.commitSha) {
                            return false;
                        }
                    }
                }
                break;
            case RevisionKind::CommitSha:
                if (cand.commitSha != rev.commitSha) return false;
                break;
            }
        }
        return true;
    }

    [[noreturn]] void throwConflictError(const std::string& canonicalId,
                                         const std::string& ownerRepo,
                                         const std::vector<RequirementRecord>& reqs,
                                         std::string reason) const {
        std::string details;
        for (std::size_t i = 0; i < reqs.size(); ++i) {
            if (i > 0) details += "\n";
            details += reqs[i].chain + " (requires " + reqs[i].locator.formatManifestSpec() + ")";
        }
        PkgError err(ErrorCode::RPKG007, "Conflicting package version requirements");
        err.addField("package", ownerRepo.empty() ? canonicalId : ownerRepo);
        err.addField("requirements", std::move(details));
        if (!reason.empty()) err.addField("reason", std::move(reason));
        throw err;
    }

    ChosenCandidate selectCandidateForGitPackage(const std::string& canonicalId,
                                                 const std::vector<RequirementRecord>& reqs) {
        const auto& firstLoc = reqs.front().locator;
        const std::string ownerRepo = firstLoc.repoSlug();
        const std::string canonicalSrc = firstLoc.canonicalSource();

        // 1. Check if existing rook.lock already locks a valid entry satisfying ALL requirements!
        //    CRITICAL for mutable Git tag protection: never re-resolve mutable tags upstream
        //    when rook.lock already satisfies the constraint!
        if (shouldUseLockFor(canonicalId)) {
            const auto* locked = existingLock_->findPackage(canonicalId);
            if (locked) {
                bool allLockedOk = true;
                for (const auto& r : reqs) {
                    if (!Lockfile::satisfiesRevision(*locked, r.locator.revision)) {
                        // Also allow SemVer constraint matching locked->version or ExactTag matching locked->version
                        const auto& rev = r.locator.revision;
                        bool ok = false;
                        if (rev.kind == RevisionKind::ExactTag && rev.tagVersion.has_value() &&
                            !locked->version.empty()) {
                            auto lv = tryParseVersion(locked->version);
                            if (lv.has_value() && *lv == *rev.tagVersion) ok = true;
                        }
                        if (!ok) {
                            allLockedOk = false;
                            break;
                        }
                    }
                }
                if (allLockedOk) {
                    ChosenCandidate cand;
                    cand.canonicalId = canonicalId;
                    cand.ownerRepo = ownerRepo;
                    cand.canonicalSource = locked->source.empty() ? canonicalSrc : locked->source;
                    cand.commitSha = locked->commit;
                    cand.resolvedVersion = locked->version.empty()
                                               ? std::nullopt
                                               : tryParseVersion(locked->version);
                    cand.versionStr = locked->version;
                    cand.revSummary = locked->rev;
                    cand.expectedIntegrity = locked->integrity;
                    cand.fromLockfile = true;
                    return cand;
                }
                if (opts_.frozen) {
                    throw PkgError(
                        ErrorCode::RPKG009,
                        "Locked package version does not satisfy dependency requirement (--frozen)",
                        {{"package", ownerRepo},
                         {"locked_version", locked->version.empty() ? locked->commit : locked->version},
                         {"requirement", reqs.back().chain}});
                }
            } else if (opts_.frozen) {
                throw PkgError(ErrorCode::RPKG009,
                               "Required package missing from rook.lock (--frozen)",
                               {{"package", ownerRepo}, {"requirement", reqs.back().chain}});
            }
        }

        if (opts_.cacheOnlyNoFetch) {
            throw PkgError(ErrorCode::RPKG010,
                           "Uncached or unlocked Git dependency in non-fetching editor session",
                           {{"package", ownerRepo}});
        }

        // 2. Classify all requirements on this canonical package
        std::optional<std::string> requiredSha;
        std::vector<std::string> exactTags;
        std::vector<Constraint> constraints;
        bool hasDefaultLatest = false;

        for (const auto& r : reqs) {
            const auto& rev = r.locator.revision;
            switch (rev.kind) {
            case RevisionKind::CommitSha:
                if (requiredSha.has_value() && *requiredSha != rev.commitSha) {
                    throwConflictError(canonicalId, ownerRepo, reqs,
                                       "incompatible exact Git commit SHAs requested");
                }
                requiredSha = rev.commitSha;
                break;
            case RevisionKind::ExactTag:
                if (std::ranges::find(exactTags, rev.tag) == exactTags.end()) {
                    exactTags.push_back(rev.tag);
                }
                break;
            case RevisionKind::SemverConstraint:
                if (rev.constraint.has_value()) {
                    constraints.push_back(*rev.constraint);
                } else {
                    constraints.push_back(Constraint::parse(rev.raw, ErrorCode::RPKG006));
                }
                break;
            case RevisionKind::DefaultLatestRelease:
                hasDefaultLatest = true;
                break;
            }
        }

        // Pure single CommitSha with zero tags or SemVer constraints -> no ls-remote needed!
        if (requiredSha.has_value() && exactTags.empty() && constraints.empty() &&
            !hasDefaultLatest) {
            // Verify commit availability if offline via resolveRevision
            (void)cache_.resolveRevision(canonicalId, ownerRepo, reqs.front().locator.revision,
                                         opts_.offline);
            ChosenCandidate cand;
            cand.canonicalId = canonicalId;
            cand.ownerRepo = ownerRepo;
            cand.canonicalSource = canonicalSrc;
            cand.commitSha = *requiredSha;
            cand.revSummary = *requiredSha;
            return cand;
        }

        // Otherwise inspect remote tags via `git ls-remote` (online; throws RPKG010 if offline)
        const RemoteRefs& refs = getRemoteRefs(canonicalId, ownerRepo);

        // If exact tags are requested, resolve them in refs.tags
        std::optional<std::string> tagCommit;
        std::optional<Version> tagSemver;
        std::string chosenTag;
        for (const auto& tag : exactTags) {
            auto it = refs.tags.find(tag);
            if (it == refs.tags.end()) {
                throw PkgError(ErrorCode::RPKG006, "Requested Git tag does not exist",
                               {{"repository", ownerRepo},
                                {"tag", tag},
                                {"reason", "tag not found in remote repository"}});
            }
            if (tagCommit.has_value() && *tagCommit != it->second) {
                throwConflictError(canonicalId, ownerRepo, reqs,
                                   "conflicting exact Git tags resolve to different commits");
            }
            tagCommit = it->second;
            chosenTag = tag;
            if (auto tv = tryParseTagVersion(tag)) {
                tagSemver = *tv;
            }
        }

        if (requiredSha.has_value() && tagCommit.has_value() && *requiredSha != *tagCommit) {
            throwConflictError(canonicalId, ownerRepo, reqs,
                               "requested commit SHA conflicts with requested Git tag '" +
                                   chosenTag + "'");
        }

        if (requiredSha.has_value() || tagCommit.has_value()) {
            const std::string finalSha = requiredSha.value_or(*tagCommit);
            // If there are also SemVer constraints, verify compatibility!
            std::optional<Version> matchedVer = tagSemver;
            if (!matchedVer.has_value()) {
                // Check if any SemVer tag in remote points to finalSha
                for (const auto& [tName, tSha] : refs.tags) {
                    if (tSha == finalSha) {
                        if (auto v = tryParseTagVersion(tName)) {
                            if (!matchedVer.has_value() || v->compare(*matchedVer) > 0) {
                                matchedVer = *v;
                            }
                        }
                    }
                }
            }
            if (!constraints.empty() || hasDefaultLatest) {
                if (!matchedVer.has_value()) {
                    throwConflictError(
                        canonicalId, ownerRepo, reqs,
                        "pinned commit/tag has no SemVer version matching version constraint");
                }
                if (hasDefaultLatest && matchedVer->isPrerelease()) {
                    throwConflictError(canonicalId, ownerRepo, reqs,
                                       "pinned prerelease tag conflicts with stable release requirement");
                }
                for (const auto& c : constraints) {
                    if (!c.matches(*matchedVer)) {
                        throwConflictError(canonicalId, ownerRepo, reqs,
                                           "pinned revision " + matchedVer->toString() +
                                               " does not satisfy constraint '" + c.raw() + "'");
                    }
                }
            }

            ChosenCandidate cand;
            cand.canonicalId = canonicalId;
            cand.ownerRepo = ownerRepo;
            cand.canonicalSource = canonicalSrc;
            cand.commitSha = finalSha;
            cand.resolvedVersion = matchedVer;
            if (matchedVer.has_value()) cand.versionStr = matchedVer->toString();
            cand.revSummary = !chosenTag.empty() ? chosenTag : finalSha;
            return cand;
        }

        // Pure SemVer constraints and/or DefaultLatestRelease:
        struct TagEntry {
            Version ver;
            std::string tag;
            std::string sha;
        };
        std::vector<TagEntry> semverTags;
        for (const auto& [tName, tSha] : refs.tags) {
            if (auto v = tryParseTagVersion(tName)) {
                semverTags.push_back(TagEntry{std::move(*v), tName, tSha});
            }
        }

        if (semverTags.empty()) {
            throw PkgError(
                ErrorCode::RPKG006, "Repository has no SemVer release tags",
                {{"repository", ownerRepo},
                 {"reason", "no SemVer tags (e.g. v1.0.0) found in remote repository"}});
        }

        bool allowPrerelease = false;
        for (const auto& c : constraints) {
            if (c.hasPrerelease()) allowPrerelease = true;
        }
        if (hasDefaultLatest && constraints.empty()) {
            allowPrerelease = false;
        }

        auto preferTagSpelling = [](std::string_view candTag, std::string_view curTag) {
            const bool cv = !candTag.empty() && candTag.front() == 'v';
            const bool ov = !curTag.empty() && curTag.front() == 'v';
            if (cv != ov) return cv;
            return candTag < curTag;
        };

        const TagEntry* bestStable = nullptr;
        const TagEntry* bestAny = nullptr;
        for (const auto& entry : semverTags) {
            bool matchesAll = true;
            for (const auto& c : constraints) {
                if (!c.matches(entry.ver)) {
                    matchesAll = false;
                    break;
                }
            }
            if (!matchesAll) continue;

            if (!entry.ver.isPrerelease()) {
                if (!bestStable || entry.ver.compare(bestStable->ver) > 0 ||
                    (entry.ver.compare(bestStable->ver) == 0 &&
                     preferTagSpelling(entry.tag, bestStable->tag))) {
                    bestStable = &entry;
                }
            }
            if (!bestAny || entry.ver.compare(bestAny->ver) > 0 ||
                (entry.ver.compare(bestAny->ver) == 0 &&
                 preferTagSpelling(entry.tag, bestAny->tag))) {
                bestAny = &entry;
            }
        }

        const TagEntry* winner = (!allowPrerelease && bestStable) ? bestStable
                                 : (allowPrerelease ? bestAny : bestStable);
        if (!winner) {
            if (constraints.size() >= 2) {
                throwConflictError(canonicalId, ownerRepo, reqs,
                                   "no version of '" + ownerRepo +
                                       "' satisfies all version constraints");
            }
            throw PkgError(
                ErrorCode::RPKG006, "No matching SemVer version found",
                {{"repository", ownerRepo},
                 {"requirement", reqs.front().chain},
                 {"reason", "no remote SemVer tag satisfies requested version constraint"}});
        }

        ChosenCandidate cand;
        cand.canonicalId = canonicalId;
        cand.ownerRepo = ownerRepo;
        cand.canonicalSource = canonicalSrc;
        cand.commitSha = winner->sha;
        cand.resolvedVersion = winner->ver;
        cand.versionStr = winner->ver.toString();
        cand.revSummary = summarizeRevision(reqs.front().locator.revision);
        return cand;
    }

    CachedPackage checkoutChosen(const ChosenCandidate& cand) {
        const std::string memoKey =
            cand.canonicalId + "@" + cand.commitSha + "@" + cand.expectedIntegrity.value_or("");
        auto it = checkoutMemo_.find(memoKey);
        if (it != checkoutMemo_.end()) return it->second;

        CachedPackage pkg;
        if (opts_.cacheOnlyNoFetch) {
            auto cached =
                cache_.tryGetCachedCommit(cand.canonicalId, cand.commitSha, cand.expectedIntegrity);
            if (!cached.has_value()) {
                throw PkgError(ErrorCode::RPKG010,
                               "Package commit not present in local package cache",
                               {{"repository", cand.ownerRepo}, {"commit", cand.commitSha}});
            }
            pkg = std::move(*cached);
        } else {
            pkg = cache_.checkoutCommit(cand.canonicalId, cand.ownerRepo, cand.commitSha,
                                        cand.expectedIntegrity, opts_.offline);
        }
        checkoutMemo_.emplace(memoKey, pkg);
        return pkg;
    }

    void checkCycleAndLimits(const std::string& targetId, const std::string& targetLabel,
                             std::size_t nextDepth) {
        if (nextDepth > kMaxGraphDepth) {
            throw PkgError(ErrorCode::RPKG008,
                           "Dependency graph depth exceeds maximum limit (" +
                               std::to_string(kMaxGraphDepth) + ")",
                           {{"package", targetLabel}});
        }
        if (targetId == canonicalLocalNodeId(rootCanonicalDir_)) {
            std::string cycleChain = rootManifest_.name;
            for (const auto& [_, lbl] : visitingStack_) cycleChain += " -> " + lbl;
            cycleChain += " -> " + rootManifest_.name;
            throw PkgError(ErrorCode::RPKG008,
                           "Detected cyclic dependency involving root project '" +
                               rootManifest_.name + "'",
                           {{"cycle", std::move(cycleChain)}});
        }
        auto stIt = visitState_.find(targetId);
        if (stIt != visitState_.end() && stIt->second == 1) {
            std::string cycleChain = rootManifest_.name;
            for (const auto& [ _, lbl] : visitingStack_) {
                cycleChain += " -> " + lbl;
            }
            cycleChain += " -> " + targetLabel;
            throw PkgError(ErrorCode::RPKG008,
                           "Detected cyclic dependency in package graph",
                           {{"cycle", std::move(cycleChain)}});
        }
    }

    void expandDependencies(const std::string& ownerId,
                            const std::string& ownerLabel,
                            const std::string& ownerChain,
                            const fs::path& ownerDir,
                            const Manifest& ownerManifest,
                            std::size_t depth,
                            bool& needsReconverge) {
        const bool ownerIsRemoteGit =
            (!ownerId.empty() && ownerId.starts_with("github:")) ||
            (ownerId.empty() && rootRole_ == ManifestRole::GitLibrary);
        for (const auto& [alias, decl] : ownerManifest.dependencies) {
            if (decl.locator.isLocal()) {
                if (ownerIsRemoteGit) {
                    throw PkgError(
                        ErrorCode::RPKG002, "Invalid package manifest",
                        {{"package", ownerManifest.name},
                         {"dependency", alias},
                         {"reason", "publishable/remote Git library cannot depend on local path '" +
                                        decl.rawSpec + "'"}});
                }
                resolveLocalEdge(ownerId, ownerLabel, ownerChain, ownerDir, alias, decl, depth + 1,
                                 needsReconverge);
            } else {
                resolveGitEdge(ownerId, ownerLabel, ownerChain, alias, decl, depth + 1,
                               needsReconverge);
            }
        }
    }

    void resolveLocalEdge(const std::string& ownerId,
                          const std::string& /*ownerLabel*/,
                          const std::string& ownerChain,
                          const fs::path& ownerDir,
                          const std::string& alias,
                          const DependencyDecl& decl,
                          std::size_t nextDepth,
                          bool& needsReconverge) {
        std::error_code ec;
        fs::path targetPath = ownerDir / decl.locator.localPath;
        if (!fs::exists(targetPath, ec) || !fs::is_directory(targetPath, ec)) {
            throw PkgError(ErrorCode::RPKG001, "Local dependency directory does not exist",
                           {{"dependency", alias},
                            {"path", targetPath.string()},
                            {"chain", ownerChain + " -> " + alias}});
        }
        fs::path canonicalDir = fs::canonical(targetPath, ec);
        if (ec) {
            throw PkgError(ErrorCode::RPKG001, "Cannot resolve local dependency directory",
                           {{"dependency", alias}, {"path", targetPath.string()}});
        }

        const std::string nodeId = canonicalLocalNodeId(canonicalDir);
        checkCycleAndLimits(nodeId, alias, nextDepth);

        if (ownerId.empty()) {
            rootImports_[alias] = nodeId;
        } else {
            nodes_.at(ownerId).imports[alias] = nodeId;
        }

        if (visitState_[nodeId] == 2) {
            return;
        }

        if (nodes_.size() >= kMaxGraphPackages) {
            throw PkgError(ErrorCode::RPKG008,
                           "Dependency graph exceeds maximum package count (" +
                               std::to_string(kMaxGraphPackages) + ")");
        }

        Manifest depManifest = Manifest::loadFromDir(canonicalDir, ManifestRole::LocalDependency,
                                                     canonicalDir.string(), true);
        fs::path entryFile = depManifest.validateEntryOnDisk(canonicalDir, canonicalDir.string());

        // Check local vs local or local vs remote identity collisions by declared name
        if (auto gitIt = gitNamesToId_.find(depManifest.name); gitIt != gitNamesToId_.end()) {
            throw PkgError(ErrorCode::RPKG007,
                           "Conflicting local and remote packages declaring name '" +
                               depManifest.name + "'",
                           {{"local_package", canonicalDir.string()},
                            {"remote_package", gitIt->second}});
        }
        if (auto locIt = localNamesToId_.find(depManifest.name);
            locIt != localNamesToId_.end() && locIt->second != nodeId) {
            throw PkgError(ErrorCode::RPKG007,
                           "Conflicting local packages named '" + depManifest.name + "'",
                           {{"first", locIt->second}, {"second", nodeId}});
        }
        localNamesToId_[depManifest.name] = nodeId;

        ResolvedNode node;
        node.id = nodeId;
        node.displayName = depManifest.name;
        node.repoSlug = decl.locator.localPath;
        node.version = depManifest.version.has_value() ? depManifest.version->toString() : "";
        node.source = decl.locator.localPath;
        node.isLocal = true;
        node.root = canonicalDir;
        node.entry = entryFile;
        node.manifest = depManifest;

        nodes_.emplace(nodeId, std::move(node));

        visitState_[nodeId] = 1;
        visitingStack_.emplace_back(nodeId, depManifest.name);
        expandDependencies(nodeId, depManifest.name, ownerChain + " -> " + depManifest.name,
                           canonicalDir, nodes_.at(nodeId).manifest, nextDepth, needsReconverge);
        visitingStack_.pop_back();
        visitState_[nodeId] = 2;
        topologicalOrder_.push_back(nodeId);
    }

    void resolveGitEdge(const std::string& ownerId,
                        const std::string& ownerLabel,
                        const std::string& ownerChain,
                        const std::string& alias,
                        const DependencyDecl& decl,
                        std::size_t nextDepth,
                        bool& needsReconverge) {
        const std::string canonicalId = decl.locator.canonicalId();
        const std::string reqLabel = decl.locator.repoSlug() + "@" +
                                     summarizeRevision(decl.locator.revision);
        const std::string chainStr = ownerChain + " -> " + reqLabel;

        checkCycleAndLimits(canonicalId, decl.locator.repoSlug(), nextDepth);

        requirements_[canonicalId].push_back(
            RequirementRecord{ownerLabel, chainStr, alias, decl.locator});
        const auto& allReqsForId = requirements_.at(canonicalId);

        auto chosenIt = chosenGit_.find(canonicalId);
        if (chosenIt == chosenGit_.end()) {
            ChosenCandidate selected = selectCandidateForGitPackage(canonicalId, allReqsForId);
            chosenIt = chosenGit_.emplace(canonicalId, std::move(selected)).first;
        } else if (!candidateSatisfiesAll(chosenIt->second, allReqsForId)) {
            // Re-solve across ALL collected requirements for this canonical package!
            ChosenCandidate updated = selectCandidateForGitPackage(canonicalId, allReqsForId);
            const bool changed = (updated.commitSha != chosenIt->second.commitSha);
            chosenIt->second = std::move(updated);
            if (changed && nodes_.contains(canonicalId)) {
                // Previously expanded node for canonicalId used a different version; trigger clean re-pass!
                needsReconverge = true;
                return;
            }
        }

        if (ownerId.empty()) {
            rootImports_[alias] = canonicalId;
        } else {
            nodes_.at(ownerId).imports[alias] = canonicalId;
        }

        if (visitState_[canonicalId] == 2) {
            return;
        }

        if (nodes_.size() >= kMaxGraphPackages) {
            throw PkgError(ErrorCode::RPKG008,
                           "Dependency graph exceeds maximum package count (" +
                               std::to_string(kMaxGraphPackages) + ")");
        }

        const ChosenCandidate cand = chosenIt->second;

        // Steps 1-2: Checkout verified immutable commit tree from PackageCache
        CachedPackage cached = checkoutChosen(cand);

        // Steps 3-8: Strict manifest, schema, type=="library", entry containment, SemVer, and "rook" check!
        Manifest pkgManifest = Manifest::loadFromDir(cached.pkgDir, ManifestRole::GitLibrary,
                                                     cand.ownerRepo, false);
        fs::path canonicalEntry = pkgManifest.validateEntryOnDisk(cached.pkgDir, cand.ownerRepo);
        requirePackageName(decl.locator, pkgManifest);

        // Check local vs remote identity collision
        if (auto locIt = localNamesToId_.find(pkgManifest.name); locIt != localNamesToId_.end()) {
            throw PkgError(ErrorCode::RPKG007,
                           "Conflicting local and remote packages declaring name '" +
                               pkgManifest.name + "'",
                           {{"local_package", locIt->second},
                            {"remote_package", cand.ownerRepo}});
        }
        gitNamesToId_.emplace(pkgManifest.name, canonicalId);

        std::string resolvedVerStr = cand.versionStr;
        if (resolvedVerStr.empty() && pkgManifest.version.has_value()) {
            resolvedVerStr = pkgManifest.version->toString();
        }

        ResolvedNode node;
        node.id = canonicalId;
        node.displayName = pkgManifest.name;
        node.repoSlug = cand.ownerRepo;
        node.version = resolvedVerStr;
        node.source = cand.canonicalSource;
        node.revSummary = cand.revSummary;
        node.commit = cached.commitSha;
        node.integrity = cached.integrity;
        node.isLocal = false;
        node.root = fs::canonical(cached.pkgDir);
        node.entry = canonicalEntry;
        node.manifest = std::move(pkgManifest);

        const std::string nodeLabel =
            node.displayName + (node.version.empty() ? "" : "@" + node.version);
        nodes_.emplace(canonicalId, std::move(node));

        visitState_[canonicalId] = 1;
        visitingStack_.emplace_back(canonicalId, nodeLabel);
        expandDependencies(canonicalId, nodeLabel, ownerChain + " -> " + nodeLabel,
                           nodes_.at(canonicalId).root, nodes_.at(canonicalId).manifest, nextDepth,
                           needsReconverge);
        visitingStack_.pop_back();
        visitState_[canonicalId] = 2;
        topologicalOrder_.push_back(canonicalId);
    }

    void runBottomUpCompilerAdmission(const ResolvedGraph& graph) const {
        rook::CompileOptions baseOpts;
        graph.populateCompileOptions(baseOpts, opts_.sdkRoots);
        baseOpts.requireMain = false;

        // Compile every remote library in bottom-up topological order (leaves first!)
        // NEVER instantiate VM or execute any package code, tests, or main()!
        for (const std::string& nodeId : graph.topologicalOrder) {
            const auto& node = graph.nodes.at(nodeId);
            if (node.isLocal) continue;

            rook::CompileOptions pkgOpts;
            pkgOpts.requireMain = false;
            pkgOpts.sdkRoots = opts_.sdkRoots;
            pkgOpts.packageGraph = baseOpts.packageGraph;
            pkgOpts.nativeOwners = baseOpts.nativeOwners;
            // Ensure stdlib roots are reachable even if compiler searches roots fallback
            pkgOpts.roots = {node.root / "src", node.root};
            pkgOpts.roots.insert(pkgOpts.roots.end(), opts_.sdkRoots.begin(), opts_.sdkRoots.end());

            std::string chainInfo;
            if (auto reqIt = requirements_.find(nodeId);
                reqIt != requirements_.end() && !reqIt->second.empty()) {
                chainInfo = reqIt->second.front().chain;
            }

            try {
                (void)rook::compile(node.entry, pkgOpts);
            } catch (const rook::Diagnostic& d) {
                std::string locStr = d.path + ":" + std::to_string(d.loc.line) + ":" +
                                     std::to_string(d.loc.column);
                PkgError err(ErrorCode::RPKG005,
                             "Package source failed Rook compiler validation");
                err.addField("package", node.displayName +
                                            (node.version.empty() ? "" : " v" + node.version));
                err.addField("repository", node.repoSlug);
                if (!chainInfo.empty()) err.addField("dependency_chain", chainInfo);
                err.addField("location", std::move(locStr));
                err.addField("diagnostic", d.message);
                throw err;
            } catch (const std::exception& e) {
                PkgError err(ErrorCode::RPKG005,
                             "Package source failed Rook compiler validation");
                err.addField("package", node.displayName);
                err.addField("repository", node.repoSlug);
                if (!chainInfo.empty()) err.addField("dependency_chain", chainInfo);
                err.addField("diagnostic", e.what());
                throw err;
            }
        }
    }
};

} // namespace

PackageManager::PackageManager(ManagerOptions opts)
    : opts_(std::move(opts)),
      cache_(opts_.cacheRoot ? *opts_.cacheRoot : PackageCache::resolveCacheRoot(), opts_.bundles) {}

ResolvedGraph PackageManager::resolveProject(const fs::path& projectRoot,
                                             bool runCompilerAdmission) const {
    Manifest rootManifest =
        Manifest::loadFromDir(projectRoot, ManifestRole::RootProject, {}, false);
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(projectRoot);

    GraphSolver solver(cache_, opts_, std::move(existingLock), {}, /*updateAll=*/false,
                       runCompilerAdmission);
    return solver.solve(projectRoot, rootManifest, ManifestRole::RootProject);
}

void PackageManager::addDependency(const fs::path& projectRoot, std::string_view spec,
                                   std::optional<std::string> aliasOverride) const {
    add(projectRoot, spec, std::move(aliasOverride), nullptr);
}

void PackageManager::addRelease(const fs::path& projectRoot, const Release& release,
                                std::optional<std::string> aliasOverride) const {
    add(projectRoot, release.spec(), std::move(aliasOverride), &release);
}

void PackageManager::add(const fs::path& projectRoot, std::string_view spec,
                         std::optional<std::string> aliasOverride, const Release* release) const {
    if (opts_.frozen) {
        throw PkgError(ErrorCode::RPKG009, "Cannot modify dependencies with --frozen");
    }

    auto opLock = cache_.lockProject(projectRoot);
    std::error_code ec;
    fs::path canonicalProjectRoot = fs::canonical(projectRoot, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG001, "Invalid project directory",
                       {{"path", projectRoot.string()}});
    }

    std::string sourceText;
    Manifest rootManifest = Manifest::loadFromDir(canonicalProjectRoot, ManifestRole::RootProject,
                                                  {}, false, &sourceText);
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(canonicalProjectRoot);

    if (aliasOverride.has_value() && !isValidRookIdentifier(*aliasOverride)) {
        throw PkgError(
            ErrorCode::RPKG002, "Invalid dependency import alias",
            {{"alias", *aliasOverride},
             {"reason", "alias must be a valid Rook identifier and not a reserved keyword"}});
    }

    // Classify local path vs GitHub locator relative to current working directory / projectRoot
    Locator loc = Locator::parseCliArg(spec, fs::current_path());
    if (!loc.isLocal()) {
        // Also check relative to projectRoot in case cwd != projectRoot
        Locator relProj = Locator::parse(spec, canonicalProjectRoot);
        if (relProj.isLocal()) loc = std::move(relProj);
    }

    std::string alias;
    std::string manifestSpec;
    std::set<std::string> forceUpdateIds;

    if (loc.isLocal()) {
        fs::path targetInput = fs::exists(fs::current_path() / loc.localPath, ec)
                                   ? (fs::current_path() / loc.localPath)
                                   : (canonicalProjectRoot / loc.localPath);
        if (!fs::exists(targetInput, ec) || !fs::is_directory(targetInput, ec)) {
            throw PkgError(ErrorCode::RPKG001, "Local package directory not found",
                           {{"path", loc.localPath}});
        }
        fs::path canonicalTarget = fs::canonical(targetInput, ec);
        if (ec) {
            throw PkgError(ErrorCode::RPKG001, "Cannot resolve local package path",
                           {{"path", loc.localPath}});
        }
        if (canonicalTarget == canonicalProjectRoot) {
            throw PkgError(ErrorCode::RPKG008, "Package cannot depend on itself (cyclic self-dependency)");
        }

        Manifest localPkg = Manifest::loadFromDir(canonicalTarget, ManifestRole::LocalDependency,
                                                  canonicalTarget.string(), true);
        if (localPkg.name == rootManifest.name && !aliasOverride.has_value()) {
            throw PkgError(ErrorCode::RPKG008,
                           "Cannot depend on package with same name as root project ('" +
                               localPkg.name + "')");
        }

        alias = aliasOverride.value_or(localPkg.name);
        manifestSpec = fs::relative(canonicalTarget, canonicalProjectRoot, ec).generic_string();
        if (ec || manifestSpec.empty()) {
            manifestSpec = canonicalTarget.generic_string();
        }
        loc.localPath = manifestSpec;
        loc.raw = manifestSpec;
    } else {
        // Remote Git dependency:
        // Step 1-2: Resolve revision first (especially DefaultLatestRelease -> highest stable SemVer tag -> ^X.Y.Z!)
        const std::string canonicalId = loc.canonicalId();
        const std::string ownerRepo = loc.repoSlug();

        // Check duplicate canonical Git identity already declared in rook.json
        for (const auto& [existingAlias, existingDecl] : rootManifest.dependencies) {
            if (existingDecl.locator.isGit() &&
                existingDecl.locator.canonicalId() == canonicalId &&
                (!aliasOverride.has_value() || *aliasOverride != existingAlias)) {
                throw PkgError(
                    ErrorCode::RPKG002,
                    "Repository is already declared in dependencies",
                    {{"repository", ownerRepo}, {"existing_alias", existingAlias}});
            }
        }

        ResolvedRevision rev =
            cache_.resolveRevision(canonicalId, ownerRepo, loc.revision, opts_.offline);
        CachedPackage checkedOut =
            cache_.checkoutCommit(canonicalId, ownerRepo, rev.commitSha,
                                  release ? std::optional(release->integrity) : std::nullopt,
                                  opts_.offline);

        // Step 3-8: Validate remote package manifest BEFORE choosing default alias!
        Manifest remoteManifest = Manifest::loadFromDir(
            checkedOut.pkgDir, ManifestRole::GitLibrary, ownerRepo, false);
        (void)remoteManifest.validateEntryOnDisk(checkedOut.pkgDir, ownerRepo);
        requirePackageName(loc, remoteManifest);

        if (release && (release->name != remoteManifest.name ||
                        !release->version.exactEquals(*remoteManifest.version)))
            throw PkgError(ErrorCode::RPKG009, "Registry release does not match package manifest",
                           {{"name", release->name}, {"version", release->version.toString()}});
        alias = aliasOverride.value_or(remoteManifest.name);
        if (alias == rootManifest.name && !aliasOverride.has_value()) {
            throw PkgError(ErrorCode::RPKG002,
                           "Dependency name '" + alias +
                               "' conflicts with root project name (use --as <alias>)");
        }

        if (loc.revision.kind == RevisionKind::DefaultLatestRelease) {
            if (!rev.version.has_value()) {
                throw PkgError(ErrorCode::RPKG006, "Repository has no SemVer release tags",
                               {{"repository", ownerRepo}});
            }
            manifestSpec = loc.formatCaretManifestSpec(*rev.version);
            loc = Locator::parseManifestSpec(manifestSpec);
        } else {
            manifestSpec = loc.formatManifestSpec();
            loc = Locator::parseManifestSpec(manifestSpec);
        }
        forceUpdateIds.insert(canonicalId);
    }

    if (rootManifest.dependencies.contains(alias)) {
        throw PkgError(ErrorCode::RPKG002, "Package dependency alias already exists: " + alias,
                       {{"alias", alias}});
    }

    // Stage updated manifest in memory ONLY
    Manifest candidateManifest = rootManifest;
    candidateManifest.dependencies.emplace(
        alias, DependencyDecl{alias, manifestSpec, std::move(loc)});
    const std::string manifestText = editDependency(sourceText, alias, manifestSpec);

    // Re-validate full candidate manifest schema (including duplicate identity checks)
    (void)Manifest::parseJson(manifestText, ManifestRole::RootProject, canonicalProjectRoot);

    // Solve full graph + run 10-step bottom-up compiler admission BEFORE touching disk!
    GraphSolver solver(cache_, opts_, existingLock, forceUpdateIds, /*updateAll=*/false,
                       /*runAdmission=*/true);
    ResolvedGraph solved =
        solver.solve(canonicalProjectRoot, candidateManifest, ManifestRole::RootProject);

    if (release) {
        const auto& entry = solved.lockfile.packages.at(release->source.canonicalId());
        if (entry.commit != release->source.revision.commitSha ||
            entry.integrity != release->integrity || entry.version != release->version.toString())
            throw PkgError(ErrorCode::RPKG009, "Resolved lockfile differs from registry release");
    }

    // Stage and atomically commit rook.json (and rook.lock when Git packages exist or rook.lock existed)
    std::vector<std::pair<std::string, std::string>> writes;
    writes.emplace_back("rook.json", manifestText);
    if (solved.needsLock() || existingLock.has_value()) {
        writes.emplace_back("rook.lock", solved.lockfile.toJsonString());
    }
    requireUnchangedManifest(canonicalProjectRoot, sourceText);
    atomicCommitProjectFiles(canonicalProjectRoot, writes);
}

void PackageManager::removeDependency(const fs::path& projectRoot,
                                      std::string_view aliasOrName) const {
    if (opts_.frozen) {
        throw PkgError(ErrorCode::RPKG009, "Cannot modify dependencies with --frozen");
    }

    auto opLock = cache_.lockProject(projectRoot);
    std::error_code ec;
    fs::path canonicalProjectRoot = fs::canonical(projectRoot, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG001, "Invalid project directory",
                       {{"path", projectRoot.string()}});
    }

    std::string sourceText;
    Manifest rootManifest = Manifest::loadFromDir(canonicalProjectRoot, ManifestRole::RootProject,
                                                  {}, false, &sourceText);
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(canonicalProjectRoot);

    std::string keyToRemove;
    if (rootManifest.dependencies.contains(std::string(aliasOrName))) {
        keyToRemove = std::string(aliasOrName);
    } else {
        // Also allow matching by canonical repo slug or repo name if unambiguous
        std::vector<std::string> matches;
        for (const auto& [alias, decl] : rootManifest.dependencies) {
            if (decl.locator.isGit() &&
                (decl.locator.repoSlug() == aliasOrName ||
                 decl.locator.canonicalRepoSlug() == aliasOrName ||
                 decl.locator.repo == aliasOrName || decl.locator.lowerRepo == aliasOrName ||
                 decl.locator.canonicalId() == aliasOrName)) {
                matches.push_back(alias);
            }
        }
        if (matches.size() == 1) {
            keyToRemove = matches.front();
        }
    }

    if (keyToRemove.empty()) {
        throw PkgError(ErrorCode::RPKG002,
                       "unknown dependency: " + std::string(aliasOrName));
    }

    Manifest candidateManifest = rootManifest;
    candidateManifest.dependencies.erase(keyToRemove);
    const std::string manifestText = editDependency(sourceText, keyToRemove, std::nullopt);
    (void)Manifest::parseJson(manifestText, ManifestRole::RootProject, canonicalProjectRoot);

    GraphSolver solver(cache_, opts_, existingLock, {}, /*updateAll=*/false,
                       /*runAdmission=*/true);
    ResolvedGraph solved =
        solver.solve(canonicalProjectRoot, candidateManifest, ManifestRole::RootProject);

    std::vector<std::pair<std::string, std::string>> writes;
    std::vector<std::string> removals;
    writes.emplace_back("rook.json", manifestText);
    if (solved.needsLock()) {
        writes.emplace_back("rook.lock", solved.lockfile.toJsonString());
    } else if (existingLock.has_value()) {
        removals.emplace_back("rook.lock");
    }
    requireUnchangedManifest(canonicalProjectRoot, sourceText);
    atomicCommitProjectFiles(canonicalProjectRoot, writes, removals);
}

void PackageManager::listDependencies(const fs::path& projectRoot, std::ostream& out) const {
    Manifest rootManifest =
        Manifest::loadFromDir(projectRoot, ManifestRole::RootProject, {}, false);
    for (const auto& [alias, decl] : rootManifest.dependencies) {
        out << alias << " " << decl.rawSpec << "\n";
    }
}

ResolvedGraph PackageManager::install(const fs::path& projectRoot) const {
    std::error_code ec;
    fs::path canonicalProjectRoot = fs::canonical(projectRoot, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG001, "Invalid project directory",
                       {{"path", projectRoot.string()}});
    }

    std::optional<FileLock> opLock;
    if (!opts_.frozen) {
        opLock.emplace(cache_.lockProject(canonicalProjectRoot));
    }

    Manifest rootManifest =
        Manifest::loadFromDir(canonicalProjectRoot, ManifestRole::RootProject, {}, false);
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(canonicalProjectRoot);

    GraphSolver solver(cache_, opts_, existingLock, {}, /*updateAll=*/false,
                       /*runAdmission=*/true);
    ResolvedGraph solved =
        solver.solve(canonicalProjectRoot, rootManifest, ManifestRole::RootProject);

    if (!opts_.frozen) {
        if (solved.needsLock()) {
            const std::string newLockText = solved.lockfile.toJsonString();
            const bool unchanged = existingLock.has_value() &&
                                   existingLock->toJsonString() == newLockText;
            if (!unchanged) {
                atomicCommitProjectFiles(canonicalProjectRoot, {{"rook.lock", newLockText}});
            }
        } else if (existingLock.has_value()) {
            atomicCommitProjectFiles(canonicalProjectRoot, {}, {"rook.lock"});
        }
    }

    return solved;
}

ResolvedGraph PackageManager::update(const fs::path& projectRoot,
                                     std::optional<std::string> targetAlias) const {
    if (opts_.frozen) {
        throw PkgError(ErrorCode::RPKG009, "Cannot run 'rook update' with --frozen");
    }

    auto opLock = cache_.lockProject(projectRoot);
    std::error_code ec;
    fs::path canonicalProjectRoot = fs::canonical(projectRoot, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG001, "Invalid project directory",
                       {{"path", projectRoot.string()}});
    }

    Manifest rootManifest =
        Manifest::loadFromDir(canonicalProjectRoot, ManifestRole::RootProject, {}, false);
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(canonicalProjectRoot);

    std::set<std::string> updateIds;
    bool updateAll = !targetAlias.has_value();
    if (targetAlias.has_value()) {
        auto it = rootManifest.dependencies.find(*targetAlias);
        if (it == rootManifest.dependencies.end()) {
            throw PkgError(ErrorCode::RPKG002,
                           "unknown dependency: " + *targetAlias);
        }
        if (it->second.locator.isGit()) {
            updateIds.insert(it->second.locator.canonicalId());
        }
    }

    GraphSolver solver(cache_, opts_, existingLock, std::move(updateIds), updateAll,
                       /*runAdmission=*/true);
    ResolvedGraph solved =
        solver.solve(canonicalProjectRoot, rootManifest, ManifestRole::RootProject);

    if (solved.needsLock()) {
        atomicCommitProjectFiles(canonicalProjectRoot,
                                 {{"rook.lock", solved.lockfile.toJsonString()}});
    } else if (existingLock.has_value()) {
        atomicCommitProjectFiles(canonicalProjectRoot, {}, {"rook.lock"});
    }

    return solved;
}

void PackageManager::printTree(const fs::path& projectRoot, std::ostream& out) const {
    ResolvedGraph graph = resolveProject(projectRoot, false);

    out << graph.rootManifest.name;
    if (graph.rootManifest.version.has_value()) {
        out << " v" << graph.rootManifest.version->toString();
    }
    out << "\n";

    std::function<void(const std::map<std::string, std::string>&, const std::string&,
                       std::set<std::string>&)>
        renderChildren = [&](const std::map<std::string, std::string>& imports,
                             const std::string& indent, std::set<std::string>& pathAncestors) {
            std::size_t idx = 0;
            const std::size_t count = imports.size();
            for (const auto& [alias, targetId] : imports) {
                ++idx;
                const bool last = (idx == count);
                const std::string branch = last ? "`-- " : "|-- ";
                const std::string nextIndent = indent + (last ? "    " : "|   ");

                const auto& node = graph.nodes.at(targetId);
                out << indent << branch;
                if (alias != node.displayName) {
                    out << alias << " -> ";
                }
                out << node.displayName;
                if (!node.version.empty()) {
                    out << " v" << node.version;
                }
                if (node.isLocal) {
                    out << " (" << node.source << ")";
                } else {
                    out << " (" << node.repoSlug;
                    if (!node.commit.empty()) {
                        out << "@" << node.commit.substr(0, 12);
                    }
                    out << ")";
                }
                out << "\n";

                if (!node.imports.empty() && !pathAncestors.contains(targetId)) {
                    pathAncestors.insert(targetId);
                    renderChildren(node.imports, nextIndent, pathAncestors);
                    pathAncestors.erase(targetId);
                }
            }
        };

    std::set<std::string> ancestors;
    renderChildren(graph.rootImports, "", ancestors);
}

void PackageManager::verifyPackage(const fs::path& packageRoot, std::ostream& out) const {
    std::error_code ec;
    fs::path canonicalRoot = fs::canonical(packageRoot, ec);
    if (ec) {
        throw PkgError(ErrorCode::RPKG001, "Package directory not found",
                       {{"path", packageRoot.string()}});
    }

    // Steps 3-8: Strict GitLibrary manifest rules (requires rook.json, type=="library",
    // valid SemVer version, valid identifier name, safe relative entry, compatible "rook" constraint,
    // no local path dependencies!)
    Manifest manifest =
        Manifest::loadFromDir(canonicalRoot, ManifestRole::GitLibrary, {}, false);
    fs::path canonicalEntry = manifest.validateEntryOnDisk(canonicalRoot);

    // Verify entire directory tree contains ZERO symlinks/special files and respects size/count limits
    // (ignoring top-level .git directory so authors can verify inside a local Git checkout!)
    std::string treeIntegrity = hashDirectoryTree(canonicalRoot, /*ignoreTopLevelDotGit=*/true);

    // Resolve all dependencies and run compiler admission on transitive dependencies
    std::optional<Lockfile> existingLock = Lockfile::tryLoadFromDir(canonicalRoot);
    GraphSolver solver(cache_, opts_, std::move(existingLock), {}, /*updateAll=*/false,
                       /*runAdmission=*/true);
    ResolvedGraph graph = solver.solve(canonicalRoot, manifest, ManifestRole::GitLibrary);

    // Step 9: Run static compiler admission (`rook::compile` with `requireMain = false`) on this library!
    // Add the library itself into packageGraph so strict dependency encapsulation & path containment
    // inside `canonicalRoot` are enforced identically to remote package installation!
    const std::string selfId = "local:" + canonicalRoot.generic_string();
    rook::CompileOptions compileOpts;
    graph.populateCompileOptions(compileOpts, opts_.sdkRoots);
    compileOpts.requireMain = false;

    rook::PackageContext selfCtx;
    selfCtx.root = canonicalRoot;
    selfCtx.entry = canonicalEntry;
    selfCtx.declaredName = manifest.name;
    selfCtx.imports = graph.rootImports;
    selfCtx.identity = "self:" + manifest.name;
    compileOpts.packageGraph[selfId] = std::move(selfCtx);
    for (const auto& [component, _] : manifest.native)
        compileOpts.nativeOwners->at(component) = selfId;
    compileOpts.roots = {canonicalRoot / "src", canonicalRoot};
    compileOpts.roots.insert(compileOpts.roots.end(), opts_.sdkRoots.begin(), opts_.sdkRoots.end());

    try {
        (void)rook::compile(canonicalEntry, compileOpts);
    } catch (const rook::Diagnostic& d) {
        std::string locStr = d.path + ":" + std::to_string(d.loc.line) + ":" +
                             std::to_string(d.loc.column);
        throw PkgError(ErrorCode::RPKG005, "Library source failed Rook compiler validation",
                       {{"package", manifest.name + " v" + manifest.version->toString()},
                        {"location", std::move(locStr)},
                        {"diagnostic", d.message}});
    } catch (const std::exception& e) {
        throw PkgError(ErrorCode::RPKG005, "Library source failed Rook compiler validation",
                       {{"package", manifest.name}, {"diagnostic", e.what()}});
    }

    out << "OK: verified Rook library " << manifest.name << " v"
        << manifest.version->toString() << " (" << treeIntegrity << ")\n";
}

} // namespace rook::pkg
