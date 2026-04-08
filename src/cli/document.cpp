#include "project.hpp"
#include "../links.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string_view>

namespace rook::cli {
namespace {
constexpr std::string_view style = R"css(
:root { color-scheme: light dark; --fg: #1d2430; --dim: #5b6675; --bg: #fff; --box: #f4f6f8;
        --line: #dde2e8; --link: #0b63c5; }
@media (prefers-color-scheme: dark) {
  :root { --fg: #e4e8ee; --dim: #9aa5b4; --bg: #14181e; --box: #1d232b; --line: #303946;
          --link: #7db7ff; }
}
body { max-width: 56rem; margin: 0 auto; padding: 2rem 1rem 4rem; color: var(--fg);
       background: var(--bg); font: 16px/1.6 system-ui, sans-serif; }
a { color: var(--link); text-decoration: none; }
a:hover { text-decoration: underline; }
code, pre { font: 14px/1.5 ui-monospace, Consolas, monospace; }
pre { overflow-x: auto; padding: .7rem 1rem; background: var(--box); border-radius: 6px; }
pre.signature { white-space: pre-wrap; overflow-wrap: anywhere; border-left: 3px solid var(--link); }
section { margin-top: 2.2rem; padding-top: 1rem; border-top: 1px solid var(--line); }
section section { margin: 1.2rem 0 0 1.2rem; border: 0; padding: 0; }
h2, h3 { margin: 0 0 .5rem; }
h3 { font-size: 1rem; }
.kind { color: var(--dim); font-weight: normal; font-size: .85em; }
nav ul { columns: 14rem; padding-left: 1.2rem; }
)css";

std::string escape(std::string_view text) {
    std::string out;
    for (char c : text) switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            out += c;
        }
    return out;
}

// Inline code and links. Everything else is literal text.
std::string inlineText(std::string_view text, const std::string& base) {
    std::string out;
    while (!text.empty()) {
        auto at = text.find_first_of("`[");
        out += escape(text.substr(0, at));
        if (at == text.npos) break;
        text.remove_prefix(at);
        if (text[0] == '`') {
            auto end = text.find('`', 1);
            if (end != text.npos) {
                out += "<code>" + escape(text.substr(1, end - 1)) + "</code>";
                text.remove_prefix(end + 1);
                continue;
            }
        } else {
            auto middle = text.find("](");
            auto end = middle == text.npos ? middle : text.find(')', middle);
            if (end != text.npos) {
                auto url = text.substr(middle + 2, end - middle - 2);
                if (url.starts_with("https://") || url.starts_with("http://") ||
                    url.starts_with("#")) {
                    out += "<a href=\"" + escape((url[0] == '#' ? base : "") + std::string(url)) + "\">" +
                           escape(text.substr(1, middle - 1)) + "</a>";
                    text.remove_prefix(end + 1);
                    continue;
                }
            }
        }
        out += escape(text.substr(0, 1));
        text.remove_prefix(1);
    }
    return out;
}

// Links to a fragment are relative to base. Paragraphs, '-' lists and fenced code.
std::string prose(const std::string& text, const std::string& base = {}) {
    std::string out, block;
    enum { None, Paragraph, List, Code } state = None;
    auto flush = [&] {
        if (state == Paragraph) out += "<p>" + inlineText(block, base) + "</p>\n";
        if (state == List) out += "<li>" + inlineText(block, base) + "</li></ul>\n";
        if (state == Code) out += "<pre><code>" + escape(block) + "</code></pre>\n";
        block.clear();
        state = None;
    };
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with("```")) {
            bool closing = state == Code;
            flush();
            if (!closing) state = Code;
        } else if (state == Code)
            block += line + '\n';
        else if (line.empty())
            flush();
        else if (line.starts_with("- ")) {
            if (state == List)
                out += "<li>" + inlineText(block, base) + "</li>\n";
            else {
                flush();
                out += "<ul>";
            }
            state = List;
            block = line.substr(2);
        } else {
            if (state == None) state = Paragraph;
            block += (block.empty() ? "" : " ") + line.substr(line.find_first_not_of(' '));
        }
    }
    flush();
    return out;
}

constexpr std::string_view generator = "<meta name=\"generator\" content=\"rook doc\">";
std::string page(const std::string& title, const std::string& body) {
    return "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n" +
           std::string(generator) + "\n<title>" + escape(title) + "</title>\n<style>" + std::string(style) + "</style>\n<body>\n" + body +
           "</body>\n</html>\n";
}
void rejectLink(const fs::path& path) {
    if (isLink(path))
        throw std::runtime_error("refusing to write through a link: " + path.string());
}
void write(const fs::path& path, const std::string& text) {
    rejectLink(path);
    std::ofstream out(path, std::ios::binary);
    if (!(out << text).flush()) throw std::runtime_error("cannot write " + path.string());
}

// Remove pages of modules that no longer exist, and only pages that Rook wrote.
void removeOldPages(const fs::path& dir) {
    std::vector<fs::path> old;
    for (auto& file : fs::directory_iterator(dir)) {
        if (file.path().extension() != ".html" || isLink(file.path()) || !file.is_regular_file())
            continue;
        std::ifstream in(file.path(), std::ios::binary);
        std::string head(512, 0);
        in.read(head.data(), std::streamsize(head.size()));
        if (head.find(generator) != head.npos) old.push_back(file.path());
    }
    for (auto& path : old)
        fs::remove(path);
}

struct Page {
    std::string name;
    DocModule module;
    std::string file() const { return name + ".html"; }
    std::string url() const {
        constexpr char digits[] = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : file())
            if (std::isalnum(c) || c == '.' || c == '_' || c == '-')
                out += char(c);
            else
                out += {'%', digits[c >> 4], digits[c & 15]};
        return out;
    }
};
// Types with a unique name across the documented modules.
using Links = std::map<std::string, std::string>;

