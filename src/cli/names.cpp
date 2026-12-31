#include "names.hpp"
#include "../source.hpp"
#include "../compiler/ast.hpp"
#include "project.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace rook::cli {
namespace {
bool word(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}
std::string contents(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
bool skipped(const std::string& name) {
    return name.starts_with(".") || name == "build" || name == "dist" || name == "out" ||
           name == "node_modules";
}
} // namespace

Names::Text::Text(std::string text) : value(std::move(text)) {
    for (size_t i = 0; i < value.size(); ++i)
        if (value[i] == '\n') lines.push_back(i + 1);
}
std::string_view Names::Text::line(int number) const {
    if (number < 1 || size_t(number) > lines.size()) return {};
    const auto start = lines[size_t(number) - 1];
    const auto end = size_t(number) < lines.size() ? lines[size_t(number)] - 1 : value.size();
    return std::string_view(value).substr(start, end - start);
}
std::string Names::textAt(const Place& place) const {
    auto it = texts.find(place.path);
    if (it == texts.end() || place.line <= 0) return {};
    const auto line = it->second.line(place.line);
    const auto start = size_t(place.column - 1);
    if (start >= line.size() || std::isdigit(static_cast<unsigned char>(line[start]))) return {};
    auto end = start;
    while (end < line.size() && word(line[end]))
        ++end;
    return std::string(line.substr(start, end - start));
}
Names::Place Names::nameAt(const Place& place) const {
    auto it = texts.find(place.path);
    if (it == texts.end()) return {};
    const auto line = it->second.line(place.line);
    auto start = std::min(size_t(std::max(0, place.column - 1)), line.size());
    while (start && word(line[start - 1]))
        --start;
    const Place found{place.path, place.line, int(start) + 1};
    return places.contains(found) ? found : Place{};
}
Names::Place Names::head(Place place) const {
    for (auto it = same.find(place); it != same.end(); it = same.find(place))
        place = it->second;
    return place;
}
std::set<Names::Place> Names::family(const Place& declaration) const {
    std::set<Place> all{declaration};
    const auto first = head(declaration);
    all.insert(first);
    for (auto& [place, _] : same)
        if (head(place) == first) all.insert(place);
    return all;
}
std::vector<Names::Place> Names::declared(const Place& place) const {
    auto it = places.find(place);
    if (it == places.end()) return {};
    auto& found = meaning(it->second);
    return {found.begin(), found.end()};
}
std::vector<Names::Use> Names::uses(const Place& place) const {
    std::set<Place> wanted;
    for (auto& declaration : declared(place))
        wanted.merge(family(declaration));
    std::vector<Use> out;
    for (auto& [use, found] : places)
        if (std::ranges::any_of(meaning(found), [&](auto& to) { return wanted.contains(to); }))
            out.push_back({use, wanted.contains(use)});
    return out;
}
void Names::add(const Program& program, const std::vector<NameUse>& found, const Overlay& changes,
                bool whole) {
    const auto placed = [&](Loc loc, const std::string& path) {
        return Place{path.empty() ? program.files.at(loc.file) : path, loc.line, loc.column};
    };
    const auto load = [&](const std::string& path) {
        if (texts.contains(path)) return;
        auto it = changes.find(path);
        texts[path] = Text(it == changes.end() ? contents(path) : it->second);
    };
    if (whole)
        for (auto& path : program.files)
            load(path);
    // Most places are uses of the few that declare something.
    using Key = std::tuple<int, int, int, std::string>;
    struct Known {
        Place place;
        std::string text;
    };
    std::map<Key, Known> seen;
    const auto known = [&](Loc loc, const std::string& path) -> const Known& {
        auto [it, missing] =
            seen.try_emplace({path.empty() ? loc.file : -1, loc.line, loc.column, path});
        if (missing) {
            it->second.place = placed(loc, path);
            load(it->second.place.path);
            it->second.text = textAt(it->second.place);
        }
        return it->second;
    };
    std::set<std::tuple<Key, Key, NameUse::Kind>> done;
    for (auto& use : found) {
        const auto files = int(program.files.size());
        if (!whole && use.loc.file && use.kind != NameUse::Kind::Same) continue;
        if (use.loc.file >= files || use.declared.file >= files ||
            !done.emplace(Key{use.loc.file, use.loc.line, use.loc.column, use.path},
                          Key{use.declared.file, use.declared.line, use.declared.column,
                              use.declaredPath},
                          use.kind)
                 .second)
            continue;
        if (use.kind == NameUse::Kind::Same) {
            if (const auto a = head(placed(use.loc, use.path)),
                b = head(placed(use.declared, use.declaredPath));
                a != b)
                same.emplace(a, b);
            continue;
        }
        const auto &from = known(use.loc, use.path),
                   &target = known(use.declared, use.declaredPath);
        // Code that the compiler wrote has no name in the source.
        if (from.text.empty() || from.text != target.text) continue;
        const auto &at = from.place, &to = target.place;
        switch (use.kind) {
        case NameUse::Kind::Named:
            places[at].named.insert(to);
            break;
        case NameUse::Kind::Typed:
            places[at].typed.insert(to);
            break;
        case NameUse::Kind::Same:
            break;
        case NameUse::Kind::Member:
            places[at].named.insert(to);
            members.insert(at);
            break;
        case NameUse::Kind::Fixed:
            reserved.insert(at);
            break;
        case NameUse::Kind::Data:
            data.insert(at);
            break;
        }
    }
}
bool Names::own(const std::string& path) const {
    const auto inside = fs::path(path).lexically_relative(root);
    if (inside.empty() || *inside.begin() == "..") return false;
    auto folder = root;
    for (const auto& part : inside.parent_path()) {
        folder /= part;
        // A package inside the project has its own.
        if (skipped(part.string()) || fs::exists(folder / "rook.json")) return false;
    }
    return true;
}
std::vector<fs::path> Names::files() const {
    std::vector<fs::path> found, folders{root};
    while (!folders.empty() && found.size() < 2000) {
        const auto folder = folders.back();
        folders.pop_back();
        std::error_code ec;
        for (auto& item : fs::directory_iterator(folder, ec)) {
            const auto name = item.path().filename().string();
            if (skipped(name) || item.is_symlink(ec)) continue;
            if (item.is_directory(ec)) {
                if (!fs::exists(item.path() / "rook.json")) folders.push_back(item.path());
            } else if (isSource(item.path()))
                found.push_back(fs::weakly_canonical(item.path()));
        }
    }
    std::ranges::sort(found);
    return found;
}
std::string Names::stamp(const fs::path& path, const Overlay& changes) const {
    if (auto it = changes.find(path); it != changes.end())
        return "text " + std::to_string(std::hash<std::string>{}(it->second)) + " " +
               std::to_string(it->second.size());
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    if (ec) return "gone";
    return "file " + std::to_string(static_cast<long long>(time.time_since_epoch().count()));
}
void Names::compileOne(const fs::path& path, const Overlay& changes) {
    auto proj = project(path);
    proj.opts.requireMain = false;
    proj.opts.overlay = [&](const fs::path& file) -> std::optional<std::string> {
        if (auto it = changes.find(file); it != changes.end()) return it->second;
        return std::nullopt;
    };
    std::vector<NameUse> found;
    proj.opts.name = [&](const NameUse& use) { found.push_back(use); };
    const auto program = compile(path, proj.opts);
    add(program, found, changes);
}
void Names::compileAll(const Overlay& changes) {
    overlay = changes;
    compileOne(first, changes);
    const auto attempt = [&](const fs::path& path) {
        try {
            compileOne(path, changes);
        } catch (const Diagnostic& e) {
            failed[path.string()] = label({e.path, e.loc.line, e.loc.column}) + ": " + e.message;
        } catch (const std::exception& e) {
            failed[path.string()] = e.what();
        }
    };
    if (entry != first) attempt(entry);
    // Files that the entry does not import, such as tests and other programs.
    for (auto& path : files())
        if (!texts.contains(path.string()) && !failed.contains(path.string())) attempt(path);
    for (auto& [path, _] : failed)
        if (!texts.contains(path)) {
            auto it = changes.find(path);
            texts[path] = Text(it == changes.end() ? contents(path) : it->second);
        }
}
void Names::read(const fs::path& file, const Overlay& changes) {
    if (!stamps.empty() && texts.contains(file.string())) {
        bool fresh = true;
        for (auto& [path, before] : stamps)
            if (stamp(path, changes) != before) fresh = false;
        if (fresh)
            for (auto& path : files())
                if (!stamps.contains(path.string())) fresh = false;
        if (fresh) return;
    }
    clear();
    const auto proj = project(file);
    root = fs::weakly_canonical(proj.root);
    first = entry = file;
    if (fs::is_regular_file(root / "rook.json")) try {
            entry = fs::weakly_canonical(project(root).entry);
        } catch (const std::exception&) {
        }
    // Most files belong to the entry. The rest starts with the file itself.
    try {
        first = entry;
        compileAll(changes);
    } catch (const std::exception&) {
        if (entry == file) throw;
    }
    if (!texts.contains(file.string()) || failed.contains(file.string())) {
        const auto keptRoot = root, keptEntry = entry;
        clear();
        root = keptRoot;
        entry = keptEntry;
        first = file;
        compileAll(changes);
    }
    for (auto& [path, _] : texts)
        stamps[path] = stamp(path, changes);
}
std::string Names::label(const Place& place) const {
    const auto inside = fs::path(place.path).lexically_relative(root);
    const auto name = inside.empty() || *inside.begin() == ".." ? fs::path(place.path) : inside;
    return name.generic_string() + ":" + std::to_string(place.line);
}
std::string Names::fixed(const Place& place) const {
    const auto found = declared(place);
    if (found.empty()) return "there is no name to change here";
    const auto name = textAt(place);
    for (auto& declaration : found)
        for (auto& one : family(declaration)) {
            if (!own(one.path))
                return "'" + name + "' belongs to " + fs::path(one.path).filename().string() +
                       ", which is not part of this project";
            if (reserved.contains(one))
                return "'" + name +
                       "' must keep its name, because the system or a library looks for it";
        }
    return {};
}
Names::Rename Names::rename(const Place& place, const std::string& name) const {
    Rename result;
    const auto refuse = [&](std::string problem) {
        result.edits.clear();
        result.problem = std::move(problem);
        return result;
    };
    if (auto problem = fixed(place); !problem.empty()) return refuse(problem);
    if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])) ||
        !std::ranges::all_of(name, word))
        return refuse("a name has letters, digits and '_', and starts with no digit");
    const auto old = textAt(place);
    if (name == old) return result;

    std::set<Place> wanted;
    for (auto& declaration : declared(place))
        wanted.merge(family(declaration));
    std::map<std::string, std::map<int, std::vector<int>>> changes;
    for (auto& [use, found] : places) {
        auto& to = meaning(found);
        const auto count =
            std::ranges::count_if(to, [&](auto& one) { return wanted.contains(one); });
        if (!count) continue;
        if (size_t(count) != to.size())
            for (auto& other : to)
                if (!wanted.contains(other))
                    return refuse(label(use) + " uses '" + old +
                                  "' for different types. Rename the one in " + label(other) +
                                  " too, or change that place first");
        if (!own(use.path))
            return refuse(label(use) + " uses this name and is not part of the project");
        result.edits.push_back({use, old.size()});
        changes[use.path][use.line].push_back(use.column);
    }

    // The project must still compile, and every name must still mean the same.
    auto next = overlay;
    for (auto& [path, lines] : changes) {
        std::string text;
        std::istringstream in(texts.at(path).value);
        int number = 0;
        const auto& before = texts.at(path).value;
        for (std::string line; std::getline(in, line);) {
            if (auto it = lines.find(++number); it != lines.end())
                for (auto column = it->second.rbegin(); column != it->second.rend(); ++column)
                    line.replace(size_t(*column - 1), old.size(), name);
            text += line;
            if (text.size() || !in.eof()) text += '\n';
        }
        if (!before.ends_with('\n') && !text.empty()) text.pop_back();
        next[fs::path(path)] = std::move(text);
    }
    const auto moved = [&](Place at) {
        if (auto file = changes.find(at.path); file != changes.end())
            if (auto line = file->second.find(at.line); line != file->second.end())
                at.column +=
                    int(std::ranges::count_if(line->second, [&](int c) { return c < at.column; })) *
                    (int(name.size()) - int(old.size()));
        return at;
    };
    Names after;
    after.root = root;
    after.entry = entry;
    after.first = first;
    try {
        after.compileAll(next);
    } catch (const Diagnostic& e) {
        if (!isSource(e.path))
            return refuse(label({e.path, e.loc.line, e.loc.column}) + " uses the name '" + old +
                          "' too. Change it there first");
        return refuse("the project would no longer compile, " +
                      label({e.path, e.loc.line, e.loc.column}) + ": " + e.message);
    } catch (const std::exception& e) {
        return refuse(std::string("the project would no longer compile: ") + e.what());
    }
    for (auto& [path, problem] : after.failed)
        if (!failed.contains(path))
            return refuse("the project would no longer compile, " + problem);
    for (auto& [use, found] : places) {
        auto it = after.places.find(moved(use));
        std::set<Place> expected;
        for (auto& to : meaning(found))
            expected.insert(moved(to));
        if (it == after.places.end() || meaning(it->second) != expected)
            return refuse("'" + textAt(use) + "' in " + label(use) + " would mean something else");
    }
    if (after.places.size() != places.size())
        return refuse("'" + name + "' already means something else here");

    // What nobody can decide without running it.
    const bool member =
        std::ranges::any_of(wanted, [&](auto& one) { return members.contains(one); });
    for (auto& [path, text] : texts) {
        if (!own(path) || !isSource(path) || (!member && !failed.contains(path))) continue;
        std::vector<ast::Token> tokens;
        try {
            tokens = ast::lex(path, 0, text.value);
        } catch (const std::exception&) {
            continue;
        }
        for (size_t i = 0; i + 1 < tokens.size(); ++i) {
            auto& token = tokens[i];
            const Place at{path, token.loc.line, token.loc.column};
            if (token.kind != ast::Kind::Id || token.text != old || places.contains(at) ||
                textAt(at) != old)
                continue;
            const bool dotted = i && tokens[i - 1].text == ".";
            if (!failed.contains(path) && !dotted) continue;
            result.notes.push_back(
                label(at) + " also says '" + old + "', but " +
                (failed.contains(path) ? "the file has errors" : "nothing uses that code yet") +
                ", so it stays");
        }
    }
    if (std::ranges::any_of(wanted, [&](auto& one) { return data.contains(one); }))
        result.notes.push_back("data files such as JSON use the name '" + old +
                               "' too and stay as they are");
    return result;
}
} // namespace rook::cli
