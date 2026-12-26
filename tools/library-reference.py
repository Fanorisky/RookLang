"""Write docs/library.md from lib/*.rook and `rook api`. With --check, only compare them.

Usage: tools/library-reference.py ROOK [--check]
"""
from pathlib import Path
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
page = root / "docs/library.md"
groups = [
    ("Values", ["core", "collections", "strings", "math", "regex", "time"]),
    ("Data", ["json", "bytes", "encoding", "crypto"]),
    ("Files and system", ["fs", "path", "io", "env", "process", "thread"]),
    ("Network", ["http", "tcp", "websocket"]),
    ("Generated code", ["meta"]),
]
about = {
    "core": ("Values that may be missing, and results that may fail", "collections.md#optional-values-and-results"),
    "collections": ("Array helpers, maps, sets and queues", "collections.md"),
    "strings": ("Search, split and change text", "application.md#text-and-numbers"),
    "math": ("Logarithms, angles, rounding and integer helpers", "application.md#text-and-numbers"),
    "regex": ("Regular expressions", "application.md#regular-expressions"),
    "time": ("Clocks, pauses and dates", "application.md#environment-and-time"),
    "json": ("Read and write JSON, also as structs", "application.md#json"),
    "bytes": ("Raw bytes", "application.md#bytes-and-processes"),
    "encoding": ("Base64 and hexadecimal", "application.md#digests-and-encodings"),
    "crypto": ("Digests and random bytes", "application.md#digests-and-encodings"),
    "fs": ("Files and directories", "application.md#files-and-paths"),
    "path": ("Parts of a path", "application.md#files-and-paths"),
    "io": ("Standard input and error", "application.md#text-and-numbers"),
    "env": ("Arguments and environment variables", "application.md#environment-and-time"),
    "process": ("Run other programs", "application.md#bytes-and-processes"),
    "thread": ("Work on other threads", "application.md#worker-threads"),
    "http": ("HTTP client and server", "application.md#http-and-tls"),
    "tcp": ("TCP connections", "application.md#tcp"),
    "websocket": ("WebSocket connections", "application.md#websocket"),
    "meta": ("Descriptions of types and files for generators", "generators.md#the-meta-module"),
}
declaration = re.compile(r"(?:(?:async|coroutine|comptime|macro|override|static) )*(?:fn|class|struct|enum|interface|trait|const|let|var|operator|constructor)\b")


def signature(text):
    """The declaration without its body or initial value, and without names of the compiler."""
    depth = 0
    for at, char in enumerate(text):
        depth += (char in "([") - (char in ")]")
        if char == "{" and not depth:
            text = text[:at]
            break
    return re.sub(r": __rook_\w+(?=[>,])", "", text).strip()


def members(lines):
    """Public declarations at the lowest level, each with its comment and the lines of its body."""
    found, comment, at = [], [], 0
    while at < len(lines):
        line = lines[at].strip()
        if line.startswith("///"):
            comment.append(line[3:].strip())
            at += 1
            continue
        text, start = line, at
        while text.count("(") > text.count(")"):
            at += 1
            text += " " + lines[at].strip()
        level = text.count("{") - text.count("}")
        while level > 0:
            at += 1
            level += lines[at].count("{") - lines[at].count("}")
        if declaration.match(text):
            found.append((text, " ".join(comment), lines[start + 1:at]))
        if not line.startswith("@"):
            comment = []
        at += 1
    return found


def describe(text, comment, body):
    kind = re.search(r"\b(class|struct|enum|interface|trait)\b", text.split("(")[0].split("{")[0])
    note = [f"// {comment}"] if comment else []
    if not kind:
        return note + [signature(text)]
    head = signature(text)
    if kind[1] == "enum":
        inside = [text[text.index("{") + 1:text.rindex("}")]] if "}" in text else \
            [line for line in body if not line.strip().startswith("//")]
        inside = ", ".join(line.strip().rstrip(",") for line in inside if line.strip())
        return note + [f"{head} {{ {inside} }}"]
    if "{" in text and "}" in text:
        return note + [text]
    lines = [head + " {"]
    for item in members(body):
        lines += ["    " + line for line in describe(*item)]
    return note + (lines + ["}"] if len(lines) > 1 else [head])


def reference(rook):
    listed = sorted(name for _, names in groups for name in names)
    modules = sorted(path.stem for path in (root / "lib").glob("*.rook"))
    assert listed == modules == sorted(about), "Add new modules to tools/library-reference.py"
    text = """# Library reference

Every public name of the standard library. `import json` makes a module available, and the built-in functions need no import. This page is written from the source of the library by `tools/library-reference.py`.

"""
    for title, names in groups:
        text += f"## {title}\n\n"
        for name in names:
            summary, guide = about[name]
            text += f"### {name}\n\n{summary}. [Read the guide]({guide}).\n\n```rook ignore\n"
            for item in members((root / f"lib/{name}.rook").read_text(encoding="utf-8").splitlines()):
                text += "\n".join(describe(*item)) + "\n"
            text += "```\n\n"
    api = subprocess.run([rook, "api"], capture_output=True, text=True, check=True).stdout
    general = [line for line in api.splitlines() if line.split("(")[0][3:] in {
        "print", "str", "int", "float", "float32", "assert", "sqrt", "sin", "cos", "atan2", "pow", "floor", "ceil",
        "abs", "min", "max", "clamp", "seed", "random", "substring", "collect", "heapSize"}]
    text += ("## Built-in functions\n\nAn asterisk stands for a value of any type.\n\n```rook ignore\n" +
             "\n".join(general) + "\n```\n\nThe other functions that `rook api` lists draw, play sound and read "
             "input. They need a game platform such as the [Castrel Engine]"
             "(https://fanorisky.github.io/CastrelEngine/), which documents them.\n")
    return text


if __name__ == "__main__":
    text = reference(sys.argv[1])
    if "--check" not in sys.argv:
        page.write_text(text, encoding="utf-8")
    elif page.read_text(encoding="utf-8") != text:
        sys.exit("docs/library.md is old. Run tools/library-reference.py ROOK")
