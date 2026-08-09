"""Offline end-to-end tests for Rook Git-based package management."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOK = Path(sys.argv[1]).resolve()
CASTLEVM = Path(sys.argv[2]).resolve()

GIT_IDENTITY_ENV = {
    "GIT_AUTHOR_NAME": "Rook Test",
    "GIT_AUTHOR_EMAIL": "test@rook.local",
    "GIT_COMMITTER_NAME": "Rook Test",
    "GIT_COMMITTER_EMAIL": "test@rook.local",
    "GIT_CONFIG_NOSYSTEM": "1",
    "GIT_TERMINAL_PROMPT": "0",
}


def remove_tree(path):
    # Git objects are read-only, and Windows refuses to delete read-only files.
    for folder, _, files in os.walk(path):
        for name in files:
            os.chmod(os.path.join(folder, name), 0o600)
    shutil.rmtree(path)


def git_cmd(args, cwd, env_extra=None):
    env = os.environ.copy()
    env.update(GIT_IDENTITY_ENV)
    if env_extra:
        env.update(env_extra)
    cmd = ["git", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false",
           "-c", "init.defaultBranch=main", *map(str, args)]
    p = subprocess.run(cmd, cwd=str(cwd), env=env, capture_output=True, encoding="utf-8", timeout=30)
    if p.returncode != 0:
        raise AssertionError(f"git {args} failed ({p.returncode}):\n{p.stdout}\n{p.stderr}")
    return p.stdout.strip()


class GitHost:
    """Local offline GitHub fixture host backed by bare Git repositories."""

    def __init__(self, root: Path):
        self.root = root
        self.root.mkdir(parents=True, exist_ok=True)
        self._scratch = root / "_work"
        self._scratch.mkdir(parents=True, exist_ok=True)
        self._counter = 0

    @property
    def base_url(self) -> str:
        return self.root.as_uri()

    def bare_path(self, owner: str, repo: str) -> Path:
        bare = self.root / owner / f"{repo}.git"
        if not bare.exists():
            bare.parent.mkdir(parents=True, exist_ok=True)
            git_cmd(["init", "--bare", bare], cwd=self.root)
        return bare

    def publish_dir(self, owner: str, repo: str, src_dir: Path, tag=None,
                    annotated=False, branch="main", force_tag=False) -> str:
        bare = self.bare_path(owner, repo)
        self._counter += 1
        work = self._scratch / f"stage_{self._counter}"
        shutil.copytree(src_dir, work)
        if (work / ".git").exists():
            remove_tree(work / ".git")
        git_cmd(["init"], cwd=work)
        git_cmd(["add", "-A"], cwd=work)
        git_cmd(["commit", "-m", f"Publish {owner}/{repo} {tag or branch}"], cwd=work)
        sha = git_cmd(["rev-parse", "HEAD"], cwd=work)
        git_cmd(["push", "--force", bare, f"HEAD:refs/heads/{branch}"], cwd=work)
        if tag:
            tag_args = ["tag"]
            if force_tag:
                tag_args.append("-f")
            if annotated:
                tag_args.extend(["-a", tag, "-m", f"Release {tag}"])
            else:
                tag_args.append(tag)
            git_cmd(tag_args, cwd=work)
            push_args = ["push"]
            if force_tag:
                push_args.append("--force")
            push_args.extend([bare, f"refs/tags/{tag}:refs/tags/{tag}"])
            git_cmd(push_args, cwd=work)
        return sha

    def publish_files(self, owner: str, repo: str, files: dict, tag="v1.0.0",
                      annotated=False, branch="main", force_tag=False) -> str:
        self._counter += 1
        src = self._scratch / f"files_{self._counter}"
        src.mkdir(parents=True, exist_ok=True)
        for rel, content in files.items():
            target = src / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
        return self.publish_dir(owner, repo, src, tag=tag, annotated=annotated,
                                branch=branch, force_tag=force_tag)

    def publish_followup_commit(self, owner: str, repo: str, files: dict,
                                parent_branch="main", tag=None, force_tag=False) -> str:
        """Create a commit whose parent is the current tip of parent_branch."""
        bare = self.bare_path(owner, repo)
        self._counter += 1
        work = self._scratch / f"clone_{self._counter}"
        git_cmd(["clone", bare, work], cwd=self._scratch)
        git_cmd(["checkout", parent_branch], cwd=work)
        for item in list(work.iterdir()):
            if item.name == ".git":
                continue
            if item.is_dir():
                remove_tree(item)
            else:
                item.unlink()
        for rel, content in files.items():
            target = work / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
        git_cmd(["add", "-A"], cwd=work)
        git_cmd(["commit", "-m", "Followup commit"], cwd=work)
        sha = git_cmd(["rev-parse", "HEAD"], cwd=work)
        git_cmd(["push", bare, f"HEAD:refs/heads/{parent_branch}"], cwd=work)
        if tag:
            git_cmd(["tag", *(["-f"] if force_tag else []), tag], cwd=work)
            git_cmd(["push", *(["--force"] if force_tag else []), bare,
                     f"refs/tags/{tag}:refs/tags/{tag}"], cwd=work)
        return sha

    def publish_special_index_entry(self, owner: str, repo: str, files: dict,
                                    mode: str, object_sha: str, entry_path: str,
                                    tag="v1.0.0") -> str:
        """Publish a commit containing a raw index mode (120000 symlink or 160000 gitlink)."""
        bare = self.bare_path(owner, repo)
        self._counter += 1
        work = self._scratch / f"special_{self._counter}"
        work.mkdir(parents=True, exist_ok=True)
        git_cmd(["init"], cwd=work)
        for rel, content in files.items():
            target = work / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
        git_cmd(["add", "-A"], cwd=work)
        if mode == "120000":
            blob = subprocess.run(
                ["git", "hash-object", "-w", "--stdin"],
                cwd=str(work), input="../outside.rook", text=True,
                capture_output=True, check=True,
            ).stdout.strip()
            object_sha = blob
        git_cmd(["update-index", "--add", "--cacheinfo", f"{mode},{object_sha},{entry_path}"],
                cwd=work)
        tree_sha = git_cmd(["write-tree"], cwd=work)
        commit_sha = git_cmd(["commit-tree", tree_sha, "-m", f"Special mode {mode}"], cwd=work)
        git_cmd(["update-ref", "refs/heads/main", commit_sha], cwd=work)
        git_cmd(["tag", tag, commit_sha], cwd=work)
        git_cmd(["push", bare, "refs/heads/main:refs/heads/main",
                 f"refs/tags/{tag}:refs/tags/{tag}"], cwd=work)
        return commit_sha


class Sandbox:
    """Isolated environment with its own ROOK_GITHUB_BASE and ROOK_PKG_CACHE."""

    def __init__(self, tmp: Path):
        self.tmp = tmp
        self.host = GitHost(tmp / "github")
        self.cache = tmp / "cache"
        self.cache.mkdir(parents=True, exist_ok=True)
        self.home = tmp / "home"
        self.home.mkdir(parents=True, exist_ok=True)
        self.work = tmp / "work"
        self.work.mkdir(parents=True, exist_ok=True)

    def env(self, extra=None):
        e = os.environ.copy()
        e.update(GIT_IDENTITY_ENV)
        e["HOME"] = str(self.home)
        e["ROOK_GITHUB_BASE"] = self.host.base_url
        e["ROOK_PKG_CACHE"] = str(self.cache)
        if extra:
            e.update(extra)
        return e

    def rook(self, *args, cwd=None, expect_ok=True, env_extra=None, timeout=120):
        run_cwd = cwd or self.work
        p = subprocess.run(
            [str(ROOK), *map(str, args)],
            cwd=str(run_cwd),
            env=self.env(env_extra),
            capture_output=True,
            encoding="utf-8",
            timeout=timeout,
        )
        if expect_ok and p.returncode != 0:
            raise AssertionError(
                f"rook {args} failed unexpectedly ({p.returncode}) in {run_cwd}:\n"
                f"STDOUT:\n{p.stdout}\nSTDERR:\n{p.stderr}"
            )
        if not expect_ok and p.returncode == 0:
            raise AssertionError(
                f"rook {args} succeeded unexpectedly in {run_cwd}:\n"
                f"STDOUT:\n{p.stdout}\nSTDERR:\n{p.stderr}"
            )
        return p

    def exec_bin(self, binary, *args, cwd=None, expect_ok=True):
        run_cwd = cwd or self.work
        p = subprocess.run(
            [str(binary), *map(str, args)],
            cwd=str(run_cwd),
            env=self.env(),
            capture_output=True,
            encoding="utf-8",
            timeout=60,
        )
        if expect_ok and p.returncode != 0:
            raise AssertionError(
                f"{binary} {args} failed ({p.returncode}):\n{p.stdout}\n{p.stderr}"
            )
        return p


def make_lib_manifest(name, version="1.0.0", entry="src/lib.rook", deps=None,
                      pkg_type="library", rook_req=None):
    data = {
        "name": name,
        "entry": entry,
        "dependencies": deps or {},
    }
    if version is not None:
        data["version"] = version
    if pkg_type is not None:
        data["type"] = pkg_type
    if rook_req is not None:
        data["rook"] = rook_req
    return json.dumps(data, indent=2) + "\n"


def assert_err_code(proc, code: str, *substrings: str):
    combined = proc.stderr + "\n" + proc.stdout
    if code not in proc.stderr:
        raise AssertionError(f"Expected error code {code} in stderr, got:\n{combined}")
    for sub in substrings:
        if sub.lower() not in combined.lower():
            raise AssertionError(f"Expected '{sub}' in diagnostic output, got:\n{combined}")


def scenario_01_valid_library_lifecycle():
    with tempfile.TemporaryDirectory(prefix="rook_s01_") as raw:
        sb = Sandbox(Path(raw))
        # Author library via `rook new rook-noise --lib`
        sb.rook("new", "rook-noise", "--lib")
        lib_dir = sb.work / "rook-noise"
        manifest = json.loads((lib_dir / "rook.json").read_text(encoding="utf-8"))
        assert manifest["name"] == "noise", manifest
        assert manifest["type"] == "library", manifest
        assert manifest["version"] == "1.0.0", manifest
        assert manifest["entry"] == "src/lib.rook", manifest

        # Default template passes `rook test` and `rook package verify`
        sb.rook("test", cwd=lib_dir)
        sb.rook("package", "verify", cwd=lib_dir)

        # Add internal module + public API and re-verify
        (lib_dir / "src/kernel.rook").write_text(
            "namespace kernel\nfn mix(x: Int) -> Int { return x * 7 + 3 }\n",
            encoding="utf-8",
        )
        (lib_dir / "src/lib.rook").write_text(
            "namespace noise\nimport kernel\n"
            "fn sample(x: Int) -> Int { return kernel.mix(x) }\n"
            'test "sample check" { assert(sample(5) == 38, "sample") }\n',
            encoding="utf-8",
        )
        sb.rook("test", cwd=lib_dir)
        sb.rook("package", "verify", cwd=lib_dir)
        sha_v1 = sb.host.publish_dir("Fanorisky", "rook-noise", lib_dir, tag="v1.0.0", annotated=True)

        # Test all install forms: default, @v1.0.0, @^1.0.0, --as alias, @sha40, https URL
        cases = [
            ("app_default", ["add", "Fanorisky/rook-noise"], "noise", "noise.sample(5)"),
            ("app_tag", ["add", "Fanorisky/rook-noise@v1.0.0"], "noise", "noise.sample(5)"),
            ("app_caret", ["add", "Fanorisky/rook-noise@^1.0.0"], "noise", "noise.sample(5)"),
            ("app_alias", ["add", "github:Fanorisky/rook-noise@^1.0.0", "--as", "sfx"], "sfx", "sfx.sample(5)"),
            ("app_sha", ["add", f"Fanorisky/rook-noise@{sha_v1}"], "noise", "noise.sample(5)"),
            ("app_https", ["add", "https://github.com/Fanorisky/rook-noise.git@v1.0.0"], "noise", "noise.sample(5)"),
        ]
        for app_name, add_args, imp_name, expr in cases:
            sb.rook("new", app_name)
            app_dir = sb.work / app_name
            sb.rook(*add_args, cwd=app_dir)
            assert (app_dir / "rook.lock").is_file(), f"missing rook.lock in {app_name}"
            lock = json.loads((app_dir / "rook.lock").read_text(encoding="utf-8"))
            assert lock["lockfileVersion"] == 1
            assert sha_v1 in json.dumps(lock)
            assert "sha256:" in json.dumps(lock)
            listed = sb.rook("list", cwd=app_dir).stdout
            assert imp_name in listed, listed
            (app_dir / "src/main.rook").write_text(
                f"import {imp_name}\nfn main() {{ print({expr}) }}\n",
                encoding="utf-8",
            )
            sb.rook("check", cwd=app_dir)
            out = sb.rook("run", cwd=app_dir).stdout
            assert out == "38\n", f"{app_name}: got {out!r}"

        # Dependency edits must leave all other manifest fields alone
        meta_dir = sb.work / "app_metadata"
        sb.rook("new", "app_metadata")
        meta_path = meta_dir / "rook.json"
        original = {
            "homepage": "https://example.com", "license": "MIT",
            **json.loads(meta_path.read_text(encoding="utf-8")),
            "version": "0.1.0", "type": "application", "rook": ">=0.1.0",
            "description": "Suara — demo", "authors": ["Ana", "Budi"],
            "repository": "https://example.com/app",
        }
        text = json.dumps(original, indent=2, ensure_ascii=False) + "\n"
        meta_path.write_bytes(text.encode("utf-8"))
        sb.rook("add", "Fanorisky/rook-noise", cwd=meta_dir)
        added = json.loads(meta_path.read_text(encoding="utf-8"))
        assert list(added) == list(original), added
        assert added.pop("dependencies").keys() == {"noise"}
        assert added == {k: v for k, v in original.items() if k != "dependencies"}
        sb.rook("remove", "noise", cwd=meta_dir)
        assert meta_path.read_bytes() == text.encode("utf-8")

        # Also test `rook remove` removing a Git dependency cleanly
        rm_dir = sb.work / "app_alias"
        sb.rook("remove", "sfx", cwd=rm_dir)
        rm_manifest = json.loads((rm_dir / "rook.json").read_text(encoding="utf-8"))
        assert "sfx" not in rm_manifest.get("dependencies", {}), rm_manifest
        assert sb.rook("list", cwd=rm_dir).stdout.strip() == ""


def scenario_02_ordinary_github_repository():
    with tempfile.TemporaryDirectory(prefix="rook_s02_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "randomuser",
            "python-project",
            {
                "setup.py": "from setuptools import setup\nsetup(name='pyproj')\n",
                "main.py": "print('hello python')\n",
                "README.md": "# Ordinary Python Repository\n",
            },
            tag="v1.0.0",
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()
        p = sb.rook("add", "randomuser/python-project", cwd=app_dir, expect_ok=False)
        assert_err_code(p, "RPKG001", "Not a valid Rook library",
                        "randomuser/python-project", "missing rook.json",
                        "Installation aborted.")
        assert (app_dir / "rook.json").read_bytes() == before
        assert not (app_dir / "rook.lock").exists()


def scenario_03_missing_rook_json_and_untagged():
    with tempfile.TemporaryDirectory(prefix="rook_s03_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files("emptyorg", "notes-only", {"NOTES.txt": "plain text\n"}, tag="v0.1.0")
        sb.host.publish_files(
            "emptyorg",
            "untagged-lib",
            {
                "rook.json": make_lib_manifest("untagged"),
                "src/lib.rook": "fn ok() -> Int { return 1 }\n",
            },
            tag=None,
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()

        p1 = sb.rook("add", "emptyorg/notes-only@v0.1.0", cwd=app_dir, expect_ok=False)
        assert_err_code(p1, "RPKG001", "missing rook.json")

        # Default policy must reject repos with no SemVer tags rather than silently floating on HEAD
        p2 = sb.rook("add", "emptyorg/untagged-lib", cwd=app_dir, expect_ok=False)
        assert_err_code(p2, "RPKG006")

        assert (app_dir / "rook.json").read_bytes() == before
        assert not (app_dir / "rook.lock").exists()


def scenario_04_invalid_manifests():
    with tempfile.TemporaryDirectory(prefix="rook_s04_") as raw:
        sb = Sandbox(Path(raw))
        bad_repos = {
            "malformed-json": "{ \"name\": \"broken\", ",
            "missing-version": make_lib_manifest("noversion", version=None),
            "bad-semver": make_lib_manifest("badver", version="1.0.beta.wrong.99.x"),
            "missing-type": make_lib_manifest("notype", pkg_type=None),
            "app-type": make_lib_manifest("apptype", pkg_type="application"),
            "bad-name": make_lib_manifest("123-invalid-name"),
            "keyword-name": make_lib_manifest("match"),
            "bad-deps-type": json.dumps({
                "name": "baddeps", "version": "1.0.0", "type": "library",
                "entry": "src/lib.rook", "dependencies": ["not-an-object"],
            }),
        }
        for repo_name, manifest_text in bad_repos.items():
            sb.host.publish_files(
                "badmanifest",
                repo_name,
                {"rook.json": manifest_text, "src/lib.rook": "fn f() -> Int { return 1 }\n"},
                tag="v1.0.0",
            )

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()
        for repo_name in bad_repos:
            p = sb.rook("add", f"badmanifest/{repo_name}@v1.0.0", cwd=app_dir, expect_ok=False)
            assert_err_code(p, "RPKG002")
            assert (app_dir / "rook.json").read_bytes() == before

        # `rook package verify` on an application project must also reject with RPKG002
        p_verify = sb.rook("package", "verify", cwd=app_dir, expect_ok=False)
        assert_err_code(p_verify, "RPKG002")


def scenario_05_missing_escaped_entry_symlinks_submodules():
    with tempfile.TemporaryDirectory(prefix="rook_s05_") as raw:
        sb = Sandbox(Path(raw))
        # 5a: Missing entry file
        sb.host.publish_files(
            "badentry",
            "missing-entry",
            {"rook.json": make_lib_manifest("missing_entry", entry="src/does_not_exist.rook")},
            tag="v1.0.0",
        )
        # 5b: Escaped entry path (`../outside.rook`)
        sb.host.publish_files(
            "badentry",
            "escaped-entry",
            {
                "rook.json": make_lib_manifest("escaped_entry", entry="../outside.rook"),
                "src/lib.rook": "fn ok() -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )
        # 5c: Symlink in Git tree (mode 120000)
        sb.host.publish_special_index_entry(
            "badentry",
            "has-symlink",
            {
                "rook.json": make_lib_manifest("has_symlink"),
                "src/lib.rook": "fn ok() -> Int { return 1 }\n",
            },
            mode="120000",
            object_sha="",
            entry_path="src/evil_link.rook",
            tag="v1.0.0",
        )
        # 5d: Submodule / gitlink in Git tree (mode 160000)
        dummy_sha = "0123456789abcdef0123456789abcdef01234567"
        sb.host.publish_special_index_entry(
            "badentry",
            "has-submodule",
            {
                "rook.json": make_lib_manifest("has_submodule"),
                "src/lib.rook": "fn ok() -> Int { return 1 }\n",
            },
            mode="160000",
            object_sha=dummy_sha,
            entry_path="vendor/submod",
            tag="v1.0.0",
        )

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()
        for repo_name in ("missing-entry", "escaped-entry", "has-symlink", "has-submodule"):
            p = sb.rook("add", f"badentry/{repo_name}@v1.0.0", cwd=app_dir, expect_ok=False)
            assert_err_code(p, "RPKG003")
            assert (app_dir / "rook.json").read_bytes() == before
            assert not (app_dir / "rook.lock").exists()


def scenario_06_invalid_source_and_zero_code_execution():
    with tempfile.TemporaryDirectory(prefix="rook_s06_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "badcode",
            "syntax-err",
            {
                "rook.json": make_lib_manifest("syntax_err"),
                "src/lib.rook": "fn broken( -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "badcode",
            "type-err",
            {
                "rook.json": make_lib_manifest("type_err"),
                "src/lib.rook": 'fn wrong() -> Int { return "not an int" }\n',
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "badcode",
            "steal-app-mod",
            {
                "rook.json": make_lib_manifest("steal_app"),
                "src/lib.rook": "import app_secret\nfn leak() -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )
        # Valid library whose main() and test block contain infinite loops + false assertions.
        # Static compiler admission MUST type-check without executing a single instruction!
        side_effect_files = {
            "rook.json": make_lib_manifest("inert_lib"),
            "src/lib.rook": (
                "namespace inert_lib\n"
                "fn safe_value() -> Int { return 77 }\n"
                'fn main() { while true {} assert(false, "main executed during admission") }\n'
                'test "never run on install" { while true {} }\n'
            ),
        }
        inert_local = sb.work / "inert-check"
        inert_local.mkdir()
        for rel, content in side_effect_files.items():
            target = inert_local / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
        # `rook package verify` must also NOT execute main() or tests
        sb.rook("package", "verify", cwd=inert_local, timeout=15)
        sb.host.publish_dir("goodcode", "inert-lib", inert_local, tag="v1.0.0")

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        (app_dir / "src/app_secret.rook").write_text("fn hidden() -> Int { return 9 }\n", encoding="utf-8")
        before = (app_dir / "rook.json").read_bytes()

        for repo_name in ("syntax-err", "type-err", "steal-app-mod"):
            p = sb.rook("add", f"badcode/{repo_name}@v1.0.0", cwd=app_dir, expect_ok=False)
            assert_err_code(p, "RPKG005")
            assert (app_dir / "rook.json").read_bytes() == before
            assert not (app_dir / "rook.lock").exists()

        # Installing inert-lib finishes immediately without executing infinite loops
        sb.rook("add", "goodcode/inert-lib@v1.0.0", cwd=app_dir, timeout=15)
        (app_dir / "src/main.rook").write_text(
            "import inert_lib\nfn main() { print(inert_lib.safe_value()) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "77\n"


def scenario_07_incompatible_rook_version():
    with tempfile.TemporaryDirectory(prefix="rook_s07_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "vercheck",
            "future-lib",
            {
                "rook.json": make_lib_manifest("future_lib", rook_req=">=99.0.0"),
                "src/lib.rook": "fn future() -> Int { return 99 }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "vercheck",
            "compat-lib",
            {
                "rook.json": make_lib_manifest("compat_lib", rook_req=">=0.1.0"),
                "src/lib.rook": "namespace compat_lib\nfn ok() -> Int { return 10 }\n",
            },
            tag="v1.0.0",
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()

        p = sb.rook("add", "vercheck/future-lib@v1.0.0", cwd=app_dir, expect_ok=False)
        assert_err_code(p, "RPKG004")
        assert (app_dir / "rook.json").read_bytes() == before

        sb.rook("add", "vercheck/compat-lib@v1.0.0", cwd=app_dir)
        (app_dir / "src/main.rook").write_text(
            "import compat_lib\nfn main() { print(compat_lib.ok()) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "10\n"


def publish_diamond_graph(host: GitHost):
    """Publish math (v1.0.0, v1.1.0, v1.2.0, v2.0.0), geometry, collision, and physics."""
    for ver, num in [("1.0.0", 100), ("1.1.0", 110), ("1.2.0", 120), ("2.0.0", 200)]:
        host.publish_files(
            "dev",
            "math",
            {
                "rook.json": make_lib_manifest("math", version=ver),
                "src/lib.rook": (
                    "namespace math\n"
                    f"fn version_num() -> Int {{ return {num} }}\n"
                    "fn sum2(a: Int, b: Int) -> Int { return a + b }\n"
                ),
            },
            tag=f"v{ver}",
        )
    host.publish_files(
        "dev",
        "geometry",
        {
            "rook.json": make_lib_manifest("geometry", version="1.0.0"),
            "src/lib.rook": "namespace geometry\nfn area(w: Int, h: Int) -> Int { return w * h }\n",
        },
        tag="v1.0.0",
    )
    host.publish_files(
        "dev",
        "collision",
        {
            "rook.json": make_lib_manifest(
                "collision",
                version="1.0.0",
                deps={
                    "geo": "github:dev/geometry@^1.0.0",
                    "m": "github:dev/math@^1.1.0",
                },
            ),
            "src/lib.rook": (
                "namespace collision\n"
                "import geo\n"
                "import m\n"
                "fn box_score(w: Int, h: Int) -> Int { return geo.area(w, h) + m.version_num() }\n"
            ),
        },
        tag="v1.0.0",
    )
    host.publish_files(
        "dev",
        "physics",
        {
            "rook.json": make_lib_manifest(
                "physics",
                version="2.0.0",
                deps={
                    "math": "github:DEV/MATH@^1.0.0",
                    "collision": "github:dev/collision@^1.0.0",
                },
            ),
            "src/lib.rook": (
                "namespace physics\n"
                "import math\n"
                "import collision\n"
                "fn simulate(w: Int, h: Int) -> Int {\n"
                "    return math.sum2(math.version_num(), collision.box_score(w, h))\n"
                "}\n"
            ),
        },
        tag="v2.0.0",
    )


def scenario_08_valid_transitive_diamond_and_encapsulation():
    with tempfile.TemporaryDirectory(prefix="rook_s08_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)

        sb.rook("new", "mygame")
        app_dir = sb.work / "mygame"
        sb.rook("add", "dev/physics@v2.0.0", cwd=app_dir)

        # Verify single-version deterministic resolution to math 1.2.0 (highest matching ^1.0.0 & ^1.1.0)
        lock = json.loads((app_dir / "rook.lock").read_text(encoding="utf-8"))
        lock_str = json.dumps(lock)
        assert lock_str.count('"github:dev/math"') >= 1
        packages = lock.get("packages", [])
        if isinstance(packages, list):
            math_entries = [p for p in packages if p.get("id") == "github:dev/math"]
            assert len(math_entries) == 1 and math_entries[0].get("version") == "1.2.0", math_entries
        elif isinstance(packages, dict):
            assert packages["github:dev/math"]["version"] == "1.2.0", packages

        tree_out = sb.rook("tree", cwd=app_dir).stdout
        for expected in ("mygame", "physics", "collision", "geometry", "math", "1.2.0"):
            assert expected in tree_out, f"missing {expected} in rook tree:\n{tree_out}"

        # math=120, area(3,4)=12 -> box_score=132 -> simulate=120+132=252
        (app_dir / "src/main.rook").write_text(
            "import physics\nfn main() { print(physics.simulate(3, 4)) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "252\n"

        # Strict encapsulation: mygame did NOT declare `geometry`, so `import geometry` must fail!
        (app_dir / "src/main.rook").write_text(
            "import geometry\nfn main() { print(geometry.area(2, 2)) }\n",
            encoding="utf-8",
        )
        p_encap = sb.rook("check", cwd=app_dir, expect_ok=False)
        assert "not found" in p_encap.stderr.lower(), p_encap.stderr


def scenario_09_invalid_transitive_dependency_atomic_rollback():
    with tempfile.TemporaryDirectory(prefix="rook_s09_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "dev",
            "broken-geometry",
            {
                "rook.json": make_lib_manifest("broken_geometry"),
                "src/lib.rook": 'fn bad() -> Int { return "type error in leaf" }\n',
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "dev",
            "bad-physics",
            {
                "rook.json": make_lib_manifest(
                    "bad_physics",
                    deps={"broken_geometry": "github:dev/broken-geometry@^1.0.0"},
                ),
                "src/lib.rook": "namespace bad_physics\nfn step() -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )

        sb.rook("new", "mygame")
        app_dir = sb.work / "mygame"
        before_json = (app_dir / "rook.json").read_bytes()
        before_entries = sorted(p.name for p in app_dir.iterdir())

        p = sb.rook("add", "dev/bad-physics@v1.0.0", cwd=app_dir, expect_ok=False)
        assert_err_code(p, "RPKG005")
        assert (app_dir / "rook.json").read_bytes() == before_json
        assert not (app_dir / "rook.lock").exists()
        assert sorted(p.name for p in app_dir.iterdir()) == before_entries


def scenario_10_conflicting_version_requirements():
    with tempfile.TemporaryDirectory(prefix="rook_s10_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)
        sb.host.publish_files(
            "dev",
            "pkg-a",
            {
                "rook.json": make_lib_manifest("pkg_a", deps={"math": "github:dev/math@^1.0.0"}),
                "src/lib.rook": "namespace pkg_a\nimport math\nfn a() -> Int { return math.version_num() }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "dev",
            "pkg-b",
            {
                "rook.json": make_lib_manifest("pkg_b", deps={"math": "github:dev/math@^2.0.0"}),
                "src/lib.rook": "namespace pkg_b\nimport math\nfn b() -> Int { return math.version_num() }\n",
            },
            tag="v1.0.0",
        )

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "dev/pkg-a@v1.0.0", cwd=app_dir)
        snap_json = (app_dir / "rook.json").read_bytes()
        snap_lock = (app_dir / "rook.lock").read_bytes()

        p = sb.rook("add", "dev/pkg-b@v1.0.0", cwd=app_dir, expect_ok=False)
        assert_err_code(p, "RPKG007", "dev/math", "^1.0.0", "^2.0.0")
        assert (app_dir / "rook.json").read_bytes() == snap_json
        assert (app_dir / "rook.lock").read_bytes() == snap_lock


def scenario_11_dependency_cycle():
    with tempfile.TemporaryDirectory(prefix="rook_s11_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "dev",
            "cycle-a",
            {
                "rook.json": make_lib_manifest("cycle_a", deps={"cycle_b": "github:dev/cycle-b@^1.0.0"}),
                "src/lib.rook": "namespace cycle_a\nfn a() -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "dev",
            "cycle-b",
            {
                "rook.json": make_lib_manifest("cycle_b", deps={"cycle_a": "github:dev/cycle-a@^1.0.0"}),
                "src/lib.rook": "namespace cycle_b\nfn b() -> Int { return 2 }\n",
            },
            tag="v1.0.0",
        )

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        before = (app_dir / "rook.json").read_bytes()
        p = sb.rook("add", "dev/cycle-a@v1.0.0", cwd=app_dir, expect_ok=False)
        assert_err_code(p, "RPKG008", "cyclic")
        assert (app_dir / "rook.json").read_bytes() == before
        assert not (app_dir / "rook.lock").exists()


def scenario_12_mutable_git_tag_protection_and_update():
    with tempfile.TemporaryDirectory(prefix="rook_s12_") as raw:
        sb = Sandbox(Path(raw))
        sha_a = sb.host.publish_files(
            "dev",
            "mutable-lib",
            {
                "rook.json": make_lib_manifest("mutable_lib", version="1.0.0"),
                "src/lib.rook": "namespace mutable_lib\nfn val() -> Int { return 111 }\n",
            },
            tag="v1.0.0",
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "dev/mutable-lib@^1.0.0", cwd=app_dir)
        (app_dir / "src/main.rook").write_text(
            "import mutable_lib\nfn main() { print(mutable_lib.val()) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "111\n"

        # Upstream maintainer force-moves tag v1.0.0 to commit B (val() == 222)!
        sha_b = sb.host.publish_followup_commit(
            "dev",
            "mutable-lib",
            {
                "rook.json": make_lib_manifest("mutable_lib", version="1.0.0"),
                "src/lib.rook": "namespace mutable_lib\nfn val() -> Int { return 222 }\n",
            },
            tag="v1.0.0",
            force_tag=True,
        )
        assert sha_a != sha_b

        # Clone project into a fresh directory with a completely EMPTY cache
        cold_cache = sb.tmp / "cold_cache"
        cold_cache.mkdir()
        clone_dir = sb.work / "app_clone"
        shutil.copytree(app_dir, clone_dir)
        if (clone_dir / "out").exists():
            remove_tree(clone_dir / "out")

        sb.rook("install", "--frozen", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache)})
        out_frozen = sb.rook("run", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache)}).stdout
        assert out_frozen == "111\n", f"Mutable tag leaked into frozen install: {out_frozen!r}"

        # Plain `rook install` on cold cache must ALSO obey rook.lock commit A, never commit B
        cold_cache_2 = sb.tmp / "cold_cache_2"
        cold_cache_2.mkdir()
        sb.rook("install", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache_2)})
        out_install = sb.rook("run", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache_2)}).stdout
        assert out_install == "111\n", f"Mutable tag leaked into rook install: {out_install!r}"

        # Now publish v1.1.0 (val() == 333) and verify explicit `rook update` upgrades cleanly
        sha_c = sb.host.publish_followup_commit(
            "dev",
            "mutable-lib",
            {
                "rook.json": make_lib_manifest("mutable_lib", version="1.1.0"),
                "src/lib.rook": "namespace mutable_lib\nfn val() -> Int { return 333 }\n",
            },
            tag="v1.1.0",
        )
        sb.rook("update", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache_2)})
        assert sha_c in (clone_dir / "rook.lock").read_text(encoding="utf-8")
        out_updated = sb.rook("run", cwd=clone_dir, env_extra={"ROOK_PKG_CACHE": str(cold_cache_2)}).stdout
        assert out_updated == "333\n", out_updated


def scenario_13_frozen_lockfile_mismatch():
    with tempfile.TemporaryDirectory(prefix="rook_s13_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "dev",
            "frozen-lib",
            {
                "rook.json": make_lib_manifest("frozen_lib", version="1.0.0"),
                "src/lib.rook": "namespace frozen_lib\nfn x() -> Int { return 5 }\n",
            },
            tag="v1.0.0",
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "dev/frozen-lib@^1.0.0", cwd=app_dir)
        orig_json = (app_dir / "rook.json").read_text(encoding="utf-8")
        orig_lock = (app_dir / "rook.lock").read_text(encoding="utf-8")

        # 13a: Constraint drift in rook.json
        drifted_json = orig_json.replace("^1.0.0", "^2.0.0")
        (app_dir / "rook.json").write_text(drifted_json, encoding="utf-8")
        p1 = sb.rook("install", "--frozen", cwd=app_dir, expect_ok=False)
        assert_err_code(p1, "RPKG009")
        assert (app_dir / "rook.json").read_text(encoding="utf-8") == drifted_json
        assert (app_dir / "rook.lock").read_text(encoding="utf-8") == orig_lock
        (app_dir / "rook.json").write_text(orig_json, encoding="utf-8")

        # 13b: Tampered integrity digest in rook.lock
        tampered_lock = orig_lock.replace("sha256:", "sha256:0000", 1)
        # Ensure exact 64-hex length replacement
        lock_obj = json.loads(orig_lock)
        tampered_str = re_replace_sha256(orig_lock)
        (app_dir / "rook.lock").write_text(tampered_str, encoding="utf-8")
        p2 = sb.rook("install", "--frozen", cwd=app_dir, expect_ok=False)
        assert_err_code(p2, "RPKG009")
        assert (app_dir / "rook.lock").read_text(encoding="utf-8") == tampered_str

        # 13c: Missing rook.lock when Git dependencies are declared
        (app_dir / "rook.lock").unlink()
        p3 = sb.rook("install", "--frozen", cwd=app_dir, expect_ok=False)
        assert_err_code(p3, "RPKG009")
        assert not (app_dir / "rook.lock").exists()
        _ = lock_obj, tampered_lock


def re_replace_sha256(text: str) -> str:
    idx = text.find("sha256:")
    assert idx != -1
    digest = text[idx + 7:idx + 71]
    flipped = ("f" if digest[0] != "f" else "0") * 64
    return text[:idx + 7] + flipped + text[idx + 71:]


def scenario_14_and_15_offline_hit_and_miss():
    with tempfile.TemporaryDirectory(prefix="rook_s14_15_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "dev/physics@v2.0.0", cwd=app_dir)
        (app_dir / "src/main.rook").write_text(
            "import physics\nfn main() { print(physics.simulate(2, 5)) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "250\n"

        # Scenario 14: Destroy upstream Git host completely -> offline install + build succeed!
        remove_tree(sb.host.root)
        dead_env = {"ROOK_GITHUB_BASE": (sb.tmp / 'deleted_upstream').as_uri()}
        offline_copy = sb.work / "offline_copy"
        shutil.copytree(app_dir, offline_copy)
        if (offline_copy / "out").exists():
            remove_tree(offline_copy / "out")

        sb.rook("install", "--offline", cwd=offline_copy, env_extra=dead_env)
        sb.rook("check", "--offline", cwd=offline_copy, env_extra=dead_env)
        sb.rook("tree", "--offline", cwd=offline_copy, env_extra=dead_env)
        sb.rook("build", "--offline", cwd=offline_copy, env_extra=dead_env)
        assert sb.exec_bin(CASTLEVM, offline_copy / "out/mygame.rbc"
                           if (offline_copy / "out/mygame.rbc").exists()
                           else offline_copy / "out/app.rbc").stdout == "250\n"
        assert sb.rook("run", "--offline", cwd=offline_copy, env_extra=dead_env).stdout == "250\n"

        # Scenario 15: Empty cache + --offline -> RPKG010 with zero network/remote git calls
        empty_cache = sb.tmp / "empty_cache"
        empty_cache.mkdir()
        miss_env = {
            "ROOK_PKG_CACHE": str(empty_cache),
            "ROOK_GITHUB_BASE": (sb.tmp / 'deleted_upstream').as_uri(),
        }
        p_miss1 = sb.rook("install", "--offline", cwd=offline_copy, env_extra=miss_env, expect_ok=False)
        assert_err_code(p_miss1, "RPKG010")

        sb.rook("new", "empty_app")
        p_miss2 = sb.rook("add", "dev/physics@v2.0.0", "--offline",
                          cwd=sb.work / "empty_app", env_extra=miss_env, expect_ok=False)
        assert_err_code(p_miss2, "RPKG010")


def scenario_16_corrupt_cached_package():
    with tempfile.TemporaryDirectory(prefix="rook_s16_") as raw:
        sb = Sandbox(Path(raw))
        sb.host.publish_files(
            "dev",
            "tamper-lib",
            {
                "rook.json": make_lib_manifest("tamper_lib", version="1.0.0"),
                "src/lib.rook": "namespace tamper_lib\nfn secret() -> Int { return 42 }\n",
            },
            tag="v1.0.0",
        )
        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "dev/tamper-lib@v1.0.0", cwd=app_dir)
        (app_dir / "src/main.rook").write_text(
            "import tamper_lib\nfn main() { print(tamper_lib.secret()) }\n",
            encoding="utf-8",
        )
        assert sb.rook("run", cwd=app_dir).stdout == "42\n"

        # Locate cached lib.rook inside $ROOK_PKG_CACHE/store and inject malicious code
        cached_libs = list((sb.cache / "store").rglob("lib.rook"))
        assert len(cached_libs) == 1, cached_libs
        malicious = "namespace tamper_lib\nfn secret() -> Int { return 999999 }\n"

        # 16a: Offline with no bare git fallback -> must reject with RPKG009, never run 999999!
        offline_cache = sb.tmp / "corrupt_offline_cache"
        shutil.copytree(sb.cache, offline_cache)
        if (offline_cache / "git").exists():
            remove_tree(offline_cache / "git")
        for f in (offline_cache / "store").rglob("lib.rook"):
            f.write_text(malicious, encoding="utf-8")

        p_off = sb.rook("install", "--offline", cwd=app_dir,
                        env_extra={"ROOK_PKG_CACHE": str(offline_cache)}, expect_ok=False)
        assert_err_code(p_off, "RPKG009")
        p_run_off = sb.rook("run", "--offline", cwd=app_dir,
                            env_extra={"ROOK_PKG_CACHE": str(offline_cache)}, expect_ok=False)
        assert "999999" not in p_run_off.stdout

        # 16a-bis: Offline WITH bare git mirror intact -> recovers authentic commit matching rook.lock!
        offline_with_git_cache = sb.tmp / "corrupt_offline_with_git"
        shutil.copytree(sb.cache, offline_with_git_cache)
        for f in (offline_with_git_cache / "store").rglob("lib.rook"):
            f.write_text(malicious, encoding="utf-8")
        dead_upstream_env = {
            "ROOK_PKG_CACHE": str(offline_with_git_cache),
            "ROOK_GITHUB_BASE": (sb.tmp / 'no_such_upstream').as_uri(),
        }
        sb.rook("install", "--offline", cwd=app_dir, env_extra=dead_upstream_env)
        assert sb.rook("run", "--offline", cwd=app_dir, env_extra=dead_upstream_env).stdout == "42\n"

        # 16b: Online `rook install` detects tampered store file and cleanly recovers authentic 42
        cached_libs[0].write_text(malicious, encoding="utf-8")
        sb.rook("install", cwd=app_dir)
        out = sb.rook("run", cwd=app_dir).stdout
        assert out == "42\n", f"Expected authentic recovery 42, got {out!r}"


def scenario_17_concurrent_cold_cache_installations():
    with tempfile.TemporaryDirectory(prefix="rook_s17_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)

        sb.rook("new", "template_app")
        tmpl = sb.work / "template_app"
        sb.rook("add", "dev/physics@v2.0.0", cwd=tmpl)
        (tmpl / "src/main.rook").write_text(
            "import physics\nfn main() { print(physics.simulate(4, 5)) }\n",
            encoding="utf-8",
        )

        # Prepare a completely cold shared cache and 6 independent project copies
        cold_shared_cache = sb.tmp / "shared_cold_cache"
        cold_shared_cache.mkdir()
        env = sb.env({"ROOK_PKG_CACHE": str(cold_shared_cache)})

        copies = []
        for i in range(6):
            dest = sb.work / f"parallel_{i}"
            shutil.copytree(tmpl, dest)
            copies.append(dest)

        procs = [
            subprocess.Popen(
                [str(ROOK), "install"],
                cwd=str(d),
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                encoding="utf-8",
            )
            for d in copies
        ]
        for idx, (proc, d) in enumerate(zip(procs, copies)):
            out, err = proc.communicate(timeout=120)
            if proc.returncode != 0:
                raise AssertionError(
                    f"Concurrent rook install #{idx} failed ({proc.returncode}) in {d}:\n"
                    f"STDOUT:\n{out}\nSTDERR:\n{err}"
                )

        # Verify every copy runs offline against the populated shared cache
        for d in copies:
            res = sb.rook("run", "--offline", cwd=d,
                          env_extra={"ROOK_PKG_CACHE": str(cold_shared_cache)})
            assert res.stdout == "260\n", res.stdout


def scenario_18_19_20_21_mixed_local_git_vm_native_bundle():
    with tempfile.TemporaryDirectory(prefix="rook_s18_21_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)

        # Legacy local library WITHOUT "type" or "version"
        legacy_dir = sb.work / "legacy_util"
        (legacy_dir / "src").mkdir(parents=True)
        (legacy_dir / "rook.json").write_text(
            json.dumps({"name": "legacy_util", "entry": "src/lib.rook"}, indent=2) + "\n",
            encoding="utf-8",
        )
        (legacy_dir / "src/lib.rook").write_text(
            'fn banner(v: Int) -> String { return "score=" + str(v) }\n',
            encoding="utf-8",
        )

        # Local directory explicitly marked as `"type": "application"` must be rejected as a dependency
        bad_local_app = sb.work / "some_app"
        sb.rook("new", "some_app")
        (bad_local_app / "rook.json").write_text(
            json.dumps({
                "name": "some_app",
                "type": "application",
                "entry": "src/main.rook",
                "dependencies": {},
            }, indent=2) + "\n",
            encoding="utf-8",
        )

        # Consumer game/application mixing local + transitive Git dependencies + assets + tests
        sb.rook("new", "mygame")
        app_dir = sb.work / "mygame"
        p_reject_app = sb.rook("add", "../some_app", cwd=app_dir, expect_ok=False)
        assert_err_code(p_reject_app, "RPKG002")

        sb.rook("add", "../legacy_util", cwd=app_dir)
        sb.rook("add", "dev/physics@v2.0.0", cwd=app_dir)

        list_out = sb.rook("list", cwd=app_dir).stdout
        assert "legacy_util" in list_out and "physics" in list_out, list_out

        (app_dir / "assets").mkdir()
        (app_dir / "assets/stage.txt").write_text("level-1\n", encoding="utf-8")
        (app_dir / "src/main.rook").write_text(
            "import legacy_util\n"
            "import physics\n"
            "fn compute() -> String {\n"
            "    return banner(physics.simulate(3, 5))\n"
            "}\n"
            "fn main() {\n"
            "    print(compute())\n"
            "}\n"
            'test "mixed deps test" {\n'
            '    assert(compute() == "score=255", "expected score=255")\n'
            "}\n",
            encoding="utf-8",
        )

        expected_output = "score=255\n"

        # Scenario 19: CastleVM check, test, run, build + castlevm, emit-c, disasm
        sb.rook("check", cwd=app_dir)
        test_out = sb.rook("test", cwd=app_dir).stdout
        assert "1 passed, 0 failed" in test_out, test_out
        assert sb.rook("run", cwd=app_dir).stdout == expected_output
        sb.rook("build", cwd=app_dir)
        rbc = app_dir / "out/mygame.rbc"
        assert rbc.is_file()
        assert sb.exec_bin(CASTLEVM, rbc, cwd=app_dir).stdout == expected_output
        sb.rook("emit-c", "-o", "out/mygame.c", cwd=app_dir)
        assert (app_dir / "out/mygame.c").is_file()
        assert "Virtual" in sb.rook("disasm", rbc, cwd=app_dir).stdout or \
               len(sb.rook("disasm", rbc, cwd=app_dir).stdout) > 0

        # Scenario 20: Native AOT compilation (`rook build --native`)
        native_bin = app_dir / "out/mygame_native"
        sb.rook("build", "--native", "-o", native_bin, cwd=app_dir)
        assert native_bin.is_file()
        assert sb.exec_bin(native_bin, cwd=sb.tmp).stdout == expected_output

        # Scenario 21: Standalone native bundle (`rook bundle -o dist/mygame`)
        bundle_dir = app_dir / "dist/mygame"
        sb.rook("bundle", "-o", bundle_dir, cwd=app_dir)
        bundled_exe = bundle_dir / "mygame"
        assert bundled_exe.is_file()
        assert (bundle_dir / "assets/stage.txt").read_text(encoding="utf-8") == "level-1\n"
        assert sb.exec_bin(bundled_exe, cwd=sb.tmp).stdout == expected_output


def scenario_22_failed_install_preserves_state_and_platform_diag():
    with tempfile.TemporaryDirectory(prefix="rook_s22_") as raw:
        sb = Sandbox(Path(raw))
        publish_diamond_graph(sb.host)
        sb.host.publish_files(
            "Fanorisky",
            "rook-noise",
            {
                "rook.json": make_lib_manifest("noise", version="1.0.0"),
                "src/lib.rook": "namespace noise\nfn ping() -> Int { return 909 }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "bad",
            "broken-src",
            {
                "rook.json": make_lib_manifest("broken_src"),
                "src/lib.rook": "fn oops( { }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "bad",
            "leaf-broken",
            {
                "rook.json": make_lib_manifest("leaf_broken"),
                "src/lib.rook": 'fn nope() -> Int { return "bad" }\n',
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "bad",
            "parent-of-broken",
            {
                "rook.json": make_lib_manifest(
                    "parent_broken",
                    deps={"leaf": "github:bad/leaf-broken@^1.0.0"},
                ),
                "src/lib.rook": "namespace parent_broken\nfn ok() -> Int { return 1 }\n",
            },
            tag="v1.0.0",
        )
        sb.host.publish_files(
            "bad",
            "conflict-math-v2",
            {
                "rook.json": make_lib_manifest(
                    "conflict_v2",
                    deps={"math": "github:dev/math@^2.0.0"},
                ),
                "src/lib.rook": "namespace conflict_v2\nimport math\nfn v() -> Int { return math.version_num() }\n",
            },
            tag="v1.0.0",
        )

        sb.rook("new", "app")
        app_dir = sb.work / "app"
        sb.rook("add", "Fanorisky/rook-noise@v1.0.0", cwd=app_dir)
        sb.rook("add", "dev/physics@v2.0.0", cwd=app_dir)
        (app_dir / "src/main.rook").write_text(
            "import noise\nimport physics\n"
            "fn main() { print(noise.ping() + physics.simulate(1, 1)) }\n",
            encoding="utf-8",
        )
        # ping=909, simulate(1,1) = 120 + (1 + 120) = 241 -> 1150
        assert sb.rook("run", cwd=app_dir).stdout == "1150\n"

        snap_json = (app_dir / "rook.json").read_bytes()
        snap_lock = (app_dir / "rook.lock").read_bytes()
        snap_files = sorted(p.name for p in app_dir.iterdir())

        failing_adds = [
            (["add", "nobody/nonexistent-repo"], "RPKG006"),
            (["add", "bad/broken-src@v1.0.0"], "RPKG005"),
            (["add", "bad/parent-of-broken@v1.0.0"], "RPKG005"),
            (["add", "bad/conflict-math-v2@v1.0.0"], "RPKG007"),
        ]
        for args, expected_code in failing_adds:
            p = sb.rook(*args, cwd=app_dir, expect_ok=False)
            assert_err_code(p, expected_code)
            assert (app_dir / "rook.json").read_bytes() == snap_json
            assert (app_dir / "rook.lock").read_bytes() == snap_lock
            assert sorted(x.name for x in app_dir.iterdir()) == snap_files

        # Existing build & run still pass offline without re-touching upstream
        assert sb.rook("run", "--offline", cwd=app_dir).stdout == "1150\n"

        # Platform SDK diagnostic when importing `game` on standalone Rook CLI
        sb.rook("new", "game_import_check")
        gdir = sb.work / "game_import_check"
        (gdir / "src/main.rook").write_text("import game\nfn main() {}\n", encoding="utf-8")
        pg = sb.rook("check", cwd=gdir, expect_ok=False)
        assert "Castrel Engine" in pg.stderr or "platform SDK" in pg.stderr, pg.stderr


def scenario_23_registry():
    with tempfile.TemporaryDirectory(prefix="rook_registry_") as raw:
        sb = Sandbox(Path(raw))
        index = sb.work / "catalog.json"
        env = {"ROOK_REGISTRY": str(index)}
        entries = []
        for version in ("1.2.0", "1.10.0", "2.0.0-beta.1"):
            lib = sb.work / version
            lib.mkdir()
            (lib / "rook.json").write_text(make_lib_manifest("scores", version, "lib.rook"))
            (lib / "lib.rook").write_text(
                'namespace scores\nfn release() -> String { return "' + version + '" }\n')
            output = sb.rook("package", "verify", lib, "--offline").stdout
            digest = output.split("(")[-1].rstrip(")\n")
            sha = sb.host.publish_dir("dev", "scores", lib, tag="v" + version)
            entries.append({"name": "scores", "version": version, "source": "github:dev/scores",
                            "description": "Track player points", "commit": sha, "integrity": digest})

        def catalog(releases):
            index.write_text(json.dumps({"schema": 1, "releases": releases}))

        catalog(entries)
        assert "scoreboard@1.0.0" in sb.rook("search", "scoreboard", "--offline").stdout
        sb.rook("new", "real")
        real = sb.work / "real"
        sb.rook("add", "registry:scoreboard@1.0.0", "--offline", cwd=real)
        (real / "src/main.rook").write_text(
            'import scoreboard\nfn main() { let scores = scoreboard.Scores(); print(scores.submit("Ada", 42)) }\n')
        fresh = {"ROOK_PKG_CACHE": str(sb.work / "empty-cache"), "ROOK_REGISTRY": str(index)}
        sb.rook("install", "--frozen", "--offline", cwd=real, env_extra=fresh)
        assert sb.rook("run", "--offline", "--frozen", cwd=real, env_extra=fresh).stdout == "42\n"
        # Packages of one repository work together.
        for package in ("sync", "cdb", "csv", "pixelkit", "sheets", "geometry"):
            sb.rook("add", "registry:" + package, "--offline", cwd=real)
        (real / "src/main.rook").write_text("""import scoreboard
