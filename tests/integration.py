"""Black-box tests of the installed-style command lines and language server."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading

suite, rook, vm, cc, vm_include = sys.argv[1:]
repo = Path(__file__).resolve().parents[1]


def run(*args, code=0, stdin=None):
    p = subprocess.run(list(map(str, args)), capture_output=True, input=stdin,
                       encoding="utf-8", timeout=120)
    if p.returncode != code:
        raise AssertionError(f"{args} returned {p.returncode}, expected {code}\n{p.stdout}\n{p.stderr}")
    return p


def source(text):
    path = Path("test.rk")
    path.write_text(text, encoding="utf-8")
    return path


def language():
    path = repo / "tests/features.rk"
    expected = 'rook "castle" \\ λ\nok 16 2.5\n'
    assert run(rook, "run", path).stdout == expected
    run(rook, "build", path, "-o", "first.rbc")
    run(rook, "build", path, "-o", "second.rbc")
    assert Path("first.rbc").read_bytes() == Path("second.rbc").read_bytes()
    assert run(vm, "first.rbc").stdout == expected
    assert run(rook, "run", "second.rbc").stdout == expected
    run(rook, "build", "second.rbc", "--native", "-o", "from bytecode")
    assert run("./from bytecode").stdout == expected
    run(rook, "emit-c", path, "-o", "test.c")
    assert "goto L" in Path("test.c").read_text()
    assert "Virtual" in run(rook, "disasm", "first.rbc").stdout
    run(rook, "run", source("fn main() -> Int { return 37 }"), code=37)
    run(rook, "build", "test.rk", "--native", "-o", "exit")
    run("./exit", code=37)


def errors():
    for text, msg in [
        ("fn main() { print(1 }", "expected ')'"),
        ("fn main() { let match = 3 }", "expected identifier, got 'match'"),
        ("fn main() { var yield = 3 }", "expected identifier, got 'yield'"),
        ("fn comptime() {}", "expected identifier, got 'comptime'"),
        ('fn main() { print("bad) }', "unterminated string"),
        ("fn main() { /*", "unterminated block comment"),
        ("fn main() { print(0x) }", "hexadecimal"),
        ("fn main() { let v = 1; v = 2 }", "immutable"),
        ("fn main() { let x: Int = 3.5 }", "expected Int"),
        ("fn main() { let v: [Int] = [1, true] }", "expected Int"),
        ("fn main() { let v = [] }", "empty array"),
        ("fn main() { let v = print(1) }", "got Void"),
        ("fn main() { print(missing) }", "unknown variable"),
        ("fn main() { x() }", "unknown function"),
        ("fn main() { break }", "outside loop"),
        ("fn main() { if 1 {} }", "expected Bool"),
        ("fn main() -> Int { if true { return 1 } }", "not all paths"),
        ("fn main() { return 1 }", "Void function"),
        ("fn main(a: Int) {}", "main must"),
        ("fn main() {} fn main() {}", "duplicate global"),
        ("class A extends B {} class B extends A {}", "cyclic inheritance"),
        ("class A { fn f() {} } class B extends A { fn f() {} }", "override"),
        ("class A { fn f() {} } class B extends A { override fn f(x: Int) {} }", "signature mismatch"),
        ("import nope\nfn main() {}", "not found"),
        ("fn main() { print(" + "(" * 200 + "1" + ")" * 200 + ") }", "nesting too deep"),
    ]:
        p = run(rook, "check", source(text), code=1)
        assert msg in p.stderr and "test.rk:" in p.stderr, p.stderr
    for text, msg in [
        ("let a = [1]; print(a[-1])", "out of bounds"),
        ("let a = [0, 1]; a[2] = 3", "index 2 out of bounds for length 2"),
        ("let a: [Int] = []; for i in 0..4 { a.push(i) } print(a[4])",
         "index 4 out of bounds for length 4"),
        ("let a = [1, 2]; var j = 0; for i in 0..3 { print(a[j]); j += 1 }",
         "index 2 out of bounds for length 2"),
        ("let a = [0, 1]; var n = 0; if a[0] == 0 { n = -1 } a[n] = 0",
         "index -1 out of bounds for length 2"),
        ("let a = [0, 1]; var n = 9223372036854775807; n += 1; print(a[n])",
         "index -9223372036854775808 out of bounds for length 2"),
        ("let a: [Int] = []; let n = int(3.0); for i in 0..n { a.push(i) } a[n] = 2",
         "index 3 out of bounds for length 3"),
        ("let a: [Int] = []; a.pop()", "empty array"),
        ('assert(false, "bad")', "assertion failed"),
        ("print(3 / 0)", "division by zero"),
        ("print(2.0 / -0.0)", "division by zero"),
        ("print(float32(1) / float32(-0.0))", "division by zero"),
        ("print(int(float32(1e39)))", "outside Int range"),
        ("print(3 % 0)", "remainder by zero"),
        ("print(int(sqrt(-1)))", "outside Int range"),
        ("main()", "stack overflow"),
        ("while true {}", "instruction limit"),
    ]:
        path = source("fn main() { " + text + " }")
        p = run(rook, "run", path, "--limit", "50000", code=1)
        assert msg in p.stderr and "at main" in p.stderr, p.stderr
        if msg != "instruction limit":
            assert run(rook, "run", path, code=1).stderr == p.stderr
        run(rook, "build", path, "--native", "-o", "bad")
        p = run("./bad", "--limit", "50000", code=1)
        assert msg in p.stderr and "at main" in p.stderr, p.stderr
        if msg != "instruction limit":
            fast = run("./bad", code=1)
            assert fast.stderr == p.stderr, (fast.stderr, p.stderr)
    path = source("""
fn leaf(n: Int) -> Int { return n + 1 }
fn visit(n: Int, extra: Bool) -> Int {
    if n == 0 {
        if extra { return leaf(n) }
        return n
    }
    return visit(n - 1, extra)
}
fn main() {
    print(visit(4093, true))
    print(visit(4094, false))
    print(visit(4094, true))
}
""")
    run(rook, "build", path, "--native", "-o", "deep")
    reference = run(rook, "run", path, code=1)
    assert reference.stdout == "1\n0\n" and "stack overflow" in reference.stderr
    for flags in [(), ("--limit", "1000000")]:
        result = run("./deep", *flags, code=1)
        assert result.stdout == reference.stdout and result.stderr == reference.stderr
    # Managed values in every frame use far more of the machine stack.
    path = source("""
import thread
fn heavy(n: Int, label: String, scale: Float) -> Float {
    if n == 0 { return scale }
    let next = [heavy(n - 1, label + "", scale + 1.0), scale]
    let words = [label, str(n)]
    return next[0] + float(words.length - 2) + next[1] * 0.0
}
fn main() {
    print(heavy(4000, "x", 0.0))
    match thread.mapBlocking([4000], fn(n: Int) -> Float { return heavy(n, "x", 0.0) }) {
        Ok(depths) => print(depths[0])
        Err(message) => print(message)
    }
    heavy(1000000, "x", 0.0)
}
""")
    run(rook, "build", path, "--native", "-o", "heavy")
    for command in ((rook, "run", path), ("./heavy",), ("./heavy", "--limit", "10000000")):
        result = run(*command, code=1)
        assert result.stdout == "4000\n4000\n", result
        assert "stack overflow" in result.stderr and "more calls" in result.stderr, result.stderr
        assert result.stderr.count("\n") < 40, result.stderr
    if sys.platform == "linux":
        small = run("sh", "-c", "ulimit -s 512 && exec ./heavy", code=1)
        assert "stack overflow" in small.stderr, small.stderr
    Path("bad.rbc").write_bytes(b"other")
    assert "header" in run(vm, "bad.rbc", code=1).stderr


def cli():
    version = run(rook, "--version").stdout.split()
    assert version[0] == "Rook" and version[2:5] == ["/", "CastleVM", "RBC"]
    vm_version = run(vm, "--version").stdout.split()
    assert vm_version[0] == "CastleVM" and vm_version[2:] == ["/", "RBC", version[5]]
    assert "Usage: castlevm" in run(vm, "--help").stderr
    run(vm, code=1)
    assert "window" in run(rook, "api").stdout
    run(rook, "new", "demo")
    run(rook, "new", "demo", code=1)
    path = source('import core\nimport env\n'
                  'fn main() { print(core.valueOr(env.get("ROOK_WATCH"), "off")) }')
    os.environ.pop("ROOK_WATCH", None)
    assert run(rook, "run", path).stdout == "off\n"
    assert run(rook, "run", path, "--watch").stdout == "1\n"
    assert "/out/" in Path("demo/.gitignore").read_text()
    assert "1 passed, 0 failed" in run(rook, "test", "demo").stdout
    assert run(rook, "run", "demo").stdout == "Hello, Rook!\n"
    run(rook, "build", "demo")
    assert run(vm, "demo/out/demo.rbc").stdout == "Hello, Rook!\n"
    manifest = json.loads(Path("demo/rook.json").read_text())
    manifest["platforms"] = {"fake": {"id": "org.example.demo"}}
    Path("demo/rook.json").write_text(json.dumps(manifest))
    os.environ["ROOK_PLATFORM_TOOLS"] = str(Path("tools").resolve())
    assert "no 'fake' platform" in run(rook, "build", "demo", "--target", "fake", code=1).stderr
    keys = source("""const JUMP = "SpaceBar"
fn use(name: String) -> Bool { return down(name) }
fn main() {
    use("anything")
    print(down("w") || down("KEY.W") || down("é") || down("mouse.left") || down("Left Shift"))
    print(down("spcae") || pressed(JUMP) || released("gamepad.a") || down("arrowup") || down("ww"))
}
""")
    warned = run(rook, "check", keys).stderr
    assert warned.count("warning: there is no key named") == 5 and "error" not in warned, warned
    assert ":6:16: warning: there is no key named \"spcae\". Did you mean \"space\"?" in warned, warned
    for name in ("SpaceBar", "gamepad.a", "arrowup", "ww"):
        assert f'"{name}"' in warned, warned
    ignored = source("""import core
import fs as files
async fn save() -> core.Result<Int, String> { return Ok(7) }
fn sync() { save() }
class Writer { fn write() -> core.Result<Int, String> { return Err("full") } }
async fn main() {
    save()
    await save()
    files.readText("missing")
    match true { true => Writer().write(), false => await save() }
    let task = save()
    match await task { Ok(n) => print(n), Err(e) => print(e) }
}
""")
    warned = run(rook, "check", ignored).stderr
    assert warned.count("warning: unused Task") == 2, warned
    assert warned.count("warning: unused core.Result") == 4, warned
    assert ":4:13: warning: unused Task. Use await inside an async function" in warned, warned
    assert ":7:5: warning: unused Task. Use await to get the task result" in warned, warned
    for place in ("8:5", "9:11", "10:35", "10:53"):
        assert f":{place}: warning: unused core.Result" in warned, warned
    assert "match" in warned and "'?'" in warned and "'_ ='" in warned
    result = run(rook, "run", ignored)
    assert result.stdout == "7\n" and result.stderr.count("warning: unused Task") == 2, result
    assert "unused core.Result" not in result.stderr, result
    assert run(rook, "build", ignored, "-o", "ignored.rbc").stderr == warned
    assert not run(rook, "run", "ignored.rbc").stderr
    assert not run(rook, "check", repo / "tests/cases/discard.rk").stderr
    assert not run(rook, "check", repo / "tests/cases/propagate.rk").stderr
    assert "requires build, run or test" in run(rook, "check", "demo", "--target", "fake", code=1).stderr
    assert "requires --target" in run(rook, "build", "demo", "--release", code=1).stderr
    if os.name != "nt":
        Path("tools").mkdir()
        tool = Path("tools/rook-platform-fake")
        tool.write_text("""#!/usr/bin/env python3
