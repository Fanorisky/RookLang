#pragma once
#include "rook/compiler.hpp"
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace rook::cli {
// Which declaration every name of a project belongs to.
class Names {
  public:
    using Overlay = std::map<fs::path, std::string>;
    struct Place {
        std::string path;
        // Both count from 1. The column counts bytes.
        int line = 0, column = 0;
        auto operator<=>(const Place&) const = default;
    };
    struct Use {
        Place place;
        bool declaration;
    };
    struct Edit {
        Place place;
        size_t length;
    };
    struct Rename {
        std::vector<Edit> edits;
        // What a person should look at.
        std::vector<std::string> notes;
        std::string problem;
    };

    // Compiles all files of the project that holds `file`. Throws a Diagnostic if its entry
    // or `file` does not compile.
    void read(const fs::path& file, const Overlay&);
    // Takes over what one compilation found, or only the names written in its first file.
    void add(const Program&, const std::vector<NameUse>&, const Overlay&, bool whole = true);
    void clear() { *this = {}; }

    // The declaration that the name at a place belongs to.
    std::vector<Place> declared(const Place&) const;
    std::vector<Use> uses(const Place&) const;
    // The start of the name at a place, or a place without a line.
    Place nameAt(const Place&) const;
    std::string textAt(const Place&) const;
    // Explains why the name cannot change, or returns an empty string.
    std::string fixed(const Place&) const;
    Rename rename(const Place&, const std::string& name) const;

  private:
    struct Meaning {
        std::set<Place> named, typed;
    };
    std::map<Place, Meaning> places;
    std::map<Place, Place> same;
    std::set<Place> members, reserved, data;
    // The texts of the project that were read, and the files that do not compile.
    struct Text {
        std::string value;
        // Where each line starts.
        std::vector<size_t> lines{0};
        Text() = default;
        explicit Text(std::string);
        std::string_view line(int number) const;
    };
    std::map<std::string, Text> texts;
    std::map<std::string, std::string> failed;
    std::map<std::string, std::string> stamps;
    fs::path root, entry, first;
    Overlay overlay;

    static const std::set<Place>& meaning(const Meaning& m) {
        return m.typed.empty() ? m.named : m.typed;
    }
    Place head(Place) const;
    std::set<Place> family(const Place&) const;
    bool own(const std::string& path) const;
    std::string label(const Place&) const;
    std::vector<fs::path> files() const;
    std::string stamp(const fs::path&, const Overlay&) const;
    void compileAll(const Overlay&);
    void compileOne(const fs::path&, const Overlay&);
};
} // namespace rook::cli
