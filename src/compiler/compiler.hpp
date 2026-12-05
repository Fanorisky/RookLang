#pragma once
#include "ast.hpp"
#include "outline.hpp"
#include <map>
#include <set>
#include <unordered_map>

namespace rook {
std::string displayType(const std::string&, bool origin = false);
// "src/lib.rook in github:dev/x" for a module identity or a name that has one.
std::string moduleLabel(std::string_view);
std::string baseName(const std::string&);
std::vector<std::string> typeArguments(const std::string&);
// The payload type of core.Option<T>, or an empty string for any other type.
std::string optionItem(const std::string&);
// The success type of core.Option<T> or core.Result<T, E>, or an empty string.
std::string successItem(const std::string&);
bool pureBuiltin(int64_t op);
bool tuple(const std::string&);
bool reserved(const std::string&);
inline int numericRank(const std::string& type) {
    return type == "Int" ? 1 : type == "Float32" ? 2 : type == "Float" ? 3 : 0;
}
inline bool promotes(const std::string& from, const std::string& to) {
    return numericRank(from) && numericRank(from) < numericRank(to);
}
// Result types that follow from a built-in operator or a comparison's
// required signature, even if one operand still has an unknown type.
template <class Infer> std::string binaryType(const ast::Expr& e, Infer infer) {
    const auto& op = e.token.text;
    if (op == "&&" || op == "||" || op == "==" || op == "!=" || op == "<" || op == "<=" ||
        op == ">" || op == ">=")
        return "Bool";
    auto left = infer(e.children[0]);
    if (op == "??") return optionItem(left);
    auto right = infer(e.children[1]);
    if (left == "String" && right == left && op == "+") return left;
    if (!numericRank(left) || !numericRank(right)) return {};
    return promotes(left, right) ? right : left;
}
void substitute(std::string&, const std::map<std::string, std::string>&);
void substitute(ast::Fn&, const std::map<std::string, std::string>&);
void substitute(ast::Object&, const std::map<std::string, std::string>&);
std::vector<ast::Fn> coroutineMethods(const std::string& item, Loc loc, bool required, bool task = false);
struct CoroutineFrame {
    int cls, factory;
    std::string item;
    std::map<int, int> spills;
    std::vector<int> entries;
    bool task = false;
    // State -> suspended child register and its cancel method.
    std::map<int, std::pair<int, int>> children{};
};
struct Captures {
    std::set<const ast::Stmt*> cells;
    std::map<const ast::Expr*, std::set<std::string>> names;
};
Captures analyzeCaptures(const ast::Fn*, const ast::Expr*);
std::string closureCode(const ast::Object&);

struct Compilation {
    struct PackageImport {
        std::string alias;
        std::string declaredName;
    };
    Program p;
    std::unordered_map<std::string, int> classIds;
    int classId(const std::string& name) const {
        auto it = classIds.find(name);
        return it == classIds.end() ? -1 : it->second;
    }
    std::function<bool()> stop;
    void pause() const {
        if (stop && stop()) throw Stopped{};
    }
    std::vector<ast::Module> modules;
    std::vector<std::string> moduleOwners;
    std::vector<bool> sdkOwned;
    // "$file<owner>$<path>" for each module. It depends only on the owner and
    // the path inside the owner, never on import order or absolute paths.
    std::vector<std::string> moduleIds;
    // Per module: types usable without a qualifier, and names with two meanings.
    std::vector<std::set<std::string>> visible;
    std::vector<std::map<std::string, std::string>> ambiguous;
    // Per module: the names behind each qualifier, for "has no" errors.
    std::vector<std::map<std::string, std::vector<std::string>>> qualifiers;
    // Public source name -> modules that export it, for "unknown name" errors.
    std::map<std::string, std::set<int>> exporters;
    std::map<std::pair<int, size_t>, PackageImport> packageImports;
    // The names that generated code can use, for each module that has a generator.
    std::map<int, std::map<std::string, std::string>> scopes;
    // Code written by a library has a file index of its own until the program is complete.
    struct Origin {
        Loc at;
        int library;
        std::string label, code;
        // The files that the code came from, as written and with their path.
        std::vector<std::pair<std::string, std::string>> sources{};
        // The place that a line starting with "//# " above the given one names.
        std::optional<std::pair<std::string, Loc>> source(Loc at) const;
        std::optional<std::pair<std::string, Loc>> marked(std::string line) const;
        std::string explain(const std::string& message, int line) const;
    };
    std::map<int, Origin> origins;
    std::vector<size_t> sourceHashes;
    // Every module that a module imports, directly or not, and the module itself.
    std::set<int> closure(int module) const;
    bool sameFile(int declared, int used) const;
    int addOrigin(Origin origin);
    std::vector<std::vector<std::string>> generate(int library, const std::vector<std::string>& calls,
                                                   const std::map<std::string, std::string>& names,
                                                   const std::vector<Loc>& at,
                                                   const CompileOptions&) const;
    void derive(const CompileOptions&);
    void generateModules(const CompileOptions&);
    void describeMethod(const ast::Object&, const ast::Fn&,
                        const std::function<void(const SourceSymbol&)>& report) const;
    void removeOrigins();
    std::vector<const ast::Object*> objects;
    std::vector<std::vector<int>> defaults;
    struct Member {
        int owner;
        ast::Access access;
    };
    std::vector<std::vector<Member>> fieldAccess;
    std::vector<int> state, constructors, copies, equals, hashes;
    void structHelpers(int id, int depth = 0);
    int hashHelper(int id);
    std::map<std::string, int> globals, externals;
    std::map<std::string, ast::Expr> constants;
    std::map<std::string, const ast::Macro*> macros;
    size_t expansions = 0;
    std::map<std::string, const ast::Constant*> constDecls;
    std::map<std::string, int> getters;
    std::set<std::string> compileOnly;
    int constDepth = 0;
    void evaluateConstants();
    // Replaces main with calls that examine the text of each file.
    void addContents(const std::vector<AssetUse>&, const std::vector<std::string>& texts);
    // Makes everything but pure computations fail when it is called.
    void isolate();
    int constantGetter(const std::string& name, Loc loc);
    std::unordered_map<std::string, int> strings;
    // Ordinary functions reference the parsed tree. Defaults run in isolation.
    struct Body {
        const ast::Fn* fn = nullptr;
        const ast::Expr* init = nullptr;
        int owner = -1;
        std::optional<Loc> specializedAt{};
        // Default expressions run in helpers but belong to this function.
        int defaultFor = -1;
    };
    std::vector<Body> bodies;
    // Function -> one helper per trailing default value. Each helper takes the
    // receiver and the parameters before its own.
    std::map<int, std::vector<int>> argumentDefaults;
    struct AssetParameter {
        size_t index;
        const std::vector<std::string>* types;
        std::string check{};
    };
    std::map<int, AssetParameter> assetFunctions, assetExternals;
    std::function<void(const AssetUse&)> reportAsset;
    std::function<void(const Warning&)> warn;

