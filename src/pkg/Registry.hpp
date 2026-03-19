#pragma once

#include "Locator.hpp"
#include <iosfwd>
#include <map>
#include <vector>

namespace rook::pkg {

struct Release {
    std::string name;
    Version version;
    std::string description;
    Locator source;
    std::string integrity;
    std::string spec() const { return source.formatManifestSpec(); }
};

class Registry {
    std::map<std::string, std::vector<Release>> packages;

  public:
    explicit Registry(const std::filesystem::path& index);
    explicit Registry(const std::string& text);
    void search(std::string_view query, std::ostream& out) const;
    const Release& resolve(std::string_view request) const;
};

} // namespace rook::pkg
