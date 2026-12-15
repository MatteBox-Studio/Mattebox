"""Owned Windows modal-move observation; no pointer/keyboard input injection."""
import ctypes
from ctypes import wintypes as w
import os
from pathlib import Path
import threading
import time


def observe_install_during_move(parent, worker, committed):
    user = ctypes.WinDLL('user32', use_last_error=True)
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    user.EnumWindows.argtypes = [callback_type, w.LPARAM]
    user.GetWindowThreadProcessId.argtypes = [w.HWND, ctypes.POINTER(w.DWORD)]
    user.GetWindowThreadProcessId.restype = w.DWORD
    user.IsWindowVisible.argtypes = [w.HWND]
    user.GetThreadDesktop.argtypes = [w.DWORD]
    user.GetThreadDesktop.restype = w.HANDLE
    user.GetUserObjectInformationW.argtypes = [w.HANDLE, ctypes.c_int, w.LPVOID, w.DWORD, ctypes.POINTER(w.DWORD)]
    kernel.GetCurrentThreadId.restype = w.DWORD
    desktop = ctypes.create_unicode_buffer(256)
    needed = w.DWORD()
    assert user.GetUserObjectInformationW(user.GetThreadDesktop(kernel.GetCurrentThreadId()), 2,
                                          desktop, ctypes.sizeof(desktop), ctypes.byref(needed))
    assert desktop.value.startswith('CRoundedFrame-test-'), 'An isolated owned desktop is mandatory'
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.QueryFullProcessImageNameW.argtypes = [w.HANDLE, w.DWORD, w.LPWSTR, ctypes.POINTER(w.DWORD)]
    kernel.GetProcessTimes.argtypes = [w.HANDLE, ctypes.POINTER(w.FILETIME), ctypes.POINTER(w.FILETIME),
                                      ctypes.POINTER(w.FILETIME), ctypes.POINTER(w.FILETIME)]
    expected = os.path.normcase(str(Path(worker).resolve()))

    def identity(pid):
        handle = kernel.OpenProcess(0x1000, False, pid)
        if not handle:
            return None
        try:
            name = ctypes.create_unicode_buffer(32768)
            size = w.DWORD(len(name))
            if not kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size)):
                return None
            if os.path.normcase(os.path.abspath(name.value.removeprefix('\\\\?\\'))) != expected:
                return None
            times = [w.FILETIME() for _ in range(4)]
            if not kernel.GetProcessTimes(handle, *(ctypes.byref(value) for value in times)):
                return None
            return times[0].dwHighDateTime << 32 | times[0].dwLowDateTime
        finally:
            kernel.CloseHandle(handle)

    selected = []

    @callback_type
    def enumerate_window(window, _):
        pid = w.DWORD()
        thread = user.GetWindowThreadProcessId(window, ctypes.byref(pid))
        birth = identity(pid.value) if user.IsWindowVisible(window) else None
        if birth is not None:
            selected.append((window, pid.value, thread, birth))
        return True

    deadline = time.monotonic() + 15
    while not selected and time.monotonic() < deadline:
        user.EnumWindows(enumerate_window, 0)
        if not selected:
            time.sleep(.01)  # Test observation only.
    assert len(selected) == 1, ('Expected one owned native progress window', selected)
    window, pid, thread, birth = selected[0]

    class GuiThreadInfo(ctypes.Structure):
        _fields_ = [('cbSize', w.DWORD), ('flags', w.DWORD), ('active', w.HWND),
                    ('focus', w.HWND), ('capture', w.HWND), ('menuOwner', w.HWND),
                    ('moveSize', w.HWND), ('caret', w.HWND), ('caretRect', w.RECT)]

    user.GetGUIThreadInfo.argtypes = [w.DWORD, ctypes.POINTER(GuiThreadInfo)]
    user.GetWindowRect.argtypes = [w.HWND, ctypes.POINTER(w.RECT)]
    user.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
    user.SendMessageTimeoutW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM,
                                        w.UINT, w.UINT, ctypes.POINTER(ctypes.c_size_t)]

    def moving():
        value = GuiThreadInfo()
        value.cbSize = ctypes.sizeof(value)
        assert user.GetGUIThreadInfo(thread, ctypes.byref(value))
        return bool(value.flags & 2)

    def position():
        rect = w.RECT()
        if user.GetWindowRect(window, ctypes.byref(rect)):
            return rect.left, rect.top
        return None

    def enter_move():
        if identity(pid) == birth:
            result = ctypes.c_size_t()
            user.SendMessageTimeoutW(window, 0x0112, 0xF010, 0, 0, 25000, ctypes.byref(result))

    actor = threading.Thread(target=enter_move, daemon=True)
    actor.start()
    passed = False
    try:
        deadline = time.monotonic() + 5
        while not moving() and actor.is_alive() and time.monotonic() < deadline:
            time.sleep(.01)
        assert moving(), 'The owned launcher did not enter its native modal move loop'
        initial = position()
        # Send only to the owned HWND on the isolated desktop. The native
        # move loop handles directional keys without physical input injection.
        for _ in range(5):
            assert user.PostMessageW(window, 0x0100, 0x27, 1)
        deadline = time.monotonic() + 2
        while position() == initial and moving() and time.monotonic() < deadline:
            time.sleep(.01)
        moved = position()
        assert initial is not None and moved is not None and moved != initial and moving(), 'The owned native move did not change the visible position'
        parent.stdin.write(b'exit\n')
        parent.stdin.flush()
        parent.wait(timeout=10)
        assert parent.returncode == 0
        deadline = time.monotonic() + 15
        while not committed() and time.monotonic() < deadline:
            if identity(pid) == birth and user.IsWindowVisible(window):
                assert position() != initial, 'The visible progress window moved back during completion'
            time.sleep(.01)
        assert committed(), 'Update did not commit AND relaunch while the native caption move was held'
        while identity(pid) == birth and time.monotonic() < deadline:
            time.sleep(.02)
        assert identity(pid) != birth, 'Completed update worker remained trapped in its native caption move'
        # Completion may retire its window naturally. GUI_INMOVESIZE is a
        # transient UI flag, not an installation receipt. No cancellation is
        # posted before durable commit; a UI-coupled worker still times out here.
        passed = True
    finally:
        if identity(pid) == birth:
            user.PostMessageW(window, 0x001F, 0, 0)  # Cancel only our owned move loop.
        actor.join(timeout=5)
        if parent.poll() is None:
            parent.stdin.write(b'exit\n')
            parent.stdin.flush()
            parent.wait(timeout=10)
        if not passed:
            deadline = time.monotonic() + 3
            while identity(pid) == birth and time.monotonic() < deadline:
                time.sleep(.02)
            # Failed fixtures may leave a choice window. This unique temporary
            # worker, verified by image AND creation time, is the only eligible
            # cleanup target; never close/terminate a discovered product copy.
            if identity(pid) == birth:
                handle = kernel.OpenProcess(0x1000 | 0x100000 | 1, False, pid)
                if handle:
                    try:
                        times = [w.FILETIME() for _ in range(4)]
                        same = kernel.GetProcessTimes(handle, *(ctypes.byref(value) for value in times))
                        same = same and (times[0].dwHighDateTime << 32 | times[0].dwLowDateTime) == birth
                        if same:
                            kernel.TerminateProcess.argtypes = [w.HANDLE, w.UINT]
                            kernel.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
                            assert kernel.TerminateProcess(handle, 99)
                            kernel.WaitForSingleObject(handle, 5000)
                    finally:
                        kernel.CloseHandle(handle)
    assert not actor.is_alive(), 'The native move observer did not retire'
