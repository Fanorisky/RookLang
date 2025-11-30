"""Execute each language example through all targets and check expected diagnostics."""
from pathlib import Path
import subprocess
import sys
import tempfile

rook, vm, name = sys.argv[1:]
cases = Path(__file__).parent / "cases"


def run(*args, status=0):
    p = subprocess.run(args, capture_output=True, text=True, timeout=60)
    if p.returncode != status:
        raise AssertionError(f"{args} returned {p.returncode}\n{p.stdout}\n{p.stderr}")
    return p


with tempfile.TemporaryDirectory(prefix="rook-case-") as tmp:
    path = cases / (name + ".rook")
    rbc = Path(tmp) / "sample.rbc"
    executable = Path(tmp) / "sample"
    run(rook, "build", path, "-o", rbc)
    if name == "constants":
        code = run(rook, "disasm", rbc).stdout
        for symbol in ("sumTo", "label", "releaseOnly", "$record", "$evaluate", "$const"):
            if symbol in code:
                raise AssertionError(f"{symbol} leaked into bytecode")
    run(rook, "build", rbc, "--native", "-o", executable)
    for command in ((rook, "run", path), (vm, rbc), (executable,)):
        result = run(*command, "--limit", "5000000", "--headless")
        if result.stdout != "ok\n":
            raise AssertionError(f"{command} emitted {result.stdout!r}")
    if run(executable, "--headless").stdout != "ok\n":
        raise AssertionError("optimized native result differs from the checked paths")
    for path in sorted((cases / "reject").glob(name + "-*.rook")):
        expected = path.read_text().splitlines()[0].removeprefix("// ")
        err = run(rook, "check", path, status=1).stderr
        if expected not in err or path.name + ":" not in err:
            raise AssertionError(f"{path} expected {expected!r} in {err!r}")
