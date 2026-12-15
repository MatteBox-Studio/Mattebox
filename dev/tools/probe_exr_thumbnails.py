"""Measure an owned, headless thumbnail helper with Windows job peak accounting."""
import argparse
import base64
import ctypes
from ctypes import wintypes as W
import json
from pathlib import Path
import subprocess
import time
from build_environment import background_process_options
from isolated_windows_desktop import ExtendedLimits


def measure(executable, source, output):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    for name, args, result in (
        ('CreateJobObjectW', [W.LPVOID, W.LPCWSTR], W.HANDLE),
        ('SetInformationJobObject', [W.HANDLE, ctypes.c_int, W.LPVOID, W.DWORD], W.BOOL),
        ('AssignProcessToJobObject', [W.HANDLE, W.HANDLE], W.BOOL),
        ('QueryInformationJobObject', [W.HANDLE, ctypes.c_int, W.LPVOID, W.DWORD, W.LPVOID], W.BOOL),
        ('CloseHandle', [W.HANDLE], W.BOOL),
    ):
        function = getattr(kernel, name)
        function.argtypes, function.restype = args, result
    job = kernel.CreateJobObjectW(None, None)
    if not job:
        raise ctypes.WinError(ctypes.get_last_error())
    process = None
    try:
        limits = ExtendedLimits()
        limits.basic.flags = 0x2000 | 0x100  # kill-on-close, process committed-memory cap
        limits.processMemory = 256 * 1024 * 1024
        if not kernel.SetInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits)):
            raise ctypes.WinError(ctypes.get_last_error())
        start = time.perf_counter()
        process = subprocess.Popen([str(executable), '--file-shell-host'], stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   **background_process_options())
        # The helper waits for EOF on stdin. Assign the fresh owned handle before
        # supplying input, so no decode can race the memory accounting/limit.
        if not kernel.AssignProcessToJobObject(job, W.HANDLE(int(process._handle))):
            raise ctypes.WinError(ctypes.get_last_error())
        request = {'operation': 'thumbnail', 'directory': str(source), 'side': 256}
        stdout, stderr = process.communicate(json.dumps(request).encode(), timeout=12)
        elapsed = (time.perf_counter() - start) * 1000
        result = json.loads(stdout)
        if process.returncode or not result.get('ok'):
            raise RuntimeError('Owned thumbnail helper failed: ' + stderr.decode('utf-8', errors='replace'))
        if not kernel.QueryInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits), None):
            raise ctypes.WinError(ctypes.get_last_error())
        output.write_bytes(base64.b64decode(result.pop('image')))
        return dict(result, source=str(source), output=str(output), elapsed_ms=round(elapsed, 3),
                    peak_committed_bytes=int(limits.peakProcessMemory),
                    peak_semantics='Windows job PeakProcessMemoryUsed, includes helper startup',
                    process_memory_limit_bytes=int(limits.processMemory))
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.communicate()
        kernel.CloseHandle(job)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--samples', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    report = [measure(args.executable.resolve(), source.resolve(), args.output / (source.stem + '.png'))
              for source in sorted(args.samples.glob('*.exr'))]
    if not report:
        raise SystemExit('No real EXR samples found')
    (args.output / 'result.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report, indent=2))
