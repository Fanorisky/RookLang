"""Exercise the package boundary via the CLI, without core-private headers."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

rook, vm = map(Path, sys.argv[1:])


def run(*args, error=None, cwd=None, env=None):
    p = subprocess.run(args, cwd=cwd, capture_output=True, encoding="utf-8", timeout=120, env=env)
    details = f"{args}: {p.returncode}\n{p.stdout}\n{p.stderr}"
    if error is None:
        assert p.returncode == 0, details
    else:
        assert p.returncode and error in p.stdout + p.stderr, details
    return p.stdout.strip()


with tempfile.TemporaryDirectory(prefix="rook plugins ") as tmp:
    root = Path(tmp)
    cache = root / "cache"
    os.environ["ROOK_PKG_CACHE"] = str(cache)
    os.environ.pop("ROOK_HOME", None)
    host = run(rook, "host-target")
    pkg = root / "sample"
    manifest = pkg / "rook.json"
    run(rook, "new", pkg, "--plugin")
    spec = json.loads(manifest.read_text())
    component = spec["native"][0]
    assert component["targets"] == [host]

    def declare(*items):
        manifest.write_text(json.dumps(dict(spec, native=items)))

    consumer = pkg / "example.rook"
    consumer.write_text("import lib as api\nfn main() { print(api.answer()) }\n")
    target = root / "stage"
    staging = [rook, "stage-plugins", consumer, "--target", host, "-o", target]
    run(rook, "check", pkg, "--offline")
    run(rook, "package", "verify", pkg, "--offline")
    run(rook, "check", pkg, "--target", "unknown-platform-libc", error="unsupported target")
    run(rook, "check", pkg, "--target", "armv7-android-bionic28", error="unsupported target")
    run(rook, "run", consumer, error="--trust-plugins")
    run(rook, "test", pkg, error="--trust-plugins")
    run(rook, "bundle", consumer, "-o", root / "untrusted", error="--trust-plugins")
    run(*staging, error="--trust-plugins")
    assert not target.exists() and not (cache / "native").exists()

    # Native compilation is unnecessary for admission and RBC emission.
    rbc = root / "example.rbc"
    run(rook, "build", consumer, "-o", rbc)
    run(vm, rbc, error="missing plugin export")
    run(rook, "install", "--offline", cwd=pkg)
    lock = json.loads((pkg / "rook.lock").read_text())
    assert "sample" in lock["native"]
    flags = ["--trust-plugins", "--offline", "--frozen"]
    run(rook, "test", pkg, *flags)
    assert run(rook, "run", consumer, *flags) == "42"
    dyn = next((cache / "native").glob("*/artifacts/sample.*"))
    run(vm, rbc, "--plugin", dyn, error="--trust-plugins")
    assert run(vm, rbc, "--trust-plugins", "--plugin", dyn) == "42"
    assert run(rook, "run", rbc, "--plugin", dyn, "--trust-plugins") == "42"
    run(rook, "run", consumer, "--plugin", dyn, *flags, error="standalone source or RBC")
    run(rook, "bundle", consumer, "-o", root / "bundle", *flags)
    assert run(root / "bundle/example") == "42"
    run(*staging, *flags)
    assert (target / "components/sample/plugin.c").exists()
    run(*staging, *flags, error="must be empty")
    (root / "stage-link").symlink_to(root / "unused", target_is_directory=True)
    run(*staging[:-1], root / "stage-link", *flags, error="must be empty")
    run(rook, "stage-plugins", consumer, "--target", host, "-o", pkg / "native/sub",
        *flags, error="outside native sources")
    run(rook, "run", consumer, "--prebuilt", *flags, error="missing pinned prebuilt")

    src = pkg / "native/plugin.c"
    original = src.read_bytes()
    src.write_bytes(original + b"\n")
    run(rook, "run", consumer, *flags, error="--frozen")
    src.write_bytes(original)
    run(rook, "install", "--offline", "--frozen", cwd=pkg)
    copy = pkg / "native" / dyn.name
    shutil.copyfile(dyn, copy)
    pin = {"path": copy.name, "integrity": "sha256:" + hashlib.sha256(copy.read_bytes()).hexdigest()}
    declare(dict(component, prebuilt={host + "/dynamic": pin}))
    # A pinned dynamic binary can run on a host without a compiler.
    missing = dict(os.environ, CC="/missing/cc", CXX="/missing/cxx")
    assert run(rook, "run", consumer, "--trust-plugins", "--prebuilt", env=missing) == "42"
    copy.write_bytes(b"changed")
    run(rook, "check", pkg, error="integrity mismatch")
    copy.unlink()
    archive = pkg / "native/sample.a"
    shutil.copyfile(next((cache / "native").glob("*/artifacts/sample.a")), archive)
    static_pin = {"path": archive.name, "integrity": "sha256:" + hashlib.sha256(archive.read_bytes()).hexdigest()}
    declare(dict(component, prebuilt={host + "/static": static_pin}))
    run(rook, "build", consumer, "--native", "--trust-plugins", "--prebuilt",
        "-o", root / "prebuilt")
    assert run(root / "prebuilt") == "42"
    archive.unlink()
    declare(component)
    dyn.write_bytes(b"changed")
    run(rook, "run", consumer, *flags, error="native cache integrity mismatch")
    shutil.rmtree(cache / "native")

    for edit, error in [
        ({"id": "bad.id"}, "invalid id"),
        ({"abi": "2.0"}, "unsupported ABI"),
        ({"root": "../sample/native"}, "Unsafe"),
        ({"sources": ["../plugin.c"]}, "Unsafe"),
        ({"sources": ["bad$path.c"]}, "Unsafe"),
        ({"defines": ["BAD=1)"]}, "expected macro"),
        ({"defines": ["PUBLIC"]}, "expected macro"),
        ({"defines": ["SAME=1", "SAME=0"]}, "expected macro"),
        ({"linkage": ["unknown"]}, "unknown linkage"),
        ({"linkage": ["dynamic", "dynamic"]}, "duplicate"),
        ({"build": "echo forbidden"}, "unknown field"),
        ({"requires": {"absent": "1.2.3"}}, "requires native plugin"),
        ({"requires": {"sample": "1.0.0"}}, "cycle"),
        ({"prebuilt": {host + "/static": pin}}, "invalid prebuilt file"),
        ({"vendor": {"dep": {"path": "lib", "version": "1.0.0"}}}, "missing integrity"),
    ]:
        declare(dict(component, **edit))
        run(rook, "check", pkg, error=error)
    declare(component, component)
    run(rook, "check", pkg, error="duplicate id")
    declare(component)
    link = pkg / "native/unlisted-link"
    link.symlink_to(src)
    run(rook, "check", pkg, error="RPKG003")
    link.unlink()
    declare(dict(component, targets=["aarch64-android-bionic28"]))
    cross = root / "cross"
    run(rook, "stage-plugins", consumer, "--target", "aarch64-android-bionic28",
        "-o", cross, "--trust-plugins")
    run("cmake", "-S", cross, "-B", root / "wrong-target", "-G", "Ninja",
        error="Expected plugin toolchain for aarch64-android-bionic28")

    if os.name != "nt":
        # A platform tool gets the sources, but only of trusted plugins.
        tools = root / "tools"
        tools.mkdir()
        tool = tools / "rook-platform-fake"
        tool.write_text("""#!/usr/bin/env python3
