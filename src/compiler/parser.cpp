#include "ast.hpp"
#include "rook/plugin_contract.hpp"
#include <algorithm>
#include <set>
#include <string_view>

namespace rook::ast {
namespace {
using namespace std::string_literals;
class Parser {
    const std::string& path;
    std::vector<Token> ts;
    std::vector<Constant> constants;
    size_t at = 0;
    int depth = 0;
    struct Nest {
        Parser& p;
        explicit Nest(Parser& p) : p(p) {
            if (++p.depth > 128) p.error("nesting too deep");
        }
        ~Nest() { --p.depth; }
    };
    const Token& cur() const { return ts[at]; }
    bool is(std::string_view s) const { return cur().kind != Kind::String && cur().text == s; }
    bool eat(std::string_view s) {
        if (!is(s)) return false;
        ++at;
        return true;
    }
    [[noreturn]] void error(const std::string& msg) const {
        throw Diagnostic(path, cur().loc, msg);
    }
    void want(std::string_view s) {
        if (!eat(s)) error("expected '"s + std::string(s) + "', got '" + cur().text + "'");
    }
    Token id() {
        constexpr std::string_view keywords[] = {
            "fn",      "class", "extends", "override", "let",      "var",    "while",
            "if",      "else",  "return",  "break",    "continue", "for",    "in",
            "true",    "false", "import",  "extern",   "this",     "public", "protected",
            "private", "match", "yield",   "comptime", "super", "async", "await"};
        if (cur().kind != Kind::Id || std::ranges::find(keywords, cur().text) != std::end(keywords))
            error("expected identifier, got '" + cur().text + "'");
        return ts[at++];
    }
    std::string pathName() {
        std::string name = id().text;
        while (eat("."))
            name += "." + id().text;
        return name;
    }
    void closeAngles() {
        if (is(">=")) {
            ts[at].text = "=";
            ++ts[at].loc.column;
        } else
            want(">");
    }
    std::vector<Slot> typeParams() {
        std::vector<Slot> params;
        if (!eat("<")) return params;
        do {
            auto token = id();
            for (auto& p : params)
                if (p.name == token.text) error("duplicate type parameter");
            params.push_back({eat(":") ? type() : "", token.text});
        } while (eat(","));
        closeAngles();
        return params;
    }
    std::string typeArgs() {
        want("<");
        std::string suffix = "<";
        do {
            if (suffix.size() > 1) suffix += ",";
            suffix += type();
        } while (eat(","));
        closeAngles();
        return suffix + ">";
    }
    // Treat '<' as a comparison unless a complete argument list precedes
    // a call, a qualified variant or an explicit function reference.
    bool explicitArgs() const {
        if (!is("<")) return false;
        int nesting = 0;
        for (size_t j = at; j + 1 < ts.size(); ++j) {
            auto& t = ts[j];
            if (t.kind == Kind::Id) continue;
            if (t.kind != Kind::Symbol) return false;
            if (t.text == "<")
                ++nesting;
            else if (t.text == ">") {
                if (--nesting == 0) {
                    auto& next = ts[j + 1];
                    return next.text == "(" || next.text == "." || next.text == ")" ||
                           next.text == "]" || next.text == "," || next.text == ";" ||
                           next.text == "}" || next.loc.line != t.loc.line;
                }
            } else if (t.text != "[" && t.text != "]" && t.text != "," && t.text != "." &&
                       t.text != "(" && t.text != ")" && t.text != "->")
                return false;
        }
        return false;
    }
    std::string type() {
        Nest n(*this);
        if (eat("[")) {
            auto t = type();
            want("]");
            return "[" + t + "]";
        }
        if (eat("fn")) {
            want("(");
            std::vector<Slot> params;
            if (!is(")")) do {
                    params.push_back({type(), ""});
                } while (eat(",") && !is(")"));
            want(")");
            return functionType(eat("->") ? type() : "Void", params);
        }
        auto name = pathName();
        if (is("<")) name += typeArgs();
        return name;
    }
    void end() {
        if (!eat(";") && !is("}") && cur().kind != Kind::End &&
            cur().loc.line == ts[at - 1].loc.line)
            error("expected ';' or newline");
    }
    // Adjacent '>' tokens form a shift here. Type arguments consume them singly.
    Token symbol() const {
        Token t = cur();
        if (!is(">")) return t;
        auto& next = ts[at + 1];
        if (next.kind == Kind::Symbol && (next.text == ">" || next.text == ">=") &&
            next.loc.line == t.loc.line && next.loc.column == t.loc.column + 1)
            t.text += next.text;
        return t;
    }
    void skipSymbol() { at += symbol().text.starts_with(">>") ? 2 : 1; }
    static constexpr int fallbackLevel = 5, unaryLevel = 12;
    int prec() const {
        if (cur().kind != Kind::Symbol) return 0;
        constexpr std::pair<std::string_view, int> levels[] = {
            {"||", 1}, {"&&", 2}, {"==", 3}, {"!=", 3},  {"<", 4},   {">", 4},  {"<=", 4},
            {">=", 4}, {"??", 5}, {"|", 6},  {"^", 7},   {"&", 8},   {"<<", 9}, {">>", 9},
            {"+", 10}, {"-", 10}, {"*", 11}, {"/", 11},  {"%", 11}};
        auto text = symbol().text;
        for (auto& [op, level] : levels)
            if (op == text) return level;
        return 0;
    }
    bool assignment() const {
        constexpr std::string_view forms[] = {"=",  "+=", "-=", "*=",  "/=", "%=",
                                              "&=", "|=", "^=", "<<=", ">>="};
        return cur().kind == Kind::Symbol &&
               std::ranges::find(forms, symbol().text) != std::end(forms);
    }
    void list(Expr& e, const char* close) {
        if (!is(close)) do {
                e.children.push_back(expression());
            } while (eat(",") && !is(close));
        want(close);
    }
    Expr match(Token token) {
        Expr result{E::Match, std::move(token), {}};
        result.children.push_back(expression());
        want("{");
        if (is("}")) error("match requires an arm");
        while (!eat("}")) {
            Expr arm{E::Arm, cur(), {}};
            arm.children.push_back(expression());
            if (eat("if")) arm.children.push_back(expression());
            want("=>");
            if (is("{")) {
                Expr body{E::Block, cur(), {}};
                body.body = block();
                arm.children.push_back(std::move(body));
            } else
                arm.children.push_back(expression());
            result.children.push_back(std::move(arm));
            if (!eat(",")) end();
        }
        return result;
    }
    Expr compileTime(Token token, std::string expected = {}) {
        auto init = expression();
        token.text = "$eval" + std::to_string(constants.size());
        constants.push_back({token, Access::Private, std::move(expected), std::move(init)});
        return {E::Name, token, {}};
    }
    Expr primary() {
        Token t = cur();
        // In 'await task?' the operator applies to the awaited result.
        if (eat("await")) return {E::Await, t, {expression(unaryLevel, false)}};
        if (eat("match")) return match(t);
        if (eat("comptime")) {
            want("(");
            auto result = compileTime(t);
            want(")");
            return result;
        }
        if (eat("fn")) {
            Expr lambda{E::Lambda, t, {}};
            Fn fn{};
            parameters(fn);
            lambda.params = std::move(fn.params);
            lambda.result = eat("->") ? type() : "Void";
            lambda.body = block();
            return lambda;
        }
        if (eat("(")) {
            auto e = expression();
            want(")");
            return e;
        }
        if (eat("[")) {
            Expr e{E::Array, t, {}};
            list(e, "]");
            return e;
        }
        if (eat("-") || eat("!") || eat("~")) return {E::Unary, t, {expression(unaryLevel)}};
        if (eat("true") || eat("false")) return {E::Bool, t, {}};
        if (t.kind == Kind::Number) {
            ++at;
            bool fp = !t.text.starts_with("0x") && !t.text.starts_with("0X") &&
                      t.text.find_first_of(".eE") != std::string::npos;
            return {fp ? E::Float : E::Int, t, {}};
        }
        if (t.kind == Kind::String) {
            ++at;
            return {E::String, std::move(t), {}};
        }
        if (eat("this") || eat("super")) return {E::Name, t, {}};
        if (t.kind == Kind::Id) return {E::Name, id(), {}};
        error("expected expression, got '" + t.text + "'");
    }
    Expr expression(int min = 1, bool propagate = true) {
        Nest n(*this);
        Expr e = primary();
        int chain = 0;
        for (;;) {
            if (++chain > 256) error("expression too long");
            if ((e.kind == E::Name || e.kind == E::Member) && explicitArgs()) {
                e.token.text += typeArgs();
                continue;
            }
            if (is("?")) {
                if (!propagate) break;
                e = Expr{E::Try, ts[at++], {std::move(e)}};
                continue;
            }
            Token t = symbol();
            E kind;
            if (eat(".")) {
                kind = E::Member;
                t = id();
            } else if (eat("("))
                kind = E::Call;
            else if (eat("["))
                kind = E::Index;
            else if (prec() >= min)
                kind = E::Binary;
            else
                break;
            Expr parent{kind, t, {}};
            parent.children.push_back(std::move(e));
            if (kind == E::Call)
                list(parent, ")");
            else if (kind == E::Index) {
                parent.children.push_back(expression());
                want("]");
            } else if (kind == E::Binary) {
                int level = prec();
                skipSymbol();
                // A fallback chain groups to the right, so each step sees an Option.
                parent.children.push_back(
                    expression(level == fallbackLevel ? level : level + 1));
            }
            e = std::move(parent);
        }
        return e;
    }
    std::vector<Stmt> block() {
        want("{");
        std::vector<Stmt> v;
        while (!eat("}")) {
            if (cur().kind == Kind::End) error("expected '}'");
            v.push_back(statement());
        }
        return v;
    }
    Stmt statement() {
        Nest n(*this);
        Stmt s{};
        s.token = cur();
        if (eat("let") || eat("var")) {
            s.kind = S::Decl;
            s.mut = s.token.text == "var";
            s.name = id().text;
            if (eat(":")) s.type = type();
            want("=");
            s.exprs.push_back(expression());
        } else if (eat("return") || eat("yield")) {
            s.kind = s.token.text == "yield" ? S::Yield : S::Return;
            // A return value may start on the next line. A bare return still ends
            // at ';', '}', or the end of the block. Yield keeps the same-line rule.
            if (s.kind == S::Return) {
                if (!is(";") && !is("}") && cur().kind != Kind::End) s.exprs.push_back(expression());
            } else if (!is(";") && !is("}") && cur().loc.line == s.token.loc.line) {
                s.exprs.push_back(expression());
            }
        } else if (eat("if") || eat("while") || eat("comptime")) {
            if (s.token.text == "comptime") {
                want("if");
                s.kind = S::StaticIf;
                s.exprs.push_back(compileTime(s.token, "Bool"));
            } else {
                s.kind = s.token.text == "if" ? S::If : S::While;
                s.exprs.push_back(expression());
            }
            s.body = block();
            if (s.kind != S::While && eat("else")) {
                if (is("if"))
                    s.other.push_back(statement());
                else
                    s.other = block();
            }
            return s;
        } else if (eat("for")) {
            s.kind = S::For;
            s.name = id().text;
            want("in");
            s.exprs.push_back(expression());
            if (eat("..")) s.exprs.push_back(expression());
            s.body = block();
            return s;
        } else if (eat("break"))
            s.kind = S::Break;
        else if (eat("continue"))
            s.kind = S::Continue;
        else {
            s.kind = S::Eval;
            s.exprs.push_back(expression());
            if (s.exprs[0].kind == E::Match) {
                eat(";");
                return s;
            }
            if (assignment()) {
                s.kind = S::Assign;
                s.token = symbol();
                skipSymbol();
                s.exprs.push_back(expression());
            }
        }
        end();
        return s;
    }
    void parameters(Fn& f, bool defaults = false) {
        want("(");
        if (!is(")")) do {
                auto name = id();
                f.params.push_back({eat(":") ? type() : "", name.text});
                if (is("=")) {
                    if (!defaults) error("default values require a function, method or constructor");
                    ++at;
                    f.defaults.push_back(expression());
                } else if (!f.defaults.empty())
                    error("parameter '" + name.text + "' needs a default value too");
            } while (eat(",") && !is(")"));
        want(")");
    }
    Fn function(bool over = false, bool ext = false) {
        Fn f{};
        f.async = eat("async");
        f.coroutine = eat("coroutine");
        if (f.async && f.coroutine) error("async and coroutine cannot be combined");
        if (f.coroutine && ext) error("a coroutine needs a body");
        if (f.async && ext) error("an async function needs a body");
        want("fn");
        f.name = id();
        if (!ext) f.generics = typeParams();
        f.overrideMethod = over;
        f.external = ext;
        parameters(f, !ext);
        if (eat("->")) f.result = type();
        if (f.coroutine) f.result = "Coroutine<" + f.result + ">";
        if (f.async) f.result = "Task<" + f.result + ">";
        if (ext)
            end();
        else
            f.body = block();
        return f;
    }
    Macro macro(Access access) {
        want("fn");
        auto name = id();
        want("(");
        std::vector<std::string> params;
        if (!is(")")) do {
                auto param = id();
                if (std::ranges::find(params, param.text) != params.end())
                    error("duplicate macro parameter");
                params.push_back(param.text);
            } while (eat(",") && !is(")"));
        want(")");
        want("=>");
        auto body = expression();
        end();
        return {name, access, std::move(params), std::move(body)};
    }
    Fn operatorMethod(bool over) {
        Fn f{};
        f.name = symbol();
        f.overrideMethod = over;
        int level = prec();
        bool logical = is("!"), complement = is("~");
        if ((level < 3 && !logical && !complement) || level == fallbackLevel || is("!="))
            error("unsupported operator, use == for equality");
        skipSymbol();
        parameters(f);
        if (f.params.empty() && (logical || complement || f.name.text == "-"))
            f.name.text = "$unary" + f.name.text;
        else if (f.params.size() == 1 && !logical && !complement)
            f.name.text = "$binary" + f.name.text;
        else
            error("wrong operator arity");
        want("->");
        f.result = type();
        if (f.result == "Void") error("operator must return a value");
        if ((logical || level == 3 || level == 4) && f.result != "Bool")
            error("comparison and logical operators must return Bool");
        f.body = block();
        return f;
    }
    Access visibility() {
        if (eat("private")) return Access::Private;
        if (eat("protected")) return Access::Protected;
        eat("public");
        return Access::Public;
    }
    Object contract(bool trait) {
        Object obj{};
        obj.flavor = trait ? Flavor::Trait : Flavor::Interface;
        obj.name = id();
        obj.generics = typeParams();
        want("{");
        while (!eat("}")) {
            eat("public");
            want("fn");
            Fn fn{};
            fn.name = id();
            parameters(fn, true);
            if (eat("->")) fn.result = type();
            if (is("{")) {
                if (!trait) error("use trait for a default method");
                fn.body = block();
            } else {
                fn.required = true;
                end();
            }
            obj.methods.push_back(std::move(fn));
        }
        return obj;
    }
    Object enumeration() {
        Object obj{};
        obj.flavor = Flavor::Enum;
        obj.name = id();
        obj.generics = typeParams();
        want("{");
        if (is("}")) error("enum needs at least one variant");
        size_t offset = 1;
        while (!eat("}")) {
            auto name = id();
            Fn payload{};
            if (is("(")) parameters(payload);
            obj.variants.push_back({name, std::move(payload.params), offset});
            offset += obj.variants.back().params.size();
            if (!eat(",")) end();
        }
        return obj;
    }
    Object object() {
        Object obj{};
        if (ts[at - 1].text == "struct") obj.flavor = Flavor::Struct;
        obj.name = id();
        obj.generics = typeParams();
        if (eat("extends")) obj.base = type();
        if (eat("implements")) do {
                obj.implements.push_back(type());
            } while (eat(","));
        want("{");
        while (!eat("}")) {
            auto access = visibility();
            if (eat("constructor")) {
                if (obj.constructor) error("duplicate constructor");
                Fn f{};
                f.name = ts[at - 1];
                f.name.text = "$new";
                f.access = access;
                f.result = obj.name.text;
                parameters(f, true);
                f.body = block();
                obj.constructor = std::move(f);
            } else if (eat("var")) {
                Field field{};
                field.access = access;
                field.name = id();
                if (eat(":")) field.type = type();
                if (eat("="))
                    field.init = expression();
                else if (field.type.empty())
                    error("field '" + field.name.text + "' needs a type or an initial value");
                end();
                obj.fields.push_back(std::move(field));
            } else {
                bool over = eat("override");
                auto method = eat("operator") ? operatorMethod(over) : function(over);
                for (auto& param : method.generics)
                    if (std::ranges::find(obj.generics, param.name, &Slot::name) !=
                        obj.generics.end())
                        error("method type parameter shadows class parameter '" + param.name + "'");
                method.access = access;
                obj.methods.push_back(std::move(method));
            }
        }
        return obj;
    }

