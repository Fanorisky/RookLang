// The Rook compiler and CastleVM for the site, and the same editor features as `rook lsp`.
#include "cli/assets.hpp"
#include "cli/lsp.hpp"
#include <emscripten/bind.h>
#include <exception>
#include <functional>
#include <iostream>
#include <rook/compiler.hpp>
#include <rook/vm.hpp>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {
rook::CompileOptions options() {
    rook::CompileOptions result;
    result.roots = {"/work", "/lib"};
    result.sdkRoots = {"/lib"};
    return result;
}

int guarded(const std::function<int()>& body) {
    int status = 1;
    try {
        status = body();
    } catch (const std::exception& error) {
        std::cout.flush();
        std::cerr << error.what() << std::endl;
    }
    std::cout.flush();
    return status;
}

int run(const std::string& path, const std::string& argument) {
    return guarded([&] {
        rook::Options runtime;
        if (!argument.empty()) runtime.applicationArgs = {argument};
        rook::VM vm(rook::compile(path, options()), runtime);
        return vm.run();
    });
}

int test(const std::string& path) {
    return guarded([&] {
        std::vector<rook::TestCase> tests;
        auto config = options();
        config.requireMain = false;
        config.test = [&](const rook::TestCase& found) { tests.push_back(found); };
        auto program = rook::compile(path, config);
        int passed = 0, failed = 0;
        for (const auto& found : tests) {
            const std::string file = program.files.at(found.loc.file);
            if (file.rfind("/work/", 0) != 0) continue;
            const auto label = file.substr(6) + ":" + std::to_string(found.loc.line) + " " + found.name;
            program.entry = found.function;
            try {
                rook::VM vm(program);
                vm.run();
                std::cout << "PASS " << label << '\n';
                ++passed;
            } catch (const std::exception& error) {
                std::cerr << "FAIL " << label << '\n' << error.what() << '\n';
                ++failed;
            }
        }
        std::cout << passed << " passed, " << failed << " failed" << std::endl;
        return failed ? 1 : 0;
    });
}

std::string emitC(const std::string& path) {
    std::ostringstream out;
    guarded([&] {
        rook::emitC(rook::compile(path, options()), out);
        return 0;
    });
    return out.str();
}

// Takes one message of the Language Server Protocol and returns the answers as a JSON array.
std::string language(const std::string& message) {
    static std::string answers;
    static rook::cli::LanguageServer server([](const std::string& answer) {
        answers += (answers.empty() ? "" : ",") + answer;
    });
    answers.clear();
    server.receive(message);
    return "[" + answers + "]";
}
} // namespace

// Programs of the playground have no manifest and no packages.
rook::cli::Project rook::cli::project(fs::path input) {
    Project project{"/work", input, input.stem().string(), {}};
    project.opts = options();
    return project;
}

rook::cli::Project rook::cli::project(fs::path input, const ProjectOptions&) {
    return project(std::move(input));
}

EMSCRIPTEN_BINDINGS(rook) {
    emscripten::function("run", &run);
    emscripten::function("test", &test);
    emscripten::function("emitC", &emitC);
    emscripten::function("language", &language);
}
