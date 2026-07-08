#include "format.hpp"
#include <algorithm>
#include <string_view>

namespace rook {
namespace {
using namespace ast;
using Pieces = std::vector<Piece>;

std::string commentText(const Pieces& ps, size_t begin, size_t end) {
    std::string text;
    for (size_t i = begin; i < end; ++i) {
        auto line = ps[i].text.substr(3);
        if (line.starts_with(' ')) line.erase(0, 1);
        line.erase(line.find_last_not_of(" \t") + 1);
        text += line + '\n';
    }
    return text;
}

class Collector {
    const Pieces& ps;
    std::map<std::pair<int, int>, size_t> positions;

    enum class Until { Body, Line, Arrow, Variant };
    DocEntry entry(std::string kind, const Token& token, std::string name, Until until) const {
        auto at = positions.at({token.loc.line, token.loc.column});
        size_t begin = at;
        constexpr std::string_view modifiers[] = {
            "public", "protected", "async",    "coroutine", "fn",    "macro",
            "extern", "comptime",  "override", "operator",  "const", "var",
            "class",  "struct",    "enum",     "interface", "trait"};
        if (until != Until::Variant)
            while (begin && std::ranges::find(modifiers, ps[begin - 1].text) != std::end(modifiers))
                --begin;

        DocEntry result{std::move(kind), std::move(name), {}, {}, token.loc, {}};
        int depth = 0;
        const Piece* last = nullptr;
        for (size_t i = begin; i < ps.size(); ++i) {
            auto& p = ps[i];
            if (p.comment) continue;
            // A bound on a reserved name is a compiler check, not part of the API.
            if (p.text.starts_with("__rook_") ||
                (p.text == ":" && i + 1 < ps.size() && ps[i + 1].text.starts_with("__rook_")))
                continue;
            bool angle = p.role == Role::Angle;
            if (!depth && i > at) {
                if (p.text == ";" || p.text == "}" || (until == Until::Variant && p.text == ","))
                    break;
                if (p.text == "{" && until == Until::Body) break;
                if (p.text == "=>" && until == Until::Arrow) break;
                bool broken = p.breaks;
                for (size_t j = i; ps[j - 1].comment; --j)
                    broken |= ps[j - 1].breaks > 0;
                bool header = until == Until::Body && (p.text == "(" || p.role == Role::Angle);
                if (broken && !header && !continues(*last, p)) break;
            }
            bool close = p.text == ")" || p.text == "]" || p.text == "}" ||
                         (angle && p.text == ">");
            if (close) {
                --depth;
                if (last->text == ",") result.signature.pop_back();
            }
            if (last && spaced(*last, p)) result.signature += ' ';
            result.signature += p.text;
            if (p.text == "(" || p.text == "[" || p.text == "{" || (angle && p.text == "<"))
                ++depth;
            last = &p;
        }
        size_t first = begin;
        while (first > 1 && ps[first - 1].text == ")" && until == Until::Body) {
            size_t open = first - 1;
            while (open && ps[open].text != "(")
                --open;
            if (open < 2 || ps[open - 2].text != "@") break;
            first = begin = open - 2;
        }
        while (first && ps[first].breaks == 1 && ps[first - 1].text.starts_with("///") &&
               !ps[first - 1].text.starts_with("////"))
            --first;
        result.text = commentText(ps, first, begin);
        return result;
    }
    static std::string methodName(const Fn& fn) {
        auto& name = fn.name.text;
        for (std::string_view prefix : {"$unary", "$binary"})
            if (name.starts_with(prefix)) return "operator " + name.substr(prefix.size());
        return name;
    }
    DocEntry object(const Object& obj) const {
        constexpr const char* kinds[] = {"class", "struct", "enum", "interface", "trait"};
        auto result = entry(kinds[int(obj.flavor)], obj.name, obj.name.text, Until::Body);
        auto& members = result.members;
        for (auto& v : obj.variants)
            members.push_back(entry("variant", v.name, v.name.text, Until::Variant));
        for (auto& f : obj.fields)
            if (f.access != Access::Private)
                members.push_back(entry("field", f.name, f.name.text, Until::Line));
        if (obj.constructor && obj.constructor->access != Access::Private)
            members.push_back(
                entry("constructor", obj.constructor->name, "constructor", Until::Body));
        for (auto& fn : obj.methods)
            if (fn.access != Access::Private)
                members.push_back(entry("method", fn.name, methodName(fn), Until::Body));
        return result;
    }

  public:
    explicit Collector(const Pieces& ps) : ps(ps) {
        for (size_t i = 0; i < ps.size(); ++i)
            positions[{ps[i].loc.line, ps[i].loc.column}] = i;
    }
    DocModule module(const Module& m) const {
        DocModule result;
        result.space = m.space;
        size_t end = 0;
        while (end < ps.size() && ps[end].text.starts_with("//!"))
            ++end;
        result.text = commentText(ps, 0, end);
        auto& entries = result.entries;
        for (auto& c : m.constants)
            if (c.access == Access::Public && !c.name.text.starts_with("$"))
                entries.push_back(entry("constant", c.name, c.name.text, Until::Line));
        for (auto& obj : m.objects)
            if (obj.access == Access::Public) entries.push_back(object(obj));
        for (auto& fn : m.functions)
            if (fn.access == Access::Public)
                entries.push_back(entry("function", fn.name, fn.name.text, Until::Body));
        for (auto& macro : m.macros)
            if (macro.access == Access::Public)
                entries.push_back(entry("macro", macro.name, macro.name.text, Until::Arrow));
        std::ranges::stable_sort(entries, {}, [](auto& e) { return e.loc.line; });
        return result;
    }
};
} // namespace

DocModule document(const std::string& path, const std::string& source) {
    Roles roles;
    auto module = parse(path, 0, source, false, &roles);
    auto ps = pieces(path, source, roles);
    return Collector(ps).module(module);
}
} // namespace rook
