"""Measure an isolated Qt MIME batch candidate; this is not product acceptance.

The probe uses Qt's real weighted filename matching for every name. The sampled
helper is disposable and its entire memory belongs to the proposed design; the
parent application is deliberately not replaced or trimmed by this diagnostic.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--directory', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--repeat', type=int, default=3)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    directory = args.directory.resolve(strict=True)
    if not exe.is_file() or not directory.is_dir() or args.output.exists() or not 1 <= args.repeat <= 10:
        parser.error('Supply an executable, directory, fresh output, and 1..10 repeats')
    names = sorted(p.name for p in directory.iterdir() if p.is_file())
    # Include weighted multi-suffix and case probes without depending on user paths.
    names += ['image.svg', 'image.svg.gz', 'archive.tar.gz', 'README', 'unknown.probe', 'IMAGE.JPEG']
    if len(names) > 4096:
        raise SystemExit('More than 4096 names; use a smaller representative directory')
    payload = json.dumps(names, ensure_ascii=True, separators=(',', ':')).encode('utf-8')
    if len(payload) > 1024 * 1024:
        raise SystemExit('Batch exceeds the 1 MiB admission bound')
    import psutil
    from native_memory_regions import private_resident_bytes
    from measure_total_workload import linux_private_residency
    def private_bytes(pid):
        if sys.platform == 'win32':
            return private_resident_bytes(pid)
        if sys.platform.startswith('linux'):
            value = linux_private_residency(pid)
            return sum(value) if value else None
        return None
    environment = os.environ.copy()
    if sys.platform == 'win32':
        environment['PATH'] = str(Path('C:/Qt/6.11.1/msvc2022_64/bin')) + os.pathsep + environment.get('PATH', '')
    source_hash = hashlib.sha256(exe.read_bytes()).hexdigest()
    runs = []
    for _ in range(args.repeat):
        start = time.perf_counter_ns()
        with tempfile.TemporaryFile() as output, tempfile.TemporaryFile() as errors:
            process = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=output,
                                       stderr=errors, env=environment,
                                       creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
            process.stdin.write(payload)
            process.stdin.close()
            peak = 0
            missing = 0
            try:
                sampled = psutil.Process(process.pid)
                birth = sampled.create_time()
            except psutil.Error:
                sampled = None
                birth = None
            deadline = time.monotonic() + 30
            while process.poll() is None:
                if time.monotonic() > deadline:
                    process.kill()
                    process.wait()
                    raise TimeoutError('MIME classification exceeded 30 seconds')
                try:
                    resident = private_bytes(process.pid) if sampled and sampled.create_time() == birth else None
                except psutil.Error:
                    resident = None
                if resident is None:
                    missing += 1
                else:
                    peak = max(peak, resident)
                time.sleep(.005)
            output.seek(0); errors.seek(0)
            stdout, stderr = output.read(), errors.read()
        if process.returncode:
            raise RuntimeError(f'probe exited {process.returncode}: {stderr.decode(errors="replace")}')
        result = json.loads(stdout)
        if len(result['flags']) != len(names):
            raise ValueError('batch did not produce one result per name')
        runs.append({'elapsedNs': time.perf_counter_ns() - start, 'classifierNs': result['elapsedNs'],
                     'peakPrivateResidentBytes': peak or None, 'missingSamples': missing, 'flags': result['flags']})
    if hashlib.sha256(exe.read_bytes()).hexdigest() != source_hash:
        raise RuntimeError('probe executable changed while measuring')
    if any(run['flags'] != runs[0]['flags'] for run in runs):
        raise RuntimeError('classification changed between identical batches')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps({'diagnosticOnly': True, 'inputCount': len(names),
        'inputSha256': hashlib.sha256(payload).hexdigest(), 'binarySha256': source_hash,
        'sampleIntervalMs': 5, 'runs': runs,
        'limitations': ['disposable helper only', 'sampled peak is a lower bound',
                        'does not measure a browser first frame or process-tree total']}, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
