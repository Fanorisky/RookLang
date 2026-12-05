#pragma once
#include "rook/compiler.hpp"

namespace rook {
// A name that may stand at a place, or what is known about one that does.
struct Hint {
    enum class Kind {
        Local,
        Field,
        Method,
        Function,
        Constructor,
        Constant,
        Class,
        Struct,
        Interface,
        Enum,
        Variant,
        Module,
        Keyword,
        Text
    };
    std::string name, detail;
    Kind kind = Kind::Text;
    // What to write if that is not the name.
    std::string text{};
    // The most likely ones have the lowest rank.
    int rank = 0;
    // Whether it takes arguments, and whether it may go without.
    bool call = false, empty = false;
    // The module that has to be imported first.
    std::string import{};
};
// What stands before the cursor.
struct Hints {
    std::vector<Hint> list{};
    // Behind a dot, the names of all others say nothing.
    bool member = false;
};
// The text to compile in place of a file with mistakes. It keeps only the imports.
std::string importsOf(const std::string& path, const std::string& source);
// Puts the declarations of the sources in place of those that were compiled.
std::shared_ptr<const Outline> refreshed(const Outline&,
                                         const std::map<std::string, std::string>& sources);

// Explains a place in a text that may have mistakes. The outline says what the imports hold.
class Scope {
  public:
    struct Module {
        std::string path, space;
    };
    // Modules that can be imported, as written behind `import`.
    using Modules = std::map<std::string, Module>;
    Scope(std::shared_ptr<const Outline>, const std::string& path, const std::string& text);
    ~Scope();
    Hints complete(size_t offset, const std::function<const Modules&()>& modules) const;
    // The name that ends at the offset.
    std::optional<Hint> explain(size_t offset) const;

  private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace rook
