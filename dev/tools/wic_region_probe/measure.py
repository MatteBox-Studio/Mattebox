"""Measure a disposable WIC crop probe, optionally compare exact BGRA bytes.

The reference, when provided, must be tightly packed premultiplied BGRA for
the same source rectangle and frame. This does not test automatic orientation,
multi-frame composition, ICC conversion, or prove a codec scratch bound.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--rect', nargs=4, type=int, required=True, metavar=('X', 'Y', 'W', 'H'))
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--reference', type=Path)
    parser.add_argument('--timeout', type=int, default=60)
    args = parser.parse_args()
    if sys.platform != 'win32':
        parser.error('This probe uses Windows Imaging Component')
    exe, source = args.exe.resolve(strict=True), args.input.resolve(strict=True)
    if args.output_dir.exists():
        parser.error('Choose a new output directory to preserve previous evidence')
    args.output_dir.mkdir(parents=True)
    output = args.output_dir.resolve()
    result_file = output / 'crop.bgra'
    import psutil
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from native_memory_regions import private_resident_bytes
    start = time.perf_counter_ns()
    with (output / 'stderr.txt').open('wb') as errors:
        process = subprocess.Popen([str(exe), str(source), *map(str, args.rect), str(result_file)],
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=errors,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        owned = psutil.Process(process.pid)
        birth = owned.create_time()
        samples, peak, missing = 0, 0, 0
        deadline = time.monotonic() + args.timeout
        while process.poll() is None:
            if time.monotonic() > deadline:
                process.kill()
                process.wait()
                raise TimeoutError('Owned WIC crop process exceeded its time limit')
            try:
                value = private_resident_bytes(process.pid) if owned.create_time() == birth else None
            except psutil.Error:
                value = None
            if value is None:
                missing += 1
            else:
                peak = max(peak, value)
            samples += 1
            time.sleep(.005)
        code = process.wait()
    elapsed = time.perf_counter_ns() - start
    reference = args.reference.resolve(strict=True) if args.reference else None
    report = {'diagnosticOnly': True, 'sourceSha256': digest(source), 'probeSha256': digest(exe),
              'rect': args.rect, 'exitCode': code, 'elapsedNs': elapsed, 'samples': samples,
              'missingSamples': missing, 'sampleIntervalMs': 5, 'sampledPrivateResidentPeakBytes': peak or None,
              'outputBytes': result_file.stat().st_size if result_file.exists() else None,
              'outputSha256': digest(result_file) if result_file.exists() else None,
              'referenceSha256': digest(reference) if reference else None,
              'pixelsMatch': digest(reference) == digest(result_file) if reference and result_file.exists() else None,
              'limitations': ['sampled process peak is a lower bound', 'frame zero only',
                              'no automatic orientation or ICC transform', 'not production acceptance']}
    (output / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    if code or (reference and not report['pixelsMatch']):
        raise SystemExit('Probe or reference comparison failed; diagnostic files were preserved')


if __name__ == '__main__':
    main()
