#include "members.hpp"
#include <algorithm>
#include <cctype>
#include <set>

namespace rook::cli {
namespace {
using K = SourceSymbol::Kind;
constexpr auto npos = std::string_view::npos;
bool word(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}
bool space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
size_t skip(std::string_view text, size_t at) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t'))
        ++at;
    return at;
}
size_t back(std::string_view text, size_t end) {
    while (end && space(text[end - 1]))
        --end;
    return end;
}
// The position of the bracket that opens what ends before `end`.
size_t opening(std::string_view text, size_t end) {
    int depth = 0;
    bool quoted = false;
    while (end--) {
        const char c = text[end];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == ')' || c == ']' || c == '}') ++depth;
        if ((c == '(' || c == '[' || c == '{') && !--depth) return end;
    }
    return npos;
}
// The position after the bracket that closes the one at `at`.
size_t closing(std::string_view text, size_t at) {
    int depth = 0;
    bool quoted = false;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '(' || c == '[' || c == '{') ++depth;
        if ((c == ')' || c == ']' || c == '}') && !--depth) return at + 1;
    }
    return text.size();
}
std::string readType(std::string_view text, size_t at) {
    at = skip(text, at);
    const auto start = at;
    int depth = 0;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '[' || c == '<' || c == '(')
            ++depth;
        else if (c == ']' || c == '>' || c == ')') {
            if (!depth--) break;
        } else if (!word(c) && c != '.' && c != '?' && !(depth && (c == ',' || c == ' ')))
            break;
    }
    return std::string(text.substr(start, at - start));
}
// A class without its module and type arguments. Arrays keep their brackets.
std::string plain(std::string type) {
    if (type.starts_with('[')) return type;
    type = type.substr(0, type.find('<'));
    return type.substr(type.rfind('.') + 1);
}
std::string result(const std::string& signature) {
    const auto open = signature.find('(');
    if (open == npos) return {};
    const auto arrow = signature.find("-> ", closing(signature, open));
    return arrow == npos ? "" : signature.substr(arrow + 3);
}
} // namespace

