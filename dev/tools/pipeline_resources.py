"""Task-owned process cleanup and bounded, file-scoped Linux cache advice.

Never shuts down WSL, trims another process, deletes artifacts or drops global
caches. A failed/unsupported action is evidence, not successful reclamation.
"""
from __future__ import annotations

import os
import stat
import time
import uuid
import json
import sys
import runpy
from contextlib import contextmanager
from pathlib import Path

TOKEN_KEY = 'FRAME_PIPELINE_RESOURCE_TOKEN'
ROOT_KEY = 'FRAME_PIPELINE_RESOURCE_ROOT'


def managed_entry(root, *, cache_root=None, completion_report=None):
    """Re-enter standalone tools under one owner, including exceptional exits.

    Nested entries inherit ownership. WSL starts its own native owner; no host
    process attempts to inspect or terminate processes in another OS.
    """
    if os.environ.get(TOKEN_KEY) or '--plan' in sys.argv or '--help' in sys.argv:
        return
    with artifact_lease(root), resource_session(root, cache_root=cache_root, completion_report=completion_report):
        runpy.run_path(sys.argv[0], run_name='__main__')
    raise SystemExit(0)


@contextmanager
def artifact_lease(root):
    """Serialize native tool owners before advising their shared artifacts."""
    import hashlib
    import tempfile
    key = hashlib.sha256(str(Path(root).resolve()).encode()).hexdigest()
    path = Path(tempfile.gettempdir()) / ('frame-artifacts-' + key + '.lock')
    with path.open('a+b') as stream:
        if os.name == 'nt':
            import msvcrt
            if stream.tell() == 0:
                stream.write(b'0'); stream.flush()
            stream.seek(0)
            # The OS blocking lock, not a retry timer, owns contention.
            import ctypes
            import ctypes.wintypes as wt
            class Overlapped(ctypes.Structure):
                _fields_ = [('Internal', ctypes.c_size_t), ('InternalHigh', ctypes.c_size_t),
                            ('Offset', wt.DWORD), ('OffsetHigh', wt.DWORD), ('hEvent', wt.HANDLE)]
            kernel = ctypes.WinDLL('kernel32', use_last_error=True)
            kernel.LockFileEx.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.POINTER(Overlapped)]
            kernel.UnlockFileEx.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.POINTER(Overlapped)]
            handle = msvcrt.get_osfhandle(stream.fileno()); overlap = Overlapped()
            if not kernel.LockFileEx(handle, 2, 0, 1, 0, ctypes.byref(overlap)):
                raise ctypes.WinError(ctypes.get_last_error())
            try:
                yield
            finally:
                kernel.UnlockFileEx(handle, 0, 1, 0, ctypes.byref(overlap))
        else:
            import fcntl
            fcntl.flock(stream, fcntl.LOCK_EX)
            try:
                yield
            finally:
                fcntl.flock(stream, fcntl.LOCK_UN)


def memory_snapshot():
    import psutil
    memory = psutil.virtual_memory()
    return {'available_bytes': memory.available, 'used_bytes': memory.used,
            'cached_bytes': getattr(memory, 'cached', None)}


@contextmanager
def resource_session(root, *, cache_root=None, completion_report=None):
    """Standalone test/build entries use the same owner as the stage runner.

    Nested build entries inherit the outer invocation, not a competing owner.
    Reports are UUID-named; simultaneous sessions never overwrite each other.
    """
    if os.environ.get(TOKEN_KEY):
        yield
        return
    owner = PipelineResources()
    previous = {key: os.environ.get(key) for key in (TOKEN_KEY, ROOT_KEY)}
    environment = owner.environment(os.environ, root)
    os.environ.update({key: environment[key] for key in previous})
    try:
        yield
    finally:
        error = sys.exc_info()[1]
        original_error = error is not None and not (isinstance(error, SystemExit) and error.code in (None, 0))
        for key, value in previous.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
        receipt = owner.finish(cache_root=cache_root)
        directory = Path(root) / 'build/verification/resources'
        directory.mkdir(parents=True, exist_ok=True)
        (directory / (owner.token + '.json')).write_text(
            json.dumps(receipt, indent=2), encoding='utf-8')
        if completion_report is not None and Path(completion_report).is_file():
            target = Path(completion_report)
            report = json.loads(target.read_text(encoding='utf-8'))
            report['resource_cleanup'] = receipt
            if receipt['remaining']:
                report.update(status='failed', error='Task-owned resource cleanup incomplete')
            target.write_text(json.dumps(report, indent=2), encoding='utf-8')
        if receipt['remaining'] and not original_error:
            raise RuntimeError('Task-owned resources did not exit; see resource receipt')


