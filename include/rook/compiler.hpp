#pragma once

#include "rook/program.hpp"
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace rook {
struct Diagnostic : std::runtime_error {
    std::string path, message;
    Loc loc;
    // The annotation or generic use that led to this error, or an empty path.
    std::string from{};
    Loc fromLoc{};
    Diagnostic(std::string path, Loc loc, std::string msg);
};

// Rewrite source in the standard layout. Tokens and comments stay the same.
std::string format(const std::string& path, const std::string& source);

struct DocEntry {
    std::string kind, name, signature, text;
    Loc loc;
    std::vector<DocEntry> members;
};
struct DocModule {
    std::string space, text;
    std::vector<DocEntry> entries;
};
// Collect the public and protected declarations with their '///' comments.
DocModule document(const std::string& path, const std::string& source);

void emitC(const Program& p, std::ostream& out);
// Empties the functions that cannot run. Every function keeps its number.
void strip(Program& p);

struct SourceSymbol {
    enum class Kind { Class, Struct, Interface, Enum, Variant, Field, Constant, Function, Method, Constructor };
    Kind kind;
    std::string name, prefix, signature;
    Loc loc;
    // The function takes the name of a file.
    bool asset = false;
    // Written by a library. The location is the annotation.
    bool generated = false;
};
// A place that names a declaration. The place of the declaration is a use too.
struct NameUse {
    enum class Kind {
        // What the text says. A Typed use at the same place knows better.
        Named,
        Typed,
        // Methods that stand for each other through a class or interface.
        Same,
        // The place of a declaration: a field, method or variant, a name that the system or
        // a library looks for, and a name that data files hold too.
        Member,
        Fixed,
        Data
    };
    Loc loc, declared;
    Kind kind = Kind::Named;
    // Set for a place in a file that @generate read. The line and column are those of that file.
    std::string path{}, declaredPath{};
};
struct TestCase {
    std::string name;
    Loc loc;
    int function;
};
// A file named by a literal or constant argument of a function marked with @asset.
struct AssetUse {
    std::string name;
    // Accepted extensions without the dot. Empty accepts any file.
    std::vector<std::string> types;
    Loc loc;
    // The function that examines the text of the file, or an empty string.
    std::string check{};
};
// A potential mistake in the project's own code. For a key, text excludes the
// quotes. For a discarded value, it names the call or operator at loc.
struct Warning {
    enum class Kind { Key, UnusedTask, UnusedResult };
    Loc loc;
    std::string text, message;
    Kind kind = Kind::Key;
    // The place is in this file and not in one of the program, unless it is empty.
    std::string path = {};
};
// A mistake in the text of a file. The message starts with the path of a JSON value, such as
// $[2].name, if there is one.
struct ContentProblem {
    size_t use;
    std::string message;
};
struct PackageContext {
    fs::path root;
    fs::path entry;
    std::string declaredName;
    std::map<std::string, std::string> imports;
    // Names the package in compiled programs. It must not depend on where the
    // package is stored. The graph key is used when this is empty.
    std::string identity{};
};
// What a program's numbered enum tags and closure classes stand for in source.
// It is never serialized. Compare two versions with reloadConflict().
struct SourceIdentity {
    struct Closure {
        std::string scope, code;
    };
    std::map<std::string, std::vector<std::string>> enums;
    std::map<std::string, Closure> closures;
};
// Code that a library wrote for an annotation such as @derive.
struct Expansion {
    std::string path;
    Loc loc;
    std::string annotation, type, code;
};
struct Outline;
// Thrown when `stop` ends a compilation.
struct Stopped {};
struct CompileOptions {
    // Without sdkRoots, a root that does not hold the entry file counts as one.
    std::vector<fs::path> roots;
    std::map<std::string, fs::path> packages;
    std::function<std::optional<std::string>(const fs::path&)> overlay;
    bool requireMain = true;
    // Optional declaration index in source spelling, before specialization.
    std::function<void(const SourceSymbol&)> symbol;
    // Asked now and then. The compilation ends once it says true.
    std::function<bool()> stop{};
    // The declarations of all modules, for `Scope`. It comes before what functions do is checked.
    std::function<void(std::shared_ptr<const Outline>)> outline{};
    // Ends after the outline. The program stays empty.
    bool outlineOnly = false;
    std::function<void(const TestCase&)> test;
    std::function<void(const NameUse&)> name{};
    // Only the project's own code is reported, not packages or the SDK.
    std::function<void(const AssetUse&)> asset{};
    std::function<void(const Warning&)> warning{};
    std::function<void(const Expansion&)> expansion{};
    // Where @generate finds files. The overlay is asked for their text first.
    fs::path assets{};
    // Explains why a file cannot be used, or returns an empty string.
    std::function<std::string(const AssetUse&)> assetProblem{};
    // Finds the place in a text that a generator's message is about.
    std::function<Loc(const std::string& text, const std::string& message)> locate{};
    std::vector<fs::path> sdkRoots;
    std::map<std::string, PackageContext> packageGraph;
    std::map<std::string, std::string> rootPackages;
    // When building a manifest graph, only the owning package may declare a
    // component's exports. Standalone embedding hosts may supply their own.
    std::optional<std::map<std::string, std::string>> nativeOwners;
    // Filled on success.
    SourceIdentity* identity = nullptr;
};
Program compile(const fs::path& input, const CompileOptions& opts = {});
// Compiles the program again and runs only the functions that examine files, without access
// to the system. Every use must have a check, and `texts` holds the contents of its file.
std::vector<ContentProblem> checkContents(const fs::path& input, CompileOptions,
                                          const std::vector<AssetUse>&,
                                          const std::vector<std::string>& texts);
// The candidate that differs least from a misspelled name, or an empty string.
std::string nearest(const std::string& name, const std::vector<std::string>& candidates);
// Explains why down(), pressed() and released() never see a key of this name, or returns an
// empty string.
std::string keyProblem(const std::string& name);
const std::vector<std::string>& keyNames();
// Explain why live objects of the running program would change meaning under the
// next one, or return an empty string. VM layout checks cover everything else.
std::string reloadConflict(const SourceIdentity& running, const SourceIdentity& next);
} // namespace rook
