# Standard library

[Language guide](language.md) · [Library tests](../tests/cases/library.rk)

The SDK ships [`core`](../lib/core.rk) and [`collections`](../lib/collections.rk) as Rook modules. Import the modules you use. The compiler specializes their generic types and functions for each call site. The [library reference](library.md) lists every module.

## Optional values and results

```rook
import core
import collections as c

fn main() {
    let scores = [20, 13, 45]
    let hit = c.find(scores, fn(n: Int) -> Bool { return n > 30 })
    match hit {
        Some(score) => print("Score ${score}")
        None => print("No matching score")
    }
}
```

`core.Option<T>` has two variants, `Some(value)` and `None`. Use `option ?? fallback` to read the value or supply another one.

```rook
import collections as c

fn main() {
    let scores = c.Map<String, Int>()
    scores.set("rani", 4)
    let total = (scores.get("rani") ?? 0) + (scores.get("budi") ?? 10)
    assert(total == 14, "one stored score and one fallback")
}
```

The fallback has type `T` and runs only when the option is empty. In a chain such as `a ?? b ?? 0`, every operand except the last is an option. The operator binds looser than arithmetic, so parenthesize it inside a sum. `core.valueOr(option, fallback)` always evaluates its fallback. `core.orElse(option, fallback)` takes a function of type `fn() -> T`. `core.mapOption(option, transform)` changes the contents of `Some` and preserves `None`.

When a caller needs a reason for failure, return `core.Result<T, E>`. Its variants are `Ok(value)` and `Err(error)`. The function `core.mapResult(result, transform)` transforms a successful value and passes an error through unchanged.

`rook check`, `build`, `bundle`, `test` and the language server warn when a call or an
`await` discards a `core.Result`. Handle both outcomes with
`match` or [pass the error to your caller](#pass-errors-to-the-caller) with `?`. For a
best-effort operation, write `_ = await member.send(line)` to wait for the send and
intentionally ignore its result. Writing `_ = member.send(line)` discards the task before
it runs. See the [chat server](../examples/chat_server.rk).

`core.expect(result)` returns the value of a `Result<T, String>` that must not fail, since Rook 0.4. An error stops the program with its message. Use it in tests, tools and for files that ship with the program:

```rook
import core
import json

struct Config { var volume: Int }

fn main() {
    let config = core.expect(json.decode<Config>("{\"volume\": 80}"))
    assert(config.volume == 80, "volume")
}
```

### Pass errors to the caller

Write `?` after a result to read its value. On `Err`, the current function returns that error immediately.

```rook
import core

fn parseDigit(text: String) -> core.Result<Int, String> {
    for i in 0..10 {
        if str(i) == text { return core.Result<Int, String>.Ok(i) }
    }
    return core.Result<Int, String>.Err("'${text}' is not a digit")
}

fn add(a: String, b: String) -> core.Result<Int, String> {
    let total = parseDigit(a)? + parseDigit(b)?
    return core.Result<Int, String>.Ok(total)
}

fn main() {
    match add("4", "x") {
        Ok(total) => print(total)
        Err(error) => print(error)
    }
}
```

This prints `'x' is not a digit`. The function must return a `core.Result` whose error type accepts the original error. The success types can differ. On a `core.Option<T>`, `?` reads the value or returns `None` from a function that returns an option.

A struct read through `?` is a copy. Calling `point?.move()` changes only the temporary, and the compiler rejects a direct write such as `point?.x = 4`. To return a changed point from an option, bind `let p = point?`, set `p.x = 4`, then `return Some(p)`. The original option still holds its old value.

The usual [copy rules](advanced.md#structs-and-operators) apply inside the struct. A nested struct is copied, but a class or array keeps its reference. For example, `player?.scores[0] = 4` updates the shared scores array.

The operator binds as tightly as a call, so `load()?.name` reads a field of the value. In an async function, `await fetch()?` awaits the task and then checks its result. Two adjacent question marks form the `??` operator. Write `(nested()?)?` to unwrap a nested result. Constructors, coroutines, default values, and field initializers cannot use `?`.

## Array operations

```rook
import collections as c

fn main() {
    let hp = [5, 0, 10, 0]
    let alive = c.filter(hp, fn(x: Int) -> Bool { return x > 0 })
    let healed = c.map(alive, fn(x: Int) -> Int { return x + 1 })
    let total = c.fold(healed, 0, fn(n: Int, x: Int) -> Int { return n + x })
    assert(total == 17, "two survivors gained one point each")
}
```

`filter` and `map` return new arrays in input order. `fold` applies the callback from left to right, starting with the second argument. `find` stops at the first match and returns an option.

| Function | Result |
| --- | --- |
| `any(items, test)`, `all(items, test)` | Whether some or every element passes the test |
| `indexOf(items, value)`, `contains(items, value)` | Search with `==`. `indexOf` returns `-1` without a match. |
| `copy(items)` | A new array in the same order, with the usual [copy rules](advanced.md#copying-a-snapshot) for each element |
| `slice(items, start, count)`, `concat(left, right)`, `reversed(items)` | A new array |
| `insert(items, index, value)` | Insert in place and shift later elements right |
| `sorted(items, before)`, `sort(items, before)` | A sorted copy, or a sort in place. Both keep the order of equal elements. |

`before(a, b)` returns true when `a` belongs in front of `b`.

```rook
import collections as c
import strings

fn main() {
    let names = c.sorted(["rook", "bishop", "pawn"], fn(a: String, b: String) -> Bool {
        return strings.compare(a, b) < 0
    })
    assert(names[0] == "bishop" && names[2] == "rook", "alphabetical order")
}
```

## Queues, maps, and sets

```rook
import collections as c

fn main() {
    let queue = c.Queue<String>()
    queue.push("jump")
    queue.push("dash")
    let cost = c.Map<String, Int>()
    cost.set("jump", 2)
    cost.set("dash", 4)
    while queue.size() > 0 {
        let action = queue.pop() ?? ""
        print("${action} ${cost.get(action) ?? 0}")
    }
}
```

`Queue<T>` uses two stacks. Enqueue with `push` and dequeue with `pop` in amortized constant time. `peek` reads the next value. Both `pop` and `peek` return `None` on an empty queue.

`Map<K, V>` is a hash map that remembers the insertion order. `set`, `get`, `contains`, and `remove` take constant time on average. `set` updates an existing value in place. `keys()`, `values()`, and `items()` return new arrays in insertion order, and `items()` holds `(key, value)` tuples. `get` returns an option. `contains` and `remove` return Booleans.

Keys match by `==`. Numbers, Booleans, strings, tuples, enums, and structs of these types are hashed. Keys that are class instances, arrays, `Bytes`, or types with their own `operator ==` work too, but the map compares them one by one, so keep such maps small.

`Set<T>` stores unique values under the same rules. `add` returns false for a value that is already present. `addAll` takes an array, and `union`, `intersection`, and `difference` return a new set.

All three collections provide `size()` and `clear()`. The usual [copy rules](advanced.md#structs-and-operators) apply to their elements.
