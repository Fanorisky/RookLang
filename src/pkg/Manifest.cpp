#include "Manifest.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <sys/stat.h>
#include "compat.hpp"

namespace rook::pkg {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace {

PkgError makeManifestError(ErrorCode code, std::string headline, std::string_view repoContext,
                           std::string reason) {
    PkgError err(code, std::move(headline));
    if (!repoContext.empty()) err.addField("repository", std::string(repoContext));
    if (!reason.empty()) err.addField("reason", std::move(reason));
    return err;
}

bool isPathStrictlyInside(const fs::path& canonicalChild, const fs::path& canonicalParent) {
    auto rel = canonicalChild.lexically_relative(canonicalParent);
    if (rel.empty()) return false;
    for (const auto& part : rel) {
        if (part == ".." || part == ".") {
            if (part == "..") return false;
        }
    }
    auto first = rel.begin();
    if (first == rel.end() || *first == ".." || *first == ".") return false;
    return true;
}

} // namespace

bool isReservedRookKeyword(std::string_view text) noexcept {
    constexpr std::string_view keywords[] = {
        "fn",      "class", "extends", "override", "let",      "var",    "while",
        "if",      "else",  "return",  "break",    "continue", "for",    "in",
        "true",    "false", "import",  "extern",   "this",     "public", "protected",
        "private", "match", "yield",   "comptime", "super", "async", "await"};
    return std::ranges::find(keywords, text) != std::end(keywords);
}

bool isValidRookIdentifier(std::string_view text) noexcept {
    if (text.empty()) return false;
    unsigned char first = static_cast<unsigned char>(text.front());
    if (!(std::isalpha(first) || first == '_')) return false;
    for (unsigned char ch : text) {
        if (!(std::isalnum(ch) || ch == '_')) return false;
    }
    return !isReservedRookKeyword(text);
}

bool isLexicallySafeRelativeRookPath(std::string_view relPath) noexcept {
    if (relPath.empty()) return false;
    if (relPath.front() == '/' || relPath.front() == '\\') return false;
    if (relPath.find('\\') != std::string_view::npos) return false;
    for (unsigned char ch : relPath) {
        if (ch < 0x20 || ch == 0x7f) return false;
    }
    if (!relPath.ends_with(".rook")) return false;

    fs::path p(relPath);
    if (p.is_absolute() || p.has_root_name() || p.has_root_directory()) return false;

    int depth = 0;
    bool hasFilename = false;
    for (const auto& comp : p) {
        auto s = comp.string();
        if (s.empty() || s == ".") return false;
        if (s == "..") return false;
        if (s == ".git") return false;
        ++depth;
        hasFilename = true;
    }
    if (!hasFilename || depth > 32) return false;
    if (p.filename().string() == ".rook") return false;
    return true;
}

bool Manifest::hasGitDependencies() const noexcept {
    for (const auto& [_, dep] : dependencies) {
        if (dep.locator.isGit()) return true;
    }
    return false;
}

Manifest Manifest::parseJson(std::string_view jsonText, ManifestRole role,
                             const std::optional<fs::path>& manifestRoot,
                             std::string_view repoContext) {
    if (jsonText.size() > kMaxManifestBytes) {
        throw makeManifestError(ErrorCode::RPKG011, "Package manifest exceeds maximum size limit",
                                repoContext, "rook.json exceeds 1 MiB limit");
    }

    nlohmann::json raw;
    try {
        raw = nlohmann::json::parse(jsonText.begin(), jsonText.end(), nullptr, true, false);
    } catch (const std::exception& e) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                std::string("malformed JSON in rook.json: ") + e.what());
    }

    if (!raw.is_object()) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                "rook.json root must be a JSON object");
    }

    // Check known fields' types and reject unexpected types cleanly
    static const std::set<std::string> allowedKeys = {
        "name", "entry", "version", "type", "rook", "dependencies", "description", "license",
        "authors", "repository", "homepage", "native", "platforms", "assets"};
    for (const auto& [key, val] : raw.items()) {
        if (!allowedKeys.contains(key)) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "unknown field '" + key + "' in rook.json");
        }
        if ((key == "description" || key == "license" || key == "repository" ||
             key == "homepage") &&
            !val.is_string()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field '" + key + "' must be a string");
        }
        if (key == "authors") {
            if (!val.is_array() ||
                !std::ranges::all_of(val, [](const auto& item) { return item.is_string(); })) {
                throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                        "field 'authors' must be an array of strings");
            }
        }
    }

    Manifest m;

    // 1. "name"
    if (!raw.contains("name") || !raw.at("name").is_string()) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                "missing or non-string required field 'name'");
    }
    m.name = raw.at("name").get<std::string>();
    if (!isValidRookIdentifier(m.name)) {
        throw makeManifestError(
            ErrorCode::RPKG002, "Invalid package manifest", repoContext,
            "field 'name' ('" + m.name +
                "') must be a valid Rook identifier and not a reserved keyword");
    }

    // 2. "entry"
    if (!raw.contains("entry") || !raw.at("entry").is_string()) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                "missing or non-string required field 'entry'");
    }
    m.entry = raw.at("entry").get<std::string>();
    if (!isLexicallySafeRelativeRookPath(m.entry)) {
        throw makeManifestError(
            ErrorCode::RPKG003, "Invalid or unsafe package entry", repoContext,
            "field 'entry' ('" + m.entry +
                "') must be a relative '.rook' file path strictly inside the package root");
    }

    // 3. "type"
    if (raw.contains("type")) {
        if (!raw.at("type").is_string()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'type' must be a string");
        }
        std::string t = raw.at("type").get<std::string>();
        if (t != "application" && t != "game" && t != "library") {
            throw makeManifestError(
                ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                "field 'type' must be 'library', 'application', or 'game' (got '" + t + "')");
        }
        if ((role == ManifestRole::GitLibrary || role == ManifestRole::LocalDependency) &&
            t != "library") {
            throw makeManifestError(ErrorCode::RPKG002, "Package is not a Rook library",
                                    repoContext,
                                    "package declares \"type\": \"" + t +
                                        "\", expected \"type\": \"library\"");
        }
        m.type = std::move(t);
    } else if (role == ManifestRole::GitLibrary) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                "missing required field \"type\": \"library\"");
    }

    // 4. "version"
    if (raw.contains("version")) {
        if (!raw.at("version").is_string()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'version' must be a SemVer 2.0.0 string");
        }
        std::string vStr = raw.at("version").get<std::string>();
        auto parsedVer = tryParseVersion(vStr);
        if (!parsedVer.has_value()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'version' ('" + vStr +
                                        "') is not a valid SemVer 2.0.0 version");
        }
        m.versionRaw = std::move(vStr);
        m.version = std::move(*parsedVer);
    } else if (role == ManifestRole::GitLibrary) {
        throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                "missing required SemVer 2.0.0 field 'version'");
    }

    if (raw.contains("native"))
        m.native = parseNative(raw.at("native").dump(), manifestRoot, m.versionRaw.value_or(""));

    if (raw.contains("assets")) {
        if (!raw.at("assets").is_object())
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'assets' must be a JSON object");
        m.assets = raw.at("assets").dump();
    }
    if (raw.contains("platforms")) {
        const auto& entries = raw.at("platforms");
        if (!entries.is_object())
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'platforms' must be a JSON object");
        for (const auto& [platform, settings] : entries.items()) {
            if (!settings.is_object())
                throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                        "settings for platform '" + platform +
                                            "' must be a JSON object");
            m.platforms.emplace(platform, settings.dump());
        }
    }

    // 5. "rook"
    if (raw.contains("rook")) {
        if (!raw.at("rook").is_string()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'rook' must be a SemVer constraint string");
        }
        std::string rStr = raw.at("rook").get<std::string>();
        auto parsedConstraint = Constraint::tryParse(rStr);
        if (!parsedConstraint.has_value()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'rook' ('" + rStr +
                                        "') is not a valid SemVer version constraint");
        }
        m.rookConstraintRaw = std::move(rStr);
        m.rookConstraint = std::move(*parsedConstraint);
    }

    // 6. "dependencies"
    if (raw.contains("dependencies")) {
        const auto& depsObj = raw.at("dependencies");
        if (!depsObj.is_object()) {
            throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                    "field 'dependencies' must be a JSON object");
        }
        std::set<std::string> seenCanonicalIds;
        for (const auto& [alias, specVal] : depsObj.items()) {
            if (!isValidRookIdentifier(alias)) {
                throw makeManifestError(
                    ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                    "dependency alias '" + alias +
                        "' must be a valid Rook identifier and not a reserved keyword");
            }
            if (!specVal.is_string()) {
                throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                        "dependency specifier for '" + alias +
                                            "' must be a string");
            }
            std::string specStr = specVal.get<std::string>();
            Locator loc;
            try {
                loc = Locator::parseManifestSpec(specStr, manifestRoot);
            } catch (const PkgError& e) {
                if (e.kind == ErrorCode::RPKG002) throw;
                throw makeManifestError(ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                                        "invalid dependency '" + alias + "' ('" + specStr +
                                            "'): " + e.headline);
            }

            std::string identityKey;
            if (loc.isGit()) {
                identityKey = loc.canonicalId();
            } else if (manifestRoot.has_value()) {
                std::error_code ec;
                auto resolvedLocal = fs::weakly_canonical(*manifestRoot / loc.localPath, ec);
                identityKey = "local:" + (ec ? (*manifestRoot / loc.localPath).lexically_normal().string()
                                             : resolvedLocal.string());
            } else {
                identityKey = "local:" + fs::path(loc.localPath).lexically_normal().generic_string();
            }

            if (!seenCanonicalIds.insert(identityKey).second) {
                throw makeManifestError(
                    ErrorCode::RPKG002, "Invalid package manifest", repoContext,
                    "duplicate dependency targeting the same package identity '" + identityKey +
                        "'");
            }

            m.dependencies.emplace(alias,
                                   DependencyDecl{alias, std::move(specStr), std::move(loc)});
        }
    }

    return m;
}

