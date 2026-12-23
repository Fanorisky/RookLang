# Developing Rook

Follow the [build instructions](README.md#build-on-linux) to configure a Release tree. Run the smallest suite that reproduces a change, then run the full suite before sharing it.

## Find the implementation

| Area | Files |
| --- | --- |
| Lexing, parsing, and source locations | [lexer.cpp](src/compiler/lexer.cpp), [parser.cpp](src/compiler/parser.cpp), [ast.hpp](src/compiler/ast.hpp) |
| Module resolution and specialization | [modules.cpp](src/compiler/modules.cpp), [generics.cpp](src/compiler/generics.cpp) |
| Lowering and C emission | [lower.cpp](src/compiler/lower.cpp), [emit_c.cpp](src/compiler/emit_c.cpp) |
| Project manifests, native linking, and the language server | [src/cli](src/cli) |
| Compiler entry points | [compiler.hpp](include/rook/compiler.hpp) |
| Standard library | [lib](lib) |

The compiler produces a typed program. [CastleVM](https://github.com/Fanorisky/CastleVM) owns its verifier, file format, interpreter, and runtime. [Castrel Engine](https://github.com/Fanorisky/CastrelEngine) supplies the game modules, template, and default platform in the game SDK.

## Tests

```sh
ctest --test-dir build -R 'syntax_match|syntax_enums' --output-on-failure
ctest --test-dir build -R 'documentation|install_and_embed' --output-on-failure
ctest --test-dir build --output-on-failure -j 2
```

Add a focused program under [tests/cases](tests/cases) to cover a language feature. The [case runner](tests/cases.py) checks source execution, bytecode, and native output. Use [integration.py](tests/integration.py) for CLI behavior and diagnostics, and [core.cpp](tests/core.cpp) for direct compiler and runtime checks. Documentation tests follow local links and run every fenced `rook` example.

Use a separate tree for Clang sanitizers.

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DROOK_SANITIZE=ON
cmake --build build-asan -j 2
ctest --test-dir build-asan --output-on-failure -j 2
```

## Work with CastleVM

A default build verifies the SHA-256 digest in `deps/CastleVM.cmake` and extracts `deps/CastleVM.tar.gz` into the build tree. The archive contains the upstream CMake files, headers, and source at the recorded commit. Once system dependencies are installed, no network access or credentials for another repository are required.

To test uncommitted VM changes, point CMake at the checkout.

```sh
cmake -S . -B build-local -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DROOK_CASTLEVM_SOURCE="$PWD/../CastleVM"
cmake --build build-local -j 2
ctest --test-dir build-local --output-on-failure -j 2
```

To select a committed revision, run `tools/pin-castlevm.sh ../CastleVM HEAD` or replace `HEAD` with a commit ID. Check the revision and archive digest together. Rebuild in a directory without a source override and run the complete test suite before committing the two dependency files.

## Include a registry release offline

An optional SDK bundle contains the Git history for a release. Place it in
`registry/bundles/<repository key>/<commit>.bundle`. The repository key is the
SHA-256 of the lowercase canonical package ID, using the same spelling as
the package cache. To recreate the bundled example from its release branch
on Linux, run the following commands from the repository root.

```sh
key=$(printf '%s' 'github:fanorisky/rooklang' | sha256sum | cut -d' ' -f1)
commit=$(git rev-parse refs/heads/packages/scoreboard)
mkdir -p "registry/bundles/$key"
git bundle create "registry/bundles/$key/$commit.bundle" refs/heads/packages/scoreboard
git bundle verify "registry/bundles/$key/$commit.bundle"
```

Keep the release commit and verified tree hash in `registry/index.json`.
The SDK checks both before installing the library.

## Package a Linux SDK

Run `tools/package.sh build dist` from the repository root. The script writes a source archive, a Linux SDK for the build architecture, and a SHA-256 manifest. Verify the results with `(cd dist && sha256sum -c rook-2.0.0-SHA256SUMS.txt)`. The `sdk_distribution` test extracts the SDK into a new directory, runs its examples, and builds a native application.
