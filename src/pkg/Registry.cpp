#include "Registry.hpp"
#include "Hash.hpp"
#include "Manifest.hpp"
#include <algorithm>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

namespace rook::pkg {
namespace {
[[noreturn]] void invalid(std::string message) {
    throw PkgError(ErrorCode::RPKG002, "Invalid registry index", {{"reason", std::move(message)}});
}

std::string folded(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

std::string readCatalog(const std::filesystem::path& index) {
    std::error_code error;
    const auto size = std::filesystem::file_size(index, error);
    if (error || size > 8 * 1024 * 1024) invalid("missing or oversized catalog " + index.string());
    std::ifstream input(index, std::ios::binary);
    std::string text(size, '\0');
    if (!input.read(text.data(), std::streamsize(size)) || input.peek() != EOF)
        invalid("cannot read catalog " + index.string());
    return text;
}
} // namespace

Registry::Registry(const std::filesystem::path& index) : Registry(readCatalog(index)) {}

Registry::Registry(const std::string& text) {
    auto doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_object() || !doc.contains("schema") || !doc["schema"].is_number_integer() ||
        doc["schema"] != 1 || !doc.contains("releases") || !doc["releases"].is_array())
        invalid("expected schema 1 and a releases array");
    for (const auto& item : doc.at("releases")) {
        auto field = [&](const char* key) {
            if (!item.contains(key) || !item.at(key).is_string())
                invalid(std::string("missing ") + key);
            auto value = item.at(key).get<std::string>();
            if (value.empty() || value.size() > 512 ||
                std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; }))
                invalid(std::string("invalid ") + key);
            return value;
        };
        auto name = field("name");
        auto version = tryParseVersion(field("version"));
        auto source = field("source");
        auto sha = field("commit");
        auto integrity = field("integrity");
        if (!isValidRookIdentifier(name) || !version || !isCommitSha40(sha) ||
            !isValidIntegrityHash(integrity))
            invalid("invalid release for " + name);
        auto locator = Locator::parseGitLocator(source + "@" + sha);
        if (locator.canonicalSource() != source || locator.revision.commitSha != sha)
            invalid("expected a canonical GitHub source for " + name);
        auto& releases = packages[name];
        if (!releases.empty() && releases.front().source.canonicalId() != locator.canonicalId())
            invalid("multiple repositories for " + name);
        releases.push_back({name, *version, field("description"), std::move(locator), integrity});
    }
    std::map<std::string, std::set<std::string>> names;
    for (const auto& [name, releases] : packages)
        names[releases.front().source.canonicalId()].insert(name);
    for (auto& [name, releases] : packages) {
        if (names.at(releases.front().source.canonicalId()).size() > 1)
            for (auto& release : releases)
                release.source.package = name;
        std::ranges::sort(releases, [](auto& a, auto& b) { return a.version > b.version; });
        for (size_t i = 1; i < releases.size(); ++i)
            if (releases[i - 1].version == releases[i].version)
                invalid("ambiguous release version for " + name);
    }
}

void Registry::search(std::string_view query, std::ostream& out) const {
    const auto term = folded(std::string(query));
    for (const auto& [name, releases] : packages) {
        for (const auto& release : releases) {
            if (folded(name + " " + release.description).find(term) == std::string::npos) continue;
            out << name << "@" << release.version.toString() << "\t"
                << release.source.canonicalSource() << "\t" << release.description << "\n";
        }
    }
}

const Release& Registry::resolve(std::string_view request) const {
    const auto at = request.find('@');
    const auto name = std::string(request.substr(0, at));
    auto it = packages.find(name);
    if (it == packages.end())
        throw PkgError(ErrorCode::RPKG006, "Unknown registry package", {{"name", name}});
    const auto spec = at == request.npos ? std::string_view("*") : request.substr(at + 1);
    if (spec.empty()) throw PkgError(ErrorCode::RPKG006, "Missing registry version");
    const auto exact = tryParseVersion(spec);
    const auto constraint = Constraint::parse(spec, ErrorCode::RPKG006);
    for (const auto& release : it->second) {
        if (release.version.isPrerelease() && !constraint.hasPrerelease()) continue;
        if (exact ? release.version.exactEquals(*exact) : constraint.matches(release.version))
            return release;
    }
    throw PkgError(ErrorCode::RPKG006, "No matching registry version",
                   {{"package", std::string(request)}});
}
} // namespace rook::pkg
