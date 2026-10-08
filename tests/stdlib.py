"""Application standard library through the source, bytecode, and native commands."""
import os
import json
from pathlib import Path
import subprocess
import sys
import tempfile


APP = """
import core
import env
import fs
import bytes
import process
import strings
import path as p
import time

fn opened(result: core.Result<process.Process, String>) -> process.Process {
    match result {
        Ok(value) => { return value }
        Err(message) => { assert(false, message) }
    }
    return opened(result)
}
fn textOf(data: Bytes) -> String { return match bytes.decodeUtf8(data) { Ok(text) => text, Err(message) => message } }
fn next(program: process.Process) -> String {
    var text = ""
    while !strings.endsWith(text, "\\n") && program.running() {
        text += strings.replace(textOf(program.read()), "\\r", "")
        time.sleepMillis(2)
    }
    return text
}
async fn twoWay(folder: String) {
    let answers = opened(process.start(__PYTHON__, ["-u", "-c", __ANSWER__], p.join(folder, "nested")))
    assert(next(answers) == "nested\\n", "directory of a started process")
    for word in ["one", "two"] {
        assert(answers.writeText(word + "\\n") && next(answers) == "<${word}>\\n", "answer to ${word}")
    }
    assert(answers.running() && answers.exitCode == -1, "still running")
    answers.closeInput()
    assert(!answers.writeText("late"), "closed input")
    let last = await answers.wait()
    assert(last.exitCode == 3 && textOf(last.stderr) == "bye" && last.stdout.length == 0, "end of input")
    let family = opened(process.start(__PYTHON__, ["-u", "-c", __FAMILY__], folder))
    assert(next(family) == "ready\\n", "process with a child")
    family.stop()
    assert(!family.running() && !family.writeText("x"), "stopped process")
    time.sleepMillis(700)
    assert(same(fs.exists(p.join(folder, "late")), false), "children stop too")
    assert(match process.start("/no/such/rook-command", []) { Err(_) => true, Ok(_) => false }, "missing program")
}
fn processValue(result: core.Result<process.Completed, String>) -> process.Completed {
    match result {
        Ok(value) => { return value }
        Err(message) => {
            assert(false, message)
            return process.Completed(-1, __rook_bytes_from_raw_string(""),
                                     __rook_bytes_from_raw_string(""))
        }
    }
}

fn same<T>(result: core.Result<T, String>, expected: T) -> Bool {
    return match result { Ok(value) => value == expected, Err(_) => false }
}

fn failed<T>(result: core.Result<T, String>) -> Bool {
    return match result { Ok(_) => false, Err(_) => true }
}

fn takeBytes(result: core.Result<Bytes, String>) -> Bytes {
    match result {
        Ok(value) => { return value }
        Err(message) => { assert(false, message); return __rook_bytes_from_raw_string("") }
    }
}

async fn main() -> Int {
    let input = env.args()
    if input.length == 0 { print("no args"); return 0 }
    if input[0] == "negative sleep" { time.sleepMillis(-1); return 1 }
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
    assert(same(fs.readText(file), "λ 🦊"), "validate before truncating")
    assert(same(fs.writeText(file, "x"), 1) && same(fs.readText(file), "x"), "truncate")
    assert(same(fs.exists(file), true), "existing path")
    assert(failed(fs.remove(base)), "nonempty directory")
    assert(failed(fs.readText(base)), "cannot read a directory")
    assert(failed(fs.readText("invalid.txt")), "invalid UTF-8 read")
    assert(same(fs.remove(file), true) && same(fs.remove(file), false), "file removal")
    assert(same(fs.remove(base), true) && same(fs.remove("nested"), true), "empty directories")
    assert(failed(fs.readText(file)), "cannot read a missing file")

    let binaryPath = "nested/data.bin"
    assert(same(fs.createDirs("nested"), true), "create binary parent directory")
    let raw = takeBytes(bytes.fromArray([0, 1, 127, 128, 255]))
    assert(same(fs.writeBytes(binaryPath, raw), 5), "binary write byte count")
    let loaded = takeBytes(fs.readBytes(binaryPath))
    assert(loaded == raw && bytes.get(loaded, 4) == 255, "binary file round trip")
    assert(same(fs.writeBytes("nested/empty.bin", __rook_bytes_from_raw_string("")), 0), "empty file")
    assert(same(fs.remove(binaryPath), true) && same(fs.remove("nested/empty.bin"), true),
           "binary file removal")

    let commandArgument = "sp ace;$(touch marker)"
    let encodedArgument = takeBytes(bytes.encodeUtf8(commandArgument))
    let encodedDirectory = takeBytes(bytes.encodeUtf8(input[0]))
    let done = processValue(await process.run(__PYTHON__, ["-c", __SCRIPT__, commandArgument]))
    let output = bytes.toArray(done.stdout)
    let errors = bytes.toArray(done.stderr)
    assert(done.exitCode == 7 && output.length == encodedArgument.length + encodedDirectory.length + 6,
           "process exit status and stdout length")
    assert(output[0] == 0 && output[1] == 255, "binary process stdout prefix")
    for i in 0..encodedArgument.length {
        assert(output[i + 2] == bytes.get(encodedArgument, i), "argv preserved exactly")
    }
    assert(output[encodedArgument.length + 2] == 124, "process output separator")
    for i in 0..encodedDirectory.length {
        assert(output[encodedArgument.length + 3 + i] == bytes.get(encodedDirectory, i),
               "child inherits working directory")
    }
    assert(output[output.length - 3] == 124 && output[output.length - 2] == 206 &&
           output[output.length - 1] == 187, "child inherits environment")
    assert(errors.length == 4 && errors[0] == 0 && errors[1] == 69 &&
           errors[2] == 82 && errors[3] == 82, "binary process stderr")
    assert(same(fs.exists("marker"), false), "process arguments are not interpreted by a shell")
    assert(processValue(process.runBlocking("false", [])).exitCode == 1,
           "nonzero process status")
    assert(failed(process.runBlocking("/no/such/rook-command", [])), "process launch error")
    await twoWay(input[0])

    let start = time.monotonicMillis()
    time.sleepMillis(1)
    assert(time.monotonicMillis() >= start && time.unixMillis() > 0, "clocks")
    print("ok")
    return 0
}
"""


