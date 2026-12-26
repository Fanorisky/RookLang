#include "format.hpp"
#include <algorithm>
#include <string_view>

namespace rook {
namespace ast {
namespace {
bool among(std::string_view text, std::initializer_list<std::string_view> list) {
    return std::ranges::find(list, text) != list.end();
}
bool word(const Piece& p) {
    return !p.comment && (std::isalnum(static_cast<unsigned char>(p.text[0])) || p.text[0] == '_');
}
bool opens(const Piece& p) {
    return among(p.text, {"(", "[", "{"}) || (p.role == Role::Angle && p.text == "<");
}
bool closes(const Piece& p) {
    return among(p.text, {")", "]", "}"}) || (p.role == Role::Angle && p.text == ">");
}
bool assigns(const Piece& p) {
    return p.role == Role::None &&
           among(p.text, {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="});
}
void trimRight(std::string& s) {
    s.erase(s.find_last_not_of(" \t\r\f\v") + 1);
}

// Put the braces of a block on their standard lines. An 'else' may follow a
// one-line block on its own line.
void arrange(std::vector<Piece>& ps) {
    for (size_t i = 1; i < ps.size(); ++i) {
        auto &prev = ps[i - 1], &p = ps[i];
        if (prev.comment) continue;
        if (p.text == "{") p.breaks = 0;
        if (opens(prev) && closes(p)) p.breaks = 0;
    }
    std::vector<std::pair<size_t, bool>> open;
    for (size_t i = 0; i < ps.size(); ++i) {
        auto& p = ps[i];
        bool multiline = p.breaks || (p.comment && p.text.find('\n') != p.text.npos);
        if (multiline && !open.empty()) open.back().second = true;
        if (p.text == "{")
            open.push_back({i, false});
        else if (p.text == "}") {
            auto [start, split] = open.back();
            open.pop_back();
            if (!split) continue;
            if (!open.empty()) open.back().second = true;
            p.breaks = std::max(p.breaks, 1);
            auto& first = ps[start + 1];
            if (!first.lineComment()) first.breaks = std::max(first.breaks, 1);
        }
    }
    for (size_t i = 1; i < ps.size(); ++i)
        if (ps[i].text == "else" && ps[i - 1].text == "}")
            ps[i].breaks = ps[i - 1].breaks ? 0 : std::min(ps[i].breaks, 1);
    for (size_t i = 0; i < ps.size(); ++i)
        if (!i)
            ps[i].breaks = 0;
        else if (opens(ps[i - 1]) || closes(ps[i]))
            ps[i].breaks = std::min(ps[i].breaks, 1);
}

// In 'nested.0 .1' the space keeps the tuple elements from reading as one number.
bool splitsNumber(const std::vector<Piece>& ps, size_t dot) {
    auto digit = [](const Piece& p) { return std::isdigit(static_cast<unsigned char>(p.text[0])); };
    return ps[dot].text == "." && digit(ps[dot - 1]) && dot + 1 < ps.size() && digit(ps[dot + 1]) &&
           ps[dot - 1].text.find('.') == std::string::npos;
}

std::string print(const std::vector<Piece>& ps) {
    struct Frame {
        char open;
        int indent; // Of the line that owns the bracket. The contents sit one level deeper.
        bool hanging = true; // The contents start on their own line.
        std::string head{};
        bool implements = false;
    };
    std::vector<Frame> frames{{'{', -1}};
    std::string out;
    int indent = 0;
    size_t code = 0; // The next piece that is not a comment.
    const Piece* last = nullptr;
    for (size_t i = 0; i < ps.size(); ++i) {
        auto& p = ps[i];
        bool fresh = !last || frames.back().head.empty();
        if (!i || p.breaks) {
            if (i) out.append(p.breaks, '\n');
            code = std::max(code, i);
            while (code < ps.size() && ps[code].comment)
                ++code;
            if (closes(p)) {
                size_t depth = 0;
                while (i + depth < ps.size() && closes(ps[i + depth]) &&
                       (!depth || !ps[i + depth].breaks))
                    ++depth;
                indent = frames[frames.size() - depth].indent;
            } else {
                bool more = last && code < ps.size() && !opens(*last) && !closes(ps[code]) &&
                            (continues(*last, ps[code]) ||
                             (last->text == "," && frames.back().implements));
                indent = frames.back().indent + 1 + (more && frames.back().hanging);
                fresh |= !more;
            }
            out.append(indent * 4, ' ');
        } else if (spaced(ps[i - 1], p) || splitsNumber(ps, i))
            out += ' ';

        if (p.comment) {
            // Move the later lines of a block comment along with its first one.
            int shift = int(out.size() - (out.rfind('\n') + 1)) - (p.loc.column - 1);
            size_t at = 0;
            for (;;) {
                auto end = p.text.find('\n', at);
                auto line = p.text.substr(at, end == p.text.npos ? end : end - at);
                if (at) {
                    auto lead = line.find_first_not_of(' ');
                    if (lead != line.npos && line[lead] != '\t') {
                        if (shift > 0)
                            line.insert(0, shift, ' ');
                        else
                            line.erase(0, std::min(lead, size_t(-shift)));
                    }
                }
                trimRight(line);
                out += line;
                if (end == p.text.npos) break;
                out += '\n';
                at = end + 1;
            }
            continue;
        }
        out += p.text;
        if (closes(p))
            frames.pop_back();
        else {
            auto& frame = frames.back();
            if (fresh) {
                frame.head = p.text;
                frame.implements = false;
            }
            if (p.text == "implements") frame.implements = true;
            if (p.text == ";") frame.head.clear();
        }
        if (opens(p)) {
            auto& frame = frames.back();
            // A wrapped header must not push its block to the right.
            bool block = p.text == "{" && frame.open == '{' &&
                         among(frame.head,
                               {"if", "while", "for", "match", "fn", "class", "struct", "enum",
                                "trait", "interface", "override", "operator", "constructor",
                                "async", "coroutine", "comptime", "extern", "public", "protected",
                                "private", "@"});
            if (p.text == "{") frame.implements = false;
            int owner = block ? frame.indent + 1 : indent;
            bool hanging = p.text == "{" || (i + 1 < ps.size() && ps[i + 1].breaks);
            frames.push_back({p.text[0], owner, hanging});
        }
        last = &p;
    }
    if (!out.empty()) out += '\n';
    return out;
}

// Everything the parser can see: tokens, the line breaks between them, and its reading.
std::vector<std::pair<std::string, bool>> meaning(const std::string& path,
                                                  const std::string& source, Roles& roles) {
    parse(path, 0, source, true, &roles);
    std::vector<std::pair<std::string, bool>> result;
    int line = 1;
    bool free = true;
    for (auto& t : lex(path, 0, source)) {
        bool brace = t.kind == Kind::Symbol && (t.text == "{" || t.text == "}");
        bool other = t.kind == Kind::Id && t.text == "else";
        bool empty = !result.empty() && t.kind == Kind::Symbol &&
                     ((result.back().first == "(" && t.text == ")") ||
                      (result.back().first == "[" && t.text == "]"));
        bool breaks = !free && !brace && !other && !empty && t.kind != Kind::End && t.loc.line != line;
        if (t.kind == Kind::Symbol && t.text == ">=") {
            result.push_back({">", breaks});
            result.push_back({"=", false});
        } else
            result.push_back({(t.kind == Kind::String ? "\"" : "") + t.text, breaks});
        free = t.kind == Kind::Symbol && t.text == "{";
        line = t.loc.line;
    }
    return result;
}
} // namespace

std::vector<Piece> pieces(const std::string& path, const std::string& source, const Roles& roles) {
    std::vector<Span> spans;
    lex(path, 0, source, &spans);
    std::vector<Piece> result;
    size_t end = 0;
    for (size_t i = 0; i < spans.size(); ++i) {
        auto span = spans[i];
        Piece p{source.substr(span.begin, span.end - span.begin), span.loc};
        p.comment = p.text.starts_with("//") || p.text.starts_with("/*");
        p.breaks = int(std::min<std::ptrdiff_t>(
            2, std::count(source.begin() + end, source.begin() + span.begin, '\n')));
        auto role = roles.find({p.loc.line, p.loc.column});
        if (role != roles.end()) p.role = role->second;
        end = span.end;
        if (p.text == ">=" && p.role == Role::Angle) {
            p.text = ">";
            result.push_back(p);
            ++p.loc.column;
            result.push_back({"=", p.loc});
            continue;
        }
        if (p.text == ">" && p.role != Role::Angle && i + 1 < spans.size() &&
            spans[i + 1].begin == end && source[end] == '>') {
            end = spans[++i].end;
            p.text = source.substr(span.begin, end - span.begin);
        }
        result.push_back(std::move(p));
    }
    return result;
}

bool spaced(const Piece& a, const Piece& b) {
    if (b.lineComment()) return true;
    if (among(a.text, {"(", "["}) || among(b.text, {")", "]", ",", ";", ":"})) return false;
    if (a.comment || b.comment) return true;
    if (a.text == "@") return false;
    if (a.text == "{") return b.text != "}";
    if (b.text == "?") return a.text == "?"; // Two marks in a row would read as '??'.
    if (among(a.text, {".", ".."}) || among(b.text, {".", ".."})) return false;
    if (a.role == Role::Unary || a.role == Role::Operator || b.role == Role::Postfix) return false;
    if (a.role == Role::Angle && (a.text == "<" || b.text == "(")) return false;
    if (b.role == Role::Angle) return false;
    if (b.text == "(" && word(a))
        return among(a.text, {"let", "var", "const", "if", "else", "while", "for", "in", "return",
                              "yield", "match", "await", "extends", "implements"});
    return true;
}

bool continues(const Piece& prev, const Piece& next) {
    if (among(prev.text, {"return", "extends", "implements", ".", "..", "->", "=>", ":", "in"}) ||
        prev.role == Role::Binary || prev.role == Role::Unary || assigns(prev))
        return true;
    return among(next.text, {"extends", "implements", ".", "..", "->", "=>", ":", ","}) ||
           next.role == Role::Binary || next.role == Role::Postfix || assigns(next);
}
} // namespace ast

std::string format(const std::string& path, const std::string& source) {
    std::string text;
    auto newline = source.find('\n');
    const bool crlf = newline != source.npos && newline && source[newline - 1] == '\r';
    for (size_t i = 0; i < source.size(); ++i)
        if (source[i] != '\r' || i + 1 == source.size() || source[i + 1] != '\n') text += source[i];

    ast::Roles before, after;
    auto original = ast::meaning(path, text, before);
    auto ps = ast::pieces(path, text, before);
    ast::arrange(ps);
    auto result = ast::print(ps);
    auto same = [](auto& a, auto& b) { return a.second == b.second; };
    if (ast::meaning(path, result, after) != original || before.size() != after.size() ||
        !std::ranges::equal(before, after, same))
        throw std::runtime_error(path + ": the formatter would change this program, file unchanged");
    if (!crlf) return result;
    text.clear();
    for (char c : result) {
        if (c == '\n') text += '\r';
        text += c;
    }
    return text;
}
} // namespace rook
