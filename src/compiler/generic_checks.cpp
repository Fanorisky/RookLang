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

    std::string known(const Expr& e, const Locals& locals) const {
        auto& name = e.token.text;
        if (e.kind == E::Name) {
            if (auto it = locals.find(name); it != locals.end()) return it->second;
            if (auto it = c.constants.find(name); it != c.constants.end())
                return literalType(it->second.kind);
        }
        if (e.kind == E::Call && e.children.front().kind == E::Name) {
            const auto& target = e.children.front().token.text;
            if (locals.contains(target) || parameters.contains(target)) return {};
            if (auto it = c.globals.find(target); it != c.globals.end())
                return scalar(c.p.functions[it->second].result);
            auto builtin = std::ranges::find(builtins(), target, &Builtin::name);
            if (builtin != builtins().end()) return scalar(builtin->result);
        }
        if (e.kind == E::Unary) {
            auto value = known(e.children[0], locals);
            if (name == "!") return "Bool";
            if (numericRank(value)) return value;
        }
        if (e.kind == E::Binary)
            return binaryType(e, [&](const Expr& child) { return known(child, locals); });
        return literalType(e.kind);
    }

    // A payload binding may hide a scalar local of the same name.
    static void bind(const Expr& pattern, Locals& locals) {
        if (pattern.kind == E::Name) locals[pattern.token.text] = {};
        for (const auto& child : pattern.children)
            bind(child, locals);
    }

    void value(const Expr& e, const std::string& expected, const Locals& locals) const {
        if (expected.empty() || parameters.contains(expected)) return;
        if (e.kind == E::Match) {
            match(e, locals, expected);
            return;
        }
        if (e.kind == E::Array && arrayType(expected)) {
            for (auto& item : e.children)
                value(item, element(expected), locals);
            return;
        }
        if (e.kind == E::Tuple && tuple(expected)) {
            auto items = typeArguments(expected);
            if (items.size() != e.children.size())
                c.fail(e.token.loc, "expected " + displayType(expected) + ", got a tuple of " +
                                        std::to_string(e.children.size()) + " values");
            for (size_t i = 0; i < items.size(); ++i)
                value(e.children[i], items[i], locals);
            return;
        }
        auto actual = known(e, locals);
        if (!actual.empty() && actual != expected && !promotes(actual, expected))
            c.fail(e.token.loc, "expected " + displayType(expected) + ", got " + actual);
    }

    bool match(const Expr& e, const Locals& locals, const std::string& expected = {}) const {
        bool returns = true;
        for (size_t i = 1; i < e.children.size(); ++i) {
            const auto& arm = e.children[i].children;
            auto scope = locals;
            bind(arm.front(), scope);
            if (arm.size() == 3) value(arm[1], "Bool", scope);
            const auto& body = arm.back();
            if (!expected.empty())
                value(body, expected, scope);
            else if (body.kind == E::Match)
                returns &= match(body, scope);
            else
                returns &= body.kind == E::Block && block(body.body, std::move(scope));
        }
        return returns;
    }

    bool block(const std::vector<Stmt>& body, Locals locals) const {
        for (auto& s : body) {
            const auto& x = s.exprs;
            switch (s.kind) {
            case S::Decl:
                value(x.front(), s.type, locals);
                locals[s.name] = s.type.empty() ? known(x.front(), locals) : scalar(s.type);
                break;
            case S::Assign:
                if (s.token.text == "=" && x[0].kind == E::Name) {
                    auto it = locals.find(x[0].token.text);
                    if (it != locals.end()) value(x[1], it->second, locals);
                }
                break;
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
                if (x.front().kind == E::Match && match(x.front(), locals)) return true;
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
