"""Real Windows desktop ownership and bounded-process cleanup contracts."""
import json
import re
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from isolated_windows_desktop import Desktop


@unittest.skipUnless(sys.platform == 'win32', 'Windows desktop API')
class WindowsDesktopIsolationTest(unittest.TestCase):
    def test_contract_sources_do_not_inject_global_input_or_switch_desktops(self):
        forbidden = re.compile(r'\b(SendInput|mouse_event|keybd_event|SetCursorPos|SwitchDesktop|SetThreadDesktop)\s*\(')
        for path in Path(__file__).parent.rglob('*.cpp'):
            self.assertIsNone(forbidden.search(path.read_text(encoding='utf-8')),
                              'Global input/desktop API in native contract: ' + str(path))

    def test_child_attests_private_desktop_and_preserves_input_desktop(self):
        with TemporaryDirectory() as directory:
            log = Path(directory) / 'child.log'
            result = Desktop().run([sys.executable, '-c', 'print("child executed")'], log, 10)
            self.assertEqual(result['exit_code'], 0)
            records = log.read_text(encoding='utf-8').splitlines()
            proof = json.loads(records[0])
            self.assertEqual(proof['child_desktop_verified'], result['desktop'])
            self.assertNotEqual(result['desktop'], proof['input_desktop'])
            self.assertEqual(result['input_desktop_before'], result['input_desktop_after'])
            self.assertIn('child executed', records)

    def test_child_failure_is_not_a_pass(self):
        with TemporaryDirectory() as directory:
            result = Desktop().run([sys.executable, '-c', 'raise SystemExit(7)'],
                                   Path(directory) / 'child.log', 10)
            self.assertEqual(result['exit_code'], 7)

    def test_repeated_runs_release_native_handles(self):
        import psutil
        with TemporaryDirectory() as directory:
            desktop = Desktop()
            log = Path(directory) / 'child.log'
            command = [sys.executable, '-c', 'pass']
            desktop.run(command, log, 10)
            process = psutil.Process()
            baseline = process.num_handles()
            for cycle in range(5):
                self.assertEqual(desktop.run(command, log, 10)['exit_code'], 0)
                self.assertLessEqual(process.num_handles(), baseline,
                                     'Native desktop/job/process handles leaked on cycle ' + str(cycle))

    def test_timeout_kills_owned_descendants(self):
        import psutil
        with TemporaryDirectory() as directory:
            log = Path(directory) / 'child.log'
            code = ('import subprocess,sys,time; '
                    'child=subprocess.Popen([sys.executable,"-c","import time; time.sleep(60)"]); '
                    'print(child.pid,flush=True); time.sleep(60)')
            with self.assertRaises(TimeoutError):
                Desktop().run([sys.executable, '-c', code], log, 2)
            pid = int(log.read_text(encoding='utf-8').splitlines()[-1])
            try:
                psutil.Process(pid).wait(timeout=5)
            except psutil.NoSuchProcess:
                pass
            self.assertFalse(psutil.pid_exists(pid), 'Owned descendant survived job cleanup')


if __name__ == '__main__':
    unittest.main()
