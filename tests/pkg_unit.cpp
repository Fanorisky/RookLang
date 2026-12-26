#include "pkg/Cache.hpp"
#include "pkg/Diagnostics.hpp"
#include "pkg/Hash.hpp"
#include "pkg/Locator.hpp"
#include "pkg/Lockfile.hpp"
#include "pkg/Manager.hpp"
#include "pkg/Manifest.hpp"
#include "pkg/ProjectFiles.hpp"
#include "pkg/Semver.hpp"
#include "rook/compiler.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include "pkg/compat.hpp"
#include "symlink.hpp"
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif
#include <vector>

namespace fs = std::filesystem;
using namespace rook::pkg;

namespace {

void check(bool ok, const std::string& msg) {
    if (!ok) throw std::runtime_error("pkg_unit assertion failed: " + msg);
}

template <class F>
void expectPkgError(F&& fn, ErrorCode expected, const std::string& context) {
    try {
        fn();
    } catch (const PkgError& err) {
        if (err.kind != expected) {
            throw std::runtime_error(context + ": expected " + std::string(toString(expected)) +
                                     ", got " + err.code + " (" + err.what() + ")");
        }
        return;
    } catch (const std::exception& e) {
        throw std::runtime_error(context + ": expected PkgError " +
                                 std::string(toString(expected)) + ", got std::exception: " +
                                 e.what());
    }
    throw std::runtime_error(context + ": expected failure " + std::string(toString(expected)) +
                             " but succeeded");
}

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& prefix) {
        auto base = fs::temp_directory_path();
        for (int i = 0; i < 1000; ++i) {
            auto candidate =
                base / (prefix + "_" + std::to_string(::getpid()) + "_" + std::to_string(i));
            std::error_code ec;
            if (fs::create_directories(candidate, ec)) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("unable to create temporary directory");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void writeFile(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    check(static_cast<bool>(out << content), "write " + p.string());
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

detail::ProjectFileOperations systemProjectFileOperations() {
    return {
        [](const fs::path& source, const fs::path& destination) {
            return ::link(source.string().c_str(), destination.string().c_str());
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
}

void testDiagnostics() {
    PkgError err(ErrorCode::RPKG001, "Not a valid Rook library",
                 {{"repository", "randomuser/python-project"}, {"reason", "missing rook.json"}});
    check(err.kind == ErrorCode::RPKG001, "error kind RPKG001");
    check(err.code == "RPKG001", "error code string");
    check(err.field("repository") == std::optional<std::string_view>("randomuser/python-project"),
          "repository field lookup");
    std::string expected =
        "error[RPKG001]: Not a valid Rook library\n"
        "  repository: randomuser/python-project\n"
        "  reason: missing rook.json";
    check(err.format() == expected, "diagnostic multi-line format: got\n" + err.format());
    check(std::string(err.what()) == expected, "diagnostic what()");
}

void testSemver() {
    // Valid strict SemVer 2.0.0
    auto v = parseVersion("1.2.3-alpha.1+build.45");
    check(v.major == 1 && v.minor == 2 && v.patch == 3, "version core fields");
    check(v.isPrerelease(), "isPrerelease");
    check(v.toCoreString() == "1.2.3", "toCoreString");
    check(v.toString() == "1.2.3-alpha.1+build.45", "toString roundtrip");

    // Tag helper strips leading 'v', strict parser rejects leading 'v'
    check(!tryParseVersion("v1.2.3").has_value(), "strict rejects leading v");
    auto tv = parseTagVersion("v1.2.3");
    check(tv.major == 1 && tv.minor == 2 && tv.patch == 3, "tag parser accepts v1.2.3");
    check(parseTagVersion("1.2.3") == tv, "tag parser accepts 1.2.3");

    // Reject invalid SemVer forms
    for (std::string_view bad :
         {"", "1", "1.2", "01.2.3", "1.02.3", "1.2.03", "1.2.3-", "1.2.3+", "1.2.3-01",
          "1.2.3..4", "-1.0.0", "1.2.3-alpha..1"}) {
        check(!tryParseVersion(bad).has_value(), "must reject bad semver: " + std::string(bad));
    }
    expectPkgError([] { parseVersion("01.0.0"); }, ErrorCode::RPKG002, "leading zero major");

    // SemVer 2.0.0 precedence specification chain:
    // 1.0.0-alpha < 1.0.0-alpha.1 < 1.0.0-alpha.beta < 1.0.0-beta < 1.0.0-beta.2
    // < 1.0.0-beta.11 < 1.0.0-rc.1 < 1.0.0
    std::vector<Version> ordered = {
        parseVersion("0.9.9"),          parseVersion("1.0.0-alpha"),
        parseVersion("1.0.0-alpha.1"),  parseVersion("1.0.0-alpha.beta"),
        parseVersion("1.0.0-beta"),     parseVersion("1.0.0-beta.2"),
        parseVersion("1.0.0-beta.11"),  parseVersion("1.0.0-rc.1"),
        parseVersion("1.0.0"),          parseVersion("1.0.1"),
        parseVersion("1.1.0"),          parseVersion("2.0.0"),
    };
    for (std::size_t i = 0; i + 1 < ordered.size(); ++i) {
        check(ordered[i] < ordered[i + 1],
              ordered[i].toString() + " < " + ordered[i + 1].toString());
        check(ordered[i + 1] > ordered[i],
              ordered[i + 1].toString() + " > " + ordered[i].toString());
    }
    // Build metadata ignored in SemVer precedence
    auto b1 = parseVersion("1.0.0+20130313144700");
    auto b2 = parseVersion("1.0.0+exp.sha.5114f85");
    check(b1 == b2, "build metadata ignored in precedence");
    check(!b1.exactEquals(b2), "exactEquals distinguishes build metadata");

    // Caret constraints (^1.2.3, ^0.2.3, ^0.0.3)
    auto c1 = Constraint::parse("^1.2.3");
    check(c1.matches(parseVersion("1.2.3")), "^1.2.3 matches 1.2.3");
    check(c1.matches(parseVersion("1.9.0")), "^1.2.3 matches 1.9.0");
    check(!c1.matches(parseVersion("1.2.2")), "^1.2.3 rejects 1.2.2");
    check(!c1.matches(parseVersion("2.0.0")), "^1.2.3 rejects 2.0.0");
    check(!c1.matches(parseVersion("1.3.0-alpha.1")), "^1.2.3 rejects prerelease");

    auto c02 = Constraint::parse("^0.2.3");
    check(c02.matches(parseVersion("0.2.3")), "^0.2.3 matches 0.2.3");
    check(c02.matches(parseVersion("0.2.9")), "^0.2.3 matches 0.2.9");
    check(!c02.matches(parseVersion("0.3.0")), "^0.2.3 rejects 0.3.0");

    auto c003 = Constraint::parse("^0.0.3");
    check(c003.matches(parseVersion("0.0.3")), "^0.0.3 matches 0.0.3");
    check(!c003.matches(parseVersion("0.0.4")), "^0.0.3 rejects 0.0.4");

    // Tilde constraints (~1.2.3, ~1.2)
    auto t1 = Constraint::parse("~1.2.3");
    check(t1.matches(parseVersion("1.2.3")), "~1.2.3 matches 1.2.3");
    check(t1.matches(parseVersion("1.2.9")), "~1.2.3 matches 1.2.9");
    check(!t1.matches(parseVersion("1.3.0")), "~1.2.3 rejects 1.3.0");

    auto t2 = Constraint::parse("~1.2");
    check(t2.matches(parseVersion("1.2.0")), "~1.2 matches 1.2.0");
    check(t2.matches(parseVersion("1.2.8")), "~1.2 matches 1.2.8");
    check(!t2.matches(parseVersion("1.3.0")), "~1.2 rejects 1.3.0");

    // Comparators, intersections, and wildcard
    auto range = Constraint::parse(">=1.1.0 <2.0.0");
    check(!range.matches(parseVersion("1.0.9")), "range rejects 1.0.9");
    check(range.matches(parseVersion("1.1.0")), "range matches 1.1.0");
    check(range.matches(parseVersion("1.9.9")), "range matches 1.9.9");
    check(!range.matches(parseVersion("2.0.0")), "range rejects 2.0.0");

    auto commaRange = Constraint::parse(">=1.0.0, <=1.2.0");
    check(commaRange.matches(parseVersion("1.2.0")), "comma range matches 1.2.0");
    check(!commaRange.matches(parseVersion("1.2.1")), "comma range rejects 1.2.1");

    auto star = Constraint::parse("*");
    check(star.matches(parseVersion("0.0.1")), "* matches 0.0.1");
    check(star.matches(parseVersion("99.0.0")), "* matches 99.0.0");

    // Highest version selection & multi-constraint intersection
    std::vector<Version> pool = {
        parseVersion("1.0.0"),
        parseVersion("1.2.0"),
        parseVersion("1.1.5"),
        parseVersion("1.3.0-rc.1"),
        parseVersion("2.0.0"),
    };
    auto bestCaret = Constraint::parse("^1.0.0").selectHighest(pool);
    check(bestCaret.has_value() && bestCaret->toString() == "1.2.0",
          "selectHighest picks 1.2.0 over prerelease 1.3.0-rc.1 and 2.0.0");

    auto bestStable = selectHighestStable(pool);
    check(bestStable.has_value() && bestStable->toString() == "2.0.0",
          "selectHighestStable picks 2.0.0");

    std::vector<Constraint> compatible = {Constraint::parse("^1.0.0"),
                                          Constraint::parse("^1.1.0")};
    auto resolved = selectHighestMatching(compatible, pool);
    check(resolved.has_value() && resolved->toString() == "1.2.0",
          "selectHighestMatching resolves ^1.0.0 and ^1.1.0 to 1.2.0");

    std::vector<Constraint> conflicting = {Constraint::parse("^1.0.0"),
                                           Constraint::parse("^2.0.0")};
    check(!selectHighestMatching(conflicting, pool).has_value(),
          "conflicting constraints yield nullopt");
}

void testLocator() {
    // Canonicalization across all supported GitHub locator spellings
    const std::string expectedId = "github:fanorisky/rook-noise";
    for (std::string_view spelling : {
             "Fanorisky/rook-noise",
             "fanorisky/ROOK-NOISE",
             "github:Fanorisky/rook-noise",
             "github.com/Fanorisky/rook-noise",
             "github.com/Fanorisky/rook-noise.git",
             "https://github.com/Fanorisky/rook-noise",
             "https://github.com/Fanorisky/rook-noise.git",
         }) {
        auto loc = Locator::parseGitLocator(spelling);
        check(loc.isGit(), "isGit for " + std::string(spelling));
        check(loc.canonicalId() == expectedId,
              "canonicalId for " + std::string(spelling) + " got " + loc.canonicalId());
        check(loc.revision.kind == RevisionKind::DefaultLatestRelease,
              "default revision kind for " + std::string(spelling));
    }

    // Exact tag vs SemVer constraint vs 40-hex commit SHA
    auto tagLoc = Locator::parseGitLocator("Fanorisky/rook-noise@v1.0.0");
    check(tagLoc.revision.kind == RevisionKind::ExactTag, "@v1.0.0 is ExactTag");
    check(tagLoc.revision.tag == "v1.0.0", "ExactTag tag == v1.0.0");
    check(tagLoc.formatManifestSpec() == "github:Fanorisky/rook-noise@v1.0.0",
          "formatManifestSpec for ExactTag");

    auto caretLoc = Locator::parseGitLocator("github:Fanorisky/rook-noise@^1.0.0");
    check(caretLoc.revision.kind == RevisionKind::SemverConstraint, "@^1.0.0 is SemverConstraint");
    check(caretLoc.revision.constraint.has_value() &&
              caretLoc.revision.constraint->matches(parseVersion("1.4.2")),
          "SemverConstraint matches 1.4.2");
    check(caretLoc.formatManifestSpec() == "github:Fanorisky/rook-noise@^1.0.0",
          "formatManifestSpec for SemverConstraint");

    const std::string sha = "0123456789abcdef0123456789abcdef01234567";
    auto named = Locator::parseGitLocator("github:Fanorisky/RookLang#sync@" + sha);
    check(named.canonicalId() == "github:fanorisky/rooklang#sync" &&
              named.repoSlug() == "Fanorisky/RookLang" &&
              named.formatManifestSpec() == "github:Fanorisky/RookLang#sync@" + sha,
          "package of a repository");
    for (std::string bad : {"dev/lib#@" + sha, "dev/lib#a-b@" + sha, "dev/lib#a#b@" + sha,
                            "dev/lib#a/b@" + sha, std::string("dev/lib#sync"), std::string("dev/lib#sync@^1.0.0"),
                            std::string("dev/lib#sync@v1.0.0")})
        expectPkgError([&] { Locator::parseGitLocator(bad); }, ErrorCode::RPKG006, bad);
    auto shaLoc = Locator::parseGitLocator("https://github.com/Fanorisky/rook-noise.git@" + sha);
    check(shaLoc.revision.kind == RevisionKind::CommitSha, "40-hex is CommitSha");
    check(shaLoc.revision.commitSha == sha, "commitSha preserved");

    // Local paths
    for (std::string_view lp : {"./util", "../util", "/tmp/some_local_pkg"}) {
        auto loc = Locator::parse(lp);
        check(loc.isLocal(), "isLocal for " + std::string(lp));
        check(loc.canonicalId().empty(), "local canonicalId is empty");
    }
    TempDir td("rook_loc_local");
    fs::create_directories(td.path / "existing_dir");
    check(Locator::parseCliArg("existing_dir", td.path).isLocal(),
          "existing plain directory resolves as LocalPath");

    // Library name derivation
    check(deriveLibraryName("rook-noise") == "noise", "rook-noise -> noise");
    check(deriveLibraryName("rook_math") == "math", "rook_math -> math");
    check(deriveLibraryName("hello") == "hello", "hello -> hello");

    // Security rejections: leading '-', '..', bad schemes, SSH/git/ext/http, bad refs
    for (std::string_view malicious : {
             "-option/repo",
             "owner/-repo",
             "../evil/repo",
             "owner/..",
             "owner/repo@--upload-pack=evil",
             "owner/repo@-flag",
             "owner/repo@refs..bad",
             "owner/repo@bad@{ref}",
             "http://github.com/owner/repo",
             "ssh://git@github.com/owner/repo.git",
             "git@github.com:owner/repo.git",
             "git://github.com/owner/repo.git",
             "ext::sh -c evil",
             "https://gitlab.com/owner/repo",
             "owner/repo/extra",
         }) {
        expectPkgError([&] { Locator::parseGitLocator(malicious); }, ErrorCode::RPKG006,
                       "security reject locator: " + std::string(malicious));
    }
}

void testSha256AndDirectoryTreeHash() {
    // RFC 6234 / FIPS 180-4 known SHA-256 test vectors
    check(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "SHA-256 empty string");
    check(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 'abc'");
    check(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "SHA-256 448-bit vector");

    // Multi-chunk streaming SHA-256 (1,000,000 'a' bytes)
    Sha256 stream;
    std::string chunk(1000, 'a');
    for (int i = 0; i < 1000; ++i) stream.update(chunk);
    check(stream.finalizeHex() ==
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "SHA-256 1M 'a' streaming vector");

    // Deterministic directory tree hashing independent of creation order
    TempDir d1("rook_hash_a");
    TempDir d2("rook_hash_b");
    writeFile(d1.path / "src/lib.rook", "namespace demo\nfn v() -> Int { return 1 }\n");
    writeFile(d1.path / "rook.json", "{\"name\":\"demo\",\"entry\":\"src/lib.rook\"}\n");
    writeFile(d1.path / "src/sub/helper.rook", "fn h() -> Int { return 2 }\n");

    // Create in reverse order in d2
    writeFile(d2.path / "src/sub/helper.rook", "fn h() -> Int { return 2 }\n");
    writeFile(d2.path / "rook.json", "{\"name\":\"demo\",\"entry\":\"src/lib.rook\"}\n");
    writeFile(d2.path / "src/lib.rook", "namespace demo\nfn v() -> Int { return 1 }\n");

    auto h1 = hashDirectoryTree(d1.path);
    auto h2 = hashDirectoryTree(d2.path);
    check(isValidIntegrityHash(h1), "valid integrity hash format: " + h1);
    check(h1 == h2, "deterministic directory tree hash across creation orders");

    // Single-byte content mutation changes tree hash
    writeFile(d2.path / "src/sub/helper.rook", "fn h() -> Int { return 3 }\n");
    auto h3 = hashDirectoryTree(d2.path);
    check(h1 != h3, "content mutation changes directory tree hash");

    // Symlink inside package tree MUST be rejected with RPKG003!
    createSymlink("../outside.rook", d1.path / "src/bad_link.rook");
    expectPkgError([&] { hashDirectoryTree(d1.path); }, ErrorCode::RPKG003,
                   "hashDirectoryTree must reject symlinks with RPKG003");
}

void testManifestParsingValidationAndSerialization() {
    // Valid GitLibrary manifest
    const std::string validLibJson = R"({
  "name": "noise",
  "version": "1.2.3",
  "type": "library",
  "entry": "src/lib.rook",
  "rook": "^1.0.0",
  "dependencies": {
    "math": "github:Fanorisky/rook-math@^1.0.0",
    "util": "../util"
  }
})";
    auto m = Manifest::parseJson(validLibJson, ManifestRole::GitLibrary);
    check(m.name == "noise", "manifest name");
    check(m.entry == "src/lib.rook", "manifest entry");
    check(m.version.has_value() && m.version->toString() == "1.2.3", "manifest version");
    check(m.type == std::optional<std::string>("library"), "manifest type");
    check(m.hasGitDependencies(), "hasGitDependencies true");
    check(m.dependencies.size() == 2, "manifest dependency count");
    check(m.dependencies.at("math").locator.canonicalId() == "github:fanorisky/rook-math",
          "git dependency canonicalId");
    check(m.dependencies.at("util").locator.isLocal(), "local dependency isLocal");

    // Toolchain compatibility check
    m.checkToolchainCompatibility("1.0.0");
    m.checkToolchainCompatibility("1.5.2");
    expectPkgError([&] { m.checkToolchainCompatibility("2.0.0"); }, ErrorCode::RPKG004,
                   "toolchain version 2.0.0 must violate ^1.0.0");

    // Deterministic serialization round-trip
    auto serialized1 = m.toJsonString();
    check(!serialized1.empty() && serialized1.back() == '\n', "manifest JSON ends with newline");
    auto reparsed = Manifest::parseJson(serialized1, ManifestRole::GitLibrary);
    auto serialized2 = reparsed.toJsonString();
    check(serialized1 == serialized2, "manifest deterministic serialization stability");

    const auto targeted = Manifest::parseJson(
        R"({"name":"a","entry":"src/main.rook","platforms":{"android":{"id":"org.a"}}})");
    check(targeted.platforms.at("android") == R"({"id":"org.a"})", "platform settings");
    check(Manifest::parseJson(targeted.toJsonString()).platforms == targeted.platforms,
          "platform settings round trip");
    auto packed = Manifest::parseJson(R"({"name":"a","entry":"src/main.rook","assets":{"ogg":true}})");
    check(packed.assets == R"({"ogg":true})" &&
              Manifest::parseJson(packed.toJsonString()).assets == packed.assets,
          "asset settings");
    expectPkgError([] { Manifest::parseJson(R"({"name":"a","entry":"a.rook","assets":true})"); },
                   ErrorCode::RPKG002, "assets must be an object");
    expectPkgError([] { Manifest::parseJson(R"({"name":"a","entry":"a.rook","platforms":[]})"); },
                   ErrorCode::RPKG002, "platforms must be an object");
    expectPkgError(
        [] { Manifest::parseJson(R"({"name":"a","entry":"a.rook","platforms":{"android":1}})"); },
        ErrorCode::RPKG002, "platform settings must be an object");

    // Dependency edits keep every other field, its order and its spelling
    const std::string metadataJson = R"({
  "license": "MIT",
  "name": "noise",
  "description": "Bunyi — <noise>",
  "authors": [
    "Ana",
    "Budi"
  ],
  "dependencies": {
    "util": "../util"
  },
  "repository": "https://example.com/noise",
  "homepage": "https://example.com",
  "version": "1.2.3",
  "type": "library",
  "rook": "^2.0.0",
  "entry": "src/lib.rook"
}
)";
    const auto& plain = metadataJson;
    check(editDependency(plain, "absent", std::nullopt) == plain, "unrelated content is unchanged");
    auto withMath = editDependency(plain, "math", "github:Fanorisky/rook-math@^1.0.0");
    auto edited = Manifest::parseJson(withMath, ManifestRole::RootProject);
    check(edited.dependencies.size() == 2 && edited.dependencies.contains("math"),
          "added dependency is parsed");
    check(withMath.find("\"license\"") < withMath.find("\"name\"") &&
              withMath.find("\"util\"") < withMath.find("\"math\""),
          "dependency edit keeps key order");
    check(editDependency(withMath, "math", std::nullopt) == plain,
          "add then remove restores the manifest");
    check(editDependency(R"({"name": "a"})", "b", "../b") ==
              "{\n  \"name\": \"a\",\n  \"dependencies\": {\n    \"b\": \"../b\"\n  }\n}\n",
          "missing dependencies object is created");

    // Legacy local dependency without "type" or "version" is allowed for LocalDependency / RootProject
    const std::string legacyJson = R"({"name": "legacy_util", "entry": "src/lib.rook"})";
    auto legacyLocal = Manifest::parseJson(legacyJson, ManifestRole::LocalDependency);
    check(legacyLocal.name == "legacy_util" && !legacyLocal.hasGitDependencies(),
          "legacy local manifest allowed");
    // Same JSON MUST be rejected for GitLibrary (missing type="library" & version)
    expectPkgError([&] { Manifest::parseJson(legacyJson, ManifestRole::GitLibrary); },
                   ErrorCode::RPKG002, "GitLibrary requires explicit type and version");

    // Invalid manifest cases -> RPKG002
    for (std::string_view badJson : {
             std::string_view("{ broken json "),
             std::string_view("[]"),
             std::string_view(R"({"name": "123bad", "version": "1.0.0", "type": "library", "entry": "src/lib.rook"})"),
             std::string_view(R"({"name": "match", "version": "1.0.0", "type": "library", "entry": "src/lib.rook"})"),
             std::string_view(R"({"name": "app", "version": "1.0.0", "type": "application", "entry": "src/main.rook"})"),
             std::string_view(R"({"name": "badver", "version": "not-semver", "type": "library", "entry": "src/lib.rook"})"),
             std::string_view(R"({"name": "dup", "version": "1.0.0", "type": "library", "entry": "src/lib.rook", "dependencies": {"a": "github:Owner/Repo@^1.0.0", "b": "https://github.com/owner/repo.git@v1.0.0"}})"),
         }) {
        expectPkgError([&] { Manifest::parseJson(badJson, ManifestRole::GitLibrary); },
                       ErrorCode::RPKG002, "reject bad GitLibrary manifest: " + std::string(badJson));
    }

    // LocalDependency explicitly marked "type": "application" must be rejected (RPKG002)
    expectPkgError(
        [] {
            Manifest::parseJson(
                R"({"name": "some_app", "type": "application", "entry": "src/main.rook"})",
                ManifestRole::LocalDependency);
        },
        ErrorCode::RPKG002, "LocalDependency rejects application type");

    // Missing rook.json on disk -> RPKG001; escaped/missing entry on disk -> RPKG003
    TempDir pkgDir("rook_manifest_disk");
    expectPkgError([&] { Manifest::loadFromDir(pkgDir.path, ManifestRole::GitLibrary); },
                   ErrorCode::RPKG001, "missing rook.json throws RPKG001");

    writeFile(pkgDir.path / "rook.json",
              R"({"name":"escaped","version":"1.0.0","type":"library","entry":"../outside.rook"})");
    writeFile(pkgDir.path.parent_path() / "outside.rook", "fn x() -> Int { return 1 }\n");
    expectPkgError([&] { Manifest::loadFromDir(pkgDir.path, ManifestRole::GitLibrary); },
                   ErrorCode::RPKG003, "escaped entry throws RPKG003");
    std::error_code ec;
    fs::remove(pkgDir.path.parent_path() / "outside.rook", ec);

    writeFile(pkgDir.path / "rook.json",
              R"({"name":"missing_entry","version":"1.0.0","type":"library","entry":"src/missing.rook"})");
    expectPkgError([&] { Manifest::loadFromDir(pkgDir.path, ManifestRole::GitLibrary); },
                   ErrorCode::RPKG003, "missing entry throws RPKG003");

    // Symlink entry escaping package root -> RPKG003
    TempDir outsideDir("rook_outside_target");
    writeFile(outsideDir.path / "secret.rook", "fn s() -> Int { return 9 }\n");
    fs::create_directories(pkgDir.path / "src");
    createSymlink(outsideDir.path / "secret.rook", pkgDir.path / "src/lib.rook");
    writeFile(pkgDir.path / "rook.json",
              R"({"name":"symlink_entry","version":"1.0.0","type":"library","entry":"src/lib.rook"})");
    expectPkgError([&] { Manifest::loadFromDir(pkgDir.path, ManifestRole::GitLibrary); },
                   ErrorCode::RPKG003, "symlink entry escaping package root throws RPKG003");
}

void testLockfileParsingValidationAndSerialization() {
    Lockfile lf;
    lf.lockfileVersion = kLockfileVersion;
    lf.root["physics"] = LockedRootDep{
        .id = "github:dev/physics",
        .spec = "github:dev/physics@^2.0.0",
    };
    lf.packages["github:dev/math"] = LockedPackage{
        .id = "github:dev/math",
        .source = "github:dev/math",
        .version = "1.2.0",
        .rev = "^1.1.0",
        .commit = "0123456789abcdef0123456789abcdef01234567",
        .integrity = "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        .dependencies = {},
    };
    lf.packages["github:dev/physics"] = LockedPackage{
        .id = "github:dev/physics",
        .source = "github:dev/physics",
        .version = "2.0.0",
        .rev = "^2.0.0",
        .commit = "89abcdef0123456789abcdef0123456789abcdef",
        .integrity = "sha256:248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
        .dependencies = {{"math", "github:dev/math"}},
    };

    // Deterministic JSON serialization and lossless round-trip
    auto json1 = lf.toJsonString();
    check(!json1.empty() && json1.back() == '\n', "lockfile ends with newline");
    auto parsed = Lockfile::parseJson(json1);
    check(parsed.lockfileVersion == kLockfileVersion, "lockfile version preserved");
    check(parsed.root == lf.root, "lockfile root deps preserved");
    check(parsed.packages == lf.packages, "lockfile packages preserved");
    check(parsed.toJsonString() == json1, "lockfile deterministic serialization stability");

    // satisfiesRevision check (mutable tag protection helper)
    const auto* mathPkg = parsed.findPackage("github:dev/math");
    check(mathPkg != nullptr, "findPackage github:dev/math");
    auto caret1 = Locator::parseGitLocator("github:dev/math@^1.0.0");
    auto caret2 = Locator::parseGitLocator("github:dev/math@^2.0.0");
    auto shaMatch =
        Locator::parseGitLocator("github:dev/math@0123456789abcdef0123456789abcdef01234567");
    check(Lockfile::satisfiesRevision(*mathPkg, caret1.revision),
          "locked 1.2.0 satisfies ^1.0.0");
    check(!Lockfile::satisfiesRevision(*mathPkg, caret2.revision),
          "locked 1.2.0 does not satisfy ^2.0.0");
    check(Lockfile::satisfiesRevision(*mathPkg, shaMatch.revision),
          "locked commit satisfies exact SHA40");

    // Reject malformed / tampered lockfiles with RPKG009
    for (std::string_view badLock : {
             std::string_view("{ broken "),
             std::string_view(R"({"lockfileVersion": 99, "root": {}, "packages": []})"),
             std::string_view(R"({"lockfileVersion": 1, "root": "bad", "packages": []})"),
         }) {
        expectPkgError([&] { Lockfile::parseJson(badLock); }, ErrorCode::RPKG009,
                       "reject malformed lockfile: " + std::string(badLock));
    }

    // Atomic file staging helper
    TempDir projDir("rook_atomic_commit");
    atomicCommitProjectFiles(projDir.path, {{"rook.json", "{\"name\":\"a\",\"entry\":\"main.rook\"}\n"},
                                            {"rook.lock", json1}});
    check(fs::is_regular_file(projDir.path / "rook.json"), "atomicCommit wrote rook.json");
    check(Lockfile::tryLoadFromDir(projDir.path).has_value(), "tryLoadFromDir loaded rook.lock");
}

void testProjectFileCommitRollback() {
    {
        TempDir project("rook_atomic_replace_rollback");
        const std::string oldManifest = "old manifest\n";
        const std::string oldLock = "old lock\n";
        writeFile(project.path / "rook.json", oldManifest);
        writeFile(project.path / "rook.lock", oldLock);

        auto operations = systemProjectFileOperations();
        auto systemRename = operations.rename;
        int renameCount = 0;
        operations.rename = [&](const fs::path& source, const fs::path& destination) {
            if (++renameCount == 2) {
                errno = EIO;
                return -1;
            }
            return systemRename(source, destination);
        };

        expectPkgError(
            [&] {
                detail::commitProjectFiles(
                    project.path, {{"rook.json", "new manifest\n"}, {"rook.lock", "new lock\n"}},
                    {}, operations);
            },
            ErrorCode::RPKG012, "restore replaced project files after a commit failure");
        check(readFile(project.path / "rook.json") == oldManifest,
              "rollback restores the original manifest");
        check(readFile(project.path / "rook.lock") == oldLock,
              "rollback preserves the lockfile whose replacement failed");
    }

    {
        TempDir project("rook_atomic_new_rollback");
        auto operations = systemProjectFileOperations();
        auto systemRename = operations.rename;
        int renameCount = 0;
        operations.rename = [&](const fs::path& source, const fs::path& destination) {
            if (++renameCount == 2) {
                errno = EIO;
                return -1;
            }
            return systemRename(source, destination);
        };

        expectPkgError(
            [&] {
                detail::commitProjectFiles(
                    project.path, {{"rook.json", "new manifest\n"}, {"rook.lock", "new lock\n"}},
                    {}, operations);
            },
            ErrorCode::RPKG012, "remove newly created files after a commit failure");
        check(!fs::exists(project.path / "rook.json"), "rollback removes a new manifest");
        check(!fs::exists(project.path / "rook.lock"), "failed new lockfile is absent");
    }

    {
        TempDir project("rook_atomic_remove_rollback");
        const std::string oldManifest = "old manifest\n";
        const std::string oldFirst = "old first file\n";
        const std::string oldSecond = "old second file\n";
        writeFile(project.path / "rook.json", oldManifest);
        writeFile(project.path / "obsolete-first", oldFirst);
        writeFile(project.path / "obsolete-second", oldSecond);

        auto operations = systemProjectFileOperations();
        auto systemUnlink = operations.unlink;
        int unlinkCount = 0;
        operations.unlink = [&](const fs::path& path) {
            if (++unlinkCount == 2) {
                errno = EIO;
                return -1;
            }
            return systemUnlink(path);
        };

        expectPkgError(
            [&] {
                detail::commitProjectFiles(project.path, {{"rook.json", "new manifest\n"}},
                                           {"obsolete-first", "obsolete-second"}, operations);
            },
            ErrorCode::RPKG012, "restore removed files after a later removal fails");
        check(readFile(project.path / "rook.json") == oldManifest,
              "rollback restores the replaced manifest after removal failure");
        check(readFile(project.path / "obsolete-first") == oldFirst,
              "rollback restores the first removed file");
        check(readFile(project.path / "obsolete-second") == oldSecond,
              "rollback leaves the failed removal intact");
    }

    {
        TempDir project("rook_atomic_rollback_failure");
        const std::string oldManifest = "old manifest\n";
        writeFile(project.path / "rook.json", oldManifest);
        writeFile(project.path / "rook.lock", "old lock\n");

        auto operations = systemProjectFileOperations();
        auto systemRename = operations.rename;
        int renameCount = 0;
        operations.rename = [&](const fs::path& source, const fs::path& destination) {
            ++renameCount;
            if (renameCount == 2 || renameCount == 3) {
                errno = EIO;
                return -1;
            }
            return systemRename(source, destination);
        };

        std::string diagnostic;
        try {
            detail::commitProjectFiles(
                project.path, {{"rook.json", "new manifest\n"}, {"rook.lock", "new lock\n"}},
                {}, operations);
        } catch (const PkgError& error) {
            check(error.kind == ErrorCode::RPKG012, "rollback failure uses package I/O error code");
            diagnostic = error.what();
        }
        check(diagnostic.find("rollback was incomplete") != std::string::npos,
              "rollback failure is included in the diagnostic");

        fs::path retainedBackup;
        for (const auto& entry : fs::directory_iterator(project.path)) {
            const auto name = entry.path().filename().string();
            if (name.starts_with("rook.json.tmp.") && name.ends_with(".backup")) {
                retainedBackup = entry.path();
                break;
            }
        }
        check(!retainedBackup.empty(), "failed rollback preserves the original file backup");
        check(readFile(retainedBackup) == oldManifest, "retained backup contains original contents");
        check(diagnostic.find(retainedBackup.string()) != std::string::npos,
              "diagnostic identifies the retained recovery backup");
    }
}

} // namespace

int main() {
    testDiagnostics();
    testSemver();
    testLocator();
    testSha256AndDirectoryTreeHash();
    testManifestParsingValidationAndSerialization();
    testLockfileParsingValidationAndSerialization();
    testProjectFileCommitRollback();
    std::cout << "pkg_unit: all unit tests passed\n";
    return 0;
}
