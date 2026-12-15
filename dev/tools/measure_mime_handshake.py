"""Measure the isolated single-helper handshake; no application acceptance."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import threading
import time

from native_memory_regions import private_resident_bytes

parser = argparse.ArgumentParser()
parser.add_argument('--exe', type=Path, required=True)
parser.add_argument('--directory', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--repeat', type=int, default=3)
args = parser.parse_args()
if os.name != 'nt':
    raise SystemExit('This diagnostic currently uses Windows private-resident sampling')
if args.output.exists() or not 1 <= args.repeat <= 10:
    raise SystemExit('Use a fresh output and 1..10 repeats')
names = sorted(path.name for path in args.directory.iterdir() if path.is_file())
names += ['image.svg', 'image.svg.gz', 'archive.tar.gz', 'README', 'unknown.probe', 'IMAGE.JPEG']
payload = json.dumps(names, ensure_ascii=True, separators=(',', ':')).encode() + b'\n'
environment = os.environ.copy()
environment['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + environment.get('PATH', '')
runs = []
for _ in range(args.repeat):
    start = time.perf_counter_ns()
    process = subprocess.Popen([str(args.exe.resolve())], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, env=environment, creationflags=subprocess.CREATE_NO_WINDOW)
    samples = []
    def sample():
        while process.poll() is None:
            value = private_resident_bytes(process.pid)
            if value is not None:
                samples.append(value)
            time.sleep(.005)
    observer = threading.Thread(target=sample, daemon=True)
    observer.start()
    process.stdin.write(payload)
    process.stdin.flush()
    first = process.stdout.readline()
    first_ns = time.perf_counter_ns() - start
    process.stdin.write(b'verify\n')
    process.stdin.flush()
    final = process.stdout.readline()
    process.stdin.close()
    code = process.wait(timeout=30)
    observer.join()
    if code or not json.loads(final)['ok'] or len(json.loads(first)['flags']) != len(names):
        raise SystemExit('Handshake failed')
    runs.append({'firstNs': first_ns, 'completeNs': time.perf_counter_ns()-start,
                 'peakPrivateResidentBytes': max(samples, default=0), 'sampleCount': len(samples)})
args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text(json.dumps({'diagnosticOnly': True, 'monitorWaitSimulated': True,
                                   'nameCount': len(names), 'runs': runs}, indent=2)+'\n', encoding='utf-8')
