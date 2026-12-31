#pragma once
#include "rook/compiler.hpp"
#include <memory>
#include <utility>

namespace rook::ast {
// The place of something that no source names.
inline constexpr Loc nowhere{0, 0, 0};
enum class Kind { Id, Number, String, Symbol, End };
struct Token {
    Kind kind;
    std::string text;
    Loc loc;
};
// The source text of a token or comment. An interpolated string is one span.
struct Span {
    size_t begin, end;
    Loc loc;
};
// What the end of a text lies in.
enum class Inside { Code, String, Comment };
// With `end`, mistakes do not matter and it tells what the text ends in.
std::vector<Token> lex(const std::string& path, int file, const std::string& source,
                       std::vector<Span>* spans = nullptr, Inside* end = nullptr);

inline std::string functionType(const std::string& result, const std::vector<Slot>& params) {
    std::string t = "$Fn<" + result;
    for (auto& param : params)
        t += "," + param.type;
    return t + ">";
}

inline std::string tupleType(const std::vector<std::string>& items) {
    std::string t = "$Tuple<";
    for (size_t i = 0; i < items.size(); ++i)
        t += (i ? "," : "") + items[i];
    return t + ">";
}

enum class E {
    Int,
    Float,
    Float32,
    Bool,
    String,
    Interpolate,
    Name,
    Array,
    Unary,
    Binary,
    Call,
    Member,
    Index,
    Match,
    Lambda,
    Arm,
    Block,
    Await,
    Try,
    Tuple,
    // A destructured value. The token holds the number of elements it must have.
    Unpack
};
inline std::string literalType(E kind) {
    switch (kind) {
    case E::Int:
        return "Int";
    case E::Float:
        return "Float";
    case E::Float32:
        return "Float32";
    case E::Bool:
        return "Bool";
    case E::String:
    case E::Interpolate:
        return "String";
    default:
        return {};
    }
}
struct Stmt;
struct Expr {
    E kind;
    Token token;
    std::vector<Expr> children;
    std::vector<Stmt> body;
    std::vector<Slot> params;
    std::string result;
    // Where the parameters are named.
    std::vector<Loc> places{};
    Expr(E kind, Token token, std::vector<Expr> children);
};
enum class S { Decl, Assign, Eval, Return, Yield, If, StaticIf, While, For, Break, Continue };
struct Stmt {
    S kind;
    Token token;
    std::string name, type;
    std::vector<Expr> exprs;
    std::vector<Stmt> body, other;
    bool mut = false;
    // Where the name is, if there is one.
    Loc place = nowhere;
};
// Define the constructor after Stmt is complete. The AST is mutually recursive.
inline Expr::Expr(E kind, Token token, std::vector<Expr> children)
    : kind(kind), token(std::move(token)), children(std::move(children)) {}
enum class Access { Private, Protected, Public };
// The first String argument names a file with one of these extensions. `check` names a
// function of the same module that examines the text of the file.
struct AssetMark {
    std::vector<std::string> types;
    Token check;
};
// Names the library function that writes declarations from the text of a file.
struct GeneratorMark {
    std::vector<std::string> types;
};
struct Fn {
    Token name;
    std::vector<Slot> generics;
    std::vector<Slot> params;
    // Default values of the trailing parameters.
    std::vector<Expr> defaults;
    std::vector<Loc> places;
    std::string result = "Void";
    std::vector<Stmt> body;
    Access access = Access::Public;
    std::string testName;
    std::string plugin;
    bool coroutine = false, async = false, compileOnly = false;
    bool overrideMethod = false, external = false, required = false;
    std::optional<AssetMark> asset;
    std::optional<GeneratorMark> generator;
    const Expr* fallback(size_t param) const {
        size_t first = params.size() - defaults.size();
        return param < first ? nullptr : &defaults[param - first];
    }
};
struct Field {
    Token name;
    std::string type;
    std::optional<Expr> init;
    Access access = Access::Public;
};
struct Variant {
    Token name;
    std::vector<Slot> params;
    size_t offset = 0;
    std::vector<Loc> places{};
};
enum class Flavor { Class, Struct, Enum, Interface, Trait };
struct Object {
    Flavor flavor = Flavor::Class;
    Access access = Access::Public;
    Token name;
    std::vector<Slot> generics;
    std::string base;
    std::vector<std::string> implements;
    std::vector<Field> fields;
    std::vector<Fn> methods;
    std::optional<Fn> constructor;
    std::vector<Variant> variants;
    // Interfaces whose library writes the methods of this type.
    std::vector<Token> derives;
    // The function that writes the methods for types that derive this interface.
    std::optional<Token> derivable;
};
struct Import {
    Token path;
    std::string alias;
    int module = -1;
    bool reexport = false;
};
struct Macro {
    Token name;
    Access access;
    std::vector<std::string> params;
    Expr body;
    std::vector<Loc> places{};
};
struct Constant {
    Token name;
    Access access;
    std::string type;
    Expr init;
};
// A request for the declarations that a library function writes from a file.
struct Generate {
    Token function;
    std::vector<Expr> arguments;
};
struct Module {
    std::string space;
    std::vector<Generate> generates;
    std::vector<Import> imports;
    std::vector<Constant> constants;
    std::vector<Macro> macros;
    std::vector<Fn> functions;
    std::vector<Object> objects;
    // Names in types and annotations, at their last part, and uses of type parameters.
    std::vector<Token> references;
    std::vector<std::pair<Loc, Loc>> parameters;
};
// How the parser read a symbol whose spelling is ambiguous, by line and column.
enum class Role { None, Angle, Unary, Binary, Postfix, Operator };
using Roles = std::map<std::pair<int, int>, Role>;
Module parse(const std::string& path, int file, const std::string& source, bool includeTests,
             Roles* roles = nullptr);
// The place of a function or type in a file. It ends at the token at `end`.
struct Area {
    Loc start, open, end;
    // The type around it, or the type itself without a function name.
    std::string type, function;
};
// Reads the declarations that make sense and leaves out what functions do. Never fails.
Module sketch(const std::string& path, const std::string& source, std::vector<Area>& areas);
// The expression that starts at a token, if there is a whole one before the limit.
std::optional<Expr> expression(const std::vector<Token>& tokens, size_t from, size_t limit);
// The same for a type, with the token behind it.
std::optional<std::pair<std::string, size_t>> type(const std::vector<Token>& tokens, size_t from,
                                                   size_t limit);
} // namespace rook::ast
