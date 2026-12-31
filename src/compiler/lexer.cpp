#include "ast.hpp"
#include <cctype>
#include <string_view>

namespace rook::ast {
std::vector<Token> lex(const std::string& path, int file, const std::string& s,
                       std::vector<Span>* spans, Inside* end) {
    std::vector<Token> tokens;
    // Each interpolation is lowered to a grouped string concatenation. Only
    // braces in the expression count; quotes and comments use normal lexing.
    struct Splice {
        Loc start;
        int depth;
    };
    std::vector<Splice> splices;
    auto symbol = [&](std::string value, Loc at) {
        tokens.push_back({Kind::Symbol, std::move(value), at});
    };
    size_t i = 0;
    Loc loc{file};
    auto peek = [&](size_t n = 0) -> unsigned char { return i + n < s.size() ? s[i + n] : 0; };
    auto advance = [&]() {
        char ch = s[i++];
        if (ch == '\n') {
            ++loc.line;
            loc.column = 1;
        } else
            ++loc.column;
        return ch;
    };
    if (end) *end = Inside::Code;
    while (i < s.size()) {
        if (std::isspace(peek())) {
            advance();
            continue;
        }
        Loc start = loc;
        size_t pos = i;
        if (spans && splices.empty()) spans->push_back({pos, pos, start});
        auto add = [&](Kind k) { tokens.push_back({k, s.substr(pos, i - pos), start}); };
        if (peek() == '/' && peek(1) == '/') {
            while (i < s.size() && peek() != '\n')
                advance();
            if (end && i == s.size()) *end = Inside::Comment;
        } else if (peek() == '/' && peek(1) == '*') {
            advance();
            advance();
            int level = 1;
            while (i < s.size() && level) {
                if (peek() == '/' && peek(1) == '*') {
                    advance();
                    advance();
                    ++level;
                } else if (peek() == '*' && peek(1) == '/') {
                    advance();
                    advance();
                    --level;
                } else
                    advance();
            }
            if (level && !end) throw Diagnostic(path, start, "unterminated block comment");
            if (level) *end = Inside::Comment;
        } else if (std::isalpha(peek()) || peek() == '_') {
            do {
                advance();
            } while (std::isalnum(peek()) || peek() == '_');
            add(Kind::Id);
        } else if (std::isdigit(peek())) {
            if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
                advance();
                advance();
                if (!std::isxdigit(peek()) && !end)
                    throw Diagnostic(path, loc, "expected hexadecimal digits");
                while (std::isxdigit(peek()))
                    advance();
            } else {
                while (std::isdigit(peek()))
                    advance();
                if (peek() == '.' && std::isdigit(peek(1))) {
                    advance();
                    while (std::isdigit(peek()))
                        advance();
                }
                if (peek() == 'e' || peek() == 'E') {
                    advance();
                    if (peek() == '+' || peek() == '-') advance();
                    if (!std::isdigit(peek()) && !end)
                        throw Diagnostic(path, loc, "expected exponent");
                    while (std::isdigit(peek()))
                        advance();
                }
            }
            add(Kind::Number);
        } else if (peek() == '"' || (peek() == '}' && !splices.empty() && !splices.back().depth)) {
            bool resumed = peek() == '}';
            if (resumed) {
                splices.pop_back();
                symbol(")", start);
                symbol("+", start);
            }
            advance();
            bool more = false;
            std::string str;
            while (i < s.size() && peek() != '"') {
                if (end && peek() == '\n') break;
                if (peek() == '\n' || peek() == 0)
                    throw Diagnostic(path, start, "unterminated string");
                if (peek() == '$' && peek(1) == '{') {
                    if (!resumed) symbol("(", start);
                    tokens.push_back({Kind::String, std::move(str), start});
                    symbol("+", loc);
                    // A local called str must not capture this conversion.
                    symbol("$str", loc);
                    symbol("(", loc);
                    splices.push_back({loc, 0});
                    advance();
                    advance();
                    more = true;
                    break;
                }
                if (peek() != '\\') {
                    str += advance();
                    continue;
                }
                advance();
                if (i == s.size()) break;
                auto esc = loc;
                switch (advance()) {
                case '$':
                    str += '$';
                    break;
                case 'n':
                    str += '\n';
                    break;
                case 'r':
                    str += '\r';
                    break;
                case 't':
                    str += '\t';
                    break;
                case '\\':
                    str += '\\';
                    break;
                case '"':
                    str += '"';
                    break;
                default:
                    if (end) break;
                    throw Diagnostic(path, esc, "unknown string escape");
                }
            }
            if (more) continue;
            if (i == s.size()) {
                if (!end) throw Diagnostic(path, start, "unterminated string");
                *end = Inside::String;
            } else
                advance();
            tokens.push_back({Kind::String, std::move(str), start});
            if (resumed) symbol(")", loc);
        } else {
            constexpr std::string_view symbols = "(){}[],:;.+-*/%<>=!&|^~?@";
            char c = advance();
            if (!splices.empty()) {
                if (c == '{') ++splices.back().depth;
                if (c == '}') --splices.back().depth;
            }
            if (symbols.find(c) == symbols.npos) {
                if (end) continue;
                throw Diagnostic(path, start, "unexpected character");
            }
            // The parser joins '>>' because nested type arguments also end with it.
            if (c == '<' && peek() == '<') {
                advance();
                if (peek() == '=') advance();
            } else if ((peek() == '=' &&
                        std::string_view("+-*/%<>=!&|^").find(c) != symbols.npos) ||
                (peek() == c && (c == '.' || c == '&' || c == '|' || c == '?')) ||
                ((c == '-' || c == '=') && peek() == '>'))
                advance();
            add(Kind::Symbol);
        }
        if (spans && splices.empty()) spans->back().end = i;
    }
    if (!splices.empty() && !end)
        throw Diagnostic(path, splices.back().start, "unterminated interpolation");
    tokens.push_back({Kind::End, "<eof>", loc});
    return tokens;
}
} // namespace rook::ast
