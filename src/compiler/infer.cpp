#include "compiler.hpp"
#include "rook/program.hpp"
#include <functional>

namespace rook {
namespace {
using namespace ast;

bool numeric(const std::string& t) {
    return t == "Int" || t == "Float" || t == "Float32";
}

struct Signature {
    std::vector<std::string> params;
    std::string result;
};

class Infer {
    Compilation& c;
    std::map<std::string, Signature> known;

  public:
    explicit Infer(Compilation& c) : c(c) {
        for (auto& builtin : builtins())
            known.emplace(builtin.name, Signature{builtin.params, builtin.result});
    }

    const Signature* signature(const std::string& name) const {
        auto it = known.find(name);
        return it == known.end() ? nullptr : &it->second;
    }

    void remember(const Fn& fn, const std::string& name) {
        Signature sig;
        sig.result = fn.result;
        for (auto& param : fn.params)
            sig.params.push_back(param.type);
        known[name] = std::move(sig);
    }

    bool function(Fn& fn, const std::string& owner) {
        bool changed = false;
        std::map<std::string, std::string> locals;
        size_t first = fn.params.size() - fn.defaults.size();
        for (size_t i = 0; i < fn.params.size(); ++i) {
            auto& param = fn.params[i];
            if (i >= first) {
                auto type = expression(fn.defaults[i - first], fn, locals, param.type, changed);
                if (param.type.empty() && !type.empty()) {
                    param.type = type;
                    changed = true;
                }
            }
            locals[param.name] = param.type;
        }
        if (!owner.empty()) locals["this"] = owner;
        for (auto& stmt : fn.body)
            changed |= statement(stmt, fn, locals);
        for (auto& param : fn.params) {
            auto& type = locals[param.name];
            if (param.type.empty() && !type.empty()) {
                param.type = type;
                changed = true;
            } else if (!param.type.empty()) {
                locals[param.name] = param.type;
            }
        }
        return changed;
    }

    void calls(Fn& fn, const std::string& owner) {
        std::map<std::string, std::string> locals;
        for (auto& param : fn.params)
            locals[param.name] = param.type;
        if (!owner.empty()) locals["this"] = owner;
        bool changed = false;
        for (auto& stmt : fn.body)
            scan(stmt, fn, locals, changed);
    }

    void require(Fn& fn) {
        for (auto& param : fn.params)
            if (param.type.empty())
                c.fail(fn.name.loc, "cannot infer type of parameter '" + param.name + "'");
        if (fn.external)
            for (auto& param : fn.params)
                if (param.type.empty()) c.fail(fn.name.loc, "extern parameter needs a type");
    }

  private:
    void bind(std::map<std::string, std::string>& locals, const std::string& name,
              const std::string& type, bool& changed) {
        if (type.empty() || !locals.contains(name)) return;
        auto& slot = locals[name];
        if (slot.empty()) {
            slot = type;
            changed = true;
        }
    }

