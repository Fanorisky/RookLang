#pragma once

#include "Diagnostics.hpp"
#include "Semver.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rook::pkg {

enum class LocatorKind {
    LocalPath,
    GitHub,
};

enum class RevisionKind {
    DefaultLatestRelease, // No @... suffix
    SemverConstraint,     // e.g. ^1.0.0, ~1.2.0, >=1.0.0, 1.0.0, *
    ExactTag,             // e.g. v1.0.0 (or other valid non-constraint Git tag)
    CommitSha,            // Exact 40 lowercase hex chars
};

struct RevisionSpec {
    RevisionKind kind = RevisionKind::DefaultLatestRelease;
    std::string raw;
    std::optional<Constraint> constraint;
    std::string tag;
    std::optional<Version> tagVersion;
    std::string commitSha;
};

struct Locator {
    LocatorKind kind = LocatorKind::GitHub;
    std::string raw;

    // Populated when kind == LocatorKind::LocalPath
    std::string localPath;

    // Populated when kind == LocatorKind::GitHub
    std::string owner;      // Preserves original validated display casing
    std::string repo;       // Preserves original validated display casing (.git stripped)
    std::string lowerOwner; // Lowercase canonical owner
    std::string lowerRepo;  // Lowercase canonical repo
    std::string package;    // Name after '#', for a repository with several packages
    RevisionSpec revision;

    bool isLocal() const noexcept { return kind == LocatorKind::LocalPath; }
    bool isGit() const noexcept { return kind == LocatorKind::GitHub; }

    // Canonical identity: "github:<lowercase_owner>/<lowercase_repo>[#<package>]" (empty for LocalPath)
    std::string canonicalId() const;

    // Display repository slug: "<Owner>/<Repo>"
    std::string repoSlug() const;

    // Lowercase repository slug: "<lowercase_owner>/<lowercase_repo>"
    std::string canonicalRepoSlug() const;

    // Canonical base source without revision: "github:<Owner>/<Repo>[#<package>]"
    std::string canonicalSource() const;

    // Formats canonical manifest dependency specifier:
    // - LocalPath -> localPath
    // - GitHub -> "github:<Owner>/<Repo>[@<req>]"
    std::string formatManifestSpec() const;

    // Formats "github:<Owner>/<Repo>@^<resolvedVersion>" (used when pinning DefaultLatestRelease)
    std::string formatCaretManifestSpec(const Version& resolvedVersion) const;

    // Formats "github:<Owner>/<Repo>@<tagName>"
    std::string formatExactTagManifestSpec(std::string_view tagName) const;

    // Formats "github:<Owner>/<Repo>@<40-lowercase-hex-sha>"
    std::string formatCommitManifestSpec(std::string_view sha40) const;

    // Parses either a local path or a GitHub locator.
    // If localCheckBase is provided and spec has no '@'/scheme prefix, checks whether
    // (*localCheckBase / spec) exists on disk to classify plain relative dirs as LocalPath.
    static Locator parse(std::string_view spec,
                         const std::optional<std::filesystem::path>& localCheckBase = std::nullopt);

    static Locator parseCliArg(std::string_view spec,
                               const std::filesystem::path& cwd = std::filesystem::current_path());

    static Locator parseManifestSpec(
        std::string_view spec,
        const std::optional<std::filesystem::path>& manifestRoot = std::nullopt);

    // Parses strictly as a GitHub locator (rejects local paths with RPKG006).
    static Locator parseGitLocator(std::string_view spec);
};

// Security & lexical validators
bool isValidOwnerOrRepo(std::string_view name) noexcept;
bool isValidGitRefName(std::string_view ref) noexcept;
bool isCommitSha40(std::string_view text) noexcept;
std::string normalizeCommitSha40(std::string_view text);

// Derives a valid Rook identifier from a repo or directory basename
// (strips leading "rook-" / "rook_" when remainder is a valid identifier).
std::string deriveLibraryName(std::string_view repoOrDirName);

} // namespace rook::pkg
