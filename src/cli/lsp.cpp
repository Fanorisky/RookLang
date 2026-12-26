#include "assets.hpp"
#include "project.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace rook::cli {
namespace {
using J = nlohmann::json;
void send(const J& msg) {
    auto body = msg.dump(-1, ' ', false, J::error_handler_t::replace);
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
}
fs::path pathOf(std::string_view uri) {
    if (!uri.starts_with("file://")) throw std::runtime_error("only file URIs are supported");
    std::string path;
    for (size_t i = 7; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size()) {
            unsigned n = 0;
            auto r = std::from_chars(uri.data() + i + 1, uri.data() + i + 3, n, 16);
            if (r.ec != std::errc{} || r.ptr != uri.data() + i + 3 || !n)
                throw std::runtime_error("bad file URI");
            path += char(n);
            i += 2;
        } else
            path += uri[i];
    }
#if defined(_WIN32)
    if (path.size() > 2 && path[0] == '/' && path[2] == ':') path.erase(0, 1);
#endif
    return fs::weakly_canonical(fs::absolute(path));
}
std::string uriOf(const std::string& file) {
    std::ostringstream out;
    out << "file://";
    auto path = fs::path(file).generic_string();
#if defined(_WIN32)
    if (path.size() > 1 && path[1] == ':') {
        out << '/' << path.substr(0, 2);
        path.erase(0, 2);
    }
#endif
    for (unsigned char ch : path) {
        if (std::isalnum(ch) || ch == '/' || ch == '.' || ch == '_' || ch == '-')
            out << ch;
        else
            out << '%' << std::uppercase << std::hex << std::setw(2) << std::setfill('0')
                << int(ch);
    }
    return out.str();
}
J range(int line, int col, int width = 1) {
    return {{"start", {{"line", line}, {"character", col}}},
            {"end", {{"line", line}, {"character", col + width}}}};
}
std::string_view lineAt(const std::string& text, int line) {
    std::string_view v = text;
    while (line-- > 0) {
        auto idx = v.find('\n');
        if (idx == v.npos) return {};
        v.remove_prefix(idx + 1);
    }
    return v.substr(0, v.find('\n'));
}
int units(unsigned char c) {
    return c >= 240 ? 2 : (c & 192) == 128 ? 0 : 1;
}
int column(const std::string& text, Loc loc) {
    int n = 0;
    for (auto ch : lineAt(text, loc.line - 1).substr(0, loc.column - 1))
        n += units(ch);
    return n;
}
std::string wordAt(const std::string& text, const J& pos) {
    auto v = lineAt(text, pos.at("line"));
    int left = pos.at("character");
    size_t i = 0;
    while (i < v.size() && left > 0)
        left -= units(v[i++]);
    size_t end = i;
    auto id = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    while (i && (id(v[i - 1]) || v[i - 1] == '.'))
        --i;
    while (end < v.size() && id(v[end]))
        ++end;
    return std::string(v.substr(i, end - i));
}
struct Symbol {
    std::string signature;
    J location;
    int kind;
};
struct Server {
    std::map<fs::path, std::string> files;
    struct Index {
        std::map<std::string, Symbol> symbols;
        J document = J::array();
        std::set<std::string> loaders{};
    };
    std::map<fs::path, Index> indices;
    Index index(const Program& p, const std::vector<SourceSymbol>& symbols) const {
        using K = SourceSymbol::Kind;
        Index result;
        for (auto& s : symbols) {
            // CompletionItemKind and SymbolKind have distinct numberings.
            auto kinds = [](K kind) -> std::pair<int, int> {
                switch (kind) {
                case K::Class:
                    return {7, 5};
                case K::Struct:
                    return {22, 23};
                case K::Interface:
                    return {8, 11};
                case K::Enum:
                    return {13, 10};
                case K::Variant:
                    return {20, 22};
                case K::Field:
                    return {5, 8};
                case K::Constant:
                    return {21, 14};
                case K::Method:
                    return {2, 6};
                case K::Function:
                    return {3, 12};
                }
                return {1, 13};
            };
            auto [itemKind, symbolKind] = kinds(s.kind);
            auto& path = p.files[s.loc.file];
            int col = files.contains(path) ? column(files.at(path), s.loc) : s.loc.column - 1;
            J location = {{"uri", uriOf(path)},
                          {"range", range(s.loc.line - 1, col, int(s.name.size()))}};
            bool member = s.kind == K::Field || s.kind == K::Method;
            auto label = member ? s.name : s.prefix + s.name;
            Symbol sym{s.signature, location, itemKind};
            // The method that a library wrote says more than the interface it implements.
            if (member && s.generated)
                result.symbols.insert_or_assign(label, sym);
            else
                result.symbols.try_emplace(label, sym);
            if (s.asset) result.loaders.insert(s.name);
            if (s.loc.file == 0 && !s.generated)
                result.document.push_back(
                    {{"name", s.name},
                     {"kind", symbolKind},
                     {"location", location},
                     {"containerName", s.prefix.substr(0, s.prefix.size() - 1)}});
        }
        return result;
    }

