<p align="center">
  <a href="https://fanorisky.github.io/RookLang/"><img src="https://raw.githubusercontent.com/Fanorisky/RookLang/main/website/public/rook.svg" alt="Rook logo" width="140" height="140"></a>
</p>

<h1 align="center">Rook</h1>

<p align="center">
  <a href="https://github.com/Fanorisky/RookLang/actions/workflows/ci.yml"><img src="https://github.com/Fanorisky/RookLang/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI status"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="MIT license"></a>
</p>

<p align="center">
  <a href="https://fanorisky.github.io/RookLang/">Website</a> ·
  <a href="docs/language.md">Language guide</a> ·
  <a href="docs/collections.md">Standard library</a> ·
  <a href="docs/toolchain.md">Toolchain</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

Rook is an open source, general-purpose programming language with static types. Run a program on a virtual machine while you develop, then compile the same source to a native executable. The Rook toolkit includes:

- **The Rook programming language**, with type inference, enums and exhaustive pattern matching, generics, traits, closures, and `async`/`await`
- **The Rook compiler**, which produces portable bytecode and native executables through C11
- **The Rook standard library**, with collections, JSON, regular expressions, files, processes, and HTTP, TCP and WebSocket clients and servers with TLS
- **The `rook` command**, which creates projects, manages packages, runs tests, debugs, profiles, and serves editors over LSP

```rook
enum Shape {
    Circle(radius: Float)
    Rect(width: Float, height: Float)
}

fn area(shape: Shape) -> Float {
    return match shape {
        Circle(r) => 3.14 * r * r
        Rect(w, h) => w * h
    }
}

fn main() {
    let shapes = [Circle(2.0), Rect(3.0, 4.5)]
    for shape in shapes { print("Area: ${area(shape)}") }
}
```

If you add a variant to `Shape`, the compiler reports every `match` that does not handle it.

## Targets

| Target | Command | Output |
| --- | --- | --- |
| [CastleVM](https://github.com/Fanorisky/CastleVM) | `rook build` | Portable `.rbc` bytecode |
| Native | `rook build --native` | Executable compiled through C11 |
| C source | `rook emit-c` | C11 code that calls the CastleVM runtime |

CI builds and tests Rook on Linux and Windows with MinGW-w64. The macOS job runs on request.

## Installing Rook

On Linux x86_64, run this in a terminal. It installs into `~/.rook` without root.

```sh
curl -fsSL https://fanorisky.github.io/RookLang/install.sh | sh
```

On Windows, use PowerShell.

```powershell
irm https://fanorisky.github.io/RookLang/install.ps1 | iex
```

Install the newest release later, look for one without installing it, or select a version. The version before stays on disk, so going back needs no download.

```sh
rook upgrade
rook upgrade --check
rook upgrade --version 3.0.0
```

The [toolchain guide](docs/toolchain.md#installation-and-updates) lists the installer options. The archives are on the [releases page](https://github.com/Fanorisky/RookLang/releases), and you can also build Rook from source.

### Build on Linux

You need a C11 and C++20 compiler, CMake 3.20 or newer, Ninja, and nlohmann/json 3.9 or newer. The tests also use Python 3.9 or newer, Git, and OpenSSL. On Debian or Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build nlohmann-json3-dev python3 git openssl
git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git
cd RookLang
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
export PATH="$PWD/build:$PATH"
rook run examples/hello.rook
```

Run the test suite with `ctest --test-dir build --output-on-failure -j 2`. After pulling updates, run `git submodule update --init --recursive`.

### Build on macOS and Windows

- **macOS:** install `gcc`, `ninja`, `nlohmann-json`, and `openssl@3` with Homebrew. Set `CC` and `CXX` to the versioned Homebrew GCC and G++, then use the same CMake commands.
- **Windows:** use an MSYS2 MinGW-w64 shell with the GCC, CMake, Ninja, and nlohmann-json packages. Executables built this way use the MinGW runtime.

## Getting started

```sh
rook new hello
rook run hello
rook test hello
rook build hello --native
hello/out/hello
```

A new project contains a manifest, an entry file, and a test. Run `rook --help` to list every command.

## Documentation

- [Language guide](docs/language.md): types, functions, control flow, classes, and imports
- [Advanced features](docs/advanced.md): pattern matching, generics, traits, coroutines, async tasks, and compile-time evaluation
- [Macros and generated code](docs/generators.md): methods and types that libraries write for you
- [Library reference](docs/library.md): every function of the standard library
- [Standard library](docs/collections.md): `Option`, `Result`, arrays, queues, and maps
- [Application library](docs/application.md): JSON, regular expressions, files, processes, HTTP, TCP, and WebSocket
- [Projects and command-line tools](docs/toolchain.md): packages, tests, debugging, native builds, and editor setup
- [Native plugins](docs/plugins.md): typed Rook bindings for C and C++ code
- [Embedding](docs/embedding.md): host the compiler or CastleVM in a C or C++ application
- [Benchmarks](benchmarks/README.md): how performance is measured against C and C++

## Ecosystem

- [Castrel Engine](https://github.com/Fanorisky/CastrelEngine) is a 2D and 3D game engine for Rook and the language's flagship application. Its SDK includes `rook` and adds the `rook new --game` template.
- [CastleVM](https://github.com/Fanorisky/CastleVM) is the virtual machine and runtime behind Rook bytecode and native executables. It can also be embedded on its own.

## Contributing

See the [development guide](CONTRIBUTING.md) for the compiler layout, test commands, and dependency updates. Report bugs through [GitHub issues](https://github.com/Fanorisky/RookLang/issues) and vulnerabilities as described in [SECURITY.md](SECURITY.md).

## License

Rook and CastleVM are released under the [MIT license](LICENSE). Rook builds against `nlohmann/json` (MIT), and the static runtime includes Mbed TLS 3.6.8 (Apache-2.0) and llhttp 9.5.0 (MIT). The SDK installs the runtime license texts in `share/licenses/CastleVM`.
