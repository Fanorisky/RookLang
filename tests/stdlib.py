"""Application standard library through the source, bytecode, and native commands."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


APP = """
import core
import env
import fs
import path as p
import time

fn same<T>(result: core.Result<T, String>, expected: T) -> Bool {
    return match result { Ok(value) => value == expected, Err(_) => false }
}

fn main() {
    let input = env.args()
    if input.length == 0 { print("no args"); return }
    if input[0] == "negative sleep" { time.sleepMillis(-1); return }
    assert(input.length == 6, "argument count")
    assert(input[1] == "--profile" && input[2] == "--debug" && input[3] == "--limit", "flag strings")
    assert(input[4] == "--" && input[5] == "", "preserve argument strings")
    assert(same(env.currentDir(), input[0]), "working directory")
    assert(core.valueOr(env.get("ROOK_STDLIB_TEST"), "missing") == "λ", "environment")
    assert(env.get("ROOK_STDLIB_EMPTY") == core.Option<String>.Some(""), "empty environment value")
    assert(env.get("ROOK_STDLIB_MISSING") == core.Option<String>.None, "missing environment")

    let base = "nested/dir"
    let file = p.join(base, "../dir/demo.txt")
    assert(file == "nested/dir/demo.txt" && p.parent(file) == base, "path join and parent")
    assert(p.name(file) == "demo.txt" && p.extension(file) == ".txt", "filename and extension")
    assert(p.join("unused", "/tmp/demo") == "/tmp/demo", "absolute child")
    assert(same(fs.exists(file), false), "missing path")
    assert(same(fs.createDirs(base), true) && same(fs.createDirs(base), false), "recursive creation")
    assert(same(fs.writeText(file, "λ 🦊"), 7), "write byte count")
    assert(same(fs.readText(file), "λ 🦊"), "read UTF-8")
    assert(match fs.writeText(file, substring("λ", 1, 1)) { Ok(_) => false, Err(_) => true },
           "invalid UTF-8 write")
    assert(same(fs.readText(file), "λ 🦊"), "validate before truncating")
    assert(same(fs.writeText(file, "x"), 1) && same(fs.readText(file), "x"), "truncate")
    assert(same(fs.exists(file), true), "existing path")
    assert(match fs.remove(base) { Ok(_) => false, Err(_) => true }, "nonempty directory")
    assert(match fs.readText(base) { Ok(_) => false, Err(_) => true }, "cannot read a directory")
    assert(match fs.readText("invalid.txt") { Ok(_) => false, Err(_) => true }, "invalid UTF-8 read")
    assert(same(fs.remove(file), true) && same(fs.remove(file), false), "file removal")
    assert(same(fs.remove(base), true) && same(fs.remove("nested"), true), "empty directories")
    assert(match fs.readText(file) { Ok(_) => false, Err(_) => true }, "cannot read a missing file")
    let start = time.monotonicMillis()
    time.sleepMillis(1)
    assert(time.monotonicMillis() >= start && time.unixMillis() > 0, "clocks")
    print("ok")
}
"""


def main():
    rook, castle = sys.argv[1:]
    environment = dict(os.environ, ROOK_STDLIB_TEST="λ", ROOK_STDLIB_EMPTY="")
    environment.pop("ROOK_STDLIB_MISSING", None)

    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder).resolve()

        def run(*args, status=0):
            proc = subprocess.run(args, cwd=root, env=environment, text=True,
                                  capture_output=True, timeout=60)
            assert proc.returncode == status, (args, proc.returncode, proc.stdout, proc.stderr)
            return proc

        source = root / "app.rook"
        source.write_text(APP, encoding="utf-8")
        (root / "invalid.txt").write_bytes(b"\xff")
        bytecode, executable = root / "app.rbc", root / "app"
        run(rook, "build", source, "-o", bytecode)
        assert bytecode.read_bytes()[:8] == b"RBC\0\5\0\0\0"
        run(rook, "build", bytecode, "--native", "-o", executable)
        for command in ((rook, "run", source), (rook, "run", bytecode), (castle, bytecode),
                        (executable,), (executable, "--limit", "500000")):
            assert run(*command).stdout == "no args\n"
            proc = run(*command, "--", str(root), "--profile", "--debug", "--limit", "--", "")
            assert proc.stdout == "ok\n" and proc.stderr == "", (proc.stdout, proc.stderr)
            negative = run(*command, "--", "negative sleep", status=1)
            assert "sleep duration must not be negative" in negative.stderr, negative.stderr
        profiled = run(executable, "--profile", "--", str(root), "--profile", "--debug",
                       "--limit", "--", "")
        assert profiled.stdout == "ok\n" and "Castle profile" in profiled.stderr
        assert "__rook_" not in run(rook, "api").stdout


if __name__ == "__main__":
    main()
