# Advanced language features

[Language basics](language.md) · [Standard library](collections.md)

## Enums and pattern matching

An enum variant can carry typed data. A match evaluates the subject once and chooses the first matching arm. This example handles every possible action, including a run that fails the guard.

```rook
enum Action { Idle, Run(speed: Float), Attack(damage: Int) }

fn label(action: Action) -> String {
    return match action {
        Idle => "stay"
        Run(speed) if speed > 5 => "sprint"
        Run(_) => "walk"
        Attack(n) => "hit ${n}"
    }
}

fn main() {
    print(label(Run(7)))
    print(label(Attack(4)))
}
```

Write `Action.Idle` or use the short form when the variant is unambiguous. A type annotation can disambiguate generic variants. The read-only `.tag` field starts at zero in declaration order. Equality compares the tag and payload. Recursive payloads are supported.

An enum can implement interfaces and have methods. They follow its variants:

```rook
enum Suit {
    Hearts, Spades
    fn red() -> Bool { return this == Suit.Hearts }
}
fn main() { print(Suit.Spades.red()) }
```

A match expression requires compatible result types. A match statement may call functions,
await tasks or run blocks. Patterns accept nested enum variants, [tuples](language.md#tuples)
such as `(Some(x), 0)`, integer, Boolean and string literals, and the wildcard `_`.

Rook checks combinations of variants, Boolean values and tuple elements across arms.
This example covers all three states of an optional setting.

```rook
import core

fn label(setting: core.Option<Bool>) -> String {
    return match setting {
        None => "default"
        Some(true) => "on"
        Some(false) => "off"
    }
}

fn main() {
    assert(label(Some(false)) == "off" && label(None) == "default", "setting")
}
```

A guard can fail, so only unguarded arms count towards coverage. The tuple patterns
`(true, _)` and `(_, true)` still leave `(false, false)` uncovered. Integer and string
literals always need a fallback for other values. If a large set of overlapping patterns
exceeds the compiler's analysis limit, add a fallback arm or split the match.
See the [nested examples](../tests/cases/match_nested.rk).

## Construction and inheritance

Members are public by default. `private` restricts a member to its declaring class. `protected` includes subclasses. Write the access modifier before `override`. Overrides may widen access. Positional construction also respects field visibility.

A class may define one `constructor`. Defaulted fields initialize first. Assign the required fields at the outer level of the constructor before calling methods or passing `this` elsewhere. A derived constructor starts with `super(args)` to initialize inherited fields. A custom base constructor requires a derived constructor and an explicit base call.

The base and derived constructors operate on the same object. A saved reference to `this` sees base behavior during base construction and the derived overrides once initialization completes. See the [constructor](../tests/cases/constructor.rk) and [identity](../tests/cases/identity.rk) tests.

```rook
class Actor {
    var hp: Int = 10
    fn damage(n: Int) { this.hp -= n }
}

class Knight extends Actor {
    override fn damage(n: Int) { super.damage(n / 2) }
    fn directHit() -> fn(Int) { return super.damage }
}

fn main() {
    let knight = Knight()
    let poison = knight.directHit()
    knight.damage(4)
    poison(3)
    assert(knight.hp == 5, "armor and poison")
}
```

`super.damage` selects the implementation from the immediate parent of the class that contains the reference. Its receiver remains `this`. Calls to other virtual methods within the parent implementation still dispatch on that receiver. A bound [super method](../tests/cases/super.rk) retains this selection.

## Structs and operators

```rook
struct Point {
    var x: Int
    var y: Int
    operator +(p: Point) -> Point {
        return Point(this.x + p.x, this.y + p.y)
    }
}

fn main() {
    let start = Point(3, 4)
    var position = start
    position += Point(2, 1)
    assert(start.x == 3 && position.x == 5, "independent positions")
}
```

[Structs](../tests/cases/structs.rk) copy on initialization, assignment, argument passing, return, and element storage. Nested structs copy recursively. Fields containing arrays or classes keep their references. Direct field updates and method calls change the original receiver. Structs cannot inherit classes or contain a cycle of direct struct fields. Value semantics do not imply stack allocation.

The left operand supplies a binary operator implementation. Rook supports `+`, `-`, `*`, `/`, `%`, `&`, `|`, `^`, `<<`, `>>`, `==`, `<`, `<=`, `>`, and `>=`, plus unary `-`, `~`, and `!`. Comparisons and `!` return `Bool`. The compiler negates `==` for `!=`. Each type has one implementation per symbol and operand count.

### Copying a snapshot

For an undo action, copy each array that should change independently. In this example
`let` keeps the binding fixed, while the fields and the inventory can still change.

```rook
import collections as c

struct Save {
    var hp: Int
    var items: [String]

    fn snapshot() -> Save {
        return Save(this.hp, c.copy(this.items))
    }
}

fn main() {
    let player = Save(100, ["key"])
    let shared = player
    let saved = player.snapshot()

    player.hp -= 30
    player.items.push("map")
    assert(shared.hp == 100 && shared.items.length == 2, "ordinary struct copy")
    assert(saved.hp == 100 && saved.items.length == 1, "independent inventory")
}
```

`collections.copy` makes a new array in the original order. Each element follows the
ordinary rules for assignment. For a grid of type `[[Int]]`, use `c.map(grid, c.copy<Int>)`
to copy every row. For an array of class instances, decide which fields to save and
create a new instance or struct for each element.

## Interfaces and traits

An interface declares required methods. A trait can also supply defaults. A class or struct uses `implements` to satisfy one or more contracts. Contract methods are public and must match the declared signatures. Resolve competing defaults with an explicit implementation.

A subclass inherits contracts and may override implementations. Assigning a struct to an interface copies the struct. Interface equality compares reference identity. See the [contract examples](../tests/cases/contracts.rk).

## Generics

```rook
class Box<T> {
    var item: T
    fn map<U>(f: fn(T) -> U) -> Box<U> {
        return Box<U>(f(this.item))
    }
}

fn main() {
    let count = Box(12)
    let label = count.map(fn(n: Int) -> String { return "Count ${n}" })
    print(label.item)
}
```

The compiler specializes generic functions, classes, structs, enums, interfaces, and traits at use sites. Write explicit arguments when no input determines the type, as in `Box<Float>(1)`. A bound such as `T: Rated` requires a matching contract. Bounds can refer to other type parameters, for example `U: Source<T>`.

Rook checks return paths and known scalar types in generic bodies even before the first
call. For example, a function declared as `fn price<T>(item: T) -> Int` cannot return
`"free"`. The compiler checks operands and arguments too. It rejects `item || 1`
because the right operand must be a `Bool`, whatever the type of `item`.
Only the selected branch of a `comptime if` contributes to these checks.

Operations that depend on a type argument still need a concrete use. In the example
below, `+` works for both specializations. A call to `twice(true)` would report the
operator error in `twice<Bool>` and point to the call. Include representative calls to
your public generics in [tests](toolchain.md#tests) so that `rook check` checks those
specializations too.

```rook
fn twice<T>(x: T) -> T { return x + x }

test "double a number or repeat text" {
    assert(twice(3) == 6, "sum")
    assert(twice("ha") == "haha", "text")
}
```

Class and struct methods can introduce their own type parameters. A reference to a generic method can select a specialization such as `count.map<String>`. Generic methods use static specialization and cannot be overridden. Calls to virtual methods inside them still dispatch on the receiver. See [type constraints](../tests/cases/generics.rk) and [generic methods](../tests/cases/methods.rk).

## Functions and closures

A value of type `fn(Int) -> String` takes an integer and returns a string. Omit the result annotation for `Void`. Functions can be arguments, results, fields, and array elements. A reference such as `enemy.damage` saves the receiver when evaluated. Use `identity<Int>` for a generic function reference.

```rook
fn counter() -> fn() -> Int {
    var value = 0
    return fn() -> Int {
        value += 1
        return value
    }
}

fn main() {
    let next = counter()
    print(next())
    print(next())
}
```

Each call to `counter` creates new storage. Closures capturing the same `var` share updates. Captured parameters, fixed bindings, and loop variables follow the ordinary struct-copy and reference rules. A closure inside a method retains access to `this` and the class's private members. See [functions](../tests/cases/functions.rk) and [closures](../tests/cases/closures.rk).

## Coroutines

```rook
coroutine fn countdown(seconds: Int) -> Int {
    var left = seconds
    while left > 0 {
        yield left
        left -= 1
    }
}

fn main() {
    let timer: Coroutine<Int> = countdown(3)
    while timer.resume() { print(timer.value()) }
}
```

Calling a coroutine creates a handle. `resume()` returns true at each yield. Completion returns false and sets `done()`. The last yielded value remains available after completion. A coroutine that only suspends uses `Coroutine<Void>` and a bare `yield`.

Coroutines cooperate on the calling thread. A running coroutine cannot resume itself. Only its own body can yield. See [nested loops, methods, and closures](../tests/cases/coroutines.rk).

## Async tasks

```rook
async fn loadScore() -> Int {
    return 21
}

async fn totalScore() -> Int {
    let score = await loadScore()
    return score * 2
}

async fn main() -> Int {
    print(await totalScore())
    return 0
}
```

Calling an `async fn` creates a lazy `Task<T>`. `await` returns its result when the task completes and suspends the current task when the awaited task reports that it is still pending. `async fn main()` is resumed by the runtime until it completes. A task can also be driven manually with `resume()`, checked with `done()`, and read with `value()` after completion. Tasks cooperate on the calling thread.

A call like `save()` on its own discards the task before the body runs. Rook warns about
unused tasks. Write `await save()` to run it or `let pending = save()` to keep it for later.
If the task returns a [result](collections.md#optional-values-and-results), handle it with
`match await save()` or pass the error to your caller with `await save()?`.

Use a bare `yield` to let the caller run another task. Calling `cancel()` on
an unstarted or suspended task marks it done, cancels its awaited child,
and releases active process and HTTP operations owned by the task. It has
no effect on a task already running or completed. Check `cancelled()` before
reading a result. Awaiting a cancelled task raises a runtime error. Custom
implementations of `Task<T>` must implement both methods.

Use `--profile` to inspect resume and await counts, inclusive resume time,
elapsed await time, peak suspended task count, allocations, GC pauses and
completed HTTP operations. Client and server latencies are counted separately
in the same total. Nested task times overlap. Error traces identify each
async function in the resume chain. With profiling enabled, a failed
process or HTTP operation prints the caller stack even when the application
handles the error through `Result`. Trace events omit argument values.

See the [async task tests](../tests/cases/async.rk).

## Compile-time evaluation

```rook
comptime fn triangular(n: Int) -> Int {
    var total = 0
    for i in 0..n { total += i + 1 }
    return total
}

const SCORE: Int = triangular(5)
const DEBUG = true

fn main() {
    let bonus = comptime(triangular(3))
    comptime if DEBUG { print(SCORE + bonus) }
}
```

Module-level constants have optional type annotations. `comptime(expr)` evaluates a constant expression. Both branches of a `comptime if` must parse, and only the selected branch contributes code. Compile-time functions can loop and call one another. Results must be integers, finite floats, Booleans, or strings.

The compiler evaluates these expressions in a separate VM with a budget of one million instructions and 16 MiB of cumulative string allocations per compilation. Scalar operations, conversions, math, `substring`, and `assert` are available. I/O, randomness, platform functions, and host bindings are unavailable. See the [constant tests](../tests/cases/constants.rk).

## File names

```rook
@asset("png", "jpg")
fn load(path: String = "hero.png", scale: Int = 1) -> Int { return path.length * scale }

fn main() { print(load()) }
```

`@asset(...)` before a function or method says that its first `String` parameter names a file in the project's `assets` directory, with one of the listed extensions. `@asset()` accepts any file. `rook check`, `build`, `bundle` and `test` report a name that does not exist, differs in upper and lower case, or has another extension. `rook run` prints a warning and starts anyway.

Here `load()` checks `assets/hero.png`. If the file is missing, the error points to the default path in the declaration. Calling `load("ship.jpg")` checks only `assets/ship.jpg`. The same rule applies when a method inherits a default from its base class.

Rook can check string literals and constants. It skips names built at runtime, such as `load("${name}.png")`. It also skips packages and loose files without an `assets` directory.

You can also name a function that examines the text of the file.

```rook
private fn check(type: String, text: String) -> [String] {
    if text.length > 0 { return [] }
    return ["error", "the file is empty", "", ""]
}

@asset("txt", check)
fn story(path: String) -> Int { return path.length }

fn main() { print(story("intro.txt")) }
```

Rook runs `check` while it compiles, without access to files, the network or `extern` functions, and with a limit on instructions. It returns groups of four strings. `["error", message, "", ""]` reports a mistake, and a message that starts with a JSON path such as `$[2].name` points to that value. `["id", "", type, id]` declares an id, and `["link", path, type, id]` requires one. If the marked function is generic, `check` has the same type parameters, and `type` is the first type argument.

## Generated code

A library can write methods for your types with `@derive(library.Name)`, and types from your files with `@generate library.name("file")`. The guide to [macros and generated code](generators.md) shows which kind to choose, and how to use and write such libraries.

## Expression macros

```rook
macro fn twice(x) => x + x
macro fn trace(value) => print("${__FILE__}#${__LINE__} ${value}")
fn main() { trace(twice(21)) }
```

A macro evaluates its arguments exactly once from left to right and binds them to fixed local parameters. Free names resolve in the defining module. Each expansion is type-checked at the call site. `__FILE__` and `__LINE__` identify the outermost caller. Recursive expansion is rejected. See the [macro tests](../tests/cases/macros.rk).