ECHO = """import io
fn main() {
    let first = io.readLine() ?? "none"
    let second = io.readLine() ?? "none"
    io.write("${first}|")
    print(second.length + 1)
    print("${io.readAll().length},${match io.readLine() { Some(_) => false, None => true }}")
    io.printError("done")
}
"""


def main():
    rook, castle = sys.argv[1:]
    environment = dict(os.environ, ROOK_STDLIB_TEST="λ", ROOK_STDLIB_EMPTY="")
    environment.pop("ROOK_STDLIB_MISSING", None)

    with tempfile.TemporaryDirectory() as folder:
        # Cygwin can supply an 8.3 alias for TEMP. Compare with the OS spelling
        # that both the VM and the child process receive from getcwd().
        before = Path.cwd()
        try:
            os.chdir(folder)
            root = Path.cwd()
        finally:
            os.chdir(before)

        # Python for MSYS2 joins paths with forward slashes, unlike the runtime.
        directory = str(root).replace("/", "\\") if os.name == "nt" else str(root)

        def run(*args, status=0):
            proc = subprocess.run(args, cwd=root, env=environment, encoding="utf-8",
                                  capture_output=True, timeout=60)
            assert proc.returncode == status, (args, proc.returncode, proc.stdout, proc.stderr)
            return proc

        source = root / "app.rook"
        process_script = ("import os,sys;sys.stdout.buffer.write(bytes([0,255])+sys.argv[1].encode()"
                          "+b'|'+(os.getcwd().replace('/',chr(92)) if os.name=='nt' else os.getcwd()).encode()+b'|'+os.environ['ROOK_STDLIB_TEST'].encode());"
                          "sys.stderr.buffer.write(bytes([0])+b'ERR');import time;time.sleep(0.03);sys.exit(7)")
        answer_script = ("import os,sys;print(os.path.basename(os.getcwd()))\n"
                         "for line in sys.stdin: print('<'+line.strip()+'>')\n"
                         "sys.stderr.write('bye');sys.exit(3)")
        family_script = ("import subprocess,sys,time;subprocess.Popen([sys.executable,'-c',"
                         "'import time;time.sleep(0.5);open(\"late\",\"w\")']);print('ready');time.sleep(30)")
        source.write_text(APP.replace("__PYTHON__", json.dumps(sys.executable))
                          .replace("__SCRIPT__", json.dumps(process_script))
                          .replace("__ANSWER__", json.dumps(answer_script))
                          .replace("__FAMILY__", json.dumps(family_script)),
                          encoding="utf-8")
        (root / "invalid.txt").write_bytes(b"\xff")
        bytecode, executable = root / "app.rbc", root / "app"
        run(rook, "build", source, "-o", bytecode)
        assert bytecode.read_bytes()[:8] == b"RBC\0\x09\0\0\0"
        run(rook, "build", bytecode, "--native", "-o", executable)
        for command in ((rook, "run", source), (rook, "run", bytecode), (castle, bytecode),
                        (executable,), (executable, "--limit", "500000")):
            assert run(*command).stdout == "no args\n"
            proc = run(*command, "--", directory, "--profile", "--debug", "--limit", "--", "")
            assert proc.stdout == "ok\n" and proc.stderr == "", (proc.stdout, proc.stderr)
            negative = run(*command, "--", "negative sleep", status=1)
            assert "sleep duration must not be negative" in negative.stderr, negative.stderr
        profiled = run(executable, "--profile", "--", directory, "--profile", "--debug",
                       "--limit", "--", "")
        assert profiled.stdout == "ok\n" and "Castle profile" in profiled.stderr
        assert "Castle async error: process" in profiled.stderr
        assert "at async process::run (" in profiled.stderr and "at async main (" in profiled.stderr
        source.write_text(ECHO, encoding="utf-8")
        run(rook, "build", source, "-o", bytecode)
        run(rook, "build", bytecode, "--native", "-o", executable)
        for command in ((rook, "run", source), (castle, bytecode), (executable,)):
            proc = subprocess.run(command, cwd=root, input="é\r\n\nrest\nmore".encode(),
                                  capture_output=True, timeout=60)
            assert proc.returncode == 0 and proc.stderr.split() == [b"done"], proc
            assert proc.stdout.splitlines() == ["é|1".encode(), b"9,true"], proc
        assert "__rook_" not in run(rook, "api").stdout


if __name__ == "__main__":
    main()