void Members::add(const SourceSymbol& s) {
    const auto full = s.prefix + s.name;
    if (s.kind == K::Class || s.kind == K::Struct || s.kind == K::Interface || s.kind == K::Enum) {
        results[full] = s.name;
        if (const auto at = s.signature.find(" extends "); at != npos)
            bases[s.name] = plain(readType(s.signature, at + 9));
        if (s.loc.file == 0 && !s.generated) classes[s.loc.line] = s.name;
    } else if (s.kind == K::Function) {
        results[full] = result(s.signature);
    } else if (s.kind == K::Constant) {
        const auto colon = s.signature.find(": ");
        if (colon != npos) constants[full] = s.signature.substr(colon + 2);
    } else if (s.kind == K::Field || s.kind == K::Method) {
        const auto owner = plain(s.prefix.substr(0, s.prefix.size() - 1));
        const auto colon = s.signature.find(": ");
        const auto type = s.kind == K::Method ? result(s.signature)
                          : colon == npos     ? ""
                                              : s.signature.substr(colon + 2);
        auto& list = owners[owner];
        if (std::ranges::none_of(list, [&](auto& item) { return item.name == s.name; }))
            list.push_back({s.name, s.signature, type, s.kind});
    }
}
std::string Members::enclosing(std::string_view text, size_t at) const {
    const auto line = int(std::ranges::count(text.substr(0, at), '\n')) + 1;
    auto it = classes.upper_bound(line);
    return it == classes.begin() ? "" : std::prev(it)->second;
}
std::string Members::member(std::string owner, const std::string& name) const {
    for (int i = 0; i < 32 && !owner.empty(); ++i) {
        if (auto it = owners.find(owner); it != owners.end())
            for (auto& item : it->second)
                if (item.name == name) return item.type;
        auto base = bases.find(owner);
        if (base == bases.end()) break;
        owner = base->second;
    }
    return {};
}
std::string Members::variable(std::string_view text, const std::string& name, size_t end,
                              int depth) const {
    for (auto at = text.rfind(name, end); at != npos; at = at ? text.rfind(name, at - 1) : npos) {
        const auto after = at + name.size();
        if ((at && (word(text[at - 1]) || text[at - 1] == '.')) ||
            (after < text.size() && word(text[after])) || after > end)
            continue;
        const auto next = skip(text, after);
        if (next >= text.size()) continue;
        if (text[next] == ':') return readType(text, next + 1);
        const auto previous = back(text, at);
        if (text[next] == '=' && next + 1 < text.size() && text[next + 1] != '=')
            return from(text, next + 1, depth);
        if (previous >= 3 && text.substr(previous - 3, 3) == "for" &&
            text.substr(next, 3) == "in ") {
            const auto list = from(text, next + 3, depth);
            return list.starts_with('[') ? list.substr(1, list.size() - 2) : "";
        }
    }
    return {};
}
std::string Members::from(std::string_view text, size_t start, int depth) const {
    auto at = start = skip(text, start);
    if (at >= text.size()) return {};
    if (text[at] == '"') return "String";
    if (text[at] == '[') {
        const auto first = from(text, at + 1, depth + 1);
        return "[" + first + "]";
    }
    if (std::isdigit(static_cast<unsigned char>(text[at]))) return {};
    while (at < text.size()) {
        if (word(text[at]) || text[at] == '.')
            ++at;
        else if (text[at] == '(' || text[at] == '[')
            at = closing(text, at);
        else if (text[at] == '<') {
            const auto close = text.find('>', at);
            if (close == npos || close + 1 >= text.size() || text[close + 1] != '(') break;
            at = close + 1;
        } else
            break;
    }
    return at == start ? "" : before(text, at, depth + 1);
}
std::string Members::before(std::string_view text, size_t end, int depth) const {
    end = back(text, end);
    if (!end || depth > 16) return {};
    if (text[end - 1] == '"') return "String";
    if (text[end - 1] == ']') {
        const auto open = opening(text, end);
        if (open == npos) return {};
        const auto list = before(text, open, depth + 1);
        return list.starts_with('[') ? list.substr(1, list.size() - 2) : "";
    }
    const bool call = text[end - 1] == ')';
    if (call) {
        end = opening(text, end);
        if (end == npos) return {};
        if (end && text[end - 1] == '>') {
            end = text.rfind('<', end);
            if (end == npos) return {};
        }
    }
    auto start = end;
    while (start && word(text[start - 1]))
        --start;
    const std::string name(text.substr(start, end - start));
    if (name.empty()) return {};
    auto look = [&](const std::string& full) -> const std::string* {
        auto& known = call ? results : constants;
        const auto it = known.find(full);
        return it == known.end() ? nullptr : &it->second;
    };
    if (start && text[start - 1] == '.') {
        auto first = start - 1;
        while (first && (word(text[first - 1]) || text[first - 1] == '.'))
            --first;
        if (auto* type = look(std::string(text.substr(first, end - first)))) return *type;
        return member(plain(before(text, start - 1, depth + 1)), name);
    }
    if (name == "this" || name == "super") {
        const auto owner = enclosing(text, end);
        const auto base = bases.find(owner);
        return name == "this" ? owner : base == bases.end() ? "" : base->second;
    }
    if (auto* type = look(name)) return *type;
    return call ? "" : variable(text, name, start, depth);
}
std::vector<Members::Member> Members::of(std::string_view text, size_t end) const {
    const auto type = before(text, end, 0);
    if (type == "String") return {{"length", "length: Int", "Int", K::Field}};
    if (type.starts_with('[')) {
        const auto item = type.substr(1, type.size() - 2);
        return {{"length", "length: Int", "Int", K::Field},
                {"push", "push(value: " + item + ")", "Void", K::Method},
                {"pop", "pop() -> " + item, item, K::Method},
                {"remove", "remove(index: Int) -> " + item, item, K::Method},
                {"clear", "clear()", "Void", K::Method}};
    }
    std::vector<Member> found;
    std::set<std::string> seen;
    const auto inside = enclosing(text, end);
    bool own = false;
    for (auto owner = inside; !owner.empty() && !own;) {
        own = owner == plain(type);
        const auto base = bases.find(owner);
        owner = base == bases.end() ? "" : base->second;
    }
    auto owner = plain(type);
    for (int i = 0; i < 32 && !owner.empty(); ++i) {
        if (auto it = owners.find(owner); it != owners.end())
            for (auto& item : it->second) {
                const bool hidden = item.signature.starts_with("private ")     ? owner != inside
                                    : item.signature.starts_with("protected ") ? !own
                                                                               : false;
                if (!hidden && seen.insert(item.name).second) found.push_back(item);
            }
        auto base = bases.find(owner);
        if (base == bases.end()) break;
        owner = base->second;
    }
    return found;
}
} // namespace rook::cli
