#include "project.hpp"
#include "../links.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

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
        } else if (path.extension() == ".rook")
            found.push_back(path);
    }
    std::ranges::sort(found);
    files.insert(files.end(), found.begin(), found.end());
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
        else if (input.extension() == ".rook")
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
            auto result = format(path.string(), text);
            if (result == text) continue;
            if (check)
                status = 1;
            else {
                std::ofstream out(path, std::ios::binary);
                if (!(out << result).flush())
                    throw std::runtime_error("cannot write " + path.string());
            }
            std::cout << path.generic_string() << "\n";
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
            status = 1;
        }
    }
    return status;
}
} // namespace rook::cli
