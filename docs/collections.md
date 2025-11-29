# Standard library

[Language guide](language.md) · [Library tests](../tests/cases/library.rook)

The SDK ships [`core`](../lib/core.rook) and [`collections`](../lib/collections.rook) as Rook modules. Import the modules you use. The compiler specializes their generic types and functions for each call site.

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

`core.Option<T>` has two variants, `Some(value)` and `None`. Use `core.valueOr(option, fallback)` for a ready value. Use `core.orElse(option, fallback)` with a function of type `fn() -> T` to compute the fallback only when the option is empty. `core.mapOption(option, transform)` changes the contents of `Some` and preserves `None`.

When a caller needs a reason for failure, return `core.Result<T, E>`. Its variants are `Ok(value)` and `Err(error)`. The function `core.mapResult(result, transform)` transforms a successful value and passes an error through unchanged.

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

## Queues and ordered maps

```rook
import core
import collections as c

fn main() {
    let queue = c.Queue<String>()
    queue.push("jump")
    queue.push("dash")
    let cost = c.Map<String, Int>()
    cost.set("jump", 2)
    cost.set("dash", 4)
    while queue.size() > 0 {
        let action = core.valueOr(queue.pop(), "")
        print("${action} ${core.valueOr(cost.get(action), 0)}")
    }
}
```

`Queue<T>` uses two stacks. Enqueue with `push` and dequeue with `pop` in amortized constant time. `peek` reads the next value. Both `pop` and `peek` return `None` on an empty queue.

`Map<K, V>` searches linearly using `==`, which suits small sets such as input bindings. `set` updates an existing value in place. `keys()` returns a new array in insertion order. `get` returns an option. `contains` and `remove` return Booleans.

Both collections provide `size()` and `clear()`. The usual [copy rules](advanced.md#structs-and-operators) apply to their elements.
