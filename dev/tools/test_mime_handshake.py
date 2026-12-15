"""Check the development handshake refuses changed provider inputs."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class MimeHandshakeTest(unittest.TestCase):
    def test_new_provider_between_frames_rejects_the_result(self):
        source = ROOT / 'build/mime-classifier-probe/MimeHandshakeProbe.exe'
        if os.name != 'nt' or not source.is_file():
            self.skipTest('Requires the isolated Windows probe build')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / source.name
            shutil.copyfile(source, executable)
            environment = os.environ.copy()
            environment['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + environment.get('PATH', '')
            process = subprocess.Popen([str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, env=environment, creationflags=subprocess.CREATE_NO_WINDOW)
            try:
                process.stdin.write(b'["test.unknown"]\n')
                process.stdin.flush()
                self.assertEqual(len(json.loads(process.stdout.readline())['flags']), 1)
                packages = executable.parent / 'mime/packages'
                packages.mkdir(parents=True)
                (packages / 'override.xml').write_text('<mime-info/>', encoding='utf-8')
                process.stdin.write(b'verify\n')
                process.stdin.flush()
                self.assertFalse(json.loads(process.stdout.readline())['ok'])
                process.stdin.close()
                self.assertNotEqual(process.wait(timeout=30), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=30)
                for stream in (process.stdin, process.stdout, process.stderr):
                    if stream and not stream.closed:
                        stream.close()

    def test_same_size_same_timestamp_rule_edit_is_rejected(self):
        source = ROOT / 'build/mime-classifier-probe/MimeHandshakeProbe.exe'
        if os.name != 'nt' or not source.is_file():
            self.skipTest('Requires the isolated Windows probe build')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / source.name
            shutil.copyfile(source, executable)
            packages = executable.parent / 'mime/packages'
            packages.mkdir(parents=True)
            rule = packages / 'override.xml'
            rule.write_bytes(b'<mime-info><mime-type type="image/x-a"/></mime-info>')
            original = rule.stat()
            environment = os.environ.copy()
            environment['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + environment.get('PATH', '')
            process = subprocess.Popen([str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, env=environment, creationflags=subprocess.CREATE_NO_WINDOW)
            try:
                process.stdin.write(b'["test.unknown"]\n')
                process.stdin.flush()
                self.assertEqual(len(json.loads(process.stdout.readline())['flags']), 1)
                rule.write_bytes(b'<mime-info><mime-type type="image/x-b"/></mime-info>')
                os.utime(rule, ns=(original.st_atime_ns, original.st_mtime_ns))
                process.stdin.write(b'verify\n')
                process.stdin.flush()
                self.assertFalse(json.loads(process.stdout.readline())['ok'])
                process.stdin.close()
                self.assertNotEqual(process.wait(timeout=30), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=30)
                for stream in (process.stdin, process.stdout, process.stderr):
                    if stream and not stream.closed:
                        stream.close()


if __name__ == '__main__':
    unittest.main()
