#include "project.hpp"
#include <cctype>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <nlohmann/json.hpp>
#include <sstream>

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
    return fs::weakly_canonical(fs::absolute(path));
}
std::string uriOf(const std::string& path) {
    std::ostringstream out;
    out << "file://";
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
    while (i && id(v[i - 1]))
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
    std::map<fs::path, Program> programs;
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
            programs[file] = compile(file, proj.opts);
        } catch (const Diagnostic& e) {
            bool local = fs::path(e.path) == file;
            auto r = local ? range(e.loc.line - 1, column(files.at(file), e.loc)) : range(0, 0);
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
    std::map<std::string, Symbol> symbols(const fs::path& file) const {
        std::map<std::string, Symbol> names;
        for (auto& b : builtins()) {
            std::string sig = "fn " + b.name + "(";
            for (size_t j = 0; j < b.params.size(); ++j)
                sig += (j ? ", " : "") + b.params[j];
            names[b.name] = {sig + ") -> " + b.result, nullptr, 3};
        }
        if (!programs.contains(file)) return names;
        auto& p = programs.at(file);
        for (auto& c : p.classes)
            names[c.name] = {"class " + c.name, nullptr, 7};
        for (auto& fn : p.functions) {
            if (fn.name.find('$') != fn.name.npos) continue;
            std::string sig = "fn " + fn.name + "(";
            int start = fn.name.find('.') == fn.name.npos ? 0 : 1;
            for (int j = start; j < fn.params; ++j)
                sig += (j != start ? ", " : "") + fn.regs[j].name + ": " + fn.regs[j].type;
            auto& path = p.files[fn.loc.file];
            int col = files.contains(path) ? column(files.at(path), fn.loc) : fn.loc.column - 1;
            std::string name = fn.name.substr(fn.name.rfind('.') + 1);
            J location = {{"uri", uriOf(path)},
                          {"range", range(fn.loc.line - 1, col, int(name.size()))}};
            names.try_emplace(name, Symbol{sig + ") -> " + fn.result, location, start ? 2 : 3});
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
                      {"definitionProvider", true},
                      {"completionProvider", J::object()}};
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
                programs.erase(file);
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
            auto names = symbols(file);
            if (method == "textDocument/completion") {
                J items = J::array();
                for (auto& [name, sym] : names)
                    items.push_back(
                        {{"label", name}, {"kind", sym.kind}, {"detail", sym.signature}});
                for (auto keyword : {"let", "var", "fn", "class", "extends", "override", "return",
                                     "while", "if", "else", "for", "in", "import", "this", "break",
                                     "continue", "true", "false", "extern"})
                    items.push_back({{"label", keyword}, {"kind", 14}});
                return reply(items);
            }
            if (method == "textDocument/hover" || method == "textDocument/definition") {
                auto name = wordAt(files.at(file), params.at("position"));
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
