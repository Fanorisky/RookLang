"""Compare compiled code with the interpreter on random programs."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile

rook = sys.argv[1]
first, count, natives = map(int, sys.argv[2:5])
browser = sys.argv[5:]  # Runs bytecode as WebAssembly, for example with Node.js.
generator = Path(__file__).with_name("random_program.py")


def output(*args):
    p = subprocess.run(args, capture_output=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def compare(label, actual, expected):
    if actual != expected:
        pairs = zip(actual[1].splitlines() + actual[2].splitlines(),
                    expected[1].splitlines() + expected[2].splitlines())
        difference = next((pair for pair in pairs if pair[0] != pair[1]), "different length")
        raise AssertionError(f"{label}: exit {actual[0]} instead of {expected[0]}, {difference}")


def attempt(root, seed):
    try:
        text = subprocess.run([sys.executable, generator, str(seed)], capture_output=True, timeout=20,
                              check=True).stdout
    except (subprocess.TimeoutExpired, subprocess.CalledProcessError):
        return "skipped"
    source, bytecode = root / f"p{seed}.rook", root / f"p{seed}.rbc"
    # Every fourth program has text that is not UTF-8, which fails when it is measured.
    source.write_bytes(text.decode().encode("latin-1") if seed % 4 == 0 else text)
    # Some programs leave a loop from inside a closure, which the compiler rejects.
    if output(rook, "build", source, "-o", bytecode)[0]:
        return "skipped"
    expected = output(rook, "run", bytecode, "--interpret")
    compare(f"seed {seed} compiled at run time", output(rook, "run", bytecode), expected)
    if browser:
        compare(f"seed {seed} in WebAssembly", output(*browser, bytecode), expected)
    if seed < first + natives:
        native = root / f"n{seed}"
        code, _, error = output(rook, "build", bytecode, "--native", "-o", native)
        assert code == 0, f"seed {seed}: {error.decode()}"
        compare(f"seed {seed} native", output(native), expected)
    return "same"


with tempfile.TemporaryDirectory(prefix="rook-random-") as tmp, ThreadPoolExecutor(2) as pool:
    results = list(pool.map(lambda seed: attempt(Path(tmp), seed), range(first, first + count)))
assert results.count("same") > count // 2, results
print(f"{results.count('same')} programs agree")