import json, pathlib, sys
if sys.argv[1] == "doctor":
    print("tools ready")
    sys.exit(3)
stage = pathlib.Path(sys.argv[2])
project = json.loads((stage / "project.json").read_text())
assert (stage / "game.rbc").stat().st_size > 0
assert stage.stat().st_mode & 0o777 == 0o700
pathlib.Path("shipped.rbc").write_bytes((stage / "game.rbc").read_bytes())
assert project["offline"] == ("--abi" in sys.argv)
print(json.dumps([sys.argv[1], sys.argv[3:], project["name"], project["release"], project["config"]]))
""")
        tool.chmod(0o755)
        main = Path("demo/src/main.rk").read_text()
        Path("demo/src/main.rk").write_text(
            main + 'class Quiet { fn say() { print("nobody hears this") } }\nfn silent() { Quiet().say() }\n')
        plain = run(rook, "run", "demo").stdout
        built = run(rook, "build", "demo", "--target", "fake", "--release", "--offline",
                    "--", "--abi", "x")
        assert run(rook, "run", "shipped.rbc").stdout == plain != ""
        shipped = Path("shipped.rbc").read_bytes()
        assert b"src/main.rk" in shipped and str(Path.cwd()).encode() not in shipped
        assert b"nobody hears this" not in shipped
        Path("demo/src/main.rk").write_text(main)
        assert json.loads(built.stdout) == ["build", ["--abi", "x"], "demo", True,
                                            {"id": "org.example.demo"}]
        assert json.loads(run(rook, "run", "demo", "--target", "fake").stdout)[:2] == ["run", []]
        assert run(rook, "doctor", "fake", code=3).stdout == "tools ready\n"
        assert "tools ready" in run(rook, "doctor", code=1).stdout
        Path("demo/assets").mkdir()
        for name in ("used.txt", "spare.txt", "passed.txt"):
            Path("demo/assets", name).write_text(name)
        manifest["assets"] = {"ogg": True}
        Path("demo/rook.json").write_text(json.dumps(manifest))
        main = Path("demo/src/main.rk").read_text()
        Path("demo/src/main.rk").write_text(
            'const NAME = "used.txt"\n@asset() fn use(name: String) {}\nfn other() { use(NAME); pass("passed.txt") }\n'
            'fn pass(name: String) { use(name) }\n' + main)
        run(rook, "bundle", "demo", "-o", "plain")
        assert Path("plain/assets/spare.txt").read_text() == "spare.txt"
        assert "--patch requires" in run(rook, "bundle", "demo", "-o", "p0", "--patch", tool, code=1).stderr
        packer = Path("tools/rook-pack")
        packer.write_text("""#!/usr/bin/env python3
import json, pathlib, sys
project = json.loads((pathlib.Path(sys.argv[1]) / "project.json").read_text())
output = pathlib.Path(project["output"])
assert (output / "demo").stat().st_size and pathlib.Path(project["assets"]).name == "assets"
(output / "game.pak").write_text(json.dumps([project["packing"], project["unused"], project["patch"]]))
sys.exit(pathlib.Path("fail").exists())
""")
        packer.chmod(0o755)
        run(rook, "bundle", "demo", "-o", "packed")
        assert json.loads(Path("packed/game.pak").read_text()) == [{"ogg": True}, ["spare.txt"], ""]
        assert not Path("packed/assets").exists()
        run(rook, "bundle", "demo", "-o", "patched", "--patch", "packed/game.pak")
        assert json.loads(Path("patched/game.pak").read_text())[2] == str(Path("packed/game.pak").resolve())
        assert "cannot read none" in run(rook, "bundle", "demo", "-o", "p1", "--patch", "none", code=1).stderr
        assert "exclude" in run(rook, "bundle", "demo", "-o", "p2", "--loose", "--patch", tool, code=1).stderr
        run(rook, "bundle", "demo", "-o", "loose", "--loose")
        assert Path("loose/assets/used.txt").exists() and not Path("loose/game.pak").exists()
        if os.name != "nt":
            run(rook, "bundle", "demo", "-o", "player", "--bytecode")
            assert json.loads(Path("player/game.pak").read_text())[1] == ["spare.txt"]
            native = run("packed/demo").stdout
            assert native and run("player/demo").stdout == native
            assert str(Path.cwd()).encode() not in Path("player/game.rbc").read_bytes()
            assert "-O3 requires" in run(rook, "bundle", "demo", "-o", "p4", "--bytecode", "-O3", code=1).stderr
        Path("fail").touch()
        assert "packing the assets failed" in run(rook, "bundle", "demo", "-o", "p3", code=1).stderr
        packer.unlink()
        Path("demo/src/main.rk").write_text(main)
        run(rook, "build", "demo", "--target", "fake", "--watch", code=1)
        tool.write_text("""#!/usr/bin/env python3
import json, pathlib, sys
stage = pathlib.Path(sys.argv[2])
tests = json.loads((stage / "project.json").read_text())["tests"]
print(json.dumps([sys.argv[1], sys.argv[3:], [t["name"] for t in tests]]))
assert all(isinstance(t["function"], int) for t in tests)
sys.exit(4)
""")
        main = Path("demo/src/main.rk")
        original = main.read_text()
        main.write_text('fn main() {}\ntest "one" {}\ntest "two" {}\n')
        tested = run(rook, "test", "demo", "--target", "fake", "--filter", "o", "--", "--x", code=4)
        assert json.loads(tested.stdout) == ["run", ["--x"],
                                             ["src/main.rk:2 one", "src/main.rk:3 two"]]
        assert "no matching tests" in run(
            rook, "test", "demo", "--target", "fake", "--filter", "zero", code=1).stderr
        main.write_text(original)
        # A device gets every compatible version of the sources.
        tool.write_text("""#!/usr/bin/env python3
import json, os, pathlib, sys, time
stage = pathlib.Path(sys.argv[2])
assert json.loads((stage / "project.json").read_text())["watch"]
main = pathlib.Path("demo/src/main.rk")
update = stage / "update.rbc"
def change(text, arrives):
    main.write_text(text)
    end = time.monotonic() + (20 if arrives else 1)
    while time.monotonic() < end and not update.exists(): time.sleep(0.02)
    assert update.exists() == arrives, text
    if arrives: update.rename("demo/update.rbc")
source = "enum Kind { A, B }\\nfn main() { print(1) }"
change(source, True)
change(source.replace("1", "2"), True)
change("fn main() {", False)
change(source.replace("A, B", "B, A"), False)
change(source.replace("1", "3"), True)
""")
        watched = run(rook, "run", "demo", "--target", "fake", "--watch").stderr
        assert "variants changed" in watched and watched.count("keeping current code") == 2, watched
        assert run(vm, "demo/update.rbc").stdout == "3\n"
    del os.environ["ROOK_PLATFORM_TOOLS"]
    failed = run(rook, "new", "needs_engine", "--game", code=1)
    assert "Castrel Engine SDK" in failed.stderr and not Path("needs_engine").exists()
    run(rook, "new", "sample")
    missing = source('fn main() { window(8,8,"test",1) }')
    assert "no game platform linked" in run(rook, "run", missing, code=1).stderr
    path = source("fn main() {\n let answer = 42\n print(answer)\n}\n")
    p = run(rook, "debug", path, stdin="b 3\nc\nlocals\nbt\nc\n")
    assert "answer = 42" in p.stderr and "at main" in p.stderr
    debugger()
    assert "Castle profile" in run(rook, "run", path, "--profile").stderr
    assert run(rook, "run", path, "--renderer", "auto", "--render-stats").stdout == "42\n"
    assert "missing value" in run(rook, "run", path, "--renderer", code=1).stderr
    run(rook, "run", path, "--frames", "-1", code=1)
    run(rook, "run", path, "--bogus", code=1)
    run(rook, "build", path, "-o", path, code=1)
    assert "answer" in path.read_text()
    run(rook, "new", "assets")
    Path("assets/assets").mkdir()
    conflict = run(rook, "bundle", "assets", "-o", "conflict", code=1)
    assert "name conflicts" in conflict.stderr and not Path("conflict").exists()
    run(rook, "build", "sample")
    Path("sample/out/assets").mkdir()
    Path("sample/out/assets/marker").write_text("local")
    run(rook, "bundle", "sample/out/sample.rbc", "-o", "sample-bin")
    assert Path("sample-bin/assets/marker").read_text() == "local"


def debugger():
    """An editor stops a program, looks around and changes breakpoints while it runs."""
    folder = Path("debugged/src")
    folder.mkdir(parents=True)
    Path("debugged/rook.json").write_text('{"name": "debugged", "entry": "src/main.rk"}')
    (folder / "hero.rk").write_text("""namespace hero
import collections
enum Mood { Calm, Angry(level: Int) }
class Hero {
    var name: String
    var mood: Mood = Mood.Angry(2)
    var bag: collections.Map<String, Int> = collections.Map<String, Int>()
    fn hurt(by: Int) -> Int {
        let left = 10 - by
        return left
    }
}
""")
    main = folder / "main.rk"
    main.write_text("""import hero
fn main() {
    let ada = hero.Hero("Ada")
    ada.bag.set("key", 3)
    var total = 0
    let add = fn(n: Int) { total += n }
    for i in 0..3 {
        add(ada.hurt(i))
    }
    while total > 0 {
        total += 1
        if total % 2 == 9 { return }
    }
}
""")
    p = subprocess.Popen([rook, "debug", "--json", "debugged"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True, encoding="utf-8")
    timer = threading.Timer(60, p.kill)
    timer.start()

    def answer():
        for line in p.stderr:
            if line.startswith("\x1e"):
                return json.loads(line[1:])
        raise AssertionError("the debugger ended")

    def say(command):
        p.stdin.write(command + "\n")
        p.stdin.flush()

    def ask(command):
        say(command)
        return answer()

    def go(command):
        assert ask(command)["event"] == "running"
        return stop()

    def stop():
        event = answer()
        assert event["event"] == "paused", event
        return event["reason"], [(f["name"], Path(f["file"]).name, f["line"]) for f in event["stack"]]

    def variables(frame):
        return {item["name"]: item for item in ask(f"vars {frame}")["items"]}

    try:
        assert stop() == ("start", [("main", "main.rk", 3)])
        say("only debugged/src")
        assert ask("lines 8,1,99 debugged/src/hero.rk")["lines"] == [9, 0, 0]
        assert go("c") == ("breakpoint", [("hero::Hero.hurt", "hero.rk", 9), ("main", "main.rk", 8)])
        assert variables(0)["by"]["value"] == "0"
        ada = variables(1)["ada"]
        assert ada["type"] == "Hero" and ada["value"] == 'Hero(name: "Ada", mood: Angry(2), bag: Map("key": 3))', ada
        assert [item["name"] for item in ask(f"open {ada['id']}")["items"]] == ["name", "mood", "bag"]
        assert ask("lines - debugged/src/hero.rk")["lines"] == []
        assert go("n")[1][0][2] == 10
        assert go("o") == ("step", [("main", "main.rk", 8)])
        assert go("s") == ("step", [("fn", "main.rk", 6), ("main", "main.rk", 8)])
        assert variables(0)["total"] == {"name": "total", "type": "Int", "value": "0", "id": 0}
        assert go("n") == ("step", [("main", "main.rk", 7)])
        assert ask("c")["event"] == "running"
        say("pause")
        assert stop()[0] == "pause"
        assert ask("c")["event"] == "running"
        assert ask("lines 11 debugged/src/main.rk")["lines"] == [11]
        assert stop() == ("breakpoint", [("main", "main.rk", 11)])
        p.stdin.close()
        assert p.wait() == 1
    finally:
        timer.cancel()
        p.kill()
    main.write_text("fn main() {\n let few = [1, 2]\n print(few[5])\n}\n")
    failed = run(rook, "debug", "debugged", stdin="b main.rk:3\nc\nc\nlocals\nc\n", code=1)
    assert "breakpoint at 3" in failed.stderr and "error: index 5" in failed.stderr, failed.stderr
    assert "few = 2 [1, 2]" in failed.stderr or "few = [1, 2]" in failed.stderr, failed.stderr


def runner():
    run(rook, "new", "app")
    path = Path("app/src/main.rk")
    path.write_text("""import rules
