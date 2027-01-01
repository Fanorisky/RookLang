# Changelog

## Unreleased

## 0.6.0

- Updated CastleVM to reuse the collector's work list and mark dense arrays of scalar records in blocks. Game hosts can spread heap sweeping across frames and measure pauses with the JIT running.
- Fixed a WebAssembly table error that made the playground fall back to the interpreter on later runs.
- `time.parse` and `time.format` handle signed years, including offsets that cross year 0000 or 9999.
- The compiler catches more invalid operators and arguments in unused generic functions.
- Calls that omit an `@asset` path now check the default file too.
- Renaming a local to `str` no longer changes string interpolation.
- `?` now copies structs out of `Option` and `Result`. Calling a method on the extracted struct could change a stored map key.
- New projects and examples use `.rk`. Existing `.rook` files still work. When both names exist in one folder, imports prefer `.rk`.
- Castrel benchmarks load one copy of the game loop and report the first frame separately.

## 0.5.0

### Language and compiler

- Rook warns about discarded tasks and results. Use `await` to run a task, `match` or `?` to handle a result, and `_ = expression` to intentionally discard a value. A local named `_` keeps its existing assignment rules.
- `match` recognizes exhaustive combinations of nested enum variants, tuples and Boolean values. Guards see the original tuple even if an earlier guard changes the source.
- The compiler checks return paths and known scalar types in generic functions and methods before use. Previously accepted libraries with errors in unused definitions may need a fix. Errors in specialized bodies name the specialization and point to the use that requested it.
- An unknown name behind an import says which one, as in `unknown variable 'data.itemSwrd'. Did you mean 'data.itemSword'?`.
- Native programs leave out functions and methods that cannot run. They build faster and get smaller.
- Packages for a platform leave out the same functions, so games in a browser download less and start sooner. They no longer contain the folders of the computer that built them.
- `collections.copy(items)` makes an independent array. Objects and arrays inside it keep their references.

### Generated code

- Generators can take several files, as in `@generate pages.page("menu.ui", "menu.style")`. Errors in code that a generator copies with `meta.copied` point to the line and column of the file.
- Generators can warn about a place in their files with `meta.warning`.
- Generators can read binary files. `meta.File` has the content as `bytes`, and an error can start with its line and column, as in `3:7: message`.
- `texture()` takes `.aseprite` files in the check of asset names.

### Debugging and running programs

- `rook debug` takes breakpoints as `FILE:LINE`, steps out of functions with `out`, shows what objects, enums and collections hold, and stops where a program fails. `rook debug --json` lets an editor drive it.
- `rook debug` keeps the names of variables that closures share.
- `process.start` returns a running program. Write to its input, read its output as it appears, wait for its end or stop it.
- Built programs get words on the command line without `--` in front of them.
- `rook bundle --bytecode` needs no C compiler. The bundle runs in a copy of CastleVM.
- `rook run --watch` compiles changes in the background, so the program no longer stops for a moment.

### Editors

- The language server renames a name in all files of a project, finds its uses, highlights them and shows the parameters of a call. It refuses a rename that would break the project or change what a name means.
- The language server suggests names from the code itself, also while a file has errors. It knows variables, parameters, the names of `for` and `match`, and the types of tuples, generics and lambdas. It offers modules to import and writes the import, methods to override with their body, and the variants that a `match` still lacks. Behind a value of unknown type it suggests nothing.
- Suggestions no longer wait until a large project was checked. The compiler is faster for programs with many classes.
- Go-to-definition finds the right member when several classes use the same name.

### Packages

- `geometry` has noise, triangulation, cells around points, hulls and polygons.
- `panels` builds interfaces for Castrel 0.5 from a file with a style sheet.
- Three new packages. `sheets` turns Aseprite files and sprite sheets into animations and regions with checked names, `csv` reads tables into structs, and `pixelkit` shades, recolors, outlines and packs pictures.

## 0.4.0

