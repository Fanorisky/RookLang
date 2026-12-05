#pragma once
#include "ast.hpp"

namespace rook {
// The declarations of a program as written, without what functions do.
struct Outline {
    struct Import {
        std::string qualifier;
        bool direct;
    };
    struct Part {
        std::string path;
        ast::Module code{};
        // One for each import of the code.
        std::vector<Import> scopes{};
        // Written by a library for an annotation.
        bool generated = false;
    };
    // Methods that a library writes for a type.
    struct Derived {
        int part;
        std::string type;
        ast::Fn method;
    };
    std::vector<std::shared_ptr<const Part>> parts{};
    std::vector<Derived> derived{};
};
std::string parameters(const std::vector<Slot>& slots, bool generic = false,
                       const std::vector<ast::Expr>& defaults = {});
std::string signature(const ast::Fn& fn, const std::string& parent);
} // namespace rook