fn main() { assert(false, "entry must not run") }
test "green" { assert(1 + 1 == 2, "sum") }
test "red" { assert(false, "intentional") }
test "green after failure" { assert(heapSize() == 0, "fresh VM") }
""")
    Path("app/src/rules.rk").write_text("""namespace rules
private fn price() -> Int { return 21 }
test "imported" { assert(price() * 2 == 42, "private") }
""")
    result = run(rook, "test", "app", code=1)
    assert "3 passed, 1 failed" in result.stdout and "green after failure" in result.stdout
    assert "FAIL src/main.rk:4 red" in result.stderr and "intentional" in result.stderr
    assert "2 passed, 0 failed" in run(rook, "test", "app", "--filter", "green").stdout
    assert "no matching tests" in run(rook, "test", "app", "--filter", "absent", code=1).stderr
    assert "1 passed" in run(rook, "test", "app/src/rules.rk").stdout
    run(rook, "build", "app")
    assert "$test" not in run(rook, "disasm", "app/out/app.rbc").stdout
    assert "requires Rook source" in run(rook, "test", "app/out/app.rbc", code=1).stderr
    path.write_text('test "same" {} test "same" {}')
    assert "duplicate test" in run(rook, "test", "app", code=1).stderr
    path.write_text('fn main() {} test "ignored on build" { let n = comptime(1 / 0) }')
    run(rook, "build", "app")
    assert "division by zero" in run(rook, "check", "app", code=1).stderr
    path.write_text('test "budget" { while true {} }')
    assert "instruction limit" in run(rook, "test", "app", "--limit", 50, code=1).stderr


def packages():
    run(rook, "new", "hello", "--lib")
    assert "1 passed, 0 failed" in run(rook, "test", "hello").stdout
    run(rook, "new", "wrapper", "--lib")
    run(rook, "new", "app")
    os.chdir("wrapper")
    run(rook, "add", "../hello")
    Path("src/lib.rk").write_text('import hello\nasync fn save() {}\n'
                                   'fn wrap() -> String { save(); return "[" + greeting() + "]" }')
    assert "warning: unused Task" in run(rook, "check").stderr
    os.chdir("../app")
    run(rook, "add", "../wrapper")
    run(rook, "add", "../wrapper", code=1)
    assert "wrapper ../wrapper" in run(rook, "list").stdout
    Path("src/main.rk").write_text("import wrapper\nfn main() { print(wrap()) }")
    wrapped = run(rook, "run")
    assert wrapped.stdout == "[Hello from hello!]\n" and not wrapped.stderr, wrapped
    os.chdir("../hello")
    assert "cyclic" in run(rook, "add", "../app", code=1).stderr
    os.chdir("../app")
    run(rook, "remove", "wrapper")
    assert "not found" in run(rook, "run", code=1).stderr


def folders():
    # Create the projects first, so that a command that cannot open the folder fails on its own.
    run(rook, "new", "hello", "--lib")
    run(rook, "new", "app")
    base = Path("José 日本").resolve()
    base.mkdir()
    for name in ("hello", "app"):
        Path(name).rename(base / name)
    app = base / "app"
    (app / "src/rules.rk").write_text("namespace rules\nfn price() -> Int { return 42 }\n")
    main = app / "src/main.rk"
    main.write_text('import rules\nfn main() { print(rules.price()) }\ntest "price" { assert(rules.price() == 42, "") }\n')
    failures = []

    def expect(output, *args):
        try:
            p = run(*args)
            assert output in p.stdout, (args, p.stdout)
        except (AssertionError, OSError) as error:
            failures.append(str(error))

    os.chdir(app)
    expect("42\n", rook, "run", ".")
    expect("42\n", rook, "run", app)
    expect("42\n", rook, "run", main)
    expect("1 passed", rook, "test", ".")
    expect("app.rbc", rook, "build", ".")
    expect("42\n", rook, "run", app / "out/app.rbc")
    expect("", rook, "add", "../hello")
    main.write_text("import hello\nfn main() { print(greeting()) }")
    expect("Hello from hello!", rook, "run", ".")
    os.chdir(base.parent)
    if failures:
        raise AssertionError("\n".join(failures))


def formatter():
    given = (repo / "tests/format/layout.txt").read_bytes().replace(b"\r\n", b"\n")
    expected = (repo / "tests/format/layout.expected.txt").read_bytes().replace(b"\r\n", b"\n")
    path = Path("layout.rk")
    path.write_bytes(given)
    assert run(rook, "fmt", "--check", path, code=1).stdout == "layout.rk\n"
    assert path.read_bytes() == given
    run(rook, "fmt", path)
    assert path.read_bytes() == expected, path.read_text(encoding="utf-8")
    assert run(rook, "fmt", "--check", path).stdout == ""
    path.write_bytes(given.replace(b"\n", b"\r\n"))
    run(rook, "fmt", path)
    assert path.read_bytes() == expected.replace(b"\n", b"\r\n")

    path.write_bytes(b"/*\n*/ /*\n*/\n")
    run(rook, "fmt", path)
    run(rook, "fmt", "--check", path)
    path.write_bytes(given)
    jobs = [subprocess.Popen([rook, "fmt", path], stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL) for _ in range(8)]
    for job in jobs:
        job.wait(timeout=60)
    assert path.read_bytes() == expected
    assert not list(Path.cwd().glob("*.tmp"))

    # Real programs keep their meaning, and lost indentation comes back.
    sources = [*(repo / "lib").glob("*.rk"), *(repo / "tests/cases").glob("*.rk"),
               *(repo / "examples").rglob("*.rk")]
    for i, sample in enumerate(sources):
        for tree in ("one", "two"):
            Path(tree).mkdir(exist_ok=True)
        text = sample.read_text(encoding="utf-8")
        Path(f"one/{i}.rk").write_bytes(text.encode("utf-8"))
        flat = text if "/*" in text else re.sub(r"(?m)^[ \t]+", "", text)
        Path(f"two/{i}.rk").write_bytes(flat.encode("utf-8"))
    run(rook, "fmt", "one", "two")
    assert run(rook, "fmt", "--check", "one", "two").stdout == ""
    for i, sample in enumerate(sources):
        assert Path(f"one/{i}.rk").read_bytes() == Path(f"two/{i}.rk").read_bytes(), sample

    Path("out").mkdir()
    Path("out/skip.rk").write_text("fn  a(){}")
    Path("bad.rk").write_text("fn main( {")
    Path("good.rk").write_text("fn  main( ){}")
    p = run(rook, "fmt", code=1)
    assert "bad.rk:1:" in p.stderr and p.stdout == "./good.rk\n", p
    assert Path("bad.rk").read_text() == "fn main( {"
    assert Path("good.rk").read_text() == "fn main() {}\n"
    assert Path("out/skip.rk").read_text() == "fn  a(){}"
    assert "not a Rook source" in run(rook, "fmt", "missing", code=1).stderr


def docs():
    root = Path("shapes")
    (root / "src").mkdir(parents=True)
    (root / "rook.json").write_text(json.dumps(
        {"name": "shapes", "version": "1.2.0", "type": "library", "entry": "src/lib.rk"}))
    (root / "src/lib.rk").write_text("""//! Shapes <here>. See [it](#Point).
import detail

/// A point with `x`.
///
/// - one
/// - two
///
/// ```
/// let p = Point(1) < 2
/// ```
struct Point {
    /// Across.
    var x: Int = 0
    private var secret = 1
    operator +(o: Point) -> Point { return Point(this.x + o.x) }
    private fn hidden() {}
}
/// Not attached.

const LIMIT: Int = 4 * 2 // trailing
enum Kind { Dot, Box(at: Point, w: Int) }
fn move(p: Point,
        by: Widget<Int>,
) -> Point { return p }
macro fn twice(x) => x + x
private fn nope() {}
fn save<T: __rook_json_encode>(value: T) {}
fn main() {}
""")
    (root / "src/detail.rk").write_text("""class Widget<T> {
    var v: T
    constructor(v: T) { this.v = v }
}
""")
    assert run(rook, "doc", root).stdout.strip().endswith("index.html")
    index = (root / "out/doc/index.html").read_text(encoding="utf-8")
    assert "shapes 1.2.0" in index and '<a href="modules/lib.html#Point">it</a>' in index
    page = (root / "out/doc/modules/lib.html").read_text(encoding="utf-8")
    link = '<a href="lib.html#Point">Point</a>'
    for text in ['Shapes &lt;here&gt;. See <a href="#Point">it</a>.', "<p>A point with <code>x</code>.</p>",
                 "<ul><li>one</li>\n<li>two</li></ul>", "let p = Point(1) &lt; 2", "Across.", "fn save&lt;T&gt;(value: T)",
                 "<code>var x: Int = 0</code>", "<code>const LIMIT: Int = 4 * 2</code>",
                 f"<code>operator +(o: {link}) -&gt; {link}</code>", 'id="Point.operator-+"',
                 f"<code>Box(at: {link}, w: Int)</code>", "<code>macro fn twice(x)</code>",
                 f'<code>fn move(p: {link}, by: <a href="detail.html#Widget">Widget</a>&lt;Int&gt;)'
                 f" -&gt; {link}</code>"]:
        assert text in page, (text, page)
    for text in ["secret", "hidden", "nope", "Not attached", ">main<", "trailing"]:
        assert text not in page, text
    modules = root / "out/doc/modules"
    (modules / "gone.html").write_bytes((modules / "lib.html").read_bytes())
    (modules / "mine.html").write_text("mine")
    run(rook, "doc", root)
    assert {p.name for p in modules.iterdir()} == {"lib.html", "detail.html", "mine.html"}
    if os.name == "posix":
        victim = Path("victim.txt")
        victim.write_text("keep")
        (root / "out/doc/index.html").unlink()
        (root / "out/doc/index.html").symlink_to(victim.resolve())
        assert "refusing to write through a link" in run(rook, "doc", root, code=1).stderr
        assert victim.read_text() == "keep"
    run(rook, "doc", root / "src/detail.rk", "-o", "site")
    assert "constructor(v: T)" in Path("site/modules/detail.html").read_text(encoding="utf-8")
    Path("lib.rk").write_text("fn outer\n<T>\n(x: T) -> T { return x }")
    Path("src").mkdir()
    Path("src/lib.rk").write_text("fn inner() {}")
    Path("a#b.rk").write_text("import src.lib as i\nimport lib as o\nstruct S { var x: Int }")
    run(rook, "doc", "a#b.rk", "-o", "names")
    assert "modules/a%23b.html#S" in Path("names/index.html").read_text(encoding="utf-8")
    pages = [p.read_text(encoding="utf-8") for p in Path("names/modules").glob("lib*.html")]
    assert any("fn outer&lt;T&gt;(x: T) -&gt; T" in p for p in pages), pages
    assert any("fn inner()" in p for p in pages)
    Path("empty.rk").write_text("fn main() {}")
    assert "no public declarations" in run(rook, "doc", "empty.rk", code=1).stderr


def assets():
    for folder in ("src", "assets/sub", "other"):
        Path(folder).mkdir(parents=True)
    for name in ("hero.png", "sub/a.ogg", "../other/late.png", "../other/hero.png"):
        Path("assets", name).write_text("")
    Path("rook.json").write_text('{"name": "game", "entry": "src/main.rk", "dependencies": {}}')
    library = """namespace %s