import sync
import cdb
import csv
import pixelkit
import sheets
import geometry
@derive(sync.Synced)
struct Point { var x: Int }
fn main() {
    print(sync.Sender<Point>().changes(Point(5)))
    print("${csv.write([["a", "b"]])}${pixelkit.Picture(2, 3).pixels.length} ${sheets.Region(1, 2, 3, 4).height}")
    assert(geometry.hull([geometry.Point(0, 0), geometry.Point(1, 0), geometry.Point(0, 1)]).length == 3, "hull")
    print(cdb.Table<Int>().size() + scoreboard.Scores().submit("Ada", 42))
}
""")
        sb.rook("install", "--frozen", "--offline", cwd=real, env_extra=fresh)
        assert sb.rook("run", "--offline", "--frozen", cwd=real, env_extra=fresh).stdout.endswith("42\n")
        declared = json.loads((real / "rook.json").read_text())["dependencies"]
        assert declared["sync"].startswith("github:Fanorisky/RookLang#sync@"), declared
        wrong = declared["sync"].replace("#sync", "#swim")
        err = sb.rook("add", wrong, "--offline", cwd=real, env_extra=fresh, expect_ok=False)
        assert_err_code(err, "RPKG002")
        sb.rook("remove", "cdb", cwd=real, env_extra=fresh)
        assert set(json.loads((real / "rook.json").read_text())["dependencies"]) == {"scoreboard", "sync", "csv", "pixelkit", "sheets", "geometry"}
        service = sb.work / "score_service"
        fixture = Path(__file__).resolve().parents[1] / "examples" / "score_service"
        shutil.copytree(fixture, service, ignore=shutil.ignore_patterns("out"))
        cold = {"ROOK_PKG_CACHE": str(sb.work / "service-cache")}
        sb.rook("install", "--frozen", "--offline", cwd=service, env_extra=cold)
        result = sb.rook("test", "--frozen", "--offline", cwd=service, env_extra=cold)
        assert "1 passed, 0 failed" in result.stdout
        # A bundle belongs only to its canonical Git source, including on a cold cache.
        shipped = json.loads((real / "rook.lock").read_text())["packages"][0]
        sb.rook("new", "other_source")
        other = sb.work / "other_source"
        before = (other / "rook.json").read_bytes()
        err = sb.rook("add", "dev/unrelated@" + shipped["commit"], "--offline",
                      cwd=other, expect_ok=False)
        assert_err_code(err, "RPKG010")
        assert (other / "rook.json").read_bytes() == before and not (other / "rook.lock").exists()
        sb.rook("add", shipped["source"].lower() + "@" + shipped["commit"], "--offline",
                cwd=other, env_extra={"ROOK_PKG_CACHE": str(sb.work / "lowercase-cache")})
        result = sb.rook("search", "PLAYER", "--offline", env_extra=env).stdout
        assert result.index("scores@1.10.0") < result.index("scores@1.2.0")
        assert sb.rook("search", "absent", env_extra=env).stdout == ""
        for name, query, selected in (("current", "", 1), ("older", "@1.2.0", 0),
                                      ("latest", "@^1.0.0", 1), ("beta", "@2.0.0-beta.1", 2)):
            sb.rook("new", name)
            app = sb.work / name
            sb.rook("add", "registry:scores" + query, "--as", "points", cwd=app, env_extra=env)
            entry = entries[selected]
            manifest = json.loads((app / "rook.json").read_text())
            assert manifest["dependencies"]["points"] == entry["source"] + "@" + entry["commit"], (query, manifest, entry)
            lock = (app / "rook.lock").read_bytes()
            package = json.loads(lock)["packages"][0]
            for key in ("commit", "integrity", "version"):
                assert package[key] == entry[key]
            (app / "src/main.rook").write_text("import points\nfn main() { print(points.release()) }\n")
            missing = {"ROOK_REGISTRY": str(sb.work / "missing")}
            sb.rook("install", "--offline", "--frozen", cwd=app, env_extra=missing)
            assert sb.rook("run", "--offline", "--frozen", cwd=app, env_extra=missing).stdout.strip() == entry["version"]
            assert (app / "rook.lock").read_bytes() == lock

        sb.rook("new", "clean")
        app = sb.work / "clean"
        before = (app / "rook.json").read_bytes()
        for releases, code in (([entries[0], entries[0]], "RPKG002"),
                               ([dict(entries[0], commit="bad")], "RPKG002"),
                               ([dict(entries[0], integrity="sha256:" + "0" * 64)], "RPKG009"),
                               ([dict(entries[0], version="1.3.0")], "RPKG009"),
                               ([dict(entries[0], commit="a" * 40)], "RPKG010"),
                               ([], "RPKG006")):
            catalog(releases)
            err = sb.rook("add", "registry:scores", "--offline", cwd=app,
                          env_extra=env, expect_ok=False)
            assert_err_code(err, code)
            assert (app / "rook.json").read_bytes() == before and not (app / "rook.lock").exists()
        catalog(entries)
        sb.rook("add", "registry:scores@1.2.0", "--offline", cwd=app, env_extra=env)


def scenario_24_online_registry():
    with tempfile.TemporaryDirectory(prefix="rook_online_registry_") as raw:
        sb = Sandbox(Path(raw))
        lib = sb.work / "lib"
        lib.mkdir()
        (lib / "rook.json").write_text(make_lib_manifest("scores", "1.0.0", "lib.rook"))
        (lib / "lib.rook").write_text("namespace scores\nfn best() -> Int { return 7 }\n")
        digest = sb.rook("package", "verify", lib, "--offline").stdout.split("(")[-1].rstrip(")\n")
        entry = {"name": "scores", "version": "1.0.0", "source": "github:dev/scores",
                 "description": "Track points", "integrity": digest,
                 "commit": sb.host.publish_dir("dev", "scores", lib, tag="v1.0.0")}

        def publish(releases):
            text = json.dumps({"schema": 1, "releases": releases})
            sb.host.publish_files("site", "registry", {"index.json": text}, tag=None)

        publish([entry])
        remote = sb.host.bare_path("site", "registry")
        env = {"ROOK_REGISTRY": remote.as_uri()}
        found = sb.rook("search", env_extra=env)
        assert not found.stderr, found.stderr
        assert "scores@1.0.0" in found.stdout and "scoreboard" not in found.stdout, found.stdout
        offline = sb.rook("search", "--offline", env_extra=env)
        assert "scoreboard@1.0.0" in offline.stdout and "scores@" not in offline.stdout
        sb.rook("new", "app")
        app = sb.work / "app"
        sb.rook("add", "registry:scores", cwd=app, env_extra=env)
        assert json.loads((app / "rook.lock").read_text())["packages"][0]["commit"] == entry["commit"]

        # A new catalog replaces the old one even though their histories are unrelated.
        publish([dict(entry, name="points")])
        assert "points@1.0.0" in sb.rook("search", env_extra=env).stdout
        remote.rename(remote.with_name("moved"))
        stale = sb.rook("search", env_extra=env)
        assert "points@1.0.0" in stale.stdout and "last downloaded copy" in stale.stderr
        cold = {**env, "ROOK_PKG_CACHE": str(sb.work / "cold")}
        snapshot = sb.rook("search", env_extra=cold)
        assert "scoreboard@1.0.0" in snapshot.stdout and "SDK copy" in snapshot.stderr
        for url in ("http://example.invalid/r.git", "ext::sh://x"):
            sb.rook("search", env_extra={"ROOK_REGISTRY": url}, expect_ok=False)


def scenario_25_manifest_edited_during_resolution():
    if os.name == "nt":
        return
    with tempfile.TemporaryDirectory(prefix="rook_s25_") as tmp:
        env = Sandbox(Path(tmp))
        env.host.publish_files("dev", "late", {
            "rook.json": make_lib_manifest("late"),
            "src/lib.rook": "fn one() -> Int { return 1 }\n",
        })
        env.rook("new", "app")
        manifest = env.work / "app/rook.json"
        edited = manifest.read_text() + "\n"
        tools = Path(tmp) / "tools"
        tools.mkdir()
        git = tools / "git"
        git.write_text(f"#!/bin/sh\nprintf '%s' \"$EDITED\" > '{manifest}'\n"
                       f"exec '{shutil.which('git')}' \"$@\"\n")
        git.chmod(0o755)
        failed = env.rook("add", "github:dev/late", cwd=env.work / "app", expect_ok=False,
                          env_extra={"PATH": f"{tools}{os.pathsep}{os.environ['PATH']}",
                                     "EDITED": edited})
        assert_err_code(failed, "RPKG001", "run the command again")
        assert manifest.read_text() == edited
        assert not (env.work / "app/rook.lock").exists()
        env.rook("add", "github:dev/late", cwd=env.work / "app")


SCENARIOS = [
    ("25_manifest_edited_during_resolution", scenario_25_manifest_edited_during_resolution),
    ("24_online_registry", scenario_24_online_registry),
    ("23_registry", scenario_23_registry),
    ("01_valid_library_lifecycle", scenario_01_valid_library_lifecycle),
    ("02_ordinary_github_repository", scenario_02_ordinary_github_repository),
    ("03_missing_rook_json_and_untagged", scenario_03_missing_rook_json_and_untagged),
    ("04_invalid_manifests", scenario_04_invalid_manifests),
    ("05_missing_escaped_entry_symlinks_submodules", scenario_05_missing_escaped_entry_symlinks_submodules),
    ("06_invalid_source_and_zero_code_execution", scenario_06_invalid_source_and_zero_code_execution),
    ("07_incompatible_rook_version", scenario_07_incompatible_rook_version),
    ("08_valid_transitive_diamond_and_encapsulation", scenario_08_valid_transitive_diamond_and_encapsulation),
    ("09_invalid_transitive_dependency_atomic_rollback", scenario_09_invalid_transitive_dependency_atomic_rollback),
    ("10_conflicting_version_requirements", scenario_10_conflicting_version_requirements),
    ("11_dependency_cycle", scenario_11_dependency_cycle),
    ("12_mutable_git_tag_protection_and_update", scenario_12_mutable_git_tag_protection_and_update),
    ("13_frozen_lockfile_mismatch", scenario_13_frozen_lockfile_mismatch),
    ("14_15_offline_hit_and_miss", scenario_14_and_15_offline_hit_and_miss),
    ("16_corrupt_cached_package", scenario_16_corrupt_cached_package),
    ("17_concurrent_cold_cache_installations", scenario_17_concurrent_cold_cache_installations),
    ("18_19_20_21_mixed_local_git_vm_native_bundle", scenario_18_19_20_21_mixed_local_git_vm_native_bundle),
    ("22_failed_install_preserves_state_and_platform_diag", scenario_22_failed_install_preserves_state_and_platform_diag),
]


def main():
    only = sys.argv[3] if len(sys.argv) > 3 else None
    ran = 0
    for name, fn in SCENARIOS:
        if only and only not in name:
            continue
        print(f"[pkg_e2e] Running {name}...", flush=True)
        fn()
        ran += 1
    if not ran:
        raise AssertionError(f"No scenarios matched filter: {only}")
    print(f"[pkg_e2e] All {ran} scenario suites passed!")


if __name__ == "__main__":
    main()
