"""Owned matte and existing DXGI recorder backend; never injects input."""
import ctypes
from ctypes import wintypes as W
import subprocess
import time


class DesktopRecording:
    def __init__(self, desktop, root, pid, target, directory):
        self.desktop = desktop
        self.user = desktop.user
        self.directory = directory
        self.matte = None
        self.process = None
        self.log = None
        self.user.CreateWindowExW.argtypes = [W.DWORD, W.LPCWSTR, W.LPCWSTR, W.DWORD,
            ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, W.HWND, W.HMENU, W.HINSTANCE, ctypes.c_void_p]
        self.user.CreateWindowExW.restype = W.HWND
        self.user.DestroyWindow.argtypes = [W.HWND]
        self.user.UpdateWindow.argtypes = [W.HWND]
        if self.user.GetSystemMetrics(0) < 1400 or self.user.GetSystemMetrics(1) < 920:
            raise RuntimeError('Owned matte requires a 1400x920 primary desktop')
        directory.mkdir(parents=True, exist_ok=False)
        try:
            self.matte = desktop.check(self.user.CreateWindowExW(
                0x08000088, 'STATIC', 'CRF owned capture matte', 0x98000006,
                20, 20, 1380, 900, None, None, None, None))
            desktop.check(self.user.UpdateWindow(self.matte))
            desktop.check(self.user.SetWindowPos(target, W.HWND(-1), 120, 90, 950, 580, 0x10))
            time.sleep(.5)
            self.log = (directory / 'recorder.log').open('w', encoding='utf-8')
            self.process = subprocess.Popen([str(root / 'build/FrameCapture.exe'), str(pid), '20',
                str(directory), '--shadow', '20', '20', '1380', '900'],
                stdout=self.log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
            deadline = time.perf_counter() + 5
            while not (directory / 'initial.bmp').exists():
                if self.process.poll() is not None or time.perf_counter() >= deadline:
                    raise RuntimeError('DXGI shadow recorder did not become ready; see recorder.log')
                time.sleep(.02)
        except BaseException:
            self.close()
            raise

    def finish(self):
        code = self.process.wait(timeout=25)
        if code:
            raise RuntimeError('Presented shadow capture rejected frames; see result.json')

    def close(self):
        if self.process is not None and self.process.poll() is None:
            self.process.terminate()
            self.process.wait(timeout=5)
        if self.log is not None:
            self.log.close()
        if self.matte is not None:
            self.desktop.check(self.user.DestroyWindow(self.matte))
            self.matte = None
