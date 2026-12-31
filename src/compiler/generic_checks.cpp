#include "compiler.hpp"
#include <algorithm>

namespace rook {
namespace {
using namespace ast;
using Locals = std::map<std::string, std::string>;

// Check what holds for every specialization. An empty type means the answer
// needs a concrete type argument. Never substitute a sample type for T.
struct GenericBody {
    const Compilation& c;
    const Fn& fn;
    std::set<std::string> parameters{};
    std::string result{};

    // Type parameters can shadow a built-in name, including Void.
    bool returnsVoid() const { return result == "Void" && !parameters.contains(result); }

    std::string scalar(const std::string& type) const {
        if (parameters.contains(type)) return {};
        return numericRank(type) || type == "String" || type == "Bool" ? type : "";
    }

    void expect(Loc loc, const std::string& actual, const std::string& expected) const {
        if (!expected.empty() && !actual.empty() && actual != expected && !promotes(actual, expected))
            c.fail(loc, "expected " + displayType(expected) + ", got " + actual);
    }

    std::string binary(const std::string& op, Loc loc, const std::string& left,
                       const std::string& right) const {
        if (op == "??") {
            if (!left.empty())
                c.fail(loc, "operator '?" "?' expects a core.Option value, got " + left);
            return {};
        }
        const bool equality = op == "==" || op == "!=";
        const bool order = op == "<" || op == "<=" || op == ">" || op == ">=";
        // A comparison returns Bool even when its implementation is still unknown.
        if (left.empty() || right.empty()) {
            // Only the left operand can provide an overload.
            if (!left.empty() && !equality) {
                bool arithmetic = op == "+" || op == "-" || op == "*" || op == "/";
                if (op == "+" && left == "String") return left;
                if (arithmetic || order) {
                    if (!numericRank(left))
                        c.fail(loc, "operator '" + op + "' is undefined for " + left);
                } else {
                    expect(loc, left, "Int");
                    return "Int";
                }
            }
            return equality || order ? "Bool" : "";
        }
        if (equality && left == right) return "Bool";
        if (op == "+" && left == "String" && right == left) return left;
        if (numericRank(left) && numericRank(right)) {
            if (equality || order) return "Bool";
            if (op == "+" || op == "-" || op == "*" || op == "/")
                return promotes(left, right) ? right : left;
            if (left == "Int" && right == "Int") return "Int";
        }
        c.fail(loc, "operator '" + op + "' is undefined for " + left + " and " + right);
    }

    std::string call(const Expr& e, const Locals& locals) const {
        const auto& target = e.children[0];
        const auto& name = target.token.text;
        const Function* function = nullptr;
        const Builtin* builtin = nullptr;
        const Fn* generic = nullptr;
        if (target.kind != E::Name) {
            value(target, {}, locals);
        } else if (!locals.contains(name) && !parameters.contains(name)) {
            if (auto it = c.globals.find(name); it != c.globals.end())
                function = &c.p.functions[it->second];
            else if (auto it = c.externals.find(name); it != c.externals.end())
                function = &c.p.externals[it->second];
            else if (auto it = c.genericFns.find(baseName(name)); it != c.genericFns.end())
                generic = it->second;
            else if (auto it = std::ranges::find(builtins(), name, &Builtin::name);
                     it != builtins().end())
                builtin = &*it;
        }
        auto fixed = [&](const std::string& type) {
            if (generic &&
                std::ranges::find(generic->generics, type, &Slot::name) != generic->generics.end())
                return std::string();
            return scalar(type);
        };
        for (size_t i = 0; i + 1 < e.children.size(); ++i) {
            std::string expected;
            if (function && i < size_t(function->params)) expected = scalar(function->regs[i].type);
            if (builtin && i < builtin->params.size()) expected = scalar(builtin->params[i]);
            if (generic && i < generic->params.size()) expected = fixed(generic->params[i].type);
            value(e.children[i + 1], expected, locals);
        }
        if (function) return scalar(function->result);
        if (builtin) return scalar(builtin->result);
        if (generic) return fixed(generic->result);
        return {};
    }

    std::string known(const Expr& e, const Locals& locals) const {
        const auto& name = e.token.text;
        if (e.kind == E::Name) {
            if (auto it = locals.find(name); it != locals.end()) return it->second;
            if (auto it = c.constants.find(name); it != c.constants.end())
                return literalType(it->second.kind);
        }
        if (e.kind == E::Call) return call(e, locals);
        if (e.kind == E::Unary) {
            auto item = value(e.children[0], {}, locals);
            if (!item.empty() && !(name == "!" && item == "Bool") &&
                !(name == "-" && numericRank(item)) && !(name == "~" && item == "Int"))
                c.fail(e.token.loc, "invalid unary '" + name + "' on " + item);
            return name == "!" ? "Bool" : item;
        }
        if (e.kind == E::Binary) {
            if (name == "&&" || name == "||") {
                for (auto& child : e.children) value(child, "Bool", locals);
                return "Bool";
            }
            auto left = value(e.children[0], {}, locals);
            auto right = value(e.children[1], {}, locals);
            return binary(name, e.token.loc, left, right);
        }
        if (e.kind == E::Lambda) {
            auto scope = locals;
            for (auto& param : e.params) scope[param.name] = scalar(param.type);
            Fn lambda{};
            GenericBody{c, lambda, parameters, e.result}.block(e.body, std::move(scope));
            return {};
        }
        for (auto& child : e.children) value(child, {}, locals);
        return literalType(e.kind);
    }

