"""Compare paired benchmark reports. Timings are advisory unless --strict is set."""
import argparse
import json
from pathlib import Path
import sys


def compare(before, after, strict=False):
    if before['cases'].keys() != after['cases'].keys():
        raise ValueError('run both versions with the same set of cases')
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
