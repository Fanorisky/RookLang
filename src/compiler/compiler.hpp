#pragma once
#include "ast.hpp"
#include <map>
#include <unordered_map>

namespace rook {
struct Compilation {
    Program p;
    std::vector<ast::Module> modules;
    std::vector<const ast::Object*> objects;
    std::vector<std::vector<int>> defaults;
    struct Member {
        int owner;
        ast::Access access;
    };
    std::vector<std::vector<Member>> fieldAccess;
    std::vector<int> state, constructors, copies, equals;
    void structHelpers(int id, int depth = 0);
    std::map<std::string, int> globals, externals;
    std::unordered_map<std::string, int> strings;
    // Ordinary functions reference the parsed tree. Defaults run in isolation.
    struct Body {
        const ast::Fn* fn = nullptr;
        const ast::Expr* init = nullptr;
        int owner = -1;
    };
    std::vector<Body> bodies;

    [[noreturn]] void fail(Loc loc, const std::string& message) const {
        throw Diagnostic(p.files.at(loc.file), loc, message);
    }
    void checkType(std::string t, Loc loc) const;
    int method(int cls, const std::string& name) const;
    int field(int cls, const std::string& name) const;
    int declare(const ast::Fn& f, int owner = -1);
    int registerObject(const ast::Object& obj);
    void contracts(int id, int depth);
    void layout(int i, int depth = 0);
    void resolveModules();
    void link(bool requireMain);
    void lower(int index);
};
} // namespace rook
