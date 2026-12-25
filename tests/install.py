#!/usr/bin/env python3
"""Install, update and roll back SDK archives from a local release server.

Usage: install.py BUILD INSTALLER PRODUCT
INSTALLER is the path of install.sh and install.ps1 without the suffix.
"""
import functools
import hashlib
import http.server
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import zipfile

build, installer, product = Path(sys.argv[1]).resolve(), sys.argv[2], sys.argv[3]
windows = os.name == "nt"
exe = ".exe" if windows else ""
newest = "9.0.0"


class Server(http.server.SimpleHTTPRequestHandler):
    def do_HEAD(self):
        if self.path == "/latest":
            self.send_response(302)
            self.send_header("Location", f"/tag/v{newest}")
            self.end_headers()
        elif self.path.startswith("/tag/"):
            self.send_response(200)
            self.end_headers()
        else:
            super().do_HEAD()

    def log_message(self, *args):
        pass


def publish(site, sdk, version):
    kind = "windows" if windows else "linux"
    name = f"{product}-{version}-{kind}-x86_64"
    folder = site / f"download/v{version}"
    folder.mkdir(parents=True)
    if windows:
        archive = folder / f"{name}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_STORED, strict_timestamps=False) as out:
            for path in sdk.rglob("*"):
                out.write(path, Path(name) / path.relative_to(sdk))
        sums = folder / f"{product}-{version}-windows-SHA256SUMS.txt"
    else:
        archive = folder / f"{name}.tar.gz"
        with tarfile.open(archive, "w:gz", compresslevel=1) as out:
            out.add(sdk, name)
        sums = folder / f"{product}-{version}-SHA256SUMS.txt"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    sums.write_bytes(f"{digest}  {archive.name}\n".encode())
    return sums


with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp:
    temp = Path(temp)
    sdk, site, home, root = temp / "sdk", temp / "site", temp / "a home", temp / "a home/sdk"
    home.mkdir()
    subprocess.run(["cmake", "--install", build, "--prefix", sdk, "--strip"], check=True,
                   stdout=subprocess.DEVNULL)
    for path in [*sdk.glob("lib*/**/*.a"), sdk / "include"]:
        shutil.rmtree(path) if path.is_dir() else path.unlink()
    lines = subprocess.run([sdk / f"bin/rook{exe}", "--version"], check=True, capture_output=True,
                           text=True).stdout.splitlines()
    present = lines[0].split()[1] if product == "rook" else lines[1].split()[-1]
    publish(site, sdk, present)
    publish(site, sdk, newest)
    broken = publish(site, sdk, "8.0.0")
    broken.write_text("0" * 64 + broken.read_text()[64:])

    server = http.server.ThreadingHTTPServer(
        ("127.0.0.1", 0), functools.partial(Server, directory=site))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    env = {**os.environ, "ROOK_RELEASES": f"http://127.0.0.1:{server.server_port}",
           "no_proxy": "127.0.0.1", "NO_PROXY": "127.0.0.1"}
    env.pop("ROOK_HOME", None)
    env.pop("CI", None)
    if not windows:
        env |= {"HOME": str(home), "SHELL": "/bin/bash"}

    def run(*command, code=0, **options):
        p = subprocess.run([str(item) for item in command], env=env, text=True,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options)
        assert (p.returncode == 0) == (code == 0), p.stdout
        return p.stdout

    def install(*args, code=0):
        if windows:
            args = [a.replace("--no-path", "-NoPath").replace("--", "-") for a in args]
            return run("powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                       installer + ".ps1", "-Dir", root, *args, code=code)
        return run("sh", installer + ".sh", "--dir", root, *args, code=code)

    def installed():
        return sorted(path.name for path in (root / "versions").iterdir())

    rook = root / f"current/bin/rook{exe}"
    assert "checksum" in install("--version", "8.0.0", "--no-path", code=1)
    assert not rook.exists() and installed() == []
    install("--version", "7.0.0", "--no-path", code=1)
    install("--version", "../1.2.3", "--no-path", code=1)
    assert installed() == []

    install("--version", present, "--no-path")
    assert installed() == [present]
    run(rook, "new", home / "app")
    assert "Hello, Rook!" in run(rook, "run", home / "app")
    check = run(rook, "upgrade", "--check")
    assert newest in check and present in check, check
    assert installed() == [present]
    run(rook, "upgrade", "--version", "8.0.0", code=1)
    assert installed() == [present] and "Hello" in run(rook, "run", home / "app")
    run(rook, "upgrade")
    assert installed() == sorted([present, newest])
    assert os.path.realpath(rook.parent.parent) == os.path.realpath(root / "versions" / newest)
    run(root / f"versions/{present}/bin/rook{exe}", "upgrade", "--version", present)
    assert os.path.realpath(rook.parent.parent) == os.path.realpath(root / "versions" / present)
    assert "Hello, Rook!" in run(rook, "run", home / "app")
    run(rook, "upgrade", "--nonsense", code=1)
    assert "installer" in run(sdk / f"bin/rook{exe}", "upgrade", code=1)

    if not windows:
        import pty

        def tty(*command):
            main, side = pty.openpty()
            p = subprocess.Popen([str(item) for item in command], env=env, stdout=side, stderr=side)
            os.close(side)
            text = b""
            while True:
                try:
                    part = os.read(main, 4096)
                except OSError:
                    break
                if not part:
                    break
                text += part
            os.close(main)
            assert p.wait() == 0, text
            return text.decode()

        news = f"{newest} is available"
        (root / "checked").touch()
        assert news in tty(rook, "check", home / "app")
        assert news not in run(rook, "check", home / "app")
        run(rook, "upgrade", "--notify", "off")
        assert news not in tty(rook, "check", home / "app")
        run(rook, "upgrade", "--notify", "on")
        # A check in the background runs once a day.
        (root / "latest").unlink()
        tty(rook, "check", home / "app")
        time.sleep(1)
        assert not (root / "latest").exists()
        (root / "checked").unlink()
        tty(rook, "check", home / "app")
        for _ in range(100):
            if (root / "latest").exists():
                break
            time.sleep(0.1)
        assert (root / "latest").read_text() == newest + "\n"

        output = run("sh", installer + ".sh", "--version", present, "--force")
        folder = home / f".{product}"
        profile = (home / ".bashrc").read_text()
        assert str(folder / "current/bin") in profile and str(folder) in output
        run("sh", installer + ".sh", "--version", present, "--force")
        assert (home / ".bashrc").read_text() == profile
        found = run("bash", "-c", f". '{home}/.bashrc'; command -v rook")
        assert found.strip() == str(folder / "current/bin/rook"), found
    server.shutdown()
print("installer checks passed")
