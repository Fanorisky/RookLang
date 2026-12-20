#include <rook/compiler.hpp>
#include <rook/vm.hpp>
#include <iostream>
#include <utility>

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: compile_and_run main.rook [module-directory]\n";
        return 1;
    }
    try {
        rook::CompileOptions options;
        if (argc == 3) options.roots.emplace_back(argv[2]);
        auto program = rook::compile(argv[1], options);
        rook::VM vm(std::move(program));
        return vm.run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
