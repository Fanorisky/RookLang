# Library reference

Every public name of the standard library. `import json` makes a module available, and the built-in functions need no import. This page is written from the source of the library by `tools/library-reference.py`.

## Values

### core

Values that may be missing, and results that may fail. [Read the guide](collections.md#optional-values-and-results).

```rook ignore
enum Option<T> { None, Some(value: T) }
enum Result<T, E> { Ok(value: T), Err(error: E) }
fn valueOr<T>(option: Option<T>, fallback: T) -> T
fn orElse<T>(option: Option<T>, fallback: fn() -> T) -> T
// The value of a result that must not fail. An error stops the program with its message.
fn expect<T>(result: Result<T, String>) -> T
fn mapOption<T, U>(option: Option<T>, transform: fn(T) -> U) -> Option<U>
fn mapResult<T, E, U>(result: Result<T, E>, transform: fn(T) -> U) -> Result<U, E>
```

### collections

Array helpers, maps, sets and queues. [Read the guide](collections.md).

```rook ignore
fn map<T, U>(items: [T], transform: fn(T) -> U) -> [U]
fn filter<T>(items: [T], keep: fn(T) -> Bool) -> [T]
fn fold<T, U>(items: [T], initial: U, step: fn(U, T) -> U) -> U
fn find<T>(items: [T], predicate: fn(T) -> Bool) -> core.Option<T>
fn any<T>(items: [T], predicate: fn(T) -> Bool) -> Bool
fn all<T>(items: [T], predicate: fn(T) -> Bool) -> Bool
fn indexOf<T>(items: [T], value: T) -> Int
fn contains<T>(items: [T], value: T) -> Bool
fn slice<T>(items: [T], start: Int, count: Int) -> [T]
// Copy the array. Structs copy by value. Class instances and nested arrays stay shared.
fn copy<T>(items: [T]) -> [T]
fn concat<T>(left: [T], right: [T]) -> [T]
fn reversed<T>(items: [T]) -> [T]
fn insert<T>(items: [T], index: Int, value: T)
fn sorted<T>(items: [T], before: fn(T, T) -> Bool) -> [T]
fn sort<T>(items: [T], before: fn(T, T) -> Bool)
class Queue<T> {
    fn size() -> Int
    fn push(value: T)
    fn clear()
    fn peek() -> core.Option<T>
    fn pop() -> core.Option<T>
}
const SMALL_MAP = 8
class Map<K, V> {
    fn size() -> Int
    fn clear()
    fn contains(key: K) -> Bool
    fn set(key: K, value: V)
    fn get(key: K) -> core.Option<V>
    fn remove(key: K) -> Bool
    fn keys() -> [K]
    fn values() -> [V]
    fn items() -> [(K, V)]
}
class Set<T> {
    fn size() -> Int
    fn clear()
    fn contains(value: T) -> Bool
    fn remove(value: T) -> Bool
    fn values() -> [T]
    fn add(value: T) -> Bool
    fn addAll(values: [T])
    fn union(other: Set<T>) -> Set<T>
    fn intersection(other: Set<T>) -> Set<T>
    fn difference(other: Set<T>) -> Set<T>
}
```

### strings

Search, split and change text. [Read the guide](application.md#text-and-numbers).

```rook ignore
// The position of the first match, or `None`.
fn indexOf(text: String, part: String, from: Int = 0) -> core.Option<Int>
// The position of the last match, or `None`.
fn lastIndexOf(text: String, part: String) -> core.Option<Int>
fn contains(text: String, part: String) -> Bool
fn startsWith(text: String, prefix: String) -> Bool
fn endsWith(text: String, suffix: String) -> Bool
// Split at every separator and keep empty parts. An empty separator splits the text into its characters.
fn split(text: String, separator: String) -> [String]
// Split into lines that end with `\n` or `\r\n`. A final line break adds no line.
fn lines(text: String) -> [String]
fn join(parts: [String], separator: String = "") -> String
// Replace every match from left to right. An empty `part` changes nothing.
fn replace(text: String, part: String, replacement: String) -> String
// Remove ASCII spaces, tabs, and line breaks from both ends.
fn trim(text: String) -> String
fn trimStart(text: String) -> String
fn trimEnd(text: String) -> String
// Change the ASCII letters. Other characters keep their case.
fn upper(text: String) -> String
fn lower(text: String) -> String
fn repeat(text: String, count: Int) -> String
// Fill up to `width` characters in front of the text.
fn padStart(text: String, width: Int, fill: String = " ") -> String
// Fill up to `width` characters after the text.
fn padEnd(text: String, width: Int, fill: String = " ") -> String
// Order by Unicode scalar values: -1, 0, or 1.
fn compare(left: String, right: String) -> Int
fn chars(text: String) -> [String]
fn codePoints(text: String) -> [Int]
fn fromCodePoints(points: [Int]) -> core.Result<String, String>
// Read a decimal integer. The whole text must match.
fn parseInt(text: String) -> core.Option<Int>
// Read a finite decimal number such as `-2`, `0.5`, or `1e3`. The whole text must match.
fn parseFloat(text: String) -> core.Option<Float>
// Write a number with a fixed count of decimal places.
fn fixed(value: Float, places: Int) -> String
```

### math

Logarithms, angles, rounding and integer helpers. [Read the guide](application.md#text-and-numbers).

```rook ignore
const PI = 3.141592653589793
const TAU = 6.283185307179586
const E = 2.718281828459045
const MAX_INT = 0x7fffffffffffffff
const MIN_INT = -MAX_INT - 1
fn tan(radians: Float) -> Float
fn asin(value: Float) -> Float
fn acos(value: Float) -> Float
fn atan(value: Float) -> Float
fn exp(value: Float) -> Float
// Natural logarithm. Zero gives negative infinity and a negative number gives NaN.
fn log(value: Float) -> Float
fn log2(value: Float) -> Float
fn log10(value: Float) -> Float
// Round to the nearest whole number, and halves away from zero.
fn round(value: Float) -> Float
fn trunc(value: Float) -> Float
fn hypot(x: Float, y: Float) -> Float
// Floating-point remainder with the sign of `value`.
fn remainder(value: Float, divisor: Float) -> Float
fn isNaN(value: Float) -> Bool
fn isFinite(value: Float) -> Bool
fn sign(value: Float) -> Int
fn minInt(a: Int, b: Int) -> Int
fn maxInt(a: Int, b: Int) -> Int
fn absInt(value: Int) -> Int
fn clampInt(value: Int, low: Int, high: Int) -> Int
// Division that rounds toward negative infinity.
fn floorDiv(value: Int, divisor: Int) -> Int
// Remainder with the sign of the divisor, useful for wrapping an index.
fn floorMod(value: Int, divisor: Int) -> Int
```

### regex

Regular expressions. [Read the guide](application.md#regular-expressions).

```rook ignore
class Match {
    var text: String
    var start: Int
    var end: Int
    var groups: [core.Option<String>]
    var names: [String]
    fn group(index: Int) -> core.Option<String>
    fn named(name: String) -> core.Option<String>
}
class Regex {
    var pattern: String
    var flags: String
    var names: [String]
    fn test(text: String) -> Bool
    fn find(text: String) -> core.Option<Match>
    fn findAll(text: String) -> [Match]
    fn split(text: String) -> [String]
    fn replace(text: String, template: String) -> core.Result<String, String>
    fn replaceWith(text: String, transform: fn(Match) -> String) -> String
}
fn compileWith(pattern: String, flags: String) -> core.Result<Regex, String>
fn compile(pattern: String) -> core.Result<Regex, String>
fn escape(text: String) -> String
```

### time

Clocks, pauses and dates. [Read the guide](application.md#environment-and-time).

```rook ignore
fn unixMillis() -> Int
fn monotonicMillis() -> Int
// Block the whole thread. Use `await sleep(ms)` in async functions.
fn sleepMillis(ms: Int)
// Wait while other tasks continue.
async fn sleep(ms: Int)
// A date and time in UTC. Months and days start at one.
struct DateTime {
    var year: Int
    var month: Int
    var day: Int
    var hour: Int = 0
    var minute: Int = 0
    var second: Int = 0
    var millisecond: Int = 0
}
const DAY = 86400000
// Split milliseconds since 1970 into calendar fields.
fn fromUnixMillis(ms: Int) -> DateTime
fn toUnixMillis(date: DateTime) -> Int
fn now() -> DateTime
// 0 is Sunday and 6 is Saturday.
fn weekday(date: DateTime) -> Int
fn daysInMonth(year: Int, month: Int) -> Int
// Write ISO 8601 text such as `2026-01-31T09:05:00.000Z`. Years outside 0000 through 9999 have a sign and at least six digits.
fn format(date: DateTime) -> String
// Read ISO 8601 text and convert it to UTC. The year is four digits or a sign and six to nine digits. A date can include a time with optional seconds, fraction and offset. A time without an offset is UTC. The instant must fit in signed 64-bit Unix milliseconds.
fn parse(text: String) -> core.Result<DateTime, String>
```

## Data

### json

Read and write JSON, also as structs. [Read the guide](application.md#json).

```rook ignore
enum Value { Null, Boolean(value: Bool), Number(lexeme: String), Text(value: String), Array(items: [Value]), Object(fields: collections.Map<String, Value>) }
fn fromInt(value: Int) -> Value
fn fromFloat(value: Float) -> core.Result<Value, String>
fn asInt(value: Value) -> core.Result<Int, String>
fn asFloat(value: Value) -> core.Result<Float, String>
fn parse(text: String) -> core.Result<Value, String>
fn stringify(value: Value) -> core.Result<String, String>
interface Key {}
struct Link {
    var path: String
    var type: String
    var id: String
}
fn links<T>(value: T) -> [Link]
fn toValue<T>(value: T) -> core.Result<Value, String>
fn fromValue<T>(value: Value) -> core.Result<T, String>
fn encode<T>(value: T) -> core.Result<String, String>
fn decode<T>(text: String) -> core.Result<T, String>
```

### bytes

Raw bytes. [Read the guide](application.md#bytes-and-processes).

```rook ignore
fn fromArray(values: [Int]) -> core.Result<Bytes, String>
fn toArray(value: Bytes) -> [Int]
fn length(value: Bytes) -> Int
fn get(value: Bytes, index: Int) -> Int
fn set(value: Bytes, index: Int, byte: Int)
fn slice(value: Bytes, start: Int, count: Int) -> Bytes
fn concat(left: Bytes, right: Bytes) -> Bytes
fn encodeUtf8(value: String) -> core.Result<Bytes, String>
fn decodeUtf8(value: Bytes) -> core.Result<String, String>
```

### encoding

Base64 and hexadecimal. [Read the guide](application.md#digests-and-encodings).

```rook ignore
fn base64(data: Bytes) -> String
// Decode standard Base64. Padding is required.
fn fromBase64(text: String) -> core.Result<Bytes, String>
// Base64 for URLs and file names, without padding.
fn base64Url(data: Bytes) -> String
fn fromBase64Url(text: String) -> core.Result<Bytes, String>
fn hex(data: Bytes) -> String
fn fromHex(text: String) -> core.Result<Bytes, String>
```

### crypto

Digests and random bytes. [Read the guide](application.md#digests-and-encodings).

```rook ignore
fn sha256(data: Bytes) -> Bytes
fn hmacSha256(key: Bytes, message: Bytes) -> Bytes
// Unpredictable bytes from the operating system's entropy, for tokens and keys.
fn randomBytes(count: Int) -> Bytes
// Compare secrets without revealing the position of the first difference.
fn secureEqual(left: Bytes, right: Bytes) -> Bool
```

## Files and system

### fs

Files and directories. [Read the guide](application.md#files-and-paths).

```rook ignore
fn readText(path: String) -> core.Result<String, String>
fn writeText(path: String, text: String) -> core.Result<Int, String>
fn readBytes(path: String) -> core.Result<Bytes, String>
fn writeBytes(path: String, data: Bytes) -> core.Result<Int, String>
fn exists(path: String) -> core.Result<Bool, String>
fn createDirs(path: String) -> core.Result<Bool, String>
fn remove(path: String) -> core.Result<Bool, String>
// The names in a directory in sorted order.
fn list(path: String) -> core.Result<[String], String>
enum Kind { File, Directory, Other }
struct Info {
    var kind: Kind
    var size: Int
    // Milliseconds since 1970.
    var modified: Int
}
// Describe a file or directory. Links are followed.
fn info(path: String) -> core.Result<Info, String>
// Add text to the end of a file, and create the file when needed.
fn appendText(path: String, text: String) -> core.Result<Int, String>
// Move a file or directory. An existing file at `target` is replaced.
fn rename(path: String, target: String) -> core.Result<Bool, String>
// Copy one file. An existing file at `target` is replaced.
fn copy(path: String, target: String) -> core.Result<Bool, String>
```

### path

Parts of a path. [Read the guide](application.md#files-and-paths).

```rook ignore
fn join(base: String, child: String) -> String
fn parent(value: String) -> String
fn name(value: String) -> String
fn extension(value: String) -> String
```

### io

Standard input and error. [Read the guide](application.md#text-and-numbers).

```rook ignore
// Read the next line without its line break. Returns `None` at the end of the input.
fn readLine() -> core.Option<String>
// Read the remaining input.
fn readAll() -> Bytes
// Write text without a line break.
fn write(text: String)
// Write a line to standard error.
fn printError(text: String)
```

### env

Arguments and environment variables. [Read the guide](application.md#environment-and-time).

```rook ignore
fn args() -> [String]
fn get(name: String) -> core.Option<String>
fn currentDir() -> core.Result<String, String>
```

### process

Run other programs. [Read the guide](application.md#bytes-and-processes).

```rook ignore
struct Completed {
    var exitCode: Int
    var stdout: Bytes
    var stderr: Bytes
}
async fn run(executable: String, args: [String]) -> core.Result<Completed, String>
fn runBlocking(executable: String, args: [String]) -> core.Result<Completed, String>
class Process {
    var exitCode: Int = -1
    constructor(handle: String)
    fn running() -> Bool
    fn read() -> Bytes
    fn readErrors() -> Bytes
    fn write(data: Bytes) -> Bool
    fn writeText(text: String) -> Bool
    fn closeInput()
    async fn wait() -> Completed
    fn stop()
}
fn start(executable: String, args: [String], directory: String = "") -> core.Result<Process, String>
```

### thread

Work on other threads. [Read the guide](application.md#worker-threads).

```rook ignore
class Worker<T> {
    constructor(job: Job<T>, failure: String, finished: Bool)
    async fn join() -> core.Result<T, String>
    fn joinBlocking() -> core.Result<T, String>
    fn done() -> Bool
    fn stop()
}
class Channel<T> {
    constructor()
    fn send(value: T) -> Bool
    async fn receive() -> core.Option<T>
    fn receiveBlocking() -> core.Option<T>
    fn tryReceive() -> core.Option<T>
    fn close()
}
fn cores() -> Int
fn spawn<T>(work: fn() -> T) -> Worker<T>
fn start(work: fn()) -> Worker<Bool>
async fn map<T, U>(items: [T], transform: fn(T) -> U) -> core.Result<[U], String>
fn mapBlocking<T, U>(items: [T], transform: fn(T) -> U) -> core.Result<[U], String>
```

## Network

### http

HTTP client and server. [Read the guide](application.md#http-and-tls).

```rook ignore
struct Request {
    var method: String
    var url: String
    var headers: collections.Map<String, String>
    var body: Bytes
}
struct Response {
    var status: Int
    var headers: collections.Map<String, String>
    var body: Bytes
}
fn headers() -> collections.Map<String, String>
fn text(status: Int, content: String) -> Response
async fn sendWithCA(request: Request, caFile: String) -> core.Result<Response, String>
fn send(request: Request) -> Task<core.Result<Response, String>>
fn get(url: String) -> Task<core.Result<Response, String>>
class Server {
    var handle: String
    var port: Int
    var closed: Bool = false
    fn close()
}
fn listen(ip: String, port: Int) -> core.Result<Server, String>
fn listenTLS(ip: String, port: Int, cert: String, key: String) -> core.Result<Server, String>
fn serveN(server: Server, handler: fn(Request) -> Task<Response>, limit: Int) -> Task<core.Result<Int, String>>
fn serve(server: Server, handler: fn(Request) -> Task<Response>) -> Task<core.Result<Int, String>>
```

### tcp

TCP connections. [Read the guide](application.md#tcp).

```rook ignore
class Connection {
    var handle: String
    var peer: String
    var closed: Bool = false
    var timeoutMillis: Int = 0
    async fn read(count: Int) -> core.Result<Bytes, String>
    async fn readExact(count: Int) -> core.Result<Bytes, String>
    async fn readLine() -> core.Result<core.Option<String>, String>
    async fn write(data: Bytes) -> core.Result<Int, String>
    fn writeText(text: String) -> Task<core.Result<Int, String>>
    fn finish() -> Task<core.Result<Int, String>>
    fn close()
}
fn connect(host: String, port: Int) -> Task<core.Result<Connection, String>>
fn connectTLS(host: String, port: Int) -> Task<core.Result<Connection, String>>
fn connectWithCA(host: String, port: Int, caFile: String) -> Task<core.Result<Connection, String>>
class Listener {
    var handle: String
    var port: Int
    var closed: Bool = false
    async fn accept() -> core.Result<Connection, String>
    fn close()
}
fn listen(ip: String, port: Int) -> core.Result<Listener, String>
fn listenTLS(ip: String, port: Int, cert: String, key: String) -> core.Result<Listener, String>
fn serve(listener: Listener, handler: fn(Connection) -> Task<Void>) -> Task<core.Result<Int, String>>
```

### websocket

WebSocket connections. [Read the guide](application.md#websocket).

```rook ignore
enum Message { Text(value: String), Binary(data: Bytes), Closed(code: Int, reason: String) }
class Connection {
    var stream: tcp.Connection
    var target: String
    var protocol: String
    var headers: collections.Map<String, String>
    var timeoutMillis: Int = 0
    async fn receive() -> core.Result<Message, String>
    fn send(text: String) -> Task<core.Result<Int, String>>
    fn sendBytes(data: Bytes) -> Task<core.Result<Int, String>>
    fn ping() -> Task<core.Result<Int, String>>
    async fn closeWith(code: Int, reason: String)
    fn close() -> Task<Void>
}
async fn connectWith(url: String, headers: collections.Map<String, String>, caFile: String) -> core.Result<Connection, String>
fn connect(url: String) -> Task<core.Result<Connection, String>>
fn upgrade(stream: tcp.Connection, protocols: [String]) -> Task<core.Result<Connection, String>>
fn serve(listener: tcp.Listener, handler: fn(Connection) -> Task<Void>) -> Task<core.Result<Int, String>>
```

## Generated code

### meta

Descriptions of types and files for generators. [Read the guide](generators.md#the-meta-module).

```rook ignore
enum Kind { Int, Float, Float32, Bool, String, Bytes, Array, Option, Map, Tuple, Function, Struct, Class, Enum, Interface, Parameter, Other }
struct Type {
    var kind: Kind
    // The name for people, such as `Item` or `[Int]`.
    var name: String
    // How generated code spells this type. It works even if the library does not import the type.
    var code: String
    // The element of an array or option, the key and value of a map, the parts of a tuple, the result and parameters of a function, or the arguments of a generic type.
    var arguments: [Type]
}
struct Field {
    var name: String
    var type: Type
    // The declaration gives an initial value.
    var hasDefault: Bool
    var isPublic: Bool
}
struct Variant {
    var name: String
    var fields: [Field]
}
struct Declaration {
    var type: Type
    // The base class, or no element.
    var base: [Type]
    // The fields that this declaration adds to its base class.
    var fields: [Field]
    var variants: [Variant]
    // The names of the methods in the source.
    var methods: [String]
    var hasConstructor: Bool
    // Every struct, class and enum that the fields and variants lead to, without this one.
    var types: [Declaration]
    // The declaration of a type that a field leads to. Classes of the SDK have none.
    fn find(type: Type) -> core.Option<Declaration>
}
struct File {
    // The path inside the assets directory.
    var name: String
    // The content, or an empty text if the file is not UTF-8.
    var text: String
    // The content of any file, such as an image. See the `bytes` module.
    var bytes: Bytes = __rook_bytes_from_array([])
}
// A line of generated code that lets `rook check` and `rook run` warn about a place in the file. Several generators can read one file. Then the warning needs all of them. The user's code can mention one of the words in `unless` to show that all is well.
fn warning(file: String, line: Int, column: Int, message: String, unless: [String] = []) -> String
// Code that a user wrote in the file, on lines of its own in the generated code. An error in it points to the line and the column of the file. Both start at 1.
fn copied(code: String, line: Int, column: Int, file: String = "") -> String
// A string literal for generated code.
fn quote(text: String) -> String
```

## Built-in functions

An asterisk stands for a value of any type.

```rook ignore
fn print(*) -> Void
fn str(*) -> String
fn int(Float) -> Int
fn float(Int) -> Float
fn assert(Bool, String) -> Void
fn sqrt(Float) -> Float
fn sin(Float) -> Float
fn cos(Float) -> Float
fn atan2(Float, Float) -> Float
fn pow(Float, Float) -> Float
fn floor(Float) -> Float
fn ceil(Float) -> Float
fn abs(Float) -> Float
fn min(Float, Float) -> Float
fn max(Float, Float) -> Float
fn clamp(Float, Float, Float) -> Float
fn seed(Int) -> Void
fn random() -> Float
fn substring(String, Int, Int) -> String
fn collect() -> Void
fn heapSize() -> Int
fn float32(Float) -> Float32
```

The other functions that `rook api` lists draw, play sound and read input. They need a game platform such as the [Castrel Engine](https://fanorisky.github.io/CastrelEngine/), which documents them.
