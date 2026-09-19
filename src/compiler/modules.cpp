#include "compiler.hpp"
#include "rook/plugin_contract.hpp"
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
        // Handle names belong to the plugin, independent of the import alias.
        if (plugin::handle(t)) return;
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
                if (!p.type.empty()) type(p.type);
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
        } else if (e.kind == E::Tuple) {
            for (auto& item : e.children)
                pattern(item, scope);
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
            if (!p.type.empty()) child.type(p.type);
            size_t index = size_t(&p - fn.params.data()), first = fn.params.size() - fn.defaults.size();
            if (index >= first) child.expression(fn.defaults[index - first], scope);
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
        for (auto& contract : o.derives)
            child.type(contract.text);
        for (auto& f : o.fields) {
            child.type(f.type);
            if (f.init) child.expression(*f.init, {});
        }
        for (auto& fn : o.methods)
            child.function(fn);
        if (o.constructor) child.function(*o.constructor);
        for (auto& v : o.variants)
            for (auto& p : v.params) {
                if (p.type.empty())
                    throw Diagnostic("", v.name.loc, "variant payload needs a type");
                child.type(p.type);
            }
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
std::string moduleLabel(std::string_view id) {
    id.remove_prefix(std::min(id.size(), std::string_view("$file").size()));
    id = id.substr(0, id.find("::"));
    auto split = id.find('$');
    if (split == id.npos) return std::string(id);
    auto decode = [](std::string_view text) {
        std::string out;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '$') {
                out += '/';
            } else if (text[i] == ':' && i + 2 < text.size()) {
                out += char(std::stoi(std::string(text.substr(i + 1, 2)), nullptr, 16));
                i += 2;
            } else
                out += text[i];
        }
        return out;
    };
    auto owner = id.substr(0, split);
    auto path = decode(id.substr(split + 1)) + ".rook";
    if (owner == ":sdk") return path + " in the SDK";
    if (owner.empty() || owner.starts_with(":r") || owner.starts_with(":p")) return path;
    return path + " in " + decode(owner);
}
std::pair<std::string, std::string> Compilation::distinct(const std::string& a,
                                                          const std::string& b) const {
    auto left = displayType(a), right = displayType(b);
    if (a == b || left != right) return {left, right};
    auto full = [&](const std::string& type) {
        auto text = displayType(type, true);
        // Only declarations of the entry file have no module in their name.
        return text == left ? text + " (" + moduleLabel(moduleIds.front()) + ")" : text;
    };
    return {full(a), full(b)};
}
void Compilation::fail(Loc loc, const std::string& message) const {
    constexpr std::string_view marker = "$ambiguous::", unknown = "unknown ";
    auto text = message;
    auto file = size_t(loc.file);
    if (auto at = text.find(marker); at != text.npos && file < ambiguous.size()) {
        auto name = text.substr(at + marker.size());
        name.erase(std::ranges::find_if(name, [](unsigned char ch) {
                       return !std::isalnum(ch) && ch != '_' && ch != '.';
                   }),
                   name.end());
        if (auto it = ambiguous[file].find(name); it != ambiguous[file].end())
            text = "'" + name + "' is ambiguous: " + it->second +
                   " declare it. Import one of them with 'as'";
    } else if (text.starts_with(unknown) && text.ends_with("'")) {
        auto name = text.substr(text.find('\'') + 1);
        name = baseName(name.substr(0, name.size() - 1));
        if (auto it = exporters.find(name); it != exporters.end() && !it->second.contains(loc.file))
            text += ". It is declared in " + moduleLabel(moduleIds.at(*it->second.begin())) +
                    ", import that module or qualify the name";
    }
    text = displayName(text);
    if (auto it = origins.find(loc.file); it != origins.end()) {
        if (auto place = it->second.source(loc)) {
            Diagnostic error(place->first, place->second, text);
            error.from = p.files.at(it->second.at.file);
            error.fromLoc = it->second.at;
            throw error;
        }
        text = it->second.explain(text, loc.line);
        loc = it->second.at;
    }
    throw Diagnostic(p.files.at(loc.file), loc, text);
}
Compilation::ImportScope Compilation::importScope(size_t module, size_t index) const {
    auto& m = modules[module];
    auto& imported = m.imports[index];
    auto& space = modules[imported.module].space;
    if (!imported.alias.empty()) return {imported.alias, imported.reexport};
    if (auto it = packageImports.find({int(module), index}); it != packageImports.end())
        return {it->second.alias, imported.reexport || (space.empty() && it->second.alias ==
                                                                             it->second.declaredName)};
    return {space, imported.reexport || space.empty() || space == m.space};
}
void Compilation::resolveModules() {
    std::vector<Symbols> symbols(modules.size());
    for (size_t i = 0; i < modules.size(); ++i) {
        auto& m = modules[i];
        const auto id = moduleIds[i] + "::";
        const bool project = moduleOwners[i].empty();
        // The entry file and the namespaces of the SDK keep their source names.
        const bool plain = project && (!i || (sdkOwned[i] && !m.space.empty()));
        auto ns = (plain ? "" : id) + prefix(m.space);
        auto bind = [&](Token& token, Access access, bool entry = false, bool external = false,
                        const std::string& component = "") {
            auto original = token.text;
            auto resolved = (access == Access::Private ? id : ns) + original;
            if (!component.empty())
                resolved = std::string(plugin::prefix) + component + "." + original;
            else if (external)
                resolved = original;
            else if (entry)
                resolved = "main";
            if (!symbols[i].local.emplace(original, resolved).second)
                fail(token.loc, "duplicate global '" + original + "'");
            if (access == Access::Public && (!i || original != "main")) {
                symbols[i].exported.emplace(original, resolved);
                exporters[original].insert(int(i));
            }
            token.text = resolved;
        };
        // An imported name must not replace a built-in one without a qualifier.
        auto check = [&](const Token& token, Access access) {
            if (i && project && m.space.empty() && access != Access::Private && reserved(token.text))
                fail(token.loc, "duplicate global '" + token.text + "'");
        };
        for (auto& macro : m.macros) {
            check(macro.name, macro.access);
            bind(macro.name, macro.access);
            auto& name = macro.name.text;
            if (!macros.emplace(name, &macro).second || name == "main" || name == "Coroutine" ||
                name == "Task" ||
                std::ranges::find(builtins(), name, &Builtin::name) != builtins().end())
                fail(macro.name.loc, "duplicate or reserved macro '" + name + "'");
        }
        for (auto& k : m.constants) {
            check(k.name, k.access);
            bind(k.name, k.access);
        }
        for (auto& obj : m.objects) {
            if (obj.generics.empty()) check(obj.name, obj.access);
            bind(obj.name, obj.access);
            if (obj.access == Access::Public)
                for (auto& variant : obj.variants)
                    exporters[variant.name.text].insert(int(i));
        }
        for (auto& fn : m.functions) {
            if (fn.generics.empty()) check(fn.name, fn.access);
            bind(fn.name, fn.access, i == 0 && fn.name.text == "main", fn.external, fn.plugin);
        }
        auto link = [&](Fn& fn) {
            if (!fn.asset || fn.asset->check.text.empty()) return;
            auto& check = fn.asset->check;
            auto it = symbols[i].local.find(check.text);
            if (it == symbols[i].local.end() ||
                std::ranges::find(m.functions, it->second, [](auto& f) { return f.name.text; }) ==
                    m.functions.end())
                fail(check.loc, "unknown function '" + check.text + "' in @asset");
            check.text = it->second;
        };
        for (auto& fn : m.functions)
            link(fn);
        for (auto& obj : m.objects) {
            for (auto& fn : obj.methods)
                link(fn);
            if (!obj.derivable) continue;
            auto it = symbols[i].local.find(obj.derivable->text);
            if (it == symbols[i].local.end())
                fail(obj.derivable->loc, "unknown function '" + obj.derivable->text + "' in @derivable");
            obj.derivable->text = it->second;
        }
    }
    for (bool grown = true; grown;) {
        grown = false;
        for (size_t i = 0; i < modules.size(); ++i)
            for (auto& imported : modules[i].imports)
                if (imported.reexport)
                    for (auto& [name, resolved] : Names(symbols[imported.module].exported))
                        grown |= symbols[i].exported.emplace(name, resolved).second;
    }
    for (size_t i = 0; i < modules.size(); ++i)
        for (auto& imported : modules[i].imports) {
            if (!imported.reexport) continue;
            for (auto& [name, resolved] : symbols[imported.module].exported) {
                auto own = symbols[i].local.find(name);
                if (own != symbols[i].local.end() && own->second != resolved)
                    fail(imported.path.loc, "public import of '" + name +
                                                "' conflicts with a declaration in this module");
                if (symbols[i].exported.at(name) != resolved)
                    fail(imported.path.loc, "public imports export different declarations of '" +
                                                name + "'");
            }
        }
    visible.resize(modules.size());
    ambiguous.resize(modules.size());
    qualifiers.resize(modules.size());
    for (size_t i = 0; i < modules.size(); ++i) {
        auto& m = modules[i];
        auto names = symbols[i].local;
        std::map<std::string, int> aliases, origin;
        const auto written = origins.find(int(i));
        // Generated code uses the names of its library, which was resolved before.
        if (written != origins.end()) {
            auto& scope = scopes.at(written->second.library);
            names.insert(scope.begin(), scope.end());
        }
        for (size_t j = 0; written == origins.end() && j < m.imports.size(); ++j) {
            auto& imported = m.imports[j];
            int id = imported.module;
            auto [qualifier, unqualified] = importScope(i, j);
            if ((!imported.alias.empty() || packageImports.contains({int(i), j})) &&
                !aliases.emplace(qualifier, id).second)
                fail(imported.path.loc, "duplicate import alias '" + qualifier + "'");
            auto add = [&](const std::string& name, const std::string& resolved) {
                auto [it, inserted] = names.emplace(name, resolved);
                if (inserted) {
                    origin.emplace(name, id);
                    return;
                }
                // A declaration of this module hides an imported one.
                auto prior = origin.find(name);
                if (it->second == resolved || prior == origin.end()) return;
                auto& both = ambiguous[i][name];
                if (both.empty()) both = moduleLabel(moduleIds[prior->second]);
                both += " and " + moduleLabel(moduleIds[id]);
                it->second = "$ambiguous::" + name;
            };
            for (auto& [name, resolved] : symbols[id].exported) {
                if (!qualifier.empty()) add(qualifier + "." + name, resolved);
                if (unqualified) add(name, resolved);
            }
        }
        for (auto& [name, resolved] : names)
            if (auto dot = name.rfind('.'); dot == name.npos)
                visible[i].insert(resolved);
            else
                qualifiers[i][name.substr(0, dot)].push_back(name.substr(dot + 1));
        Resolver{names}.module(m);
        if (std::ranges::any_of(m.objects, [](auto& obj) { return obj.derivable.has_value(); }) ||
            std::ranges::any_of(origins, [&](auto& item) { return item.second.library == int(i); }))
            scopes.emplace(int(i), std::move(names));
    }
}
} // namespace rook
