"""Exercise the real acceptance entry on an owned, non-input Windows desktop."""
import argparse
import ctypes
from ctypes import wintypes as W
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile
import time

from isolated_windows_desktop import Desktop
from native_gesture_isolation import locked_isolated_entry


class BitmapInfoHeader(ctypes.Structure):
    _fields_ = [('size', W.DWORD), ('width', W.LONG), ('height', W.LONG),
                ('planes', W.WORD), ('bit_count', W.WORD), ('compression', W.DWORD),
                ('image_size', W.DWORD), ('x_ppm', W.LONG), ('y_ppm', W.LONG),
                ('colors_used', W.DWORD), ('colors_important', W.DWORD)]


class BitmapInfo(ctypes.Structure):
    _fields_ = [('header', BitmapInfoHeader), ('colors', W.DWORD * 3)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mark-dwm-border', action='store_true',
                        help='Set only the owned test window DWM border to magenta for color attribution')
    parser.add_argument('--require-outer-border', action='store_true',
                        help='Fail if the measured light-theme outline is not on the physical outer pixel')
    options = parser.parse_args()
    desktop = Desktop()
    desktop.check(desktop.user.SetProcessDPIAware())
    current = desktop.name(desktop.user.GetThreadDesktop(desktop.kernel.GetCurrentThreadId()))
    if current == desktop.input_name() or not current.startswith('CRoundedFrame-test-'):
        raise RuntimeError('An owned non-input desktop is required')
    root = Path(__file__).resolve().parents[2]
    executable = root / 'build' / 'CRoundedFrameAcceptance.exe'
    user = desktop.user
    callback = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    user.EnumWindows.argtypes = [callback, W.LPARAM]
    user.GetWindowThreadProcessId.argtypes = [W.HWND, ctypes.POINTER(W.DWORD)]
    user.GetWindowTextW.argtypes = [W.HWND, W.LPWSTR, ctypes.c_int]
    user.IsWindowVisible.argtypes = [W.HWND]
    user.GetWindowRect.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
    user.GetClientRect.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
    user.ClientToScreen.argtypes = [W.HWND, ctypes.POINTER(W.POINT)]
    user.GetWindowRgnBox.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
    user.GetWindowRgnBox.restype = ctypes.c_int
    user.GetDC.argtypes = [W.HWND]
    user.GetDC.restype = W.HDC
    user.ReleaseDC.argtypes = [W.HWND, W.HDC]
    gdi = ctypes.WinDLL('gdi32', use_last_error=True)
    gdi.GetPixel.argtypes = [W.HDC, ctypes.c_int, ctypes.c_int]
    gdi.GetPixel.restype = W.DWORD
    gdi.CreateCompatibleDC.argtypes = [W.HDC]
    gdi.CreateCompatibleDC.restype = W.HDC
    gdi.CreateDIBSection.argtypes = [W.HDC, ctypes.POINTER(BitmapInfo), W.UINT,
                                     ctypes.POINTER(ctypes.c_void_p), W.HANDLE, W.DWORD]
    gdi.CreateDIBSection.restype = W.HBITMAP
    gdi.SelectObject.argtypes = [W.HDC, W.HANDLE]
    gdi.SelectObject.restype = W.HANDLE
    gdi.BitBlt.argtypes = [W.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                           W.HDC, ctypes.c_int, ctypes.c_int, W.DWORD]
    gdi.DeleteObject.argtypes = [W.HANDLE]
    gdi.DeleteDC.argtypes = [W.HDC]
    dwm = ctypes.WinDLL('dwmapi', use_last_error=True)
    dwm.DwmGetWindowAttribute.argtypes = [W.HWND, W.DWORD, ctypes.c_void_p, W.DWORD]
    dwm.DwmGetWindowAttribute.restype = ctypes.c_long
    user.SetWindowPos.argtypes = [W.HWND, W.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, W.UINT]
    user.SendMessageTimeoutW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM, W.UINT, W.UINT, ctypes.POINTER(ctypes.c_size_t)]
    user.SendMessageTimeoutW.restype = W.LPARAM
    with tempfile.TemporaryDirectory(prefix='crf-system-shadow-entry-') as temp:
        env = os.environ.copy()
        env['CRF_NATIVE_ISOLATION_BASE'] = temp
        env['CRF_ACCEPTANCE_SYSTEM_SHADOW'] = '1'
        env['WIDGETS_TRACE_FRAMES'] = '1'
        with locked_isolated_entry(executable, env) as command:
            process = subprocess.Popen(command, cwd=root, env=env)
        hwnd = None
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                windows = []
                @callback
                def visit(candidate, unused):
                    pid = W.DWORD()
                    user.GetWindowThreadProcessId(candidate, ctypes.byref(pid))
                    title = ctypes.create_unicode_buffer(256)
                    user.GetWindowTextW(candidate, title, len(title))
                    if pid.value == process.pid and user.IsWindowVisible(candidate) and title.value == 'CRoundedFrame':
                        windows.append(candidate)
                    return True
                user.EnumWindows(visit, 0)
                if len(windows) == 1:
                    hwnd = windows[0]
                    break
                if process.poll() is not None:
                    raise RuntimeError('Acceptance entry exited before displaying its window')
                time.sleep(.05)
            if hwnd is None:
                raise RuntimeError('Acceptance entry window did not appear')
            # The real entry presents an opening transition after creating its
            # HWND; let that owned test window finish before sampling pixels.
            time.sleep(.7)
            if options.mark_dwm_border:
                setter = dwm.DwmSetWindowAttribute
                setter.argtypes = [W.HWND, W.DWORD, ctypes.c_void_p, W.DWORD]
                setter.restype = ctypes.c_long
                marker = W.DWORD(0x00ff00ff)
                status = setter(hwnd, 34, ctypes.byref(marker), ctypes.sizeof(marker))
                if status < 0:
                    raise RuntimeError(f'DWM border marker rejected: 0x{status & 0xffffffff:08x}')
            rect = W.RECT()
            desktop.check(user.GetWindowRect(hwnd, ctypes.byref(rect)))
            result = ctypes.c_size_t()
            desktop.check(user.SendMessageTimeoutW(hwnd, 0x0231, 0, 0, 2, 2000, ctypes.byref(result)))
            samples = []
            geometries = []
            copied_alpha = []
            directions = []
            request_ms = []
            try:
                for direction in ('left', 'top', 'right', 'bottom'):
                  for step in range(24):
                    x = rect.left-step if direction == 'left' else rect.left
                    y = rect.top-step if direction == 'top' else rect.top
                    width = rect.right-rect.left+(step if direction in ('left', 'right') else 0)
                    height = rect.bottom-rect.top+(step if direction in ('top', 'bottom') else 0)
                    started = time.perf_counter()
                    desktop.check(user.SetWindowPos(hwnd, None, x, y, width, height, 0x0014))
                    request_ms.append((time.perf_counter()-started)*1000)
                    def sample():
                        client = W.RECT()
                        desktop.check(user.GetClientRect(hwnd, ctypes.byref(client)))
                        dc = desktop.check(user.GetDC(hwnd))
                        try:
                            pixels = [gdi.GetPixel(dc, client.right-offset, client.bottom//2)
                                      for offset in (1, 2, 3, 4, 8)]
                            pixels += [gdi.GetPixel(dc, client.right//2, client.bottom-offset)
                                       for offset in (1, 2, 3, 4, 8)]
                            pixels += [gdi.GetPixel(dc, offset-1, client.bottom//2)
                                       for offset in (1, 2, 3, 4, 8)]
                            pixels += [gdi.GetPixel(dc, client.right//2, offset-1)
                                       for offset in (1, 2, 3, 4, 8)]
                            if 0xffffffff in pixels:
                                raise RuntimeError('Cannot sample the native client surface')
                            return [client.right, client.bottom, *pixels]
                        finally:
                            desktop.check(user.ReleaseDC(hwnd, dc))
                    immediate = sample()
                    if step == 23:
                        # BitBlt readback is diagnostic only: a window DC is not
                        # documented to expose the DWM redirection alpha channel.
                        dc = desktop.check(user.GetDC(hwnd))
                        memory = desktop.check(gdi.CreateCompatibleDC(dc))
                        info = BitmapInfo(BitmapInfoHeader(ctypes.sizeof(BitmapInfoHeader), 1, -1,
                                                          1, 32, 0, 0, 0, 0, 0, 0))
                        bits = ctypes.c_void_p()
                        bitmap = desktop.check(gdi.CreateDIBSection(memory, ctypes.byref(info), 0,
                                                                     ctypes.byref(bits), None, 0))
                        old_bitmap = gdi.SelectObject(memory, bitmap)
                        try:
                            value = ctypes.c_uint32.from_address(bits.value)
                            alpha_points = []
                            for px, py in ((0, immediate[1]//2), (1, immediate[1]//2),
                                           (immediate[0]-1, immediate[1]//2),
                                           (immediate[0]-2, immediate[1]//2)):
                                value.value = 0x7f123456
                                desktop.check(gdi.BitBlt(memory, 0, 0, 1, 1, dc, px, py, 0x00cc0020))
                                alpha_points.append(value.value)
                            copied_alpha.append({'direction': direction, 'argb': alpha_points})
                        finally:
                            gdi.SelectObject(memory, old_bitmap)
                            gdi.DeleteObject(bitmap)
                            gdi.DeleteDC(memory)
                            user.ReleaseDC(hwnd, dc)
                    frame, client, visible = W.RECT(), W.RECT(), W.RECT()
                    origin = W.POINT()
                    desktop.check(user.GetWindowRect(hwnd, ctypes.byref(frame)))
                    desktop.check(user.GetClientRect(hwnd, ctypes.byref(client)))
                    desktop.check(user.ClientToScreen(hwnd, ctypes.byref(origin)))
                    status = dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(visible), ctypes.sizeof(visible))
                    region = W.RECT()
                    region_type = user.GetWindowRgnBox(hwnd, ctypes.byref(region))
                    geometries.append({'frame': [frame.left, frame.top, frame.right, frame.bottom],
                                       'client': [origin.x, origin.y, origin.x+client.right, origin.y+client.bottom],
                                       'dwm_bounds': [visible.left, visible.top, visible.right, visible.bottom] if status == 0 else None,
                                       'dwm_status': status, 'region_type': region_type,
                                       'region': [region.left, region.top, region.right, region.bottom] if region_type else None})
                    desktop.check(user.SendMessageTimeoutW(hwnd, 0, 0, 0, 2, 2000, ctypes.byref(result)))
                    samples.append([immediate, sample()])
                    directions.append(direction)
            finally:
                desktop.check(user.SendMessageTimeoutW(hwnd, 0x0232, 0, 0, 2, 2000, ctypes.byref(result)))
            logs = list(Path(temp).glob('runtime-*/config/runtime/logs/runtime-*.log'))
            text = '\n'.join(path.read_text(encoding='utf-8', errors='replace') for path in logs)
            if 'developer-force-system true' not in text or 'window-shadow-policy system' not in text:
                raise RuntimeError('Runtime log did not establish forced system-shadow admission')
            summary = re.search(r'window-resize-summary changing=(\d+) changed=(\d+) growth=(\d+) '
                                r'dc-failed=(\d+) rects=(\d+) transfer-failed=(\d+)', text)
            if not summary or not all(int(summary.group(i)) > 0 for i in (1, 2, 3, 5)):
                raise RuntimeError('Native growth fill was not observed during the test session')
            if int(summary.group(4)) or int(summary.group(6)):
                raise RuntimeError('Native growth fill could not use the expected drawing path')
            if process.poll() is not None:
                raise RuntimeError('Acceptance entry exited during native resize')
            if max(s[0][0] for s in samples) <= samples[0][0][0] or max(s[0][1] for s in samples) <= samples[0][0][1]:
                raise RuntimeError('The actual native client did not grow')
            def intensity(color):
                return (color & 255) + ((color >> 8) & 255) + ((color >> 16) & 255)
            missing = [index for index, (immediate, _) in enumerate(samples)
                       if intensity(immediate[2]) <= intensity(immediate[3])
                       or intensity(immediate[7]) <= intensity(immediate[8])
                       or intensity(immediate[12]) <= intensity(immediate[13])
                       or intensity(immediate[17]) <= intensity(immediate[18])]
            def channel_distance(first, second):
                return max(abs(((first >> shift) & 255) - ((second >> shift) & 255))
                           for shift in (0, 8, 16))
            match = re.search(r'window-resize-colors phase=begin[^\n]*content="#([0-9a-fA-F]{6})"', text)
            if not match:
                raise RuntimeError('Runtime did not report the resize content color')
            rgb = match.group(1)
            fill = int(rgb[4:6], 16) << 16 | int(rgb[2:4], 16) << 8 | int(rgb[0:2], 16)
            # The shared gradient can vary slightly across adjacent physical
            # pixels. A large discontinuity indicates an inward border or hole.
            discontinuities = [index for index, (immediate, _) in enumerate(samples)
                               if any(immediate[i] != fill and channel_distance(immediate[i], immediate[i+1]) > 3
                                      for i in (3, 8, 13, 18))]
            print(json.dumps({'desktop': current, 'pid': process.pid, 'steps': len(samples), 'directions': directions,
                              'requested_border_marker': '#ff00ff' if options.mark_dwm_border else None,
                              'request_ms_p95': sorted(request_ms)[int((len(request_ms)-1)*.95)],
                              'forced_system_shadow': True, 'edge_samples_colorref': samples, 'native_geometries': geometries,
                              'window_dc_bitblt_argb_not_dwm_alpha': copied_alpha,
                              'outer_border_missing_steps': missing,
                              'inner_background_discontinuity_steps': discontinuities,
                              'resize_color_log': [line for line in text.splitlines() if 'window-resize-colors' in line],
                              'resize_edge_log': [line for line in text.splitlines() if 'window-resize-edge-samples' in line],
                              'resize_summary_log': [line for line in text.splitlines() if 'window-resize-summary' in line],
                              'native_geometry_log': [line for line in text.splitlines() if 'widgets-native-state native-event' in line][-100:],
                              'outline_geometry_log': [line for line in text.splitlines() if 'window-outline-geometry' in line][-150:],
                              'outline_backing_log': [line for line in text.splitlines() if 'window-outline-backing' in line][-150:],
                              'scope': 'real-entry-client-dc-pixels-not-presented-screen'}))
            if options.require_outer_border and missing:
                raise RuntimeError('Fallback border was not outermost on all measured steps')
            if options.require_outer_border and discontinuities:
                raise RuntimeError('Pixels inside the fallback border differ from adjacent content')
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)


if __name__ == '__main__':
    main()
