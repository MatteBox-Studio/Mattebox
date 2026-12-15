"""Run native window contracts on an owned non-input desktop, never switch it."""
import argparse
import ctypes
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid


class StartupInfo(ctypes.Structure):
    _fields_ = [('cb', W.DWORD), ('lpReserved', W.LPWSTR), ('lpDesktop', W.LPWSTR),
                ('lpTitle', W.LPWSTR), ('dwX', W.DWORD), ('dwY', W.DWORD),
                ('dwXSize', W.DWORD), ('dwYSize', W.DWORD),
                ('dwXCountChars', W.DWORD), ('dwYCountChars', W.DWORD),
                ('dwFillAttribute', W.DWORD), ('dwFlags', W.DWORD),
                ('wShowWindow', W.WORD), ('cbReserved2', W.WORD),
                ('lpReserved2', ctypes.c_void_p), ('hStdInput', W.HANDLE),
                ('hStdOutput', W.HANDLE), ('hStdError', W.HANDLE)]


class ProcessInfo(ctypes.Structure):
    _fields_ = [('hProcess', W.HANDLE), ('hThread', W.HANDLE),
                ('dwProcessId', W.DWORD), ('dwThreadId', W.DWORD)]


class BasicLimits(ctypes.Structure):
    _fields_ = [('processTime', ctypes.c_longlong), ('jobTime', ctypes.c_longlong),
                ('flags', W.DWORD), ('minWorkingSet', ctypes.c_size_t),
                ('maxWorkingSet', ctypes.c_size_t), ('activeProcesses', W.DWORD),
                ('affinity', ctypes.c_size_t), ('priority', W.DWORD),
                ('scheduling', W.DWORD)]


class IoCounters(ctypes.Structure):
    _fields_ = [(name, ctypes.c_ulonglong) for name in
                ('readOps', 'writeOps', 'otherOps', 'readBytes', 'writeBytes', 'otherBytes')]


class ExtendedLimits(ctypes.Structure):
    _fields_ = [('basic', BasicLimits), ('io', IoCounters),
                ('processMemory', ctypes.c_size_t), ('jobMemory', ctypes.c_size_t),
                ('peakProcessMemory', ctypes.c_size_t), ('peakJobMemory', ctypes.c_size_t)]