@asset("png", "jpg")
fn load(scale: Int, path: String = "none.png") -> Int { return path.length }
class Loader {
    @asset() fn any(path: String) -> Int { return path.length }
    @asset("ogg") private fn hidden(path: String) -> Int { return 1 }
}
fn own() -> Int { return %s }
"""
    Path("src/files.rk").write_text(library % ("files", 'load(1, "hero.png")'))

    def main(body):
        Path("src/main.rk").write_text(
            f'import files\nconst NAME = "hreo.png"\nfn main() {{\nlet l = files.Loader()\n{body}\n}}\n')

    good = """print(files.load(1, "hero.png") + l.any("sub/a.ogg") + l.any("sub/../hero.png"))
print(files.load(1, "${1}.png"))
let NAME = "local"
print(files.load(1, NAME))"""
    main(good)
    for command in ("check", "run"):
        result = run(rook, command, ".")
        assert not result.stderr, result.stderr
    cases = [
        ('files.load(2)', 'files.rk:3:36: error: asset "none.png" does not exist'),
        ('files.load(1, NAME)', '5:21: error: asset "hreo.png" does not exist. Did you mean "hero.png"?'),
        ('l.any("a.ogg")', 'Did you mean "sub/a.ogg"?'),
        ('l.any("nothing like it")', 'asset "nothing like it" does not exist\n'),
        ('l.any("Hero.png")', 'differs from "hero.png" in upper and lower case'),
        ('files.load(1, "sub/a.ogg")', "has the wrong type, expected .png, .jpg"),
        ('texture("x.ogg")', 'asset "x.ogg" does not exist'),
        ('sound("hero.png")', "has the wrong type, expected .wav, .ogg"),
        ('l.any("../rook.json")', "does not exist"),
    ]
    for code, message in cases:
        main(f"print({code})")
        for command in (("check", "."), ("build", "."), ("bundle", ".", "-o", "never")):
            assert message in run(rook, *command, code=1).stderr, (code, message)
        if code.startswith(("texture", "sound")):
            continue
        shown = run(rook, "run", ".").stderr
        assert message.replace("error:", "warning:") in shown, shown
    main("".join(f"print({code})\n" for code, _ in cases))
    assert run(rook, "check", ".", code=1).stderr.count(": error: ") == len(cases)
    main('print(files.load(1, "late.png"))')
    assert not run(rook, "run", ".", "--assets", "other").stderr
    main('}\ntest "one" { print(files.load(1, "late.png"))')
    assert "late.png" in run(rook, "test", ".", code=1).stderr
    main('print("ok")')
    Path("src/files.rk").write_text(library % ("files", 'load(1, "gone.png")'))
    assert "files.rk:8:" in run(rook, "check", ".", code=1).stderr

    Path("src/files.rk").write_text("""namespace files
const DEFAULT = "gone.png"
class Loader {
    @asset("png") fn read(path: String = DEFAULT) -> String { return path }
}
class Child extends Loader {
    override fn read(path: String) -> String { return path }
}
@asset("png") fn dynamic(path: String = "${1}.png") -> String { return path }
""")
    main('print(files.Child().read("hero.png")); print(files.dynamic())')
    run(rook, "check", ".")
    main('let DEFAULT = "hero.png"\nprint(files.Child().read())')
    assert 'asset "gone.png" does not exist' in run(rook, "check", ".", code=1).stderr
    main('}\ntest "missing" { print(files.Loader().read())')
    assert "gone.png" in run(rook, "test", ".", code=1).stderr

    # A function can examine the text of the file while compiling.
    Path("src/files.rk").write_text("""namespace files
import collections
import json
extern fn host() -> Int
struct Ref<T> implements json.Key { var id: String }
private fn check<T>(type: String, text: String) -> [String] {
    match json.decode<[T]>(text) {
        Ok(rows) => {
            let report: [String] = []
            for row in rows { report.push("id"); report.push(""); report.push(type); report.push(row.id) }
            for link in json.links<[T]>(rows) {
                report.push("link"); report.push(link.path); report.push(link.type); report.push(link.id)
            }
            return report
        }
        Err(problem) => { return ["error", problem, "", ""] }
    }
}
class Loader {
    @asset("json", check) fn load<T: __rook_json_row>(path: String = "table.json") -> Int { return path.length }
}
""")
    table = Path("assets/table.json")

    def content(rows, body="", initial="1", code=1):
        table.write_text(rows)
        Path("src/main.rk").write_text(f"""import files
import fs
import collections
struct Other {{ var id: String }}
struct Item {{
    var id: String
    var price: Int = {initial}
    var next: collections.Map<String, files.Ref<Item>> = collections.Map<String, files.Ref<Item>>()
    var other: files.Ref<Other> = files.Ref<Other>("anything")
}}
{body}
fn main() {{ print(files.Loader().load<Item>()) }}
""")
        errors = run(rook, "check", ".", code=code).stderr
        assert code == 0 or "table.json:" in errors, errors
        return errors

    content('[{"id":"a","next":{"x \\"]":"a"}}]', code=0)
    assert run(rook, "build", ".").returncode == 0
    errors = content('[\n  {"id": "sword"},\n  {"id": "b", "next": {"a": "sword", "x \\"]": "swrd"}}\n]')
    assert 'table.json:3:' in errors and 'no Item has the id "swrd". Did you mean "sword"?' in errors, errors
    assert "table.json:2:23: error: $[1].id: expected a JSON string" in content('[{"id":"a"},\n {"next":{}, "id":    4}]')
    assert "table.json:2:2: error: $[1].id: missing field" in content('[{"id":"a"},\n {"next":{}}]')
    assert "table.json:2:1: error: " in content('[{"id":"a"}\n{}]')
    for body in ("return files.host()", 'fs.readText("rook.json")\nreturn 1', "return int(random())"):
        body = f"fn start() -> Int {{ {body} }}"
        assert "not available while checking files" in content('[{"id":"a"}]', body, "start()"), body
    assert "instruction limit" in content('[{"id":"a"}]', "fn start() -> Int { while true {} return 1 }", "start()")
    assert "Item.$price" in content('[{"id":"a"}]', "", "1 / 0")
    Path("src/main.rk").write_text('import files\nstruct A {}\nfn main() { files.Loader().load<A>("table.json") }')
    assert "A must be a struct with the field 'id: String'" in run(rook, "check", ".", code=1).stderr

    # A package checks its own files, not those of the game that uses it.
    Path("dep/src").mkdir(parents=True)
    Path("dep/rook.json").write_text('{"name": "dep", "version": "1.0.0", "type": "library", "entry": "src/lib.rk"}')
    Path("dep/src/lib.rk").write_text(library % ("dep", 'load(1, "gone.png")'))
    Path("src/files.rk").unlink()
    Path("rook.json").write_text(
        '{"name": "game", "entry": "src/main.rk", "dependencies": {"dep": "./dep"}}')
    Path("src/main.rk").write_text('import dep\nfn main() { print(dep.own()) }')
    run(rook, "check", ".")
    Path("src/main.rk").write_text('import dep\nfn main() { print(dep.load(1, "gone.png")) }')
    assert "main.rk:2:" in run(rook, "check", ".", code=1).stderr

    # Loose files without an asset directory are not checked.
    Path("rook.json").unlink()
    Path("assets").rename("art")
    Path("loose").mkdir()
    Path("loose/a.rk").write_text('@asset("png") fn f(s: String) {}\nfn main() { f("x.png") }')
    run(rook, "check", "loose/a.rk")
    for text, message in [
        ("@other() fn a() {}", "unknown annotation, expected @asset"),
        ('@asset("png") fn a(n: Int) {}', "@asset requires a String parameter"),
        ('@asset("png") class A {}', "@asset requires a function"),
        ('class A { @asset() var a: Int }', "@asset requires a function"),
        ('@asset("json", nope) fn a(s: String) {}', "unknown function 'nope' in @asset"),
        ('@asset(".png") fn a(s: String) {}', "@asset expects file extensions"),
    ]:
        Path("loose/b.rk").write_text(text)
        assert message in run(rook, "check", "loose/b.rk", code=1).stderr, text


def language_server(*messages):
    payload = b""
    for i, (method, params) in enumerate(messages):
        body = json.dumps({"jsonrpc": "2.0", "id": i, "method": method, "params": params}).encode()
        payload += f"Content-Length: {len(body)}\r\n\r\n".encode() + body
    stream = subprocess.run([rook, "lsp"], input=payload, capture_output=True, timeout=30).stdout
    replies, notes = {}, []
    while stream:
        header, stream = stream.split(b"\r\n\r\n", 1)
        n = int(header.split(b":")[1])
        message, stream = json.loads(stream[:n]), stream[n:]
        if "id" in message:
            replies[message["id"]] = message.get("result")
        else:
            notes.append(message["params"]["diagnostics"])
    return replies, notes


def generate():
    for package in ("sync", "cdb", "csv", "sheets", "pixelkit", "geometry"):
        folder = repo / "examples" / package
        run(rook, "check", folder)
        os.chdir(folder)
        assert " 0 failed" in run(rook, "test", f"tests/{package}.rk").stdout
        os.chdir(tmp)
    Path("src").mkdir()
    Path("assets").mkdir()
    Path("rook.json").write_text('{"name": "game", "entry": "src/main.rk", "dependencies": {}}')
    names, data, main = Path("assets/names.lst"), Path("src/data.rk"), Path("src/main.rk")
    Path("src/gen.rk").write_text("""namespace gen
import core
import encoding
import env
import meta
import strings

struct Entry { var name: String; var scale: Float }
private fn double(value: Float) -> Float { return value * 2 }