  public:
    Parser(const std::string& path, int file, const std::string& s)
        : path(path), ts(lex(path, file, s)) {}
    Module module(bool includeTests) {
        Module m;
        std::set<std::string> tests;
        if (eat("namespace")) {
            m.space = pathName();
            end();
        }
        while (cur().kind != Kind::End) {
            if (eat("import")) {
                Token t = id();
                while (eat("."))
                    t.text += "/" + id().text;
                std::string alias;
                if (eat("as")) alias = id().text;
                end();
                m.imports.push_back({t, alias});
                continue;
            }
            if (eat("test")) {
                Fn f{};
                f.name = ts[at - 1];
                f.name.text = "$test" + std::to_string(tests.size());
                f.access = Access::Private;
                if (cur().kind != Kind::String || cur().text.empty())
                    error("test requires a non-empty literal name");
                if (!tests.insert(cur().text).second)
                    error("duplicate test name '" + cur().text + "'");
                f.testName = ts[at++].text;
                size_t before = constants.size();
                f.body = block();
                if (includeTests)
                    m.functions.push_back(std::move(f));
                else
                    constants.erase(constants.begin() + before, constants.end());
                continue;
            }
            auto access = visibility();
            if (access == Access::Protected) error("protected requires a class member");
            if (eat("macro")) {
                m.macros.push_back(macro(access));
                continue;
            }
            if (eat("const")) {
                auto name = id();
                auto annotation = eat(":") ? type() : "";
                want("=");
                auto init = expression();
                constants.push_back({name, access, annotation, std::move(init)});
                end();
                continue;
            }
            if (eat("interface"))
                m.objects.push_back(contract(false));
            else if (eat("trait"))
                m.objects.push_back(contract(true));
            else if (eat("enum"))
                m.objects.push_back(enumeration());
            else if (eat("class") || eat("struct"))
                m.objects.push_back(object());
            else {
                bool calc = eat("comptime");
                bool external = eat("extern");
                if (external && eat("plugin")) {
                    if (calc || access != Access::Public)
                        error("plugin declarations must be public runtime functions");
                    if (cur().kind != Kind::String || !plugin::identifier(cur().text))
                        error("expected a plugin identifier in quotes");
                    auto component = ts[at++].text;
                    want("{");
                    if (is("}")) error("expected a plugin function");
                    while (!eat("}")) {
                        auto binding = function(false, true);
                        binding.plugin = component;
                        m.functions.push_back(std::move(binding));
                    }
                    continue;
                }
                auto fn = function(false, external);
                if (calc && (fn.external || fn.coroutine || fn.async))
                    error("comptime requires a regular function body");
                fn.compileOnly = calc;
                if (fn.external && access != Access::Public)
                    error("external binding must be public");
                fn.access = access;
                m.functions.push_back(std::move(fn));
                continue;
            }
            m.objects.back().access = access;
        }
        m.constants = std::move(constants);
        return m;
    }
};
} // namespace
Module parse(const std::string& path, int file, const std::string& source, bool includeTests) {
    return Parser(path, file, source).module(includeTests);
}
} // namespace rook::ast