Manifest Manifest::loadFromFile(const fs::path& manifestFile, ManifestRole role,
                                std::string_view repoContext, bool checkEntryOnDisk,
                                std::string* source) {
    struct stat st {};
    if (::lstat(manifestFile.string().c_str(), &st) != 0) {
        if (role == ManifestRole::GitLibrary || !repoContext.empty()) {
            throw makeManifestError(ErrorCode::RPKG001, "Not a valid Rook library", repoContext,
                                    "missing rook.json");
        }
        throw makeManifestError(ErrorCode::RPKG001, "Not a valid Rook project or library",
                                repoContext, "missing rook.json at " + manifestFile.string());
    }
    if (S_ISLNK(st.st_mode)) {
        throw makeManifestError(ErrorCode::RPKG003, "Unsafe package manifest", repoContext,
                                "rook.json must be a regular file, not a symbolic link");
    }
    if (!S_ISREG(st.st_mode)) {
        throw makeManifestError(ErrorCode::RPKG001, "Not a valid Rook library", repoContext,
                                "rook.json is not a regular file");
    }
    if (static_cast<std::uintmax_t>(st.st_size) > kMaxManifestBytes) {
        throw makeManifestError(ErrorCode::RPKG011, "Package manifest exceeds maximum size limit",
                                repoContext, "rook.json exceeds 1 MiB limit");
    }

    std::ifstream in(manifestFile, std::ios::binary);
    if (!in) {
        throw makeManifestError(ErrorCode::RPKG001, "Cannot read package manifest", repoContext,
                                "unable to open " + manifestFile.string());
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.eof() && in.fail()) {
        throw makeManifestError(ErrorCode::RPKG001, "Cannot read package manifest", repoContext,
                                "I/O error reading " + manifestFile.string());
    }

    fs::path pkgRoot = manifestFile.parent_path();
    Manifest m = parseJson(content, role, pkgRoot, repoContext);
    m.checkToolchainCompatibility(ROOK_VERSION, repoContext);
    if (checkEntryOnDisk) {
        m.validateEntryOnDisk(pkgRoot, repoContext);
    }
    if (source) *source = std::move(content);
    return m;
}

