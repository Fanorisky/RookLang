#include "assets.hpp"
#include "../compiler/ast.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <optional>

namespace rook::cli {
namespace {
std::string utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}
std::string lower(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return text;
}
fs::path wide(const std::string& name) {
    return fs::path(std::u8string(name.begin(), name.end()));
}

// Finds the value in a JSON text that the start of a message names, such as $[2].name.
class Position {
    std::string_view text;
    size_t at = 0;

    void space() {
        while (at < text.size() && std::string_view(" \t\r\n").find(text[at]) != text.npos)
            ++at;
    }
    std::string quoted() {
        const auto start = at++;
        while (at < text.size() && text[at] != '"')
            at += text[at] == '\\' ? 2 : 1;
        at = std::min(at + 1, text.size());
        auto value = nlohmann::json::parse(text.substr(start, at - start), nullptr, false);
        return value.is_string() ? value.get<std::string>() : "";
    }
    void skip() {
        int depth = 0;
        do {
            space();
            if (at >= text.size()) return;
            const char c = text[at];
            if (c == '"') {
                quoted();
                continue;
            }
            if (c == '[' || c == '{') ++depth;
            if (c == ']' || c == '}') --depth;
            ++at;
            if (depth || c == ']' || c == '}') continue;
            while (at < text.size() && std::string_view(",]} \t\r\n").find(text[at]) == text.npos)
                ++at;
        } while (depth > 0);
    }
    // Moves to the child that the path starts with and returns the rest of the path.
    std::optional<std::string_view> enter(std::string_view path) {
        space();
        if (at >= text.size() || (text[at] != '[' && text[at] != '{')) return std::nullopt;
        const bool object = text[at++] == '{';
        for (size_t index = 0; at < text.size(); ++index) {
            space();
            if (at >= text.size() || text[at] == ']' || text[at] == '}') return std::nullopt;
            std::vector<std::string> names{"[" + std::to_string(index) + "]"};
            if (object) {
                if (text[at] != '"') return std::nullopt;
                const auto key = quoted();
                names = {"[\"" + key + "\"]", "." + key};
                space();
                ++at;
            }
            space();
            for (auto& name : names) {
                if (!path.starts_with(name)) continue;
                const auto rest = path.substr(name.size());
                if (!rest.empty() && std::string_view(".[:").find(rest[0]) == rest.npos) continue;
                return rest;
            }
            skip();
            space();
            if (at < text.size() && text[at] == ',') ++at;
        }
        return std::nullopt;
    }

  public:
    explicit Position(std::string_view text) : text(text) {}
    Loc find(std::string_view message) {
        if (message.starts_with("$")) {
            auto path = message.substr(1);
            space();
            for (auto found = at; !path.starts_with(":"); found = at) {
                auto rest = enter(path);
                if (!rest) {
                    at = found;
                    break;
                }
                path = *rest;
            }
        } else {
            try {
                [[maybe_unused]] auto valid = nlohmann::json::parse(text);
            } catch (const nlohmann::json::parse_error& error) {
                at = error.byte ? error.byte - 1 : 0;
            }
        }
        at = std::min(at, text.size());
        Loc loc{0, 1, 1};
        for (size_t i = 0; i < at; ++i) {
            if (text[i] == '\n')
                ++loc.line, loc.column = 1;
            else
                ++loc.column;
        }
        return loc;
    }
};
} // namespace

AssetCheck::AssetCheck(const fs::path& path) : directory(path) {
    std::error_code error;
    fs::recursive_directory_iterator it(directory, error), end;
    readable = !error;
    for (; !error && it != end; it.increment(error)) {
        std::error_code ignored;
        if (it->is_regular_file(ignored)) names.insert(utf8(it->path().lexically_relative(directory)));
        else if (it->is_symlink(ignored)) links = true;
    }
}
std::string AssetCheck::problem(const AssetUse& use) const {
    const auto path = wide(use.name);
    const auto name = utf8(path.lexically_normal());
    const auto quoted = "asset \"" + use.name + "\"";
    if (!names.contains(name)) {
        std::error_code error;
        if (links && fs::is_regular_file(directory / path, error)) return {};
        if (!readable)
            return quoted + " does not exist, there is no directory " + utf8(directory);
        for (auto& file : names)
            if (lower(file) == lower(name))
                return quoted + " differs from \"" + file +
                       "\" in upper and lower case, which fails on some systems";
        const std::vector<std::string> candidates(names.begin(), names.end());
        auto best = nearest(name, candidates);
        for (auto& file : candidates)
            if (fs::path(file).filename() == path.filename()) best = file;
        return quoted + " does not exist" +
               (best.empty() ? "" : ". Did you mean \"" + best + "\"?");
    }
    if (use.types.empty()) return {};
    const auto extension = lower(utf8(path.extension()));
    std::string expected;
    for (auto& type : use.types) {
        if (extension == "." + type) return {};
        expected += (expected.empty() ? "." : ", .") + type;
    }
    return quoted + " has the wrong type, expected " + expected;
}

