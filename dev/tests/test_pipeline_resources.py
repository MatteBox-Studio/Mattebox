import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from pipeline_resources import PipelineResources, TOKEN_KEY, ROOT_KEY, advise_completed_files, resource_session


class PipelineResourceTests(unittest.TestCase):
    def test_all_build_entries_use_owner(self):
        tools = Path(__file__).resolve().parents[1] / 'tools'
        for name in ('validate_frame.py', 'build_windows.py', 'build_linux.py', 'package_release.py'):
            self.assertIn('managed_entry(', (tools / name).read_text(encoding='utf-8'), name)
        self.assertIn('FRAME_PIPELINE_RESOURCE_', (tools / 'isolated_linux_desktop.py').read_text())

    def test_native_lease_excludes_another_task(self):
        from pipeline_resources import artifact_lease
        with tempfile.TemporaryDirectory() as directory:
            script = ('import sys;sys.path.insert(0,sys.argv[1]);'
                      'from pipeline_resources import artifact_lease;'
                      'print("ready",flush=True);'
                      '\nwith artifact_lease(sys.argv[2]): print("acquired",flush=True)')
            with artifact_lease(directory):
                child = subprocess.Popen([sys.executable, '-c', script,
                    str(Path(__file__).resolve().parents[1] / 'tools'), directory],
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                try:
                    self.assertEqual(child.stdout.readline().strip(), 'ready')
                    with self.assertRaises(subprocess.TimeoutExpired):
                        child.wait(timeout=0.2)
                except BaseException:
                    child.terminate(); child.wait(timeout=5)
                    raise
            output, error = child.communicate(timeout=5)
            self.assertEqual(child.returncode, 0, error)
            self.assertIn('acquired', output)

    def test_only_owned_process_exits(self):
        with tempfile.TemporaryDirectory() as directory:
            owner, foreign_owner = PipelineResources(), PipelineResources()
            command = [sys.executable, '-c', 'import time; time.sleep(60)']
            owned = subprocess.Popen(command, env=owner.environment(os.environ, directory))
            foreign = subprocess.Popen(command, env=foreign_owner.environment(os.environ, directory))
            try:
                receipt = owner.finish()
                owned.wait(timeout=5)
                self.assertIsNone(foreign.poll())
                self.assertEqual([row['pid'] for row in receipt['terminated']], [owned.pid])
                self.assertFalse(receipt['remaining'])
                self.assertIn('after', receipt)
                self.assertNotIn(TOKEN_KEY, owner.environment(os.environ, directory, preserve=True))
            finally:
                for child in (owned, foreign):
                    if child.poll() is None:
                        child.terminate()
                    child.wait(timeout=5)

    def test_pid_reuse_is_not_signaled(self):
        import psutil
        owner = PipelineResources()
        environment = owner.environment({}, Path.cwd())
        class Process:
            pid = 912345
            def environ(self): return environment
            def exe(self): return sys.executable
            def create_time(self): return 1
            def terminate(self): raise AssertionError('reused PID signaled')
        class Reused(Process):
            def create_time(self): return 2
        with patch.object(psutil, 'process_iter', return_value=iter([Process()])), patch.object(psutil, 'Process', return_value=Reused()):
            self.assertFalse(owner.finish()['terminated'])

    def test_root_mismatch_is_not_owned(self):
        owner = PipelineResources()
        environment = owner.environment({}, Path.cwd())
        environment[ROOT_KEY] = 'unrelated-root'
        class Process:
            pid = 912345
            def environ(self): return environment
            def exe(self): return sys.executable
        self.assertFalse(owner.owns(Process()))

    def test_exception_receipt_and_nested_owner(self):
        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ):
            os.environ.pop(TOKEN_KEY, None)
            with self.assertRaisesRegex(ValueError, 'fixture'):
                with resource_session(directory):
                    token = os.environ[TOKEN_KEY]
                    with resource_session(directory):
                        self.assertEqual(os.environ[TOKEN_KEY], token)
                    raise ValueError('fixture')
            receipts = list((Path(directory) / 'build/verification/resources').glob('*.json'))
            self.assertEqual(len(receipts), 1)
            self.assertIn('after', json.loads(receipts[0].read_text()))
            self.assertNotIn(TOKEN_KEY, os.environ)

    def test_cleanup_failure_cannot_pass_zero_exit(self):
        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ):
            os.environ.pop(TOKEN_KEY, None)
            with patch.object(PipelineResources, 'finish', return_value={'remaining': [{'pid': 123}]}):
                with self.assertRaisesRegex(RuntimeError, 'did not exit'):
                    with resource_session(directory):
                        raise SystemExit(0)

    @unittest.skipUnless(hasattr(os, 'posix_fadvise'), 'Linux file cache advice')
    def test_cache_is_bounded_and_files_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); (root / 'build').mkdir()
            artifact = root / 'build/new.o'; artifact.write_bytes(b'0123456789')
            old = root / 'build/old.o'; old.write_bytes(b'old'); os.utime(old, ns=(1, 1))
            (root / 'build/link').symlink_to(artifact)
            with patch.object(os, 'posix_fadvise') as advice:
                receipt = advise_completed_files(root, 2, max_bytes=4)
                self.assertEqual(receipt['advised_bytes'], 4)
                self.assertEqual(advice.call_count, 1)
            self.assertEqual(artifact.read_bytes(), b'0123456789')
            self.assertEqual(old.read_bytes(), b'old')


if __name__ == '__main__':
    unittest.main()
