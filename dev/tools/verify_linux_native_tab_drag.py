"""Exercise a real file drag only on the runner-owned isolated Xephyr."""
import argparse
import ctypes as c
import ctypes.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

from desktop_reference import _host_input_device_ids
from linux_input_probe import inspect


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--test', required=True)
    parser.add_argument('--report', required=True)
    args = parser.parse_args()
    display = os.environ.get('DISPLAY', '')
    owner = os.environ.get('WIDGETS_OWNED_XEPHYR_PID', '')
    if not owner.isdecimal() or display != os.environ.get('WIDGETS_OWNED_X11_DISPLAY'):
        raise RuntimeError('Refusing native input outside the owned desktop')
    command = Path('/proc', owner, 'cmdline').read_bytes().split(b'\0')
    if Path(os.fsdecode(command[0])).name != 'Xephyr' or b'-no-host-grab' not in command:
        raise RuntimeError('Owned server identity/grab policy mismatch')
    inventory = inspect()['devices']
    host_ids = _host_input_device_ids(inventory)
    if any(device['enabled'] for device in inventory if device['id'] in host_ids):
        raise RuntimeError('Host input must be disabled before native gestures')
    x = c.CDLL(ctypes.util.find_library('X11'))
    xt = c.CDLL(ctypes.util.find_library('Xtst'))
    x.XOpenDisplay.argtypes = [c.c_char_p]
    x.XOpenDisplay.restype = c.c_void_p
    x.XSync.argtypes = [c.c_void_p, c.c_int]
    x.XCloseDisplay.argtypes = [c.c_void_p]
    xt.XTestFakeMotionEvent.argtypes = [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_ulong]
    xt.XTestFakeButtonEvent.argtypes = [c.c_void_p, c.c_uint, c.c_int, c.c_ulong]
    connection = x.XOpenDisplay(display.encode('ascii'))
    if not connection:
        raise RuntimeError('Cannot open owned display')

    def motion(point):
        if not xt.XTestFakeMotionEvent(connection, -1, int(point[0]), int(point[1]), 0):
            raise RuntimeError('Native motion rejected')
        x.XSync(connection, 0)

    def button(down):
        if not xt.XTestFakeButtonEvent(connection, 1, int(down), 0):
            raise RuntimeError('Native button rejected')
        x.XSync(connection, 0)

    def wait_for(predicate, child, seconds):
        deadline = time.monotonic() + seconds
        while not predicate():
            if child.poll() is not None:
                raise RuntimeError('Fixture exited prematurely')
            if time.monotonic() >= deadline:
                raise TimeoutError('Native tab drag fixture timed out')
            time.sleep(.025)

    report = {'display': display, 'server_pid': int(owner), 'host_input_disabled': True,
              'parent_input_modified': False, 'gestures': []}
    child = None
    try:
        with tempfile.TemporaryDirectory(prefix='crf-native-tab-drag-') as temporary:
            ready, done = Path(temporary, 'ready.json'), Path(temporary, 'done')
            env = dict(os.environ, FRAME_NATIVE_TAB_DRAG_READY=str(ready), FRAME_NATIVE_TAB_DRAG_DONE=str(done))
            child = subprocess.Popen([str(Path(args.test).resolve(strict=True)), 'nativeQuickTabDragFixture'], env=env)
            wait_for(ready.exists, child, 15)
            fixture = json.loads(ready.read_text(encoding='utf-8'))
            report['fixture'] = fixture
            events = Path(str(ready) + '.events')
            source, destination = Path(fixture['source']), Path(fixture['destination'])
            if not source.is_file() or destination.exists():
                raise RuntimeError('Fixture files are not in the expected initial state')
            for reject in (True, False):
                before = len(events.read_text(encoding='utf-8').splitlines()) if events.exists() else 0
                motion(fixture['row'])
                button(True)
                try:
                    # Cross the drag threshold within the source before the fast jump.
                    motion([fixture['row'][0] + 20, fixture['row'][1]])
                    def source_started():
                        return events.exists() and any(json.loads(line)['object'] == 'source' and json.loads(line)['type'] == 60
                                                       for line in events.read_text(encoding='utf-8').splitlines()[before:])
                    wait_for(source_started, child, 5)
                    fixture = json.loads(ready.read_text(encoding='utf-8'))
                    started = time.monotonic()
                    motion(fixture['sourceTab'])
                    time.sleep(.08)
                    if not reject:
                        motion(fixture['destinationTab'])
                        time.sleep(.08)
                finally:
                    button(False)
                elapsed = time.monotonic() - started
                time.sleep(.2)
                trace = [json.loads(line) for line in events.read_text(encoding='utf-8').splitlines()[before:]] if events.exists() else []
                report['gestures'].append({'release': 'source' if reject else 'destination',
                                           'elapsed_ms': round(elapsed * 1000), 'events': trace, 'passed': False})
                if not any(event['object'] == 'tab' and event['type'] == 60 for event in trace):
                    raise RuntimeError('Native drag never entered the target tab bar')
                tab_events = [event for event in trace if event['object'] == 'tab' and event['type'] in (60, 61, 63)]
                if not tab_events or tab_events[0].get('directory') != str(source.parent):
                    raise RuntimeError('Initial drag did not enter the source directory tab')
                if not reject and not any(event.get('type') == 63 and event.get('directory') == str(destination.parent) for event in tab_events):
                    raise RuntimeError('Drop did not reach the destination directory tab')
                if reject:
                    time.sleep(.5)
                    report['gestures'][-1]['source_exists'] = source.is_file()
                    report['gestures'][-1]['destination_exists'] = destination.exists()
                    report['gestures'][-1]['fixture_files'] = sorted(str(path.relative_to(source.parent.parent)) for path in source.parent.parent.rglob('*'))
                    if not source.is_file() or destination.exists():
                        raise RuntimeError('Drop on the source directory was not rejected')
                else:
                    wait_for(destination.is_file, child, 10)
                    if source.exists():
                        raise RuntimeError('Move left the original file behind')
                report['gestures'][-1]['passed'] = True
            done.touch()
            if child.wait(timeout=10):
                raise RuntimeError('Fixture failed after the drag')
        report['status'] = 'passed'
    finally:
        if child and child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=3)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
        x.XCloseDisplay(connection)
        Path(args.report).parent.mkdir(parents=True, exist_ok=True)
        Path(args.report).write_text(json.dumps(report, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
