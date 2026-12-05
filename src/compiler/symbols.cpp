#include "compiler.hpp"

namespace rook {
namespace {
using namespace ast;
using K = SourceSymbol::Kind;
std::string literal(const Expr& e) {
    auto& text = e.token.text;
    if (e.kind == E::String)
        return text.size() > 24 || text.find_first_of("\"\\$\n\r\t") != text.npos
                   ? "..."
                   : "\"" + text + "\"";
    if (e.kind == E::Unary && e.children[0].children.empty()) return text + literal(e.children[0]);
    bool simple = e.children.empty() && e.kind != E::Array && e.kind != E::Lambda;
    return simple && !text.starts_with("$") ? text : "...";
}
} // namespace
std::string parameters(const std::vector<Slot>& slots, bool generic,
                       const std::vector<Expr>& defaults) {
    std::string out;
    size_t first = slots.size() - defaults.size();
    for (size_t i = 0; i < slots.size(); ++i) {
        auto& slot = slots[i];
        if (!out.empty()) out += ", ";
        out += slot.name;
        if (!slot.type.empty() && !slot.type.starts_with("__rook_"))
            out += ": " + displayType(slot.type);
        if (i >= first) out += " = " + literal(defaults[i - first]);
    }
    if (generic) return out.empty() ? "" : "<" + out + ">";
    return "(" + out + ")";
}
namespace {
std::string visibility(Access access) {
    if (access == Access::Private) return "private ";
    if (access == Access::Protected) return "protected ";
    return "";
}
} // namespace
std::string signature(const Fn& fn, const std::string& parent) {
    auto ret = displayType(fn.result);
    std::string head = "fn ";
    if (fn.async) {
        head = "async fn ";
        ret = ret.substr(5, ret.size() - 6);
    } else if (fn.coroutine) {
        head = "coroutine fn ";
        ret = ret.substr(10, ret.size() - 11);
    } else if (fn.compileOnly)
        head = "comptime fn ";
    else if (!fn.plugin.empty())
        head = "extern plugin \"" + fn.plugin + "\" fn ";
    else if (fn.external)
        head = "extern fn ";
    else if (fn.overrideMethod)
        head = "override fn ";
    return head + parent + fn.name.text + parameters(fn.generics, true) +
           parameters(fn.params, false, fn.defaults) + " -> " + ret;
}
Outline Compilation::outlined() const {
    Outline result;
    for (size_t i = 0; i < modules.size(); ++i) {
        auto part = std::make_shared<Outline::Part>();
        part->path = p.files[i];
        part->generated = origins.contains(int(i));
        auto& m = modules[i];
        auto& code = part->code;
        code.space = m.space;
        code.imports = m.imports;
        code.constants = m.constants;
        for (size_t j = 0; j < m.imports.size(); ++j) {
            auto [qualifier, direct] = importScope(i, j);
            part->scopes.push_back({qualifier, direct});
        }
        for (auto& macro : m.macros)
            code.macros.push_back({macro.name, macro.access, macro.params, {E::Int, {}, {}}});
        // Without the bodies, which nothing here reads.
        auto head = [](const Fn& fn) {
            Fn copy{};
            copy.name = fn.name;
            copy.generics = fn.generics;
            copy.params = fn.params;
            copy.defaults = fn.defaults;
            copy.result = fn.result;
            copy.access = fn.access;
            copy.testName = fn.testName;
            copy.plugin = fn.plugin;
            copy.coroutine = fn.coroutine;
            copy.async = fn.async;
            copy.compileOnly = fn.compileOnly;
            copy.overrideMethod = fn.overrideMethod;
            copy.external = fn.external;
            copy.required = fn.required;
            return copy;
        };
        for (auto& fn : m.functions)
            code.functions.push_back(head(fn));
        for (auto& obj : m.objects) {
            Object copy{};
            copy.flavor = obj.flavor;
            copy.access = obj.access;
            copy.name = obj.name;
            copy.generics = obj.generics;
            copy.base = obj.base;
            copy.implements = obj.implements;
            copy.fields = obj.fields;
            copy.variants = obj.variants;
            for (auto& fn : obj.methods)
                copy.methods.push_back(head(fn));
            if (obj.constructor) copy.constructor = head(*obj.constructor);
            code.objects.push_back(std::move(copy));
        }
        result.parts.push_back(std::move(part));
    }
    return result;
}

void Compilation::describeMethod(const Object& object, const Fn& fn,
                                 const std::function<void(const SourceSymbol&)>& report) const {
    const auto parent = displayType(object.name.text) + ".";
    report({K::Method, fn.name.text, parent, signature(fn, parent), origins.at(fn.name.loc.file).at,
            false, true});
}
// Describe declarations before the resolver replaces source names and the
// lowerer generates specializations, helper methods and anonymous classes.
void Compilation::describe(const std::function<void(const SourceSymbol&)>& report) const {
    const auto& root = modules.front();
    std::map<int, std::set<std::string>> prefixes;
    // A public import passes the prefix on to the modules it exports.
    auto reach = [&](auto& self, int module, const std::string& prefix) -> void {
        if (!prefixes[module].insert(prefix).second) return;
        for (auto& imported : modules[module].imports)
            if (imported.reexport) self(self, imported.module, prefix);
    };
    reach(reach, 0, "");
    for (size_t j = 0; j < root.imports.size(); ++j) {
        auto [qualifier, unqualified] = importScope(0, j);
        if (unqualified)
            reach(reach, root.imports[j].module, "");
        else
            reach(reach, root.imports[j].module, qualifier + ".");
    }
    for (size_t i = 0; i < modules.size(); ++i) {
        auto& m = modules[i];
        for (auto& prefix : prefixes[int(i)]) {
            auto add = [&](const Token& name, Access access, K kind, const std::string& sig,
                           const std::string& parent = "", bool asset = false) {
                if ((i && access != Access::Public) || name.text.starts_with("$")) return;
                auto written = origins.find(int(i));
                report({kind, name.text, prefix + parent, visibility(access) + sig,
                        written == origins.end() ? name.loc : written->second.at, asset,
                        written != origins.end()});
            };
            auto function = [&](const Fn& fn, const std::string& parent = "") {
                auto sig = signature(fn, parent);
                add(fn.name, fn.access, parent.empty() ? K::Function : K::Method, sig, parent,
                    fn.asset.has_value());
            };
            for (auto& fn : m.functions)
                function(fn);
            for (auto& macro : m.macros) {
                std::string args;
                for (auto& name : macro.params) {
                    if (!args.empty()) args += ", ";
                    args += name;
                }
                add(macro.name, macro.access, K::Function,
                    "macro fn " + macro.name.text + "(" + args + ")");
            }
            for (auto& k : m.constants) {
                auto annotation = k.type.empty() ? "" : ": " + displayType(k.type);
                add(k.name, k.access, K::Constant, "const " + k.name.text + annotation);
            }
            for (auto& obj : m.objects) {
                if (i && obj.access != Access::Public) continue;
                std::string head = "class ";
                auto kind = K::Class;
                switch (obj.flavor) {
                case Flavor::Struct:
                    head = "struct ";
                    kind = K::Struct;
                    break;
                case Flavor::Enum:
                    head = "enum ";
                    kind = K::Enum;
                    break;
                case Flavor::Interface:
                    head = "interface ";
                    kind = K::Interface;
                    break;
                case Flavor::Trait:
                    head = "trait ";
                    kind = K::Interface;
                    break;
                case Flavor::Class:
                    break;
                }
                auto sig = head + obj.name.text + parameters(obj.generics, true);
                if (!obj.base.empty()) sig += " extends " + displayType(obj.base);
                for (size_t j = 0; j < obj.implements.size(); ++j)
                    sig += (j ? ", " : " implements ") + displayType(obj.implements[j]);
                add(obj.name, obj.access, kind, sig);
                if (obj.constructor)
                    add(obj.name, obj.access, K::Constructor,
                        obj.name.text +
                            parameters(obj.constructor->params, false, obj.constructor->defaults));
                else if ((obj.flavor == Flavor::Class || obj.flavor == Flavor::Struct) &&
                         obj.base.empty()) {
                    std::string list;
                    for (auto& f : obj.fields)
                        list += (list.empty() ? "" : ", ") + f.name.text +
                                (f.type.empty() ? "" : ": " + displayType(f.type)) +
                                (f.init ? " = " + literal(*f.init) : "");
                    add(obj.name, obj.access, K::Constructor, obj.name.text + "(" + list + ")");
                }
                auto parent = obj.name.text + ".";
                for (auto& fn : obj.methods)
                    function(fn, parent);
                for (auto& f : obj.fields)
                    add(f.name, f.access, K::Field,
                        "var " + parent + f.name.text +
                            (f.type.empty() ? "" : ": " + displayType(f.type)),
                        parent);
                for (auto& v : obj.variants)
                    add(v.name, Access::Public, K::Variant,
                        parent + v.name.text + (v.params.empty() ? "" : parameters(v.params)),
                        parent);
            }
        }
    }
}
} // namespace rook
