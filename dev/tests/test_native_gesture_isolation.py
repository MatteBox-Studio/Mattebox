import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'dev/tools'))
import native_gesture_isolation


def config_digest(path):
    digest = hashlib.sha256()
    if not path.exists():
        return digest.hexdigest()
    for item in sorted(path.rglob('*')):
        if item.is_symlink():
            continue
        if item.is_file():
            digest.update(str(item.relative_to(path)).encode('utf-8'))
            with item.open('rb') as source:
                for block in iter(lambda: source.read(256 * 1024), b''):
                    digest.update(block)
    return digest.hexdigest()


class NativeGestureIsolationTests(unittest.TestCase):
    def test_stale_or_unavailable_entry_is_rejected_before_launch(self):
        for result in (SimpleNamespace(returncode=0, stdout=b'old product metadata'),
                       SimpleNamespace(returncode=1, stdout=native_gesture_isolation.CAPABILITY)):
            with self.subTest(result=result), patch.object(native_gesture_isolation.subprocess, 'run', return_value=result):
                with self.assertRaises(RuntimeError):
                    native_gesture_isolation.require_isolated_entry('entry.exe', {})
        with patch.object(native_gesture_isolation.subprocess, 'run', side_effect=OSError('missing')):
            with self.assertRaises(RuntimeError):
                native_gesture_isolation.require_isolated_entry('entry.exe', {})

    def test_capability_probe_returns_only_the_isolated_entry(self):
        result = SimpleNamespace(returncode=0, stdout=native_gesture_isolation.CAPABILITY + b'\n')
        with patch.object(native_gesture_isolation.subprocess, 'run', return_value=result) as probe:
            command = native_gesture_isolation.require_isolated_entry('entry.exe', {'EXAMPLE': 'value'})
        self.assertEqual(command, ['entry.exe', '--interactive-acceptance', '--no-state'])
        self.assertEqual(probe.call_args.kwargs['env']['CRF_NATIVE_ISOLATION_PROBE'], '1')

    @unittest.skipUnless(sys.platform == 'win32', 'Windows executable sharing contract')
    def test_probed_entry_cannot_be_replaced_before_launch(self):
        with tempfile.TemporaryDirectory() as temporary:
            executable = Path(temporary) / 'entry.exe'
            executable.write_bytes(b'original')
            with patch.object(native_gesture_isolation, 'require_isolated_entry', return_value=['entry']):
                with native_gesture_isolation.locked_isolated_entry(executable, {}):
                    with self.assertRaises(PermissionError):
                        executable.write_bytes(b'replacement')
            executable.write_bytes(b'replacement')

    @unittest.skipUnless(os.environ.get('CRF_NATIVE_ISOLATION_REAL_SMOKE') == '1',
                         'Set CRF_NATIVE_ISOLATION_REAL_SMOKE=1 after building the acceptance entry')
    def test_real_entry_preserves_configs_and_retires_its_temporary_root(self):
        exe = ROOT / 'build' / ('CRoundedFrameAcceptance.exe' if sys.platform == 'win32' else 'CRoundedFrameAcceptance')
        environment = dict(os.environ, QT_QPA_PLATFORM='offscreen')
        if sys.platform == 'win32':
            qt = Path(r'C:\Qt\6.11.1\msvc2022_64')
            environment['QT_PLUGIN_PATH'] = str(ROOT / 'build') + os.pathsep + str(qt / 'plugins')
            environment['PATH'] = str(qt / 'bin') + os.pathsep + environment.get('PATH', '')
        configs = [ROOT / 'config'] + [Path(value) for value in json.loads(os.environ.get('CRF_ISOLATION_EXTRA_CONFIGS', '[]'))]
        before = [config_digest(path) for path in configs]
        with tempfile.TemporaryDirectory() as temporary:
            report = Path(temporary) / 'root.txt'
            environment['CRF_NATIVE_ISOLATION_BASE'] = temporary
            environment['CRF_NATIVE_ISOLATION_REPORT'] = str(report)
            with native_gesture_isolation.locked_isolated_entry(exe, environment) as command:
                run = subprocess.run(command + ['--interactive-acceptance-smoke'], env=environment,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=45, check=False)
            self.assertEqual(run.returncode, 0, 'Isolated acceptance process failed')
            isolated = Path(report.read_text(encoding='utf-8'))
            self.assertEqual(isolated.parent.resolve(), Path(temporary).resolve())
            self.assertFalse(isolated.exists(), 'Acceptance temporary root was not retired')
        self.assertEqual([config_digest(path) for path in configs], before,
                         'A watched configuration changed during the isolated smoke')


if __name__ == '__main__':
    unittest.main()