@generator("lst")
fn names(file: meta.File, scale: Float = 1, prefix: String = "id", small: Bool = false) -> core.Result<String, String> {
    var code = "fn all() -> [Entry] { return ["
    var ids = ""
    for line in strings.lines(file.text) {
        if line == "" { continue }
        if line == "bad" { return Err("a bad line") }
        if line == "worse" { return Err("2:3: a worse line") }
        code += "Entry(${meta.quote(line)}, double(${scale})), "
        ids += "const ${prefix}${line} = ${meta.quote(line)}\\n"
    }
    if small { ids = "" }
    return Ok(code + "]}\\n" + ids)
}
@generator("bin")
fn raw(file: meta.File) -> core.Result<String, String> {
    return Ok("const raw = ${meta.quote(encoding.hex(file.bytes))}\\nconst size = ${file.text.length}")
}
@generator() fn home(file: meta.File) -> core.Result<String, String> { return Ok("//" + core.valueOr(env.get("HOME"), "")) }
@generator() fn endless(file: meta.File) -> core.Result<String, String> {
    var i = 0
    while true { i += 1 }
    return Ok("")
}
@generator() fn broken(file: meta.File) -> core.Result<String, String> { return Ok("const A = 1\\nfn f( {}") }
@generator() fn wrong(file: meta.File) -> core.Result<String, String> { return Ok("\\nconst A: Int = 1\\nfn f() -> Int { return missing }") }
@generator() fn imports(file: meta.File) -> core.Result<String, String> { return Ok("import fs") }
fn plain(file: meta.File) -> core.Result<String, String> { return Ok("") }
@generator() fn doubtful(file: meta.File, word: String) -> core.Result<String, String> {
    return Ok(meta.warning(file.name, 2, 3, "nobody is called Bob") + meta.warning(file.name, 1, 1, "no ${word}", ["${word}x"]))
}
@generator("txt", "lst") fn pair(a: meta.File, b: meta.File, prefix: String = "") -> core.Result<String, String> {
    if a.text == "bad" { return Err("${a.name}:1:2: bad a") }
    if b.text == "bad" { return Err("${b.name}:1:2: bad b") }
    return Ok("macro fn ${prefix}both(x) => x.length + (" + meta.copied(strings.trim(a.text), 1, 1)
        + ") + [" + meta.copied(strings.trim(b.text), 3, 5, b.name) + "].length\\n"
        + "fn ${prefix}second() -> Int { return " + meta.copied(strings.trim(b.text), 3, 5, b.name) + "}")
}
""")
    names.write_text("Ann\nBob\n")
    data.write_text('import gen\n@generate gen.names("names.lst", 2.5, "who")\n')
    main.write_text("""import data as d
fn show() { print("${d.all()[0].name} ${d.all().length} ${d.all()[0].scale} ${d.whoAnn}") }
fn main() {
    show()
}
""")
    code = run(rook, "expand", ".").stdout
    assert code.startswith('// src/data.rk:2 @generate gen.names("names.lst")\n'), code
    assert 'const whoBob = "Bob"' in code, code
    assert "no library generates code for the type X" in run(rook, "expand", ".", "--type", "X", code=1).stderr

    assert run(rook, "run", ".").stdout == "Ann 2 5 Ann\n"
    names.write_text("Ann\nbad\n")
    assert "names.lst:1:1: error: a bad line" in run(rook, "run", ".", code=1).stderr
    names.write_text("Ann\nworse\n")
    assert "names.lst:2:3: error: a worse line" in run(rook, "run", ".", code=1).stderr

    names.write_text("Ann\n")
    main.write_text("import data as d\nfn main() { print(d.all()[0].scale) }")
    assert run(rook, "build", ".", "--native", "-o", "native") and run("./native").stdout == "5\n"

    for content, length in ((bytes(range(256)) * 2, 0), (b"a\r\n\t$\"\\\0b", 9), (b"", 0)):
        Path("assets/any.bin").write_bytes(content)
        data.write_text('import gen\n@generate gen.raw("any.bin")\n')
        main.write_text("import data as d\nfn main() { print(d.raw)\nprint(d.size) }")
        assert run(rook, "run", ".").stdout == f"{content.hex()}\n{length}\n", content

    main.write_text("import data as d\nfn main() {}")
    names.write_text("Ann\nBob\n")
    data.write_text('import gen\n@generate gen.doubtful("names.lst", "one")\n')
    text = run(rook, "check", ".").stderr
    assert text.count("warning") == 2 and "assets/names.lst:2:3: warning: nobody is called Bob" in text.replace("\\", "/"), text
    data.write_text('import gen\n@generate gen.doubtful("names.lst", "one")\n@generate gen.doubtful("names.lst", "two")\n')
    text = run(rook, "check", ".").stderr
    assert text.count("warning") == 1 and "Bob" in text, text
    data.write_text('import gen\n@generate gen.doubtful("names.lst", "one")\n@generate gen.names("names.lst")\n')
    assert "warning" not in run(rook, "check", ".").stderr
    data.write_text('import gen\n@generate gen.doubtful("names.lst", "one")\nfn some() -> Int { let onex = 1; return onex }')
    assert run(rook, "check", ".").stderr.count("warning") == 1

    def fails(code, message, extra=""):
        data.write_text(f"import gen\n{extra}\n@generate {code}\n")
        text = run(rook, "check", ".", code=1).stderr
        assert message in text, (code, text)
    fails('gen.names("nams.lst")', 'data.rk:3:21: error: asset "nams.lst" does not exist. Did you mean "names.lst"?')
    fails('gen.names("../rook.json")', "does not exist")
    fails('gen.names("names.lst", "a")', "expected Float")
    fails('gen.names("names.lst", 1, "a", false, 2)', "wrong number of arguments for 'gen.names'")
    fails('gen.names("names.lst", 1 + 1)', "@generate takes only literal arguments")
    fails("gen.names(NAME)", "expects the name of a file in quotes first")
    fails('gen.nams("names.lst")', "unknown function 'gen.nams'")
    fails('gen.plain("names.lst")', "'gen.plain' is not marked with @generator")
    fails('gen.home("names.lst")', "a generator can only use its arguments")
    fails('gen.endless("names.lst")', "instruction limit exceeded")
    fails('gen.broken("names.lst")', "in the code that @generate gen.broken(\"names.lst\") wrote: ")
    fails('gen.broken("names.lst")', "in `fn f( {}`")
    fails('gen.wrong("names.lst")', "unknown variable 'missing'")
    fails('gen.wrong("names.lst")', "in `fn f() -> Int { return missing }`")
    fails('gen.imports("names.lst")', "wrote an import")
    fails('gen.names("names.lst")', "conflicts with a declaration in this module", "fn all() {}")
    data.write_text('import meta\nimport core\n@generate own("names.lst")\n'
                    '@generator() fn own(file: meta.File) -> core.Result<String, String> { return Ok("") }')
    assert "needs a function from another file" in run(rook, "check", ".", code=1).stderr
    Path("assets/other.txt").write_text("")
    fails('gen.names("other.txt")', "has the wrong type, expected .lst")

    # Several files, and code that keeps its place in them.
    a, b = Path("assets/a.txt"), Path("assets/b.txt")
    data.write_text('import gen\n@generate gen.pair("a.txt", "b.txt")\n')
    main.write_text('import data as d\nfn main() { print(d.both("abc") + d.second()) }')

    def pair(first, second, message=None):
        a.write_text(first)
        b.write_text(second)
        result = run(rook, "run", ".", code=1 if message else 0)
        if message is None:
            return result.stdout
        assert message in result.stderr, (first, second, result.stderr)
        assert "src/data.rk:2:" in result.stderr.replace("\\", "/"), result.stderr
    assert pair("x.length * 10", "7") == "41\n"
    assert '@generate gen.pair("a.txt", "b.txt")\n' in run(rook, "expand", ".").stdout
    pair("bad", "7", "assets/a.txt:1:2: error: bad a")
    pair("1", "bad", "assets/b.txt:1:2: error: bad b")
    pair("1 + missing", "7", "assets/a.txt:1:5: error: unknown variable 'missing'")
    pair("x.size", "7", "assets/a.txt:1:3: error: String has no field 'size'")
    pair("1", "nothing", "assets/b.txt:3:5: error: unknown variable 'nothing'")
    pair("1 +", "7", "assets/a.txt:1:4: error: expected expression")
    b.unlink()
    assert 'data.rk:2:29: error: asset "b.txt" does not exist' in run(rook, "check", ".", code=1).stderr
    fails('gen.pair("a.txt", 1)', "expects the name of a file in quotes here")
    fails('gen.pair("a.txt")', "wrong number of arguments for 'gen.pair'")

    data.write_text("const whoAnn = 1\nfn show() {}")
    for code, message in (
        ("print(d.whoAn)", "main.rk:3:9: error: unknown variable 'd.whoAn'. Did you mean 'd.whoAnn'?"),
        ("d.nothing.x = 1", "main.rk:3:3: error: unknown variable 'd.nothing'"),
        ("let d = [1]\nprint(d.size)", "[Int] has no field 'size'")):
        main.write_text(f"import data as d\nfn main() {{\n{code}\n}}")
        text = run(rook, "check", ".", code=1).stderr
        assert message in text, (code, text)

    # Libraries that write methods.
    def rejects(code, message):
        main.write_text(f"import gen\nimport derive\n{code}\nfn main() {{}}\n")
        text = run(rook, "check", ".", code=1).stderr
        assert message in text, (code, text)
    Path("src/derive.rk").write_text("""namespace derive
