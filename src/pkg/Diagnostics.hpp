#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rook::pkg {

enum class ErrorCode {
    RPKG001, // Not a valid Rook library (e.g. missing rook.json)
    RPKG002, // Invalid manifest schema / invalid name, version, dependencies, or type != "library"
    RPKG003, // Missing or unsafe library entry / path traversal / symlink or submodule escape
    RPKG004, // Incompatible Rook toolchain version
    RPKG005, // Package source failed Rook compile/type-check admission
    RPKG006, // Invalid repository locator / unreachable Git repo / unresolvable revision or tags
    RPKG007, // Conflicting package version/revision requirements
    RPKG008, // Cyclic dependency or graph depth/size limit exceeded
    RPKG009, // Lockfile mismatch (--frozen) or integrity/cache corruption
    RPKG010, // Offline cache miss (--offline)
    RPKG011, // Security or resource limit exceeded (file count/size/timeout)
    RPKG012, // Transactional or package operation error
};

constexpr std::string_view toString(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::RPKG001:
        return "RPKG001";
    case ErrorCode::RPKG002:
        return "RPKG002";
    case ErrorCode::RPKG003:
        return "RPKG003";
    case ErrorCode::RPKG004:
        return "RPKG004";
    case ErrorCode::RPKG005:
        return "RPKG005";
    case ErrorCode::RPKG006:
        return "RPKG006";
    case ErrorCode::RPKG007:
        return "RPKG007";
    case ErrorCode::RPKG008:
        return "RPKG008";
    case ErrorCode::RPKG009:
        return "RPKG009";
    case ErrorCode::RPKG010:
        return "RPKG010";
    case ErrorCode::RPKG011:
        return "RPKG011";
    case ErrorCode::RPKG012:
        return "RPKG012";
    }
    return "RPKG012";
}

constexpr std::string_view defaultHeadline(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::RPKG001:
        return "Not a valid Rook library";
    case ErrorCode::RPKG002:
        return "Invalid package manifest";
    case ErrorCode::RPKG003:
        return "Invalid or unsafe package entry or file tree";
    case ErrorCode::RPKG004:
        return "Incompatible Rook toolchain version";
    case ErrorCode::RPKG005:
        return "Package source failed compiler validation";
    case ErrorCode::RPKG006:
        return "Invalid or unreachable package repository or revision";
    case ErrorCode::RPKG007:
        return "Conflicting package version requirements";
    case ErrorCode::RPKG008:
        return "Cyclic dependency or dependency graph limit exceeded";
    case ErrorCode::RPKG009:
        return "Lockfile mismatch or package integrity verification failed";
    case ErrorCode::RPKG010:
        return "Package not available in offline cache";
    case ErrorCode::RPKG011:
        return "Package security or resource limit exceeded";
    case ErrorCode::RPKG012:
        return "Package operation failed";
    }
    return "Package operation failed";
}

constexpr std::optional<ErrorCode> parseErrorCode(std::string_view text) noexcept {
    if (text == "RPKG001") return ErrorCode::RPKG001;
    if (text == "RPKG002") return ErrorCode::RPKG002;
    if (text == "RPKG003") return ErrorCode::RPKG003;
    if (text == "RPKG004") return ErrorCode::RPKG004;
    if (text == "RPKG005") return ErrorCode::RPKG005;
    if (text == "RPKG006") return ErrorCode::RPKG006;
    if (text == "RPKG007") return ErrorCode::RPKG007;
    if (text == "RPKG008") return ErrorCode::RPKG008;
    if (text == "RPKG009") return ErrorCode::RPKG009;
    if (text == "RPKG010") return ErrorCode::RPKG010;
    if (text == "RPKG011") return ErrorCode::RPKG011;
    if (text == "RPKG012") return ErrorCode::RPKG012;
    return std::nullopt;
}

constexpr bool operator==(ErrorCode c, std::string_view s) noexcept { return toString(c) == s; }
constexpr bool operator==(std::string_view s, ErrorCode c) noexcept { return toString(c) == s; }

struct PkgError : std::runtime_error {
    using FieldList = std::vector<std::pair<std::string, std::string>>;

    ErrorCode kind = ErrorCode::RPKG012;
    std::string code;
    std::string headline;
    FieldList fields;
    std::string formatted;

    PkgError(ErrorCode k, std::string head, FieldList kv = {})
        : std::runtime_error(""), kind(k), code(toString(k)), headline(std::move(head)),
          fields(std::move(kv)) {
        if (headline.empty()) headline = std::string(defaultHeadline(kind));
        rebuild();
    }

    explicit PkgError(ErrorCode k, FieldList kv = {})
        : std::runtime_error(""), kind(k), code(toString(k)), headline(defaultHeadline(k)),
          fields(std::move(kv)) {
        rebuild();
    }

    PkgError(std::string codeStr, std::string head, FieldList kv = {})
        : std::runtime_error(""), kind(parseErrorCode(codeStr).value_or(ErrorCode::RPKG012)),
          code(std::move(codeStr)), headline(std::move(head)), fields(std::move(kv)) {
        if (headline.empty()) headline = std::string(defaultHeadline(kind));
        rebuild();
    }

    PkgError(const PkgError&) = default;
    PkgError(PkgError&&) noexcept = default;
    PkgError& operator=(const PkgError&) = default;
    PkgError& operator=(PkgError&&) noexcept = default;
    ~PkgError() override = default;

    PkgError& addField(std::string key, std::string value) {
        if (!value.empty()) {
            fields.emplace_back(std::move(key), std::move(value));
            rebuild();
        }
        return *this;
    }

    PkgError withField(std::string key, std::string value) const& {
        PkgError copy(*this);
        copy.addField(std::move(key), std::move(value));
        return copy;
    }

    PkgError&& withField(std::string key, std::string value) && {
        addField(std::move(key), std::move(value));
        return std::move(*this);
    }

    std::optional<std::string_view> field(std::string_view key) const noexcept {
        for (const auto& [k, v] : fields) {
            if (k == key) return v;
        }
        return std::nullopt;
    }

    const std::string& format() const noexcept { return formatted; }
    const char* what() const noexcept override { return formatted.c_str(); }

    void rebuild() {
        std::string out = "error[" + code + "]: " + headline;
        for (const auto& [k, v] : fields) {
            if (v.empty()) continue;
            if (k.empty()) {
                out += "\n  " + v;
                continue;
            }
            std::size_t pos = 0;
            bool first = true;
            while (pos <= v.size()) {
                auto nl = v.find('\n', pos);
                std::string_view line = (nl == std::string::npos)
                                            ? std::string_view(v).substr(pos)
                                            : std::string_view(v).substr(pos, nl - pos);
                if (first) {
                    out += "\n  " + k + ": ";
                    out.append(line);
                    first = false;
                } else {
                    out += "\n    ";
                    out.append(line);
                }
                if (nl == std::string::npos) break;
                pos = nl + 1;
            }
        }
        formatted = std::move(out);
    }
};

} // namespace rook::pkg