    std::function<void(const NameUse&)> name;
    // Generated file -> line -> the place that the line was copied from.
    mutable std::map<int, std::map<int, std::pair<std::string, Loc>>> copiedLines;
    void note(Loc use, Loc declared, NameUse::Kind kind = NameUse::Kind::Named) const;
    // Where a class or what it inherits declares a field or method.
    Loc memberPlace(int cls, const std::string& name) const;
    void noteMembers() const;

    [[noreturn]] void fail(Loc loc, const std::string& message) const;
    // Two types that read alike are followed by the file that declares them.
    std::pair<std::string, std::string> distinct(const std::string&, const std::string&) const;
    struct ImportScope {
        std::string qualifier;
        bool unqualified;
    };
    ImportScope importScope(size_t module, size_t import) const;
    std::map<std::string, const ast::Fn*> genericFns;
    std::map<std::string, const ast::Object*> genericTypes;
    using MethodKey = std::pair<int, std::string>;
    std::map<MethodKey, const ast::Fn*> genericMethods;
    std::map<MethodKey, int> specializations;
    int genericOwner(int id, const std::string& name) const;
    int specializeMethod(int owner, const std::string& name, Loc loc);
    std::deque<ast::Fn> generatedFns;
    std::deque<ast::Object> generatedTypes;
    struct Environment {
        int lexicalOwner;
        std::vector<std::pair<std::string, bool>> bindings;
    };
    std::map<int, Environment> environments;
    bool recordClosures = false;
    std::map<std::string, SourceIdentity::Closure> closures;
    void identify(SourceIdentity& identity) const;
    struct Bound {
        std::string type, required;
        Loc loc;
    };
    std::vector<Bound> bounds;
    int factoryDepth = 0;
    bool linked = false;
    CoroutineFrame makeFrame(int factory);
    int addSpill(int cls, const std::string& type, const std::string& name);
    void templates();
    void checkGenericBodies() const;
    bool generic(const std::string& name) const;
    std::string infer(const std::string& name, const std::vector<std::string>& args, Loc loc,
                      int owner = -1);
    void specialize(const std::string& name, Loc loc, int owner = -1);
    // Verify that JSON can represent a type, and write the body of a marked specialization.
    void checkJson(const std::string& type, bool decode, Loc loc, std::set<std::string>& seen);
    void deriveJson(ast::Fn& fn, const std::string& type, Loc loc);
    void checkType(std::string t, Loc loc);
    int method(int cls, const std::string& name) const;
    int field(int cls, const std::string& name) const;
    int declare(const ast::Fn& f, int owner = -1);
    int registerObject(const ast::Object& obj);
    void contracts(int id, int depth);
    void layout(int i, int depth = 0);
    Outline outlined() const;
    std::shared_ptr<Outline> outline;
    void describe(const std::function<void(const SourceSymbol&)>& report) const;
    void resolveModules();
    void inferParameters();
    void inferFields();
    void link(bool requireMain);
    void lower(int index);
};
// Reports of a program that runs inside the compiler, one for each call of `report`.
struct Reports {
    std::vector<std::vector<std::string>> all;
    std::string failure;
};
inline constexpr auto reportName = "$content";
using Extend = std::function<void(Compilation&)>;
// `extend` replaces main after the names are resolved. The program can only compute.
Program compile(const fs::path& input, const CompileOptions&, const Extend& extend);
Reports runIsolated(const fs::path& input, CompileOptions, const Extend& extend, size_t bytes,
                    const char* refusal);
} // namespace rook
