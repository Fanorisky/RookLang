#include "Lockfile.hpp"
#include "Hash.hpp"
#include "Manifest.hpp"

#include <fstream>
#include <nlohmann/json.hpp>
#include <sys/stat.h>
#include "compat.hpp"

namespace rook::pkg {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace {

PkgError lockError(std::string reason) {
    return PkgError(ErrorCode::RPKG009, "Invalid or mismatched rook.lock",
                    {{"reason", std::move(reason)}});
}

bool isValidCanonicalGitId(std::string_view id) noexcept {
    if (!id.starts_with("github:")) return false;
    std::string_view rest = id.substr(7);
    if (auto hash = rest.find('#'); hash != std::string_view::npos) {
        if (!isValidRookIdentifier(rest.substr(hash + 1))) return false;
        rest = rest.substr(0, hash);
    }
    auto slash = rest.find('/');
    if (slash == std::string_view::npos || rest.find('/', slash + 1) != std::string_view::npos) {
        return false;
    }
    std::string_view owner = rest.substr(0, slash);
    std::string_view repo = rest.substr(slash + 1);
    if (!isValidOwnerOrRepo(owner) || !isValidOwnerOrRepo(repo)) return false;
    for (unsigned char ch : rest) {
        if (ch >= 'A' && ch <= 'Z') return false;
    }
    return true;
}

} // namespace

Lockfile Lockfile::parseJson(std::string_view jsonText) {
    if (jsonText.size() > 16ULL * 1024ULL * 1024ULL) {
        throw lockError("rook.lock exceeds 16 MiB size limit");
    }

    nlohmann::json raw;
    try {
        raw = nlohmann::json::parse(jsonText.begin(), jsonText.end(), nullptr, true, false);
    } catch (const std::exception& e) {
        throw lockError(std::string("malformed JSON in rook.lock: ") + e.what());
    }

    if (!raw.is_object()) {
        throw lockError("rook.lock root must be a JSON object");
    }
    if (!raw.contains("lockfileVersion") || !raw.at("lockfileVersion").is_number_integer()) {
        throw lockError("missing integer field 'lockfileVersion' in rook.lock");
    }

    Lockfile lock;
    if (raw.contains("native")) {
        auto& entries = raw.at("native");
        if (!entries.is_object() || entries.size() > 256) throw lockError("invalid native table");
        for (auto& [id, component] : entries.items()) {
            if (!component.is_object() || !component.contains("id") || component.at("id") != id ||
                !component.contains("integrity") || !component.at("integrity").is_string() ||
                !isValidIntegrityHash(component.at("integrity").get<std::string>()))
                throw lockError("invalid native entry " + id);
            lock.native.emplace(id, component.dump());
        }
    }
    lock.lockfileVersion = raw.at("lockfileVersion").get<int>();
    if (lock.lockfileVersion != kLockfileVersion) {
        throw lockError("unsupported lockfileVersion " + std::to_string(lock.lockfileVersion) +
                        " (expected " + std::to_string(kLockfileVersion) + ")");
    }

    if (!raw.contains("root") || !raw.at("root").is_object()) {
        throw lockError("missing or non-object field 'root' in rook.lock");
    }
    for (const auto& [alias, entry] : raw.at("root").items()) {
        if (!isValidRookIdentifier(alias)) {
            throw lockError("invalid root dependency alias '" + alias + "' in rook.lock");
        }
        if (!entry.is_object() || !entry.contains("id") || !entry.at("id").is_string() ||
            !entry.contains("spec") || !entry.at("spec").is_string()) {
            throw lockError("root entry '" + alias + "' in rook.lock must contain string 'id' and 'spec'");
        }
        LockedRootDep dep;
        dep.id = entry.at("id").get<std::string>();
        dep.spec = entry.at("spec").get<std::string>();
        if (!isValidCanonicalGitId(dep.id)) {
            throw lockError("invalid canonical package id '" + dep.id + "' in rook.lock root");
        }
        lock.root.emplace(alias, std::move(dep));
    }

    if (!raw.contains("packages")) {
        throw lockError("missing field 'packages' in rook.lock");
    }
    const auto& pkgsVal = raw.at("packages");
    auto parseOnePkg = [&](const nlohmann::json& item) {
        if (!item.is_object()) {
            throw lockError("package entry in rook.lock must be a JSON object");
        }
        for (const char* reqField : {"id", "source", "version", "rev", "commit", "integrity"}) {
            if (!item.contains(reqField) || !item.at(reqField).is_string()) {
                throw lockError(std::string("package entry in rook.lock missing string field '") +
                                reqField + "'");
            }
        }
        LockedPackage pkg;
        pkg.id = item.at("id").get<std::string>();
        pkg.source = item.at("source").get<std::string>();
        pkg.version = item.at("version").get<std::string>();
        pkg.rev = item.at("rev").get<std::string>();
        pkg.commit = item.at("commit").get<std::string>();
        pkg.integrity = item.at("integrity").get<std::string>();

        if (!isValidCanonicalGitId(pkg.id)) {
            throw lockError("invalid canonical package id '" + pkg.id + "' in rook.lock");
        }
        if (!pkg.version.empty() && !tryParseVersion(pkg.version).has_value()) {
            throw lockError("invalid SemVer version '" + pkg.version + "' for '" + pkg.id +
                            "' in rook.lock");
        }
        if (!isCommitSha40(pkg.commit)) {
            throw lockError("invalid 40-hex commit SHA '" + pkg.commit + "' for '" + pkg.id +
                            "' in rook.lock");
        }
        if (!isValidIntegrityHash(pkg.integrity)) {
            throw lockError("invalid sha256 integrity digest '" + pkg.integrity + "' for '" +
                            pkg.id + "' in rook.lock");
        }

        if (item.contains("dependencies")) {
            if (!item.at("dependencies").is_object()) {
                throw lockError("field 'dependencies' for '" + pkg.id +
                                "' in rook.lock must be a JSON object");
            }
            for (const auto& [depAlias, depTarget] : item.at("dependencies").items()) {
                if (!isValidRookIdentifier(depAlias) || !depTarget.is_string()) {
                    throw lockError("invalid dependency mapping in '" + pkg.id + "' in rook.lock");
                }
                std::string targetId = depTarget.get<std::string>();
                if (!isValidCanonicalGitId(targetId)) {
                    throw lockError("invalid dependency target id '" + targetId + "' in '" +
                                    pkg.id + "' in rook.lock");
                }
                pkg.dependencies.emplace(depAlias, std::move(targetId));
            }
        }

        if (!lock.packages.emplace(pkg.id, pkg).second) {
            throw lockError("duplicate package id '" + pkg.id + "' in rook.lock");
        }
    };

    if (pkgsVal.is_array()) {
        for (const auto& item : pkgsVal) {
            parseOnePkg(item);
        }
    } else if (pkgsVal.is_object()) {
        for (const auto& [key, item] : pkgsVal.items()) {
            if (!item.is_object()) {
                throw lockError("package entry '" + key + "' in rook.lock must be an object");
            }
            nlohmann::json copy = item;
            if (!copy.contains("id")) copy["id"] = key;
            parseOnePkg(copy);
        }
    } else {
        throw lockError("field 'packages' in rook.lock must be an array or object");
    }

    // Verify referential integrity inside rook.lock
    for (const auto& [alias, rootDep] : lock.root) {
        if (!lock.packages.contains(rootDep.id)) {
            throw lockError("root dependency '" + alias + "' references missing package '" +
                            rootDep.id + "' in rook.lock");
        }
    }
    for (const auto& [id, pkg] : lock.packages) {
        for (const auto& [depAlias, targetId] : pkg.dependencies) {
            if (!lock.packages.contains(targetId)) {
                throw lockError("package '" + id + "' dependency '" + depAlias +
                                "' references missing package '" + targetId + "' in rook.lock");
            }
        }
    }

    return lock;
}

Lockfile Lockfile::loadFromFile(const fs::path& lockPath) {
    struct stat st {};
    if (::lstat(lockPath.string().c_str(), &st) != 0) {
        throw lockError("missing rook.lock at " + lockPath.string());
    }
    if (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
        throw lockError("rook.lock must be a regular file, not a symbolic link");
    }
    std::ifstream in(lockPath, std::ios::binary);
    if (!in) {
        throw lockError("unable to read " + lockPath.string());
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parseJson(text);
}

std::optional<Lockfile> Lockfile::tryLoadFromDir(const fs::path& projectRoot) {
    fs::path lockPath = projectRoot / "rook.lock";
    struct stat st {};
    if (::lstat(lockPath.string().c_str(), &st) != 0) {
        return std::nullopt;
    }
    return loadFromFile(lockPath);
}

const LockedPackage* Lockfile::findPackage(std::string_view canonicalId) const noexcept {
    auto it = packages.find(std::string(canonicalId));
    if (it == packages.end()) return nullptr;
    return &it->second;
}

bool Lockfile::satisfiesRevision(const LockedPackage& pkg, const RevisionSpec& rev) {
    switch (rev.kind) {
    case RevisionKind::DefaultLatestRelease: {
        if (pkg.version.empty()) return false;
        auto v = tryParseVersion(pkg.version);
        return v.has_value() && !v->isPrerelease();
    }
    case RevisionKind::SemverConstraint: {
        if (!rev.constraint.has_value() || pkg.version.empty()) return false;
        auto v = tryParseVersion(pkg.version);
        return v.has_value() && rev.constraint->matches(*v);
    }
    case RevisionKind::ExactTag: {
        if (pkg.rev == rev.tag) return true;
        if (rev.tagVersion.has_value() && !pkg.version.empty()) {
            auto lockedVer = tryParseVersion(pkg.version);
            if (lockedVer.has_value() && *lockedVer == *rev.tagVersion &&
                (pkg.rev == rev.tag || pkg.rev.starts_with('^') || pkg.rev.starts_with('~') ||
                 pkg.rev == lockedVer->toString() || ("v" + lockedVer->toString()) == rev.tag)) {
                return pkg.rev == rev.tag;
            }
        }
        return false;
    }
    case RevisionKind::CommitSha:
        return pkg.commit == rev.commitSha;
    }
    return false;
}

std::string Lockfile::toJsonString() const {
    Json out = Json::object();
    out["lockfileVersion"] = lockfileVersion;

    Json rootObj = Json::object();
    for (const auto& [alias, dep] : root) {
        Json d = Json::object();
        d["id"] = dep.id;
        d["spec"] = dep.spec;
        rootObj[alias] = std::move(d);
    }
    out["root"] = std::move(rootObj);

    Json pkgArray = Json::array();
    for (const auto& [_, pkg] : packages) {
        Json p = Json::object();
        p["id"] = pkg.id;
        p["source"] = pkg.source;
        p["version"] = pkg.version;
        p["rev"] = pkg.rev;
        p["commit"] = pkg.commit;
        p["integrity"] = pkg.integrity;
        Json deps = Json::object();
        for (const auto& [depAlias, targetId] : pkg.dependencies) {
            deps[depAlias] = targetId;
        }
        p["dependencies"] = std::move(deps);
        pkgArray.push_back(std::move(p));
    }
    out["packages"] = std::move(pkgArray);
    for (auto& [id, item] : native) out["native"][id] = Json::parse(item);

    return out.dump(2) + "\n";
}

} // namespace rook::pkg
