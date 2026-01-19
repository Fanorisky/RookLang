#pragma once

#include "Diagnostics.hpp"

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rook::pkg {

struct Version {
    std::uint64_t major = 0;
    std::uint64_t minor = 0;
    std::uint64_t patch = 0;
    std::vector<std::string> prerelease;
    std::vector<std::string> build;

    bool isPrerelease() const noexcept { return !prerelease.empty(); }

    std::string toCoreString() const;
    std::string toString() const;

    // SemVer 2.0.0 precedence comparison (ignores build metadata).
    int compare(const Version& other) const noexcept;
    std::weak_ordering operator<=>(const Version& other) const noexcept;
    bool operator==(const Version& other) const noexcept { return compare(other) == 0; }

    // Exact structural equality including build metadata.
    bool exactEquals(const Version& other) const noexcept;
};

// Strict SemVer 2.0.0 parser (no leading 'v'; intended for rook.json "version").
std::optional<Version> tryParseVersion(std::string_view text);
Version parseVersion(std::string_view text, ErrorCode errCode = ErrorCode::RPKG002);

// Git tag SemVer helper (strips an optional leading 'v', e.g. "v1.2.3" or "1.2.3").
std::optional<Version> tryParseTagVersion(std::string_view tag);
Version parseTagVersion(std::string_view tag, ErrorCode errCode = ErrorCode::RPKG006);

class Constraint {
public:
    enum class Op {
        Exact,
        Greater,
        GreaterEqual,
        Less,
        LessEqual,
        Any,
    };

    struct Comparator {
        Op op = Op::Any;
        Version ver{};
    };

    struct Clause {
        std::vector<Comparator> comparators;
        bool hasPrerelease = false;
        bool isWildcardOnly = false;
    };

    Constraint();

    static std::optional<Constraint> tryParse(std::string_view text);
    static Constraint parse(std::string_view text, ErrorCode errCode = ErrorCode::RPKG002);

    static Constraint any();
    static Constraint exact(const Version& v);
    static Constraint caret(const Version& v);

    bool matches(const Version& v) const noexcept;
    bool hasPrerelease() const noexcept { return hasPrerelease_; }

    const std::string& raw() const noexcept { return raw_; }
    const std::string& toString() const noexcept { return raw_; }

    // Selects highest matching version, preferring non-prerelease unless constraint specifies prerelease.
    std::optional<Version> selectHighest(std::span<const Version> versions) const;

private:
    std::string raw_;
    std::vector<Clause> clauses_;
    bool hasPrerelease_ = false;
};

// Selects highest stable (non-prerelease) version from candidates.
std::optional<Version> selectHighestStable(std::span<const Version> versions);

// Selects highest version satisfying ALL constraints simultaneously.
std::optional<Version> selectHighestMatching(std::span<const Constraint> constraints,
                                             std::span<const Version> versions);

} // namespace rook::pkg
