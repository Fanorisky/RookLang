# Rook

Rook is a statically typed language for applications and games. Run a program on [CastleVM](https://github.com/Fanorisky/CastleVM) during development, then compile the same source to a native executable through C11. Both paths share the same type checker, bytecode verifier, and runtime.

[Documentation site](https://fanorisky.github.io/RookLang/) · [Language guide](docs/language.md) · [CLI and projects](docs/toolchain.md) · [Embedding](docs/embedding.md)

```rook
enum Pickup { Coin(value: Int), Key, Heart }

fn points(item: Pickup) -> Int {
    return match item {
        Coin(n) => n
        Key => 50
        Heart => 0
    }
}

fn main() {
    let items = [Coin(10), Key, Heart, Coin(5)]
    var score = 0
    for item in items { score += points(item) }
    print("Score ${score}")
}
```

The program prints `Score 65`. Add a variant to `Pickup` and the compiler will identify the missing case in `points`.

## Build on Linux

Clone with `git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git`.
In an existing checkout, run `git submodule update --init --recursive` after
pulling updates. The source package produced by `tools/package.sh` includes
CastleVM and builds offline after you install the system dependencies.

Use a C++20 compiler, a C11 compiler for native builds, CMake 3.20 or newer, and nlohmann/json 3.9 or newer. The test suite uses Python 3.9 or newer. On Debian or Ubuntu, install the prerequisites with `sudo apt install build-essential cmake ninja-build nlohmann-json3-dev python3 git openssl`.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
ctest --test-dir build --output-on-failure -j 2
build/rook run examples/hello.rook
```

The example prints `Hello, Rook!` followed by `fib(10) = 55`. The compiler and native executables use the same CastleVM runtime.

### macOS and Windows builds

The CI workflow includes macOS with Homebrew GCC,
Ninja and nlohmann-json, and Windows with MinGW-w64 GCC, Ninja, CMake
and nlohmann-json. On macOS use the matching versioned GCC and G++
executables as `CC` and `CXX`. On Windows run the build and SDK commands
in an MSYS2 MinGW-w64 shell. Executables produced with this toolchain use
the MinGW runtime. Use OpenSSL CLI to generate the local certificates in the TLS tests.

## Create a project

```sh
export PATH="$PWD/build:$PATH"
rook new hello
rook test hello
rook run hello
rook build hello
castlevm hello/out/hello.rbc
rook build hello --native
hello/out/hello
```

A new project contains a manifest, an entry file, and a test. Use `rook search score` and `rook add registry:scoreboard@1.0.0` to try the [package registry](docs/toolchain.md#registry). Add GitHub or local libraries with `rook add Owner/Repo` or `rook add ../util`, pin exact commits and tree hashes in `rook.lock`, and reproduce builds offline or in CI with `rook install --frozen`. Use `rook check hello` for diagnostics or `rook debug hello` to step through the program. See the [toolchain guide](docs/toolchain.md) for package management, publishing, profiling, and editor integration.

Use `rook new sample --plugin` for a [native plugin](docs/plugins.md) with typed Rook bindings, a C implementation and a test. Review the native sources before granting `--trust-plugins`.

## Choose an SDK

| Project | Use it for |
| --- | --- |
| **Rook** | Compile source, run tests, use the language server, or embed the compiler in a C++ host |
| [CastleVM](https://github.com/Fanorisky/CastleVM) | Execute `.rbc` files and host bytecode in C or C++ applications |
| [Castrel Engine](https://github.com/Fanorisky/CastrelEngine) | Create a game with `rook new demo --game` and use graphics, audio, input, and replay tools |

Each SDK ships the tools it needs. For games, use the `rook` and `castlevm` executables from Castrel Engine together. The standalone compiler and VM have no SDL or PNG dependency.

## Learn more

- [Language basics](docs/language.md) covers types, control flow, arrays, classes, and imports.
- [Advanced language features](docs/advanced.md) explains pattern matching, generics, traits, closures, coroutines, async tasks, and compile-time evaluation.
- [Standard library](docs/collections.md) introduces `Option`, `Result`, array operations, queues, and maps.
- [Application standard library](docs/application.md) covers JSON, text and binary files, paths, environment, clocks, byte sequences, child processes, and HTTP clients and servers with TLS.
- [Score service](docs/application.md#run-a-score-service-offline) combines an async HTTP handler with a registry package and a frozen offline install.
- [Embedding guide](docs/embedding.md) includes working C and C++ hosts and an example of native linking.
- [Performance measurements](benchmarks/README.md) cover native code, CastleVM, C11, C++20, and repeatable game replays.

See the [development guide](CONTRIBUTING.md) for the compiler layout, test commands, and dependency updates. See the [changelog](CHANGELOG.md) for release details.

## License and security

Rook and [CastleVM](https://github.com/Fanorisky/CastleVM) are licensed under the [MIT license](LICENSE). Linux builds also compile against the system header-only `nlohmann/json` library (MIT license).

See [SECURITY.md](SECURITY.md) for vulnerability reporting guidance.

The static runtime includes Mbed TLS 3.6.8 (Apache-2.0) and llhttp 9.5.0 (MIT). The SDK installs the license texts in `share/licenses/CastleVM`.
