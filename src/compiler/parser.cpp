#include "ast.hpp"
#include "rook/plugin_contract.hpp"
#include <algorithm>
#include <cctype>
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
    Roles* roles;
    std::vector<Token> references;
    std::vector<std::pair<Loc, Loc>> uses;
    std::vector<Token> generics;
    // Set while a file is read that may have mistakes.
    std::vector<Area>* areas = nullptr;
    std::string owner;
    size_t closed = 0;
    void mark(Loc loc, Role role) {
        if (roles) (*roles)[{loc.line, loc.column}] = role;
    }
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
    std::string reference() {
        auto name = pathName();
        const auto place = ts[at - 1].loc;
        auto param = std::find_if(generics.rbegin(), generics.rend(),
                                  [&](auto& token) { return token.text == name; });
        if (param != generics.rend())
            uses.emplace_back(place, param->loc);
        else
            references.push_back({Kind::Id, name, place});
        return name;
    }
    // The type parameters of a declaration end with it.
    struct Generics {
        Parser& p;
        size_t before;
        explicit Generics(Parser& p) : p(p), before(p.generics.size()) {}
        ~Generics() { p.generics.resize(before, Token{}); }
    };
    void closeAngles() {
        mark(cur().loc, Role::Angle);
        if (is(">=")) {
            ts[at].text = "=";
            ++ts[at].loc.column;
        } else
            want(">");
    }
    std::vector<Slot> typeParams() {
        std::vector<Slot> params;
        if (!is("<")) return params;
        mark(ts[at++].loc, Role::Angle);
        do {
            auto token = id();
            for (auto& p : params)
                if (p.name == token.text) error("duplicate type parameter");
            params.push_back({eat(":") ? type() : "", token.text});
            uses.emplace_back(token.loc, token.loc);
            generics.push_back(std::move(token));
        } while (eat(","));
        closeAngles();
        return params;
    }
    std::string typeArgs() {
        mark(cur().loc, Role::Angle);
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
        if (eat("(")) {
            std::vector<std::string> items;
            do {
                items.push_back(type());
            } while (eat(",") && !is(")"));
            want(")");
            return items.size() == 1 ? items.front() : tupleType(items);
        }
        auto name = reference();
        if (is("<")) name += typeArgs();
        return name;
    }
    Expr tuplePattern() {
        Nest n(*this);
        Expr pattern{E::Tuple, cur(), {}};
        want("(");
        do {
            pattern.children.push_back(is("(") ? tuplePattern() : Expr{E::Name, id(), {}});
        } while (eat(",") && !is(")"));
        want(")");
        if (pattern.children.size() < 2) error("a tuple pattern needs at least two names");
        return pattern;
    }
    // Declare each name in a tuple pattern from the matching element.
    void unpack(std::vector<Stmt>& out, const Expr& pattern, const Expr& value, bool mut) const {
        auto before = out.size();
        auto& items = pattern.children;
        Token arity{Kind::Number, std::to_string(items.size()), pattern.token.loc};
        for (size_t i = 0; i < items.size(); ++i) {
            Token index{Kind::Number, std::to_string(i), items[i].token.loc};
            Expr element{E::Member, index, {{E::Unpack, arity, {value}}}};
            if (items[i].kind == E::Tuple) {
                unpack(out, items[i], element, mut);
                continue;
            }
            if (items[i].token.text == "_") continue;
            Stmt s{};
            s.kind = S::Decl;
            s.token = items[i].token;
            s.name = s.token.text;
            s.place = s.token.loc;
            s.mut = mut;
            s.exprs.push_back(std::move(element));
            out.push_back(std::move(s));
        }
        if (out.size() == before)
            throw Diagnostic(path, pattern.token.loc, "a tuple pattern must bind a name");
    }
    void destructure(std::vector<Stmt>& out) {
        Stmt s{};
        s.kind = S::Decl;
        s.token = ts[at++];
        auto pattern = tuplePattern();
        s.name = "$tuple" + std::to_string(out.size());
        if (eat(":")) s.type = type();
        want("=");
        s.exprs.push_back(expression());
        end();
        Expr value{E::Name, {Kind::Id, s.name, s.token.loc}, {}};
        bool mut = s.token.text == "var";
        out.push_back(std::move(s));
        unpack(out, pattern, value, mut);
    }
    // A parenthesized pattern on a new line starts the next match arm. It does
    // not call the value of the previous arm.
    bool nextArm() const {
        if (!is("(") || cur().loc.line == ts[at - 1].loc.line) return false;
        int nesting = 0;
        for (size_t j = at; j + 1 < ts.size(); ++j) {
            if (ts[j].kind != Kind::Symbol) continue;
            auto& text = ts[j].text;
            if (text == "(" || text == "[" || text == "{") ++nesting;
            if ((text == ")" || text == "]" || text == "}") && --nesting == 0) {
                auto& next = ts[j + 1];
                return next.kind != Kind::String &&
                       (next.text == "=>" ||
                        (next.text == "if" && next.loc.line == ts[j].loc.line));
            }
        }
        return false;
    }
    void element(Expr& e) {
        Token t = ts[at++];
        auto dot = t.text.find('.');
        std::string rest = dot == t.text.npos ? "" : t.text.substr(dot + 1);
        for (auto text : {t.text.substr(0, dot), rest}) {
            if (text.empty()) break;
            if (text.find_first_not_of("0123456789") != text.npos ||
                (text.size() > 1 && text[0] == '0'))
                throw Diagnostic(path, t.loc, "expected a tuple element number, got '" + text + "'");
            e = Expr{E::Member, {Kind::Number, text, t.loc}, {std::move(e)}};
        }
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
        if (eat("$str")) {
            want("(");
            auto item = expression();
            want(")");
            return {E::Interpolate, t, {std::move(item)}};
        }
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
            lambda.places = std::move(fn.places);
            lambda.result = eat("->") ? type() : "Void";
            lambda.body = block();
            return lambda;
        }
        if (eat("(")) {
            auto e = expression();
            if (eat(",")) {
                if (is(")")) error("a tuple needs at least two values");
                Expr tuple{E::Tuple, t, {}};
                tuple.children.push_back(std::move(e));
                list(tuple, ")");
                return tuple;
            }
            want(")");
            return e;
        }
        if (eat("[")) {
            Expr e{E::Array, t, {}};
            list(e, "]");
            return e;
        }
        if (eat("-") || eat("!") || eat("~")) {
            mark(t.loc, Role::Unary);
            return {E::Unary, t, {expression(unaryLevel)}};
        }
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
            if (nextArm()) break;
            Token t = symbol();
            E kind;
            if (is(".") && ts[at + 1].kind == Kind::Number) {
                ++at;
                element(e);
                continue;
            }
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
            if (kind != E::Member) mark(t.loc, kind == E::Binary ? Role::Binary : Role::Postfix);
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
    bool leads(size_t i) const { return !i || ts[i].loc.line != ts[i - 1].loc.line; }
    int indent(size_t i) const {
        while (!leads(i))
            --i;
        return ts[i].loc.column;
    }
    // Whether a line can only stand outside of a body, or closes one.
    bool declares(size_t i) const {
        static const std::set<std::string> words{
            "}",       "@",      "fn",        "class",    "struct",      "enum",     "interface",
            "trait",   "const",  "import",    "macro",    "private",     "public",   "protected",
            "extern",  "test",   "override",  "operator", "constructor", "async",    "coroutine"};
        return ts[i].kind != Kind::String &&
               (words.contains(ts[i].text) || (ts[i].text == "var" && ts[i].loc.column > 1));
    }
    // The bracket that ends a body. The columns of its first and last line tell where a body
    // with missing brackets ends.
    size_t bodyEnd(size_t open) const {
        const int column = indent(open);
        int nesting = 0;
        size_t match = 0, left = 0;
        for (size_t i = open; i < ts.size(); ++i) {
            if (i > open && !left && leads(i) && ts[i].loc.column <= column && declares(i)) left = i;
            if (ts[i].kind != Kind::Symbol) continue;
            if (ts[i].text == "{") ++nesting;
            if (ts[i].text == "}" && !--nesting) {
                match = i;
                break;
            }
        }
        if (match && (!left || left >= match)) return match;
        if (left && ts[left].kind == Kind::Symbol && ts[left].text == "}" &&
            ts[left].loc.column == column)
            return left;
        // Not laid out by lines, or the body is still open.
        const bool even = match && std::ranges::count(ts, "{", &Token::text) ==
                                       std::ranges::count(ts, "}", &Token::text);
        return even ? match : left ? left : match ? match : ts.size() - 1;
    }
    void skipBody() {
        const auto close = bodyEnd(at);
        at = closed = close;
        if (is("}")) ++at;
    }
    // Continues at the next line that starts no deeper than the last declaration.
    void recover(size_t from, int column) {
        at = std::max(at, from + 1);
        while (at < ts.size() - 1 &&
               !(leads(at) && ts[at].loc.column <= column && ts[at].text != ")"))
            ++at;
        at = std::min(at, ts.size() - 1);
    }
    std::vector<Stmt> block() {
        if (areas) {
            if (!is("{")) error("expected '{'");
            skipBody();
            return {};
        }
        want("{");
        std::vector<Stmt> v;
        while (!eat("}")) {
            if (cur().kind == Kind::End) error("expected '}'");
            if ((is("let") || is("var")) && ts[at + 1].kind == Kind::Symbol &&
                ts[at + 1].text == "(")
                destructure(v);
            else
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
            s.place = cur().loc;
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
            std::optional<Expr> pattern;
            if (is("("))
                pattern = tuplePattern();
            else
                s.place = cur().loc;
            s.name = pattern ? "$item" : id().text;
            want("in");
            s.exprs.push_back(expression());
            if (eat("..")) s.exprs.push_back(expression());
            s.body = block();
            if (pattern) {
                std::vector<Stmt> body;
                unpack(body, *pattern, {E::Name, {Kind::Id, s.name, pattern->token.loc}, {}}, false);
                std::ranges::move(s.body, std::back_inserter(body));
                s.body = std::move(body);
            }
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
                f.places.push_back(name.loc);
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
    Token checker{};
    struct Marks {
        std::optional<AssetMark> asset;
        std::vector<Token> derives;
        std::optional<Token> derivable;
        std::optional<GeneratorMark> generator;
    };
    Generate generation() {
        at += 2;
        Generate mark{cur(), {}};
        mark.function.text = reference();
        want("(");
        if (cur().kind != Kind::String || cur().text.empty())
            error("@generate expects the name of a file in quotes first");
        do {
            mark.arguments.push_back(expression());
        } while (eat(",") && !is(")"));
        want(")");
        if (mark.arguments[0].kind != E::String)
            throw Diagnostic(path, mark.arguments[0].token.loc,
                             "@generate expects the name of a file in quotes first");
        end();
        return mark;
    }
    Marks annotations() {
        Marks marks;
        while (eat("@")) {
            const auto name = cur();
            bool repeated = false;
            if (name.text == "asset")
                repeated = marks.asset.has_value();
            else if (name.text == "derive")
                repeated = !marks.derives.empty();
            else if (name.text == "derivable")
                repeated = marks.derivable.has_value();
            else if (name.text == "generator")
                repeated = marks.generator.has_value();
            else if (name.text == "generate")
                error("@generate stands alone at the top level of a file");
            else
                error("unknown annotation, expected @asset, @derive, @derivable, @generate or "
                      "@generator");
            ++at;
            if (repeated) throw Diagnostic(path, name.loc, "duplicate annotation @" + name.text);
            want("(");
            if (name.text == "asset")
                {
                auto types = extensions(name.text);
                marks.asset = AssetMark{std::move(types), std::move(checker)};
            }
            else if (name.text == "generator")
                marks.generator = GeneratorMark{extensions(name.text)};
            else if (name.text == "derivable")
                marks.derivable = id();
            else
                do {
                    auto token = cur();
                    token.text = reference();
                    marks.derives.push_back(std::move(token));
                } while (eat(",") && !is(")"));
            want(")");
        }
        return marks;
    }
    // File extensions, and the name of a function at the end of an @asset annotation.
    std::vector<std::string> extensions(const std::string& annotation) {
        std::vector<std::string> types;
        checker = {};
        if (!is(")")) do {
                if (annotation == "asset" && cur().kind == Kind::Id) {
                    checker = id();
                    break;
                }
                auto& text = cur().text;
                if (cur().kind != Kind::String || text.empty() ||
                    !std::ranges::all_of(text, [](unsigned char c) {
                        return std::islower(c) || std::isdigit(c);
                    }))
                    error("@" + annotation + " expects file extensions such as \"png\"");
                types.push_back(ts[at++].text);
            } while (eat(","));
        return types;
    }
    // Annotations of a declaration that is not the kind they apply to.
    void placed(const Marks& marks, bool function, bool type, bool contract,
                bool top = true) {
        if (marks.asset && !function) error("@asset requires a function");
        if (marks.generator && (!function || !top)) error("@generator requires a function of a file");
        if (!marks.derives.empty() && !type) error("@derive requires a class, struct or enum");
        if (marks.derivable && !contract) error("@derivable requires an interface or trait");
    }
    void annotate(Fn& f, std::optional<AssetMark> asset) {
        if (asset && std::ranges::find(f.params, "String", &Slot::type) == f.params.end())
            throw Diagnostic(path, f.name.loc, "@asset requires a String parameter");
        f.asset = std::move(asset);
    }
    Fn function(bool over = false, bool ext = false) {
        Generics scope(*this);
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
            f.body = body(f.name);
        return f;
    }
    std::vector<Stmt> body(const Token& name) {
        const auto open = at;
        auto body = block();
        if (areas) {
            auto start = open;
            while (start && !(ts[start].loc.line == name.loc.line && leads(start)))
                --start;
            areas->push_back({ts[start].loc, ts[open].loc, ts[closed].loc, owner, name.text});
        }
        return body;
    }
    Macro macro(Access access) {
        want("fn");
        auto name = id();
        want("(");
        std::vector<std::string> params;
        std::vector<Loc> places;
        if (!is(")")) do {
                auto param = id();
                places.push_back(param.loc);
                if (std::ranges::find(params, param.text) != params.end())
                    error("duplicate macro parameter");
                params.push_back(param.text);
            } while (eat(",") && !is(")"));
        want(")");
        want("=>");
        auto body = expression();
        end();
        return {name, access, std::move(params), std::move(body), std::move(places)};
    }
    Fn operatorMethod(bool over) {
        Fn f{};
        f.name = symbol();
        mark(f.name.loc, Role::Operator);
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
        f.body = body(f.name);
        return f;
    }
    Access visibility() {
        if (eat("private")) return Access::Private;
        if (eat("protected")) return Access::Protected;
        eat("public");
        return Access::Public;
    }
    // The members of a type, up to the bracket that ends it.
    struct Within {
        Parser& p;
        std::string outer;
        size_t open, close = 0;
        Within(Parser& p, const Object& obj) : p(p), outer(p.owner), open(p.at - 1) {
            p.owner = obj.name.text;
            if (!p.areas) return;
            close = p.bodyEnd(open);
            p.areas->push_back({p.ts[open].loc, p.ts[open].loc, p.ts[close].loc, p.owner, ""});
        }
        ~Within() { p.owner = outer; }
        bool ends() const {
            if (!p.areas) return p.eat("}");
            if (p.at < close) return false;
            p.at = close;
            p.eat("}");
            return true;
        }
    };
    Object contract(bool trait) {
        Generics scope(*this);
        Object obj{};
        obj.flavor = trait ? Flavor::Trait : Flavor::Interface;
        obj.name = id();
        obj.generics = typeParams();
        want("{");
        const Within within(*this, obj);
        while (!within.ends()) {
            const auto from = at;
            try {
                requirement(obj, trait);
            } catch (const Diagnostic&) {
                if (!areas) throw;
                recover(from, ts[from].loc.column);
            }
        }
        return obj;
    }
    void requirement(Object& obj, bool trait) {
        eat("public");
        want("fn");
        Fn fn{};
        fn.name = id();
        parameters(fn, true);
        if (eat("->")) fn.result = type();
        if (is("{")) {
            if (!trait) error("use trait for a default method");
            fn.body = body(fn.name);
        } else {
            fn.required = true;
            end();
        }
        obj.methods.push_back(std::move(fn));
    }
    Object enumeration() {
        Generics scope(*this);
        Object obj{};
        obj.flavor = Flavor::Enum;
        obj.name = id();
        obj.generics = typeParams();
        if (eat("implements")) do {
                obj.implements.push_back(type());
            } while (eat(","));
        want("{");
        if (is("}") && !areas) error("enum needs at least one variant");
        size_t offset = 1;
        const Within within(*this, obj);
        while (!within.ends()) {
            const auto from = at;
            try {
                variant(obj, offset);
            } catch (const Diagnostic&) {
                if (!areas) throw;
                recover(from, ts[from].loc.column);
            }
        }
        return obj;
    }
    void variant(Object& obj, size_t& offset) {
        if (is("fn") || is("private") || is("public") || is("async") || is("coroutine")) {
            if (obj.variants.empty()) error("enum variants come before its methods");
            auto access = visibility();
            obj.methods.push_back(function());
            obj.methods.back().access = access;
            return;
        }
        if (!obj.methods.empty()) error("enum variants come before its methods");
        auto name = id();
        Fn payload{};
        if (is("(")) parameters(payload);
        obj.variants.push_back({name, std::move(payload.params), offset, std::move(payload.places)});
        offset += obj.variants.back().params.size();
        if (!eat(",")) end();
    }
    Object object() {
        Generics scope(*this);
        Object obj{};
        if (ts[at - 1].text == "struct") obj.flavor = Flavor::Struct;
        obj.name = id();
        obj.generics = typeParams();
        if (eat("extends") && !(areas && is("{"))) obj.base = type();
        if (eat("implements")) do {
                obj.implements.push_back(type());
            } while (eat(","));
        want("{");
        const Within within(*this, obj);
        while (!within.ends()) {
            const auto from = at;
            try {
                member(obj);
            } catch (const Diagnostic&) {
                if (!areas) throw;
                recover(from, ts[from].loc.column);
            }
        }
        return obj;
    }
    void member(Object& obj) {
        auto marks = annotations();
        auto access = visibility();
        placed(marks, is("fn") || is("override") || is("async") || is("coroutine"), false, false,
               false);
        if (eat("constructor")) {
            if (obj.constructor) error("duplicate constructor");
            Fn f{};
            f.name = ts[at - 1];
            f.name.text = "$new";
            f.access = access;
            f.result = obj.name.text;
            parameters(f, true);
            f.body = body(f.name);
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
            annotate(method, std::move(marks.asset));
            obj.methods.push_back(std::move(method));
        }
    }

  public:
    Parser(const std::string& path, int file, const std::string& s, Roles* roles)
        : path(path), ts(lex(path, file, s)), roles(roles) {}
    Parser(const std::string& path, std::vector<Token> tokens, std::vector<Area>* areas)
        : path(path), ts(std::move(tokens)), roles(nullptr), areas(areas) {}
    Expr whole() { return expression(); }
    std::pair<std::string, size_t> typeName() {
        auto name = type();
        return {std::move(name), at};
    }
    Module module(bool includeTests) {
        Module m;
        std::set<std::string> tests;
        if (eat("namespace")) {
            m.space = pathName();
            end();
        }
        while (cur().kind != Kind::End) {
            const auto from = at;
            try {
                declaration(m, tests, includeTests);
            } catch (const Diagnostic&) {
                if (!areas) throw;
                recover(from, areas && leads(from) ? ts[from].loc.column : 1);
            }
        }
        m.constants = std::move(constants);
        m.references = std::move(references);
        m.parameters = std::move(uses);
        return m;
    }

  private:
    void declaration(Module& m, std::set<std::string>& tests, bool includeTests) {
        bool reexport = cur().text == "public" && ts[at + 1].text == "import";
        if (reexport) ++at;
        if (eat("import")) {
            Token t = id();
            while (eat("."))
                t.text += "/" + id().text;
            std::string alias;
            if (eat("as")) alias = id().text;
            end();
            m.imports.push_back({t, alias, -1, reexport});
            return;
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
            size_t before = constants.size(), named = references.size();
            f.body = body(f.name);
            if (includeTests)
                m.functions.push_back(std::move(f));
            else {
                constants.erase(constants.begin() + before, constants.end());
                references.resize(named, Token{});
            }
            return;
        }
        if (is("@") && ts[at + 1].text == "generate") {
            m.generates.push_back(generation());
            return;
        }
        auto marks = annotations();
        auto access = visibility();
        placed(marks, is("fn") || is("extern") || is("async") || is("coroutine"),
               is("class") || is("struct") || is("enum"), is("interface") || is("trait"));
        if (access == Access::Protected) error("protected requires a class member");
        if (eat("macro")) {
            m.macros.push_back(macro(access));
            return;
        }
        if (eat("const")) {
            auto name = id();
            auto annotation = eat(":") ? type() : "";
            want("=");
            auto init = expression();
            constants.push_back({name, access, annotation, std::move(init)});
            end();
            return;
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
                if (marks.asset) error("@asset requires a function");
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
                return;
            }
            auto fn = function(false, external);
            if (calc && (fn.external || fn.coroutine || fn.async))
                error("comptime requires a regular function body");
            fn.compileOnly = calc;
            if (fn.external && access != Access::Public)
                error("external binding must be public");
            fn.access = access;
            annotate(fn, std::move(marks.asset));
            if (marks.generator &&
                (fn.params.empty() || !fn.generics.empty() || fn.external || fn.compileOnly ||
                 fn.async || fn.coroutine || access != Access::Public))
                throw Diagnostic(path, fn.name.loc,
                                 "a @generator is a public function whose first parameter is a "
                                 "meta.File");
            fn.generator = std::move(marks.generator);
            m.functions.push_back(std::move(fn));
            return;
        }
        m.objects.back().access = access;
        m.objects.back().derives = std::move(marks.derives);
        m.objects.back().derivable = std::move(marks.derivable);
    }
};
} // namespace
Module parse(const std::string& path, int file, const std::string& source, bool includeTests,
             Roles* roles) {
    return Parser(path, file, source, roles).module(includeTests);
}
Module sketch(const std::string& path, const std::string& source, std::vector<Area>& areas) {
    Inside end;
    Parser parser(path, lex(path, 0, source, nullptr, &end), &areas);
    try {
        return parser.module(false);
    } catch (const Diagnostic&) {
        return {};
    }
}
static std::vector<Token> cut(const std::vector<Token>& tokens, size_t from, size_t limit) {
    std::vector<Token> part(tokens.begin() + std::ptrdiff_t(from),
                            tokens.begin() + std::ptrdiff_t(limit));
    part.push_back({Kind::End, "<eof>", part.back().loc});
    return part;
}
std::optional<Expr> expression(const std::vector<Token>& tokens, size_t from, size_t limit) {
    static const std::string path;
    if (from >= limit) return std::nullopt;
    std::vector<Area> areas;
    try {
        return Parser(path, cut(tokens, from, limit), &areas).whole();
    } catch (const Diagnostic&) {
        return std::nullopt;
    }
}
std::optional<std::pair<std::string, size_t>> type(const std::vector<Token>& tokens, size_t from,
                                                   size_t limit) {
    static const std::string path;
    if (from >= limit) return std::nullopt;
    std::vector<Area> areas;
    try {
        auto result = Parser(path, cut(tokens, from, std::min(limit, from + 256)), &areas).typeName();
        result.second += from;
        return result;
    } catch (const Diagnostic&) {
        return std::nullopt;
    }
}
} // namespace rook::ast