- Libraries can write code while a program compiles. `@derive(sync.Synced)` adds the methods of an interface to a struct, class or enum, and `@generate cdb.types("data.cdb")` declares types from a file. [Macros and generated code](docs/generators.md) shows how to use and write them, and `rook expand` prints what they wrote.
- Two new packages use this. `sync` sends only the changes of a struct over a network, and `cdb` reads the files of the CastleDB editor.
- Enums can implement interfaces and have methods.
- `core.expect` takes the value of a result that must not fail.
- `@asset("png")` before a function says that it takes the name of a file. `rook check`, `build`, `bundle` and `test` then report names that do not exist in the project's `assets` directory, `rook run` warns about them, and the language server completes them. The built-in `texture()` and `sound()` are checked the same way.
- `rook check`, `build`, `run` and editors warn when `down()`, `pressed()` or `released()` get the name of a key that does not exist, and suggest the nearest one.
- After a dot, the language server completes the members of that value, also while the line does not compile yet. Inside `down("")` it lists the keys.
- `json` converts enums with values, as in `{"Poison": {"time": 3}}`, and structs that implement `json.Key`, as plain text. `json.links` lists the keys in a value.
- `@asset("json", check)` runs a function on the text of the file while compiling, and reports mistakes with their line in that file.
- `rook bundle` lets the SDK put the assets into one file. `--loose` keeps the folder, and `--patch` writes only what changed since an earlier bundle.
- `rook test --target PLATFORM` runs each test on a device or in a browser.
- `rook bundle` copies the shared libraries that a player may not have, into `lib` on Linux and next to the program on Windows.
- `--native` and `--trust-plugins` work with `--target PLATFORM`. The platform compiles the game and its plugins for its devices.
- `rook run --target PLATFORM --watch` compiles changed sources and hands them to the platform, which can update a running game on a device.
- HTTPS and `wss` clients trust the certificates of Windows and Android without further settings.
- `http.get` and `http.send` work in web builds, where the browser sends the request.

## 0.3.0

- Install Rook on Linux and Windows with one command, and keep it current with `rook upgrade`. It checks the SHA-256 checksum of every download and can go back with `--version`. Once a day, `rook` looks for a new version and mentions it. `rook upgrade --notify off` turns that off.
- Download a ready SDK for Windows. It needs no MinGW libraries. Native builds find `gcc` and `g++` in `PATH`.
- Run programs with a JIT compiler. `rook run`, `rook test` and `castlevm` compile functions to machine code on x86-64 and ARM64. The [benchmark results](benchmarks/RESULTS.md) list its speed. `--debug`, `--profile` and `--limit` still use the interpreter, and so does `--interpret`. In a browser, the same compiler turns the program into WebAssembly.
- Generate typed C for native builds. Numbers, fields and array elements are plain C values, method calls go through a table, and small functions and records need no runtime calls.
- Collect garbage with shorter pauses, and allocate small objects several times faster.
- Test compiled code against the interpreter with random programs.

Native callbacks in C need a change:

- `rook/castle.h` no longer has `cv_add` and the other arithmetic helpers. Calculate with the members of `CvValue`, for example `cv_int(2 * args[0].i)`.
- C++ callbacks read numeric arrays with `rook::elements<T>(value)`.
- Rebuild C code from `rook emit-c` with this release. Older output does not link.

