# Macros and generated code

Rook can do work while it compiles a program, and libraries can write code for you. `@derive`, `@generate` and `rook expand` need Rook 3.1.

## Which one to use

| You want to | Use | Example |
| --- | --- | --- |
| Shorten an expression that you repeat, with the line of the call | [`macro fn`](advanced.md#expression-macros) | `trace(speed)` prints the file, the line and the value |
| Compute a constant before the program starts | [`comptime`](advanced.md#compile-time-evaluation) | A table of sines |
| Give a type methods that follow from its fields | [`@derive`](#methods-for-your-types) | Send a player over a network |
| Get types from a file in `assets` | [`@generate`](#types-from-your-files) | Items from a level editor |

Start with an ordinary function. Reach for a macro when the function would need to know the fields of a type or the contents of a file.

## Methods for your types

`@derive` before a struct, class or enum asks libraries to write the methods of an interface. The [`sync`](https://fanorisky.github.io/RookLang/packages.html) package sends the changes of a struct over a network. Add it to your project:

```sh
rook add registry:sync
```

```rook [sync:src/main.rook]
import core
import sync

@derive(sync.Synced)
struct Player { var x: Float = 0; var y: Float = 0; var name: String = "" }

fn main() {
    let sender = sync.Sender<Player>()
    let receiver = sync.Receiver<Player>(Player())
    var player = Player(1, 2, "Ada")
    for step in 0..3 {
        match sender.changes(player) {
            Some(message) => {
                let copy = core.expect(receiver.apply(message))
                print("${message.length} characters: ${copy.name} at ${copy.x}, ${copy.y}")
            }
            None => print("nothing changed")
        }
        if step == 0 { player.x = 5 }
    }
}
```

The first message holds the whole player. After that, only the changed field travels, and nothing at all if nothing changed:

```text [sync:output]
12 characters: Ada at 1, 2
5 characters: Ada at 5, 2
nothing changed
```

`@derive` wrote these two methods. You would otherwise write them yourself and change them with every new field:

```text [sync:expand]
// src/main.rook:4 @derive(Synced) Player
fn pack(out: Writer) {
    out.float(this.x)
    out.float(this.y)
    out.string(this.name)
}
fn unpack(from: Reader) {
    this.x = from.float()
    this.y = from.float()
    this.name = from.string()
}
```

The type implements the interface afterwards. Separate several interfaces with commas. A method that you write yourself replaces the generated one. Every field of the type needs a written type.

| `sync` | Use |
| --- | --- |
| `Sender<T>().changes(value)` | The message for everyone who has the earlier ones, or `None` |
| `sender.full()` | The whole value, for someone who joins later |
| `sender.decimals = 2` | Round numbers to send less. -1 keeps all digits |
| `Receiver<T>(start).apply(message)` | The new value, or `Err` for a broken message, which changes nothing |

Deliver the messages in order and without gaps, for example over a [WebSocket](application.md#websocket).

## Types from your files

`@generate` stands alone at the top level of a file. The `cdb` package reads the files of the CastleDB editor from the `assets` directory. This one has a sheet with two items:

```json [cdb:assets/data.cdb]
{
	"sheets": [
		{
			"name": "items",
			"columns": [
				{ "typeStr": "0", "name": "id" },
				{ "typeStr": "1", "name": "name" },
				{ "typeStr": "3", "name": "price" },
				{ "typeStr": "5:Common,Rare", "name": "rarity" },
				{ "typeStr": "6:items", "name": "upgrade", "opt": true }
			],
			"lines": [
				{ "id": "sword", "name": "Iron sword", "price": 30, "rarity": 0, "upgrade": "moonblade" },
				{ "id": "moonblade", "name": "Moon blade", "price": 250, "rarity": 1 }
			],
			"separators": [],
			"props": {}
		}
	],
	"customTypes": [],
	"compress": false
}
```

Add the package with `rook add registry:cdb`, and give the types a file of their own:

```rook [cdb:src/data.rook]
import cdb

@generate cdb.types("data.cdb")
```

Other files import them from there. Columns become fields, choices become enums and IDs become constants:

```rook [cdb:src/main.rook]
import core
import data as tables
import fs

fn main() {
    let db = core.expect(tables.load(core.expect(fs.readText("assets/data.cdb"))))
    let sword = db.items.get(tables.itemsSword)
    print("${sword.name} costs ${sword.price}")
    match sword.upgrade {
        Some(id) => print("Upgrades to ${db.items.get(id).name}")
        None => print("No upgrade")
    }
    for item in db.items.all() {
        if item.rarity == tables.ItemsRarity.Rare { print("${item.name} is rare") }
    }
}
```

```text [cdb:output]
Iron sword costs 30
Upgrades to Moon blade
Moon blade is rare
```

A mistake in the file stops the compiler and names its line. This is what it says when the price is a text, or when an item upgrades to one that does not exist:

```text
assets/data.cdb:14:57: error: $.sheets[0].lines[1].price: expected a JSON number
assets/data.cdb:13:81: error: $.sheets[0].lines[0].upgrade: no row of the sheet items has the ID "moonblad"
```

Rook compiles the program again when the file changes during `rook run --watch`. Leave out columns that the game does not need with `@generate cdb.types("data.cdb", "items.icon,items.picture")`.

## See the generated code

```sh
rook expand
rook expand --type Player
```

`rook expand` prints everything that libraries wrote, with the annotation that asked for it. When generated code does not compile, the error points to the annotation and quotes the line. Editors complete the generated names and jump to the annotation.

## Write a library

This section builds a library with both kinds of generators. Create a project with `rook new guide` and add three files.

A generator is an ordinary function. It gets a description from the [`meta` module](#the-meta-module) and returns Rook code, or an error:

```rook [src/labels.rook]
namespace labels
import core
import meta

@derivable(write)
interface Labeled { fn label() -> String }

private fn write(type: meta.Declaration) -> core.Result<String, String> {
    var parts = meta.quote(type.type.name)
    for field in type.fields {
        if field.type.kind == meta.Kind.Function { return Err(".${field.name}: a function has no label") }
        parts += " + part(${meta.quote(field.name)}, str(this.${field.name}))"
    }
    return Ok("fn label() -> String { return ${parts} }")
}

private fn part(name: String, value: String) -> String { return " " + name + "=" + value }

@generator("txt")
fn words(file: meta.File, prefix: String = "") -> core.Result<String, String> {
    if file.text == "" { return Err("the file is empty") }
    return Ok("const ${prefix}Text = ${meta.quote(file.text)}")
}
```

`write` belongs to `@derive`. For each field it adds a call of `part` to the code of the method. `words` belongs to `@generate`. It turns a text file into a constant:

```text [assets/greeting.txt]
Hello
```

```rook [src/main.rook]
import labels

@generate labels.words("greeting.txt", "Greeting")

@derive(labels.Labeled)
struct Point { var x: Int; var y: Int }

fn main() {
    print(GreetingText)
    print(Point(3, 4).label())
}
```

```text [output]
Hello

Point x=3 y=4
```

Look at the code that they wrote with `rook expand`:

```text [expand]
// src/main.rook:3 @generate labels.words("greeting.txt")
const GreetingText = "Hello\n"

// src/main.rook:5 @derive(labels.Labeled) Point
fn label() -> String { return "Point" + part("x", str(this.x)) + part("y", str(this.y)) }
```

`@derivable(function)` marks an interface with the function that writes its methods. The function takes a `meta.Declaration` and may be private. `@generator("txt")` marks a public function that writes declarations from a file with one of these extensions. Its first parameter is a `meta.File`, and any others receive literal arguments.

### Report mistakes

Return `Err` when the type or the file does not fit. An error that starts with a field, as in `.name: message`, points to that field in the user's program:

```rook ignore
@derive(labels.Labeled)
struct Button { var click: fn() -> Int }
```

```text
src/main.rook:4:21: error: a function has no label
```

For a file, start with a JSON path such as `$.items[2].price: message`. Without one, the error points to the first line of the file.

### Test a library

Declare a type in a test and use the generated methods:

```rook [tests/labels.rook]
import src.labels as labels

@derive(labels.Labeled)
private struct Pair { var left: Int; var right: String }

test "the label names every field" {
    assert(Pair(1, "b").label() == "Pair left=1 right=b", "label")
}
```

```sh
rook test tests/labels.rook
```

### Rules

These rules make generated code predictable:

- Names in the code mean what they mean in the file of the generator, whatever the program imports. `part` above stays private to the library. Write types of the program with `field.type.code`.
- `@derive` writes only methods. A `private fn` is a helper that no other code can see. Call it with `this`.
- `type.find(field.type)` gives the declaration of any struct, class or enum that the fields lead to, so nested types need no annotation of their own.
- `meta.quote(text)` turns any text into a string literal.
- A generator can compute but not reach files, the network, the system or `extern` functions. Its instructions and memory are limited. The same input must give the same code, because Rook reuses the result.
- A generator cannot run on a file that it depends on. Keep the library and the types that use it in different files.

[Publish the library](toolchain.md#publish-a-package) like any other. The packages [`sync`](../examples/sync/src/generator.rook) and [`cdb`](../examples/cdb/src/generator.rook) are complete examples.

## The meta module

| `meta.Declaration` | The type after `@derive` |
| --- | --- |
| `type` | Its `Type` |
| `base` | An array with the base class, or empty |
| `fields` | The fields that it adds to its base class |
| `variants` | The variants of an enum |
| `methods` | The names of the methods that the user wrote |
| `hasConstructor` | Whether it has a `constructor` |
| `types` | Every struct, class and enum that the fields and variants lead to |
| `find(type)` | The declaration of one of these types, or `None`. Classes of the SDK have none |

| `meta.Field` | A field of a type or variant |
| --- | --- |
| `name`, `type` | The name and the `Type` |
| `hasDefault` | Whether the declaration gives an initial value |
| `isPublic` | Whether other files can read it |

| `meta.Type` | |
| --- | --- |
| `kind` | One of the kinds below |
| `name` | The name for people, such as `Item` or `[Int]` |
| `code` | How generated code spells the type. It works even if the library does not import it |
| `arguments` | The element of an array or option, the key and value of a map, the parts of a tuple, the result and parameters of a function, or the arguments of a generic type |

`meta.Kind` is `Int`, `Float`, `Float32`, `Bool`, `String`, `Bytes`, `Array`, `Option`, `Map`, `Tuple`, `Function`, `Struct`, `Class`, `Enum`, `Interface`, `Parameter` for a type parameter, or `Other`.

`meta.Variant` has a `name` and `fields`. `meta.File` has the `name` of the file inside `assets` and its `text`. `meta.quote(text)` turns any text into a string literal.