class PipelineResources:
    def __init__(self):
        self.token = uuid.uuid4().hex
        self.roots = set()
        self.started_ns = time.time_ns()
        self.before = memory_snapshot()
        self.unreadable = set()

    def environment(self, environment, root, *, preserve=False):
        result = dict(environment)
        # Interactive descendants are explicitly transferred to the user.
        result.pop(TOKEN_KEY, None)
        result.pop(ROOT_KEY, None)
        if not preserve:
            root = str(Path(root).resolve())
            self.roots.add(root)
            result.update({TOKEN_KEY: self.token, ROOT_KEY: root})
        return result

    def owns(self, process):
        import psutil
        try:
            if process.pid == os.getpid():
                return False
            environment = process.environ()
            return (environment.get(TOKEN_KEY) == self.token
                    and environment.get(ROOT_KEY) in self.roots
                    and bool(process.exe()))
        except (psutil.Error, OSError):
            self.unreadable.add(process.pid)
            return False

    def finish(self, *, cache_root=None):
        import psutil
        receipt = {'before': self.before, 'terminated': [], 'remaining': [],
                   'cache': {'status': 'skipped-no-exclusive-snapshot'}}
        owned = []
        for process in psutil.process_iter():
            if not self.owns(process):
                continue
            try:
                identity = (process.pid, process.create_time(), process.exe())
                # Recheck birth, executable and invocation token immediately
                # before signaling. Never infer ownership from name/parent PID.
                current = psutil.Process(identity[0])
                if (current.create_time(), current.exe()) != identity[1:] or not self.owns(current):
                    continue
                current.terminate()
                owned.append((current, identity))
            except (psutil.Error, OSError) as error:
                receipt['remaining'].append({'pid': process.pid, 'reason': type(error).__name__})
        _, alive = psutil.wait_procs([item[0] for item in owned], timeout=3)
        for process, identity in owned:
            row = {'pid': identity[0], 'created': identity[1], 'executable': identity[2]}
            if process in alive:
                receipt['remaining'].append({**row, 'reason': 'termination-not-confirmed'})
            else:
                receipt['terminated'].append(row)
        # No global action if any task-owned process is still using resources.
        if cache_root is not None and not receipt['remaining']:
            receipt['cache'] = advise_completed_files(Path(cache_root), self.started_ns)
        receipt['after'] = memory_snapshot()
        receipt['unreadable_process_count'] = len(self.unreadable)
        receipt['ownership_boundary'] = 'invocation-token-root-birth-executable'
        return receipt


def advise_completed_files(root, started_ns, *, max_files=8192, max_bytes=8 * 1024**3):
    """Caller MUST still hold the snapshot's exclusive transaction lease.

    POSIX advice only applies to regular, non-symlink artifacts changed during
    this invocation. Dirty/mapped pages may remain; advised bytes != freed RAM.
    """
    if not hasattr(os, 'posix_fadvise'):
        return {'status': 'unsupported', 'advised_bytes': 0}
    root = root.resolve()
    receipt = {'status': 'completed', 'files': 0, 'advised_bytes': 0, 'errors': 0}
    scanned = 0
    for relative in ('build', 'dist', 'ui_runtime/runtime'):
        boundary = root / relative
        if boundary.is_symlink() or not boundary.is_dir():
            continue
        for directory, dirs, files in os.walk(boundary, followlinks=False):
            scanned += 1
            if scanned > max_files:
                receipt['status'] = 'bounded'
                return receipt
            dirs[:] = [name for name in dirs if not (Path(directory) / name).is_symlink()]
            for name in files:
                scanned += 1
                if scanned > max_files or receipt['advised_bytes'] >= max_bytes:
                    receipt['status'] = 'bounded'
                    return receipt
                path = Path(directory) / name
                try:
                    if not path.resolve().is_relative_to(root):
                        continue
                    descriptor = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
                    try:
                        info = os.fstat(descriptor)
                        if (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1
                                or info.st_mtime_ns < started_ns):
                            continue
                        length = min(info.st_size, max_bytes - receipt['advised_bytes'])
                        if length:
                            os.posix_fadvise(descriptor, 0, length, os.POSIX_FADV_DONTNEED)
                            receipt['files'] += 1
                            receipt['advised_bytes'] += length
                    finally:
                        os.close(descriptor)
                except OSError:
                    receipt['errors'] += 1
    return receipt
