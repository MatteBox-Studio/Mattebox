import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import export_template


class ExportTemplateBytesTests(unittest.TestCase):
    def test_export_preserves_working_bytes_under_git_text_filters(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'source'
            root.mkdir()
            def git(*args):
                subprocess.run(['git', '-C', str(root), *args], check=True,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            git('init')
            git('config', 'user.name', 'Test')
            git('config', 'user.email', 'test@example.invalid')
            git('config', 'core.autocrlf', 'true')
            config = root / 'dev/config/application.json'
            config.parent.mkdir(parents=True)
            config.write_text(json.dumps({'product': 'Original', 'manifest_url': 'old',
                                          'public_key_der_base64': 'old'}), encoding='utf-8')
            (root / 'README.md').write_text('# Original\nBuild OriginalTests and Original.exe\n', encoding='utf-8')
            frozen = root / 'dev/third_party/openexr/.bazelrc'
            frozen.parent.mkdir(parents=True)
            frozen.write_bytes(b'first\r\nsecond\r\n')
            git('add', '-A')
            git('commit', '-m', 'fixture')
            # Keep bytes different from Git's canonical LF blobs.
            frozen.write_bytes(b'first\r\nsecond\r\nthird\r\n')
            output = Path(directory) / 'exported'
            with mock.patch.object(export_template, 'ROOT', root):
                export_template.export(output, 'OrbitDesk')
            copied = output / frozen.relative_to(root)
            self.assertEqual(hashlib.sha256(copied.read_bytes()).digest(),
                             hashlib.sha256(frozen.read_bytes()).digest())
            self.assertEqual(json.loads((output / config.relative_to(root)).read_text(encoding='utf-8'))['product'], 'OrbitDesk')
            self.assertEqual((output / 'README.md').read_text(encoding='utf-8'),
                             '# OrbitDesk\nBuild OrbitDeskTests and OrbitDesk.exe\n')
            copyfile = export_template.shutil.copyfile
            def change_during_copy(source, target):
                result = copyfile(source, target)
                if Path(source) == frozen:
                    frozen.write_bytes(b'changed during export')
                return result
            with mock.patch.object(export_template, 'ROOT', root), mock.patch.object(export_template.shutil, 'copyfile', side_effect=change_during_copy):
                with self.assertRaisesRegex(RuntimeError, 'changed while copying'):
                    export_template.export(Path(directory) / 'unstable', 'OrbitDesk')
            self.assertFalse((Path(directory) / 'unstable').exists())


if __name__ == '__main__':
    unittest.main()
