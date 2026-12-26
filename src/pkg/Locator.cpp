#include "Locator.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <system_error>

namespace rook::pkg {

namespace {

std::string toLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool startsWithCaseInsensitive(std::string_view s, std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        char a = s[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool isLowerHex(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

bool isAnyHex(char c) noexcept {
    return isLowerHex(c) || (c >= 'A' && c <= 'F');
}

bool isHex40AnyCase(std::string_view s) noexcept {
    return s.size() == 40 && std::ranges::all_of(s, isAnyHex);
}

bool hasControlChars(std::string_view s) noexcept {
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}

bool isRookKeyword(std::string_view s) noexcept {
    static constexpr std::array<std::string_view, 28> kKeywords = {
        "as",       "async",  "await",     "break",   "const",  "continue", "else",
        "enum",     "extern", "false",     "fn",      "for",    "if",       "import",
        "in",       "let",    "loop",      "match",   "mut",    "namespace","null",
        "pub",      "return", "struct",    "test",    "true",   "while",    "yield",
    };
    return std::ranges::binary_search(kKeywords, s);
}

bool isValidRookIdentifier(std::string_view s) noexcept {
    if (s.empty()) return false;
    auto isAlphaUnder = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    if (!isAlphaUnder(s.front())) return false;
    for (char c : s) {
        if (!isAlphaUnder(c) && !(c >= '0' && c <= '9')) return false;
    }
    return !isRookKeyword(s);
}

bool looksLikeConstraintSyntax(std::string_view req) noexcept {
    if (req.empty()) return false;
    char f = req.front();
    if (f == '^' || f == '~' || f == '>' || f == '<' || f == '=' || f == '*') return true;
    if (req.find(' ') != std::string_view::npos || req.find('\t') != std::string_view::npos ||
        req.find(',') != std::string_view::npos || req.find("||") != std::string_view::npos) {
        return true;
    }
    return false;
}

PkgError invalidLocatorError(std::string_view spec, std::string reason) {
    return PkgError(ErrorCode::RPKG006, "Invalid package locator",
                    {{"locator", std::string(spec)}, {"reason", std::move(reason)}});
}

} // namespace

bool isValidOwnerOrRepo(std::string_view name) noexcept {
    if (name.empty() || name.size() > 128) return false;
    if (name.front() == '-' || name.front() == '.') return false;
    if (name.find("..") != std::string_view::npos) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool isValidGitRefName(std::string_view ref) noexcept {
    if (ref.empty() || ref.size() > 255) return false;
    if (ref == "@") return false;
    if (ref.front() == '-' || ref.front() == '/' || ref.front() == '.') return false;
    if (ref.back() == '/' || ref.back() == '.') return false;
    if (ref.find("..") != std::string_view::npos) return false;
    if (ref.find("//") != std::string_view::npos) return false;
    if (ref.find("@{") != std::string_view::npos) return false;

    for (unsigned char uc : ref) {
        if (uc <= 0x20 || uc == 0x7F) return false;
        char c = static_cast<char>(uc);
        switch (c) {
        case '\\':
        case ':':
        case '?':
        case '*':
        case '[':
        case '~':
        case '^':
        case '<':
        case '>':
        case '=':
        case '"':
        case '\'':
        case '`':
        case '$':
        case ';':
        case '&':
        case '|':
            return false;
        default:
            break;
        }
    }

    // Check every slash-separated component for leading '.' or trailing '.lock'
    std::size_t pos = 0;
    while (pos <= ref.size()) {
        auto slash = ref.find('/', pos);
        std::string_view comp =
            (slash == std::string_view::npos) ? ref.substr(pos) : ref.substr(pos, slash - pos);
        if (comp.empty() || comp.front() == '.' || comp.back() == '.') return false;
        if (comp.size() >= 5 && comp.substr(comp.size() - 5) == ".lock") return false;
        if (slash == std::string_view::npos) break;
        pos = slash + 1;
    }
    return true;
}

bool isCommitSha40(std::string_view text) noexcept {
    return text.size() == 40 && std::ranges::all_of(text, isLowerHex);
}

std::string normalizeCommitSha40(std::string_view text) {
    if (!isHex40AnyCase(text)) {
        throw PkgError(ErrorCode::RPKG006, "Invalid Git commit SHA",
                       {{"commit", std::string(text)},
                        {"reason", "expected exact 40 hexadecimal characters"}});
    }
    return toLowerAscii(text);
}

std::string deriveLibraryName(std::string_view repoOrDirName) {
    if (repoOrDirName.size() > 4 && repoOrDirName.substr(repoOrDirName.size() - 4) == ".git") {
        repoOrDirName.remove_suffix(4);
    }
    std::string_view candidate = repoOrDirName;
    if (startsWithCaseInsensitive(candidate, "rook-") ||
        startsWithCaseInsensitive(candidate, "rook_")) {
        std::string_view stripped = candidate.substr(5);
        std::string normalized(stripped);
        for (char& c : normalized) {
            if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
        }
        if (isValidRookIdentifier(normalized)) return normalized;
    }
    std::string name(candidate);
    if (name.empty()) return "lib";
    for (char& c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    if (std::isdigit(static_cast<unsigned char>(name.front()))) name.insert(name.begin(), '_');
    if (isRookKeyword(name)) name += "_pkg";
    return name;
}

std::string Locator::canonicalId() const {
    if (kind != LocatorKind::GitHub) return {};
    return "github:" + lowerOwner + "/" + lowerRepo + (package.empty() ? "" : "#" + package);
}

std::string Locator::repoSlug() const {
    if (kind != LocatorKind::GitHub) return {};
    return owner + "/" + repo;
}

std::string Locator::canonicalRepoSlug() const {
    if (kind != LocatorKind::GitHub) return {};
    return lowerOwner + "/" + lowerRepo;
}

std::string Locator::canonicalSource() const {
    if (kind != LocatorKind::GitHub) return localPath;
    return "github:" + owner + "/" + repo + (package.empty() ? "" : "#" + package);
}

std::string Locator::formatManifestSpec() const {
    if (kind == LocatorKind::LocalPath) return localPath;
    std::string base = canonicalSource();
    switch (revision.kind) {
    case RevisionKind::DefaultLatestRelease:
        return base;
    case RevisionKind::SemverConstraint:
        return base + "@" + revision.raw;
    case RevisionKind::ExactTag:
        return base + "@" + revision.tag;
    case RevisionKind::CommitSha:
        return base + "@" + revision.commitSha;
    }
    return base;
}

std::string Locator::formatCaretManifestSpec(const Version& resolvedVersion) const {
    return canonicalSource() + "@^" + resolvedVersion.toString();
}

std::string Locator::formatExactTagManifestSpec(std::string_view tagName) const {
    return canonicalSource() + "@" + std::string(tagName);
}

std::string Locator::formatCommitManifestSpec(std::string_view sha40) const {
    return canonicalSource() + "@" + normalizeCommitSha40(sha40);
}

Locator Locator::parse(std::string_view spec,
                       const std::optional<std::filesystem::path>& localCheckBase) {
    if (spec.empty()) {
        throw invalidLocatorError(spec, "dependency specifier must not be empty");
    }
    if (hasControlChars(spec)) {
        throw invalidLocatorError(spec, "locator contains illegal control characters");
    }
    if (spec.front() == '-') {
        throw invalidLocatorError(spec, "locator must not start with '-'");
    }

    // Explicit local path forms: ".", "..", "./...", "../...", "/..."
    if (spec == "." || spec == ".." || spec.starts_with("./") || spec.starts_with("../") ||
        spec.starts_with('/')) {
        Locator loc;
        loc.kind = LocatorKind::LocalPath;
        loc.raw = std::string(spec);
        loc.localPath = std::string(spec);
        return loc;
    }

    // Reject dangerous / unsupported schemes before filesystem probing
    if (spec.find("::") != std::string_view::npos || startsWithCaseInsensitive(spec, "http://") ||
        startsWithCaseInsensitive(spec, "ssh://") || startsWithCaseInsensitive(spec, "git://") ||
        startsWithCaseInsensitive(spec, "file://") || startsWithCaseInsensitive(spec, "git@")) {
        throw invalidLocatorError(spec,
                                  "unsupported repository transport or URL scheme (only GitHub HTTPS/shorthand and local paths are supported)");
    }

    // Check plain relative directory path if caller provided a base directory
    if (localCheckBase.has_value()) {
        const bool hasGitPrefix = startsWithCaseInsensitive(spec, "github:") ||
                                  startsWithCaseInsensitive(spec, "https://") ||
                                  startsWithCaseInsensitive(spec, "github.com/");
        if (!hasGitPrefix && spec.find('@') == std::string_view::npos &&
            spec.find("://") == std::string_view::npos) {
            std::error_code ec;
            auto candidate = *localCheckBase / std::filesystem::path(spec);
            if (std::filesystem::exists(candidate, ec) && !ec) {
                Locator loc;
                loc.kind = LocatorKind::LocalPath;
                loc.raw = std::string(spec);
                loc.localPath = std::string(spec);
                return loc;
            }
        }
    }

    return parseGitLocator(spec);
}

Locator Locator::parseCliArg(std::string_view spec, const std::filesystem::path& cwd) {
    return parse(spec, cwd);
}

Locator Locator::parseManifestSpec(std::string_view spec,
                                   const std::optional<std::filesystem::path>& manifestRoot) {
    return parse(spec, manifestRoot);
}

Locator Locator::parseGitLocator(std::string_view spec) {
    if (spec.empty()) {
        throw invalidLocatorError(spec, "locator must not be empty");
    }
    if (hasControlChars(spec)) {
        throw invalidLocatorError(spec, "locator contains illegal control characters");
    }
    if (spec.front() == '-') {
        throw invalidLocatorError(spec, "locator must not start with '-'");
    }
    if (spec == "." || spec == ".." || spec.starts_with("./") || spec.starts_with("../") ||
        spec.starts_with('/')) {
        throw invalidLocatorError(spec, "expected GitHub repository locator, got local path");
    }
    if (spec.find('\\') != std::string_view::npos) {
        throw invalidLocatorError(spec, "locator must not contain backslashes");
    }
    if (spec.find("::") != std::string_view::npos) {
        throw invalidLocatorError(spec, "git remote helper '::' syntax is forbidden");
    }
    if (startsWithCaseInsensitive(spec, "git@")) {
        throw invalidLocatorError(spec, "SSH SCP-style git@ locators are not supported");
    }

    std::string_view body = spec;
    if (startsWithCaseInsensitive(body, "https://")) {
        if (!startsWithCaseInsensitive(body, "https://github.com/")) {
            throw invalidLocatorError(spec, "only github.com HTTPS repository URLs are supported");
        }
        body.remove_prefix(std::string_view("https://github.com/").size());
    } else if (body.find("://") != std::string_view::npos) {
        throw invalidLocatorError(spec, "unsupported URL scheme (expected https://github.com/Owner/Repo)");
    } else if (startsWithCaseInsensitive(body, "github.com/")) {
        body.remove_prefix(std::string_view("github.com/").size());
    } else if (startsWithCaseInsensitive(body, "github:")) {
        body.remove_prefix(std::string_view("github:").size());
    } else if (body.find(':') != std::string_view::npos) {
        // Check if ':' is only inside @revision (still illegal in git refs and semver)
        auto colon = body.find(':');
        auto at = body.find('@');
        if (at == std::string_view::npos || colon < at) {
            throw invalidLocatorError(spec, "unsupported locator scheme (expected github:Owner/Repo)");
        }
    }

    std::string_view repoPart = body;
    std::optional<std::string_view> reqPart;
    if (auto at = body.find('@'); at != std::string_view::npos) {
        repoPart = body.substr(0, at);
        std::string_view afterAt = body.substr(at + 1);
        if (afterAt.empty()) {
            throw invalidLocatorError(spec, "empty revision requirement after '@'");
        }
        if (afterAt.find('@') != std::string_view::npos) {
            throw invalidLocatorError(spec, "unexpected multiple '@' characters in locator");
        }
        reqPart = afterAt;
    }

    std::string_view package;
    if (auto hash = repoPart.find('#'); hash != std::string_view::npos) {
        package = repoPart.substr(hash + 1);
        repoPart = repoPart.substr(0, hash);
        if (!isValidRookIdentifier(package))
            throw invalidLocatorError(spec, "expected the name of a package after '#'");
        // Tags belong to the whole repository, so they cannot select a version of one package.
        if (!reqPart || !isCommitSha40(*reqPart))
            throw invalidLocatorError(spec, "a package name after '#' requires an exact commit");
    }

    // Disallow query strings or whitespace in repoPart
    if (repoPart.find_first_of(" \t?#") != std::string_view::npos) {
        throw invalidLocatorError(spec, "invalid characters in repository path");
    }

    auto slash = repoPart.find('/');
    if (slash == std::string_view::npos || repoPart.find('/', slash + 1) != std::string_view::npos) {
        throw invalidLocatorError(spec, "expected repository in 'Owner/Repo' format");
    }

    std::string_view ownerPart = repoPart.substr(0, slash);
    std::string_view repoName = repoPart.substr(slash + 1);
    if (repoName.size() >= 4 && repoName.substr(repoName.size() - 4) == ".git") {
        repoName.remove_suffix(4);
    }
    // Reject double .git suffix like foo.git.git if someone tried smuggling, or validate strictly:
    if (!isValidOwnerOrRepo(ownerPart)) {
        throw invalidLocatorError(spec, "invalid repository owner '" + std::string(ownerPart) + "'");
    }
    if (!isValidOwnerOrRepo(repoName)) {
        throw invalidLocatorError(spec, "invalid repository name '" + std::string(repoName) + "'");
    }

    Locator loc;
    loc.kind = LocatorKind::GitHub;
    loc.raw = std::string(spec);
    loc.owner = std::string(ownerPart);
    loc.repo = std::string(repoName);
    loc.lowerOwner = toLowerAscii(ownerPart);
    loc.lowerRepo = toLowerAscii(repoName);
    loc.package = std::string(package);

    if (!reqPart.has_value()) {
        loc.revision.kind = RevisionKind::DefaultLatestRelease;
        return loc;
    }

    std::string_view req = *reqPart;
    if (req.front() == '-') {
        throw invalidLocatorError(spec, "revision requirement must not start with '-'");
    }

    if (looksLikeConstraintSyntax(req)) {
        auto constraint = Constraint::tryParse(req);
        if (!constraint) {
            throw invalidLocatorError(spec,
                                      "invalid SemVer constraint '" + std::string(req) + "'");
        }
        loc.revision.kind = RevisionKind::SemverConstraint;
        loc.revision.raw = constraint->raw();
        loc.revision.constraint = std::move(*constraint);
        return loc;
    }

    if (isCommitSha40(req)) {
        loc.revision.kind = RevisionKind::CommitSha;
        loc.revision.commitSha = std::string(req);
        loc.revision.raw = loc.revision.commitSha;
        return loc;
    }
    if (isHex40AnyCase(req)) {
        throw invalidLocatorError(
            spec, "40-character commit SHA must use lowercase hexadecimal characters");
    }

    // Bare SemVer version or partial wildcard without leading 'v' (e.g. @1.0.0, @1.2.3-alpha.1, @1.2.x)
    if (!req.starts_with('v') && !req.starts_with('V')) {
        if (auto constraint = Constraint::tryParse(req)) {
            loc.revision.kind = RevisionKind::SemverConstraint;
            loc.revision.raw = constraint->raw();
            loc.revision.constraint = std::move(*constraint);
            return loc;
        }
    }

    if (isValidGitRefName(req)) {
        loc.revision.kind = RevisionKind::ExactTag;
        loc.revision.raw = std::string(req);
        loc.revision.tag = std::string(req);
        loc.revision.tagVersion = tryParseTagVersion(req);
        return loc;
    }

    throw invalidLocatorError(spec, "invalid revision, tag, or SemVer constraint '" +
                                        std::string(req) + "'");
}

} // namespace rook::pkg
