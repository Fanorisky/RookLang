# Application standard library

[Overview](../README.md) · [CLI and projects](toolchain.md) · [Core and collections](collections.md)

The `json`, `fs`, `path`, `env`, `time`, `bytes`, and `process` modules ship with the Rook SDK. Import the modules you use. The same APIs are available from source, RBC 7 bytecode and native executables.

## JSON

```rook
import json

fn main() {
    match json.parse("{\"score\":42,\"labels\":[\"rook\",null]}") {
        Ok(value) => {
            match json.stringify(value) {
                Ok(text) => print(text)
                Err(error) => assert(false, error)
            }
        }
        Err(error) => assert(false, error)
    }
}
```

- `parse(text: String) -> core.Result<Value, String>` reads one JSON value. `stringify(value: Value) -> core.Result<String, String>` writes compact JSON.
- `Value` has variants `Null`, `Boolean(Bool)`, `Number(String)`, `Text(String)`, `Array([Value])`, and `Object(collections.Map<String, Value>)`. Objects preserve key insertion order. A repeated key replaces the previous value and retains the key's original position.
- `Number` stores the original spelling, including exponent, trailing fractional zeros, or minus sign on zero. `fromInt(Int) -> Value` constructs a number. `fromFloat(Float) -> core.Result<Value, String>` constructs a number from a finite float.
- `asInt(Value) -> core.Result<Int, String>` accepts an integer spelling within the signed 64-bit range. `asFloat(Value) -> core.Result<Float, String>` converts to binary64 and reports out-of-range values. Both return `Err` for non-numbers.
- The parser validates UTF-8 and accepts JSON Unicode escapes, including surrogate pairs. The serializer reports invalid number spellings and invalid UTF-8. Both limit container nesting to 128 levels.

## Files and paths

`fs` operates on UTF-8 text. Paths resolve from the process's current working directory. A filesystem error returns `Err(message)`.

| Function | Success value inside `core.Result<T, String>` |
| --- | --- |
| `readText(path: String)` | File contents as `String` |
| `writeText(path: String, text: String)` | Number of bytes written as `Int`. Creates a file or truncates an existing file. |
| `exists(path: String)` | `Bool` indicating whether the path exists |
| `createDirs(path: String)` | `Bool` indicating whether a directory was created. Creates missing parents. |
| `remove(path: String)` | `Bool` indicating whether a file, symlink, or empty directory was removed |

`path.join(base, child)` joins two paths and normalizes `.` and `..` lexically. An absolute child replaces the base on Linux. `path.parent(value)`, `path.name(value)`, and `path.extension(value)` return the parent path, final component, and final extension including the dot. These functions take and return strings and perform no filesystem I/O.

## Environment and time

- `env.args() -> [String]` returns arguments after the `--` separator in `rook run`, `rook debug`, `rook test`, `castlevm`, and generated native binaries. The array is empty when there are no application arguments.
- `env.get(name: String) -> core.Option<String>` reads the process environment and distinguishes a missing variable from an empty string. `env.currentDir() -> core.Result<String, String>` returns the current working directory.
- `time.unixMillis() -> Int` returns milliseconds since the Unix epoch. `time.monotonicMillis() -> Int` returns a monotonic clock reading with an unspecified epoch and is suitable for elapsed time.
- `time.sleepMillis(ms: Int)` blocks the current thread. A negative duration raises a runtime error.

## Bytes and processes

`bytes.fromArray([Int]) -> core.Result<Bytes, String>` validates that every value is between 0 and 255. `toArray(Bytes) -> [Int]`, `length(Bytes) -> Int`, `get(Bytes, index) -> Int`, `set(Bytes, index, value)`, `slice(Bytes, start, count) -> Bytes`, and `concat(Bytes, Bytes) -> Bytes` provide byte-level access. Invalid indices or byte values raise runtime errors. `encodeUtf8(String) -> core.Result<Bytes, String>` and `decodeUtf8(Bytes) -> core.Result<String, String>` reject invalid UTF-8.

`fs.readBytes(path: String) -> core.Result<Bytes, String>` and `fs.writeBytes(path: String, data: Bytes) -> core.Result<Int, String>` preserve every byte, including NUL.

`process.run(executable: String, args: [String]) -> Task<core.Result<Completed, String>>` starts an executable directly without a shell. Await the task to receive the result. `process.runBlocking(executable: String, args: [String]) -> core.Result<Completed, String>` is available for synchronous CLI and test code. `process.Completed` contains `exitCode: Int`, `stdout: Bytes`, and `stderr: Bytes`. A launch failure returns `Err`. A process with a nonzero exit status still returns `Ok`. A process terminated by a signal reports `128 + signal number`. The child inherits the parent environment and working directory.
