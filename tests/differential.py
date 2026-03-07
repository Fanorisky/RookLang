"""Check native range analysis against an independent 64-bit arithmetic model."""
import random
import re
from pathlib import Path
import subprocess
import sys
import tempfile

rook, vm = sys.argv[1:]


def signed(n):
    return (n + (1 << 63)) % (1 << 64) - (1 << 63)


def workload():
    rng = random.Random(104729)
    functions, calls, answers = [], [], []
    for case in range(8):
        width = rng.randint(3, 30)
        seed = rng.randint(1 << 48, (1 << 63) - 1)
        scale = rng.randrange(3, 100000, 2)
        stride = rng.randrange(1, width)
        split = rng.randint(1, width - 1)
        steps = rng.randint(150, 400)
        length = 'width' if case % 2 else str(width)
        shift, mask = rng.randint(1, 62), rng.randrange(1, 1 << 40)
        functions.append(f"""
fn evolve{case}(seed: Int, width: Int) -> Int {{
    let values: [Int] = []
    for i in 0..{length} {{ values.push(seed * {scale} + i) }}
    var total = seed
    for tick in 0..{steps} {{
        let j = (tick * {stride} + {case}) % values.length
        let before = values[j]
        if j < {split} {{ values[j] += total * {scale} }}
        else {{ values[j] -= total }}
        total = (total + values[j]) * {stride} - before
        total ^= total >> {shift} | (before & {mask}) << (tick & 63)
        if tick % 5 == 0 {{ continue }}
        values[j] -= total
    }}
    for item in values {{ total += item }}
    return total
}}
""")
        calls.append(f"    print(evolve{case}({seed}, {width}))")
        data = [signed(seed * scale + i) for i in range(width)]
        total = seed
        for tick in range(steps):
            j = (tick * stride + case) % width
            before = data[j]
            data[j] = signed(before + (total * scale if j < split else -total))
            total = signed((total + data[j]) * stride - before)
            total = signed(total ^ (total >> shift | signed((before & mask) << (tick & 63))))
            if tick % 5:
                data[j] = signed(data[j] - total)
        answers.append(str(signed(total + sum(data))))
    program = ''.join(functions) + 'fn main() {\n' + '\n'.join(calls) + '\n}\n'
    return program, '\n'.join(answers) + '\n'


def execute(*cmd, status=0):
    proc = subprocess.run(cmd, text=True, capture_output=True, timeout=90)
    if proc.returncode != status:
        raise AssertionError((cmd, proc.returncode, proc.stdout, proc.stderr))
    return proc


with tempfile.TemporaryDirectory(prefix='rook differential ') as tmp:
    src = Path(tmp) / 'main.rook'
    bc, binary = src.with_suffix('.rbc'), src.with_suffix('')
    program, expected = workload()
    src.write_text(program)
    execute(rook, 'build', src, '-o', bc)
    execute(rook, 'build', bc, '--native', '-O3', '-o', binary)
    ticks = []
    for command in [(vm, bc), (binary,)]:
        assert execute(*command).stdout == expected
        measured = execute(*command, '--profile')
        assert measured.stdout == expected
        count = int(re.search(r'Castle profile: (\d+) instructions', measured.stderr).group(1))
        ticks.append(count)
        assert execute(*command, '--limit', str(count)).stdout == expected
        error = execute(*command, '--limit', str(count - 1), status=1).stderr
        assert 'instruction limit exceeded' in error and 'at main' in error
    assert ticks[0] == ticks[1], ticks

    # The count comes from a parameter, so native code must keep the check.
    src.write_text('fn shift(n: Int, by: Int) -> Int {\n    return n << by\n}\n'
                   'fn main() {\n    for i in 62..65 { print(shift(1, i)) }\n}\n')
    execute(rook, 'build', src, '-o', bc)
    execute(rook, 'build', bc, '--native', '-O3', '-o', binary)
    for command in [(vm, bc), (binary,)]:
        failed = execute(*command, status=1)
        assert failed.stdout == f'{1 << 62}\n{-(1 << 63)}\n', failed.stdout
        assert 'shift count 64 is outside 0 to 63' in failed.stderr, failed.stderr
        assert 'main.rook:2:' in failed.stderr, failed.stderr
