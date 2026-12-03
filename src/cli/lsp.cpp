#include "lsp.hpp"
#include "assets.hpp"
#include "members.hpp"
#include "names.hpp"
#include "project.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <thread>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace rook::cli {
namespace {
using J = nlohmann::json;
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
} // namespace
struct LanguageServer::State {
    std::function<void(const std::string&)> output;
    void send(const J& msg) const { output(msg.dump(-1, ' ', false, J::error_handler_t::replace)); }
    std::map<fs::path, std::string> files;
    struct Index {
        std::map<std::string, Symbol> symbols;
        J document = J::array();
        std::set<std::string> loaders{};
        Members members{};
        std::map<std::string, std::string> constructors{};
    };
    std::map<fs::path, Index> indices;
    Index index(const Program& p, const std::vector<SourceSymbol>& symbols) const {
        using K = SourceSymbol::Kind;
        Index result;
        for (auto& s : symbols) {
            if (s.kind == K::Constructor) {
                result.constructors.try_emplace(s.prefix + s.name, s.signature);
                continue;
            }
            result.members.add(s);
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
                case K::Constructor:
                    break;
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

    // What the names in a file mean since it last compiled, and those of the whole project.
    std::map<fs::path, std::pair<std::string, Names>> meanings;
    Names whole;
    Names::Overlay overlay() const { return {files.begin(), files.end()}; }
    Names::Place placeAt(const fs::path& file, const J& pos) const {
        const auto line = lineAt(files.at(file), pos.at("line"));
        size_t at = 0;
        for (int left = pos.at("character"); at < line.size() && left > 0; ++at)
            left -= units(line[at]);
        return {file.string(), pos.at("line").get<int>() + 1, int(at) + 1};
    }
    J placed(const Names::Place& place, int length) const {
        const fs::path file = place.path;
        const Loc loc{0, place.line, place.column};
        int col = place.column - 1;
        if (files.contains(file))
            col = column(files.at(file), loc);
        else if (std::ifstream in(file, std::ios::binary); in)
            col = column({std::istreambuf_iterator<char>(in), {}}, loc);
        return {{"uri", uriOf(place.path)}, {"range", range(place.line - 1, col, length)}};
    }
    // The names of the file, if it did not change since they were found.
    const Names* current(const fs::path& file) const {
        auto it = meanings.find(file);
        return it != meanings.end() && it->second.first == files.at(file) ? &it->second.second
                                                                          : nullptr;
    }
    std::optional<J> names(const std::string& method, const fs::path& file, const J& params) {
        const auto at = placeAt(file, params.at("position"));
        if (method == "textDocument/definition" || method == "textDocument/documentHighlight") {
            const auto* known = current(file);
            if (!known) return std::nullopt;
            const auto start = known->nameAt(at);
            if (!start.line) return std::nullopt;
            const int length = int(known->textAt(start).size());
            J out = J::array();
            if (method == "textDocument/documentHighlight") {
                for (auto& use : known->uses(start))
                    if (use.place.path == start.path)
                        out.push_back(
                            {{"range", placed(use.place, length).at("range")}, {"kind", 1}});
                return out;
            }
            for (auto& place : known->declared(start))
                out.push_back(placed(place, length));
            return out.size() == 1 ? out.front() : out;
        }
        try {
            whole.read(file, overlay());
        } catch (const Diagnostic& e) {
            whole.clear();
            throw std::runtime_error("fix the errors first: " + std::string(e.what()));
        }
        const auto start = whole.nameAt(at);
        const int length = int(whole.textAt(start).size());
        if (method == "textDocument/prepareRename") {
            if (!start.line) return J();
            if (const auto problem = whole.fixed(start); !problem.empty())
                throw std::runtime_error(problem);
            return J{{"range", placed(start, length).at("range")},
                     {"placeholder", whole.textAt(start)}};
        }
        if (!start.line) {
            if (method == "textDocument/references") return J::array();
            throw std::runtime_error("there is no name to change here");
        }
        if (method == "textDocument/references") {
            const bool all = !params.contains("context") ||
                             params.at("context").value("includeDeclaration", true);
            J out = J::array();
            for (auto& use : whole.uses(start))
                if (all || !use.declaration) out.push_back(placed(use.place, length));
            return out;
        }
        const auto result = whole.rename(start, params.at("newName").get<std::string>());
        if (!result.problem.empty()) throw std::runtime_error(result.problem);
        J edits = J::object();
        for (auto& edit : result.edits) {
            auto place = placed(edit.place, int(edit.length));
            edits[place.at("uri").get<std::string>()].push_back(
                {{"range", place.at("range")}, {"newText", params.at("newName")}});
        }
        return J{{"changes", edits}, {"notes", result.notes}};
    }
    // The call around a position, and which of its arguments is written there.
    J signature(const fs::path& file, const J& pos,
                const std::map<std::string, Symbol>& known) const {
        const auto& text = files.at(file);
        const auto line = lineAt(text, pos.at("line"));
        const auto until =
            size_t(line.data() - text.data()) + size_t(placeAt(file, pos).column - 1);
        struct Open {
            char bracket;
            size_t at;
            int commas = 0;
        };
        std::vector<Open> open;
        // Quotes and the code inside of them, as in "a ${b(1)} c".
        bool quoted = false;
        for (size_t i = 0; i < until; ++i) {
            const char c = text[i];
            if (quoted) {
                if (c == '\\')
                    ++i;
                else if (c == '"' || c == '\n')
                    quoted = false;
                else if (c == '$' && i + 1 < until && text[i + 1] == '{') {
                    quoted = false;
                    open.push_back({'$', i++});
                }
                continue;
            }
            if (c == '/' && i + 1 < until && text[i + 1] == '/') {
                while (i < until && text[i] != '\n')
                    ++i;
                continue;
            }
            if (c == '"')
                quoted = true;
            else if (c == '(' || c == '[' || c == '{')
                open.push_back({c, i});
            else if ((c == ')' || c == ']' || c == '}') && !open.empty()) {
                quoted = open.back().bracket == '$';
                open.pop_back();
            } else if (c == ',' && !open.empty())
                ++open.back().commas;
        }
        while (!open.empty() && open.back().bracket == '[')
            open.pop_back();
        if (open.empty() || open.back().bracket != '(') return nullptr;
        auto end = open.back().at;
        auto id = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
        if (end && text[end - 1] == '>')
            for (int depth = 0; end;) {
                --end;
                if (text[end] == '>') ++depth;
                if (text[end] == '<' && !--depth) break;
            }
        auto start = end;
        while (start && id(text[start - 1]))
            --start;
        const auto name = text.substr(start, end - start);
        if (name.empty()) return nullptr;
        auto before = start;
        while (before && text[before - 1] == ' ')
            --before;
        // The place that declares a function is no call.
        if (before >= 2 && text.compare(before - 2, 2, "fn") == 0 &&
            (before == 2 || !id(text[before - 3])))
            return nullptr;
        std::string found;
        if (start && text[start - 1] == '.' && indices.contains(file)) {
            for (auto& item : indices.at(file).members.of(text, start - 1))
                if (item.name == name && item.kind == SourceSymbol::Kind::Method)
                    found = item.signature;
        }
        if (found.empty()) {
            while (start && (id(text[start - 1]) || text[start - 1] == '.'))
                --start;
            const auto whole = text.substr(start, end - start);
            if (indices.contains(file)) {
                auto& constructors = indices.at(file).constructors;
                if (auto it = constructors.find(whole); it != constructors.end())
                    found = it->second;
            }
            if (auto it = known.find(whole); found.empty() && it != known.end())
                found = it->second.signature;
        }
        const auto first = found.find('(');
        if (first == found.npos) return nullptr;
        J parameters = J::array();
        auto wide = [&](size_t offset) {
            int n = 0;
            for (unsigned char c : std::string_view(found).substr(0, offset))
                n += units(c);
            return n;
        };
        size_t from = first + 1;
        int depth = 0;
        quoted = false;
        for (size_t i = from; i < found.size(); ++i) {
            const char c = found[i];
            if (c == '"') quoted = !quoted;
            if (quoted) continue;
            if (!depth && (c == ',' || c == ')')) {
                if (i > from) parameters.push_back({{"label", J::array({wide(from), wide(i)})}});
                if (c == ')') break;
                from = i + 2;
            }
            if (c == '(' || c == '[' || c == '<') ++depth;
            if (c == ')' || c == ']' || (c == '>' && found[i - 1] != '-')) --depth;
        }
        return {{"signatures", J::array({{{"label", found}, {"parameters", parameters}}})},
                {"activeSignature", 0},
                {"activeParameter", open.back().commas}};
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
            std::vector<NameUse> meant;
            proj.opts.name = [&](const NameUse& use) {
                if (!use.loc.file || use.kind == NameUse::Kind::Same) meant.push_back(use);
            };
            AssetLog named;
            named.collect(proj.opts);
            std::vector<Warning> warnings;
            proj.opts.warning = [&](const Warning& warning) { warnings.push_back(warning); };
            auto program = compile(file, proj.opts);
            indices[file] = index(program, symbols);
            auto& [text, meaning] = meanings[file];
            text = files.at(file);
            meaning.clear();
            meaning.add(program, meant, overlay(), false);
            for (auto& warning : warnings) {
                if (warning.loc.file != 0 || !warning.path.empty()) continue;
                int width = warning.kind == Warning::Kind::Key ? 2 : 0;
                for (unsigned char ch : warning.text)
                    width += units(ch);
                diagnostics.push_back({{"range", range(warning.loc.line - 1,
                                                       column(files.at(file), warning.loc), width)},
                                       {"severity", 2},
                                       {"source", "rook"},
                                       {"message", warning.message}});
            }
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
        while (start && (std::isalnum(static_cast<unsigned char>(line[start - 1])) ||
                         line[start - 1] == '_'))
            --start;
        const std::string function(line.substr(start, open - start));
        J items = J::array();
        if (function == "down" || function == "pressed" || function == "released" ||
            function == "heldFor") {
            for (auto& name : keyNames())
                items.push_back({{"label", name}, {"kind", 21}});
            for (char c = 'a'; c <= 'z'; ++c)
                items.push_back({{"label", "key." + std::string(1, c)}, {"kind", 21}});
            return items;
        }
        if (function != "texture" && function != "sound" && function != "meshLoad" &&
            !indices.at(file).loaders.contains(function))
            return std::nullopt;
        const AssetCheck check(project(file).assets());
        for (auto& name : check.files())
            items.push_back({{"label", name}, {"kind", 17}});
        return items;
    }
    // What follows a dot. Names behind an import or enum keep their full label, as in the list of
    // all names, and insert only the rest. Nothing if the position has no dot before it.
    std::optional<J> after(const fs::path& file, const J& pos,
                           const std::map<std::string, Symbol>& names) const {
        const auto& text = files.at(file);
        const auto line = lineAt(text, pos.at("line"));
        size_t at = 0;
        for (int left = pos.at("character"); at < line.size() && left > 0; ++at)
            left -= units(line[at]);
        while (at < line.size() && (line[at] & 0xc0) == 0x80)
            ++at;
        auto id = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
        while (at && id(line[at - 1]))
            --at;
        if (!at || line[at - 1] != '.') return std::nullopt;
        const auto dot = at - 1;
        auto start = dot;
        while (start && (id(line[start - 1]) || line[start - 1] == '.'))
            --start;
        J items = J::array();
        // Not a number or a range.
        if (start == dot ? dot && line[dot - 1] == '.'
                         : std::isdigit(static_cast<unsigned char>(line[start])))
            return items;
        const auto prefix = std::string(line.substr(start, at - start));
        if (prefix != ".")
            for (auto it = names.lower_bound(prefix);
                 it != names.end() && it->first.starts_with(prefix); ++it)
                items.push_back({{"label", it->first},
                                 {"insertText", it->first.substr(prefix.size())},
                                 {"filterText", it->first.substr(prefix.size())},
                                 {"sortText", "0" + it->first},
                                 {"kind", it->second.kind},
                                 {"detail", it->second.signature}});
        if (!items.empty() || !indices.contains(file)) return items;
        for (auto& item :
             indices.at(file).members.of(text, size_t(line.data() - text.data()) + dot))
            items.push_back({{"label", item.name},
                             {"kind", item.kind == SourceSymbol::Kind::Method ? 2 : 5},
                             {"detail", item.signature}});
        if (items.empty())
            for (auto& [name, sym] : names)
                if (sym.kind == 2 || sym.kind == 5)
                    items.push_back(
                        {{"label", name}, {"kind", sym.kind}, {"detail", sym.signature}});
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
    // A change that was not checked yet.
    bool patient = false;
    std::optional<std::pair<fs::path, std::string>> late;
    void settle() {
        if (!late) return;
        const auto [file, uri] = *late;
        late.reset();
        report(file, uri);
    }
    void receive(const J& msg) {
        auto method = msg.at("method").get<std::string>();
        if (method != "textDocument/signatureHelp") settle();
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
                      {"referencesProvider", true},
                      {"documentHighlightProvider", true},
                      {"renameProvider", {{"prepareProvider", true}}},
                      {"signatureHelpProvider", {{"triggerCharacters", J::array({"(", ","})}}},
                      {"completionProvider", {{"triggerCharacters", J::array({"\"", "."})}}}};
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
                meanings.erase(file);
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
                late = {{file, uri}};
                if (!patient) settle();
                return;
            }
            if (method == "textDocument/documentSymbol")
                return reply(indices.contains(file) ? indices.at(file).document : J::array());
            if (method == "textDocument/formatting") {
                auto& text = files.at(file);
                auto result = rook::format(file.string(), text);
                if (result == text) return reply(J::array());
                int lines = int(std::ranges::count(text, '\n')) + 1;
                J all = {{"start", {{"line", 0}, {"character", 0}}},
                         {"end", {{"line", lines}, {"character", 0}}}};
                return reply(J::array({{{"range", all}, {"newText", result}}}));
            }
            if (method == "textDocument/references" || method == "textDocument/prepareRename" ||
                method == "textDocument/rename" || method == "textDocument/documentHighlight")
                return reply(this->names(method, file, params).value_or(J()));
            if (method == "textDocument/definition")
                if (auto place = this->names(method, file, params)) return reply(*place);
            auto names = symbols(file);
            if (method == "textDocument/signatureHelp")
                return reply(signature(file, params.at("position"), names));
            if (method == "textDocument/completion") {
                if (auto items = assets(file, params.at("position"))) return reply(*items);
                auto items = after(file, params.at("position"), names).value_or(J());
                if (items.is_array() && (items.empty() || !items[0].contains("insertText")))
                    return reply(items);
                // Names of an import or enum lead the list of all names.
                std::set<std::string> listed;
                for (auto& item : items)
                    listed.insert(item.at("label"));
                if (items.is_null()) items = J::array();
                for (auto& [name, sym] : names)
                    if (!listed.contains(name))
                        items.push_back(
                            {{"label", name}, {"kind", sym.kind}, {"detail", sym.signature}});
                for (auto keyword :
                     {"let",     "var",         "fn",     "class",     "extends", "override",
                      "return",  "while",       "if",     "else",      "for",     "in",
                      "import",  "this",        "break",  "continue",  "true",    "false",
                      "extern",  "namespace",   "as",     "interface", "trait",   "implements",
                      "enum",    "match",       "struct", "operator",  "public",  "protected",
                      "private", "constructor", "super",  "coroutine", "yield",   "async",
                      "await",   "macro",       "const",  "comptime",  "test"})
                    items.push_back({{"label", keyword}, {"kind", 14}});
                for (auto type :
                     {"Int", "Float", "Float32", "Bool", "String", "Void", "Coroutine", "Task"})
                    items.push_back({{"label", type}, {"kind", 7}});
                return reply(items);
            }
            if (method == "textDocument/hover" || method == "textDocument/definition") {
                auto name = wordAt(files.at(file), params.at("position"));
                if (const auto dot = name.rfind('.');
                    dot != name.npos && !names.contains(name) && method == "textDocument/hover") {
                    auto place = params.at("position");
                    const auto items = after(file, place, names);
                    if (items)
                        for (auto& item : *items)
                            if (item.value("insertText", item.at("label").get<std::string>()) ==
                                    name.substr(dot + 1) &&
                                item.contains("detail"))
                                return reply(
                                    {{"contents",
                                      {{"kind", "plaintext"}, {"value", item.at("detail")}}}});
                }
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
LanguageServer::LanguageServer(std::function<void(const std::string&)> send, bool patient)
    : state(std::make_unique<State>()) {
    state->output = std::move(send);
    state->patient = patient;
}
void LanguageServer::settle() {
    state->settle();
}
LanguageServer::~LanguageServer() = default;
bool LanguageServer::stopped() const {
    return state->stopping;
}
bool LanguageServer::receive(const std::string& message) {
    J msg;
    try {
        msg = J::parse(message);
        if (msg.value("method", "") == "exit") return false;
        state->receive(msg);
    } catch (const std::exception& e) {
        if (!msg.is_object() || msg.contains("id"))
            state->send({{"jsonrpc", "2.0"},
                         {"id", msg.is_object() ? msg.at("id") : J(nullptr)},
                         {"error", {{"code", -32602}, {"message", e.what()}}}});
    }
    return true;
}
int lsp() {
#if defined(_WIN32)
    // Text mode would rewrite the CRLF header separator and break Content-Length.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::mutex guard;
    std::condition_variable news;
    std::deque<std::string> messages;
    bool ended = false;
    std::thread worker([&] {
        LanguageServer server(
            [](const std::string& body) {
                std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
            },
            true);
        std::unique_lock lock(guard);
        const auto ready = [&] { return ended || !messages.empty(); };
        while (true) {
            // Editors ask right after they told about a change.
            if (!news.wait_for(lock, std::chrono::milliseconds(15), ready) || messages.empty()) {
                lock.unlock();
                server.settle();
                lock.lock();
                news.wait(lock, ready);
                if (messages.empty()) return;
            }
            const auto body = std::move(messages.front());
            messages.pop_front();
            lock.unlock();
            // The other thread still waits for input that never comes.
            if (!server.receive(body)) std::_Exit(server.stopped() ? 0 : 1);
            lock.lock();
        }
    });
    int status = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        size_t len = 0;
        do {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) break;
            if (line.starts_with("Content-Length:")) len = std::stoull(line.substr(15));
        } while (std::getline(std::cin, line));
        std::string body(len <= 32 * 1024 * 1024 ? len : 0, 0);
        if (body.empty() || !std::cin.read(body.data(), std::streamsize(len))) {
            status = 1;
            break;
        }
        {
            std::lock_guard lock(guard);
            messages.push_back(std::move(body));
        }
        news.notify_one();
    }
    {
        std::lock_guard lock(guard);
        ended = true;
    }
    news.notify_one();
    worker.join();
    return status;
}
} // namespace rook::cli
