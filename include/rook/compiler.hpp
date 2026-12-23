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
struct PackageContext {
    fs::path root;
    fs::path entry;
    std::string declaredName;
    std::map<std::string, std::string> imports;
};
struct CompileOptions {
    std::vector<fs::path> roots;
    std::map<std::string, fs::path> packages;
    std::function<std::optional<std::string>(const fs::path&)> overlay;
    bool requireMain = true;
    // Optional declaration index in source spelling, before specialization.
    std::function<void(const SourceSymbol&)> symbol;
    std::function<void(const TestCase&)> test;
    std::vector<fs::path> sdkRoots;
    std::map<std::string, PackageContext> packageGraph;
    std::map<std::string, std::string> rootPackages;
    // When building a manifest graph, only the owning package may declare a
    // component's exports. Standalone embedding hosts may supply their own.
    std::optional<std::map<std::string, std::string>> nativeOwners;
};
Program compile(const fs::path& input, const CompileOptions& opts = {});
} // namespace rook
