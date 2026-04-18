# Language guide

[Overview](../README.md) · [Advanced features](advanced.md)

A Rook program starts at `fn main()`. Declare `fn main() -> Int` to return an exit status to the operating system. A library can omit `main`. Save any complete example on this page as `sample.rook` and run `rook run sample.rook`.

## Bindings and functions

```rook
fn price(count: Int, cost: Float) -> Float {
    return count * cost
}

fn main() {
    let unitPrice = 2.5
    var count: Int = 2
    count += 1
    print("Total ${price(count, unitPrice)}")
}
```

The compiler infers a local binding's type from its initializer. A parameter type may be omitted when the function body or a call fixes it. A field may omit its type when it has an [initial value](#classes-and-methods). A function without a result annotation returns `Void`. A function with a result must return a value on every path. The return expression may start on the next line.

- `let` fixes a binding. Use `var` to reassign it. Both need an initializer.
- Parameters and loop variables have fixed bindings. A fixed binding to an object or array still permits changes to its contents.
- Parameters can have [default values](#default-values).
- Identifiers are case-sensitive. They contain ASCII letters, digits, or underscores and cannot start with a digit.
- A newline or `;` ends a statement. The separator is optional before `}`. Use `//` for a line comment or `/* ... */` for nested block comments.

### Default values

```rook
fn box(width: Int, height: Int = width, label = "box") -> String {
    return "${label} ${width}x${height}"
}

fn main() {
    assert(box(2) == "box 2x2", "both defaults")
    assert(box(2, 3) == "box 2x3", "default label")
    assert(box(2, 3, "tile") == "tile 2x3", "no defaults")
}
```

A caller can leave out trailing arguments that have a default value. Every parameter after the first one with a default needs one too. Without a type annotation, the parameter takes the type of its default. The default runs for each call that needs it, in the scope of the function. It can read earlier parameters and, in a method, `this`.

Functions, methods, and constructors accept default values. Extern functions, operators, enum payloads, and lambdas do not. A function stored in a variable takes all its arguments. An override inherits the defaults of the method it replaces. A call through an interface or trait uses the defaults declared there.

## Built-in types

| Type | Behavior |
| --- | --- |
| `Int` | Signed 64-bit integer. Decimal and hexadecimal literals include `42` and `0x2a`. Addition, subtraction, and multiplication wrap modulo 2⁶⁴. |
| `Float` | Double-precision number. Examples include `1.25` and `1e-3`. An `Int` or `Float32` converts to `Float` when required. |
| `Float32` | Single-precision number. Use `float32(x)` to narrow a `Float`. An `Int` converts through `Float` when a `Float32` is required. |
| `Bool` | Conditions require `true` or `false`. Numbers have no implicit truth value. |
| `String` | UTF-8 text in double quotes. Concatenation uses `+`. Interpolation evaluates expressions from left to right and converts each result with `str`. |
| `Void` | A function result with no value. A variable cannot store `Void`. |

Integer division truncates toward zero. The remainder has the sign of the dividend. Dividing the minimum integer by `-1` returns the minimum integer. Division by zero and out-of-range conversions to `Int` raise runtime errors. Use `int(x)` to truncate a float.

Use `\n`, `\r`, `\t`, `\"`, and `\\` for escapes. Write `\${x}` for literal interpolation syntax. Both `.length` and `substring(text, start, count)` count Unicode scalar values. `Bytes.length` still counts bytes. Rook has no null literal. Use [`Option<T>`](collections.md) to represent a missing value.

### Choosing a floating-point type

Use `Float` for clocks, accumulators, and calculations that need more than about seven significant decimal digits. Use `Float32` for compact native buffers when the precision is sufficient. Decimal literals are always `Float`. Arithmetic with a `Float` operand produces a `Float`. Mixing `Int` with `Float32` produces a `Float32`. Each single-precision arithmetic operation rounds its result before the next operation.

```rook
const STEP = float32(0.125)

fn main() {
    let positions: [Float32] = [0, 1, 2]
    var total = 0.0
    for i in 0..positions.length {
        positions[i] += STEP
        total += positions[i]
    }
    assert(total == 3.375, "sum")
    let x = float32(16777216)
    assert(x + 1 == x && x + 1.0 > x, "precision")
}
```

The math functions that take `Float` widen single-precision arguments. Arrays keep their declared element type. To widen a `[Float32]`, copy its elements into a `[Float]`. Runtime overflow can produce infinity. Compile-time constants must be finite.

## Control flow

```rook
fn main() {
    var total = 0
    for i in 0..8 {
        if i % 2 != 0 { continue }
        total += i
    }
    while total > 0 {
        print(total)
        total -= 4
    }
}
```

This prints `12`, `8`, and `4`. The range `a..b` evaluates both bounds once. It includes `a`, excludes `b`, and is empty when `a >= b`. Use `while` for decreasing sequences. The bodies of `if`, `else if`, `else`, `for`, and `while` require braces. Use `break` to leave a loop or `continue` to skip to the next iteration.

Operators bind in this order, from highest precedence to lowest.

1. Member access, indexing, calls, and [`?`](collections.md#pass-errors-to-the-caller)
2. Unary `!`, `-`, and `~`
3. `*`, `/`, `%`
4. `+`, `-`
5. `<<`, `>>`
6. `&`
7. `^`
8. `|`
9. `??`
10. `<`, `<=`, `>`, `>=`
11. `==`, `!=`
12. `&&`
13. `||`

The logical operators short-circuit. [`??`](collections.md#optional-values-and-results) supplies a fallback for an empty option and groups from right to left. The other binary operators group from left to right. The built-in `%` takes integers. Assignments are statements. The compound forms `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, and `>>=` evaluate the receiver and index once before the right-hand side.

### Bitwise operators

```rook
const JUMP = 1 << 0
const DASH = 1 << 1

fn main() {
    var actions = JUMP | DASH
    actions &= ~JUMP
    assert(actions & DASH != 0 && actions & JUMP == 0, "only dash remains")
    let color = 0x12abff
    let green = color >> 8 & 0xff
    assert(green == 0xab, "green channel")
}
```

The operators `&`, `|`, `^`, `~`, `<<`, and `>>` take `Int` operands. A left shift discards overflowing bits. A right shift keeps the sign. A shift count outside 0 to 63 raises a runtime error. Bitwise operators bind tighter than comparisons, so `flags & DASH != 0` needs no parentheses.

## Arrays and iteration

```rook
fn main() {
    let scores: [Int] = []
    scores.push(4)
    scores.push(8)
    scores[0] += 2
    for score in scores { print(score) }
    print(scores.pop())
    scores.remove(0)
    assert(scores.length == 0, "expected an empty array")
}
```

Arrays are zero-indexed. An empty literal needs a type from its context. Otherwise the first element determines the element type when no context exists. `pop()` removes and returns the last element. `remove(i)` shifts later elements left. `clear()` removes every element. An out-of-range access or `pop()` on an empty array raises an error.

A loop over an array saves its original length and stops early if the array shrinks past the next index. Appending elements cannot extend the loop. Removing elements can shift an item past the current index. Struct elements are copied on iteration. Use an index to modify the stored struct.

A loop can also consume a [coroutine](advanced.md#coroutines) that yields values. Breaking out leaves the coroutine suspended. See the [iteration tests](../tests/cases/iteration.rook).

## Tuples

A tuple groups a fixed number of values without declaring a struct.

```rook
fn divide(a: Int, b: Int) -> (Int, Int) {
    return (a / b, a % b)
}

fn main() {
    let (quotient, rest) = divide(17, 5)
    print("${quotient} remainder ${rest}")

    let scores = [("Rani", 4), ("Budi", 7)]
    for (name, score) in scores { print("${name}: ${score}") }

    let best = scores[1]
    assert(best.0 == "Budi" && best.1 == 7, "elements by position")
}
```

A tuple type such as `(String, Int)` lists at least two element types. Read or assign an element by its position, starting at `.0`. Tuples copy on assignment and compare by contents, like [structs](advanced.md#structs-and-operators).

`let`, `var`, and `for` accept a pattern of names. Use `_` to skip an element and nest parentheses for nested tuples, as in `let (id, (x, _)) = item`. The pattern must match the size of the tuple and bind at least one name. To check the elements, use a tuple pattern in a [match expression](advanced.md#enums-and-pattern-matching).

## Classes and methods

```rook
class Actor {
    var name: String
    var hp: Int = 10
    fn damage(n: Int) { this.hp -= n }
}

class Knight extends Actor {
    override fn damage(n: Int) { this.hp -= n / 2 }
}

fn main() {
    let actor: Actor = Knight("Rani")
    actor.damage(4)
    print(actor.hp)
}
```

The call dispatches to `Knight.damage` and prints `8`. A class extends one base class. An override must match the inherited signature. Use `this` for instance fields and methods. Without a custom constructor, arguments fill fields in declaration order, starting with inherited fields. All omitted fields need defaults. Each instance evaluates its defaults separately without access to `this`.

A field with an initial value can omit its type.

```rook
import collections as c

struct Point {
    var x = 0.0
    var y = 0.0
}

class Player {
    var hp = 10
    var position = Point(2, 4)
    var items = c.Map<String, Int>()
}

fn main() {
    let player = Player()
    player.items.set("potion", 2)
    assert(player.hp == 10 && player.items.size() == 1, "inferred fields")
}
```

The compiler infers the type from literals, constants, operators on built-in types, constructors, qualified enum variants, functions, and lambdas. An array uses the type of its first element. Write the type for an empty array, a macro, a method call, or a field that should hold a base class, an interface, or a wider number.

Classes and arrays have reference semantics. Their default equality compares identity. Strings, structs, and enums compare contents. A subclass instance can stand in for its base class, but arrays are invariant. This keeps a reference to an array of knights from accepting other kinds of actors.

## Imports and built-ins

An import such as `import world.player` resolves `world/player.rook` in the importing file's directory, then the project's `src` directory, the project root, and the standard library. A declared package name takes priority. The compiler loads each canonical path once. A module that declares `namespace world.player` supports `import world.player as p` and qualified access such as `p.Player()`.

Use `rook api` to list signatures. An asterisk denotes a value of any type. Common functions include `print`, `str`, `assert`, `min`, `max`, `clamp`, `sqrt`, `seed`, and `random`. The trigonometric functions use radians. Use `heapSize()` to count managed heap objects and `collect()` to request a collection. The count is diagnostic. Optimized native code may keep records or arrays outside the managed heap, so programs should not depend on identical counts across targets.

Continue with [the standard library](collections.md) or explore the [executable language examples](../tests/cases).
