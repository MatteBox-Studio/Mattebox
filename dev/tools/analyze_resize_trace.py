"""Correlate existing frame and shadow diagnostics without desktop input."""
import argparse
import json
from pathlib import Path
import re
import statistics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('--dpr', type=float, required=True)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    last_shadow = None
    compared = 0
    mismatches = []
    native_records = 0
    painted_commit_mismatches = []
    costs = []
    for number, line in enumerate(args.trace.read_text(encoding='utf-8').splitlines(), 1):
        match = re.search(r'widgets-frame-native current QSize\((\d+), (\d+)\) painted QSize\((\d+), (\d+)\) committed QSize\((\d+), (\d+)\)', line)
        if match:
            native_records += 1
            sizes = tuple(map(int, match.groups()))
            if sizes[:2] == sizes[2:4] and sizes[2:4] != sizes[4:6]:
                painted_commit_mismatches.append({'line': number, 'sizes': sizes})
        match = re.search(r'external-shadow sync target=\d+ rect=-?\d+,-?\d+ (\d+)x(\d+)', line)
        if match:
            last_shadow = tuple(map(int, match.groups()))
        match = re.search(r'sizing phases raster=([\d.]+) copy=([\d.]+) upload=([\d.]+) position=([\d.]+)', line)
        if match:
            costs.append(sum(map(float, match.groups())))
        match = re.search(r'widgets-frame size=(\d+)x(\d+).*qwindow=QSize\((\d+), (\d+)\) backing=QSize\((\d+), (\d+)\)', line)
        if not match or last_shadow is None:
            continue
        values = tuple(map(int, match.groups()))
        # A newer native size arriving during dispatch is not a committed frame.
        if values[:2] != values[2:4] or values[:2] != values[4:6]:
            continue
        compared += 1
        error = max(abs(native-logical*args.dpr)
                    for native, logical in zip(last_shadow, values[:2]))
        if error > 1:
            mismatches.append({'line': number, 'max_error_px': error,
                               'logical': values[:2], 'shadow_target': last_shadow})
    report = {'scope': 'diagnostic-commit-order-not-DWM-pixels',
        'stable_frame_records': compared, 'logical_shadow_candidates': mismatches,
        'native_frame_records': native_records,
        'painted_commit_mismatches': painted_commit_mismatches,
        'shadow_update_samples': len(costs),
        'shadow_update_median_ms': statistics.median(costs) if costs else None,
        'shadow_update_p95_ms': sorted(costs)[int((len(costs)-1)*.95)] if costs else None,
        'shadow_update_maximum_ms': max(costs) if costs else None}
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps({key: value for key, value in report.items()
                      if key != 'logical_shadow_candidates'}, indent=2))
    if not native_records or painted_commit_mismatches:
        raise SystemExit('Missing native frame evidence or painted/committed mismatch')


if __name__ == '__main__':
    main()
