"""Fail closed before native input can launch a non-isolated application."""
from contextlib import contextmanager
import ctypes
import subprocess
import sys

CAPABILITY = b"CRoundedFrame.InteractiveAcceptance.v1"


def require_isolated_entry(executable, environment):
    probe_environment = dict(environment)
    probe_environment['CRF_NATIVE_ISOLATION_PROBE'] = '1'
    try:
        result = subprocess.run([str(executable), '--application-info'],
                                env=probe_environment, capture_output=True,
                                timeout=10, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError('Isolated native acceptance entry is unavailable; build CRoundedFrameAcceptance first.') from error
    if result.returncode or result.stdout.strip() != CAPABILITY:
        raise RuntimeError('Isolated native acceptance entry is missing or stale; build CRoundedFrameAcceptance first.')
    return [str(executable), '--interactive-acceptance', '--no-state']


@contextmanager
def locked_isolated_entry(executable, environment):
    """Keep the probed Windows binary immutable until its child has started."""
    handle = None
    if sys.platform == 'win32':
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        create = kernel.CreateFileW
        create.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                           ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
        create.restype = ctypes.c_void_p
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        kernel.CloseHandle.restype = ctypes.c_int
        handle = create(str(executable), 0x80000000, 0x1, None, 3, 0x80, None)
        if handle in (None, ctypes.c_void_p(-1).value):
            raise RuntimeError('Cannot lock the isolated acceptance executable; wait for the current build to finish.')
    try:
        yield require_isolated_entry(executable, environment)
    finally:
        if handle is not None:
            kernel.CloseHandle(handle)
