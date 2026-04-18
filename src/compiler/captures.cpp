#include "compiler.hpp"

namespace rook {
namespace {
using namespace ast;
using Scope = std::map<std::string, const Stmt*>;
using Names = std::set<std::string>;

// Compute free names from the inside out. A mutable declaration needs one
// shared cell only if some descendant function actually refers to it.
struct Analysis {
    Captures result;
    void pattern(const Expr& pat, Scope& locals) {
        if (pat.kind == E::Name) locals[pat.token.text] = nullptr;
        if (pat.kind == E::Call)
            for (size_t j = 1; j < pat.children.size(); ++j)
                pattern(pat.children[j], locals);
        if (pat.kind == E::Tuple)
            for (auto& item : pat.children)
                pattern(item, locals);
    }
    void expression(const Expr& e, const Scope& locals, Names& free) {
        if (e.kind == E::Name) {
            // super selects the lexical parent implementation on the same receiver.
            auto name = e.token.text == "super" ? "this" : e.token.text;
            if (!locals.contains(name)) free.insert(name);
        }
        if (e.kind == E::Lambda) {
            auto& child = result.names[&e];
            Scope params;
            for (auto& p : e.params)
                params[p.name] = nullptr;
            statements(e.body, std::move(params), child);
            for (auto& name : child) {
                auto found = locals.find(name);
                if (found == locals.end())
                    free.insert(name);
                else if (found->second && found->second->mut)
                    result.cells.insert(found->second);
            }
            return;
        }
        if (e.kind == E::Arm) {
            auto scope = locals;
            pattern(e.children.front(), scope);
            for (size_t i = 1; i < e.children.size(); ++i)
                expression(e.children[i], scope, free);
            return;
        }
        for (auto& sub : e.children)
            expression(sub, locals, free);
        if (!e.body.empty()) statements(e.body, locals, free);
    }
    void statements(const std::vector<Stmt>& body, Scope locals, Names& free) {
        for (auto& s : body) {
            for (auto& e : s.exprs)
                expression(e, locals, free);
            if (s.kind == S::Decl) locals[s.name] = &s;
            if (!s.body.empty()) {
                auto scope = locals;
                if (s.kind == S::For) scope[s.name] = nullptr;
                statements(s.body, std::move(scope), free);
            }
            if (!s.other.empty()) statements(s.other, locals, free);
        }
    }
};
} // namespace

Captures analyzeCaptures(const ast::Fn* fn, const ast::Expr* init) {
    Analysis analysis;
    Names free;
    if (init) analysis.expression(*init, {}, free);
    if (fn) analysis.statements(fn->body, {}, free);
    return std::move(analysis.result);
}
} // namespace rook
