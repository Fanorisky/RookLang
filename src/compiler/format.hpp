#pragma once
#include "ast.hpp"

namespace rook::ast {
struct Piece {
    std::string text;
    Loc loc;
    Role role = Role::None;
    int breaks = 0; // Newlines before the piece, at most two.
    bool comment = false;
    bool lineComment() const { return comment && text[1] == '/'; }
};
std::vector<Piece> pieces(const std::string& path, const std::string& source, const Roles& roles);
bool spaced(const Piece& left, const Piece& right);
// Whether a line that starts with next continues the statement that prev is part of.
bool continues(const Piece& prev, const Piece& next);
} // namespace rook::ast
