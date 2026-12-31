"""Module identity, name lookup, public imports, and module resolution."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

rook, vm = (str(Path(p).resolve()) for p in sys.argv[1:3])
MARKERS = ("$file", "$ambiguous", "::")


def run(*args, code=0, env=None, stdin=None, cwd=None):
    p = subprocess.run(list(map(str, args)), capture_output=True, timeout=120, input=stdin, cwd=cwd,
                       env={**os.environ, **(env or {})})
    if p.returncode != code:
        raise AssertionError(f"{args} returned {p.returncode}, expected {code}\n{p.stdout}\n{p.stderr}")
    if stdin is None:  # The language server counts bytes. Everything else is text.
        p.stdout, p.stderr = (out.replace(b"\r\n", b"\n") for out in (p.stdout, p.stderr))
    return p


def write(root, files):
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text if isinstance(text, str) else json.dumps(text), encoding="utf-8")


def accept(root, files, output, entry="main.rk"):
    """Run the interpreter, stored bytecode, and native code."""
    write(root, files)
    main = root / entry
    run(rook, "build", main, "-o", root / "p.rbc")
    run(rook, "build", root / "p.rbc", "--native", "-o", root / "p")
    for command in ((rook, "run", main), (vm, root / "p.rbc"), (root / "p",)):
        found = run(*command).stdout.decode()
        assert found == output, (command, found)


def reject(root, files, *expected, entry="main.rk"):
    write(root, files)
    err = run(rook, "check", root / entry, code=1).stderr.decode()
    for text in expected:
        assert text in err, (text, err)
    assert not any(marker in err for marker in MARKERS), err


ITEM = "class Item { var n: Int }\n"


def same_type_name(root):
    accept(root, {
        "a.rk": ITEM + "fn make() -> Item { return Item(1) }\nfn show(i: Item) -> Int { return i.n }",
        "b.rk": ITEM + "fn make() -> Item { return Item(2) }\nfn show(i: Item) -> Int { return i.n * 10 }",
        "main.rk": "import a as a\nimport b as b\nfn main() {\n"
                     "print(str(a.show(a.make())) + \" \" + str(b.show(b.make())) + \" \" + str(a.make()) + \" \" + str(a.Item(3).n + b.Item(4).n)) }",
    }, "1 20 <Item> 7\n")
    reject(root, {"bad.rk": "import a as a\nimport b as b\nfn main() { print(a.show(b.make())) }"},
           "expected Item (a.rk), got Item (b.rk)", entry="bad.rk")
    reject(root, {"list.rk": "import a as a\nimport b as b\nfn main() { let x: [a.Item] = [b.make()] }"},
           "expected Item (a.rk), got Item (b.rk)", entry="list.rk")
    reject(root, {"own.rk": "import a as a\n" + ITEM + "fn main() { print(a.show(Item(1))) }"},
           "expected Item (a.rk), got Item (own.rk)", entry="own.rk")


def ambiguous_names(root):
    files = {"a.rk": ITEM + "fn only() -> Int { return 1 }", "b.rk": ITEM + "fn size() -> Int { return 2 }"}
    accept(root, {**files, "main.rk": "import a\nimport b\nfn main() { print(only() + size()) }"}, "3\n")
    for use in ("let x = Item(1)", "let x: [Item] = []"):
        reject(root, {"main.rk": "import a\nimport b\nfn main() { " + use + " }"},
               "'Item' is ambiguous: a.rk and b.rk declare it")
    reject(root, {"main.rk": "import a\nimport b\nclass Big extends Item {}\nfn main() {}"},
           "'Item' is ambiguous")
    reject(root, {"main.rk": "import b\nimport a\nfn main() { let x = Item(1) }"}, "'Item' is ambiguous")


def own_declaration_first(root):
    accept(root, {
        "a.rk": ITEM + "fn who() -> String { return \"a\" }",
        "main.rk": "import a\nclass Item { var n: Int; var tag: String }\nfn who() -> String { return \"own\" }\n"
                     "fn main() { print(str(who()) + \" \" + str(Item(1, \"x\").tag)) }",
    }, "own x\n")
    reject(root, {"p.rk": "fn print(x: Int) {}", "main.rk": "import p\nfn main() { print(1) }"},
           "duplicate global 'print'")


def transitive_names(root):
    write(root, {"a.rk": ITEM + "enum Side { Left, Right }\nconst Top: Int = 4\nfn deep() -> Int { return 1 }",
                 "b.rk": "import a\nfn item() -> Item { return Item(5) }\nfn side() -> Side { return Left }"})
    accept(root, {"main.rk": "import b\nfn main() { let i = item(); print(str(i.n) + \" \" + str(side().tag)) }"}, "5 0\n")
    for use, name in (("Item(1)", "Item"), ("deep()", "deep"), ("Top", "Top"), ("Left", "Left")):
        reject(root, {"main.rk": "import b\nfn main() { let x = " + use + " }"},
               "unknown", f"'{name}'. It is declared in a.rk")
    reject(root, {"main.rk": "import b\nfn main() { let x: [Item] = [] }"}, "It is declared in a.rk")


def variants(root):
    write(root, {"a.rk": "enum Side { Left, Right }\nfn flip(s: Side) -> Side { return match s { Left => Right, _ => Left } }"})
    accept(root, {"main.rk": "import a\nfn main() { print(str(flip(Left).tag) + \" \" + str(flip(Side.Right).tag)) }"}, "1 0\n")
    accept(root, {"main.rk": "import a as a\nfn main() { print(str(a.flip(a.Side.Left).tag) + \" \" + str(a.flip(Right).tag))\n"
                               "let s: a.Side = Right; print(match s { Left => 1, Right => 2 }) }"}, "1 0\n2\n")
    reject(root, {"main.rk": "import a as a\nfn main() { let s = Left }"}, "unknown variable 'Left'")
    reject(root, {"b.rk": "enum Turn { Left, Back }", "main.rk": "import a\nimport b\nfn main() { let s = Left }"},
           "ambiguous enum variant 'Left' of Side and Turn, qualify with its type")
    reject(root, {"c.rk": "enum Side { Left }", "main.rk": "import a\nimport c as c\nfn main() { let s: c.Side = flip(Left) }"},
           "expected Side (c.rk), got Side (a.rk)")


def public_import(root):
    write(root, {
        "a.rk": ITEM + "enum Side { Left, Right }\nclass Box<T> { var v: T }\nconst Top: Int = 4\n"
                         "macro fn twice(x) => x + x\nfn count(i: Item) -> Int { return i.n }\n"
                         "fn open(b: Box<Item>) -> Int { return b.v.n }",
        "mid.rk": "public import a as inner\nfn mid() -> Item { return inner.Item(7) }",
        "facade.rk": "public import mid\nfn wrap(i: Item) -> Box<Item> { return Box<Item>(i) }",
    })
    accept(root, {"main.rk": """import facade
