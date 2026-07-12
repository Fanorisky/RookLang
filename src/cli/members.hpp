#pragma once
#include "rook/compiler.hpp"
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rook::cli {
// Finds what may follow a dot in a file, also while its code does not compile.
class Members {
  public:
    struct Member {
        std::string name, signature, type;
        SourceSymbol::Kind kind;
    };
    void add(const SourceSymbol&);
    // The members of the expression that ends at the offset, or none if its type is unknown.
    std::vector<Member> of(std::string_view text, size_t end) const;

  private:
    std::map<std::string, std::vector<Member>> owners;
    std::map<std::string, std::string> bases;
    // What a call of a name returns. A class returns itself.
    std::map<std::string, std::string> results;
    std::map<std::string, std::string> constants;
    // The classes of the edited file with their first lines.
    std::map<int, std::string> classes;

    std::string enclosing(std::string_view text, size_t at) const;
    std::string member(std::string owner, const std::string& name) const;
    std::string before(std::string_view text, size_t end, int depth) const;
    std::string from(std::string_view text, size_t start, int depth) const;
    std::string variable(std::string_view text, const std::string& name, size_t end,
                         int depth) const;
};
} // namespace rook::cli
