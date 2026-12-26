# Generated code

[Advanced features](advanced.md) · [Project commands](toolchain.md)

A library can write Rook code while your program compiles. It reads the shape of a type or the contents of a file, so you do not repeat either by hand. The generated code is checked like any other code, and it can only add to a program. It never changes what you wrote.

## Methods for your types

`@derive` before a struct, class or enum asks libraries to write the methods of an interface. The `sync` package sends the changes of a struct over a network:

```sh
rook add registry:sync@1.0.0 --offline
```

```rook ignore
import sync

@derive(sync.Synced)
struct Player { var x: Float = 0; var y: Float = 0; var name: String = "" }

fn main() {
    let sender = sync.Sender<Player>()
    let receiver = sync.Receiver<Player>(Player())
    match sender.changes(Player(1, 2, "Ada")) {
        Some(message) => print(core.expect(receiver.apply(message)).name)
        None => print("nothing changed")
    }
}
```

The type implements the interface afterwards. Separate several interfaces with commas. A method that you write yourself replaces the generated one. Every field of the type needs a written type.

## Types from your files

`@generate` stands alone at the top level of a file. The `cdb` package reads the files of the CastleDB editor from the `assets` directory:

```rook ignore
// src/data.rook
import cdb

@generate cdb.types("data.cdb")
```

The declarations belong to that file, and other files import them from there. Rook compiles the program again when the file changes during `rook run --watch`. A mistake in the file stops the compiler and names the line in that file.

## See the generated code

```sh
rook expand
rook expand --type Player
```

`rook expand` prints everything that libraries wrote, with the annotation that asked for it. When generated code does not compile, the error points to the annotation and quotes the line. Editors complete the generated names and jump to the annotation.

## Write a library

This library writes a method that lists the fields of a type. A generator is an ordinary function. It gets a description from the [`meta` module](../lib/meta.rook) and returns Rook code, or an error.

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

`@derivable(function)` marks an interface with the function that writes its methods. The function takes a `meta.Declaration` and may be private. `@generator("txt")` marks a public function that writes declarations from a file with one of these extensions. Its first parameter is a `meta.File`, and any others receive literal arguments.

These rules make generated code predictable:

- Names in the code mean what they mean in the file of the generator, whatever the program imports. `part` above stays private to the library. Write types of the program with `field.type.code`.
- `@derive` writes only methods. A `private fn` is a helper that no other code can see. Call it with `this`.
- `type.find(field.type)` gives the declaration of any struct, class or enum that the fields lead to, so nested types need no annotation of their own.
- `meta.quote(text)` turns any text into a string literal.
- An error that starts with a field, as in `.name: message`, points to that field. For a file, start with a JSON path such as `$.items[2].price: message`.
- A generator can compute but not reach files, the network, the system or `extern` functions. Its instructions and memory are limited. The same input must give the same code, because Rook reuses the result.
- A generator cannot run on a file that it depends on. Keep the library and the types that use it in different files.

The packages [`sync`](../examples/sync/src/generator.rook) and [`cdb`](../examples/cdb/src/generator.rook) are complete examples.
