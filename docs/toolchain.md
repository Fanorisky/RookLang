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

The CLI creates `hello/rook.json`, `hello/src/main.rk`, and a `.gitignore` for `out/`. Use `rook new util --lib` to create a library with `src/lib.rk`. Game projects use `rook new demo --game` from the [Castrel Engine SDK](https://github.com/Fanorisky/CastrelEngine).

Commands accept a source file, project directory, or manifest. Omitting the path selects the current directory. Without a manifest, the CLI looks for `main.rk`, then `main.rook`, in the selected directory. Output goes to `out/` by default. Use `-o` to select another path.

You can migrate a `.rook` project one file at a time. Rename `src/helper.rook` to `src/helper.rk` and leave `import helper` alone. If both files are present, the [import](language.md#modules-and-imports) picks `helper.rk`. When you rename the main file, update `entry` in `rook.json` and any scripts that pass its path to `rook`. An explicit path selects that exact file. Run `rook check` and `rook test` from the project directory to check the move.

| Command | Result |
| --- | --- |
| `rook check hello` | Resolve modules and check types, including tests |
| `rook fmt hello` | Format every source file |
| `rook doc hello` | Write HTML documentation to `hello/out/doc` |
| `rook expand hello` | Print the code that [libraries generate](generators.md) |
| `rook run hello` | Compile and run at once, with functions turned into machine code when they are first called |
| `rook build hello` | Write `hello/out/hello.rbc` |
| `castlevm hello/out/hello.rbc` | Run the compiled file without its source |
| `rook disasm hello` | Print instructions and source locations |
| `rook emit-c hello -o hello.c` | Generate C11 source that calls the Castle runtime |
| `rook build hello --native` | Produce the executable `hello/out/hello` |
| `rook bundle hello -o dist/hello` | Place a native executable, its shared libraries and project assets in a new or empty directory. A platform SDK can put the assets into one file, `game.pak`, unless you add `--loose`. `--patch old/game.pak` then writes only the assets that changed since that build. With `--bytecode`, the bundle holds a copy of CastleVM instead of machine code, so it needs no C compiler |

The run, build, disassembly, and bundle commands also accept bytecode. When bundling a file under `out/`, the CLI checks `out/assets` before the project's `assets` directory. Elsewhere, place the asset directory next to the bytecode. Choose a different executable name if the project contains a directory named `assets`.

Pass application arguments after `--`, for example `rook run hello -- input.txt --verbose`. This also works with `rook debug`, `rook test`, `castlevm hello/out/hello.rbc`, and the native executable, which also takes words without a dash and without the separator. The program reads the arguments with [`env.args()`](application.md#environment-and-time). Put toolchain and runtime flags before the separator.

`rook run --watch` reloads changed sources between frames. It sets the environment variable `ROOK_WATCH=1` so that a platform can detect live reloading. Every `rook run` sets `ROOK_RUN=1`, which lets a platform offer tools that a finished program does not need. With `--target PLATFORM`, the tool of the platform sends the changes to the device.

## Browser playground

The [playground](https://fanorisky.github.io/RookLang/playground.html) starts at `main.rk`. Press **Run** or **Ctrl+Enter** to run the program. If the file has tests and no `main`, **Run** runs the tests. When you have both, choose **More → Run the tests**.

- Choose **Add a file** beside the tabs and name it `shapes.rk`. Put `fn area(side: Int) -> Int { return side * side }` in it. In `main.rk`, add `import shapes` at the top and `print(area(4))` inside `main`. For projects with a manifest or package dependencies, use the command line.
- Each run starts with a fresh copy of the files in the editor. A program can read a tab called `notes.txt` with `fs.readText("notes.txt")`. Writes during the run leave the tab unchanged and disappear when the run ends.
- Edits stay in this browser. **More → Download this file** saves the active tab. **Copy link** shares the whole program, including data files. Check their contents before sharing.

Opening an older saved program or link changes `.rook` names to `.rk` when the new names are available. If both versions exist, the editor keeps both tabs.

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

## Platform targets

An SDK can add platforms beyond the host. The Castrel SDK adds `android` and `web`.

```sh
rook doctor android
rook build my_game --target android
rook run my_game --target android
rook build my_game --target android --release
rook run my_game --target web
rook build my_game --target android --native
rook test my_game --target android
```

`rook doctor` without a name checks every platform of the SDK. Arguments after `--` go to the platform tool. Settings come from the `platforms` field of `rook.json`, whose fields each platform defines. Rook 0.2.0 rejects this field.

A platform is an executable named `rook-platform-NAME` next to `rook`. Rook compiles the project, writes `game.rbc` and `project.json` to a temporary directory and starts the tool with `build DIR` or `run DIR`, followed by the arguments after `--`. `project.json` holds `format` (1), `rook`, `name`, `version`, `root`, `assets`, `packing` (the `assets` field of `rook.json`), `unused` (files that the code does not name), `output`, `release`, `offline`, `plugins` and the platform's `config`. With `--native`, `native` is true, `game.c` holds the program as C11 and `optimize` the compiler flag. With `--trust-plugins`, `components` lists the `sources`, `includes`, `defines` and `targets` of each plugin, whose files are in `plugins/components/NAME`. `plugins/rook_static_plugins.h` registers them. With `--watch`, `watch` is true, and every new version of the program appears as `update.rbc`. A tool must not use the network when `offline` is true. The tool's exit code becomes the exit code of `rook`. An executable named `rook-pack` in the same place packs the assets of `rook bundle`. It starts as `rook-pack DIR`, and its `project.json` has `name`, `root`, `assets`, `output`, `patch`, `packing` and `unused`. Set `ROOK_PLATFORM_TOOLS` to load tools from another directory.

## Packages

Rook supports a package registry, direct Git dependencies and local libraries. Every remote package must be a valid Rook library (`"type": "library"`) that passes static compilation and type-checking during admission; no package code or build script runs during installation.

### Registry

Browse the [package list](https://fanorisky.github.io/RookLang/packages.html)
or search from the command line. Try the scoreboard library in a new
application. The SDK includes it, so these commands also work without a
network connection.

```sh
rook search score --offline
rook new leaderboard
cd leaderboard
rook add registry:scoreboard@1.0.0 --offline
rook install --frozen --offline
```

Import `scoreboard`, create a board with `let scores = scoreboard.Scores()`,
then use `scores.submit("Ada", 42)` and `scores.best("Ada")`. The
[example source](../examples/scoreboard/src/lib.rk) includes a test.

`rook search` lists releases in descending SemVer order per package. The
optional query matches names and descriptions without regard to ASCII case.
`rook add registry:NAME` selects the latest stable version. Supply an exact
version or a range such as `registry:NAME@^1.2.0` to narrow the selection.
Prereleases require a prerelease comparator. An alias can be given with
`--as`.

The CLI checks the selected commit's tree hash, manifest name and exact
version before admitting the package. It writes the Git source and immutable
commit to `rook.json`. The version, commit, tree SHA-256 and transitive
dependencies are recorded in `rook.lock`. Builds and frozen installs then
work independently of the catalog. To switch a registry pin, remove the
dependency and add the desired release. Offline mode uses the verified Git
cache or an SDK Git bundle, when supplied. The SDK ships verified Git bundles
for scoreboard, sync, cdb, csv, geometry, panels, sheets, pixelkit, grid, locale, netplay, tilemaps, and the [native packages](plugins.md) mathx, sqlite and box2d.
Each works offline with an empty package cache. Native builds also require a
local toolchain and explicit trust.

From Rook 0.2.1, `rook search` and `rook add registry:NAME` first fetch the
current catalog from the Rook website with Git. If that fails, they print a
warning and use the last downloaded copy, or the copy in the SDK. With
`--offline`, they use only the SDK copy, installed under
`share/rook/registry`. Rook 0.2 always uses the SDK copy.

To use another catalog, set `ROOK_REGISTRY` to a local JSON file or to the
`https://` address of a Git repository with `index.json` at its root. Use only
trusted catalogs.

### Publish a package

1. Push the library to a public GitHub repository. Set its SemVer `version` in
   `rook.json`, commit, and tag the commit.
2. Run `rook package verify` in a clean checkout of that commit. It checks the
   library and prints its `sha256:...` tree hash.
3. Add a record to
   [registry/index.json](https://github.com/Fanorisky/RookLang/edit/main/registry/index.json)
   and open a pull request.

```json
{
  "name": "noise",
  "version": "1.0.0",
  "description": "Seeded 2D noise for terrain",
  "source": "github:you/rook-noise",
  "commit": "<40-character commit>",
  "integrity": "sha256:<hash from verify>"
}
```

- Use the library name from `rook.json`, in lowercase. A name belongs to the
  repository that registered it first.
- Keep records sorted by name, then from the oldest version to the newest.
- Add `"native": true` when the library has a `native` section.
- Several packages can share a repository. Keep each on its own branch, with its
  `rook.json` at the root. `rook.json` of a game then names the package after a
  `#`, as in `github:Fanorisky/RookLang#sync@COMMIT`. Rook 0.3 cannot read this form.
- A published version is permanent. Release a new version to fix a mistake.

The pull request check installs each new release from its repository and compares
the commit, hash, name and version. It never runs package code. A maintainer
reviews the request, and the package appears on the website after the merge.
To run the check yourself, use
`python3 tools/check-registry.py --rook build/rook --base origin/main`.

### Manifest fields (`rook.json`)

```json
{
  "name": "noise",
  "version": "1.0.0",
  "type": "library",
  "entry": "src/lib.rk",
  "rook": ">=0.2.0",
  "dependencies": {
    "util": "../util",
    "math": "github:Fanorisky/rook-math@^1.2.0"
  }
}
```

| Field | Requirement |
| --- | --- |
| `name` | Valid Rook identifier (`rook new rook-noise --lib` derives `"noise"`) |
| `entry` | Relative `.rk` file inside the package directory (`src/lib.rk` for libraries) |
| `version` | SemVer 2.0.0 version; required for Git libraries and `rook package verify` |
| `type` | `"library"` (required for Git packages), `"application"`, or `"game"` |
| `rook` | Optional SemVer toolchain constraint checked against `rook --version` |
| `dependencies` | Map of import alias to a local relative path or canonical Git specifier |
| `assets` | Optional settings for packing the assets, as a JSON object. The platform SDK defines its fields |
| `platforms` | Optional settings for each [platform target](#platform-targets), as JSON objects |

### Publishing a Git library

Create a library, validate it locally, and publish an immutable SemVer Git tag:

```sh
rook new rook-noise --lib
cd rook-noise
rook test
rook package verify
git init && git add . && git commit -m "Initial release"
git tag v1.0.0
```

Push the repository and tags to GitHub (for example `Fanorisky/rook-noise`). `rook package verify` checks the manifest schema, `"type": "library"`, SemVer `"version"`, entry containment, absence of symlinks or submodules, and static type-checking without executing code.

### Adding and managing dependencies

```sh
rook add Fanorisky/rook-noise
rook add Fanorisky/rook-noise@v1.0.0
rook add Fanorisky/rook-noise@^1.0.0 --as sfx
rook add Fanorisky/rook-noise@0123456789abcdef0123456789abcdef01234567
rook add ../util
```

Omitting `@...` selects the highest stable SemVer tag from the repository and records a caret constraint (`github:Owner/Repo@^X.Y.Z`) in `rook.json`. Dependencies are strictly encapsulated: each package can import only its own declared `dependencies`, its internal modules, and standard library modules. An import that matches both a dependency and an internal module is [an error](language.md#where-a-module-is-found).

| Command | Action |
| --- | --- |
| `rook add SPEC [--as ALIAS] [--offline]` | Fetch, verify, type-check, and record a Git or local dependency |
| `rook remove ALIAS` | Remove a dependency from `rook.json` and update `rook.lock` |
| `rook list` | List direct dependencies declared in `rook.json` |
| `rook install [--frozen] [--offline]` | Populate the package cache from `rook.lock` (or resolve and lock) |
| `rook update [ALIAS] [--offline]` | Re-resolve matching tags within `rook.json` version constraints |
| `rook tree [--offline]` | Display the resolved transitive dependency graph |
| `rook package verify [--offline]` | Verify that the current directory is a publishable Rook library |

Project commands (`check`, `test`, `run`, `build`, `bundle`, `emit-c`, `disasm`) also accept `--frozen` and `--offline`. Failed package operations abort transactionally without modifying `rook.json` or `rook.lock`.

### Lockfile (`rook.lock`) and package cache

When Git dependencies are present, Rook writes `rook.lock` with deterministic JSON recording each resolved package's canonical ID (`github:owner/repo`), version, exact 40-character Git commit SHA, `sha256:` directory-tree integrity digest, and dependency edges.

- **Commit pinning**: Subsequent `rook install`, `rook run`, and `rook build` runs fetch and verify the exact locked commit SHA and `sha256:` tree digest from `rook.lock`, even if an upstream Git tag is later moved. Use `rook update` to opt into newer tags.
- **Frozen builds**: Pass `--frozen` in CI to reject missing, stale, or mismatched `rook.lock` files without modifying the working tree.
- **Global cache and offline mode**: Extracted trees and bare Git mirrors live in `$ROOK_PKG_CACHE` (defaulting to `$XDG_CACHE_HOME/rook/pkg` or `~/.cache/rook/pkg`). Once cached, `--offline` builds and installs verify tree integrity locally with zero network calls.

### Local packages

Local relative directories continue to work without Git or version tags:

```sh
rook new util --lib
rook new demo
cd demo
rook add ../util
rook list
printf 'import util\nfn main() { print(greeting()) }\n' > src/main.rk
rook run
```

The last command prints `Hello from util!`. Run `rook remove util` to remove a dependency from the manifest while leaving the library directory in place.

## Checks

`rook check` compiles a program without running it. Since Rook 0.4 it also warns about keys that do not exist in `down()`, `pressed()` and `released()`:

```text
src/main.rk:1:24: warning: there is no key named "spcae". Did you mean "space"?
```

It reports file names that do not exist in `assets`, for [functions marked with `@asset`](advanced.md#file-names) and for the built-in `texture()` and `sound()`. `rook build`, `run`, `bundle` and `test` do the same, but `rook run` starts anyway.

## Tests

A source file can contain named tests without a `main` function. A test can use private declarations in the same file.

```rook
private fn damage(raw: Int) -> Int { return raw / 2 }

test "armor absorbs half" {
    assert(damage(8) == 4, "damage")
}
```

Save this as `armor.rk` and run `rook test armor.rk --filter "armor"`. Names must be unique within the file. Filtering uses a case-sensitive substring.

The runner discovers tests in the entry file and reachable modules inside the project directory. Each test runs in a fresh headless VM with a default limit of ten million instructions. Use `--limit N` to override it. A failed assertion or runtime error allows later tests to run. A failing test, compilation error, or empty selection returns exit code 1.

### Run tests on a device

`rook test` can run on a platform of the SDK, since Rook 0.4. With the Castrel SDK, this runs every test on the connected phone or in a browser:

```sh
rook test my_game --target android
rook test my_game --target web --filter "armor"
```

Each test starts fresh, as on the computer. The exit code is 1 if one fails, so the same command works in CI. Arguments after `--` go to the platform tool.

### What tests need

Tests require source. Ordinary runs and builds parse the test blocks and omit them from the program. Both `rook check` and the language server type-check them.

## Formatting

```sh
rook fmt
rook fmt src/main.rk tests
rook fmt --check
```

`rook fmt` rewrites files in place and prints the name of each file it changes. A directory includes its subdirectories, except `out`, `node_modules`, and names that start with a dot. `--check` changes nothing, lists the files that need formatting, and returns exit code 1 if there are any. Use it in CI.

The formatter sets indentation to four spaces, normalizes the spaces between tokens, moves an opening brace to the end of its line, and keeps at most one blank line in a row. It gives the contents of a block their own lines when the block spans several lines. Your other line breaks stay, since a newline can end a statement. It does not wrap long lines, and it does not change comments or the inside of `${...}`. There are no style options.

Before writing, the formatter parses its result and compares it with the original. A file with a syntax error stays unchanged.

## Documentation comments

Put `///` comments directly above a declaration, and `//!` comments at the top of a file to describe the module.

```rook
//! Damage rules.

/// Halves `raw`, rounding toward zero.
///
/// - Armor never heals.
fn damage(raw: Int) -> Int { return raw / 2 }

test "armor absorbs half" { assert(damage(8) == 4, "damage") }
```

`rook doc` writes `out/doc/index.html` and one page for each module inside the project that the entry file reaches. Use `-o DIR` to choose another directory. The pages list public and protected declarations with their signatures, and link the project's own types. Comments support paragraphs, `-` lists, `` `code` ``, fenced code blocks, and links. Run `rook doc FILE` for a single file and its imports.

## Debugging and profiling

```sh
rook debug examples/hello.rk
rook run examples/hello.rk --profile
rook run examples/hello.rk --limit 5000000
```

The debugger pauses before the first source line and displays the `(castle)` prompt.

| Command | Action |
| --- | --- |
| `s`, `step` | Step into a call or advance to the next line |
| `n`, `next` | Step over calls |
| `o`, `out` | Run until the function returns |
| `b 12`, `break rules.rk:12` | Set a breakpoint in the current file or in another one |
| `clear` | Remove all breakpoints |
| `c`, `continue` | Run to the next breakpoint or to completion |
| `locals`, `p name` | Show variables and what they hold |
| `bt` | Print the call stack |
| `q` | End the session |

Stops are line-based. Statements on one line may share a stop. A variable can keep its value after leaving a block until the function returns. A program that fails stops at the error first.

`rook debug --json` is for editors. The [CastleVM documentation](https://github.com/Fanorisky/CastleVM/blob/main/docs/runtime.md#debugger-protocol) describes its messages.

`rook run . --profile` selects the interpreter and writes function counts, instruction counts and timings to standard error. Each function's time includes nested calls and frame waits. Adding those times together counts the same work more than once.

For each collection, the VM writes a `Castle GC event` line. Read `pause_ms` for the length of the pause. The heap sizes before and after count managed objects, as does `heapSize()`. A single large byte buffer can change memory use considerably without adding many objects. Calling `collect()` pauses the current thread and changes the timing of later collections.

To measure a game with the JIT running, use the [Castrel frame report](https://fanorisky.github.io/CastrelEngine/guide/frame-times.html). C++ hosts can read [CastleVM's collection counters](https://github.com/Fanorisky/CastleVM/blob/main/docs/runtime.md#measuring-collection-pauses) between frames.

`--limit` counts Rook instructions, including native builds before C optimization. It does not limit allocations or the cost of a single host call.

## Editor integration

Associate `.rk` files with the `rook` language ID. Start `["rook", "lsp"]` from the directory containing `rook.json`. The server uses JSON-RPC over standard input and output, with `Content-Length` framing and full-document synchronization.

The server publishes diagnostics on open and change. It supports completion, hover, go-to-definition, references, highlights, rename, signature help, document symbols, and formatting. After a dot it lists the members of that value, also while the line does not compile yet. Inside `down("")` it lists the keys, and inside `texture("")` the matching files of the `assets` directory. This needs Rook 0.4. While a file does not compile, go-to-definition looks names up by their text and can find the wrong member. During a syntax error, completion may use the last successful compilation. A diagnostic reports the first error from each compilation.

References and rename cover all files of the project, also tests and files that are not saved. A method changes together with the methods that it overrides or implements. After a rename the server compiles the project again in memory. It refuses the change if something no longer compiles or a name would mean something else, and it refuses names from libraries, packages and generated code. The reply lists places that nobody can decide yet in `notes`, such as a generic function that is never called.

## Installation and updates

Try the [browser playground](#browser-playground) right away, install the SDK to work locally or [build the development version](#build-from-source).

### Install the SDK

The installers download the [Rook 0.6.0 SDK](https://github.com/Fanorisky/RookLang/releases/tag/v0.6.0), check its SHA-256 checksum and run `rook --version` before switching to it. They install under `~/.rook` without administrator rights. Omit the version option to get the latest release.

**Linux x86_64**

```sh
curl -fsSL https://fanorisky.github.io/RookLang/install.sh -o install.sh
sh install.sh --version 0.6.0
```

**Windows x86_64** in PowerShell

```powershell
Invoke-WebRequest -UseBasicParsing -Uri https://fanorisky.github.io/RookLang/install.ps1 -OutFile install.ps1
.\install.ps1 -Version 0.6.0
```

Open a new terminal and run `rook --version` and `castlevm --version`. If PowerShell blocks the script, you can [unpack the SDK manually](#verify-an-archive).

| Linux | Windows | Effect |
| --- | --- | --- |
| `--version X.Y.Z` | `-Version X.Y.Z` | Install this version instead of the newest one |
| `--dir DIR` | `-Dir DIR` | Install there instead of `~/.rook` |
| `--no-path` | `-NoPath` | Do not change `PATH` |
| `--force` | `-Force` | Install Rook although Castrel Engine, which contains it, is present |

### Verify an archive

Download the archive and the corresponding checksum file into one directory. For **Linux**, use the [SDK](https://github.com/Fanorisky/RookLang/releases/download/v0.6.0/rook-0.6.0-linux-x86_64.tar.gz) and [SHA-256 checksums](https://github.com/Fanorisky/RookLang/releases/download/v0.6.0/rook-0.6.0-SHA256SUMS.txt).

```sh
sha256sum --check --ignore-missing rook-0.6.0-SHA256SUMS.txt
```

Check that the SDK line ends in `OK` before extracting it. The same checksum file covers the [source archive](https://github.com/Fanorisky/RookLang/releases/download/v0.6.0/rook-0.6.0-source.tar.gz), which includes CastleVM.

```sh
tar -xzf rook-0.6.0-linux-x86_64.tar.gz
export PATH="$PWD/rook-0.6.0-linux-x86_64/bin:$PATH"
rook --version
```

For **Windows**, use the [ZIP](https://github.com/Fanorisky/RookLang/releases/download/v0.6.0/rook-0.6.0-windows-x86_64.zip) and [Windows checksum](https://github.com/Fanorisky/RookLang/releases/download/v0.6.0/rook-0.6.0-windows-SHA256SUMS.txt). In PowerShell, run the following commands from the download directory.

```powershell
$zip = 'rook-0.6.0-windows-x86_64.zip'
$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash
$sums = Get-Content -LiteralPath 'rook-0.6.0-windows-SHA256SUMS.txt'
if ($sums -notcontains "$hash  $zip") { throw "Checksum mismatch" }
Expand-Archive -LiteralPath $zip -DestinationPath .
$env:Path = "$PWD\rook-0.6.0-windows-x86_64\bin;$env:Path"
rook --version
```

Keep the SDK directory intact. These commands put its `bin` directory on the path for the current shell.

### Upgrade an SDK installed by the script

`versions` in the installation directory holds the selected version and the one before it, and `current` points to the selected one. To uninstall, delete the directory and remove its line from your shell profile, or its entry from the user variable `Path` on Windows.

| Command | Effect |
| --- | --- |
| `rook upgrade` | Install the newest version |
| `rook upgrade --check` | Only say whether there is one |
| `rook upgrade --version X.Y.Z` | Switch to a version, also an older one |
| `rook upgrade --notify off` | Stop the daily check. `on` starts it again |

Once a day, commands such as `rook run` ask GitHub in the background for the newest version number, and mention a newer version when they end. They never install it. The check runs only in a terminal, and not when the variable `CI` is set. These commands work in an SDK that an installer set up. `rook update` is a different command for the dependencies of a project.

### Build from source

Install the [build prerequisites](https://fanorisky.github.io/RookLang/download.html#source) for your system. A recursive clone includes the version of CastleVM that Rook expects.

```sh
git clone --recurse-submodules https://github.com/Fanorisky/RookLang.git
cd RookLang
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
export PATH="$PWD/build:$PATH"
rook run examples/hello.rk
```

For the exact 0.6.0 sources, add `--branch v0.6.0` to the clone command or unpack the verified source archive and start at the CMake step. After pulling changes into an existing checkout, run `git submodule update --init --recursive` before rebuilding.

## Build environment

The CLI uses the compilers selected by CMake. A downloaded SDK that does not find them there searches `PATH` for the same names. To override them, set `CC` and `CXX` to executable names or paths without extra arguments. The C compiler must support `-std=c11`, `-fexceptions`, and `-ffp-contract=off`.

An installed CLI normally locates the SDK relative to itself. Set `ROOK_HOME` to a complete installation prefix only when overriding that layout. Unset it before switching between standalone Rook and Castrel. See the [development guide](../CONTRIBUTING.md) for sanitizer builds and dependency updates.