Manifest Manifest::loadFromDir(const fs::path& packageRoot, ManifestRole role,
                               std::string_view repoContext, bool checkEntryOnDisk,
                               std::string* source) {
    std::error_code ec;
    if (!fs::exists(packageRoot, ec) || !fs::is_directory(packageRoot, ec)) {
        throw makeManifestError(ErrorCode::RPKG001, "Package directory not found", repoContext,
                                "directory does not exist: " + packageRoot.string());
    }
    return loadFromFile(packageRoot / "rook.json", role, repoContext, checkEntryOnDisk, source);
}

fs::path Manifest::validateEntryOnDisk(const fs::path& packageRoot,
                                       std::string_view repoContext) const {
    if (!isLexicallySafeRelativeRookPath(entry)) {
        throw makeManifestError(
            ErrorCode::RPKG003, "Invalid or unsafe package entry", repoContext,
            "entry '" + entry + "' must be a relative '.rook' path inside package root");
    }

    std::error_code ec;
    fs::path canonicalRoot = fs::canonical(packageRoot, ec);
    if (ec) {
        throw makeManifestError(ErrorCode::RPKG003, "Invalid package directory", repoContext,
                                "cannot resolve canonical package root: " + packageRoot.string());
    }

    // Walk every path component from canonicalRoot using lstat to reject any symlink traversal!
    fs::path current = canonicalRoot;
    fs::path rel(entry);
    std::size_t compCount = 0;
    std::size_t totalComps = 0;
    for (const auto& _ : rel) {
        (void)_;
        ++totalComps;
    }

    for (const auto& comp : rel) {
        ++compCount;
        current /= comp;
        struct stat st {};
        if (::lstat(current.string().c_str(), &st) != 0) {
            throw makeManifestError(ErrorCode::RPKG003, "Missing package entry file", repoContext,
                                    "declared entry '" + entry + "' does not exist");
        }
        if (S_ISLNK(st.st_mode)) {
            throw makeManifestError(ErrorCode::RPKG003, "Unsafe symbolic link in package entry",
                                    repoContext,
                                    "entry path '" + entry + "' traverses symbolic link '" +
                                        comp.string() + "'");
        }
        if (compCount < totalComps) {
            if (!S_ISDIR(st.st_mode)) {
                throw makeManifestError(ErrorCode::RPKG003, "Invalid package entry path",
                                        repoContext,
                                        "parent component '" + comp.string() +
                                            "' of entry '" + entry + "' is not a directory");
            }
        } else {
            if (!S_ISREG(st.st_mode)) {
                throw makeManifestError(ErrorCode::RPKG003, "Invalid package entry file",
                                        repoContext,
                                        "declared entry '" + entry + "' is not a regular file");
            }
        }
    }

    fs::path canonicalEntry = fs::canonical(current, ec);
    if (ec || !isPathStrictlyInside(canonicalEntry, canonicalRoot)) {
        throw makeManifestError(ErrorCode::RPKG003, "Package entry escapes package root",
                                repoContext,
                                "entry '" + entry + "' resolves outside package directory");
    }

    return canonicalEntry;
}

