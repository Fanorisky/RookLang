"""Compile and execute every Rook block in the user guides."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
rook = Path(sys.argv[1]).resolve()
assets = repo / "examples/moonkeep/assets"
docs = [repo / "README.md", repo / "CHANGELOG.md", *sorted((repo / "docs").glob("*.md"))]
if (repo / "BUILD.md").is_file():
    docs.append(repo / "BUILD.md")
with tempfile.TemporaryDirectory(prefix="rook docs ") as tmp:
    count = 0
    for doc in docs:
        text = doc.read_text(encoding="utf-8")
        for link in re.findall(r"\]\(([^)\s]+)\)", text):
            if not link.startswith(("https://", "http://", "#")):
                target = doc.parent / link.partition("#")[0]
                if not target.exists():
                    raise AssertionError(f"broken local link in {doc}: {link}")
        for block in re.finditer(r"^```rook\n(.*?)^```$", text, re.M | re.S):
            line = text[:block.start()].count("\n") + 2
            code = block[1]
            source = Path(tmp) / f"{doc.stem}-{line}.rook"
            source.write_text(code, encoding="utf-8")
            if re.search(r"^fn main\(", code, re.M):
                args = ["run", source, "--headless"]
            elif re.search(r'^test "', code, re.M):
                args = ["test", source]
            else:
                raise AssertionError(f"{doc}:{line} needs a runnable main or test")
            result = subprocess.run([rook, *args, "--frames", "3", "--limit", "1000000",
                                     "--assets", assets], capture_output=True, text=True, timeout=20)
            if result.returncode:
                raise AssertionError(f"{doc}:{line}\n{result.stdout}\n{result.stderr}")
            count += 1
    if not count:
        raise AssertionError("no Rook code blocks found")
    print(f"Executed {count} code blocks across {len(docs)} guides")
