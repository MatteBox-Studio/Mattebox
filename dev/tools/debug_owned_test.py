"""Capture access-violation evidence from one owned Windows test process.

Run inside isolated_windows_desktop.py. Never attach to existing processes.
This is a separate reproduction, not the original failure. The dump contains
thread contexts at the stopped debug event; exception code, address, chance
and thread ID are recorded separately. Dumps may contain sensitive memory.
"""
import argparse
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import subprocess
import sys
import time


class ExceptionRecord(C.Structure):
    pass


ExceptionRecord._fields_ = [('code', W.DWORD), ('flags', W.DWORD),
    ('record', C.c_void_p), ('address', C.c_void_p), ('count', W.DWORD),
    ('information', C.c_size_t * 15)]


class ExceptionInfo(C.Structure):
    _fields_ = [('record', ExceptionRecord), ('first', W.DWORD)]


class DebugPayload(C.Union):
    _fields_ = [('exception', ExceptionInfo), ('raw', C.c_ubyte * 160)]


class DebugEvent(C.Structure):
    _fields_ = [('code', W.DWORD), ('pid', W.DWORD), ('tid', W.DWORD),
                ('payload', DebugPayload)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path)
    parser.add_argument('--case', help='explicitly supported test case for the selected executable')
    parser.add_argument('--self-test', action='store_true', help='run a disposable crashing Python child')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--timeout', type=int, default=180)
    args = parser.parse_args()
    if args.self_test and (args.exe or args.case):
        parser.error('--self-test cannot be combined with --exe or --case')
    args.output = args.output.resolve()
    exe = Path(sys.executable).resolve() if args.self_test else args.exe.resolve() if args.exe else None
    cases = {'workspacememorytests.exe': ('warmPageViewAndChildChurnWithoutHotMemoryTrimming',),
             'foldertabrecoverytests.exe': ('partialPreviewDoesNotTreatExistingOffscreenRowsAsNew','pendingGrowthReportsFailureAndCanRecover'),
             'foldertabcachetests.exe': ('inactiveMutationDuringPendingCaptureIsCommitted',)}
    allowed = cases.get(exe.name.lower(), ()) if exe and not args.self_test else ()
    case = args.case or (allowed[0] if allowed else None)
    if sys.platform != 'win32' or C.sizeof(C.c_void_p) != 8 or not exe or (not args.self_test and case not in allowed) or not exe.is_file() or not 1 <= args.timeout <= 600:
        parser.error('64-bit Windows, an allowed test executable/case and bounded timeout required')
    # Refuse operation on the user's current input desktop even if invoked directly.
    from isolated_windows_desktop import Desktop
    desktop = Desktop()
    current = desktop.name(desktop.check(desktop.user.GetThreadDesktop(desktop.kernel.GetCurrentThreadId())))
    if current == desktop.input_name() or not current.startswith('CRoundedFrame-test-'):
        raise RuntimeError('Owned non-input test desktop required')
    # A fresh directory is mandatory: never overwrite a previous failure or
    # user file, including when two diagnostic runs are started concurrently.
    args.output.mkdir(parents=True, exist_ok=False)
    print(json.dumps({'evidence_kind': 'separate-reproduction',
        'original_failure_modified': False, 'dump_may_contain_memory': True}), flush=True)
    kernel = C.WinDLL('kernel32', use_last_error=True)
    dbghelp = C.WinDLL('dbghelp', use_last_error=True)
    kernel.WaitForDebugEvent.argtypes = [C.POINTER(DebugEvent), W.DWORD]
    kernel.WaitForDebugEvent.restype = W.BOOL
    kernel.ContinueDebugEvent.argtypes = [W.DWORD, W.DWORD, W.DWORD]
    kernel.ContinueDebugEvent.restype = W.BOOL
    kernel.DebugSetProcessKillOnExit.argtypes = [W.BOOL]
    kernel.DebugSetProcessKillOnExit.restype = W.BOOL
    kernel.CloseHandle.argtypes = [W.HANDLE]
    dbghelp.MiniDumpWriteDump.argtypes = [W.HANDLE, W.DWORD, W.HANDLE, W.DWORD, C.c_void_p, C.c_void_p, C.c_void_p]
    dbghelp.MiniDumpWriteDump.restype = W.BOOL
    env = os.environ.copy()
    env['FRAME_MEMORY_SINGLE_WINDOW'] = '1'
    env['FRAME_WORKSPACE_MEMORY_REPORT'] = str(args.output / 'single-window-memory.json')
    command = ([str(exe), '-c', 'import ctypes; ctypes.memset(0, 1, 1)'] if args.self_test else
               [str(exe), case, '-o', str(args.output / 'reproduction-test.txt') + ',txt'])
    process = subprocess.Popen(command, env=env, cwd=str(exe.parent), creationflags=0x00000002 | 0x08000000)
    kernel.DebugSetProcessKillOnExit(True)
    import msvcrt
    records = []
    started = time.monotonic()
    exit_code = None
    pending = None
    try:
        while time.monotonic() - started < args.timeout:
            event = DebugEvent()
            if not kernel.WaitForDebugEvent(C.byref(event), 100):
                error = C.get_last_error()
                if error == 121:
                    continue
                raise C.WinError(error)
            if event.pid != process.pid:
                raise RuntimeError('Unexpected process debug event')
            pending = (event.pid, event.tid)
            status = 0x00010002  # DBG_CONTINUE
            if event.code == 1:
                info = event.payload.exception
                code = int(info.record.code)
                if code == 0xC0000005:
                    chance = 'first' if info.first else 'second'
                    path = args.output / ('access-violation-%s-%d.dmp' % (chance, len(records)))
                    with path.open('xb') as stream:
                        handle = msvcrt.get_osfhandle(stream.fileno())
                        # Capture stopped thread contexts; event metadata is kept
                        # separately because DEBUG_EVENT has no remote EXCEPTION_POINTERS.
                        ok = dbghelp.MiniDumpWriteDump(W.HANDLE(process._handle), process.pid, W.HANDLE(handle),
                            0x00001000 | 0x00000020 | 0x00000004, None, None, None)
                        if not ok:
                            raise C.WinError(C.get_last_error())
                    records.append({'chance': chance, 'pid': event.pid, 'tid': event.tid,
                        'code': hex(code), 'address': hex(info.record.address or 0), 'dump': str(path)})
                    print(json.dumps(records[-1]), flush=True)
                # Let the target handle first-chance exceptions; preserve normal
                # unhandled behavior for a second-chance event.
                if code != 0x80000003:
                    status = 0x80010001  # DBG_EXCEPTION_NOT_HANDLED
            elif event.code == 5:
                exit_code = int.from_bytes(bytes(event.payload.raw[:4]), 'little')
            # Debug-event file handles are debugger-owned and must be closed.
            if event.code in (3, 6):
                handle = C.c_void_p.from_buffer_copy(bytes(event.payload.raw[:C.sizeof(C.c_void_p)])).value
                if handle:
                    kernel.CloseHandle(handle)
            if not kernel.ContinueDebugEvent(event.pid, event.tid, status):
                raise C.WinError(C.get_last_error())
            pending = None
            if exit_code is not None:
                break
        if exit_code is None:
            raise TimeoutError('Owned test exceeded timeout')
    finally:
        if process.poll() is None:
            process.kill()
        # A debuggee cannot finish termination while a debug event is stopped.
        if pending:
            kernel.ContinueDebugEvent(*pending, 0x80010001)
        deadline = time.monotonic() + 5
        while process.poll() is None and time.monotonic() < deadline:
            event = DebugEvent()
            if kernel.WaitForDebugEvent(C.byref(event), 100):
                kernel.ContinueDebugEvent(event.pid, event.tid, 0x00010002)
        process.wait(timeout=5)
        (args.output / 'debug-events.json').write_text(json.dumps(records, indent=2), encoding='utf-8')
    if args.self_test:
        return 0 if records and exit_code else 1
    return 1 if records or exit_code else 0


if __name__ == '__main__':
    raise SystemExit(main())
