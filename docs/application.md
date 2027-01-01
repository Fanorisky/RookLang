# Application standard library

[Overview](../README.md) · [CLI and projects](toolchain.md) · [Core and collections](collections.md)

The `strings`, `math`, `json`, `regex`, `fs`, `io`, `path`, `env`, `time`, `bytes`, `encoding`, `crypto`, `process`, `thread`, `http`, `tcp`, and `websocket` modules ship with the Rook SDK. Import the modules you use. The same APIs are available from source, bytecode and native executables.

## Text and numbers

```rook
import math
import strings

fn main() {
    let fields = strings.split("rook, castle ,pawn", ",")
    for i in 0..fields.length { fields[i] = strings.trim(fields[i]) }
    assert(strings.join(fields, "/") == "rook/castle/pawn", "clean fields")
    assert((strings.parseInt("42") ?? 0) == 42 && strings.fixed(math.PI, 2) == "3.14", "numbers")
}
```

| `strings` | Purpose |
| --- | --- |
| `indexOf(text, part, from)`, `lastIndexOf(text, part)` | Position as `core.Option<Int>`. `from` is optional. |
| `contains`, `startsWith`, `endsWith` | Test for a part, prefix, or suffix |
| `split(text, separator)`, `lines(text)`, `join(parts, separator)` | Convert between text and arrays |
| `replace(text, part, replacement)` | Replace every match. Use [`regex`](#regular-expressions) for patterns. |
| `trim`, `trimStart`, `trimEnd`, `padStart`, `padEnd`, `repeat` | Adjust the ends of a text |
| `upper`, `lower` | Change ASCII letters only |
| `compare(left, right)` | `-1`, `0`, or `1` by Unicode scalar value, not by the rules of a language |
| `chars`, `codePoints`, `fromCodePoints` | Work with single characters |
| `parseInt`, `parseFloat`, `fixed(value, places)` | Convert numbers |

Positions count Unicode scalar values. `math` adds `tan`, `asin`, `acos`, `atan`, `exp`, `log`, `log2`, `log10`, `round`, `trunc`, `hypot`, `remainder`, `isNaN`, `isFinite`, and `sign`, with the constants `PI`, `TAU`, and `E`. For `Int` it provides `minInt`, `maxInt`, `absInt`, `clampInt`, `floorDiv`, `floorMod`, `MIN_INT`, and `MAX_INT`.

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

### Structs

`json.decode<T>` reads JSON text into a struct, and `json.encode` writes a value as compact JSON. The compiler generates the conversion from the struct's fields, so the struct needs no extra code.

```rook
import json
import core

enum Rank { Bronze, Gold }

struct Player {
    var name: String
    var level: Int = 1
    var rank: Rank = Rank.Bronze
    var guild: core.Option<String>
    var scores: [Int] = []
}

fn main() {
    match json.decode<Player>("{\"name\":\"Ayu\",\"rank\":\"Gold\"}") {
        Ok(player) => {
            match json.encode(player) {
                Ok(text) => print(text)
                Err(error) => assert(false, error)
            }
        }
        Err(error) => print(error)
    }
}
```

This prints `{"name":"Ayu","level":1,"rank":"Gold","guild":null,"scores":[]}`.

- Fields can be `Int`, `Float`, `Float32`, `Bool`, `String`, `json.Value`, structs, arrays, tuples, `core.Option<T>`, `collections.Map<String, T>`, and enums. The compiler rejects other types. JSON names match field and variant names exactly. A tuple is a JSON array of the same length.
- A missing field takes its initial value, or `None` for an option without one. Any other missing field returns `Err`. `null` is valid only for options and `json.Value`. Unknown JSON fields are ignored.
- A variant without values is written as its name, such as `"Plain"`. A variant with values is an object, such as `{"Poison": {"time": 3, "power": 2}}`.
- A struct that implements `json.Key` and has one `String` field is written as that text. With `struct Ref<T> implements json.Key { var id: String }`, a field of type `Ref<Item>` holds the id of an item, and the compiler tells it from a `Ref<Monster>`. `json.links` lists these keys, as shown below.
- An error names the place in the document, as in `$.players[2].level: expected a JSON integer in Int range`.
- A struct with private fields cannot be converted. A struct with a `constructor` can be encoded but not decoded.
- `encode<T>(value: T) -> core.Result<String, String>` returns `Err` for a number that is not finite, invalid UTF-8, or more than 128 levels. `decode<T>(text: String)` returns `core.Result<T, String>`.
- `toValue<T>(value: T) -> core.Result<Value, String>` and `fromValue<T>(value: Value) -> core.Result<T, String>` convert to and from `json.Value`, for documents whose shape is known only in part.

### Keys that name other values

`json.links<T>(value: T) -> [Link]` lists every `json.Key` in a value with its path, type and id, since Rook 0.4. Use it to find references to things that do not exist:

```rook
import core
import json

struct Ref<T> implements json.Key { var id: String }
struct Item { var id: String; var upgrade: core.Option<Ref<Item>> }

fn main() {
    let items = core.expect(json.decode<[Item]>("[{\"id\": \"sword\", \"upgrade\": \"moonblade\"}]"))
    for link in json.links<[Item]>(items) {
        print("${link.path}: no ${link.type} is called ${link.id}")
        assert(link.path == "$[0].upgrade" && link.id == "moonblade", "link")
    }
}
```

## Regular expressions

```rook
import regex

fn main() {
    match regex.compile("(?<name>\\w+)=(?<value>\\d+)") {
        Ok(pair) => {
            for found in pair.findAll("hp=20, speed=7") {
                print("${found.named("name") ?? ""} at ${found.start}: ${found.group(2) ?? ""}")
            }
        }
        Err(message) => assert(false, message)
    }
}
```

`regex.compile(pattern)` and `regex.compileWith(pattern, flags)` return `core.Result<regex.Regex, String>`. An `Err` message gives the position of the mistake. Flags combine `i` to ignore ASCII case, `m` to match `^` and `$` at every line, and `s` to let `.` match a newline. Write each backslash twice in a Rook string.

| Method of `regex.Regex` | Result |
| --- | --- |
| `test(text)` | `Bool` indicating whether the pattern matches anywhere |
| `find(text)` | First match as `core.Option<regex.Match>` |
| `findAll(text)` | Every match from left to right as `[regex.Match]` |
| `split(text)` | Text between the matches as `[String]` |
| `replace(text, template)` | `core.Result<String, String>` with every match replaced. `$1`, `$<1>` and `$<name>` insert a group, `$0` the whole match, and `$$` a dollar sign. An unknown group returns `Err`. |
| `replaceWith(text, transform)` | `String` in which `transform`, a function from `regex.Match` to `String`, supplies each replacement |

A `Match` has `text`, `start`, and `end`. Positions count Unicode scalar values, like `substring`. `group(index)` and `named(name)` return `core.Option<String>`, which is `None` for a group that did not take part. `regex.escape(text)` returns a pattern that matches the text literally.

Patterns support alternatives, groups `(...)`, `(?:...)` and `(?<name>...)`, classes such as `[a-z]` and `[^,]`, the shorthands `\d \w \s \D \W \S`, the anchors `^ $ \A \z \b \B`, and the quantifiers `* + ? {n} {n,} {n,m}` with a lazy form such as `*?`. `\d` and `\w` match ASCII only. Write a character by code as `\x41`, `\u00e9` or `\u{1F600}`. The time for one search grows linearly with the text, so an untrusted pattern or input cannot cause exponential backtracking. `findAll`, `split` and `replace` search again after every match, which takes quadratic time in the worst case, such as `a*b|a` on a long run of `a`. `--limit` does not count this work, so bound the length of untrusted text. Backreferences and lookaround are rejected for that reason.

## Files and paths

`fs` operates on UTF-8 text. Paths resolve from the process's current working directory. A filesystem error returns `Err(message)`.

| Function | Success value inside `core.Result<T, String>` |
| --- | --- |
| `readText(path: String)` | File contents as `String` |
| `writeText(path: String, text: String)` | Number of bytes written as `Int`. Creates a file or truncates an existing file. |
| `exists(path: String)` | `Bool` indicating whether the path exists |
| `createDirs(path: String)` | `Bool` indicating whether a directory was created. Creates missing parents. |
| `remove(path: String)` | `Bool` indicating whether a file, symlink, or empty directory was removed |
| `list(path: String)` | Names in a directory as a sorted `[String]` |
| `info(path: String)` | `fs.Info` with `kind`, `size`, and `modified` in milliseconds since 1970 |
| `appendText(path: String, text: String)` | Number of bytes added as `Int`. Creates a missing file. |
| `rename(path: String, target: String)`, `copy(path: String, target: String)` | `true`. Both replace an existing target file. `copy` takes one file. |

`io.readLine()` returns `None` at the end of standard input, and `io.readAll()` returns the rest as `Bytes`. `io.write(text)` prints without a line break. `io.printError(text)` writes a line to standard error.

`path.join(base, child)` joins two paths and normalizes `.` and `..` lexically. An absolute child replaces the base on Linux. `path.parent(value)`, `path.name(value)`, and `path.extension(value)` return the parent path, final component, and final extension including the dot. These functions take and return strings and perform no filesystem I/O.

## Environment and time

- `env.args() -> [String]` returns arguments after the `--` separator in `rook run`, `rook debug`, `rook test`, `castlevm`, and generated native binaries. The array is empty when there are no application arguments.
- `env.get(name: String) -> core.Option<String>` reads the process environment and distinguishes a missing variable from an empty string. `env.currentDir() -> core.Result<String, String>` returns the current working directory.
- `time.unixMillis() -> Int` returns milliseconds since the Unix epoch. `time.monotonicMillis() -> Int` returns a monotonic clock reading with an unspecified epoch and is suitable for elapsed time.
- `time.sleepMillis(ms: Int)` blocks the current thread. A negative duration raises a runtime error.
- `await time.sleep(ms)` pauses one task while others continue.
- `time.now() -> time.DateTime` returns the current date and time in UTC. `time.fromUnixMillis` and `time.toUnixMillis` convert between the two forms, `time.format` writes ISO 8601 text, and `time.parse` reads it as `core.Result<time.DateTime, String>`. `time.weekday(date)` returns 0 for Sunday. Local time zones are not available.

`time.parse` converts a numeric offset to UTC. A time without an offset is already UTC. Formatting always writes milliseconds and `Z`. Converting to UTC can change the year, so `time.format` uses a sign and six to nine digits for years outside 0000 through 9999.

```rook
import core
import time

test "an offset moves the date into the next year" {
    let instant = core.expect(time.parse("9999-12-31T23:30:00-01:00"))
    let text = time.format(instant)
    assert(text == "+010000-01-01T00:30:00.000Z", text)
    let again = core.expect(time.parse(text))
    assert(time.toUnixMillis(again) == time.toUnixMillis(instant), "same instant")
}
```

At the other end, `0000-01-01T00:00:00+01:00` becomes `-000001-12-31T23:00:00.000Z`. Parsing returns `Err` for negative zero (`-000000`) or an instant outside the range of signed 64-bit Unix milliseconds.

## Digests and encodings

```rook
import bytes
import core
import crypto
import encoding

fn main() {
    match bytes.encodeUtf8("abc") {
        Ok(data) => {
            assert(encoding.base64(data) == "YWJj", "Base64")
            assert(encoding.hex(crypto.sha256(data)).length == 64, "digest")
        }
        Err(message) => assert(false, message)
    }
}
```

`crypto` provides `sha256(data)`, `hmacSha256(key, message)`, `randomBytes(count)`, and `secureEqual(left, right)`. Use `randomBytes` for tokens and keys, because `random()` is predictable. SHA-256 alone is too fast to protect stored passwords. `encoding` converts `Bytes` with `base64`, `base64Url`, and `hex`. The matching `fromBase64`, `fromBase64Url`, and `fromHex` return a result.

## Bytes and processes

`bytes.fromArray([Int]) -> core.Result<Bytes, String>` validates that every value is between 0 and 255. `toArray(Bytes) -> [Int]`, `length(Bytes) -> Int`, `get(Bytes, index) -> Int`, `set(Bytes, index, value)`, `slice(Bytes, start, count) -> Bytes`, and `concat(Bytes, Bytes) -> Bytes` provide byte-level access. Invalid indices or byte values raise runtime errors. `encodeUtf8(String) -> core.Result<Bytes, String>` and `decodeUtf8(Bytes) -> core.Result<String, String>` reject invalid UTF-8.

`fs.readBytes(path: String) -> core.Result<Bytes, String>` and `fs.writeBytes(path: String, data: Bytes) -> core.Result<Int, String>` preserve every byte, including NUL.

`process.run(executable: String, args: [String]) -> Task<core.Result<Completed, String>>` starts an executable directly without a shell. Await the task to receive the result. `process.runBlocking(executable: String, args: [String]) -> core.Result<Completed, String>` is available for synchronous CLI and test code. `process.Completed` contains `exitCode: Int`, `stdout: Bytes`, and `stderr: Bytes`. A launch failure returns `Err`. A process with a nonzero exit status still returns `Ok`. A process terminated by a signal reports `128 + signal number`. The child inherits the parent environment and working directory.

`process.start(executable, args, directory)` returns while the program runs. Use it to talk to a program or to show its output as it appears:

```rook
import process
import time

fn main() {
    match process.start("sort", []) {
        Ok(sorter) => {
            _ = sorter.writeText("pear\napple\n")
            sorter.closeInput()
            while sorter.running() { time.sleepMillis(1) }
            print(str(sorter.read().length))
        }
        Err(message) => print(message)
    }
}
```

`read()`, `readErrors()`, `running()` and `write()` never wait, so a game can call them in every frame. A write is queued until the program takes it. `await started.wait()` pauses a task until the end. `stop()` ends the program and the programs it started, and so does the end of your own program. Without a directory, the program runs in the current one. Android starts programs only without a directory.

### Updating a process call for Rook 0.2

In a synchronous function, change `process.run(tool, args)` to
`process.runBlocking(tool, args)` to keep the existing result handling.
To let other tasks progress while the child runs, mark the caller `async`
and await the process. This example invokes the `printf` executable on PATH.

```rook
import bytes
import process

async fn main() {
    match await process.run("printf", ["%s", "ready"]) {
        Ok(child) => {
            assert(child.exitCode == 0, "printf failed")
            match bytes.decodeUtf8(child.stdout) {
                Ok(text) => print(text)
                Err(message) => assert(false, message)
            }
        }
        Err(message) => assert(false, message)
    }
}
```

Callers of the new async function receive a [task](advanced.md#async-tasks).
The runtime drives an async entry point until it finishes. Rebuild hosts with
CastleVM 0.2.2 to run the RBC 9 programs that Rook writes. The loader still reads RBC 1–8.

## Worker threads

`thread` runs functions in parallel on separate CPU cores. Each worker has its own memory. Captured values, results and messages are copied between threads, so workers cannot race on shared data and a change made in a worker does not reach the caller.

```rook
import thread

fn countPrimes(limit: Int) -> Int {
    var count = 0
    for n in 2..limit {
        var prime = true
        for d in 2..n {
            if n % d == 0 { prime = false }
        }
        if prime { count += 1 }
    }
    return count
}

async fn main() {
    let worker = thread.spawn(fn() -> Int { return countPrimes(200) })
    match await worker.join() {
        Ok(count) => print(count)
        Err(message) => print(message)
    }
    match await thread.map([100, 200, 300], countPrimes) {
        Ok(counts) => print(counts[2])
        Err(message) => print(message)
    }
}
```

| Operation | Result |
| --- | --- |
| `thread.spawn(work)` | Starts `work` at once and returns a `thread.Worker<T>` |
| `thread.start(work)` | Same for a function without a result. Returns `thread.Worker<Bool>`. |
| `worker.join()`, `worker.joinBlocking()` | `core.Result<T, String>`, awaited or blocking the caller. A runtime error in the worker becomes `Err` with its trace. |
| `worker.done()`, `worker.stop()` | Checks for completion, or asks the worker to stop |
| `thread.map(items, transform)`, `thread.mapBlocking(items, transform)` | `core.Result<[U], String>` in the order of `items`, using one worker per core |
| `thread.cores()` | Number of available CPU cores |

Use a `thread.Channel<T>` to exchange messages with a running worker. A copied channel still refers to the same queue, so capture it or send it like any other value.

```rook
import thread

fn main() {
    let jobs = thread.Channel<Int>()
    let results = thread.Channel<String>()
    for id in 0..2 {
        thread.start(fn() {
            var open = true
            while open {
                match jobs.receiveBlocking() {
                    Some(job) => { results.send("job ${job} is ${job * job}") }
                    None => { open = false }
                }
            }
        })
    }
    for job in 0..4 { jobs.send(job) }
    jobs.close()
    for i in 0..4 { print(results.receiveBlocking() ?? "") }
}
```

- `send(value) -> Bool` never waits. It returns false once the channel is closed. The queue has no size limit.
- `receive()` returns a task and `receiveBlocking()` blocks the thread. Both give `None` when the channel is closed and empty. `tryReceive()` gives `None` when no message is waiting.
- `close()` lets receivers read the remaining messages.

The program does not wait for its workers. When `main` returns, running workers are stopped, so join the ones whose work matters. A stop takes effect at the next wait, call, or pass of an outer loop. In a native build, an innermost numeric loop finishes first.

Window, input, audio, plugin and `extern` functions need the main thread. A running worker, a plugin handle and a suspended task or coroutine cannot be copied to another thread. Up to 256 workers can run at a time. Browser builds have no threads. There, `spawn` runs the function before it returns, and a worker that would block gets an error.

## HTTP and TLS

Run the [score server](../examples/score_server.rk) with `rook run examples/score_server.rk`.
In another terminal use `curl http://127.0.0.1:8080/score`. A Rook client can
use `match await http.get("http://127.0.0.1:8080/score")` inside an async function.
The `Ok(response)` branch can read `response.status` and call
`bytes.decodeUtf8(response.body)`. A 404 is a response. Connection, protocol
and certificate failures return `Err(message)`.

| Operation | Result |
| --- | --- |
| `http.get(url)`, `http.send(request)` | `Task<core.Result<http.Response, String>>` |
| `http.sendWithCA(request, caFile)` | Same client with an explicit PEM trust bundle for HTTPS |
| `http.listen(ip, port)`, `http.listenTLS(ip, port, cert, key)` | `core.Result<http.Server, String>`. Use port zero to select an available port and read `server.port`. |
| `http.serve(server, handler)`, `http.serveN(server, handler, count)` | `Task<core.Result<Int, String>>` with the number of completed responses. A zero limit runs until closed. |
| `http.text(status, content)` | `http.Response` with a UTF-8 body and content type |

Construct a request with `http.Request(method, url, headers, body)` and a
response with `http.Response(status, headers, body)`. Both use `Bytes` bodies.
`http.headers()` creates a `collections.Map<String, String>`. Received names
are lowercase and repeated fields retain the last value. The runtime controls
Host, Connection, Content-Length, Transfer-Encoding, Expect, Upgrade and Trailer.
Client URLs must be absolute. On the server, `request.url` contains the target
including the query. A handler is an `async fn` taking one request and returning
a response. The listener resumes each in-flight request once per turn, so a
handler awaiting a process can coexist with other requests. A continuous
server drops bad connections. A bounded run reports the first error.
Call `server.close()` to close a listener and its connections. The next
server turn cancels pending handlers. Cancelling the serving task closes
the listener and cancels pending handlers and their awaited children immediately.
If a program drops the last reference to a listener before calling `close()`,
garbage collection releases its port. Close it explicitly when another server
needs to bind the same port right away.

HTTPS checks the requested hostname and certificate chain. It trusts the
certificates of Linux, Windows or Android, or the file that `SSL_CERT_FILE` names. For private
services supply a CA file explicitly. The server requires a PEM chain and
a matching unencrypted private key. Keep private keys outside the project.

HTTP/1.1 uses one exchange per connection. Chunked responses are decoded.
There is no automatic redirect, connection reuse or streaming. Each side
allows 16 MiB of body, 64 KiB of metadata, 128 header pairs and a 30-second
transport deadline. A server schedules up to 128 simultaneous exchanges.
The context limit is 256 active connections. DNS resolution uses up to 16
background lookups. Rook code runs on the thread that drives the task.

In a web build, the browser sends the request with `fetch`. It follows redirects, adds its own
headers and reads other sites only when their `Access-Control-Allow-Origin` header permits it.
A CA file and `http.listen` return an error there.

## TCP

`tcp` exchanges raw bytes or lines with any program. This example runs a server and its client in one process. The loop resumes both tasks because neither awaits the other.

```rook
import core
import tcp

async fn shout(connection: tcp.Connection) {
    match await connection.readLine() {
        Ok(line) => match await connection.writeText("${line ?? ""}!\n") {
            Ok(_) => {}
            Err(message) => print(message)
        }
        Err(message) => print(message)
    }
}

async fn greet(listener: tcp.Listener) {
    match await tcp.connect("127.0.0.1", listener.port) {
        Ok(connection) => {
            match await connection.writeText("hello\n") {
                Ok(_) => match await connection.readLine() {
                    Ok(line) => print(line ?? "no answer")
                    Err(message) => print(message)
                }
                Err(message) => print(message)
            }
            connection.close()
        }
        Err(message) => print(message)
    }
    listener.close()
}

async fn main() {
    match tcp.listen("127.0.0.1", 0) {
        Ok(listener) => {
            let server = tcp.serve(listener, shout)
            let client = greet(listener)
            while !server.done() {
                server.resume()
                if !client.done() { client.resume() }
                yield
            }
            match server.value() {
                Ok(_) => {}
                Err(message) => print(message)
            }
        }
        Err(message) => print(message)
    }
}
```

| Operation | Result |
| --- | --- |
| `tcp.connect(host, port)`, `tcp.connectTLS(host, port)`, `tcp.connectWithCA(host, port, caFile)` | `Task<core.Result<tcp.Connection, String>>` |
| `tcp.listen(ip, port)`, `tcp.listenTLS(ip, port, cert, key)` | `core.Result<tcp.Listener, String>`. Port zero selects an available port, which `listener.port` holds. |
| `listener.accept()` | `Task<core.Result<tcp.Connection, String>>` with the next client |
| `tcp.serve(listener, handler)` | `Task<core.Result<Int, String>>` that runs one handler task per client and returns the number of finished connections after `listener.close()` |

A handler is an `async fn` that takes one connection. `serve` closes the connection when the handler returns. Closing the listener or cancelling the serving task stops the remaining handlers and closes their connections.

A `Connection` has the following methods. Each except `close` returns a task with a `core.Result`.

| Method | Success value |
| --- | --- |
| `read(count)` | 1 to `count` bytes as soon as any arrive. Empty `Bytes` means that the peer finished sending. |
| `readExact(count)` | Exactly `count` bytes. An earlier end returns `Err` and closes the connection. |
| `readLine()` | `core.Option<String>` without its line ending, and `None` after the last line. A line holds up to 1 MiB. |
| `write(data)`, `writeText(text)` | Number of bytes, after the operating system accepts all of them |
| `finish()` | Tells the peer that no more data follows. Reading still works. |
| `close()` | Closes the connection immediately |

`connection.peer` holds the address and port of the other side. Reads and writes wait without a limit unless you set `connection.timeoutMillis`. A read that times out returns `Err("TCP: timeout")` and leaves the connection usable. Connecting and the TLS handshake have a 30-second limit. TLS follows the certificate rules described for HTTPS.

## WebSocket

Run the [chat server](../examples/chat_server.rk) with `rook run examples/chat_server.rk`. A browser page can join it with `new WebSocket("ws://127.0.0.1:8080")`. In Rook, connect with `await websocket.connect("ws://127.0.0.1:8080")`.

| Operation | Result |
| --- | --- |
| `websocket.connect(url)` | `Task<core.Result<websocket.Connection, String>>` for a `ws://` or `wss://` address |
| `websocket.connectWith(url, headers, caFile)` | The same with request headers and a PEM trust bundle. An empty `caFile` selects the default bundle. |
| `websocket.serve(listener, handler)` | Runs one handler task per client on a listener from `tcp.listen` or `tcp.listenTLS` |
| `websocket.upgrade(connection, protocols)` | Answers the handshake on an accepted TCP connection and picks the client's first subprotocol found in `protocols` |

| Connection member | Purpose |
| --- | --- |
| `receive()` | Task with `core.Result<websocket.Message, String>`. A message is `Text(value)`, `Binary(data)`, or `Closed(code, reason)`. |
| `send(text)`, `sendBytes(data)`, `ping()` | Task with `core.Result<Int, String>` |
| `close()`, `closeWith(code, reason)` | Task that sends a close request and waits up to five seconds for the reply. The reason holds up to 123 bytes. |
| `target`, `headers`, `protocol` | Request target on the server, headers from the other side with lowercase names, and the chosen subprotocol |
| `timeoutMillis` | Limit for one `receive`. Zero waits forever. |

`receive` answers pings and close requests, so keep a task receiving on every open connection. A connection that ends without a close request returns `Err`. Messages hold up to 16 MiB, and compression is not supported.

Browsers let any website open a WebSocket to your server. If the server relies on cookies or on being reachable only locally, check `connection.headers.get("origin")` before you trust a client.

A program can hold 256 TCP and WebSocket connections at once. Further clients wait until one closes. In a web build, `websocket.connect` uses the WebSocket of the browser. It accepts no extra headers except `Sec-WebSocket-Protocol` and no CA file, `ping` does nothing, `connection.headers` is empty, and only the close codes 1000 and 3000 to 4999 are sent. Browsers do not allow raw sockets, so `tcp` and WebSocket servers need a desktop, server or Android target.

### Run a score service offline

The [score service](../examples/score_service/src/main.rk) uses the
[`scoreboard` registry package](toolchain.md#registry) to remember the
highest score for each player in memory. Its manifest and lockfile pin the
Git commit and tree digest. The SDK includes the matching Git bundle.

With `rook` on PATH, start in the SDK or repository root.

```sh
cd examples/score_service
rook install --frozen --offline
rook test --frozen --offline
rook run --frozen --offline -- 8080
```

In another terminal, submit two integer scores and read the record.

```sh
url=http://127.0.0.1:8080/score
curl -sS -w '\n' -X PUT -H 'X-Player: Ada' -d 42 "$url"
curl -sS -w '\n' -X PUT -H 'X-Player: Ada' -d 17 "$url"
curl -sS -w '\n' -H 'X-Player: Ada' "$url"
```

Each request returns `42`. A player with no score receives HTTP 404.
The server listens on loopback and trusts the supplied player name.
Stopping it clears all scores. For a native build, run
`rook build --native --frozen --offline` and `out/score_service -- 8080`.