std::string signature(const DocEntry& entry, const Links& links) {
    std::string_view text = entry.signature;
    std::string out;
    auto id = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    for (size_t i = 0; i < text.size();) {
        size_t end = i;
        if (text[i] == '"') {
            for (++end; end < text.size() && text[end] != '"'; ++end)
                if (text[end] == '\\') ++end;
            end = std::min(end + 1, text.size());
        } else
            while (end < text.size() && id(text[end]))
                ++end;
        if (end == i) ++end;
        std::string part(text.substr(i, end - i));
        auto link = part == entry.name ? links.end() : links.find(part);
        out += link == links.end()
                   ? escape(part)
                   : "<a href=\"" + escape(link->second) + "\">" + part + "</a>";
        i = end;
    }
    return out;
}

void render(std::string& out, const DocEntry& entry, const std::string& owner, const Links& links,
            std::set<std::string>& ids) {
    auto id = owner + entry.name;
    std::ranges::replace(id, ' ', '-');
    for (int n = 2; !ids.insert(id).second; ++n)
        id = owner + entry.name + "-" + std::to_string(n);
    const std::string level = owner.empty() ? "h2" : "h3";
    out += "<section id=\"" + escape(id) + "\">\n<" + level + ">" + escape(entry.name) +
           " <span class=\"kind\">" + entry.kind + "</span></" + level +
           ">\n<pre class=\"signature\"><code>" + signature(entry, links) + "</code></pre>\n" +
           prose(entry.text);
    for (auto& member : entry.members)
        render(out, member, id + ".", links, ids);
    out += "</section>\n";
}

std::string moduleName(const fs::path& relative) {
    auto name = fs::path(relative).replace_extension().generic_string();
    if (name.starts_with("src/")) name.erase(0, 4);
    std::ranges::replace(name, '/', '.');
    return name;
}
} // namespace

int writeDocs(const Project& proj, const fs::path& output) {
    if (proj.entry.extension() == ".rbc") throw std::runtime_error("doc requires Rook source");
    auto options = proj.opts;
    options.requireMain = false;
    auto program = compile(proj.entry, options);

    std::vector<Page> pages;
    std::set<std::string> names;
    auto root = fs::weakly_canonical(proj.root);
    for (auto& file : program.files) {
        auto relative = fs::path(file).lexically_relative(root);
        if (relative.empty() || *relative.begin() == "..") continue;
        std::ifstream in(file, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + file);
        std::string source{std::istreambuf_iterator<char>(in), {}};
        std::erase(source, '\r');
        auto module = document(file, source);
        std::erase_if(module.entries,
                      [](auto& e) { return e.kind == "function" && e.name == "main"; });
        if (module.entries.empty() && module.text.empty()) continue;
        auto name = moduleName(relative);
        if (!names.insert(name).second) {
            name = fs::path(relative).replace_extension().generic_string();
            std::ranges::replace(name, '/', '.');
            auto base = name;
            for (int n = 2; !names.insert(name).second; ++n)
                name = base + "-" + std::to_string(n);
        }
        pages.push_back({name, std::move(module)});
    }
    if (pages.empty()) throw std::runtime_error("no public declarations to document");
    std::ranges::sort(pages, {}, &Page::name);

    Links links;
    std::set<std::string> repeated;
    for (auto& p : pages)
        for (auto& entry : p.module.entries)
            if (!entry.members.empty() || entry.kind == "class" || entry.kind == "struct" ||
                entry.kind == "interface" || entry.kind == "trait")
                if (!links.try_emplace(entry.name, p.url() + "#" + entry.name).second)
                    repeated.insert(entry.name);
    for (auto& name : repeated)
        links.erase(name);

    auto out = output.empty() ? proj.root / "out" / "doc" : output;
    if (output.empty()) {
        rejectLink(proj.root / "out");
        rejectLink(out);
    }
    rejectLink(out / "modules");
    fs::create_directories(out / "modules");
    removeOldPages(out / "modules");
    auto title = proj.name + (proj.version.empty() ? "" : " " + proj.version);
    std::string index = "<h1>" + escape(title) + "</h1>\n";
    for (auto& p : pages) {
        auto& m = p.module;
        auto label = m.space.empty() ? p.name : m.space;
        std::string body = "<p><a href=\"../index.html\">" + escape(title) + "</a></p>\n<h1>" +
                           escape(label) + "</h1>\n" + prose(m.text) + "<nav><ul>\n";
        for (auto& entry : m.entries)
            body += "<li><a href=\"#" + escape(entry.name) + "\">" + escape(entry.name) +
                    "</a></li>\n";
        body += "</ul></nav>\n";
        std::set<std::string> ids;
        for (auto& entry : m.entries)
            render(body, entry, "", links, ids);
        write(out / "modules" / p.file(), page(label + " · " + title, body));

        index += "<section>\n<h2><a href=\"modules/" + p.url() + "\">" + escape(label) +
                 "</a></h2>\n" + prose(m.text.substr(0, m.text.find("\n\n")), "modules/" + p.url()) + "<nav><ul>\n";
        for (auto& entry : m.entries)
            index += "<li><a href=\"modules/" + p.url() + "#" + escape(entry.name) + "\">" +
                     escape(entry.name) + "</a> <span class=\"kind\">" + entry.kind +
                     "</span></li>\n";
        index += "</ul></nav>\n</section>\n";
    }
    write(out / "index.html", page(title, index));
    std::cout << (out / "index.html").string() << "\n";
    return 0;
}
} // namespace rook::cli