    bool stopping = false;
    void report(const fs::path& file, const std::string& uri) {
        J diagnostics = J::array();
        try {
            auto proj = project(file);
            proj.opts.requireMain = false;
            proj.opts.overlay = [&](const fs::path& path) -> std::optional<std::string> {
                if (files.contains(path)) return files.at(path);
                return std::nullopt;
            };
            std::vector<SourceSymbol> symbols;
            proj.opts.symbol = [&](const auto& s) { symbols.push_back(s); };
            AssetLog named;
            named.collect(proj.opts);
            auto program = compile(file, proj.opts);
            indices[file] = index(program, symbols);
            const auto directory = proj.assets();
            if (fs::is_directory(directory) || fs::is_regular_file(proj.root / "rook.json")) {
                const AssetCheck check(directory);
                for (auto& use : named.uses) {
                    if (use.loc.file != 0) continue;
                    const auto problem = check.problem(use);
                    if (problem.empty()) continue;
                    int width = 2;
                    for (unsigned char ch : use.name)
                        width += units(ch);
                    diagnostics.push_back(
                        {{"range", range(use.loc.line - 1, column(files.at(file), use.loc), width)},
                         {"severity", 1},
                         {"source", "rook"},
                         {"message", problem}});
                }
            }
        } catch (const Diagnostic& e) {
            bool local = fs::path(e.path) == file;
            const auto loc = local ? e.loc : e.fromLoc;
            auto r = local || fs::path(e.from) == file
                         ? range(loc.line - 1, column(files.at(file), loc))
                         : range(0, 0);
            diagnostics.push_back({{"range", r},
                                   {"severity", 1},
                                   {"source", "rook"},
                                   {"message", local ? e.message : e.what()}});
        } catch (const std::exception& e) {
            diagnostics.push_back({{"range", range(0, 0)},
                                   {"severity", 1},
                                   {"source", "rook"},
                                   {"message", e.what()}});
        }
        send({{"jsonrpc", "2.0"},
              {"method", "textDocument/publishDiagnostics"},
              {"params", {{"uri", uri}, {"diagnostics", diagnostics}}}});
    }
    // The asset files, if the position is inside the quotes of an argument that names one.
    std::optional<J> assets(const fs::path& file, const J& pos) const {
        if (!indices.contains(file)) return std::nullopt;
        auto line = lineAt(files.at(file), pos.at("line"));
        int left = pos.at("character");
        size_t end = 0;
        while (end < line.size() && left > 0)
            left -= units(line[end++]);
        line = line.substr(0, end);
        const auto quote = line.rfind('"');
        if (quote == line.npos || std::ranges::count(line, '"') % 2 == 0) return std::nullopt;
        size_t open = quote;
        for (int depth = 1; depth && open;) {
            --open;
            if (line[open] == ')') ++depth;
            if (line[open] == '(') --depth;
        }
        if (line[open] != '(') return std::nullopt;
        size_t start = open;
        while (start && (std::isalnum(static_cast<unsigned char>(line[start - 1])) || line[start - 1] == '_'))
            --start;
        if (!indices.at(file).loaders.contains(std::string(line.substr(start, open - start))))
            return std::nullopt;
        J items = J::array();
        const AssetCheck check(project(file).assets());
        for (auto& name : check.files())
            items.push_back({{"label", name}, {"kind", 17}});
        return items;
    }
    std::map<std::string, Symbol> symbols(const fs::path& file) const {
        std::map<std::string, Symbol> names;
        for (auto& b : builtins()) {
            if (b.internal()) continue;
            std::string sig = "fn " + b.name + "(";
            for (size_t j = 0; j < b.params.size(); ++j)
                sig += (j ? ", " : "") + b.params[j];
            names[b.name] = {sig + ") -> " + b.result, nullptr, 3};
        }
        if (indices.contains(file)) {
            auto& declared = indices.at(file).symbols;
            names.insert(declared.begin(), declared.end());
        }
        return names;
    }
    void receive(const J& msg) {
        auto method = msg.at("method").get<std::string>();
        auto reply = [&](J result) {
            if (msg.contains("id"))
                send({{"jsonrpc", "2.0"}, {"id", msg.at("id")}, {"result", result}});
        };
        if (method == "initialize") {
            J caps = {{"textDocumentSync", 1},
                      {"hoverProvider", true},
                      {"documentSymbolProvider", true},
                      {"definitionProvider", true},
                      {"documentFormattingProvider", true},
                      {"completionProvider", {{"triggerCharacters", J::array({"\""})}}}};
            return reply({{"capabilities", caps},
                          {"serverInfo", {{"name", "rook"}, {"version", ROOK_VERSION}}}});
        }
        if (method == "shutdown") {
            stopping = true;
            return reply(nullptr);
        }
        if (method.starts_with("textDocument/")) {
            auto& params = msg.at("params");
            auto& doc = params.at("textDocument");
            auto uri = doc.at("uri").get<std::string>();
            auto file = pathOf(uri);
            if (method == "textDocument/didClose") {
                files.erase(file);
                indices.erase(file);
                send({{"jsonrpc", "2.0"},
                      {"method", "textDocument/publishDiagnostics"},
                      {"params", {{"uri", uri}, {"diagnostics", J::array()}}}});
                return;
            }
            if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
                if (method == "textDocument/didChange" && params.at("contentChanges").empty())
                    return;
                auto& text = method == "textDocument/didOpen"
                                 ? doc.at("text")
                                 : params.at("contentChanges").back().at("text");
                files[file] = text.get<std::string>();
                report(file, uri);
                return;
            }
            if (method == "textDocument/documentSymbol")
                return reply(indices.contains(file) ? indices.at(file).document : J::array());
            if (method == "textDocument/formatting") {
                auto& text = files.at(file);
                auto result = format(file.string(), text);
                if (result == text) return reply(J::array());
                int lines = int(std::ranges::count(text, '\n')) + 1;
                J all = {{"start", {{"line", 0}, {"character", 0}}},
                         {"end", {{"line", lines}, {"character", 0}}}};
                return reply(J::array({{{"range", all}, {"newText", result}}}));
            }
            auto names = symbols(file);
            if (method == "textDocument/completion") {
                if (auto items = assets(file, params.at("position"))) return reply(*items);
                J items = J::array();
                for (auto& [name, sym] : names)
                    items.push_back(
                        {{"label", name}, {"kind", sym.kind}, {"detail", sym.signature}});
                for (auto keyword :
                     {"let",     "var",         "fn",     "class",     "extends", "override",
                      "return",  "while",       "if",     "else",      "for",     "in",
                      "import",  "this",        "break",  "continue",  "true",    "false",
                      "extern",  "namespace",   "as",     "interface", "trait",   "implements",
                      "enum",    "match",       "struct", "operator",  "public",  "protected",
                      "private", "constructor", "super",  "coroutine", "yield",   "async",
                      "await",   "macro",
                      "const",   "comptime",    "test"})
                    items.push_back({{"label", keyword}, {"kind", 14}});
                for (auto type : {"Int", "Float", "Float32", "Bool", "String", "Void",
                                  "Coroutine", "Task"})
                    items.push_back({{"label", type}, {"kind", 7}});
                return reply(items);
            }
            if (method == "textDocument/hover" || method == "textDocument/definition") {
                auto name = wordAt(files.at(file), params.at("position"));
                if (!names.contains(name)) name = name.substr(name.rfind('.') + 1);
                if (!names.contains(name)) return reply(nullptr);
                auto& sym = names.at(name);
                if (method == "textDocument/definition") return reply(sym.location);
                return reply({{"contents", {{"kind", "plaintext"}, {"value", sym.signature}}}});
            }
        }
        if (msg.contains("id"))
            send({{"jsonrpc", "2.0"},
                  {"id", msg.at("id")},
                  {"error", {{"code", -32601}, {"message", "Method not found"}}}});
    }
};
} // namespace
int lsp() {
#if defined(_WIN32)
    // Text mode would rewrite the CRLF header separator and break Content-Length.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    Server server;
    std::string line;
    while (std::getline(std::cin, line)) {
        size_t len = 0;
        do {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) break;
            if (line.starts_with("Content-Length:")) len = std::stoull(line.substr(15));
        } while (std::getline(std::cin, line));
        if (!len || len > 32 * 1024 * 1024) return 1;
        std::string body(len, 0);
        if (!std::cin.read(body.data(), len)) return 1;
        J msg;
        try {
            msg = J::parse(body);
            if (msg.value("method", "") == "exit") return server.stopping ? 0 : 1;
            server.receive(msg);
        } catch (const std::exception& e) {
            if (!msg.is_object() || msg.contains("id"))
                send({{"jsonrpc", "2.0"},
                      {"id", msg.is_object() ? msg.at("id") : J(nullptr)},
                      {"error", {{"code", -32602}, {"message", e.what()}}}});
        }
    }
    return 0;
}
} // namespace rook::cli