import a as direct
fn main() {
    let i: direct.Item = mid()
    print(str(count(i)) + \" \" + str(direct.count(Item(3))) + \" \" + str(open(direct.Box<Item>(i))) + \" \" + str(direct.open(wrap(i))))
    print(str(Top) + \" \" + str(twice(Top)) + \" \" + str(Left == direct.Side.Left))
}
"""}, "7 3 7 7\n4 8 true\n")
    accept(root, {"main.rk": "import facade as f\nfn main() { let s: f.Side = Right\n"
                               "print(str(f.count(f.Item(2))) + \" \" + str(s.tag) + \" \" + str(f.Box<f.Item>(f.mid()).v.n)) }"}, "2 1 7\n")
    reject(root, {"main.rk": "import facade as f\nfn main() { print(count(f.mid())) }"},
           "unknown function 'count'")
    reject(root, {"plain.rk": "import a\nfn x() {}", "main.rk": "import plain\nfn main() { print(Top) }"},
           "unknown variable 'Top'")
    reject(root, {"plain.rk": "import a\nprivate class Hidden {}", "main.rk":
                  "public import plain\nfn main() { let x = Hidden() }"}, "Hidden")


def namespaced_facade(root):
    accept(root, {
        "shapes/circle.rk": "namespace shapes.circle\nstruct Circle { var r: Int }",
        "shapes.rk": "namespace shapes\npublic import shapes.circle\nfn area(c: Circle) -> Int { return c.r * c.r * 3 }",
        "main.rk": "import shapes\nimport shapes.circle\nfn main() {\n"
                     "print(str(shapes.area(shapes.Circle(2))) + \" \" + str(shapes.area(shapes.circle.Circle(1)))) }",
    }, "12 3\n")


def public_import_conflicts(root):
    files = {"a.rk": ITEM, "b.rk": ITEM, "main.rk": "import f\nfn main() {}"}
    reject(root, {**files, "f.rk": "public import a\npublic import b"},
           "f.rk:", "public imports export different declarations of 'Item'")
    reject(root, {"f.rk": "public import a\n" + ITEM},
           "public import of 'Item' conflicts with a declaration in this module")
    reject(root, {"f.rk": "public import a\nprivate " + ITEM}, "public import of 'Item' conflicts")
    # The same declaration through two paths is not a conflict.
    accept(root, {"b.rk": "public import a", "f.rk": "public import a\npublic import b",
                  "main.rk": "import f\nimport b\nimport a\nfn main() { print(Item(6).n) }"}, "6\n")


def cyclic_public_import(root):
    accept(root, {
        "a.rk": "public import b\nclass A { var n: Int }\nfn a(x: B) -> Int { return x.n }",
        "b.rk": "public import a\nclass B { var n: Int }\nfn b(x: A) -> Int { return x.n }",
        "main.rk": "import a\nfn main() { print(a(B(1)) + b(A(2))) }",
        "other.rk": "import b\nfn main() { print(a(B(1)) + b(A(2))) }",
    }, "3\n")
    accept(root, {}, "3\n", entry="other.rk")
    reject(root, {"b.rk": "public import a\nclass A { var n: Int }"}, "conflicts with a declaration")


def shadowed_sdk(root):
    # The project replaces 'core' for itself, never for the SDK.
    accept(root, {
        "core.rk": "namespace core\nenum Option { Nothing }\nfn mark() -> Int { return 9 }",
        "main.rk": "import core\nimport json\nstruct P { var n: Int }\nfn main() {\n"
                     "print(str(core.mark()) + \" \" + str(core.Option.Nothing.tag) + \" \" + str(match json.encode(P(1)) { Ok(s) => s, Err(e) => e })) }",
    }, "9 0 {\"n\":1}\n")


def self_named_module(root):
    accept(root, {
        "math.rk": "import math as std\nfn half(x: Int) -> Int { return std.floorDiv(x, 2) }",
        "main.rk": "import math as m\nfn main() { print(m.half(5)) }",
    }, "2\n")
    reject(root, {"solo.rk": "import solo\nfn main() {}"}, "module 'solo' not found", entry="solo.rk")


def package(name, **deps):
    return {"name": name, "entry": "src/lib.rk", "dependencies": deps}


def packages(root):
    helper = "class Item { var n: Int }\nfn tag(i: Item) -> String { return \"%s\" + str(i.n) }"
    write(root, {
        "one/rook.json": package("one"), "one/src/utils.rk": helper % "one",
        "one/src/lib.rk": "namespace one\nimport utils\nfn make() -> Item { return Item(1) }\nfn show(i: Item) -> String { return tag(i) }",
        "two/rook.json": package("two", one="../one"), "two/src/utils.rk": helper % "two",
        "two/src/lib.rk": "namespace two\nimport utils as u\npublic import one\nfn pass() -> String { return show(one.make()) + u.tag(u.Item(2)) }",
        "app/rook.json": {"name": "app", "entry": "src/main.rk", "dependencies": {"one": "../one", "two": "../two"}},
        "app/src/utils.rk": helper % "app",
    })
    app = root / "app"
    # Three modules named 'utils', and one type reached directly and through a re-export.
    accept(app, {"src/main.rk": "import one\nimport two\nimport utils\nfn main() {\n"
                                  "print(str(two.pass()) + \" \" + str(tag(Item(3))) + \" \" + str(two.show(one.make())) + \" \" + str(one.show(two.make()))) }"},
           "one1two2 app3 one1 one1\n", entry="src/main.rk")
    for flags in (("--offline",), ("--frozen", "--offline")):
        run(rook, "install", "--offline", cwd=app)
        run(rook, "check", app, *flags)
    reject(app, {"src/bad.rk": "import one\nimport utils\nfn main() { print(tag(one.make())) }"},
           "expected Item (src/utils.rk), got Item (src/utils.rk in local:one)", entry="src/bad.rk")
    # A dependency and a project file with the same name must not hide each other.
    write(app, {"src/one.rk": "fn mine() -> Int { return 5 }"})
    reject(app, {}, "import 'one' is ambiguous: it names a dependency and src/one.rk", entry="src/main.rk")
    accept(app, {"src/path.rk": "import src.one as own\nfn main() { print(own.mine()) }"}, "5\n",
           entry="src/path.rk")
    (app / "src/one.rk").unlink()
    # The same rule holds inside a package.
    write(root, {"two/src/one.rk": "fn mine() -> Int { return 5 }"})
    reject(app, {}, "src/one.rk in local:two", entry="src/main.rk")


def names_of(path):
    return sorted(set(re.findall(rb"\$file[A-Za-z0-9_$:]*?::[A-Za-z0-9_.:]+", path.read_bytes())))


def stable_identity(root):
    parts = {
        "src/deep/a.rk": ITEM + "private fn hidden() -> Int { return 1 }\nfn a() -> Int { return hidden() }",
        "src/b.rk": "public import deep.a\nclass Box<T> { var v: T }\nfn b() -> Box<Item> { return Box<Item>(Item(2)) }",
        "rook.json": {"name": "app", "entry": "src/main.rk", "dependencies": {"lib": "../lib"}},
        "../lib/rook.json": package("lib"),
        "../lib/src/lib.rk": "import inner\nfn go() -> Int { return Part(3).n }",
        "../lib/src/inner.rk": "class Part { var n: Int }",
    }
    body = "fn main() { print(a() + b().v.n + go()) }"
    orders = (["b", "deep.a", "lib"], ["lib", "deep.a", "b"], ["deep.a as x", "lib", "b"])
    seen, bytecode = [], []
    # Two checkouts whose paths have the same length, so that only the path differs.
    for place in ("aaaa", "bbbb"):
        app = root / place / "app"
        write(app, parts)
        for order in orders:
            write(app, {"src/main.rk": "".join(f"import {name}\n" for name in order) + body})
            run(rook, "build", app, "-o", app / "p.rbc")
            seen.append(names_of(app / "p.rbc"))
        bytecode.append((app / "p.rbc").read_bytes().replace(place.encode(), b"????"))
        run(rook, "build", app, "-o", app / "again.rbc")
        assert (app / "p.rbc").read_bytes() == (app / "again.rbc").read_bytes()
        assert run(vm, app / "p.rbc").stdout == b"6\n"
    assert all(names == seen[0] for names in seen), seen
    assert b"$file$src$deep$a::Item" in seen[0] and b"$filelocal:3alib$src$inner::Part" in seen[0], seen[0]
    assert bytecode[0] == bytecode[1]
    assert not any(str(root).encode().split(b"/")[-1] in name for name in seen[0])


def moved_sdk(root):
    source = Path(__file__).resolve().parents[1] / "lib"
    names = []
    for place in ("one", "deeper/two"):
        target = root / place / "share/rook"
        shutil.copytree(source, target)
        write(target, {"plain.rk": "class Plain { var n: Int }"})
        write(root, {"use.rk": "import plain\nimport json\nfn main() { print(Plain(4)) }"})
        run(rook, "build", root / "use.rk", "-o", root / "p.rbc", env={"ROOK_HOME": str(root / place)})
        assert run(vm, root / "p.rbc").stdout == b"<Plain>\n"
        names.append(names_of(root / "p.rbc"))
    assert names[0] == names[1] and b"$file:sdk$plain::Plain" in names[0], names


def linked_files(root):
    write(root, {"shared/x.rk": "class X { var n: Int }", "shared/y/x.rk": "class X { var n: Int }",
                 "app/main.rk": "import one as a\nimport two as b\nfn main() { print(a.X(1).n + b.X(2).n) }"})
    try:
        (root / "app/one.rk").symlink_to(root / "shared/x.rk")
        (root / "app/two.rk").symlink_to(root / "shared/y/x.rk")
    except OSError:
        return
    run(rook, "build", root / "app/main.rk", "-o", root / "p.rbc")
    assert run(vm, root / "p.rbc").stdout == b"3\n"
    assert b"$file$one::X" in names_of(root / "p.rbc") and b"$file$two::X" in names_of(root / "p.rbc")


def readable_output(root):
    write(root, {
        "util.rk": "class Deep { var n: Int\nfn crash() -> Int { let a = [1]; return a[this.n] } }\n"
                     "private fn go<T>(x: T) -> Int { return Deep(5).crash() }\nfn start() -> Int { return go<Int>(1) }\n"
                     "async fn later() -> Int { return start() }",
        "main.rk": "import util\nfn main() { print(Deep(1)); start() }",
        "task.rk": "import util\nasync fn main() { await later() }",
    })
    for entry in ("main", "task"):
        run(rook, "build", root / f"{entry}.rk", "-o", root / "p.rbc")
        run(rook, "build", root / "p.rbc", "--native", "-o", root / "p")
        for command in ((rook, "run", root / f"{entry}.rk"), (vm, root / "p.rbc"), (root / "p",)):
            p = run(*command, code=1)
            text = (p.stdout + p.stderr).decode()
            assert "at Deep.crash (" in text and "util.rk:2" in text and "$file" not in text, text
    assert "$file" not in run(rook, "disasm", root / "main.rk").stdout.decode()
    profile = run(rook, "run", root / "main.rk", "--profile", code=1)
    assert b"$file" not in profile.stderr


def language_server(root):
    write(root, {
        "a.rk": ITEM + "enum Side { Left }\nfn count(i: Item) -> Int { return i.n }",
        "b.rk": ITEM + "fn other() -> Item { return Item(1) }",
        "facade.rk": "public import a",
        "hidden.rk": "import b\nfn visible() -> Int { return other().n }",
    })
    uri = (root / "main.rk").as_uri()
    texts = ["import facade as f\nimport hidden\nfn main() { print(str(f.count(f.Item(2))) + \" \" + str(visible())) }",
             "import a as a\nimport b as b\nfn main() { print(a.count(b.other())) }",
             "import hidden\nfn main() { other() }"]
    doc = {"uri": uri, "version": 1, "languageId": "rook"}
    at = {"textDocument": doc, "position": {"line": 2, "character": texts[0].split("\n")[2].index("count") + 1}}
    messages = [{"id": 1, "method": "initialize", "params": {}},
                {"method": "textDocument/didOpen", "params": {"textDocument": {**doc, "text": texts[0]}}},
                {"id": 2, "method": "textDocument/completion", "params": at},
                {"id": 3, "method": "textDocument/hover", "params": at},
                {"id": 4, "method": "textDocument/definition", "params": at}]
    inner = {**at, "position": {**at["position"], "character": texts[0].split("\n")[2].index("visible") + 2}}
    messages += [{"id": 6, "method": "textDocument/completion", "params": inner}]
    messages += [{"method": "textDocument/didChange", "params": {"textDocument": doc, "contentChanges": [{"text": t}]}}
                 for t in texts[1:]]
    messages += [{"id": 5, "method": "shutdown"}, {"method": "exit"}]
    payload = b""
    for message in messages:
        body = json.dumps({"jsonrpc": "2.0", **message}).encode()
        payload += f"Content-Length: {len(body)}\r\n\r\n".encode() + body
    stream, results = run(rook, "lsp", stdin=payload).stdout, []
    assert b"$file" not in stream
    while stream:
        header, stream = stream.split(b"\r\n\r\n", 1)
        size = int(header.split(b":")[1])
        results.append(json.loads(stream[:size]))
        stream = stream[size:]
    assert results[1]["params"]["diagnostics"] == [], results[1]
    labels = {item["label"] for item in results[2]["result"]}
    assert {"f.count", "f.Item", "f.Side.Left"} <= labels, labels
    bare = {item["label"] for item in results[5]["result"]}
    assert {"f.count", "f.Item", "f.Side.Left", "visible"} <= bare, bare
    assert not {"other", "Item", "count"} & (labels | bare), labels
    assert results[3]["result"]["contents"]["value"] == "fn count(i: Item) -> Int"
    assert results[4]["result"]["uri"] == (root / "a.rk").as_uri()
    assert results[6]["params"]["diagnostics"][0]["message"] == "expected Item (a.rk), got Item (b.rk)"
    assert "It is declared in b.rk" in results[7]["params"]["diagnostics"][0]["message"], results[7]


def source_extensions(root):
    write(root, {
        "main.rook": "import helper\nfn main() { print(answer()) }",
        "helper.rook": "fn answer() -> Int { return 1 }",
    })
    assert run(rook, "run", root).stdout == b"1\n"
    write(root, {"helper.rk": "fn answer() -> Int { return 2 }"})
    assert run(rook, "run", root).stdout == b"2\n"
    write(root, {"main.rk": "fn main() { print(3) }"})
    assert run(rook, "run", root).stdout == b"3\n"
    assert run(rook, "run", root / "main.rook").stdout == b"2\n"
    write(root, {"rook.json": {"name": "legacy", "entry": "main.rook", "dependencies": {}}})
    assert run(rook, "run", root).stdout == b"2\n"
    write(root, {"other.rook": "fn other( ) { }\n"})
    run(rook, "fmt", root)
    assert (root / "other.rook").read_text() == "fn other() {}\n"
    reject(root, {"one.rook": ITEM, "two.rk": ITEM,
                  "bad.rk": "import one\nimport two\nfn main() { let x = Item(1) }"},
           "'Item' is ambiguous: one.rook and two.rk declare it", entry="bad.rk")


def formatting(root):
    write(root, {"f.rk": "public   import a   as b\nfn x( ) {}\n"})
    run(rook, "fmt", root / "f.rk")
    assert (root / "f.rk").read_text() == "public import a as b\nfn x() {}\n"


TESTS = [source_extensions, same_type_name, ambiguous_names, own_declaration_first, transitive_names, variants, public_import,
         namespaced_facade, public_import_conflicts, cyclic_public_import, shadowed_sdk, self_named_module,
         packages, stable_identity, moved_sdk, linked_files, readable_output, language_server, formatting]
with tempfile.TemporaryDirectory(prefix="rook-modules-") as tmp, ThreadPoolExecutor(4) as pool:
    def attempt(test):
        root = Path(tmp).resolve() / test.__name__
        root.mkdir()
        try:
            test(root)
        except Exception as e:
            return f"{test.__name__}: {type(e).__name__}: {e}"

    failures = [r for r in pool.map(attempt, TESTS) if r]
if failures:
    sys.exit("\n\n".join(failures))
print(f"{len(TESTS)} module tests passed")