void Manifest::checkToolchainCompatibility(std::string_view currentRookVersion,
                                           std::string_view repoContext) const {
    if (!rookConstraint.has_value()) return;
    auto currentVer = tryParseVersion(currentRookVersion);
    if (!currentVer.has_value()) {
        currentVer = tryParseTagVersion(currentRookVersion);
    }
    if (!currentVer.has_value()) return;

    if (!rookConstraint->matches(*currentVer)) {
        PkgError err(ErrorCode::RPKG004, "Incompatible Rook toolchain version");
        if (!repoContext.empty()) err.addField("repository", std::string(repoContext));
        err.addField("package", name);
        err.addField("required", rookConstraint->raw());
        err.addField("current", currentVer->toString());
        throw err;
    }
}

std::string Manifest::toJsonString() const {
    Json out = Json::object();
    out["name"] = name;
    if (versionRaw.has_value()) {
        out["version"] = *versionRaw;
    } else if (version.has_value()) {
        out["version"] = version->toString();
    }
    if (type.has_value()) {
        out["type"] = *type;
    }
    out["entry"] = entry;
    if (rookConstraintRaw.has_value()) {
        out["rook"] = *rookConstraintRaw;
    } else if (rookConstraint.has_value()) {
        out["rook"] = rookConstraint->raw();
    }
    Json deps = Json::object();
    for (const auto& [alias, decl] : dependencies) {
        deps[alias] = decl.rawSpec;
    }
    out["dependencies"] = std::move(deps);
    for (auto& [_, c] : native) out["native"].push_back(Json::parse(c.metadata));
    if (!assets.empty()) out["assets"] = Json::parse(assets);
    for (auto& [platform, settings] : platforms)
        out["platforms"][platform] = Json::parse(settings);
    return out.dump(2) + "\n";
}

std::string editDependency(std::string_view manifestJson, const std::string& alias,
                           const std::optional<std::string>& spec) {
    Json doc = Json::parse(manifestJson);
    if (spec.has_value())
        doc["dependencies"][alias] = *spec;
    else if (auto deps = doc.find("dependencies"); deps != doc.end())
        deps->erase(alias);
    return doc.dump(2) + "\n";
}

} // namespace rook::pkg
