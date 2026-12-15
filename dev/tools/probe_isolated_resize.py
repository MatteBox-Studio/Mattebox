"""Record normal-entry native resize continuity on an attested non-input desktop.

No SendInput, cursor mutation, desktop switch, or foreground activation is used.
Native rectangles are evidence of geometry, not DWM presented pixels.
"""
import argparse
import ctypes
from ctypes import wintypes as W
import json
import hashlib
from pathlib import Path
from generate_application_info import load_application
import subprocess
import time

from isolated_windows_desktop import Desktop


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--continuous', action='store_true',
                        help='Issue the next size without awaiting shadow convergence')
    parser.add_argument('--size-move-session', action='store_true',
                        help='Replay native enter/exit sizing notifications without mouse input')
    parser.add_argument('--desktop-recording', type=Path,
                        help='Explicit visible-desktop DXGI mode, with no mouse or key injection')
    args = parser.parse_args()
    desktop = Desktop()
    # Match the native shadow's physical-pixel coordinates; avoid virtualized
    # rectangle rounding changing the measured inset at fractional desktop DPI.
    desktop.check(desktop.user.SetProcessDPIAware())
    current = desktop.name(desktop.user.GetThreadDesktop(desktop.kernel.GetCurrentThreadId()))
    active = desktop.input_name()
    if args.desktop_recording:
        if current != 'Default' or current != active:
            raise RuntimeError('Visible capture requires the ordinary Default desktop')
    elif current == active or not current.startswith('CRoundedFrame-test-'):
        raise RuntimeError('Requires the owned non-input desktop runner')
    root = Path(__file__).resolve().parents[2]
    product=load_application(root/'dev/config/application.json')['product']
    user = desktop.user
    callback_type = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    user.EnumWindows.argtypes = [callback_type, W.LPARAM]
    user.GetWindowThreadProcessId.argtypes = [W.HWND, ctypes.POINTER(W.DWORD)]
    user.GetClassNameW.argtypes = [W.HWND, W.LPWSTR, ctypes.c_int]
    user.GetWindowTextW.argtypes = [W.HWND, W.LPWSTR, ctypes.c_int]
    user.GetWindowRect.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
    user.IsWindowVisible.argtypes = [W.HWND]
    user.SetWindowPos.argtypes = [W.HWND, W.HWND, ctypes.c_int, ctypes.c_int,
                                  ctypes.c_int, ctypes.c_int, W.UINT]
    user.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
    user.SendMessageTimeoutW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM,
                                       W.UINT, W.UINT, ctypes.POINTER(ctypes.c_size_t)]
    user.SendMessageTimeoutW.restype = W.LPARAM

    def rectangle(hwnd):
        rect = W.RECT()
        desktop.check(user.GetWindowRect(hwnd, ctypes.byref(rect)))
        return [rect.left, rect.top, rect.right, rect.bottom]

    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 4  # SW_SHOWNOACTIVATE
    process = subprocess.Popen([str(root / 'build' / (product+'.exe')), '--no-state'],
                               cwd=root, startupinfo=startup)
    report = {'desktop': current, 'input_desktop': active, 'pid': process.pid,
              'executable_sha256': hashlib.sha256((root / 'build' / (product+'.exe')).read_bytes()).hexdigest(),
              'scope': 'normal-entry-native-geometry-not-compositor-pixels',
              'cursor_input_used': False, 'continuous': args.continuous,
              'size_move_session': args.size_move_session,
              'rounding_tolerance_px': 1, 'samples': []}
    hwnd = None
    shadow = None
    recording = None
    try:
        deadline = time.perf_counter() + 15
        while time.perf_counter() < deadline:
            mains, shadows = [], []

            @callback_type
            def visit(window, unused):
                pid = W.DWORD()
                user.GetWindowThreadProcessId(window, ctypes.byref(pid))
                if pid.value == process.pid and user.IsWindowVisible(window):
                    name = ctypes.create_unicode_buffer(256)
                    title = ctypes.create_unicode_buffer(256)
                    user.GetClassNameW(window, name, len(name))
                    user.GetWindowTextW(window, title, len(title))
                    if name.value == 'FramelessNativeShadowWindow':
                        shadows.append(window)
                    elif title.value == product:
                        mains.append(window)
                return True

            user.EnumWindows(visit, 0)
            if len(mains) == 1 and len(shadows) == 1:
                hwnd, shadow = mains[0], shadows[0]
                break
            if process.poll() is not None:
                raise RuntimeError('Normal-entry process exited during startup')
            time.sleep(.02)
        if hwnd is None:
            raise RuntimeError('Expected one owned main window and one native shadow')
        if args.desktop_recording:
            from resize_desktop_recording import DesktopRecording
            recording = DesktopRecording(desktop, root, process.pid, hwnd, args.desktop_recording)
            report['presented_capture'] = str(args.desktop_recording)
        # Allow the existing opening fade to settle; this is not a production delay.
        time.sleep(.5)
        target, outer = rectangle(hwnd), rectangle(shadow)
        inset = [target[0]-outer[0], target[1]-outer[1],
                 outer[2]-target[2], outer[3]-target[3]]
        if min(inset) <= 0 or max(inset)-min(inset) > 1:
            raise RuntimeError('Initial shadow does not enclose the target uniformly')
        report['inset'] = inset
        if args.size_move_session:
            result = ctypes.c_size_t()
            desktop.check(user.SendMessageTimeoutW(hwnd, 0x0231, 0, 0, 2, 2000, ctypes.byref(result)))
        previous_started = None
        for cycle in range(8):
            for step in range(60):
                progress = step if cycle % 2 == 0 else 59-step
                width, height = 760 + progress*5, 470 + progress*3
                x, y = 120 + (progress if cycle % 4 >= 2 else 0), 90 + progress//3
                previous_sample = None
                if previous_started is not None:
                    target, outer = rectangle(hwnd), rectangle(shadow)
                    expected = [target[0]-inset[0], target[1]-inset[1],
                                target[2]+inset[2], target[3]+inset[3]]
                    previous_sample = {'ms_since_request': (time.perf_counter()-previous_started)*1000,
                        'max_error_px': max(abs(a-b) for a, b in zip(outer, expected)),
                        'target': target, 'shadow': outer}
                start = time.perf_counter()
                previous_started = start
                desktop.check(user.SetWindowPos(hwnd, None, x, y, width, height, 0x0014))
                observations = []
                while True:
                    target, outer = rectangle(hwnd), rectangle(shadow)
                    expected = [target[0]-inset[0], target[1]-inset[1],
                                target[2]+inset[2], target[3]+inset[3]]
                    error = max(abs(a-b) for a, b in zip(outer, expected))
                    elapsed = (time.perf_counter()-start)*1000
                    observations.append({'ms': elapsed, 'target': target, 'shadow': outer,
                                         'max_error_px': error})
                    # Qt's logical-to-native size conversion at fractional DPR
                    # can round the far edge by one physical pixel.
                    if args.continuous or error <= 1 or elapsed >= 250:
                        break
                    time.sleep(.001)
                report['samples'].append({'cycle': cycle, 'step': step,
                    'observation_ms' if args.continuous else 'synchronized_ms': elapsed,
                    'previous_request_before_next': previous_sample, 'observations': observations})
                if not args.continuous and error > 1:
                    raise RuntimeError('Native shadow failed to follow within 250ms')
                time.sleep(max(0, .008-(time.perf_counter()-start)))
        if args.size_move_session:
            result = ctypes.c_size_t()
            desktop.check(user.SendMessageTimeoutW(hwnd, 0x0232, 0, 0, 2, 2000, ctypes.byref(result)))
        deadline = time.perf_counter() + .25
        while True:
            target, outer = rectangle(hwnd), rectangle(shadow)
            expected = [target[0]-inset[0], target[1]-inset[1],
                        target[2]+inset[2], target[3]+inset[3]]
            final_error = max(abs(a-b) for a, b in zip(outer, expected))
            if final_error <= 1 or time.perf_counter() >= deadline:
                break
            time.sleep(.001)
        timing_key = 'observation_ms' if args.continuous else 'synchronized_ms'
        delays = sorted(sample[timing_key] for sample in report['samples'])
        previous_errors = [sample['previous_request_before_next']['max_error_px']
                           for sample in report['samples'][1:]]
        report.update(completed=True, final_error_px=final_error,
                      timing_scope='request-to-observation' if args.continuous else 'request-to-geometry-convergence',
                      transitions=len(delays), median_ms=delays[len(delays)//2],
                      p95_ms=delays[int((len(delays)-1)*.95)], maximum_ms=max(delays),
                      previous_request_still_mismatched=sum(error > 1 for error in previous_errors),
                      maximum_previous_error_px=max(previous_errors),
                      mismatched_observations=sum(observation['max_error_px'] > 1
                          for sample in report['samples'] for observation in sample['observations']))
        if final_error > 1:
            raise RuntimeError('Final native shadow did not converge')
        if recording:
            recording.finish()
    finally:
        if recording:
            recording.close()
        if hwnd:
            # WM_CLOSE uses this owned instance's normal shutdown policy.
            user.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.terminate()
            process.wait(timeout=5)
        report['exit_code'] = process.returncode
        report['input_desktop_after'] = desktop.input_name()
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps({key: value for key, value in report.items() if key != 'samples'}))
    if report['input_desktop_after'] != active:
        raise RuntimeError('Input desktop changed during measurement')


if __name__ == '__main__':
    main()
