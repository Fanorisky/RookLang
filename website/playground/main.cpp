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
    result.roots = {"/lib"};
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
            if (found.loc.file != 0) continue;
            program.entry = found.function;
            try {
                rook::VM vm(program);
                vm.run();
                std::cout << "PASS " << found.name << '\n';
                ++passed;
            } catch (const std::exception& error) {
                std::cout << "FAIL " << found.name << '\n' << error.what() << '\n';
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
} // namespace

EMSCRIPTEN_BINDINGS(rook) {
    emscripten::function("run", &run);
    emscripten::function("test", &test);
    emscripten::function("emitC", &emitC);
}
