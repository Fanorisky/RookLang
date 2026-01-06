"""Compare paired benchmark reports. Timings are advisory unless --strict is set."""
import argparse
import json
from pathlib import Path
import sys


def renderer_signature(report, case_name, target_name):
    target = report['cases'][case_name]['targets'][target_name]
    samples = target.get('samples', [])
    if not samples:
        raise ValueError(f'{case_name}/{target_name}: renderer samples missing from schema v2 report')
    signatures = set()
    for sample in samples:
        info = sample.get('renderer')
        if not isinstance(info, dict) or not info.get('backend'):
            raise ValueError(f'{case_name}/{target_name}: renderer info missing from schema v2 sample')
        if info['backend'] == 'gl' and not info.get('driver'):
            raise ValueError(f'{case_name}/{target_name}: OpenGL driver missing from schema v2 sample')
        signatures.add((info['backend'], info.get('driver')))
    if len(signatures) != 1:
        raise ValueError(f'{case_name}/{target_name}: renderer/driver changed within the run')
    return signatures.pop()


def cmake_configuration(sdk):
    if not isinstance(sdk, dict):
        return None
    cache = sdk.get('cmake_cache') or {}
    active = sdk.get('active_configuration_flags') or {}
    if cache.get('CMAKE_CONFIGURATION_TYPES') and not active.get('selected_configuration'):
        raise ValueError('multi-config SDK report is missing its selected configuration')
    cache_keys = ('CMAKE_GENERATOR', 'CMAKE_BUILD_TYPE', 'CMAKE_PROJECT_NAME',
                  'CMAKE_C_COMPILER_TARGET', 'CMAKE_CXX_COMPILER_TARGET',
                  'ROOK_EXTRA_NATIVE_FLAGS', 'ROOK_SANITIZE')
    keys = ('cmake_cache_found', 'cmake_compilers',
            'compiler_launchers', 'sysroot_configured', 'sysroot_path_sha256',
            'toolchain_file_sha256',
            'active_configuration_flags')
    result = {key: sdk.get(key) for key in keys}
    result['cmake_cache'] = {key: cache[key] for key in cache_keys if key in cache}
    return result


def workload_hashes(report):
    workloads = (report.get('provenance') or {}).get('workloads', {})
    return {name: details.get('sha256') for name, details in workloads.items()}


def check_run_compatibility(before, after):
    # Source revisions and compiled SDK bytes are deliberately omitted: a
    # candidate is expected to change them. The measurement environment and
    # protocol must remain the same for a timing comparison.
    if before.get('schema_version', 0) < 2 or after.get('schema_version', 0) < 2:
        return
    old_provenance = before.get('provenance') or {}
    new_provenance = after.get('provenance') or {}
    old_tools = old_provenance.get('tools') or {}
    new_tools = new_provenance.get('tools') or {}
    old_sdks = old_provenance.get('sdks') or {}
    new_sdks = new_provenance.get('sdks') or {}
    old_run = old_provenance.get('run') or {}
    new_run = new_provenance.get('run') or {}
    checks = (
        ('host CPU/OS', old_provenance.get('machine'), new_provenance.get('machine')),
        ('benchmark compiler versions',
         {key: old_tools.get(key) for key in ('cc', 'cxx', 'python')},
         {key: new_tools.get(key) for key in ('cc', 'cxx', 'python')}),
        ('native compiler flags', before.get('native_flags'), after.get('native_flags')),
        ('SDK CMake configuration',
         {key: cmake_configuration(old_sdks.get(key)) for key in ('rook', 'castrel')},
         {key: cmake_configuration(new_sdks.get(key)) for key in ('rook', 'castrel')}),
        ('benchmark protocol',
         {key: old_run.get(key) for key in (
             'samples', 'warmup', 'warmup_seeds', 'measured_seeds', 'target_order', 'vm',
             'renderer', 'game_runtime_flags', 'check_allocations')},
         {key: new_run.get(key) for key in (
             'samples', 'warmup', 'warmup_seeds', 'measured_seeds', 'target_order', 'vm',
             'renderer', 'game_runtime_flags', 'check_allocations')}),
        ('workload inputs', workload_hashes(before), workload_hashes(after)),
    )
    for name, old, new in checks:
        if old != new:
            raise ValueError(f'{name} differ between schema v2 reports')


def check_renderer_compatibility(before, after):
    # Legacy reports remain readable; renderer matching is enforced when both
    # artifacts carry the schema v2 sample metadata.
    if before.get('schema_version', 0) < 2 or after.get('schema_version', 0) < 2:
        return
    before_games = (before.get('provenance') or {}).get('run', {}).get('game_runtime_flags', {})
    after_games = (after.get('provenance') or {}).get('run', {}).get('game_runtime_flags', {})
    for name in set(before_games) | set(after_games):
        if name not in before['cases'] or name not in after['cases']:
            raise ValueError(f'{name}: game workload is missing from one report')
        old_targets = before['cases'][name]['targets']
        new_targets = after['cases'][name]['targets']
        if old_targets.keys() != new_targets.keys():
            raise ValueError(f'{name}: target mismatch')
        for target in old_targets:
            old = renderer_signature(before, name, target)
            new = renderer_signature(after, name, target)
            if old != new:
                raise ValueError(f'{name}/{target}: renderer/driver changed ({old} -> {new})')


def compare(before, after, strict=False):
    if before['cases'].keys() != after['cases'].keys():
        raise ValueError('run both versions with the same set of cases')
    check_run_compatibility(before, after)
    check_renderer_compatibility(before, after)
    regressions = []
    print('case         target     old ms    new ms   speedup   new/C    allocations (old -> new)')
    for name, case in before['cases'].items():
        current = after['cases'][name]
        for field in ('answers', 'picture_sha256'):
            if case[field] != current[field]:
                raise ValueError(f'{name}: {field} changed')
        if case['targets'].keys() != current['targets'].keys():
            raise ValueError(f'{name}: target mismatch')
        for target in ('native', 'vm'):
            if target not in case['targets']:
                continue
            old, new = [v['targets'][target]['metrics'] for v in (case, current)]
            ratio = new['ns'] / old['ns']
            ref = current['targets'].get('c')
            relative = f"{new['ns']/ref['metrics']['ns']:6.2f}" if ref else '     -'
            print(f"{name:12} {target:6} {old['ns']/1e6:9.4f} {new['ns']/1e6:9.4f}"
                  f" {1/ratio:8.2f}x  {relative}  {old['allocations']:9.0f} -> {new['allocations']:9.0f}")
            if ratio > 1.05:
                regressions.append(f"{name}/{target} +{(ratio-1)*100:.1f}%")
    if regressions:
        print('Recheck on an idle machine: ' + ', '.join(regressions), file=sys.stderr)
    return int(strict and bool(regressions))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before', type=Path)
    parser.add_argument('after', type=Path)
    parser.add_argument('--strict', action='store_true', help='fail on >5%% median time increases')
    args = parser.parse_args()
    sys.exit(compare(json.loads(args.before.read_text()), json.loads(args.after.read_text()), args.strict))
