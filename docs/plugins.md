# Native plugins

[Project commands](toolchain.md) · [Embedding](embedding.md) · [CastleVM ABI guide](https://github.com/Fanorisky/CastleVM/blob/main/docs/plugins.md)

A package can ship several C or C++ components behind typed Rook functions. Native code runs with the privileges of the process. Review the entire dependency graph before approving compilation or loading. Loading a library may run its constructors immediately. Neither a checksum nor the bytecode verifier provides isolation.

## First plugin

Install CMake 3.20+, Ninja, a C17 compiler and a C++20 compiler alongside the Rook SDK. Use the same target and compatible toolchain as the host. The SDK includes `rook/plugin.h` and the CMake interface target `RookPlugin::Headers`. For independent builds the [standalone SDK](https://github.com/Fanorisky/CastleVM/releases) is sufficient.

```sh
rook new sample --plugin
rook check sample
rook test sample --trust-plugins
rook new app
cd app
rook add ../sample
printf 'import sample\nfn main() { print(sample.answer()) }\n' > src/main.rook
rook install --offline
rook run --offline --frozen --trust-plugins
rook build --native --offline --frozen --trust-plugins
./out/app
```

The two programs print 42. The VM loads an approved library. The native executable contains the linked implementation. Both check component identity, version, dependencies, exports and signatures before initialization. A source package declares bindings in its own Rook module. Consumers use ordinary imports, including aliases.

## Installed packages

The registry carries three independent MIT-licensed bindings, [mathx](https://github.com/Fanorisky/rook-mathx), [sqlite](https://github.com/Fanorisky/rook-sqlite) and [box2d](https://github.com/Fanorisky/rook-box2d). SQLite is public domain. Preserve Box2D's MIT notice when redistributing it. The [combined example](../tests/registry_plugins.rook) sends a Box2D position and a mathx result through a prepared SQL statement. Run this from an extracted SDK's top directory with its `bin` on PATH.

```sh
rook new sample_app
cp tests/registry_plugins.rook sample_app/src/main.rook
cd sample_app
rook add registry:mathx@1.0.0 --offline
rook add registry:sqlite@1.0.0 --offline
rook add registry:box2d@1.0.0 --offline
rook install --frozen --offline
rook run --trust-plugins --frozen --offline
rook build --native --trust-plugins --frozen --offline
./out/sample_app
```

Each run prints 42. To track a compatible Git release directly use `rook add Fanorisky/rook-mathx` in a fresh project.

## Typed bindings

```text
namespace sample
extern plugin "sample" { fn answer() -> Int }
```

This declaration requires `ROOK_PLUGIN_FUNCTION("answer", "Int()", answer)` under `ROOK_PLUGIN_ENTRY(sample)`. The compiler records `$plugin.sample.answer` in RBC 7's existing external table. The C11 emitter registers the identical requirement. Direct embedding through `extern fn` and `vm.bind` remains available.

Supported parameters and results are `Int`, `Float`, `Float32`, `Bool`, `String`, `Bytes` and opaque `Handle<sample.Kind>` values. Only results can be `Void`. Handles belong to the component and runtime that allocated them. Close children before parents. The host rejects stale handles and collects unreachable resources. Calls are synchronous. Copy borrowed arguments before returning, and keep output storage alive until the next call. See the ABI guide for ownership, limits and error behavior.

## Manifest and lockfile

A native package must specify a numeric `version` with three components. Each component uses that version and a unique identifier. Git tags must agree with it. The scaffold fills in `rook host-target` for the current machine. A minimal component looks like this inside `rook.json`.

```json
{
  "name": "sample",
  "type": "library",
  "version": "1.0.0",
  "entry": "src/lib.rook",
  "dependencies": {},
  "native": [{
    "id": "sample", "abi": "1.0", "root": "native",
    "targets": ["x86_64-linux-gnu"], "linkage": ["dynamic", "static"],
    "sources": ["plugin.c"]
  }]
}
```

| Component field | Meaning |
| --- | --- |
| `root` | Package-relative directory containing only native inputs. Keep outputs outside it. |
| `sources` | Explicit `.c`, `.cc` or `.cpp` files relative to that directory. |
| `includes`, `defines` | Optional include directories and macros such as `NAME` or `NAME=1`. |
| `requires` | Exact runtime component versions, e.g. `{"common":"1.2.0"}`. Also declare dependencies on the packages providing them. |
| `vendor` | Native input names mapped to objects with `version`, `path` and `integrity` for each vendored directory. Include its sources explicitly. |
| `prebuilt` | Optional `target/linkage` keys mapped to `path` and `integrity` for individual files. Select with `--prebuilt`. Every selected component must provide the exact requested artifact. |

Use safe relative paths, without symlinks or parent traversal. Integrity strings use `sha256:` and lowercase hex. File digests cover raw bytes. Directory digests start with `rook-tree-v1` and a zero byte, then for each file sorted by relative POSIX path append path, zero, decimal byte count, zero, and file bytes. Keep vendored line endings consistent across operating systems.

`rook install` records remote revisions, tree hashes, native metadata and source digests in `rook.lock`. Commit it for an application. `--frozen` rejects drift, including changed local native inputs. Add `--offline` to prohibit fetching missing Git data. Rook generates a bounded CMake project from the manifest. It never invokes a package's CMake scripts. Native inputs must be present locally. Build artifacts are cached inside `ROOK_PKG_CACHE/native` using component metadata, input and SDK hashes, target, linkage, compiler binaries and build flags. The cache is local trusted state. Delete a corrupted entry to rebuild. Resolution is reproducible, while compiler and system libraries can affect binary bytes.

## Target selection and embedding

`rook check` validates source without loading extensions. `rook check --target TUPLE` checks static deployment compatibility. On desktop, `run`, `debug` and `test` select dynamic components. `build --native` and `bundle` select static ones. `build` alone writes portable RBC without any libraries.

| Toolchain tuple | Registration |
| --- | --- |
| `x86_64-linux-gnu`, `aarch64-linux-gnu` | glibc, shared object or static |
| `x86_64-windows-gnu` | MinGW-w64 DLL or static |
| `x86_64-windows-cygwin` | Cygwin DLL or static |
| `aarch64-apple-darwin`, `x86_64-apple-darwin` | macOS dylib or static |
| `aarch64-android-bionic28`, `armv7-android-bionic28`, `x86_64-android-bionic28` | NDK API 28, static |
| `wasm32-web-emscripten` | Emscripten, static |

These are resolver targets. Consult each plugin's test matrix for verified environments. A CPU match alone is insufficient. iOS and arbitrary cross-native builds are unsupported.

For a standalone source file or bytecode with separately supplied libraries, use `rook run demo.rbc --trust-plugins --plugin ./sample.so` or the equivalent `castlevm` command. Repeat `--plugin` for dependencies. Paths are explicit. No working-directory or system-library discovery is performed for plugins.

Cross-builds start with `rook stage-plugins . --target wasm32-web-emscripten --trust-plugins -o EMPTY_DIR`. Configure the staged directory using the target toolchain. Hosts use `add_subdirectory` and link `rook_components`. Include `<rook_static_plugins.h>` and call `rook_register_vm_plugins(options)` before running RBC. For `rook emit-c` the generated C automatically calls `rook_register_plugins` when linked to the interface. Compile with exception unwinding enabled. Define `ROOK_EMBEDDED` to name the C entry point `rook_game_main`. The stage contains the selected component closure, public ABI header and generated CMake metadata. The embedding host supplies CastleVM.

## Code ownership

- CastleVM owns the C ABI, verifier, loader, handle lifecycle and shared runtime.
- `src/compiler` parses declarations, resolves module ownership and emits RBC requirements and C11 registration.
- `src/pkg/Native.cpp` validates metadata and dependency closure. `src/cli/plugins.cpp` selects targets, stages sources and manages desktop builds.
- Run `ctest --test-dir build -R 'native_plugins|pkg_|sdk_distribution' --output-on-failure` when changing these boundaries. Keep the package resolver independent of application-specific native APIs.
