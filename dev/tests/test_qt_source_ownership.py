"""Project-owned patches must not require custom dependency commits."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
GUARD = ROOT / 'dev/tools/qt_windows_backend/verify_frozen_source.cmake'
CMAKE = shutil.which('cmake')


class QtSourceOwnershipTests(unittest.TestCase):
    def test_patch_is_owned_by_main_repository_not_dependency_gitlinks(self):
        rows = subprocess.check_output(['git', 'ls-files', '--stage', '--',
            'dev/third_party/qtbase', 'dev/third_party/Vulkan-Headers'], cwd=ROOT)
        self.assertNotIn(b'160000 ', rows)
        self.assertTrue((ROOT/'dev/tools/qt_windows_backend/native-position.patch').is_file())

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='frame-source-contract-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.repo = self.root/'dependency'; self.repo.mkdir()
        self.git('init', '-q')
        (self.repo/'native.cpp').write_text('original\n', encoding='utf-8')
        (self.repo/'upstream.h').write_text('upstream\n', encoding='utf-8')
        self.git('add', '.')
        self.commit()
        self.base = self.git('rev-parse', 'HEAD').strip()

    def git(self, *arguments):
        return subprocess.check_output(['git', '-C', str(self.repo), *arguments], text=True)

    def commit(self):
        self.git('-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid',
                 'commit', '-qm', 'Fixture')

    def verify(self, excluded='', revision=None):
        if not CMAKE:
            self.skipTest('CMake is required for the build-owner contract')
        script = self.root/'verify.cmake'
        script.write_text('include("'+GUARD.as_posix()+'")\n'
            'frame_verify_frozen_source("'+self.repo.as_posix()+'" "'+
            (revision or self.base)+'" "'+excluded+'")\n', encoding='utf-8')
        return subprocess.run([CMAKE, '-P', str(script)], capture_output=True, text=True)

    def test_accepts_official_baseline(self):
        result = self.verify()
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_accepts_only_the_project_patch_with_or_without_local_commit(self):
        (self.repo/'native.cpp').write_text('project patch\n', encoding='utf-8')
        self.assertEqual(self.verify('native.cpp').returncode, 0)
        self.git('add', 'native.cpp'); self.commit()
        result = self.verify('native.cpp')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_rejects_unrelated_worktree_staged_and_committed_changes(self):
        (self.repo/'upstream.h').write_text('unexpected\n', encoding='utf-8')
        self.assertNotEqual(self.verify('native.cpp').returncode, 0)
        self.git('add', 'upstream.h')
        self.assertNotEqual(self.verify('native.cpp').returncode, 0)
        self.commit()
        self.assertNotEqual(self.verify('native.cpp').returncode, 0)

    def test_rejects_missing_baseline_and_untracked_input(self):
        self.assertNotEqual(self.verify(revision='0'*40).returncode, 0)
        (self.repo/'injected.h').write_text('unexpected\n', encoding='utf-8')
        self.assertNotEqual(self.verify('native.cpp').returncode, 0)

    def test_multiple_project_patch_paths_do_not_admit_other_changes(self):
        (self.repo/'native.cpp').write_text('project patch\n', encoding='utf-8')
        (self.repo/'upstream.h').write_text('second project patch\n', encoding='utf-8')
        self.assertEqual(self.verify('native.cpp;upstream.h').returncode, 0)
        (self.repo/'third.cpp').write_text('unexpected\n', encoding='utf-8')
        self.assertNotEqual(self.verify('native.cpp;upstream.h').returncode, 0)


if __name__ == '__main__':
    unittest.main()
