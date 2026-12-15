"""Qt clipboard diagnosis in a disposable window station, never WinSta0."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
import subprocess
import sys
import uuid


def api():
    user = C.WinDLL('user32', use_last_error=True)
    signatures = (
        ('CreateWindowStationW', [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p], W.HANDLE),
        ('SetProcessWindowStation', [W.HANDLE], W.BOOL),
        ('GetProcessWindowStation', [], W.HANDLE),
        ('GetUserObjectInformationW', [W.HANDLE, C.c_int, C.c_void_p, W.DWORD, C.POINTER(W.DWORD)], W.BOOL),
        ('CreateDesktopW', [W.LPCWSTR, W.LPCWSTR, C.c_void_p, W.DWORD, W.DWORD, C.c_void_p], W.HANDLE),
        ('SetThreadDesktop', [W.HANDLE], W.BOOL),
        ('GetClipboardSequenceNumber', [], W.DWORD),
    )
    for name, args, result in signatures:
        fn = getattr(user, name); fn.argtypes = args; fn.restype = result
    return user


def name(user, handle):
    buffer = C.create_unicode_buffer(1024); needed = W.DWORD()
    if not user.GetUserObjectInformationW(handle, 2, buffer, C.sizeof(buffer), C.byref(needed)):
        raise C.WinError(C.get_last_error())
    return buffer.value


def worker():
    user = api(); initial = name(user, user.GetProcessWindowStation())
    requested = 'CRFClipboardProbe-' + uuid.uuid4().hex
    station = user.CreateWindowStationW(requested, 0, 0x2f, None)
    if not station:
        raise RuntimeError('CreateWindowStationW failed: %d' % C.get_last_error())
    if not user.SetProcessWindowStation(station):
        raise RuntimeError('SetProcessWindowStation failed: %d' % C.get_last_error())
    current = name(user, user.GetProcessWindowStation())
    if current != requested or current == initial or current.lower() == 'winsta0':
        raise RuntimeError('Private window station attestation failed')
    desktop = user.CreateDesktopW('Probe', None, None, 0, 0x1ff, None)
    if not desktop or not user.SetThreadDesktop(desktop):
        raise C.WinError(C.get_last_error())
    from PySide6.QtCore import QCoreApplication, QMimeData, QUrl
    from PySide6.QtWidgets import QApplication
    app = QApplication(['clipboard-probe']); clipboard = app.clipboard(); count = [0]
    clipboard.dataChanged.connect(lambda: count.__setitem__(0, count[0] + 1))
    rows = []
    def record(stage):
        data = clipboard.mimeData()
        rows.append({'stage': stage, 'sequence': int(user.GetClipboardSequenceNumber()),
                     'signals': count[0], 'has_urls': bool(data and data.hasUrls()),
                     'paths': [url.toLocalFile() for url in data.urls()] if data else []})
    record('initial')
    for index in (1, 2):
        data = QMimeData(); data.setUrls([QUrl.fromLocalFile('C:/synthetic-clipboard-probe/item.txt')])
        clipboard.setMimeData(data); record('set-%d-immediate' % index)
        QCoreApplication.processEvents(); record('set-%d-after-events' % index)
    print(json.dumps({'initial_station': initial, 'private_station': current, 'rows': rows}), flush=True)
    # The child process owns and retires its private station; no user data was read.
    return 0


def main():
    if sys.platform != 'win32': raise RuntimeError('Windows required')
    if len(sys.argv) == 2 and sys.argv[1] == '--worker': return worker()
    user = api(); before = int(user.GetClipboardSequenceNumber())
    result = subprocess.run([sys.executable, os.path.abspath(__file__), '--worker'],
                            capture_output=True, text=True, timeout=30)
    after = int(user.GetClipboardSequenceNumber())
    print(json.dumps({'user_station_sequence_before': before, 'user_station_sequence_after': after,
                      'child_exit': result.returncode, 'child_stdout': result.stdout,
                      'child_stderr': result.stderr}), flush=True)
    return 0 if result.returncode == 0 and before == after else 1


if __name__ == '__main__': raise SystemExit(main())