    // A payload binding may hide a scalar local of the same name.
    static void bind(const Expr& pattern, Locals& locals) {
        if (pattern.kind == E::Name) locals[pattern.token.text] = {};
        for (const auto& child : pattern.children)
            bind(child, locals);
    }

    std::string value(const Expr& e, const std::string& expected, const Locals& locals) const {
        if (e.kind == E::Match) {
            match(e, locals, expected);
            return {};
        }
        if (e.kind == E::Array && arrayType(expected)) {
            for (auto& item : e.children) value(item, element(expected), locals);
            return {};
        }
        if (e.kind == E::Tuple && tuple(expected)) {
            auto items = typeArguments(expected);
            if (items.size() != e.children.size())
                c.fail(e.token.loc, "expected " + displayType(expected) + ", got a tuple of " +
                                        std::to_string(e.children.size()) + " values");
            for (size_t i = 0; i < items.size(); ++i)
                value(e.children[i], items[i], locals);
            return {};
        }
        auto actual = known(e, locals);
        if (!parameters.contains(expected)) expect(e.token.loc, actual, expected);
        return actual;
    }

    bool match(const Expr& e, const Locals& locals, const std::string& expected = {}) const {
        value(e.children.front(), {}, locals);
        bool returns = true;
        for (size_t i = 1; i < e.children.size(); ++i) {
            const auto& arm = e.children[i].children;
            auto scope = locals;
            bind(arm.front(), scope);
            if (arm.size() == 3) value(arm[1], "Bool", scope);
            const auto& body = arm.back();
            if (body.kind == E::Block)
                returns &= block(body.body, std::move(scope));
            else if (body.kind == E::Match)
                returns &= match(body, scope, expected);
            else {
                value(body, expected, scope);
                returns = false;
            }
        }
        return returns;
    }

    bool block(const std::vector<Stmt>& body, Locals locals) const {
        for (auto& s : body) {
            const auto& x = s.exprs;
            switch (s.kind) {
            case S::Decl: {
                auto type = value(x.front(), s.type, locals);
                locals[s.name] = s.type.empty() ? type : scalar(s.type);
                break;
            }
            case S::Assign: {
                auto left = value(x[0], {}, locals);
                if (s.token.text == "=") {
                    value(x[1], left, locals);
                } else {
                    auto right = value(x[1], {}, locals);
                    auto op = s.token.text.substr(0, s.token.text.size() - 1);
                    expect(s.token.loc, binary(op, s.token.loc, left, right), left);
                }
                break;
            }
            case S::Return:
                if (fn.coroutine) {
                    if (!x.empty()) c.fail(s.token.loc, "use yield for coroutine values");
                } else if (x.empty()) {
                    if (!returnsVoid())
                        c.fail(s.token.loc, "expected return value of type " + displayType(result));
                } else {
                    if (returnsVoid()) c.fail(s.token.loc, "Void function cannot return a value");
                    value(x.front(), result, locals);
                }
                return true;
            case S::Yield:
                if (fn.async) {
                    if (!x.empty()) c.fail(s.token.loc, "async yield cannot carry a value");
                } else if (!fn.coroutine) {
                    c.fail(s.token.loc, "yield outside coroutine");
                } else if (x.empty()) {
                    if (!returnsVoid())
                        c.fail(s.token.loc, "expected yield value of type " + displayType(result));
                } else {
                    if (returnsVoid()) c.fail(s.token.loc, "Void coroutine cannot yield a value");
                    value(x.front(), result, locals);
                }
                break;
            case S::StaticIf:
                if (auto it = c.constants.find(x.front().token.text); it != c.constants.end()) {
                    if (block(it->second.token.text == "true" ? s.body : s.other, locals))
                        return true;
                    break;
                }
                [[fallthrough]];
            case S::If: {
                value(x.front(), "Bool", locals);
                bool left = block(s.body, locals);
                bool right = block(s.other, locals);
                if (left && right) return true;
                break;
            }
            case S::For: {
                for (auto& expr : x) value(expr, x.size() == 2 ? "Int" : "", locals);
                auto scope = locals;
                scope[s.name] = x.size() == 2 ? "Int" : "";
                block(s.body, std::move(scope));
                break;
            }
            case S::While:
                value(x.front(), "Bool", locals);
                block(s.body, locals);
                break;
            case S::Eval:
                if (x.front().kind == E::Match) {
                    if (match(x.front(), locals)) return true;
                } else
                    value(x.front(), {}, locals);
                break;
            default:
                break;
            }
        }
        return false;
    }

    void check(const std::vector<Slot>& owner) {
        if (fn.required || (owner.empty() && fn.generics.empty())) return;
        for (auto& param : owner)
            parameters.insert(param.name);
        for (auto& param : fn.generics)
            parameters.insert(param.name);
        result = fn.async || fn.coroutine ? typeArguments(fn.result).front() : fn.result;
        Locals locals;
        for (size_t i = 0; i < fn.params.size(); ++i) {
            auto& param = fn.params[i];
            if (auto init = fn.fallback(i)) value(*init, param.type, locals);
            if (!locals.emplace(param.name, scalar(param.type)).second)
                c.fail(fn.name.loc, "duplicate parameter '" + param.name + "'");
        }
        if (!block(fn.body, std::move(locals)) && !returnsVoid() && !fn.coroutine)
            c.fail(fn.name.loc, "not all paths return " + displayType(result));
    }
};
} // namespace

void Compilation::checkGenericBodies() const {
    for (const auto& module : modules) {
        for (const auto& fn : module.functions)
            GenericBody{*this, fn}.check({});
        for (const auto& object : module.objects)
            for (const auto& method : object.methods)
                GenericBody{*this, method}.check(object.generics);
    }
}
} // namespace rook
