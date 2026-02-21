#include "Native.hpp"
#include "Hash.hpp"
#include "Manager.hpp"
#include "rook/plugin_contract.hpp"
#include <algorithm>
#include <functional>
#include <nlohmann/json.hpp>
#include <set>

namespace rook::pkg {
namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;
[[noreturn]] void invalid(const std::string& message) {
    throw PkgError(ErrorCode::RPKG002, "Invalid native component: " + message);
}
void fields(const Json& item, const std::set<std::string>& allowed) {
    if (!item.is_object()) invalid("expected object");
    for (auto& [key, _] : item.items())
        if (!allowed.contains(key)) invalid("unknown field " + key);
}
std::string value(const Json& v) {
    if (!v.is_string() || v.get_ref<const std::string&>().empty() ||
        v.get_ref<const std::string&>().size() > 256)
        invalid("expected a short nonempty string");
    return v.get<std::string>();
}
std::string field(const Json& item, const std::string& key) {
    if (!item.contains(key)) invalid("missing " + key);
    return value(item.at(key));
}
std::vector<std::string> list(const Json& item, const std::string& key, bool required = true) {
    if (!required && !item.contains(key)) return {};
    if (!item.contains(key) || !item.at(key).is_array() || item.at(key).empty() ||
        item.at(key).size() > 512)
        invalid("expected nonempty bounded array for " + key);
    std::vector<std::string> result;
    std::set<std::string> seen;
    for (const auto& el : item.at(key)) {
        auto s = value(el);
        if (!seen.insert(s).second) invalid("duplicate " + key + " entry " + s);
        result.emplace_back(std::move(s));
    }
    return result;
}
std::string coreVersion(std::string s) {
    auto v = tryParseVersion(s);
    if (!v || v->toCoreString() != s || v->major > 9999999999ULL || v->minor > 9999999999ULL ||
        v->patch > 9999999999ULL)
        invalid("expected major.minor.patch version");
    return s;
}
void path(const fs::path& base, const std::string& rel, bool dir = false) {
    auto bad = [&] { throw PkgError(ErrorCode::RPKG003, "Unsafe or missing native path: " + rel); };
    if (rel.empty() || rel.front() == '/' || rel.back() == '/' || rel.find("//") != rel.npos ||
        rel.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_./") != rel.npos)
        bad();
    fs::path p = base;
    for (const auto& part : fs::path(rel)) {
        if (part == "." || part == ".." || part == ".git" || part.empty()) bad();
        p /= part;
        if (!base.empty() && fs::is_symlink(fs::symlink_status(p))) bad();
    }
    if (!base.empty() && !(dir ? fs::is_directory(p) : fs::is_regular_file(p))) bad();
}
void pinned(const fs::path& base, const std::string& file, const std::string& hash, bool dir) {
    path(base, file, dir);
    if (!isValidIntegrityHash(hash)) invalid("expected sha256 digest for " + file);
    if (!base.empty() &&
        (dir ? hashDirectoryTree(base / file) : "sha256:" + sha256FileHex(base / file)) != hash)
        throw PkgError(ErrorCode::RPKG009, "Native dependency integrity mismatch: " + file);
}
} // namespace

std::string nativeExtension(const std::string& target, bool linked) {
    if (linked) return ".a";
    if (target.ends_with("-cygwin") || target.ends_with("-windows-gnu")) return ".dll";
    if (target.ends_with("-darwin")) return ".dylib";
    return ".so";
}

NativeComponents parseNative(const std::string& json, const std::optional<fs::path>& root,
                             const std::string& version) {
    NativeComponents result;
    auto entries = Json::parse(json);
    if (!entries.is_array() || entries.empty() || entries.size() > 32)
        invalid("expected 1 to 32 components");
    for (const auto& item : entries) {
        fields(item, {"id", "abi", "root", "targets", "linkage", "sources", "includes", "defines",
                      "requires", "vendor", "prebuilt"});
        NativeComponent c;
        c.id = field(item, "id");
        if (!plugin::identifier(c.id)) invalid("invalid id " + c.id);
        if (field(item, "abi") != "1.0") invalid("unsupported ABI for " + c.id);
        c.version = coreVersion(version);
        c.root = field(item, "root");
        path(root.value_or(fs::path{}), c.root, true);
        if (root) {
            c.directory = fs::canonical(*root / c.root);
            c.integrity = hashDirectoryTree(c.directory);
        }
        c.sources = list(item, "sources");
        for (const auto& file : c.sources) {
            path(c.directory, file);
            if (!file.ends_with(".c") && !file.ends_with(".cpp") && !file.ends_with(".cc"))
                invalid("expected C or C++ source: " + file);
        }
        c.includes = list(item, "includes", false);
        for (const auto& inc : c.includes)
            path(c.directory, inc, true);
        c.defines = list(item, "defines", false);
        std::set<std::string> macros;
        for (const auto& def : c.defines) {
            auto eq = def.find('=');
            auto name = def.substr(0, eq);
            if (!plugin::identifier(name) || def.starts_with("ROOK_PLUGIN_") || name == "PUBLIC" ||
                name == "PRIVATE" || name == "INTERFACE" || !macros.insert(name).second ||
                (eq != def.npos &&
                 (eq + 1 == def.size() || def.find_first_not_of("0123456789", eq + 1) != def.npos)))
                invalid("expected macro NAME or NAME=integer");
        }
        for (auto& target : list(item, "targets")) {
            if (target.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != target.npos ||
                std::count(target.begin(), target.end(), '-') < 2)
                invalid("invalid target " + target);
            c.targets.insert(target);
        }
        for (auto& mode : list(item, "linkage")) {
            if (mode != "static" && mode != "dynamic") invalid("unknown linkage " + mode);
            c.linkage.insert(mode);
        }
        for (const auto* section : {"requires", "vendor", "prebuilt"}) {
            if (!item.contains(section)) continue;
            const auto& deps = item.at(section);
            if (!deps.is_object() || deps.size() > 64) invalid("invalid " + std::string(section));
            for (const auto& [name, v] : deps.items()) {
                if (section == std::string_view("prebuilt")) {
                    fields(v, {"path", "integrity"});
                    auto cut = name.rfind('/');
                    if (cut == name.npos || !c.targets.contains(name.substr(0, cut)) ||
                        !c.linkage.contains(name.substr(cut + 1)))
                        invalid("invalid prebuilt target/linkage");
                    auto& binary = c.prebuilt[name];
                    binary = {field(v, "path"), field(v, "integrity")};
                    const auto target = name.substr(0, cut);
                    bool linked = name.substr(cut + 1) == "static";
                    if ((!linked &&
                         (target.ends_with("bionic28") || target.ends_with("emscripten"))) ||
                        !binary.path.ends_with(nativeExtension(target, linked)))
                        invalid("invalid prebuilt file for " + name);
                    pinned(c.directory, binary.path, binary.integrity, false);
                } else {
                    if (!plugin::identifier(name)) invalid("invalid dependency id " + name);
                    if (section == std::string_view("requires")) {
                        c.requiresPlugins[name] = coreVersion(value(v));
                    } else {
                        fields(v, {"version", "path", "integrity"});
                        auto& lib = c.vendor[name];
                        lib = {coreVersion(field(v, "version")), field(v, "path"),
                               field(v, "integrity")};
                        pinned(c.directory, lib.path, lib.integrity, true);
                    }
                }
            }
        }
        c.metadata = item.dump();
        if (!result.emplace(c.id, c).second) invalid("duplicate id " + c.id);
    }
    return result;
}

void resolveNative(ResolvedGraph& graph) {
    std::map<std::string, std::pair<std::string, std::string>> vendors;
    auto add = [&](const Manifest& package, const std::string& source) {
        for (auto& [id, c] : package.native) {
            if (graph.native.size() >= 256) invalid("too many native components");
            if (!graph.native.emplace(id, c).second)
                throw PkgError(ErrorCode::RPKG007, "Duplicate native component " + id);
            for (const auto& [key, lib] : c.vendor) {
                auto pin = std::pair{lib.version, lib.integrity};
                if (!vendors.emplace(key, pin).second && vendors.at(key) != pin)
                    throw PkgError(ErrorCode::RPKG007, "Native dependency conflict: " + key);
            }
            auto lock = Json::parse(c.metadata);
            lock["package"] = source;
            lock["version"] = c.version;
            lock["integrity"] = c.integrity;
            graph.lockfile.native[id] = lock.dump();
        }
    };
    add(graph.rootManifest, "root");
    for (auto& [id, node] : graph.nodes) {
        if (!node.manifest.native.empty() && !node.isLocal &&
            node.version != node.manifest.versionRaw.value_or(""))
            throw PkgError(ErrorCode::RPKG009,
                           "Native package tag and manifest version differ: " + id);
        add(node.manifest, node.isLocal ? "local:" + node.manifest.name : id);
    }
    std::set<std::string> visiting, done;
    std::function<void(const std::string&)> visit = [&](const std::string& id) {
        if (done.contains(id)) return;
        if (!visiting.insert(id).second)
            throw PkgError(ErrorCode::RPKG008, "Native plugin cycle: " + id);
        for (auto& [dep, ver] : graph.native.at(id).requiresPlugins) {
            auto it = graph.native.find(dep);
            if (it == graph.native.end() || it->second.version != ver)
                throw PkgError(ErrorCode::RPKG007,
                               id + " requires native plugin " + dep + "@" + ver);
            visit(dep);
        }
        visiting.erase(id);
        done.insert(id);
    };
    for (auto& [id, _] : graph.native)
        visit(id);
}
} // namespace rook::pkg
