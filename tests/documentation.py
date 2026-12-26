"""Check Markdown links and assets, then execute all Rook examples with the SDK."""
from functools import lru_cache
from html.parser import HTMLParser
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from urllib.parse import unquote, urlsplit

repo = Path(__file__).resolve().parents[1]
rook = Path(sys.argv[1]).resolve()
docs = sorted(repo.glob("*.md")) + sorted((repo / "docs").rglob("*.md"))
fence = re.compile(r"^```([^\n]*)\n(.*?)^```[ \t]*$", re.M | re.S)


class References(HTMLParser):
    """GitHub READMEs also use HTML for logo sizes and image alignment."""

    def __init__(self):
        super().__init__()
        self.urls = []

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if tag == "img" and "alt" not in attributes:
            raise AssertionError(f"image without alt text on line {self.getpos()[0]}")
        for key in ("src", "href"):
            if key in attributes:
                self.urls.append(attributes[key])
        if "srcset" in attributes:
            self.urls.extend(item.split()[0] for item in attributes["srcset"].split(","))


@lru_cache(None)
def anchors(path):
    text = fence.sub("", path.read_text(encoding="utf-8"))
    titles = re.findall(r"^#{1,6}\s+(.+)$", text, re.M)
    titles += re.findall(r"<h[1-6][^>]*>(.*?)</h[1-6]>", text, re.I)
    return {re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-") for title in titles}


def check_links(doc, text):
    prose = fence.sub(lambda m: "\n" * m[0].count("\n"), text)
    prose = re.sub(r"`[^`\n]*`", "", prose)
    refs = References()
    refs.feed(prose)
    refs.close()
    refs.urls.extend(re.findall(r"\]\(([^)\s]+)\)", prose))
    for url in refs.urls:
        parts = urlsplit(url)
        if parts.scheme in ("http", "https", "mailto"):
            continue
        target = (doc.parent / unquote(parts.path)).resolve() if parts.path else doc
        if not target.is_relative_to(repo) or not target.exists():
            raise AssertionError(f"broken local link in {doc}: {url}")
        if parts.fragment and target.suffix == ".md" and unquote(parts.fragment) not in anchors(target):
            raise AssertionError(f"missing section in {doc}: {url}")
    return len(refs.urls)


def execute_example(doc, line, code, folder):
    source = folder / f"{doc.stem}-{line}.rook"
    source.write_text(code, encoding="utf-8")
    if re.search(r"^(?:async )?fn main\(", code, re.M):
        args = ["run", source, "--headless"]
    elif re.search(r'^test "', code, re.M):
        args = ["test", source]
    else:
        raise AssertionError(f"{doc}:{line} needs a runnable main or test")
    result = subprocess.run([rook, *args, "--limit", "1000000"], capture_output=True,
                            text=True, timeout=20)
    if result.returncode:
        raise AssertionError(f"{doc}:{line}\n{result.stdout}\n{result.stderr}")


with tempfile.TemporaryDirectory(prefix="rook docs ") as tmp:
    count = links = 0
    for doc in docs:
        text = doc.read_text(encoding="utf-8")
        links += check_links(doc, text)
        # Blocks with a file name form one project per guide. In "sync:src/main.rook", the project
        # uses the package examples/sync. The blocks "output" and "expand" hold what Rook prints.
        projects = {}
        for package, name, code in re.findall(r"^```\w+ \[(?:(\w+):)?([\w./]+)\]\n(.*?)^```", text, re.M | re.S):
            projects.setdefault(package, {})[name] = code
        for package, files in projects.items():
            project = Path(tmp) / (doc.stem + package)
            uses = {}
            if package:
                shutil.copytree(repo / "examples" / package, Path(tmp) / package)
                uses = {package: "../" + package}
            printed = {name: files.pop(name) for name in ("output", "expand") if name in files}
            for name, code in files.items():
                (project / name).parent.mkdir(parents=True, exist_ok=True)
                (project / name).write_bytes(code.encode())
            entry = {"name": "guide", "entry": "src/main.rook", "dependencies": uses}
            (project / "rook.json").write_text(json.dumps(entry))
            commands = [("run", printed["output"])]
            if "expand" in printed:
                commands.append(("expand", printed["expand"]))
            commands += [("test " + name, None) for name in files if name.startswith("tests/")]
            for command, expected in commands:
                result = subprocess.run([rook, *command.split()], cwd=project, capture_output=True,
                                        text=True, timeout=20)
                if result.returncode or expected not in (None, result.stdout):
                    raise AssertionError(f"{doc}: {package} {command}\n{result.stdout}\n{result.stderr}")
            count += sum(name.endswith(".rook") for name in files)
        for block in fence.finditer(text):
            if block[1].strip() == "rook":
                line = text[:block.start()].count("\n") + 2
                execute_example(doc, line, block[2], Path(tmp))
                count += 1
    if not count:
        raise AssertionError("no Rook code blocks found")
    print(f"Checked {links} links and executed {count} examples across {len(docs)} guides")
