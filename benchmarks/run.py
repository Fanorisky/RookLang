#!/usr/bin/env python3
"""Build and measure matching Rook, C11 and C++20 programs on Linux."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
KERNELS = sorted(p.stem for p in (ROOT / 'cases').glob('*.rook'))
ALLOCATION_LIMITS = dict(allocation=0, arithmetic=0, calls=0, dynamic=1, dynamic32=1,
                         entity=0, matrix=0, matrix32=0, particles=0, particles32=0,
                         replay=0, vector=0)
GAMES = {'moonkeep': 550, 'relay': 820, 'citadel': 60}
HEADER = """extern fn beginSample(unused: Int) -> Int
extern fn endSample(result: Int)
extern fn frameSample()
"""
CC = os.getenv('CC', 'cc')
CXX = os.getenv('CXX', 'c++')


def execute(args, seed=17):
    env = dict(os.environ, ROOK_BENCH_SEED=str(seed), CC=CC, CXX=CXX)
    env.pop('ROOK_HOME', None)
    p = subprocess.run(args, text=True, capture_output=True, timeout=180, env=env)
    if p.returncode:
        raise RuntimeError(f"{args}\n{p.stdout}\n{p.stderr}")
    return p


def build_probe(sdk, work, want_vm):
    work.mkdir(exist_ok=True)
    flags = [CXX, '-O2', '-std=c++20', '-I', sdk / 'include', ROOT / 'probe.cpp']
    execute([*flags, '-c', '-o', work / 'probe.o'])
    if want_vm:
        # The Castrel SDK exports its transitive platform dependencies. Ask
        # CMake for the link line so this probe also works with older SDKs.
        if (sdk / 'lib/libcastrel.a').exists():
            build = work / 'host'
            build.mkdir()
            shutil.copyfile(ROOT / 'probe.cpp', build / 'probe.cpp')
            (build / 'CMakeLists.txt').write_text("""cmake_minimum_required(VERSION 3.20)
