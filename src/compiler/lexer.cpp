#include "ast.hpp"
#include <cctype>
#include <string_view>

namespace rook::ast {
std::vector<Token> lex(const std::string& path, int file, const std::string& s) {
    std::vector<Token> tokens;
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
    while (i < s.size()) {
        if (std::isspace(peek())) {
            advance();
            continue;
        }
        Loc start = loc;
        size_t pos = i;
        auto add = [&](Kind k) { tokens.push_back({k, s.substr(pos, i - pos), start}); };
        if (peek() == '/' && peek(1) == '/') {
            while (i < s.size() && peek() != '\n')
                advance();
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
            if (level) throw Diagnostic(path, start, "unterminated block comment");
        } else if (std::isalpha(peek()) || peek() == '_') {
            do {
                advance();
            } while (std::isalnum(peek()) || peek() == '_');
            add(Kind::Id);
        } else if (std::isdigit(peek())) {
            if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
                advance();
                advance();
                if (!std::isxdigit(peek()))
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
                    if (!std::isdigit(peek())) throw Diagnostic(path, loc, "expected exponent");
                    while (std::isdigit(peek()))
                        advance();
                }
            }
            add(Kind::Number);
        } else if (peek() == '"') {
            advance();
            std::string str;
            while (i < s.size() && peek() != '"') {
                if (peek() == '\n' || peek() == 0)
                    throw Diagnostic(path, start, "unterminated string");
                if (peek() != '\\') {
                    str += advance();
                    continue;
                }
                advance();
                if (i == s.size()) break;
                auto esc = loc;
                switch (advance()) {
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
                    throw Diagnostic(path, esc, "unknown string escape");
                }
            }
            if (i == s.size()) throw Diagnostic(path, start, "unterminated string");
            advance();
            tokens.push_back({Kind::String, std::move(str), start});
        } else {
            constexpr std::string_view symbols = "(){}[],:;.+-*/%<>=!&|";
            char c = advance();
            if (symbols.find(c) == symbols.npos)
                throw Diagnostic(path, start, "unexpected character");
            if ((peek() == '=' && std::string_view("+-*/%<>=!").find(c) != symbols.npos) ||
                (peek() == c && (c == '.' || c == '&' || c == '|')) || (c == '-' && peek() == '>'))
                advance();
            add(Kind::Symbol);
        }
    }
    tokens.push_back({Kind::End, "<eof>", loc});
    return tokens;
}
} // namespace rook::ast
