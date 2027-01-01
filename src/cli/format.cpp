#include "project.hpp"
#include "../source.hpp"
#include "../links.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>

namespace rook::cli {
namespace {
void collect(const fs::path& dir, std::vector<fs::path>& files) {
    std::vector<fs::path> found;
    for (auto& entry : fs::directory_iterator(dir)) {
        auto& path = entry.path();
        auto name = path.filename();
        if (name.string().starts_with(".") || isLink(path)) continue;
        if (entry.is_directory()) {
            if (name != "out" && name != "node_modules") collect(path, files);
        } else if (isSource(path))
            found.push_back(path);
    }
    std::ranges::sort(found);
    files.insert(files.end(), found.begin(), found.end());
}
// Keep the original until the new text is complete.
void replace(const fs::path& path, const std::string& text) {
    auto target = fs::canonical(path);
    auto temporary = target;
    // Two formatters may run at once, so each needs its own file.
    std::random_device random;
    temporary += "." + std::to_string(random()) + std::to_string(random()) + ".tmp";
    try {
        std::ofstream out(temporary, std::ios::binary);
        out << text;
        out.close();
        if (!out) throw std::runtime_error("cannot write " + path.string());
        fs::permissions(temporary, fs::status(target).permissions());
        fs::rename(temporary, target);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
}
} // namespace
int formatFiles(const std::vector<std::string>& args) {
    bool check = false;
    std::vector<fs::path> inputs, files;
    for (auto& arg : args) {
        if (arg == "--check")
            check = true;
        else if (arg.starts_with("-"))
            throw std::runtime_error("usage: rook fmt [FILE | DIR]... [--check]");
        else
            inputs.emplace_back(arg);
    }
    if (inputs.empty()) inputs.emplace_back(".");
    for (auto& input : inputs) {
        if (fs::is_directory(input))
            collect(input, files);
        else if (isSource(input))
            files.push_back(input);
        else
            throw std::runtime_error("not a Rook source file: " + input.string());
    }
    int status = 0;
    for (auto& path : files) {
        try {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::runtime_error("cannot open " + path.string());
            std::string text{std::istreambuf_iterator<char>(in), {}};
            in.close();
            auto result = rook::format(path.string(), text);
            if (result == text) continue;
            if (check)
                status = 1;
            else
                replace(path, result);
            std::cout << path.generic_string() << "\n";
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
            status = 1;
        }
    }
    return status;
}
} // namespace rook::cli
