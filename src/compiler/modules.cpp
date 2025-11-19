#include "compiler.hpp"
#include <algorithm>
#include <cctype>
#include <set>

namespace rook {
namespace {
using namespace ast;
using Names = std::map<std::string, std::string>;
using Scope = std::set<std::string>;
struct Symbols {
    Names local, exported;
};

// Canonical names contain a separator that cannot be spelled by a source
// identifier. This keeps the bytecode and linker independent of import aliases.
std::string prefix(std::string ns) {
    std::string out;
    for (char ch : ns) {
        if (ch == '.')
            out += "::";
        else
            out += ch;
    }
    return out.empty() ? "" : out + "::";
}
std::string qualified(const Expr& e, const Scope& scope) {
    if (e.kind == E::Name && !scope.contains(e.token.text)) return e.token.text;
    if (e.kind != E::Member) return {};
    auto name = qualified(e.children.front(), scope);
    return name.empty() ? "" : name + "." + e.token.text;
}
struct Resolver {
    const Names& names;
    Scope typeParams{};
    Resolver nested(const std::vector<Slot>& params) const {
        Resolver child = *this;
        for (auto& p : params)
            child.typeParams.insert(p.name);
        return child;
    }

    void type(std::string& t) const {
        std::string resolved;
        for (size_t i = 0; i < t.size();) {
            if (!std::isalnum((unsigned char)t[i]) && t[i] != '_' && t[i] != '$') {
                resolved += t[i++];
                continue;
            }
            size_t start = i++;
            while (i < t.size() && (std::isalnum((unsigned char)t[i]) || t[i] == '_' ||
                                    t[i] == '$' || t[i] == '.' || t[i] == ':'))
                ++i;
            auto name = t.substr(start, i - start);
            auto it = names.find(name);
            resolved += it == names.end() || typeParams.contains(name) ? name : it->second;
        }
        t = std::move(resolved);
    }
    void expression(Expr& e, const Scope& locals) const {
        if (e.kind == E::Name || e.kind == E::Member) {
            auto key = qualified(e, locals);
            auto bracket = key.find('<');
            if (names.contains(key.substr(0, bracket)) &&
                (bracket == key.npos || key.back() == '>')) {
                type(key);
                e.kind = E::Name;
                e.token.text = std::move(key);
                e.children.clear();
                return;
            }
        }
        if (e.kind == E::Name && e.token.text.find('<') != std::string::npos) type(e.token.text);
        if (e.kind == E::Member) {
            auto angle = e.token.text.find('<');
            if (angle != std::string::npos) {
                auto args = e.token.text.substr(angle);
                type(args);
                e.token.text.replace(angle, std::string::npos, args);
            }
        }
        if (e.kind == E::Lambda) {
            auto scope = locals;
            for (auto& p : e.params) {
                type(p.type);
                scope.insert(p.name);
            }
            type(e.result);
            statements(e.body, std::move(scope));
            return;
        }
        if (e.kind == E::Arm) {
            auto scope = locals;
            pattern(e.children[0], scope);
            for (size_t j = 1; j < e.children.size(); ++j)
                expression(e.children[j], scope);
            return;
        }
        for (auto& sub : e.children)
            expression(sub, locals);
        if (!e.body.empty()) statements(e.body, locals);
    }
    void pattern(Expr& e, Scope& scope) const {
        if (e.kind == E::Name) {
            scope.insert(e.token.text);
            return;
        }
        if (e.kind == E::Call) {
            expression(e.children[0], scope);
            for (size_t j = 1; j < e.children.size(); ++j)
                pattern(e.children[j], scope);
        } else
            expression(e, scope);
    }
    void statements(std::vector<Stmt>& body, Scope scope) const {
        for (auto& s : body) {
            type(s.type);
            for (auto& e : s.exprs)
                expression(e, scope);
            if (s.kind == S::Decl) scope.insert(s.name);
            if (!s.body.empty()) {
                auto child = scope;
                if (s.kind == S::For) child.insert(s.name);
                statements(s.body, std::move(child));
            }
            if (!s.other.empty()) statements(s.other, scope);
        }
    }
    void function(Fn& fn) const {
        auto child = nested(fn.generics);
        Scope scope;
        for (auto& param : fn.generics)
            child.type(param.type);
        for (auto& p : fn.params) {
            child.type(p.type);
            scope.insert(p.name);
        }
        child.type(fn.result);
        child.statements(fn.body, std::move(scope));
    }
    void object(Object& o) const {
        auto child = nested(o.generics);
        for (auto& param : o.generics)
            child.type(param.type);
        child.type(o.base);
        for (auto& contract : o.implements)
            child.type(contract);
        for (auto& f : o.fields) {
            child.type(f.type);
            if (f.init) child.expression(*f.init, {});
        }
        for (auto& fn : o.methods)
            child.function(fn);
        if (o.constructor) child.function(*o.constructor);
        for (auto& v : o.variants)
            for (auto& p : v.params)
                child.type(p.type);
    }
    void module(Module& m) const {
        for (auto& macro : m.macros) {
            Scope params(macro.params.begin(), macro.params.end());
            expression(macro.body, params);
        }
        for (auto& k : m.constants) {
            type(k.type);
            expression(k.init, {});
        }
        for (auto& f : m.functions)
            function(f);
        for (auto& o : m.objects)
            object(o);
    }
};
} // namespace
void substitute(std::string& type, const Names& mapping) {
    Resolver{mapping}.type(type);
}
void substitute(ast::Fn& fn, const Names& mapping) {
    Resolver{mapping}.function(fn);
}
void substitute(ast::Object& obj, const Names& mapping) {
    Resolver{mapping}.object(obj);
}
void Compilation::resolveModules() {
    std::vector<Symbols> symbols(modules.size());
    for (size_t i = 0; i < modules.size(); ++i) {
        auto& m = modules[i];
        auto ns = prefix(m.space);
        auto bind = [&](Token& token, Access access, bool entry = false, bool external = false) {
            auto original = token.text;
            auto resolved = access == Access::Private
                                ? "$file" + std::to_string(i) + "::" + original
                                : ns + original;
            if (external)
                resolved = original;
            else if (entry)
                resolved = "main";
            if (!symbols[i].local.emplace(original, resolved).second)
                fail(token.loc, "duplicate global '" + original + "'");
            if (access == Access::Public) symbols[i].exported.emplace(original, resolved);
            token.text = resolved;
        };
        for (auto& macro : m.macros) {
            bind(macro.name, macro.access);
            auto& name = macro.name.text;
            if (!macros.emplace(name, &macro).second || name == "main" || name == "Coroutine" ||
                std::ranges::find(builtins(), name, &Builtin::name) != builtins().end())
                fail(macro.name.loc, "duplicate or reserved macro '" + name + "'");
        }
        for (auto& k : m.constants)
            bind(k.name, k.access);
        for (auto& obj : m.objects)
            bind(obj.name, obj.access);
        for (auto& fn : m.functions)
            bind(fn.name, fn.access, i == 0 && fn.name.text == "main", fn.external);
    }
    for (size_t i = 0; i < modules.size(); ++i) {
        auto& m = modules[i];
        auto& names = symbols[i].local;
        std::map<std::string, int> aliases;
        for (auto& imported : m.imports) {
            int id = imported.module;
            auto qualifier = imported.alias.empty() ? modules[id].space : imported.alias;
            if (qualifier.empty()) continue;
            if (!imported.alias.empty() && !aliases.emplace(qualifier, id).second)
                fail(imported.path.loc, "duplicate import alias '" + qualifier + "'");
            for (auto& [name, resolved] : symbols[id].exported) {
                auto visible = qualifier + "." + name;
                auto [it, inserted] = names.emplace(visible, resolved);
                if (!inserted && it->second != resolved)
                    fail(imported.path.loc, "ambiguous import '" + visible + "'");
                if (m.space == qualifier) names.emplace(name, resolved);
            }
        }
        Resolver{names}.module(m);
    }
}
} // namespace rook
