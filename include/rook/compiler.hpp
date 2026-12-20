#pragma once

#include "rook/program.hpp"
#include <functional>
#include <map>
#include <optional>

namespace rook {
struct Diagnostic : std::runtime_error {
    std::string path, message;
    Loc loc;
    Diagnostic(std::string path, Loc loc, std::string msg);
};

void emitC(const Program& p, std::ostream& out);

struct SourceSymbol {
    enum class Kind { Class, Struct, Interface, Enum, Variant, Field, Constant, Function, Method };
    Kind kind;
    std::string name, prefix, signature;
    Loc loc;
};
struct TestCase {
    std::string name;
    Loc loc;
    int function;
};
struct CompileOptions {
    std::vector<fs::path> roots;
    std::map<std::string, fs::path> packages;
    std::function<std::optional<std::string>(const fs::path&)> overlay;
    bool requireMain = true;
    // Optional declaration index in source spelling, before specialization.
    std::function<void(const SourceSymbol&)> symbol;
    std::function<void(const TestCase&)> test;
};
Program compile(const fs::path& input, const CompileOptions& opts = {});
} // namespace rook