    std::string expression(Expr& e, Fn& fn, std::map<std::string, std::string>& locals,
                           const std::string& expected, bool& changed) {
        switch (e.kind) {
        case E::Int:
            return "Int";
        case E::Float:
            return "Float";
        case E::Float32:
            return "Float32";
        case E::Bool:
            return "Bool";
        case E::String:
            return "String";
        case E::Name: {
            if (locals.contains(e.token.text)) {
                if (locals[e.token.text].empty() && !expected.empty())
                    bind(locals, e.token.text, expected, changed);
                return locals[e.token.text];
            }
            if (auto it = c.constants.find(e.token.text); it != c.constants.end())
                return expression(it->second, fn, locals, expected, changed);
            if (known.contains(e.token.text)) return "";
            return "";
        }
        case E::Unary: {
            auto inner = e.token.text == "!" ? "Bool" : expected;
            auto t = expression(e.children[0], fn, locals, inner, changed);
            if (e.token.text == "!") return "Bool";
            return t;
        }
        case E::Binary: {
            if (e.token.text == "??") {
                auto item = optionItem(expression(e.children[0], fn, locals, {}, changed));
                auto other = expression(e.children[1], fn, locals,
                                        item.empty() ? expected : item, changed);
                return item.empty() ? other : item;
            }
            auto left = expression(e.children[0], fn, locals, {}, changed);
            auto right = expression(e.children[1], fn, locals, {}, changed);
            if (e.token.text == "&&" || e.token.text == "||") {
                expression(e.children[0], fn, locals, "Bool", changed);
                expression(e.children[1], fn, locals, "Bool", changed);
                return "Bool";
            }
            if (left.empty() && !right.empty())
                left = expression(e.children[0], fn, locals, right, changed);
            if (right.empty() && !left.empty())
                right = expression(e.children[1], fn, locals, left, changed);
            if (left.empty() && right.empty() && numeric(expected)) {
                left = expression(e.children[0], fn, locals, expected, changed);
                right = expression(e.children[1], fn, locals, expected, changed);
            }
            if (e.token.text == "==" || e.token.text == "!=" || e.token.text == "<" ||
                e.token.text == ">" || e.token.text == "<=" || e.token.text == ">=")
                return "Bool";
            if (left == "String" || right == "String") return "String";
            if (left == "Float" || right == "Float") return "Float";
            if (left == "Float32" || right == "Float32") return "Float32";
            return left.empty() ? right : left;
        }
        case E::Call: {
            auto& target = e.children[0];
            std::string callee = target.kind == E::Name ? target.token.text : "";
            const Signature* sig = nullptr;
            if (!callee.empty()) {
                auto it = known.find(callee);
                if (it != known.end()) sig = &it->second;
            }
            for (size_t i = 1; i < e.children.size(); ++i) {
                std::string want;
                if (sig && i - 1 < sig->params.size() && sig->params[i - 1] != "*")
                    want = sig->params[i - 1];
                expression(e.children[i], fn, locals, want, changed);
            }
            return sig ? sig->result : expected;
        }
        case E::Member: {
            auto object = expression(e.children[0], fn, locals, {}, changed);
            if (e.token.text == "length") return "Int";
            if (tuple(object) && e.token.kind == Kind::Number) {
                auto items = typeArguments(object);
                for (size_t i = 0; i < items.size(); ++i)
                    if (e.token.text == std::to_string(i)) return items[i];
            }
            return expected;
        }
        case E::Index:
            expression(e.children[0], fn, locals, {}, changed);
            expression(e.children[1], fn, locals, "Int", changed);
            return expected;
        case E::Lambda: {
            Fn nested{};
            nested.name = e.token;
            nested.params = e.params;
            nested.result = e.result;
            nested.body = e.body;
            if (function(nested, "")) changed = true;
            e.params = std::move(nested.params);
            for (auto& param : e.params)
                if (param.type.empty())
                    c.fail(e.token.loc, "cannot infer type of parameter '" + param.name + "'");
            return expected;
        }
        case E::Try: {
            auto item = successItem(expression(e.children[0], fn, locals, {}, changed));
            return item.empty() ? expected : item;
        }
        case E::Tuple: {
            auto wanted = tuple(expected) ? typeArguments(expected) : std::vector<std::string>{};
            wanted.resize(e.children.size());
            bool known = true;
            for (size_t i = 0; i < wanted.size(); ++i) {
                auto item = expression(e.children[i], fn, locals, wanted[i], changed);
                if (wanted[i].empty()) wanted[i] = item;
                known = known && !wanted[i].empty();
            }
            return known ? tupleType(wanted) : expected;
        }
        case E::Unpack:
            return expression(e.children[0], fn, locals, {}, changed);
        case E::Array:
        case E::Match:
        case E::Arm:
        case E::Block:
        case E::Await:
            for (auto& child : e.children)
                expression(child, fn, locals, {}, changed);
            for (auto& stmt : e.body)
                statement(stmt, fn, locals);
            return expected;
        }
        return expected;
    }

    void applyCall(Expr& e, Fn& fn, std::map<std::string, std::string>& locals, bool& changed) {
        if (e.kind != E::Call || e.children.empty() || e.children[0].kind != E::Name) return;
        auto it = known.find(e.children[0].token.text);
        if (it == known.end()) return;
        auto& sig = it->second;
        for (size_t i = 1; i < e.children.size() && i - 1 < sig.params.size(); ++i) {
            if (!sig.params[i - 1].empty()) continue;
            auto got = expression(e.children[i], fn, locals, {}, changed);
            if (got.empty()) continue;
            sig.params[i - 1] = got;
            changed = true;
        }
    }

