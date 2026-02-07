"""Repeat application workloads under the VM and the native emitter."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile
import time


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--bin", type=Path, required=True, help="Directory containing rook and castlevm")
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("samples must be positive")
    folder = args.bin.resolve()
    cases = Path(__file__).parent / "apps"
    baseline = json.loads(args.baseline.read_text())["cases"] if args.baseline else {}
    result = {"platform": platform.platform(), "samples": args.samples, "cases": {},
              "version": subprocess.check_output([folder / "rook", "--version"], text=True).strip()}
    slower = []
    for src in sorted(cases.glob("*.rook")):
        old = baseline.get(src.stem)
        case = result["cases"][src.stem] = {"source_sha256": hashlib.sha256(src.read_bytes()).hexdigest()}
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            rbc, exe = work / "app.rbc", work / "app"
            for cmd in ([src.resolve(), "-o", rbc], [rbc, "--native", "-o", exe]):
                subprocess.run([folder / "rook", "build", *cmd], cwd=work, check=True, timeout=120,
                               stdout=subprocess.DEVNULL)
            commands = {"vm": [folder / "castlevm", rbc], "native": [exe]}
            timings = {name: [] for name in commands}
            for i in range(args.samples + 1):
                for name in list(commands)[::1 if i % 2 else -1]:
                    start = time.perf_counter_ns()
                    output = subprocess.check_output(commands[name], cwd=work, timeout=60, text=True)
                    elapsed = (time.perf_counter_ns() - start) / 1e6
                    if i:
                        timings[name].append(elapsed)
                    if case.setdefault("checksum", output.strip()) != output.strip():
                        raise SystemExit(f"{src.stem} checksum changed")
            if args.baseline and (not old or old["source_sha256"] != case["source_sha256"] or
                                  old["checksum"] != case["checksum"]):
                raise SystemExit(f"{src.stem} baseline input or checksum mismatch")
            for name, samples in timings.items():
                median = statistics.median(samples)
                case[name] = {"median_ms": median, "samples_ms": samples}
                print(f"{src.stem} {name} {median:.3f} ms")
                if old and median > old[name]["median_ms"] * 1.05:
                    slower.append(f"{src.stem}/{name}")
    args.out.write_text(json.dumps(result, indent=2) + "\n")
    if slower:
        print("Over 5% slower on this host", ", ".join(slower))
        if args.strict:
            raise SystemExit(1)


if __name__ == "__main__":
    main()
