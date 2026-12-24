#include "compiler.hpp"

namespace rook {
namespace {
using namespace ast;

// Length prefixes keep the encoding unambiguous. Source locations are left
// out, so moving a lambda within a file does not change its identity.
struct Writer {
    std::string out;
    void text(const std::string& s) { out += std::to_string(s.size()) + ":" + s; }
    void slots(const std::vector<Slot>& slots) {
        out += "(";
        for (auto& slot : slots) {
            text(slot.type);
            text(slot.name);
        }
        out += ")";
    }
    void token(const Token& t) {
        out += std::to_string(int(t.kind)) + ",";
        text(t.text);
    }
    void expression(const Expr& e) {
        out += "e" + std::to_string(int(e.kind)) + ",";
        token(e.token);
        slots(e.params);
        text(e.result);
        out += "[";
        for (auto& child : e.children)
            expression(child);
        out += "]";
        statements(e.body);
    }
    void statements(const std::vector<Stmt>& body) {
        out += "{";
        for (auto& s : body) {
            out += (s.mut ? "m" : "s") + std::to_string(int(s.kind)) + ",";
            token(s.token);
            text(s.name);
            text(s.type);
            out += "[";
            for (auto& e : s.exprs)
                expression(e);
            out += "]";
            statements(s.body);
            statements(s.other);
        }
        out += "}";
    }
};
std::string display(std::string scope, const SourceIdentity& identity) {
    while (scope.starts_with("$lambda")) {
        auto outer = identity.closures.find(scope.substr(0, scope.find('.')));
        if (outer == identity.closures.end()) break;
        scope = outer->second.scope;
    }
    return scope.find('<') == scope.npos ? displayType(scope) : scope;
}
} // namespace

std::string closureCode(const Object& closure) {
    Writer w;
    for (auto& field : closure.fields) {
        w.text(field.name.text);
        w.text(field.type);
    }
    auto& fn = closure.methods.front();
    w.slots(fn.params);
    w.text(fn.result);
    w.statements(fn.body);
    return std::move(w.out);
}
void Compilation::identify(SourceIdentity& identity) const {
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i]->flavor != Flavor::Enum) continue;
        auto& variants = identity.enums[p.classes[i].name];
        for (auto& variant : objects[i]->variants) {
            Writer w;
            w.text(variant.name.text);
            w.slots(variant.params);
            variants.push_back(std::move(w.out));
        }
    }
    identity.closures = closures;
}

std::string reloadConflict(const SourceIdentity& running, const SourceIdentity& next) {
    for (auto& [name, variants] : running.enums) {
        auto it = next.enums.find(name);
        if (it != next.enums.end() && it->second != variants)
            return "enum " + displayType(name) + " variants changed, restart required";
    }
    // Closure classes are numbered in lowering order. Editing one body in place
    // is safe, but code that shows up under another number has moved there.
    std::set<std::string> replaced;
    for (auto& [name, closure] : running.closures) {
        auto it = next.closures.find(name);
        if (it != next.closures.end() && it->second.code != closure.code)
            replaced.insert(it->second.code);
    }
    for (auto& [name, closure] : running.closures) {
        auto it = next.closures.find(name);
        if (it == next.closures.end()) continue;
        if (it->second.scope != closure.scope ||
            (it->second.code != closure.code && replaced.contains(closure.code)))
            return "lambdas in " + display(closure.scope, running) +
                   " were reordered, restart required";
    }
    return {};
}
} // namespace rook