class Desktop:
    def __init__(self):
        self.user = ctypes.WinDLL('user32', use_last_error=True)
        self.kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        signatures = (
            (self.user, 'CreateDesktopW', [W.LPCWSTR, W.LPCWSTR, ctypes.c_void_p, W.DWORD, W.DWORD, ctypes.c_void_p], W.HANDLE),
            (self.user, 'CloseDesktop', [W.HANDLE], W.BOOL),
            (self.user, 'OpenInputDesktop', [W.DWORD, W.BOOL, W.DWORD], W.HANDLE),
            (self.user, 'GetThreadDesktop', [W.DWORD], W.HANDLE),
            (self.user, 'GetUserObjectInformationW', [W.HANDLE, ctypes.c_int, ctypes.c_void_p, W.DWORD, ctypes.POINTER(W.DWORD)], W.BOOL),
            (self.kernel, 'CreateJobObjectW', [ctypes.c_void_p, W.LPCWSTR], W.HANDLE),
            (self.kernel, 'SetInformationJobObject', [W.HANDLE, ctypes.c_int, ctypes.c_void_p, W.DWORD], W.BOOL),
            (self.kernel, 'QueryInformationJobObject', [W.HANDLE, ctypes.c_int, ctypes.c_void_p, W.DWORD, ctypes.POINTER(W.DWORD)], W.BOOL),
            (self.kernel, 'CreateProcessW', [W.LPCWSTR, W.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, W.BOOL, W.DWORD, ctypes.c_void_p, W.LPCWSTR, ctypes.POINTER(StartupInfo), ctypes.POINTER(ProcessInfo)], W.BOOL),
            (self.kernel, 'AssignProcessToJobObject', [W.HANDLE, W.HANDLE], W.BOOL),
            (self.kernel, 'ResumeThread', [W.HANDLE], W.DWORD),
            (self.kernel, 'WaitForSingleObject', [W.HANDLE, W.DWORD], W.DWORD),
            (self.kernel, 'GetExitCodeProcess', [W.HANDLE, ctypes.POINTER(W.DWORD)], W.BOOL),
            (self.kernel, 'TerminateProcess', [W.HANDLE, W.UINT], W.BOOL),
            (self.kernel, 'TerminateJobObject', [W.HANDLE, W.UINT], W.BOOL),
            (self.kernel, 'CloseHandle', [W.HANDLE], W.BOOL),
            (self.kernel, 'GetCurrentThreadId', [], W.DWORD),
        )
        for library, name, arguments, result in signatures:
            function = getattr(library, name)
            function.argtypes, function.restype = arguments, result

    def check(self, result):
        if not result:
            raise ctypes.WinError(ctypes.get_last_error())
        return result

    def name(self, handle):
        value = ctypes.create_unicode_buffer(32768)
        length = W.DWORD()
        self.check(self.user.GetUserObjectInformationW(handle, 2, value, ctypes.sizeof(value), ctypes.byref(length)))
        return value.value

    def input_name(self):
        handle = self.check(self.user.OpenInputDesktop(0, False, 1))
        try:
            return self.name(handle)
        finally:
            self.check(self.user.CloseDesktop(handle))

    def run(self, command, log, timeout):
        import msvcrt
        import psutil
        from native_memory_regions import private_resident_bytes
        before = self.input_name()
        name = 'CRoundedFrame-test-' + uuid.uuid4().hex
        # Deliberately omit DESKTOP_SWITCHDESKTOP access.
        desktop = self.check(self.user.CreateDesktopW(name, None, None, 0, 0xC7, None))
        job = None
        process = ProcessInfo()
        assigned = False
        try:
            if self.name(desktop) == before:
                raise RuntimeError('Owned desktop must not be the input desktop')
            job = self.check(self.kernel.CreateJobObjectW(None, None))
            limits = ExtendedLimits()
            limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            self.check(self.kernel.SetInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits)))
            with open(log, 'wb') as output, open(os.devnull, 'rb') as input_stream:
                os.set_inheritable(output.fileno(), True)
                os.set_inheritable(input_stream.fileno(), True)
                startup = StartupInfo()
                startup.cb = ctypes.sizeof(startup)
                startup.lpDesktop = 'WinSta0\\' + name
                startup.dwFlags = 0x100  # STARTF_USESTDHANDLES
                startup.hStdInput = msvcrt.get_osfhandle(input_stream.fileno())
                startup.hStdOutput = startup.hStdError = msvcrt.get_osfhandle(output.fileno())
                child_command = [sys.executable, str(Path(__file__).resolve()),
                                 '--child-desktop', name, '--', *command]
                arguments = ctypes.create_unicode_buffer(subprocess.list2cmdline(child_command))
                self.check(self.kernel.CreateProcessW(None, arguments, None, None, True,
                    0x08000004, None, None, ctypes.byref(startup), ctypes.byref(process)))
                # Assign while suspended, so no descendant can escape cleanup.
                self.check(self.kernel.AssignProcessToJobObject(job, process.hProcess))
                assigned = True
                if self.kernel.ResumeThread(process.hThread) == 0xFFFFFFFF:
                    self.check(False)
                observed_private = 0
                observed_processes = set()
                deadline = time.monotonic() + timeout
                while True:
                    wait = self.kernel.WaitForSingleObject(process.hProcess, 50)
                    if wait == 0:
                        break
                    if wait != 258:
                        raise RuntimeError('Process wait failed: ' + str(wait))
                    if time.monotonic() >= deadline:
                        raise TimeoutError('Owned desktop contract timed out')
                    try:
                        root = psutil.Process(process.dwProcessId)
                        members = [root, *root.children(recursive=True)]
                        private = 0
                        for member in members:
                            try:
                                observed_processes.add(member.pid)
                                private += private_resident_bytes(member.pid) or member.memory_full_info().uss
                            except (psutil.NoSuchProcess, psutil.AccessDenied):
                                pass
                        observed_private = max(observed_private, private)
                    except (psutil.NoSuchProcess, psutil.AccessDenied):
                        pass
                code = W.DWORD()
                self.check(self.kernel.GetExitCodeProcess(process.hProcess, ctypes.byref(code)))
                observed = ExtendedLimits()
                returned = W.DWORD()
                self.check(self.kernel.QueryInformationJobObject(job, 9, ctypes.byref(observed), ctypes.sizeof(observed), ctypes.byref(returned)))
            after = self.input_name()
            if after != before:
                raise RuntimeError('Input desktop changed during acceptance; result is not certified')
            return {'exit_code': code.value, 'desktop': name, 'input_desktop_before': before,
                    'input_desktop_after': after, 'desktop_switched': False,
                    'peak_process_commit_bytes': int(observed.peakProcessMemory),
                    'peak_job_commit_bytes': int(observed.peakJobMemory),
                    'sampled_peak_private_resident_bytes': observed_private,
                    'sampled_process_ids': sorted(observed_processes),
                    'scope': 'native-window-contracts-not-input-or-presentation'}
        finally:
            if process.hProcess:
                if assigned:
                    self.kernel.TerminateJobObject(job, 1)
                else:
                    self.kernel.TerminateProcess(process.hProcess, 1)
                self.kernel.WaitForSingleObject(process.hProcess, 5000)
            for handle in (process.hThread, process.hProcess, job):
                if handle:
                    self.kernel.CloseHandle(handle)
            self.check(self.user.CloseDesktop(desktop))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--timeout', type=int, default=180)
    parser.add_argument('--log', type=Path)
    parser.add_argument('--child-desktop', help=argparse.SUPPRESS)
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ['--'] else args.command
    if sys.platform != 'win32' or not command or not 1 <= args.timeout <= 3600:
        parser.error('Windows and a bounded command are required')
    if args.child_desktop:
        desktop = Desktop()
        current = desktop.name(desktop.check(desktop.user.GetThreadDesktop(desktop.kernel.GetCurrentThreadId())))
        active = desktop.input_name()
        if current != args.child_desktop or current == active:
            raise RuntimeError('Child desktop attestation failed; command was not started')
        print(json.dumps({'child_desktop_verified': current, 'input_desktop': active}), flush=True)
        return subprocess.call(command)
    if args.log is None:
        parser.error('--log is required')
    args.log.parent.mkdir(parents=True, exist_ok=True)
    result = Desktop().run(command, args.log, args.timeout)
    args.log.with_suffix('.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result), flush=True)
    return result['exit_code']


if __name__ == '__main__':
    raise SystemExit(main())
