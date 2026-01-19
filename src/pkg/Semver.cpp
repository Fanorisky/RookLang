#include "Semver.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace rook::pkg {

namespace {

bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool isIdentChar(char c) noexcept {
    return isAsciiDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
}

bool isAllDigits(std::string_view s) noexcept {
    return !s.empty() && std::ranges::all_of(s, isAsciiDigit);
}

bool parseUint64NoLeadingZero(std::string_view s, std::uint64_t& out) noexcept {
    if (s.empty() || !isAllDigits(s)) return false;
    if (s.size() > 1 && s[0] == '0') return false;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && ptr == s.data() + s.size();
}

bool parseDotIdentifiers(std::string_view s, std::vector<std::string>& out,
                         bool disallowNumericLeadingZero) {
    if (s.empty()) return false;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        auto dot = s.find('.', pos);
        std::string_view part =
            (dot == std::string_view::npos) ? s.substr(pos) : s.substr(pos, dot - pos);
        if (part.empty()) return false;
        if (!std::ranges::all_of(part, isIdentChar)) return false;
        if (disallowNumericLeadingZero && isAllDigits(part) && part.size() > 1 && part[0] == '0') {
            return false;
        }
        out.emplace_back(part);
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    return true;
}

int comparePrereleaseIdent(std::string_view a, std::string_view b) noexcept {
    const bool aNum = isAllDigits(a);
    const bool bNum = isAllDigits(b);
    if (aNum && bNum) {
        // Numeric identifiers in valid SemVer 2.0.0 have no leading zeros,
        // so length comparison followed by lexicographical comparison is exact for arbitrary size.
        auto stripZeros = [](std::string_view x) {
            while (x.size() > 1 && x.front() == '0') x.remove_prefix(1);
            return x;
        };
        std::string_view an = stripZeros(a);
        std::string_view bn = stripZeros(b);
        if (an.size() != bn.size()) return an.size() < bn.size() ? -1 : 1;
        int cmp = an.compare(bn);
        return cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
    }
    if (aNum != bNum) {
        // Numeric identifiers always have lower precedence than non-numeric identifiers.
        return aNum ? -1 : 1;
    }
    int cmp = a.compare(b);
    return cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
}

std::string_view trimSpaces(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

bool isWildcardToken(std::string_view s) noexcept {
    return s == "*" || s == "x" || s == "X";
}

struct PartialVersion {
    std::optional<std::uint64_t> major;
    std::optional<std::uint64_t> minor;
    std::optional<std::uint64_t> patch;
    std::vector<std::string> prerelease;
    std::vector<std::string> build;
    bool hasWildcard = false;
};

std::optional<PartialVersion> parsePartialVersion(std::string_view text, bool allowWildcards) {
    if (text.empty()) return std::nullopt;
    if (allowWildcards && text == "*") {
        PartialVersion pv;
        pv.hasWildcard = true;
        return pv;
    }
    // Bare 'x' or 'X' is only treated as wildcard inside explicit constraints, handled by caller.
    std::string_view core = text;
    std::string_view buildPart;
    std::string_view prePart;
    bool hasBuild = false;
    bool hasPre = false;

    if (auto plus = core.find('+'); plus != std::string_view::npos) {
        hasBuild = true;
        buildPart = core.substr(plus + 1);
        core = core.substr(0, plus);
    }
    if (auto dash = core.find('-'); dash != std::string_view::npos) {
        hasPre = true;
        prePart = core.substr(dash + 1);
        core = core.substr(0, dash);
    }

    std::vector<std::string_view> nums;
    std::size_t pos = 0;
    while (pos <= core.size()) {
        auto dot = core.find('.', pos);
        std::string_view part =
            (dot == std::string_view::npos) ? core.substr(pos) : core.substr(pos, dot - pos);
        if (part.empty()) return std::nullopt;
        nums.push_back(part);
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    if (nums.empty() || nums.size() > 3) return std::nullopt;
    if (!allowWildcards && nums.size() != 3) return std::nullopt;

    PartialVersion pv;
    for (std::size_t i = 0; i < nums.size(); ++i) {
        if (allowWildcards && isWildcardToken(nums[i])) {
            // Bare single-token "x" / "X" is disallowed at index 0 unless explicit operator
            if (i == 0 && nums.size() == 1 && nums[0] != "*") return std::nullopt;
            pv.hasWildcard = true;
            // Any subsequent components after a wildcard must also be wildcards
            for (std::size_t j = i + 1; j < nums.size(); ++j) {
                if (!isWildcardToken(nums[j])) return std::nullopt;
            }
            break;
        }
        std::uint64_t val = 0;
        if (!parseUint64NoLeadingZero(nums[i], val)) return std::nullopt;
        if (i == 0) pv.major = val;
        if (i == 1) pv.minor = val;
        if (i == 2) pv.patch = val;
    }

    if ((hasPre || hasBuild) && (!pv.major || !pv.minor || !pv.patch || pv.hasWildcard)) {
        return std::nullopt;
    }
    if (hasPre && !parseDotIdentifiers(prePart, pv.prerelease, true)) return std::nullopt;
    if (hasBuild && !parseDotIdentifiers(buildPart, pv.build, false)) return std::nullopt;
    return pv;
}

Version makeVersion(std::uint64_t major, std::uint64_t minor, std::uint64_t patch,
                    std::vector<std::string> pre = {}) {
    Version v;
    v.major = major;
    v.minor = minor;
    v.patch = patch;
    v.prerelease = std::move(pre);
    return v;
}

bool evalComparator(const Constraint::Comparator& c, const Version& v) noexcept {
    switch (c.op) {
    case Constraint::Op::Any:
        return true;
    case Constraint::Op::Exact:
        return v.compare(c.ver) == 0;
    case Constraint::Op::Greater:
        if (!c.ver.isPrerelease() && v.isPrerelease() && v.major == c.ver.major &&
            v.minor == c.ver.minor && v.patch == c.ver.patch) {
            return false;
        }
        return v.compare(c.ver) > 0;
    case Constraint::Op::GreaterEqual:
        return v.compare(c.ver) >= 0;
    case Constraint::Op::Less:
        // Exclude prereleases of the exclusive upper bound X.Y.Z when bound itself has no prerelease
        // (e.g., 2.0.0-alpha.1 must NOT satisfy <2.0.0 or ^1.0.0).
        if (!c.ver.isPrerelease() && v.isPrerelease() && v.major == c.ver.major &&
            v.minor == c.ver.minor && v.patch == c.ver.patch) {
            return false;
        }
        return v.compare(c.ver) < 0;
    case Constraint::Op::LessEqual:
        return v.compare(c.ver) <= 0;
    }
    return false;
}

bool parseSingleTerm(std::string_view token, Constraint::Clause& clause) {
    if (token.empty()) return false;

    if (token == "*") {
        clause.comparators.push_back({Constraint::Op::Any, {}});
        return true;
    }

    if (token.starts_with('^')) {
        auto rest = trimSpaces(token.substr(1));
        auto pv = parsePartialVersion(rest, true);
        if (!pv) return false;
        if (!pv->major) {
            clause.comparators.push_back({Constraint::Op::Any, {}});
            return true;
        }
        std::uint64_t M = *pv->major;
        std::uint64_t m = pv->minor.value_or(0);
        std::uint64_t p = pv->patch.value_or(0);
        Version lower = makeVersion(M, m, p, pv->prerelease);
        if (lower.isPrerelease()) clause.hasPrerelease = true;
        clause.comparators.push_back({Constraint::Op::GreaterEqual, lower});

        Version upper;
        if (M > 0) {
            upper = makeVersion(M + 1, 0, 0);
        } else if (!pv->minor) {
            // ^0 or ^0.x -> >=0.0.0 <1.0.0
            upper = makeVersion(1, 0, 0);
        } else if (m > 0) {
            upper = makeVersion(0, m + 1, 0);
        } else if (!pv->patch) {
            // ^0.0 or ^0.0.x -> >=0.0.0 <0.1.0
            upper = makeVersion(0, 1, 0);
        } else {
            upper = makeVersion(0, 0, p + 1);
        }
        clause.comparators.push_back({Constraint::Op::Less, upper});
        return true;
    }

    if (token.starts_with('~')) {
        auto rest = trimSpaces(token.substr(1));
        auto pv = parsePartialVersion(rest, true);
        if (!pv || !pv->major) return false;
        std::uint64_t M = *pv->major;
        std::uint64_t m = pv->minor.value_or(0);
        std::uint64_t p = pv->patch.value_or(0);
        Version lower = makeVersion(M, m, p, pv->prerelease);
        if (lower.isPrerelease()) clause.hasPrerelease = true;
        clause.comparators.push_back({Constraint::Op::GreaterEqual, lower});

        Version upper = pv->minor ? makeVersion(M, m + 1, 0) : makeVersion(M + 1, 0, 0);
        clause.comparators.push_back({Constraint::Op::Less, upper});
        return true;
    }

    Constraint::Op op = Constraint::Op::Exact;
    bool explicitOp = false;
    std::string_view verText = token;
    if (token.starts_with(">=")) {
        op = Constraint::Op::GreaterEqual;
        verText = trimSpaces(token.substr(2));
        explicitOp = true;
    } else if (token.starts_with("<=")) {
        op = Constraint::Op::LessEqual;
        verText = trimSpaces(token.substr(2));
        explicitOp = true;
    } else if (token.starts_with('>')) {
        op = Constraint::Op::Greater;
        verText = trimSpaces(token.substr(1));
        explicitOp = true;
    } else if (token.starts_with('<')) {
        op = Constraint::Op::Less;
        verText = trimSpaces(token.substr(1));
        explicitOp = true;
    } else if (token.starts_with('=')) {
        op = Constraint::Op::Exact;
        verText = trimSpaces(token.substr(1));
        explicitOp = true;
    }

    if (verText.empty()) return false;

    if (!explicitOp || op == Constraint::Op::Exact) {
        if (explicitOp && isWildcardToken(verText)) {
            clause.comparators.push_back({Constraint::Op::Any, {}});
            return true;
        }
        auto pv = parsePartialVersion(verText, true);
        if (!pv) return false;
        if (!pv->major) {
            clause.comparators.push_back({Constraint::Op::Any, {}});
            return true;
        }
        if (!pv->minor) {
            // 1.* / 1.x (only treated as wildcard range when wildcard was written, e.g. 1.x or 1.*)
            if (!pv->hasWildcard) return false;
            clause.comparators.push_back(
                {Constraint::Op::GreaterEqual, makeVersion(*pv->major, 0, 0)});
            clause.comparators.push_back(
                {Constraint::Op::Less, makeVersion(*pv->major + 1, 0, 0)});
            return true;
        }
        if (!pv->patch) {
            if (!pv->hasWildcard) return false;
            clause.comparators.push_back(
                {Constraint::Op::GreaterEqual, makeVersion(*pv->major, *pv->minor, 0)});
            clause.comparators.push_back(
                {Constraint::Op::Less, makeVersion(*pv->major, *pv->minor + 1, 0)});
            return true;
        }
        Version v = makeVersion(*pv->major, *pv->minor, *pv->patch, pv->prerelease);
        if (v.isPrerelease()) clause.hasPrerelease = true;
        clause.comparators.push_back({Constraint::Op::Exact, std::move(v)});
        return true;
    }

    // Explicit relational operator (>, >=, <, <=) requires a full strict SemVer version
    auto full = tryParseVersion(verText);
    if (!full) return false;
    if (full->isPrerelease()) clause.hasPrerelease = true;
    clause.comparators.push_back({op, std::move(*full)});
    return true;
}

} // namespace

std::string Version::toCoreString() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

std::string Version::toString() const {
    std::string out = toCoreString();
    if (!prerelease.empty()) {
        out += '-';
        for (std::size_t i = 0; i < prerelease.size(); ++i) {
            if (i > 0) out += '.';
            out += prerelease[i];
        }
    }
    if (!build.empty()) {
        out += '+';
        for (std::size_t i = 0; i < build.size(); ++i) {
            if (i > 0) out += '.';
            out += build[i];
        }
    }
    return out;
}

int Version::compare(const Version& other) const noexcept {
    if (major != other.major) return major < other.major ? -1 : 1;
    if (minor != other.minor) return minor < other.minor ? -1 : 1;
    if (patch != other.patch) return patch < other.patch ? -1 : 1;

    if (prerelease.empty() && other.prerelease.empty()) return 0;
    if (prerelease.empty()) return 1;
    if (other.prerelease.empty()) return -1;

    const std::size_t n = std::min(prerelease.size(), other.prerelease.size());
    for (std::size_t i = 0; i < n; ++i) {
        int cmp = comparePrereleaseIdent(prerelease[i], other.prerelease[i]);
        if (cmp != 0) return cmp;
    }
    if (prerelease.size() != other.prerelease.size()) {
        return prerelease.size() < other.prerelease.size() ? -1 : 1;
    }
    return 0;
}

std::weak_ordering Version::operator<=>(const Version& other) const noexcept {
    int cmp = compare(other);
    if (cmp < 0) return std::weak_ordering::less;
    if (cmp > 0) return std::weak_ordering::greater;
    return std::weak_ordering::equivalent;
}

bool Version::exactEquals(const Version& other) const noexcept {
    return major == other.major && minor == other.minor && patch == other.patch &&
           prerelease == other.prerelease && build == other.build;
}

std::optional<Version> tryParseVersion(std::string_view text) {
    auto pv = parsePartialVersion(text, false);
    if (!pv || !pv->major || !pv->minor || !pv->patch) return std::nullopt;
    Version v;
    v.major = *pv->major;
    v.minor = *pv->minor;
    v.patch = *pv->patch;
    v.prerelease = std::move(pv->prerelease);
    v.build = std::move(pv->build);
    return v;
}

Version parseVersion(std::string_view text, ErrorCode errCode) {
    if (auto v = tryParseVersion(text)) return *v;
    throw PkgError(errCode, "Invalid SemVer 2.0.0 version",
                   {{"version", std::string(text)},
                    {"reason", "expected MAJOR.MINOR.PATCH[-prerelease][+build]"}});
}

std::optional<Version> tryParseTagVersion(std::string_view tag) {
    if (tag.size() > 1 && tag.front() == 'v' && isAsciiDigit(tag[1])) {
        tag.remove_prefix(1);
    }
    return tryParseVersion(tag);
}

Version parseTagVersion(std::string_view tag, ErrorCode errCode) {
    if (auto v = tryParseTagVersion(tag)) return *v;
    throw PkgError(errCode, "Invalid SemVer tag version",
                   {{"tag", std::string(tag)},
                    {"reason", "expected [v]MAJOR.MINOR.PATCH[-prerelease][+build]"}});
}

Constraint::Constraint() : raw_("*"), hasPrerelease_(false) {
    Clause c;
    c.comparators.push_back({Op::Any, {}});
    c.isWildcardOnly = true;
    clauses_.push_back(std::move(c));
}

Constraint Constraint::any() {
    return Constraint();
}

Constraint Constraint::exact(const Version& v) {
    Constraint c;
    c.raw_ = v.toString();
    c.clauses_.clear();
    Clause cl;
    cl.hasPrerelease = v.isPrerelease();
    cl.comparators.push_back({Op::Exact, v});
    c.hasPrerelease_ = cl.hasPrerelease;
    c.clauses_.push_back(std::move(cl));
    return c;
}

Constraint Constraint::caret(const Version& v) {
    return Constraint::parse("^" + v.toCoreString() +
                             (v.isPrerelease() ? ("-" + [&]() {
                                  std::string pre;
                                  for (std::size_t i = 0; i < v.prerelease.size(); ++i) {
                                      if (i > 0) pre += '.';
                                      pre += v.prerelease[i];
                                  }
                                  return pre;
                              }())
                                               : ""));
}

std::optional<Constraint> Constraint::tryParse(std::string_view text) {
    std::string_view trimmed = trimSpaces(text);
    if (trimmed.empty()) return std::nullopt;
    // Reject non-printable / newline characters
    for (char ch : trimmed) {
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7F) return std::nullopt;
    }

    Constraint result;
    result.raw_ = std::string(trimmed);
    result.clauses_.clear();
    result.hasPrerelease_ = false;

    std::size_t orPos = 0;
    while (orPos <= trimmed.size()) {
        auto nextOr = trimmed.find("||", orPos);
        std::string_view clauseStr = (nextOr == std::string_view::npos)
                                         ? trimmed.substr(orPos)
                                         : trimmed.substr(orPos, nextOr - orPos);
        clauseStr = trimSpaces(clauseStr);
        if (clauseStr.empty()) return std::nullopt;

        // Tokenize clauseStr into comparator terms separated by whitespace and/or single commas.
        // Attach standalone operator tokens (">=", "<=", ">", "<", "=", "^", "~") to the following version token.
        std::vector<std::string> tokens;
        std::size_t i = 0;
        bool sawTermSinceComma = false;
        while (i < clauseStr.size()) {
            char ch = clauseStr[i];
            if (ch == ' ' || ch == '\t') {
                ++i;
                continue;
            }
            if (ch == ',') {
                if (!sawTermSinceComma) return std::nullopt;
                sawTermSinceComma = false;
                ++i;
                continue;
            }
            std::size_t start = i;
            if ((ch == '>' || ch == '<') && i + 1 < clauseStr.size() && clauseStr[i + 1] == '=') {
                i += 2;
            } else if (ch == '>' || ch == '<' || ch == '=' || ch == '^' || ch == '~') {
                ++i;
            }
            // Skip optional spaces between operator and version
            if (i > start) {
                while (i < clauseStr.size() && (clauseStr[i] == ' ' || clauseStr[i] == '\t')) ++i;
                std::size_t vStart = i;
                while (i < clauseStr.size() && clauseStr[i] != ' ' && clauseStr[i] != '\t' &&
                       clauseStr[i] != ',') {
                    ++i;
                }
                if (i == vStart) return std::nullopt;
                std::string combined(clauseStr.substr(start, (start + 2 <= vStart &&
                                                              (clauseStr[start] == '>' ||
                                                               clauseStr[start] == '<') &&
                                                              clauseStr[start + 1] == '=')
                                                                 ? 2
                                                                 : 1));
                combined.append(clauseStr.substr(vStart, i - vStart));
                tokens.push_back(std::move(combined));
            } else {
                while (i < clauseStr.size() && clauseStr[i] != ' ' && clauseStr[i] != '\t' &&
                       clauseStr[i] != ',') {
                    ++i;
                }
                tokens.emplace_back(clauseStr.substr(start, i - start));
            }
            sawTermSinceComma = true;
        }
        if (!sawTermSinceComma || tokens.empty()) return std::nullopt;

        Clause clause;
        for (const auto& tok : tokens) {
            if (!parseSingleTerm(tok, clause)) return std::nullopt;
        }
        clause.isWildcardOnly = std::ranges::all_of(
            clause.comparators, [](const Comparator& c) { return c.op == Op::Any; });
        if (clause.hasPrerelease) result.hasPrerelease_ = true;
        result.clauses_.push_back(std::move(clause));

        if (nextOr == std::string_view::npos) break;
        orPos = nextOr + 2;
        if (orPos == trimmed.size()) return std::nullopt; // trailing "||"
    }

    if (result.clauses_.empty()) return std::nullopt;
    return result;
}

Constraint Constraint::parse(std::string_view text, ErrorCode errCode) {
    if (auto c = tryParse(text)) return *c;
    throw PkgError(errCode, "Invalid SemVer version constraint",
                   {{"constraint", std::string(text)},
                    {"reason", "expected valid SemVer constraint (e.g. ^1.0.0, ~1.2.0, >=1.0.0 <2.0.0, *)"}});
}

bool Constraint::matches(const Version& v) const noexcept {
    for (const auto& clause : clauses_) {
        // Prerelease versions only match a non-wildcard clause when that clause explicitly
        // includes a prerelease comparator (e.g. ^1.0.0-alpha.1 or >=1.0.0-0).
        if (v.isPrerelease() && !clause.hasPrerelease && !clause.isWildcardOnly) {
            continue;
        }
        bool allOk = true;
        for (const auto& comp : clause.comparators) {
            if (!evalComparator(comp, v)) {
                allOk = false;
                break;
            }
        }
        if (allOk) return true;
    }
    return false;
}

std::optional<Version> Constraint::selectHighest(std::span<const Version> versions) const {
    std::optional<Version> bestStable;
    std::optional<Version> bestAny;
    for (const auto& v : versions) {
        if (!matches(v)) continue;
        if (!v.isPrerelease()) {
            if (!bestStable || v.compare(*bestStable) > 0) bestStable = v;
        }
        if (!bestAny || v.compare(*bestAny) > 0) bestAny = v;
    }
    if (!hasPrerelease_ && bestStable) return bestStable;
    return bestAny;
}

std::optional<Version> selectHighestStable(std::span<const Version> versions) {
    std::optional<Version> best;
    for (const auto& v : versions) {
        if (v.isPrerelease()) continue;
        if (!best || v.compare(*best) > 0) best = v;
    }
    return best;
}

std::optional<Version> selectHighestMatching(std::span<const Constraint> constraints,
                                             std::span<const Version> versions) {
    bool anyHasPrerelease = false;
    for (const auto& c : constraints) {
        if (c.hasPrerelease()) anyHasPrerelease = true;
    }
    std::optional<Version> bestStable;
    std::optional<Version> bestAny;
    for (const auto& v : versions) {
        bool ok = true;
        for (const auto& c : constraints) {
            if (!c.matches(v)) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        if (!v.isPrerelease()) {
            if (!bestStable || v.compare(*bestStable) > 0) bestStable = v;
        }
        if (!bestAny || v.compare(*bestAny) > 0) bestAny = v;
    }
    if (!anyHasPrerelease && bestStable) return bestStable;
    return bestAny;
}

} // namespace rook::pkg