std::vector<std::string> AssetLog::unused(const Program& program, const fs::path& directory) const {
    const AssetCheck check(directory);
    auto names = check.files();
    auto named = [&](const std::string& name) { names.erase(utf8(wide(name).lexically_normal())); };
    for (auto& use : uses)
        named(use.name);
    for (int i = 0; i < int(program.files.size()); ++i) {
        std::ifstream file(wide(program.files[i]), std::ios::binary);
        const std::string source{std::istreambuf_iterator<char>(file), {}};
        for (auto& token : ast::lex(program.files[i], i, source))
            if (token.kind == ast::Kind::String) named(token.text);
    }
    return {names.begin(), names.end()};
}
std::vector<std::string> AssetLog::problems(const Project& project, const Program& program,
                                            const fs::path& directory) const {
    std::vector<std::string> result;
    auto add = [&](const std::string& file, Loc loc, const std::string& problem) {
        std::string text = Diagnostic(file, loc, problem).what();
        if (std::ranges::find(result, text) == result.end()) result.push_back(std::move(text));
    };
    if (uses.empty()) return result;
    const AssetCheck check(directory);
    std::vector<AssetUse> contents;
    std::vector<std::string> texts;
    for (auto& use : uses) {
        if (const auto problem = check.problem(use); !problem.empty()) {
            add(program.files.at(use.loc.file), use.loc, problem);
            continue;
        }
        if (use.check.empty() || std::ranges::any_of(contents, [&](auto& other) {
                return other.name == use.name && other.check == use.check;
            }))
            continue;
        std::ifstream file(directory / wide(use.name), std::ios::binary);
        texts.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        if (texts.back().starts_with("\xef\xbb\xbf")) texts.back().erase(0, 3);
        contents.push_back(use);
    }
    for (auto& problem : checkContents(project.entry, project.opts, contents, texts))
        add(utf8(directory / wide(contents[problem.use].name)),
            Position(texts[problem.use]).find(problem.message), problem.message);
    return result;
}
void connectAssets(CompileOptions& opts, const fs::path& directory) {
    opts.assets = directory;
    opts.assetProblem = [directory = opts.assets](const AssetUse& use) {
        return AssetCheck(directory).problem(use);
    };
    opts.locate = [](const std::string& text, const std::string& message) {
        return Position(text).find(message);
    };
}
void AssetLog::require(const Project& project, const Program& program, const fs::path& directory) const {
    std::string text;
    for (auto& problem : problems(project, program, directory))
        text += (text.empty() ? "" : "\n") + problem;
    if (!text.empty()) throw std::runtime_error(text);
}
void WarningLog::print(const Program& program) {
    std::set<std::string> current;
    for (auto& warning : found) {
        std::string text =
            Diagnostic(warning.path.empty() ? program.files.at(warning.loc.file) : warning.path,
                       warning.loc, warning.message)
                .what();
        text.replace(text.find(": error: "), 9, ": warning: ");
        if (!known.contains(text) && current.insert(text).second) std::cerr << text << std::endl;
        current.insert(std::move(text));
    }
    known = std::move(current);
    found.clear();
}
void AssetLog::warn(const Project& project, const Program& program, const fs::path& directory) {
    std::set<std::string> current;
    for (auto& problem : problems(project, program, directory)) {
        if (!known.contains(problem)) {
            auto text = problem;
            text.replace(text.find(": error: "), 9, ": warning: ");
            std::cerr << text << std::endl;
        }
        current.insert(problem);
    }
    known = std::move(current);
    uses.clear();
}
} // namespace rook::cli
