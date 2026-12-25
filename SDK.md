# Rook SDK

This directory contains the Rook compiler, CastleVM, the standard library, C and C++ headers, static libraries, and CMake packages. Keep its directory structure intact when moving it.

## Run the example

Start in the extracted SDK directory.

```sh
export PATH="$PWD/bin:$PATH"
rook --version
castlevm --version
rook run examples/hello.rook
rook build examples/hello.rook -o hello.rbc
castlevm hello.rbc
```

Both runs print `Hello, Rook!` and `fib(10) = 55`. For native compilation, install a C11 and C++20 toolchain such as Debian's `build-essential`. On Windows, use the GCC of an [MSYS2](https://www.msys2.org/) MINGW64 shell. Set `CC` and `CXX` to select other compilers.

```sh
rook new demo
rook test demo
rook build demo --native
demo/out/demo
```

Use [Castrel Engine](https://github.com/Fanorisky/CastrelEngine) for games. Install it in a separate directory and select the corresponding `bin` directory in your shell.

## Where to go next

- [Language guide](docs/language.md) and [standard library](docs/collections.md)
- [Run a local HTTP score service](docs/application.md#run-a-score-service-offline) using a package installed offline
- [Project commands and editor setup](docs/toolchain.md)
- [Embedding the compiler or VM](docs/embedding.md)
- [Building and consuming native plugins](docs/plugins.md)
- [Release notes](CHANGELOG.md)

The binary SDK requires a compatible CPU architecture, C library, and C++ runtime. If the executables fail to load, use the source archive for the same version and follow the build instructions in its README.

## License and security

Rook and CastleVM are licensed under the [MIT license](LICENSE). The SDK includes the MIT notice for the `nlohmann/json` headers in `share/licenses/nlohmann-json/LICENSE`. See [SECURITY.md](SECURITY.md) for vulnerability reporting guidance.

The static runtime includes Mbed TLS 3.6.8 (Apache-2.0) and llhttp 9.5.0 (MIT). The SDK installs the license texts in `share/licenses/CastleVM`.