- Give every module its own names. Two modules, packages, or SDK modules can declare the same type or function without a conflict, and [the rules for names and identity](docs/language.md#modules-and-imports) are now specified.
- Export another module's names with `public import`.
- Show the declaring files when two types with the same name do not match, and say which module declares an unknown name.
- Show source names in stack traces, profiles, disassembly, and `str(object)`. This part needs the matching CastleVM.

Some programs that compiled by accident need a change:

- Names from a module that is only imported indirectly are no longer visible. Import that module, or have the module in between use `public import`.
- Enum variants follow the same rule. After `import a as b`, write `b.Side.Left`, or use `Left` where a `Side` is expected.
- An import that names both a dependency and a file of the same project or package is an error. The dependency used to win.
- A file of the project no longer replaces an SDK module inside the SDK itself.
- A module no longer imports itself. Its name reaches a dependency or the SDK instead.

## 0.2.3 (part of 0.3.0)

Existing Rook 0.2 source compiles unchanged.

- Look up `collections.Map` entries in constant time. The insertion order and the matching rules stay the same. Add `values()` and `items()`.
- Add `collections.Set`, stable `sorted` and `sort`, and the array helpers `any`, `all`, `indexOf`, `contains`, `slice`, `concat`, `reversed`, and `insert`.
- Add the `strings` module for searching, splitting, joining, trimming, and converting text.
- Add the `math` module with logarithms, inverse trigonometry, rounding, and integer helpers.
- Add `io` for standard input and error, `encoding` for Base64 and hexadecimal, and `crypto` for SHA-256, HMAC, and secure random bytes.
- List, describe, append to, rename, and copy files with `fs`.
- Pause a task with `await time.sleep(ms)`, and convert dates with `time.DateTime` and ISO 8601 text.
- Allow 4,096 nested calls instead of 256 in the VM and native builds. Stack traces of deep recursion are shortened.
- Shorten garbage collection pauses, and collect sooner when a program creates many large texts.
- Add the packages `grid`, `locale`, `netplay`, and `tilemaps` to the registry and the offline bundles.
- Connect from web builds with `websocket.connect`.
- Compiled programs use RBC 9 and need CastleVM 0.2.2. CastleVM still loads RBC 1 through 8.

## 0.2.2 (part of 0.3.0)

- Group values in tuples such as `(String, Int)`, read elements with `pair.0`, and unpack them with `let (name, score) = pair`, `for (name, score) in scores`, and `match` patterns.
- Return an error to the caller with `value()?` on `core.Result<T, E>` and `core.Option<T>`. `await task()?` checks the awaited result.
- Give trailing parameters of functions, methods, and constructors a default value, as in `fn box(width: Int, height: Int = width)`.
- Format source with `rook fmt`, or check it in CI with `rook fmt --check`. The language server supports formatting too.
- Write HTML documentation from `///` and `//!` comments with `rook doc`.

## 0.2.1 (part of 0.3.0)

Existing Rook 0.2 source compiles unchanged.

- Read a `core.Option<T>` with `option ?? fallback`. The fallback runs only when the option is empty.
- Add `&`, `|`, `^`, `~`, `<<`, and `>>` for `Int`, their compound assignments, and operator overloads. They bind tighter than comparisons. A shift count outside 0 to 63 raises an error.
- Convert structs with `json.encode(value)` and `json.decode<T>(text)`. The compiler generates the conversion and reports the path of an invalid field.
- Run functions in parallel with the new `thread` module: `thread.spawn`, `thread.map`, and typed `thread.Channel<T>` messages. Workers have separate memory, and values are copied between them.
- Infer a field's type from its initial value, as in `var items = Map<String, Int>()`.
- Fetch the current catalog from the Rook website in `rook search` and `rook add registry:NAME`, and fall back to the last download or the SDK copy. `--offline` still uses only the SDK copy.
- Under `rook run --watch`, retry an edit that an active function or suspended coroutine blocks, and name the declaration that requires a restart.
- Search, split and replace text with the `regex` module. Each search takes linear time, and compilation reports the position of a mistake.
- Exchange bytes and lines over TCP with the `tcp` module, with optional TLS, and messages with the `websocket` module. Both provide clients and servers.
- Compiled programs use RBC 8 and need a CastleVM build that supports it. CastleVM still loads RBC 1 through 7.
- Build and run on platforms of an SDK with `rook build --target NAME` and `rook run --target NAME`, and check their tools with `rook doctor`. The Castrel SDK provides `android` and `web`.
- Run bytecode 20 to 25% faster on every platform with the new CastleVM interpreter.
- Add the `platforms` field to `rook.json` for platform settings.
- Open projects on Windows in folders with characters outside the system code page, such as `C:\Users\José\日本`. Paths on the command line need Windows 10 version 1903 or newer. `--native` builds still fail there, because GCC cannot open such paths.

## 0.2.0

### Upgrading

- From 0.1.0, `String.length` and `substring` count Unicode scalar values instead of bytes. Convert with `bytes.encodeUtf8` to work with byte offsets.
- From 0.1.0, compiled programs use RBC 7 and need CastleVM 0.2.0 or newer, which still loads RBC versions 1 through 7.
- From earlier development builds, use `process.runBlocking` in synchronous code or `await process.run(...)` in an async function. Custom task implementations require `cancel()` and `cancelled()`.

### Language and standard library

- Let a `return` expression start on the next line. Infer a parameter type when the body or a call fixes it.
- Add `async fn`, `await`, typed `Task<T>`, async `main`, and asynchronous `process.run` with `runBlocking` for synchronous callers.
- Support cooperative task cancellation, preserve expression values across `await`, and report task, HTTP and GC activity with `--profile`.
- Add HTTP/1.1 clients, concurrent request handlers and TLS with pinned mbedTLS and llhttp source archives.
- Import `json`, `fs`, `path`, `env`, and `time` for application data and system APIs.
- Add `bytes` and `process` modules, binary file I/O, UTF-8 conversion, and direct child-process execution.

### Performance

- Compile numeric operations, local records, direct calls, and eligible arrays to typed C11 code. Keep instruction accounting available through `--profile` and `--limit`.
- Tune native builds and bundles with `-O2`, `-O3`, `--lto`, and `--cpu-native`.
- Use `Float32` for single-precision calculations and compact native storage. The compiler emits RBC 7 and accepts bytecode versions 1 through 7.
- Measure runtime, allocations, memory use, and frame times with the [benchmark suite](benchmarks/README.md).

### Toolchain

- Build Rook and CastleVM on Linux, macOS and Windows with MinGW-w64.
- On Windows, reject symlinks and junctions inside packages, load offline bundles through MSYS2 Git, and serve LSP messages with intact headers and file URIs.
- Search the SDK registry, select versions, and pin verified Git trees for frozen and offline installs. The SDK includes the scoreboard library.
- Keep every `rook.json` field when `rook add` or `rook remove` edits dependencies.
- Under `rook run --watch`, refuse edits that reorder enum variants or lambdas, follow newly imported files, and set `ROOK_WATCH=1`.

### Native plugin SDK 1.0.0

- Add typed native packages for the interpreter and C11. The compiler records
  signatures in the RBC 7 external table. Existing bytecode stays compatible.
- Pin [CastleVM's plugin ABI 1.0](docs/plugins.md), check versioned component
  dependencies and lock native source trees alongside package commits.
- Require explicit approval for plugin builds and loading. Support source-first
  builds, verified prebuilts and static CMake staging for Android and Web.
- Ship mathx, SQLite and Box2D through the SDK's offline registry.

## 0.1.0

Rook provides a statically typed language, a compiler, a standard library, and development tools for Linux.

### Language

- Classes with virtual methods, custom constructors, access modifiers, and operators
- Value structs, payload enums, and exhaustive pattern matching
- Interfaces, traits, constrained generics, and module namespaces
- First-class functions, closures, bound methods, and cooperative coroutines
- String interpolation, constants, compile-time functions, conditional compilation, and expression macros

### Toolchain

- Compile to RBC 3 for [CastleVM](https://github.com/Fanorisky/CastleVM) or build native executables through C11.
- Create applications and libraries, manage local packages, and run each test in an isolated VM.
- Inspect bytecode, debug by source line, profile functions, and use the language server over standard I/O.
- Embed the compiler in C++ or host bytecode in C using the [included examples](examples/embedding).

The [standard library](docs/collections.md) provides optional values, results, array operations, queues, and ordered maps. [Castrel Engine](https://github.com/Fanorisky/CastrelEngine) supplies the game template, graphics, audio, and input.