import json, pathlib, sys
stage = pathlib.Path(sys.argv[2])
project = json.loads((stage / "project.json").read_text())
sources = [str(path.relative_to(stage)) for path in stage.rglob("*") if path.is_file()]
print(json.dumps([project["plugins"], project["components"], project["native"],
                  project["optimize"], sorted(sources)]))
""")
        tool.chmod(0o755)
        os.environ["ROOK_PLATFORM_TOOLS"] = str(tools)
        fake = [rook, "build", consumer, "--target", "fake"]
        assert json.loads(run(*fake)) == [["sample"], {}, False, "-O2",
                                          ["game.rbc", "project.json"]]
        names, components, native, optimize, files = json.loads(
            run(*fake, "--native", "-O3", "--trust-plugins"))
        assert names == ["sample"] and native and optimize == "-O3"
        assert components["sample"]["targets"] == ["aarch64-android-bionic28"]
        assert components["sample"]["sources"] == ["plugin.c"]
        assert {"game.c", "plugins/rook_static_plugins.h",
                "plugins/components/sample/plugin.c"} <= set(files)
        assert "game.c" in run(rook, "run", consumer, "--target", "fake", "--native",
                               "--trust-plugins")
        run(rook, "run", consumer, "--target", "fake", "--native", "--watch",
            error="leave out --native")
        run(*fake, "--native", "--lto", error="not supported")
        run(*fake, "--prebuilt", error="not supported")
        run(rook, "run", consumer, "--native", error="requires --target")
        del os.environ["ROOK_PLATFORM_TOOLS"]

    # A second component can use C++, even with an id matching an SDK path.
    (pkg / "other").mkdir()
    (pkg / "other/plugin.cpp").write_text(original.decode().replace('"sample"', '"include"')
                                         .replace("ENTRY(sample)", "ENTRY(include)"))
    other = dict(component, id="include", root="other", sources=["plugin.cpp"])
    declare(dict(component, requires={"include": "1.0.0"}), other)
    assert run(rook, "run", consumer, "--trust-plugins") == "42"
    run(rook, "build", consumer, "--native", "--trust-plugins", "-o", root / "multi")
    assert run(root / "multi") == "42"
    declare(dict(component, requires={"include": "2.0.0"}), other)
    run(rook, "check", pkg, error="requires native plugin include@2.0.0")
    digest = hashlib.sha256(b"rook-tree-v1\0dep.h\0" + b"1\0x").hexdigest()
    shared = {"version": "1.0.0", "path": "vendor", "integrity": "sha256:" + digest}
    for folder in (pkg / "native/vendor", pkg / "other/vendor"):
        folder.mkdir()
        (folder / "dep.h").write_bytes(b"x")
    declare(dict(component, vendor={"dep": shared}),
            dict(other, vendor={"dep": dict(shared, version="1.0.1")}))
    run(rook, "check", pkg, error="Native dependency conflict")
    declare(dict(component, vendor={"dep": shared}))
    run(rook, "check", pkg)
    (pkg / "native/vendor/dep.h").write_bytes(b"y")
    run(rook, "check", pkg, error="integrity mismatch")
    declare(component)
    bad = root / "bad.rook"
    for binding, error in [
        ('extern plugin "bad-id" { fn f() }', "plugin identifier"),
        ('extern plugin "sample" {}', "expected a plugin function"),
        ('extern plugin "sample" { fn f(x: Handle<other.DB>) }', "unsupported plugin parameter"),
        ('extern plugin "sample" { fn f() -> Handle<other.DB> }', "invalid plugin name"),
    ]:
        bad.write_text(binding + "\nfn main() {}\n")
        run(rook, "check", bad, error=error)
    bad.write_text('extern plugin "sample" { fn answer() -> Float }\nfn main() { print(answer()) }')
    run(rook, "run", bad, "--trust-plugins", "--plugin",
        next((cache / "native").glob("*/artifacts/sample" + dyn.suffix)), error="signature mismatch")
    consumer.write_text('extern plugin "absent" { fn answer() -> Int }\nfn main() {}')
    run(rook, "check", consumer, error="not declared in this package")
    app = root / "app"
    run(rook, "new", app)
    run(rook, "add", "../sample", "--offline", cwd=app)
    (app / "src/main.rook").write_text("import sample as testlib\nfn main() { print(testlib.answer()) }")
    assert run(rook, "run", *flags, cwd=app) == "42"
    (app / "src/main.rook").write_text('extern plugin "sample" { fn answer() -> Int }\nfn main() {}')
    run(rook, "check", app, error="not declared in this package")
