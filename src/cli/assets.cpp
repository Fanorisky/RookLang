#include "assets.hpp"
#include <algorithm>
#include <iostream>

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
size_t distance(const std::string& a, const std::string& b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j)
        row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t corner = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const auto above = row[j];
            row[j] = std::min({above + 1, row[j - 1] + 1, corner + (a[i - 1] != b[j - 1])});
            corner = above;
        }
    }
    return row.back();
}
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
    const fs::path path(std::u8string(use.name.begin(), use.name.end()));
    const auto name = utf8(path.lexically_normal());
    const auto quoted = "asset \"" + use.name + "\"";
    if (!names.contains(name)) {
        std::error_code error;
        if (links && fs::is_regular_file(directory / path, error)) return {};
        if (!readable)
            return quoted + " does not exist, there is no directory " + utf8(directory);
        std::string best;
        size_t least = std::max<size_t>(2, name.size() / 4) + 1;
        for (auto& file : names) {
            if (lower(file) == lower(name))
                return quoted + " differs from \"" + file +
                       "\" in upper and lower case, which fails on some systems";
            auto cost = distance(lower(file), lower(name));
            if (fs::path(file).filename() == path.filename()) cost = 1;
            if (cost < least) least = cost, best = file;
        }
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

std::vector<std::string> AssetLog::problems(const std::vector<std::string>& files,
                                            const fs::path& directory) const {
    std::vector<std::string> result;
    if (uses.empty()) return result;
    const AssetCheck check(directory);
    for (auto& use : uses) {
        const auto problem = check.problem(use);
        if (problem.empty()) continue;
        std::string text = Diagnostic(files.at(use.loc.file), use.loc, problem).what();
        if (std::ranges::find(result, text) == result.end()) result.push_back(std::move(text));
    }
    return result;
}
void AssetLog::require(const std::vector<std::string>& files, const fs::path& directory) const {
    std::string text;
    for (auto& problem : problems(files, directory))
        text += (text.empty() ? "" : "\n") + problem;
    if (!text.empty()) throw std::runtime_error(text);
}
void AssetLog::warn(const std::vector<std::string>& files, const fs::path& directory) {
    std::set<std::string> current;
    for (auto& problem : problems(files, directory)) {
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