import core
import meta
@derivable(good) interface Good { fn count() -> Int }
private fn good(type: meta.Declaration) -> core.Result<String, String> {
    for field in type.fields { if field.type.kind == meta.Kind.Class { return Err(".${field.name}: no classes") } }
    return Ok("fn count() -> Int { return this.${type.fields[0].name} }")
}
@derivable(more) interface More { fn count() -> Int }
private fn more(type: meta.Declaration) -> core.Result<String, String> { return Ok("fn count() -> Int { return 1 }") }
@derivable(less) interface Less { fn count() -> Int }
private fn less(type: meta.Declaration) -> core.Result<String, String> { return Ok("") }
@derivable(escape) interface Escape { fn count() -> Int }
private fn escape(type: meta.Declaration) -> core.Result<String, String> { return Ok("}\\nfn free() {}\\nclass B {") }
@derivable(adds) interface Adds { fn count() -> Int }
private fn adds(type: meta.Declaration) -> core.Result<String, String> { return Ok("var x: Int = 1") }
@derivable(shape) interface Shape { fn count() -> Int }
private fn shape(type: Int) -> Int { return 1 }
interface Bare { fn count() -> Int }
""")
    rejects("class C {}\n@derive(derive.Good)\nstruct A { var n: Int\nvar c: C }", "main.rk:6:5: error: no classes")
    rejects('@derive(derive.Good)\nstruct A { var n: String }', "main.rk:3:9: error: in the code that @derive(derive.Good) wrote: ")
    rejects("@derive(derive.Good)\nstruct A { var n = 1 }", "field 'n' needs a written type because of @derive")
    rejects("@derive(derive.Good, derive.More)\nstruct A { var n: Int }", "two generators write the method 'count' of A")
    rejects("@derive(derive.Good, derive.Good)\nstruct A { var n: Int }", "duplicate interface")
    rejects("@derive(derive.Less)\nstruct A { var n: Int }", "A must implement derive::Less.count")
    rejects("@derive(derive.Escape)\nstruct A { var n: Int }", "wrote something other than methods")
    rejects("@derive(derive.Adds)\nstruct A { var n: Int }", "wrote something other than methods")
    rejects("@derive(derive.Shape)\nstruct A { var n: Int }", "a @derivable generator has the form")
    rejects("@derive(derive.Bare)\nstruct A { var n: Int }", "has no generator, implement it by hand")
    rejects("@derive(derive.God)\nstruct A { var n: Int }", "unknown interface 'derive.God'")
    rejects("struct G<T> { var n: [G<[T]>] = [] }\n@derive(derive.Good)\nstruct A { var g: G<Int> }", "ever larger type arguments")
    many = "".join(f"struct T{i} {{ var n: T{i + 1} }}\n" for i in range(600))
    rejects(many + "struct T600 { var n: Int }\n@derive(derive.Good)\nstruct A { var t: T0 }", "more than 512 other types")
    rejects("@derive(derive.Good)\nfn f() {}", "@derive requires a class, struct or enum")
    rejects("@derivable(f)\nclass A {}", "@derivable requires an interface or trait")
    rejects("@derivable(f)\ninterface A { fn x() }", "unknown function 'f' in @derivable")
    rejects("@wrong(f)\nclass A {}", "unknown annotation")
    rejects("@generator()\nfn g() {}", "a @generator is a public function whose first parameter is a meta.File")
    rejects("enum E { fn f() {} }", "enum variants come before its methods")
    Path("src/loop.rk").write_text(Path("src/derive.rk").read_text().replace("namespace derive", "namespace loop")
                                     + "@derive(More) struct Self { var n: Int = 1 }")
    rejects("import loop", "depends on this file, move the type to another file")

    # Editors complete generated names and mark the annotation.
    names.write_text("Ann\n")
    data.write_text('import gen\n@generate gen.names("names.lst")\n')
    text = "import data as d\nimport derive\n@derive(derive.Good)\nstruct A { var n: Int }\nfn main() { print(A(1).count(), d.idAnn) }\n"
    text = text.replace("print(A(1).count(), d.idAnn)", "print(A(1).count()); print(d.idAnn)")
    uri = (Path.cwd() / "src/main.rk").as_uri()
    doc = {"uri": uri, "version": 1, "languageId": "rook"}

    def at(line, column):
        return {"textDocument": doc, "position": {"line": line, "character": column}}
    replies, notes = language_server(
        ("textDocument/didOpen", {"textDocument": {**doc, "text": text}}),
        ("textDocument/completion", at(4, 26)),
        ("textDocument/hover", at(4, 26)),
        ("textDocument/definition", at(4, 26)),
        ("textDocument/definition", at(4, 45)),
        ("textDocument/documentSymbol", {"textDocument": doc}),
        ("textDocument/completion", at(4, 44)),
        ("textDocument/didChange", {"textDocument": doc, "contentChanges": [{"text": text.replace("n: Int", "n: String").replace("A(1)", "A(str(1))")}]}))
    assert notes[0] == [], notes[0]
    labels = {item["label"] for item in replies[1]}
    assert "count" in labels and "n" in labels, labels
    labels = {item["label"] for item in replies[6]}
    assert {"d.idAnn", "d.all"} <= labels and "count" not in labels, labels
    assert replies[2]["contents"]["value"] == "fn A.count() -> Int", replies[2]
    assert replies[3]["range"]["start"]["line"] == 2, replies[3]
    assert replies[4]["uri"].endswith("src/data.rk") and replies[4]["range"]["start"]["line"] == 1, replies[4]
    assert "count" not in {item["name"] for item in replies[5]}
    assert notes[1][0]["range"]["start"] == {"line": 2, "character": 8}, notes[1]
    names.write_text("bad\n")
    doc = {"uri": (Path.cwd() / "src/data.rk").as_uri(), "version": 1, "languageId": "rook"}
    _, notes = language_server(("textDocument/didOpen", {"textDocument": {**doc, "text": data.read_text()}}))
    assert notes[0][0]["range"]["start"] == {"line": 1, "character": 20} and "a bad line" in notes[0][0]["message"], notes


def members():
    Path("shapes.rk").write_text("""namespace shapes
class Shape {
    var width: Float = 1
    private var secret: Int = 0
    protected var inner: Int = 0
    fn grow(by: Float) -> Shape { return this }
}
class Square extends Shape { var side: Float = 2 }
fn make() -> Square { return Square() }
""")
    whole = """import shapes
enum Mode { Idle, Run(speed: Float) }
class Hero {
    var body: shapes.Square = shapes.Square()
    var parts: [shapes.Shape] = []
    private var lives: Int = 3
    fn act(other: shapes.Shape) {
        let made = shapes.make().grow(2)
        for part in this.parts { part.grow(1) }
        // HERE
    }
}
fn main() { Hero().act(shapes.make()) }
"""
    uri = (Path.cwd() / "hero.rk").as_uri()
    square = {"side", "width", "grow"}
    cases = {"this.": {"body", "parts", "lives", "act"}, "this.li": {"body", "parts", "lives", "act"},
             "shapes.": {"Shape", "Square", "make"}, "Mode.": {"Idle", "Run"},
             "this.body.": square, "this.body.grow(1).": {"width", "grow"}, "shapes.make().": square,
             "this.parts.": {"length", "push", "pop", "remove", "clear"}, "this.parts[0].": {"width", "grow"},
             "made.": {"width", "grow"}, "part.": set(), "other.": {"width", "grow"},
             "for part in this.parts { part.": {"width", "grow"},
             '"text".': {"length"}, "1.": set(), "0..": set(), "Hero().": {"body", "parts", "act", "lives"}}
    messages = [("textDocument/didOpen", {"textDocument": {"uri": uri, "text": whole}})]
    for i, (typed, _) in enumerate(cases.items()):
        broken = whole.replace("// HERE", typed)
        line = broken[:broken.index(typed + "\n")].count("\n")
        doc = {"uri": uri}
        messages += [("textDocument/didChange", {"textDocument": doc, "contentChanges": [{"text": broken}]}),
                     ("textDocument/completion", {
                         "textDocument": doc, "position": {"line": line, "character": 8 + len(typed)}})]
    messages += [("textDocument/didChange", {"textDocument": {"uri": uri}, "contentChanges": [{"text": whole}]}),
                 ("textDocument/hover", {"textDocument": {"uri": uri}, "position": {"line": 7, "character": 37}})]
    found, _ = language_server(*messages)
    for i, (typed, expected) in enumerate(cases.items()):
        items = found[2 * i + 2]
        names = {item["insertText"] for item in items if "insertText" in item} or {item["label"] for item in items}
        assert names == expected, (typed, names)
    assert found[len(messages) - 1]["contents"]["value"] == "fn Shape.grow(by: Float) -> Shape"


def suggestions():
    """Names at a place. `|` is the cursor, the second set must be there, the third must not."""
    Path("shapes.rk").write_text("""namespace shapes
class Shape {
    var width: Float = 1
    private var secret: Int = 0
    fn grow(by: Float) -> Shape { return this }
    protected fn paint(tone: Int = 1) -> Int { return tone }
    fn done() {}
}
""")
    Path("extra").mkdir()
    Path("extra/colors.rk").write_text("namespace colors\nconst RED = 1\nfn mix(a: Int) -> Int { return a }\n")
    whole = """import collections
import shapes
import strings
enum Loot { Potion(power: Int), Sword(name: String, edge: Int), Nothing }
struct Item {
    var title: String
    var loot: Loot
}
fn pick(items: [Item], test: fn(Item) -> Bool) -> Int { return 0 }
class Bag extends shapes.Shape {
    var items: [Item] = []
    // TYPE
    fn fill(count: Int, other: Item) {
        let first = this.items[0]
        let named: collections.Map<String, Item> = collections.Map<String, Item>()
        // HERE
    }
}
fn main() { Bag().fill(1, Item("a", Loot.Nothing)) }
"""
    item, none = {"title", "loot"}, set()
    names = {"first", "count", "other", "this", "Item", "pick", "print"}
    cases = [
        ("this.|", {"items", "fill", "width", "grow", "paint"}, {"secret", "first"}),
        ("strings.|", {"split"}, {"items", "first"}), ("shapes.|", {"Shape"}, {"items"}),
        ("fi|", names, {"title", "secret"}), ("first.|", item, {"items"}), ("other.|", item, {"items"}),
        ("for it in this.items { it.|", item, {"items"}), ("for it in this.items { i|", {"it"}, none),
        ("for it in this.items { print(it) }\n        i|", names, {"it"}),
        ("for (key, value) in named.items() { value.|", item, {"items"}),
        ("for (key, value) in named.items() { key.|", {"length"}, item),
        ("let pair = (1, first)\n        pair.1.|", item, none), ("let (a, b) = (1, first)\n        b.|", item, none),
        ("let it = named.get(\"a\") ?? other\n        it.|", item, none),
        ("let all = collections.map(this.items, fn(i: Item) -> Item { return i })\n        all[0].|", item, {"length"}),
        ("pick(this.items, fn(i) { return i.|", item, none), ("pick(this.items, fn(i) { return i|", {"i"}, none),
        ("match first.loot { |", {"Potion", "Sword", "Nothing", "first"}, none),
        ("match first.loot { Potion(power) => { print(power) }\n        |", {"Sword", "Nothing"}, {"Potion", "power"}),
        ("match first.loot { Potion(power) => { p|", {"power"}, none),
        ("match named.get(\"a\") { Some(found) => found.|", item, none),
        ("match first.loot { Sword(name, edge) => name.|", {"length"}, item),
        ("let l = Loot.|", {"Potion", "Sword", "Nothing"}, {"first"}),
        ("let n: |", {"Int", "Item", "Loot", "collections", "Bag"}, {"first", "print", "this", "while"}),
        ("let n: shapes.|", {"Shape"}, none), ("let |", none, names), ("count.|", none, names | item | {"grow", "set"}),
        ("mystery.|", none, names | item | {"grow", "set"}), ("print(\"a |", none, names), ("// a |", none, names),
        ("colors.|", {"RED", "mix"}, names), ("col|", {"colors", "collections"}, none), ("1.|", none, names),
    ]
    uri = (Path.cwd() / "bag.rk").as_uri()
    doc = {"uri": uri, "version": 1, "languageId": "rook"}
    support = {"capabilities": {"textDocument": {"completion": {"completionItem": {"snippetSupport": True}}}}}

    def ask(places):
        """The names at each cursor. Every text is new to the server, as if it was broken since it was opened."""
        messages = [("initialize", support)]
        for i, text in enumerate(places):
            before, after = text.split("|", 1)
            place = {**doc, "uri": uri.replace("bag", f"bag{i}")}
            line = before[before.rfind("\n") + 1:]
            messages += [("textDocument/didOpen", {"textDocument": {**place, "text": before + after}}),
                         ("textDocument/completion", {"textDocument": place, "position": {
                             "line": before.count("\n"), "character": len(line)}})]
        replies, _ = language_server(*messages)
        return [sorted(replies[2 * i + 2], key=lambda item: item["sortText"]) for i in range(len(places))]

    def words(items):
        return {re.split(r"[ (<]", item.get("filterText") or item.get("insertText") or item["label"])[0] for item in items}
    for wrong in ("", "\nfn broken( { let = }\n", "\nfn wrong() -> Int { return missing }\n"):
        found = ask([whole.replace("// HERE", typed) + wrong for typed, _, _ in cases])
        for (typed, there, absent), items in zip(cases, found):
            assert there <= words(items), (typed, wrong, there - words(items))
            assert not absent & words(items), (typed, wrong, absent & words(items))
            assert there or not items, (typed, wrong, items[:3])

    # What leads back to itself has no type, and ends.
    circles = "const A = B\nconst B = A\nclass C<T> extends C<(T, T)> { var c: C<C<T>> }\nfn main() { let x = x; "
    assert ask([circles + "A.| }", circles + "x.| }"]) == [[], []]
    assert "c" in words(ask([circles + "C<Int>().| }"])[0])

    method, plain, type_, use, called, module, arm, packages, folder, order = ask([
        whole.replace("// TYPE", "override fn |"), whole.replace("// TYPE", "pai|"), whole.replace("// TYPE", "var n: |"),
        whole.replace("// HERE", "pi|"), whole.replace("// HERE", "pi|(this.items)"), whole.replace("// HERE", "colo|"),
        whole.replace("// HERE", "match first.loot {\n            |\n        }"), "import |\n" + whole, "import extra.|\n" + whole,
        whole.replace("// HERE", "f|")])
    texts = {item["label"]: item["insertText"] for item in method}
    assert set(texts) == {"grow", "paint", "done"}, texts
    assert texts["grow"] == "grow(by: Float) -> shapes.Shape {\n        return super.grow(by)$0\n    }", texts
    assert texts["done"] == "done() {\n        $0\n    }", texts
    texts = {item["label"]: item.get("insertText", "") for item in plain}
    assert texts["paint"].startswith("protected override fn paint(tone: Int) -> Int {"), texts
    assert "print" not in texts and "Int" in words(type_) and "print" not in words(type_)
    text = {item["label"]: item for item in use}
    assert text["pick"]["insertText"] == "pick($0)" and text["pick"]["insertTextFormat"] == 2, text["pick"]
    assert "(" not in {item["label"]: item for item in called}["pick"].get("insertText", "")
    edit = {item["label"]: item for item in module}["colors"]
    assert edit["additionalTextEdits"][0]["newText"] == "import extra.colors as colors\n", edit
    assert edit["additionalTextEdits"][0]["range"]["start"] == {"line": 3, "character": 0}, edit
    assert [item["label"] for item in arm[:3]] == ["Nothing", "Potion", "Sword"], arm[:4]
    assert [item["label"] for item in arm[3:5]] == ["count", "first"], arm[3:5]
    assert arm[1]["insertText"] == "Potion(power) => ", arm[1]
    assert {"shapes", "strings", "collections", "extra"} <= words(packages) and "first" not in words(packages)
    assert words(folder) == {"colors"}, folder
    ranks = [next(i for i, item in enumerate(order) if item["label"] == name) for name in ("first", "this.fill", "pick", "floor", "for")]
    assert ranks == sorted(ranks), ranks


def names():
    """Uses, renames and signatures. Marks such as <1> say where a request points to."""
    root = Path("names").resolve()
    (root / "src").mkdir(parents=True)
    (root / "tests").mkdir()
    (root / "assets").mkdir()
    (root / "rook.json").write_text('{"name": "names", "entry": "src/main.rk"}')
    texts = {
        "src/main.rk": """import shapes as s
