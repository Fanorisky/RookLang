#!/usr/bin/env python3
"""Build and measure matching Rook, C11 and C++20 programs on Linux."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
KERNELS = sorted(p.stem for p in (ROOT / 'cases').glob('*.rk'))
ALLOCATION_LIMITS = dict(allocation=0, arithmetic=0, calls=0, dynamic=1, dynamic32=1,
                         entity=0, matrix=0, matrix32=0, particles=0, particles32=0,
                         recursion=0, replay=0, vector=0)
GAMES = {'chess': 60}
HEADER = """extern fn beginSample(unused: Int) -> Int
extern fn endSample(result: Int)
extern fn frameSample()
"""
CC = os.getenv('CC', 'cc')
CXX = os.getenv('CXX', 'c++')
SCHEMA_VERSION = 2
CMAKE_CONFIG_SUFFIXES = {
    'debug': 'DEBUG',
    'minsizerel': 'MINSIZEREL',
    'release': 'RELEASE',
    'relwithdebinfo': 'RELWITHDEBINFO',
}


def execute(args, seed=17):
    env = dict(os.environ, ROOK_BENCH_SEED=str(seed), CC=CC, CXX=CXX)
    env.pop('ROOK_HOME', None)
    p = subprocess.run(args, text=True, capture_output=True, timeout=180, env=env)
    if p.returncode:
        raise RuntimeError(f"{args}\n{p.stdout}\n{p.stderr}")
    return p


def sha256_file(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def git_info(path):
    """Capture an exact source revision and a digest of any local worktree changes."""
    path = Path(path).resolve()
    if not path.is_dir():
        return {'available': False, 'path_exists': False}

    def git(*args):
        return subprocess.run(['git', '-C', str(path), *args], check=True,
                              capture_output=True).stdout

    try:
        # MSYS2 Git prints absolute paths that native Windows programs cannot open.
        root = (path / os.fsdecode(git('rev-parse', '--show-cdup')).strip()).resolve()
        revision = os.fsdecode(git('rev-parse', 'HEAD')).strip()
        status = git('status', '--porcelain=v1', '-z', '--untracked-files=all')
        patch = git('diff', '--binary', 'HEAD', '--')
        untracked = git('ls-files', '--others', '--exclude-standard', '-z')
    except (OSError, subprocess.CalledProcessError) as exc:
        return {'available': False, 'path_exists': True, 'error': type(exc).__name__}

    untracked_digests = []
    for name in filter(None, untracked.split(b'\0')):
        relative = os.fsdecode(name)
        file = root / relative
        if file.is_file():
            untracked_digests.append((relative, sha256_file(file)))
        elif file.is_symlink():
            target = os.readlink(file).encode()
            untracked_digests.append((relative, hashlib.sha256(target).hexdigest()))
    untracked_digests.sort()
    return {
        'available': True,
        'revision': revision,
        'clean': not status,
        'status_sha256': hashlib.sha256(status).hexdigest(),
        'tracked_patch_sha256': hashlib.sha256(patch).hexdigest() if patch else None,
        'untracked_file_count': len(untracked_digests),
        'untracked_sha256': hashlib.sha256(
            json.dumps(untracked_digests, separators=(',', ':')).encode()).hexdigest(),
    }


def cmake_values(path):
    values = {}
    if not Path(path).is_file():
        return values
    for line in Path(path).read_text(errors='replace').splitlines():
        if not line or line.startswith(('#', '//')) or '=' not in line or ':' not in line:
            continue
        key, value = line.split('=', 1)
        values[key.rsplit(':', 1)[0]] = value
    return values


def cmake_config_suffix(build_type):
    return CMAKE_CONFIG_SUFFIXES.get(build_type.strip().casefold())


def dependency_pin(root, name):
    """Read the parent Git tree, an exported revision or a legacy archive pin."""
    root = Path(root)
    dependency = root / 'deps' / name
    if (root / '.git').exists():
        try:
            record = subprocess.check_output(['git', '-C', root, 'ls-tree', 'HEAD', '--',
                                              f'deps/{name}'], text=True, stderr=subprocess.DEVNULL)
        except (OSError, subprocess.CalledProcessError):
            record = ''
        match = re.match(r'160000 commit ([0-9a-f]{40,64})\t', record)
        if match:
            return {'kind': 'git_submodule', 'commit': match[1]}
    revision = dependency / '.revision'
    if revision.is_file():
        commit = revision.read_text().strip()
        if re.fullmatch(r'[0-9a-f]{40,64}', commit):
            return {'kind': 'source_package', 'commit': commit}
    config = root / 'deps' / f'{name}.cmake'
    result = {'config_sha256': sha256_file(config) if config.is_file() else None}
    if not config.is_file():
        return result
    values = {}
    for key, value in re.findall(r'^\s*set\((UPSTREAM_COMMIT|ARCHIVE_SHA256)\s+([^\s)]+)\s*\)',
                                 config.read_text(), re.MULTILINE):
        values[key] = value.strip('"')
    result['commit'] = values.get('UPSTREAM_COMMIT')
    result['archive_sha256'] = values.get('ARCHIVE_SHA256')
    archive = root / 'deps' / f'{name}.tar.gz'
    result['archive_present'] = archive.is_file()
    if archive.is_file():
        actual = sha256_file(archive)
        result['archive_sha256_actual'] = actual
        result['archive_matches_pin'] = actual == result.get('archive_sha256')
    return result


def cmake_sdk_cache(prefix, dependency):
    """Accept only the immediate build tree that installed this SDK and owns its pin."""
    prefix = Path(prefix).resolve()
    build_dir = prefix.parent
    cache_path = build_dir / 'CMakeCache.txt'
    cache = cmake_values(cache_path)
    expected_project = {'CastleVM': 'RookLang', 'RookLang': 'CastrelEngine'}.get(dependency)
    if not cache or Path(cache.get('CMAKE_CACHEFILE_DIR', '')).resolve() != build_dir:
        return None, {}, None
    if expected_project and cache.get('CMAKE_PROJECT_NAME') != expected_project:
        return None, {}, None
    source_value = cache.get('CMAKE_HOME_DIRECTORY')
    if not source_value:
        return None, {}, None
    source = Path(source_value)
    if not source.is_dir() or not dependency_pin(source, dependency).get('commit'):
        return None, {}, None
    return cache_path, cache, source


def selected_dependency_info(source, build_dir, dependency, override, declared):
    if not source:
        return {'kind': 'unknown'}
    if override:
        selected_source = Path(override).expanduser().resolve()
        selected = {'kind': 'source_override', 'source_state': git_info(selected_source)}
        if dependency == 'RookLang' and selected_source.is_dir():
            transitive_pin = dependency_pin(selected_source, 'CastleVM')
            if transitive_pin.get('commit'):
                selected['transitive_castlevm_pin'] = transitive_pin
        return selected

    if declared.get('kind') in ('git_submodule', 'source_package'):
        directory = Path(source) / 'deps' / dependency
        selected = {'kind': declared['kind'], 'present': (directory / 'CMakeLists.txt').is_file()}
        if (directory / '.git').exists():
            selected['source_state'] = git_info(directory)
            selected['matches_pin'] = selected['source_state'].get('revision') == declared['commit']
        elif selected['present']:
            selected['source_tree'] = tree_info(directory)
        if dependency == 'RookLang' and selected['present']:
            selected['transitive_castlevm_pin'] = dependency_pin(directory, 'CastleVM')
        return selected

    archive = declared.get('archive_sha256_actual') or declared.get('archive_sha256')
    selected = {'kind': 'pinned_archive', 'archive_sha256': archive}
    if archive and len(archive) >= 16:
        extracted = Path(build_dir) / '_deps' / f'{dependency}-{archive[:16]}'
        if extracted.is_dir():
            selected['source_tree'] = tree_info(extracted)
            if dependency == 'RookLang':
                transitive_pin = dependency_pin(extracted, 'CastleVM')
                if transitive_pin.get('commit'):
                    selected['transitive_castlevm_pin'] = transitive_pin
    return selected


def sdk_info(prefix, dependency, override_key, selected_config=None):
    """Record SDK bytes and only CMake metadata from its matching build tree."""
    prefix = Path(prefix).resolve()
    cache_path, cache, source = cmake_sdk_cache(prefix, dependency)
    build_dir = prefix.parent
    override = cache.get(override_key, '')
    build_type = cache.get('CMAKE_BUILD_TYPE', '')
    available_configs = [name.casefold() for name in
                         cache.get('CMAKE_CONFIGURATION_TYPES', '').split(';') if name]
    if available_configs:
        if not selected_config:
            raise ValueError(f'{prefix}: multi-config SDK requires --sdk-config or --games-sdk-config')
        if selected_config.casefold() not in available_configs:
            raise ValueError(f'{prefix}: {selected_config} is not an available CMake configuration')
    elif build_type:
        if selected_config and selected_config.casefold() != build_type.casefold():
            raise ValueError(f'{prefix}: selected configuration does not match CMAKE_BUILD_TYPE')
        selected_config = build_type
    suffix = cmake_config_suffix(selected_config or '')
    flag_keys = ['CMAKE_C_FLAGS', 'CMAKE_CXX_FLAGS', 'CMAKE_EXE_LINKER_FLAGS',
                 'CMAKE_SHARED_LINKER_FLAGS', 'CMAKE_MODULE_LINKER_FLAGS']
    configurations = ('DEBUG', 'MINSIZEREL', 'RELEASE', 'RELWITHDEBINFO')
    flag_keys.extend(f'CMAKE_{kind}_FLAGS_{configuration}'
                     for kind in ('C', 'CXX', 'EXE_LINKER', 'SHARED_LINKER', 'MODULE_LINKER')
                     for configuration in configurations)
    toolchain = cache.get('CMAKE_TOOLCHAIN_FILE', '')
    info = {
        'rook_binary': file_info(prefix / 'bin' / 'rook'),
        'tree': tree_info(prefix) if prefix.is_dir() else None,
        'cmake_cache_found': bool(cache_path),
        'cmake_cache': {key: cache[key] for key in (
            'CMAKE_GENERATOR', 'CMAKE_BUILD_TYPE', 'CMAKE_PROJECT_NAME',
            'CMAKE_CONFIGURATION_TYPES', 'CMAKE_C_COMPILER_TARGET', 'CMAKE_CXX_COMPILER_TARGET',
            'ROOK_EXTRA_NATIVE_FLAGS', 'ROOK_SANITIZE') if key in cache},
        'cmake_compilers': {
            'c': command_info(cache.get('CMAKE_C_COMPILER')),
            'cxx': command_info(cache.get('CMAKE_CXX_COMPILER')),
        },
        'compiler_launchers': {
            name: Path(cache[name].split(';', 1)[0]).name for name in (
                'CMAKE_C_COMPILER_LAUNCHER', 'CMAKE_CXX_COMPILER_LAUNCHER') if cache.get(name)
        },
        'sysroot_configured': bool(cache.get('CMAKE_SYSROOT')),
        'sysroot_path_sha256': hashlib.sha256(os.fsencode(cache['CMAKE_SYSROOT'])).hexdigest()
        if cache.get('CMAKE_SYSROOT') else None,
        'toolchain_file_sha256': sha256_file(toolchain) if toolchain and Path(toolchain).is_file()
        else None,
        'cmake_flags': {key: cache[key] for key in flag_keys if key in cache},
        'active_configuration_flags': {
            'build_type': build_type or None,
            'selected_configuration': selected_config,
            'c_flags': ' '.join(filter(None, (cache.get('CMAKE_C_FLAGS', ''),
                                               cache.get(f'CMAKE_C_FLAGS_{suffix}', '') if suffix else ''))),
            'cxx_flags': ' '.join(filter(None, (cache.get('CMAKE_CXX_FLAGS', ''),
                                                 cache.get(f'CMAKE_CXX_FLAGS_{suffix}', '')
                                                 if suffix else ''))),
            'exe_linker_flags': ' '.join(filter(None, (
                cache.get('CMAKE_EXE_LINKER_FLAGS', ''),
                cache.get(f'CMAKE_EXE_LINKER_FLAGS_{suffix}', '') if suffix else ''))),
            'shared_linker_flags': ' '.join(filter(None, (
                cache.get('CMAKE_SHARED_LINKER_FLAGS', ''),
                cache.get(f'CMAKE_SHARED_LINKER_FLAGS_{suffix}', '') if suffix else ''))),
            'module_linker_flags': ' '.join(filter(None, (
                cache.get('CMAKE_MODULE_LINKER_FLAGS', ''),
                cache.get(f'CMAKE_MODULE_LINKER_FLAGS_{suffix}', '') if suffix else ''))),
        },
        'configured_source_current_state': git_info(source) if source else None,
        'declared_dependency_pin': dependency_pin(source, dependency) if source else None,
        'selected_dependency': selected_dependency_info(
            source, build_dir, dependency, override,
            dependency_pin(source, dependency) if source else {}),
    }
    for name in ('libcastle.a', 'libcastle_runtime.a', 'libcastrel.a'):
        candidate = prefix / 'lib' / name
        if candidate.is_file():
            info.setdefault('libraries', {})[name] = file_info(candidate)
    return info


def file_info(path):
    path = Path(path)
    if not path.is_file():
        return None
    return {'bytes': path.stat().st_size, 'sha256': sha256_file(path)}


def tree_info(root):
    root = Path(root)
    files = [(path.relative_to(root).as_posix(), sha256_file(path))
             for path in sorted(root.rglob('*')) if path.is_file()]
    encoded = json.dumps(files, separators=(',', ':'), ensure_ascii=False).encode()
    return {'file_count': len(files), 'sha256': hashlib.sha256(encoded).hexdigest()}


def command_info(command):
    if not command:
        return None
    name = Path(command).name
    try:
        result = subprocess.run([command, '--version'], capture_output=True, text=True,
                                check=True, timeout=20)
    except (OSError, subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
        return {'command': name, 'available': False, 'error': type(exc).__name__}
    return {
        'command': name,
        'version_output': (result.stdout + result.stderr).strip(),
    }


def machine_info():
    cpu = platform.processor() or None
    try:
        for line in Path('/proc/cpuinfo').read_text(errors='replace').splitlines():
            if ':' in line and line.split(':', 1)[0].strip().lower() in (
                    'model name', 'hardware', 'cpu model', 'model'):
                cpu = line.split(':', 1)[1].strip()
                if line.split(':', 1)[0].strip().lower() == 'model name':
                    break
    except OSError:
        pass
    os_release = {}
    try:
        for line in Path('/etc/os-release').read_text(errors='replace').splitlines():
            if '=' in line and not line.startswith('#'):
                key, value = line.split('=', 1)
                os_release[key] = value.strip().strip('"')
    except OSError:
        pass
    return {
        'platform': platform.platform(),
        'system': platform.system(),
        'release': platform.release(),
        'machine': platform.machine(),
        'cpu_model': cpu,
        'logical_cpus': os.cpu_count(),
        'os_name': os_release.get('PRETTY_NAME'),
    }


def game_source(path):
    # --engine can point to an older Castrel checkout.
    legacy = path.with_suffix('.rook')
    return legacy if not path.is_file() and legacy.is_file() else path


def workload_info(name, engine=None):
    """Hash the benchmark source and the game inputs that feed a case."""
    files = []

    def add(path, label):
        path = Path(path)
        if path.is_file():
            files.append((label, file_info(path)['sha256']))

    add(ROOT / 'run.py', 'benchmarks/run.py')
    add(ROOT / 'probe.cpp', 'benchmarks/probe.cpp')
    add(ROOT / 'reference.c', 'benchmarks/reference.c')
    if name in KERNELS:
        add(ROOT / 'cases' / f'{name}.rk', f'benchmarks/cases/{name}.rk')
    if name in GAMES and engine:
        engine = Path(engine)
        example = engine / 'examples' / name
        if example.is_dir():
            for path in sorted(p for p in example.rglob('*') if p.is_file()):
                add(path, f'CastrelEngine/examples/{name}/{path.relative_to(example)}')
        else:
            path = game_source(example.with_suffix('.rk'))
            add(path, f'CastrelEngine/examples/{path.name}')
        for path in (engine / 'lib').rglob('*'):
            if path.suffix in ('.rk', '.rook'):
                add(path, f'CastrelEngine/{path.relative_to(engine)}')
    files.sort()
    encoded = json.dumps(files, separators=(',', ':'), ensure_ascii=False).encode()
    return {'sha256': hashlib.sha256(encoded).hexdigest(),
            'files': [{'path': name, 'sha256': digest} for name, digest in files]}


def renderer_info(stderr):
    result = {}
    for line in stderr.splitlines():
        if line.startswith('Castrel OpenGL: '):
            result['driver'] = line.removeprefix('Castrel OpenGL: ').strip()
        elif line.startswith('Castrel renderer='):
            for field in line.split()[1:]:
                if '=' in field:
                    key, value = field.split('=', 1)
                    if key == 'renderer':
                        result['backend'] = value
    return result


def frame_metrics(frames):
    if not frames:
        return {}
    frames = sorted(frames)
    return {
        'median_frame_ns': statistics.median(frames),
        'mean_frame_ns': statistics.mean(frames),
        'p95_frame_ns': frames[math.ceil(len(frames) * .95) - 1],
        'p99_frame_ns': frames[math.ceil(len(frames) * .99) - 1],
    }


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


def prepare_game(name, engine, folder, renderer='auto'):
    example = engine / 'examples' / name
    flags = ['--headless', '--frames', str(GAMES[name]), '--renderer', renderer, '--render-stats']
    if not example.is_dir():
        source = game_source(example.with_suffix('.rk'))
        entry = folder / source.name
        shutil.copyfile(source, entry)
    else:
        shutil.copytree(example / 'src', folder / 'src')
        entry = game_source(folder / 'src/main.rk')
        flags.extend(['--assets', example / 'assets'])
    # Otherwise imports in game.* can load a second game.rk from the SDK.
    shutil.copytree(engine / 'lib', entry.parent, dirs_exist_ok=True)
    game = game_source(entry.parent / 'game.rk')
    loop = game.read_text()
    for before, after in [('    app.init()', '    app.init()\n    beginSample(0)'),
                          ('        present()', '        present()\n        frameSample()'),
                          ('    app.shutdown()', '    endSample(frame())\n    app.shutdown()')]:
        if loop.count(before) != 1:
            raise ValueError(f"Update the frame probe for {before.strip()}")
        loop = loop.replace(before, after)
    game.write_text(HEADER + loop)
    return entry, flags


def build(name, sdk, work, opts):
    folder = work / name
    folder.mkdir()
    commands = {}
    flags = []
    if name in GAMES:
        source, flags = prepare_game(name, opts.engine, folder, opts.renderer)
    else:
        source = folder / 'main.rk'
        source.write_text(HEADER + (ROOT / 'cases' / f'{name}.rk').read_text())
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
            measured_renderer = None
            if name in GAMES and i >= 0:
                measured_renderer = renderer_info(p.stderr)
                if not measured_renderer.get('backend'):
                    raise RuntimeError(f'{name} {label}: missing renderer information in --render-stats output')
                if measured_renderer['backend'] == 'gl' and not measured_renderer.get('driver'):
                    raise RuntimeError(f'{name} {label}: missing OpenGL driver information')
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
                sample = dict(ns=ns, allocations=count, bytes=size, rss_kib=rss,
                              frames_ns=frames, seed=seed)
                if measured_renderer is not None:
                    sample['renderer'] = measured_renderer
                samples[label].append(sample)
    output = dict(answers=answers, picture_sha256=picture, targets={})
    for label, group in samples.items():
        medians = {key: statistics.median(s[key] for s in group)
                   for key in ('ns', 'allocations', 'bytes', 'rss_kib')}
        medians['binary_bytes'] = commands[label][int(label == 'vm')].stat().st_size
        frames = [t for s in group for t in s['frames_ns']]
        medians.update(frame_metrics(frames))
        if frames:
            medians['first_frame_ns'] = statistics.median(s['frames_ns'][0] for s in group)
        if len(frames) > len(group):
            medians['median_after_first_ns'] = statistics.median(
                t for s in group for t in s['frames_ns'][1:])
        executable = commands[label][0]
        artifacts = {'executable': file_info(executable)}
        if label == 'vm' and len(commands[label]) > 1:
            artifacts['bytecode'] = file_info(commands[label][1])
        output['targets'][label] = dict(metrics=medians, samples=group, artifacts=artifacts)
        print(f"{name:12} {label:8} {medians['ns']/1e6:10.4f} ms "
              f"{medians['allocations']:10.0f} alloc {medians['rss_kib']:7.0f} KiB", flush=True)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True, help='installed Rook SDK prefix')
    parser.add_argument('--sdk-config', help='configuration installed into --sdk (multi-config CMake)')
    parser.add_argument('--games-sdk', type=Path, help='installed Castrel SDK prefix')
    parser.add_argument('--games-sdk-config', help='configuration installed into --games-sdk')
    parser.add_argument('--engine', type=Path, help='Castrel checkout containing examples')
    parser.add_argument('--vm', action='store_true', help='also run bytecode with the same probes')
    parser.add_argument('--samples', type=int, default=30)
    parser.add_argument('--warmup', type=int, default=3)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--cases', choices=[*KERNELS, *GAMES], nargs='+')
    parser.add_argument('--renderer', choices=['auto', 'gl', 'software'], default='auto',
                        help='Castrel game renderer (default: auto)')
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
    cc_version = execute([CC, '--version'])
    cxx_version = execute([CXX, '--version'])
    rook_version = execute([opts.sdk / 'bin/rook', '--version']).stdout.strip()
    engine = Path(opts.engine).resolve() if opts.engine else None
    result = dict(
        schema_version=SCHEMA_VERSION,
        created_at_utc=datetime.now(timezone.utc).isoformat(),
        samples=opts.samples,
        warmup=opts.warmup,
        machine=platform.platform(),
        cc=cc_version.stdout.splitlines()[0],
        cxx=cxx_version.stdout.splitlines()[0],
        rook=rook_version,
        native_flags=opts.native_flag,
        provenance={
            'machine': machine_info(),
            'sources': {
                'runner_rook_source': git_info(ROOT.parent),
                'runner_rook_declared_castlevm_pin': dependency_pin(ROOT.parent, 'CastleVM'),
                'castrel_engine_source': git_info(engine) if engine else None,
                'castrel_engine_declared_rook_pin': dependency_pin(engine, 'RookLang')
                if engine else None,
            },
            'sdks': {
                'rook': sdk_info(opts.sdk, 'CastleVM', 'ROOK_CASTLEVM_SOURCE', opts.sdk_config),
                'castrel': sdk_info(opts.games_sdk, 'RookLang', 'CASTREL_ROOK_SOURCE',
                                    opts.games_sdk_config)
                if opts.games_sdk else None,
            },
            'tools': {
                'cc': {'command': Path(CC).name,
                       'version_output': (cc_version.stdout + cc_version.stderr).strip()},
                'cxx': {'command': Path(CXX).name,
                        'version_output': (cxx_version.stdout + cxx_version.stderr).strip()},
                'rook_version': rook_version,
                'python': sys.version,
            },
            'build_recipe': {
                'probe_cxx_flags': ['-O2', '-std=c++20'],
                'reference_c_flags': ['-std=c11', '-O3', '-ffp-contract=off'],
                'reference_cxx_flags': ['-std=c++20', '-O3', '-ffp-contract=off'],
                'rook_build_flags': ['--native', '--link probe.o', *opts.native_flag],
                'rook_sdk_configuration': opts.sdk_config,
                'castrel_sdk_configuration': opts.games_sdk_config,
                'vm_enabled': opts.vm,
                'renderer': opts.renderer if engine else None,
            },
            'run': {
                'cases': cases,
                'samples': opts.samples,
                'warmup': opts.warmup,
                'warmup_seeds': [17 + i % 7 for i in range(-opts.warmup, 0)],
                'measured_seeds': [17 + i % 7 for i in range(opts.samples)],
                'target_order': 'rotates by loop index for each sample',
                'vm': opts.vm,
                'screenshot_capture': 'first measured sample per target for game cases',
                'renderer': opts.renderer if engine else None,
                'game_runtime_flags': {
                    name: ['--headless', '--frames', str(GAMES[name]), '--renderer', opts.renderer,
                           '--render-stats', '--assets', f'<engine>/examples/{name}/assets']
                    for name in cases if name in GAMES
                },
                'check_allocations': opts.check_allocations,
            },
            'workloads': {name: workload_info(name, engine) for name in cases},
        },
        cases={})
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
