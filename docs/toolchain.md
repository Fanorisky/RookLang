# Projects and command-line tools

[Overview](../README.md) · [Language guide](language.md)

These commands assume `rook` and `castlevm` are on `PATH`. Run `rook --help` to see the available flags and `rook api` to list built-in function signatures.

## Project layout

```sh
rook new hello
rook check hello
rook test hello
rook run hello
```

The CLI creates `hello/rook.json`, `hello/src/main.rook`, and a `.gitignore` for `out/`. Use `rook new util --lib` to create a library with `src/lib.rook`. Game projects use `rook new demo --game` from the [Castrel Engine SDK](https://github.com/Fanorisky/CastrelEngine).

Commands accept a source file, project directory, or manifest. Omitting the path selects the current directory. Without a manifest, the CLI looks for `main.rook` in the selected directory. Output goes to `out/` by default. Use `-o` to select another path.

| Command | Result |
| --- | --- |
| `rook check hello` | Resolve modules and check types, including tests |
| `rook run hello` | Compile and execute in a VM |
| `rook build hello` | Write `hello/out/hello.rbc` |
| `castlevm hello/out/hello.rbc` | Run the compiled file without its source |
| `rook disasm hello` | Print instructions and source locations |
| `rook emit-c hello -o hello.c` | Generate C11 source that calls the Castle runtime |
| `rook build hello --native` | Produce the executable `hello/out/hello` |
| `rook bundle hello -o dist/hello` | Place a native executable and project assets in a new or empty directory |

The run, build, disassembly, and bundle commands also accept bytecode. When bundling a file under `out/`, the CLI checks `out/assets` before the project's `assets` directory. Elsewhere, place the asset directory next to the bytecode. Choose a different executable name if the project contains a directory named `assets`.

## Optimizing native builds

Use the default native build for a portable release within the target platform. Test additional compiler options on representative scenes before shipping a tuned build.

```sh
rook build hello --native -o hello/out/portable
rook build hello --native -O3 --lto --cpu-native -o hello/out/local
rook bundle hello -O3 --lto -o dist/hello
```

| Option | Effect |
| --- | --- |
| `-O2` | Default optimization level for generated C11 code |
| `-O3` | Enable more aggressive loop and inlining optimizations in the host compiler |
| `--lto` | Enable link-time optimization for generated code and compatible objects built with LTO |
| `--cpu-native` | Allow instructions specific to the build machine's processor |

Choose matching C and C++ compiler drivers with `CC` and `CXX`. LTO needs a compatible linker plugin. Prebuilt libraries without LTO remain separate compilation units. Omit `--cpu-native` when distributing to machines with unknown CPU features. Native builds disable floating-point contraction at both compilation and LTO.

Generated code keeps scalars in typed locals. Small records can stay local when the compiler proves that their identity cannot escape. An array literal or an unconditional fill loop can use contiguous storage when its size, element lifetimes and stack budget are known. A runtime-sized fill can reserve a contiguous buffer on its first append and release it on return. The initial reservation is capped at 1 MiB. Further growth preserves existing values. Other arrays and objects use CastleVM's managed storage. A dynamic index still raises a bounds error with its source location when it is invalid.

`--profile` and `--limit` select an instrumented path in the same executable. Use it to inspect the original instruction counts and call structure. Measure release performance without those flags. See the [benchmark protocol](../benchmarks/README.md) for timing and allocation measurements.

The game SDK accepts `--renderer NAME` and `--render-stats` at runtime. The linked platform handles renderer selection and reports draw statistics. These flags work with `rook run`, `rook test`, `castlevm`, and the native executable.

## Local packages

Start in an empty directory. This example creates a library and imports its public function from an application.

```sh
rook new util --lib
rook new demo
cd demo
rook add ../util
rook list
printf 'import util\nfn main() { print(greeting()) }\n' > src/main.rook
rook run
```

The last command prints `Hello from util!`. The manifest uses the library's own name as the dependency key.

```json
{
  "name": "demo",
  "entry": "src/main.rook",
  "dependencies": {
    "util": "../util"
  }
}
```

Names must be identifiers. Paths resolve relative to the manifest that declares them. The CLI follows transitive dependencies and rejects cycles or conflicting names. Only imported modules are compiled. Packages are local directories without a registry or version resolver.

Run `rook remove util` to remove a dependency from the manifest. The library directory stays in place. Remove dependent imports from the source before rebuilding.

## Tests

A source file can contain named tests without a `main` function. A test can use private declarations in the same file.

```rook
private fn damage(raw: Int) -> Int { return raw / 2 }

test "armor absorbs half" {
    assert(damage(8) == 4, "damage")
}
```

Save this as `armor.rook` and run `rook test armor.rook --filter "armor"`. Names must be unique within the file. Filtering uses a case-sensitive substring.

The runner discovers tests in the entry file and reachable modules inside the project directory. Each test runs in a fresh headless VM with a default limit of ten million instructions. Use `--limit N` to override it. A failed assertion or runtime error allows later tests to run. A failing test, compilation error, or empty selection returns exit code 1.

Tests require source. Ordinary runs and builds parse the test blocks and omit them from the program. Both `rook check` and the language server type-check them.

## Debugging and profiling

```sh
rook debug examples/hello.rook
rook run examples/hello.rook --profile
rook run examples/hello.rook --limit 5000000
```

The debugger pauses before the first source line and displays the `(castle)` prompt.

| Command | Action |
| --- | --- |
| `s`, `step` | Step into a call or advance to the next line |
| `n`, `next` | Step over calls |
| `b 12`, `break 12` | Set a breakpoint at line 12 of the current file |
| `clear` | Remove all breakpoints |
| `c`, `continue` | Run to the next breakpoint or to completion |
| `locals`, `p name` | Inspect initialized, named local registers |
| `bt` | Print the call stack |
| `q` | End the session |

Stops are line-based. Statements on one line may share a stop. A local register can keep its value after leaving a block until the function returns.

`--profile` writes function counts, instruction counts, and inclusive timings to standard error. During VM runs it also emits `Castle GC event` lines with live heap counts before and after collection, reclaimed objects, and pause time. Time includes nested calls and frame waits, so adding the function time column overcounts total duration. `--limit` counts Rook instructions, including native builds before C optimization. It does not limit allocations or the cost of a single host call.

## Editor integration

Associate `.rook` files with the `rook` language ID. Start `["rook", "lsp"]` from the directory containing `rook.json`. The server uses JSON-RPC over standard input and output, with `Content-Length` framing and full-document synchronization.

The server publishes diagnostics on open and change. It supports completion, hover, go-to-definition, and document symbols. Member lookup by name can resolve to the first declaration when classes reuse a name. During a syntax error, completion may use the last successful compilation. A diagnostic reports the first error from each compilation.

## Build environment

The CLI uses the compilers selected by CMake. To override them, set `CC` and `CXX` to executable names or paths without extra arguments. The C compiler must support `-std=c11`, `-fexceptions`, and `-ffp-contract=off`.

An installed CLI normally locates the SDK relative to itself. Set `ROOK_HOME` to a complete installation prefix only when overriding that layout. Unset it before switching between standalone Rook and Castrel. See the [development guide](../CONTRIBUTING.md) for sanitizer builds and dependency updates.