import json
import core
struct Saved { var gold: Int = 1 }
class <round>Round extends s.Shape {
    var extra: Int = 2
    override fn <area>area() -> Int { return this.size * s.<scale>scale(1, 2) }
}
fn both<T>(<param>first: T) -> T { return first }
fn never<T>(it: T) -> Int { return it.area() }
fn describe(shape: s.<shape>Shape) -> String { return "🌙 ${shape.area()} ${shape.size}" }
fn pick(kind: s.Kind) -> Int { return match kind { <big>Big(<size>size) => size + both(1), Small => 0 } }
fn main() {
    let <outer>size = 3
    for step in 0..2 { let size = step; print(size) }
    let run = fn(step: Int) -> Int { return step + size }
    print(describe(Round())); print(run(size)); print(pick(s.Kind.Big(size)))
    match json.decode<Saved>("{}") { Ok(saved) => { print(saved.<gold>gold) }, Err(_) => {} }
    <print>print(str(1))
}
""",
        "src/shapes.rk": """namespace shapes
interface Sized { fn area() -> Int }
class Shape implements Sized {
    var <extent>size: Int = 1
    fn area() -> Int { return this.size }
}
enum Kind { Small, Big(size: Int) }
fn scale(by: Int, more: Int = 1) -> Int { return by * more }
""",
        "tests/shapes.rk": """import src.shapes
test "scales" { assert(shapes.scale(2) == 2 && shapes.Shape().area() == 1, "scale") }
""",
        "src/gen.rk": """namespace gen
import meta
import core
import shapes
@generator("txt") fn reader(file: meta.File) -> core.Result<String, String> {
    return Ok("fn read(it: shapes.Shape) -> Int { return " + meta.copied(file.text, 1, 1) + "}")
}
""",
        "src/page.rk": """import gen
@generate gen.reader("sum.txt")
""",
        "assets/sum.txt": "it.size + it.area()",
    }
    marks = {}
    for name, text in texts.items():
        while mark := re.search(r"<([a-z]+)>(?=\w)", text):
            before = text[:mark.start()]
            if mark[1] != "T":
                line = before.rfind("\n") + 1
                marks[mark[1]] = (name, before.count("\n"), len(before[line:].encode("utf-16-le")) // 2)
            text = before + text[mark.end():]
        texts[name] = text
        (root / name).write_text(text, encoding="utf-8")

    def ask(*requests, opened=("src/main.rk", "src/shapes.rk"), changes=None):
        messages = [{"id": 0, "method": "initialize", "params": {}}]
        for name in opened:
            messages.append({"method": "textDocument/didOpen", "params": {"textDocument": {
                "uri": (root / name).as_uri(), "text": (changes or texts)[name]}}})
        for i, (method, mark, extra) in enumerate(requests):
            name, line, column = marks[mark] if isinstance(mark, str) else mark
            messages.append({"id": i + 1, "method": "textDocument/" + method, "params": {
                "textDocument": {"uri": (root / name).as_uri()}, "position": {"line": line, "character": column}, **extra}})
        messages += [{"id": 99, "method": "shutdown"}, {"method": "exit"}]
        payload = b""
        for message in messages:
            body = json.dumps({"jsonrpc": "2.0", **message}).encode()
            payload += f"Content-Length: {len(body)}\r\n\r\n".encode() + body
        stream = subprocess.run([rook, "lsp"], input=payload, capture_output=True, timeout=60, check=True).stdout
        replies = {}
        while stream:
            header, stream = stream.split(b"\r\n\r\n", 1)
            n = int(header.split(b":")[1])
            message = json.loads(stream[:n])
            replies[message.get("id", "news")] = message
            stream = stream[n:]
        return [replies[i + 1] for i in range(len(requests))]

    def renamed(mark, name, changes=None):
        reply, = ask(("rename", mark, {"newName": name}), changes=changes)
        if "error" in reply:
            return reply["error"]["message"]
        after = dict(changes or texts)
        for uri, edits in reply["result"]["changes"].items():
            path, = [path for path in texts if uri.endswith(path)]
            lines = [line.encode("utf-16-le") for line in after[path].split("\n")]
            for edit in sorted(edits, key=lambda edit: -edit["range"]["start"]["character"]):
                start, end = edit["range"]["start"], edit["range"]["end"]
                line = lines[start["line"]]
                lines[start["line"]] = line[:start["character"] * 2] + name.encode("utf-16-le") + line[end["character"] * 2:]
            after[path] = "\n".join(line.decode("utf-16-le") for line in lines)
        return after, reply["result"]["notes"]

    def expect(mark, name, *replaced, notes=0):
        reply = renamed(mark, name)
        assert not isinstance(reply, str), (mark, reply)
        after, said = reply
        wanted = dict(texts)
        for path, old, new in replaced:
            assert old in wanted[path], old
            wanted[path] = wanted[path].replace(old, new)
        for path in texts:
            assert after[path] == wanted[path], (mark, path, after[path])
        assert len(said) == notes, said

    main, shapes, test, _, _, asset = texts
    expect("outer", "count", (main, "let size = 3", "let count = 3"), (main, "step + size", "step + count"), (main, "run(size)", "run(count)"), (main, "Big(size)))", "Big(count)))"))
    expect("size", "wide", (main, "Big(size) => size", "Big(wide) => wide"))
    expect("param", "x", (main, "(first: T) -> T { return first }", "(x: T) -> T { return x }"))
    expect("scale", "times", (main, "s.scale", "s.times"), (shapes, "fn scale", "fn times"), (test, ".scale(", ".times("))
    expect("round", "Disc", (main, "class Round", "class Disc"), (main, "describe(Round", "describe(Disc"))
    expect("big", "Large", (main, "Big(", "Large("), (shapes, "Big(", "Large("))
    expect("gold", "coins", (main, "gold", "coins"), notes=1)
    expect("area", "surface", (main, "fn area", "fn surface"), (main, "shape.area", "shape.surface"), (shapes, "area", "surface"), (test, "area", "surface"), (asset, "area", "surface"), notes=1)
    expect("extent", "width", (main, "shape.size", "shape.width"), (main, "this.size", "this.width"), (shapes, "var size", "var width"),
           (shapes, "this.size", "this.width"), (asset, "size", "width"))
    for mark, name, problem in [("outer", "run", "duplicate"), ("outer", "step", "would mean something else"), ("print", "x", "there is no name"),
                                ("outer", "2x", "a name has"), ("scale", "Shape", "no longer compile"), ("shape", "Form", "in the code that @generate"), ("param", "both", "")]:
        reply = renamed(mark, name)
        assert problem == "" or isinstance(reply, str) and problem in reply, (mark, name, reply)
    unsaved = {**texts, main: texts[main].replace("fn main() {", "fn main() {\n    print(s.scale(9))")}
    after, _ = renamed("scale", "times", changes=unsaved)
    assert after[main] == unsaved[main].replace("s.scale", "s.times")
    broken = {**texts, main: texts[main] + "fn oops( {"}
    assert "fix the errors first" in renamed("scale", "times", changes=broken)

    example = """fn main() {
    let label = fn(n: Int) -> String { return "hidden" }
    print("total = ${42}")
    print(label(42))
}
"""
    after, _ = renamed((main, 1, 8), "str", changes={**texts, main: example})
    assert after[main] == example.replace("label", "str")
    Path("renamed.rk").write_text(after[main])
    assert run(rook, "run", "renamed.rk").stdout == "total = 42\nhidden\n"

    uses, own, shown, declared, fixed = ask(
        ("references", "scale", {}), ("references", "scale", {"context": {"includeDeclaration": False}}), ("documentHighlight", "outer", {}),
        ("definition", "area", {}), ("prepareRename", (main, 12, 4), {}))
    assert len(uses["result"]) == 3 and len(own["result"]) == 2 and len(shown["result"]) == 4
    assert declared["result"]["range"]["start"] == {"line": marks["area"][1], "character": marks["area"][2]}
    assert "must keep its name" in fixed["error"]["message"], fixed
    line = texts[main].split("\n")
    row = next(i for i, text in enumerate(line) if "s.scale(1, 2)" in text)
    at = line[row].index("(1, 2)")
    first, second, outside, made = ask(
        ("signatureHelp", (main, row, at + 1), {}), ("signatureHelp", (main, row, at + 4), {}), ("signatureHelp", (main, row, at), {}),
        ("signatureHelp", (main, 16, line[16].index("Round(") + 6), {}))
    label = first["result"]["signatures"][0]["label"]
    assert label == "fn scale(by: Int, more: Int = 1) -> Int" and first["result"]["activeParameter"] == 0
    assert second["result"]["activeParameter"] == 1
    assert [label[a:b] for a, b in (part["label"] for part in second["result"]["signatures"][0]["parameters"])] == ["by: Int", "more: Int = 1"]
    assert outside["result"] is None and made["result"] is None, (outside, made)


def lsp():
    Path("game/assets").mkdir(parents=True)
    Path("game/assets/hero.png").write_text("")
    Path("game/rook.json").write_text('{"name": "game", "entry": "main.rk", "dependencies": {}}')
    asset = {"uri": (Path.cwd() / "game/main.rk").as_uri(), "version": 1, "languageId": "rook"}
    loads = '@asset("png") fn load(name: String) {}\nfn main() { load("🌙.png"); print(""); print(down("🌙🌙"))\nprint(texture("hero.png")) }'
    uri = (Path.cwd() / "new file.rk").as_uri()
    doc = {"uri": uri, "version": 1, "languageId": "rook"}
    position = {"textDocument": doc, "position": {"line": 1, "character": 19}}
    content = "fn answer() -> Int { return 42 }\nfn main() { print(answer()) }"
    Path("types.rk").write_text("namespace types\nstruct Rank { var amount: Int }\nprivate class Secret {}")
    advanced = """import types as t