project(RookBenchmark LANGUAGES CXX)
find_package(CastleVM CONFIG REQUIRED)
add_executable(vm probe.cpp)
target_compile_options(vm PRIVATE -O2)
target_compile_definitions(vm PRIVATE BENCH_VM)
target_link_libraries(vm PRIVATE CastleVM::castle)
""")
            execute(['cmake', '-S', build, '-B', build / 'build', f'-DCMAKE_PREFIX_PATH={sdk}'])
            execute(['cmake', '--build', build / 'build'])
            shutil.copy2(build / 'build/vm', work / 'vm')
        else:
            libs = [sdk / 'lib/libcastle.a', sdk / 'lib/libcastle_runtime.a']
            execute([*flags, '-DBENCH_VM', *libs, '-pthread', '-o', work / 'vm'])


def prepare_game(name, engine, folder):
    example = engine / 'examples' / name
    flags = ['--headless', '--frames', str(GAMES[name])]
    if name == 'citadel':
        entry = folder / 'citadel.rook'
        shutil.copyfile(example.with_suffix('.rook'), entry)
    else:
        entry = folder / 'src/main.rook'
        shutil.copytree(example / 'src', entry.parent)
        flags.extend(['--assets', example / 'assets', '--input', example / 'perfect.input'])
    loop = (engine / 'lib/game.rook').read_text()
    for before, after in [('    app.init()', '    app.init()\n    beginSample(0)'),
                          ('        present()', '        present()\n        frameSample()'),
                          ('    app.shutdown()', '    endSample(frame())\n    app.shutdown()')]:
        if loop.count(before) != 1:
            raise ValueError(f"Update the frame probe for {before.strip()}")
        loop = loop.replace(before, after)
    (entry.parent / 'game.rook').write_text(HEADER + loop)
    return entry, flags


def build(name, sdk, work, opts):
    folder = work / name
    folder.mkdir()
    commands = {}
    flags = []
    if name in GAMES:
        source, flags = prepare_game(name, opts.engine, folder)
    else:
        source = folder / 'main.rook'
        source.write_text(HEADER + (ROOT / 'cases' / f'{name}.rook').read_text())
        for label, lang, standard, compiler in [('c', 'c', 'c11', CC), ('cpp', 'c++', 'c++20', CXX)]:
            binary = folder / label
            execute([compiler, '-x', lang, '-std=' + standard, '-O3', '-ffp-contract=off',
                     '-D' + name.upper(), ROOT / 'reference.c', '-c', '-o', folder / 'kernel.o'])
            execute([CXX, folder / 'kernel.o', work / 'probe.o', '-o', binary])
            commands[label] = [binary]
    rook = sdk / 'bin/rook'
    binary = folder / 'native'
    execute([rook, 'build', source, '--native', '--link', work / 'probe.o', '-o', binary,
             *opts.native_flag])
    commands['native'] = [binary, *flags]
    if opts.vm:
        rbc = folder / 'sample.rbc'
        execute([rook, 'build', source, '-o', rbc])
        commands['vm'] = [work / 'vm', rbc, *flags]
    return commands


def measure(name, commands, opts):
    samples = {label: [] for label in commands}
    answers = {}
    picture = None
    for i in range(-opts.warmup, opts.samples):
        seed = 17 + i % 7
        order = list(commands)
        offset = i % len(order)
        for label in order[offset:] + order[:offset]:
            args = commands[label].copy()
            if name in GAMES and i == 0:
                png = args[0].parent / f'{name}-{label}.png'
                args.extend(['--screenshot', png])
            p = execute(args, seed)
            readings = [line for line in p.stderr.splitlines() if line.startswith('BENCH ')]
            if len(readings) != 1:
                raise RuntimeError(f'{name} {label}: missing or duplicate timing sample\n{p.stderr}')
            result, ns, count, size, rss, *frames = map(int, readings[0].split()[1:])
            limit = ALLOCATION_LIMITS.get(name)
            if opts.check_allocations and label == 'native' and limit is not None and count > limit:
                raise ValueError(f'{name}: expected at most {limit} native allocations, observed {count}')
            if len(frames) != GAMES.get(name, 0) or (frames and result != len(frames)):
                raise ValueError(f"{name}: incorrect number of frames ({len(frames)})")
            answer = [result, p.stdout]
            if answers.setdefault(seed, answer) != answer:
                raise ValueError(f"{name} {label} seed {seed}: {answer} != {answers[seed]}")
            if name in GAMES and i == 0:
                digest = hashlib.sha256(png.read_bytes()).hexdigest()
                if picture and picture != digest:
                    raise ValueError(f'{name}: VM and native screenshots differ')
                picture = digest
            if i >= 0:
                samples[label].append(dict(ns=ns, allocations=count, bytes=size, rss_kib=rss,
                                           frames_ns=frames, seed=seed))
    output = dict(answers=answers, picture_sha256=picture, targets={})
    for label, group in samples.items():
        medians = {key: statistics.median(s[key] for s in group)
                   for key in ('ns', 'allocations', 'bytes', 'rss_kib')}
        medians['binary_bytes'] = commands[label][int(label == 'vm')].stat().st_size
        frames = sorted(t for s in group for t in s['frames_ns'])
        if frames:
            medians['median_frame_ns'] = statistics.median(frames)
            medians['mean_frame_ns'] = statistics.mean(frames)
            medians['p99_frame_ns'] = frames[math.ceil(len(frames) * .99) - 1]
        output['targets'][label] = dict(metrics=medians, samples=group)
        print(f"{name:12} {label:8} {medians['ns']/1e6:10.4f} ms "
              f"{medians['allocations']:10.0f} alloc {medians['rss_kib']:7.0f} KiB", flush=True)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True, help='installed Rook SDK prefix')
    parser.add_argument('--games-sdk', type=Path, help='installed Castrel SDK prefix')
    parser.add_argument('--engine', type=Path, help='Castrel checkout containing examples')
    parser.add_argument('--vm', action='store_true', help='also run bytecode with the same probes')
    parser.add_argument('--samples', type=int, default=30)
    parser.add_argument('--warmup', type=int, default=3)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--cases', choices=[*KERNELS, *GAMES], nargs='+')
    parser.add_argument('--native-flag', action='append', default=[])
    parser.add_argument('--check-allocations', action='store_true',
                        help='enforce the allocation budget of each local native kernel')
    opts = parser.parse_args()
    if opts.samples <= 0 or opts.warmup < 0:
        parser.error('invalid sample or warmup count')
    if bool(opts.engine) != bool(opts.games_sdk):
        parser.error('provide both --engine and --games-sdk')
    cases = opts.cases or (KERNELS + (list(GAMES) if opts.engine else []))
    if set(cases) & GAMES.keys() and not opts.engine:
        parser.error('game benchmarks require --engine and --games-sdk')
    opts.out.parent.mkdir(exist_ok=True, parents=True)
    result = dict(samples=opts.samples, warmup=opts.warmup, machine=platform.platform(),
                  cc=execute([CC, '--version']).stdout.splitlines()[0],
                  cxx=execute([CXX, '--version']).stdout.splitlines()[0],
                  rook=execute([opts.sdk / 'bin/rook', '--version']).stdout.strip(),
                  native_flags=opts.native_flag, cases={})
    with tempfile.TemporaryDirectory(prefix='rook bench ') as tmp:
        for name in cases:
            game = name in GAMES
            sdk = (opts.games_sdk if game else opts.sdk).resolve()
            work = Path(tmp) / ('games' if game else 'kernels')
            if not work.exists():
                build_probe(sdk, work, opts.vm)
            commands = build(name, sdk, work, opts)
            result['cases'][name] = measure(name, commands, opts)
            opts.out.write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
