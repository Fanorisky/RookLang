#!/usr/bin/env python3
"""Check registry/index.json and install every release that BASE does not have."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
INDEX = ROOT / "registry/index.json"
FIELDS = ("name", "version", "description", "source", "commit", "integrity")
PINNED = ("source", "commit", "integrity")


def precedence(version):
    core, _, pre = version.partition("+")[0].partition("-")
    ids = [(0, int(part), "") if part.isdigit() else (1, 0, part) for part in pre.split(".")]
    return [int(part) for part in core.split(".")], not pre, ids


def releases(text):
    found = {}
    for item in json.loads(text)["releases"]:
        key = item["name"], item["version"]
        if key in found:
            sys.exit(f"{key[0]}@{key[1]}: listed twice")
        found[key] = item
    return found


def check_records(current, base):
    errors = []
    modules = {path.stem for path in (ROOT / "lib").glob("*.rook")}
    for (name, version), item in current.items():
        label = f"{name}@{version}"
        unknown = set(item) - {*FIELDS, "native"}
        if unknown:
            errors.append(f"{label}: unknown fields {', '.join(sorted(unknown))}")
        if any(not isinstance(item.get(field), str) for field in FIELDS):
            errors.append(f"{label}: every release needs {', '.join(FIELDS)}")
        if item.get("native", True) is not True:
            errors.append(f"{label}: set native to true or leave it out")
        if not re.fullmatch(r"[a-z][a-z0-9_]*", name) or name in modules:
            errors.append(f"{label}: use a lowercase name that no standard module has")
    for key, item in base.items():
        if key not in current:
            errors.append(f"{key[0]}@{key[1]}: a published release cannot be removed")
        elif any(current[key].get(field) != item[field] for field in PINNED):
            errors.append(f"{key[0]}@{key[1]}: a published release cannot change")
    if not errors and list(current) != sorted(current, key=lambda key: (key[0], precedence(key[1]))):
        errors.append("sort releases by name, then from the oldest version to the newest")
    return errors


def install(rook, item):
    with tempfile.TemporaryDirectory(prefix="rook-registry-") as raw:
        work = Path(raw)
        env = {**os.environ, "ROOK_REGISTRY": str(INDEX), "ROOK_PKG_CACHE": str(work / "cache")}

        def run(*args, cwd):
            result = subprocess.run([rook, *args], cwd=cwd, env=env, text=True,
                                    capture_output=True, timeout=300)
            return result.stderr.strip() or "failed" if result.returncode else ""

        error = run("new", "registry_check", cwd=work) or run(
            "add", f"registry:{item['name']}@{item['version']}", "--as", "candidate",
            cwd=work / "registry_check")
        if error:
            return error
        manifest = next(work.glob(f"cache/store/*/{item['commit']}/pkg/rook.json"))
        native = bool(json.loads(manifest.read_text(encoding="utf-8")).get("native"))
        if native != item.get("native", False):
            return 'set "native": true' if native else 'remove "native"'
        return ""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rook", required=True, type=Path)
    parser.add_argument("--base", help="Git revision with the published registry")
    args = parser.parse_args()

    base = {}
    if args.base:
        base = releases(subprocess.check_output(
            ["git", "show", f"{args.base}:registry/index.json"], cwd=ROOT, text=True))
    current = releases(INDEX.read_text(encoding="utf-8"))
    errors = check_records(current, base)
    if not errors:
        for key, item in current.items():
            if key in base:
                continue
            error = install(args.rook.resolve(), item)
            print(f"{key[0]}@{key[1]}: {error or 'ok'}", flush=True)
            if error:
                errors.append(f"{key[0]}@{key[1]} failed")
    if errors:
        sys.exit("\n".join(errors))
    print(f"{len(current)} releases, {len(current.keys() - base.keys())} new")


if __name__ == "__main__":
    main()