enum Action { Wait, Hit(amount: Int) }
trait Rated { fn rating() -> Int }
const Base: Int = 2
macro fn twice(x) => x + x
fn transform<T>(x: T, f: fn(T) -> T) -> T { return f(x) }
coroutine fn hits(n: Int = -1, tag = "a") -> Int { yield twice(Base) }
fn main() { let x = t.Rank(4);  print(x.amount) }
"""
    messages = [
        {"id": 1, "method": "initialize", "params": {}},
        {"method": "textDocument/didOpen", "params": {"textDocument": {**doc, "text": content}}},
        {"id": 2, "method": "textDocument/hover", "params": position},
        {"id": 3, "method": "textDocument/completion", "params": position},
        {"id": 4, "method": "textDocument/definition", "params": position},
        {"method": "textDocument/didChange", "params": {"textDocument": doc, "contentChanges": [{"text": 'fn main() { print("🌙"); print(none) }'}]}},
        {"method": "textDocument/didChange", "params": {"textDocument": doc, "contentChanges": [{"text": advanced}]}},
        {"id": 6, "method": "textDocument/completion", "params": position},
        {"id": 7, "method": "textDocument/documentSymbol", "params": {"textDocument": doc}},
        {"id": 8, "method": "textDocument/definition", "params": {"textDocument": doc, "position": {"line": 7, "character": 24}}},
        {"id": 9, "method": "textDocument/formatting", "params": {"textDocument": doc, "options": {}}},
        {"method": "textDocument/didOpen", "params": {"textDocument": {**asset, "text": loads}}},
        {"id": 10, "method": "textDocument/completion", "params": {"textDocument": asset, "position": {"line": 1, "character": 18}}},
        {"id": 11, "method": "textDocument/completion", "params": {"textDocument": asset, "position": {"line": 1, "character": 35}}},
        {"id": 12, "method": "textDocument/completion", "params": {"textDocument": asset, "position": {"line": 2, "character": 15}}},
        {"id": 5, "method": "shutdown"},
        {"method": "exit"},
    ]
    payload = b""
    for msg in messages:
        body = json.dumps({"jsonrpc": "2.0", **msg}).encode()
        payload += f"Content-Length: {len(body)}\r\n\r\n".encode() + body
    stream = subprocess.run([rook, "lsp"], input=payload, capture_output=True, timeout=15, check=True).stdout
    results = []
    while stream:
        header, stream = stream.split(b"\r\n\r\n", 1)
        n = int(header.split(b":")[1])
        results.append(json.loads(stream[:n]))
        stream = stream[n:]
    assert results[0]["result"]["capabilities"]["hoverProvider"]
    assert results[1]["params"]["diagnostics"] == []
    assert results[2]["result"]["contents"]["value"] == "fn answer() -> Int"
    assert any(s["label"] == "print" for s in results[3]["result"])
    assert results[4]["result"]["uri"] == uri
    diag = results[5]["params"]["diagnostics"][0]
    assert "unknown variable" in diag["message"] and diag["range"]["start"]["character"] == 31, diag
    # Names are answered before the change is checked.
    results[6:8] = sorted(results[6:8], key=lambda r: "id" in r)
    assert results[6]["params"]["diagnostics"] == [], results[6]
    items = {item["label"]: item.get("detail") for item in results[7]["result"]}
    assert {"Float32", "float32"} <= items.keys()
    assert {"namespace", "coroutine", "comptime", "match", "trait", "yield", "Action.Hit", "Base", "t.Rank"} <= items.keys()
    assert items["transform"] == "fn transform<T>(x: T, f: fn(T) -> T) -> T", items["transform"]
    assert items["hits"] == 'coroutine fn hits(n: Int = -1, tag = "a") -> Int', items["hits"]
    assert not any("$" in name or name.startswith("__rook_") or "Secret" in name for name in items)
    outline = {s["name"] for s in results[8]["result"]}
    assert {"Wait", "Hit", "Action", "twice", "Rated", "transform"} <= outline
    assert "Rank" not in outline
    assert results[9]["result"]["uri"] == (Path.cwd() / "types.rk").as_uri(), results[9]
    edit = results[10]["result"][0]
    assert "\nfn main() { let x = t.Rank(4); print(x.amount) }\n" in edit["newText"]
    assert "enum Action { Wait, Hit(amount: Int) }" in edit["newText"]
    warning, missing = results[11]["params"]["diagnostics"]
    assert warning["severity"] == 2 and "no key named" in warning["message"], warning
    assert warning["range"]["end"]["character"] - warning["range"]["start"]["character"] == 6, warning
    assert "does not exist" in missing["message"], missing
    assert [missing["range"][end]["character"] for end in ("start", "end")] == [17, 25], missing
    assert [item["label"] for item in results[12]["result"]] == ["hero.png"]
    assert results[13]["result"] == [], results[13]
    assert [item["label"] for item in results[14]["result"]] == ["hero.png"], results[14]
    assert results[15]["result"] is None

    unused = """import fs as disk
private async fn save<T>(n: T) {}
fn work<T>(n: T) { save<T>(n) }
fn main() { print("🌙"); disk.readText("a"); work(1); work(true) }
"""
    fixed = unused.replace("save<T>(n) }", "_ = save<T>(n) }").replace("disk.", "_ = disk.")
    _, notes = language_server(
        ("textDocument/didOpen", {"textDocument": {**doc, "text": unused}}),
        ("textDocument/didChange", {"textDocument": doc, "contentChanges": [{"text": fixed}]}))
    assert len(notes[0]) == 2 and not notes[1], notes
    highlights = []
    for item in notes[0]:
        assert item["severity"] == 2 and item["source"] == "rook", item
        start, end = item["range"]["start"], item["range"]["end"]
        assert start["line"] == end["line"], item
        line = unused.splitlines()[start["line"]].encode("utf-16-le")
        highlights.append(line[2 * start["character"]:2 * end["character"]].decode("utf-16-le"))
    assert sorted(highlights) == ["readText", "save"], notes

    Path("numbers.rk").write_text("fn twice<T>(x: T) -> T { return x + x }")
    bad = "import numbers as n\nfn main() { print(n.twice(false)) }"
    error = run(rook, "check", source(bad), code=1).stderr
    assert "numbers.rk:1:" in error and "in twice<Bool>" in error, error
    assert "test.rk:2:21: note: requested here" in error, error
    _, notes = language_server(("textDocument/didOpen", {"textDocument": {**doc, "text": bad}}))
    issue, = notes[0]
    assert "twice<Bool>" in issue["message"] and "numbers.rk" in issue["message"], issue
    assert issue["range"]["start"] == {"line": 1, "character": 20}, issue

    # A default value has its own compiler-generated helper. The diagnostic
    # should name the original specialization and its use.
    default = source('fn take<T>(x: T = 1) {}\nfn main() { take<String>() }')
    error = run(rook, "check", default, code=1).stderr
    assert "expected String, got Int (in take<String>)" in error, error
    assert "test.rk:2:13: note: requested here" in error and "$" not in error, error


def native():
    Path("host.c").write_text("""
#include <rook/castle.h>
CvValue rook_twice(CvContext* ctx, const CvValue* args, int count, void* data) {
    (void)ctx; (void)data;
    return count == 1 ? cv_int(2 * args[0].i) : cv_void();
}
CvValue rook_half(CvContext* ctx, const CvValue* args, int count, void* data) {
    (void)ctx; (void)data;
    return count == 1 && args[0].tag == CV_FLOAT32 ? cv_float32(args[0].f32 * 0.5f) : cv_void();
}
""")
    run(cc, "-std=c11", "-I", vm_include, "-c", "host.c", "-o", "host.o")
    path = source("""class Shape { fn area() -> Int { return 2 } }
class Square extends Shape { override fn area() -> Int { return 4 } }
class Unmade extends Shape { override fn area() -> Int { return 100 } }
class Never { fn go() -> Int { return 7 } }
interface Named { fn name() -> String }
class Cat implements Named { fn name() -> String { return "cat" } }
class Dog implements Named { fn name() -> String { return "dog" } }
fn sum(items: [Never]) -> Int { var all = 0; for item in items { all += item.go() } return all }
fn unused() { print(Unmade().area()) }
fn main() {
    let shapes: [Shape] = [Shape(), Square()]
    for shape in shapes { print(shape.area()) }
    let pets: [Named] = [Cat()]
    for pet in pets { print(pet.name()) }
    print(sum([]))
}""")
    run(rook, "build", path, "--native", "-o", "shapes")
    assert run("./shapes").stdout == "2\n4\ncat\n0\n"
    assert run("./shapes", "--limit", "10000").stdout == "2\n4\ncat\n0\n"
    path = source("extern fn twice(n: Int) -> Int\nfn main() { print(twice(21)) }")
    run(rook, "build", path, "--native", "--link", "host.o", "-o", "app")
    assert run("./app").stdout == "42\n"
    assert "unbound" in run(rook, "run", path, code=1).stderr
    for option in ("-O2", "-O3", "--lto", "--cpu-native"):
        assert option + " requires --native" in run(rook, "build", path, option, code=1).stderr
    run(rook, "bundle", path, "-O3", "--cpu-native", "--link", "host.o", "-o", "tuned")
    assert run("./tuned/test").stdout == "42\n"
    checked = run("./tuned/test", "--profile")
    assert checked.stdout == "42\n" and "Castle profile" in checked.stderr
    if sys.platform == "linux":
        run(cc, "-shared", "-fPIC", "-I", vm_include, "host.c", "-Wl,-soname,libhost own.so.1", "-o", "libhost own.so.1")
        run(rook, "bundle", path, "--link", "libhost own.so.1", "-o", "missing", code=1)
        os.environ["LD_LIBRARY_PATH"] = str(Path.cwd())
        run(rook, "bundle", path, "--link", "libhost own.so.1", "-o", "it's shared")
        del os.environ["LD_LIBRARY_PATH"]
        assert run("./it's shared/test").stdout == "42\n"
        assert [f.name for f in Path("it's shared/lib").iterdir()] == ["libhost own.so.1"]
    path = source("extern fn half(n: Float32) -> Float32\nfn main() { print(half(float32(3.5))) }")
    run(rook, "build", path, "--native", "--link", "host.o", "-o", "single")
    for flags in [(), ("--limit", "100")]:
        assert run("./single", *flags).stdout == "1.75\n"
    Path("bindings.rk").write_text("namespace host\nextern fn twice(n: Int) -> Int")
    path = source("import bindings as host\nfn main() { let f = host.twice; print(f(21)) }")
    run(rook, "build", path, "--native", "--link", "host.o", "-o", "app")
    assert run("./app").stdout == "42\n"


with tempfile.TemporaryDirectory(prefix="rook test ") as tmp:
    os.chdir(tmp)
    try:
        globals()[suite]()
    finally:
        # Windows cannot delete the current directory of a running process.
        os.chdir(repo)