    void scan(Stmt& s, Fn& fn, std::map<std::string, std::string>& locals, bool& changed) {
        if (s.kind == S::Decl) {
            auto t = expression(s.exprs[0], fn, locals, s.type, changed);
            locals[s.name] = s.type.empty() ? t : s.type;
            applyTree(s.exprs[0], fn, locals, changed);
        } else {
            for (auto& expr : s.exprs)
                applyTree(expr, fn, locals, changed);
        }
        for (auto& child : s.body)
            scan(child, fn, locals, changed);
        for (auto& child : s.other)
            scan(child, fn, locals, changed);
    }

    void applyTree(Expr& e, Fn& fn, std::map<std::string, std::string>& locals, bool& changed) {
        for (auto& child : e.children)
            applyTree(child, fn, locals, changed);
        for (auto& stmt : e.body)
            scan(stmt, fn, locals, changed);
        applyCall(e, fn, locals, changed);
    }

    bool statement(Stmt& s, Fn& fn, std::map<std::string, std::string>& locals) {
        bool changed = false;
        if (s.kind == S::Decl) {
            auto t = expression(s.exprs[0], fn, locals, s.type, changed);
            locals[s.name] = s.type.empty() ? t : s.type;
        } else if (s.kind == S::Assign) {
            std::string want = s.token.text == "=" && locals.contains(s.name) ? locals[s.name] : "";
            auto t = expression(s.exprs[0], fn, locals, want, changed);
            if (s.token.text == "=") bind(locals, s.name, t, changed);
        } else if (s.kind == S::Return || s.kind == S::Yield) {
            if (!s.exprs.empty())
                expression(s.exprs[0], fn, locals, fn.result == "Void" ? "" : fn.result, changed);
        } else if (s.kind == S::Eval) {
            expression(s.exprs[0], fn, locals, {}, changed);
        } else if (!s.exprs.empty()) {
            expression(s.exprs[0], fn, locals, s.kind == S::If || s.kind == S::While ||
                                                       s.kind == S::StaticIf
                                                   ? "Bool"
                                                   : "",
                       changed);
        }
        for (auto& child : s.body)
            changed |= statement(child, fn, locals);
        for (auto& child : s.other)
            changed |= statement(child, fn, locals);
        return changed;
    }
};
} // namespace

void Compilation::inferParameters() {
    Infer infer(*this);
    auto each = [&](auto&& visit) {
        for (auto& module : modules) {
            for (auto& fn : module.functions)
                visit(fn, "");
            for (auto& object : module.objects) {
                for (auto& method : object.methods)
                    visit(method, object.name.text);
                if (object.constructor) visit(*object.constructor, object.name.text);
            }
        }
    };
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        each([&](Fn& fn, const std::string& owner) {
            if (fn.external) {
                for (auto& param : fn.params)
                    if (param.type.empty()) fail(fn.name.loc, "extern parameter needs a type");
            }
            changed |= infer.function(fn, owner);
            infer.remember(fn, fn.name.text);
            if (!owner.empty()) infer.remember(fn, owner + "." + fn.name.text);
        });
        each([&](Fn& fn, const std::string& owner) { infer.calls(fn, owner); });
        each([&](Fn& fn, const std::string& owner) {
            auto sync = [&](const std::string& name) {
                auto it = infer.signature(name);
                if (!it) return;
                for (size_t i = 0; i < fn.params.size() && i < it->params.size(); ++i)
                    if (fn.params[i].type.empty() && !it->params[i].empty()) {
                        fn.params[i].type = it->params[i];
                        changed = true;
                    }
            };
            sync(fn.name.text);
            if (!owner.empty()) sync(owner + "." + fn.name.text);
            infer.remember(fn, fn.name.text);
            if (!owner.empty()) infer.remember(fn, owner + "." + fn.name.text);
        });
        if (!changed && pass > 0) break;
    }
    each([&](Fn& fn, const std::string&) { infer.require(fn); });
}
} // namespace rook
