import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class UserDataCryptoImportTest(unittest.TestCase):
    def test_pinned_outputs_reject_local_crypto_edits(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = 'dev/config/user_data_crypto_import.json'
            script = 'dev/tools/import_user_data_crypto.py'
            outputs = json.loads((ROOT / manifest).read_text(encoding='utf-8'))['outputs']
            for name in [manifest, script, *outputs]:
                target = root / name
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / name, target)
            command = [sys.executable, str(root / script), '--check']
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 0)
            target = root / next(iter(outputs))
            target.write_bytes(target.read_bytes() + b'\n// drift\n')
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)


if __name__ == '__main__':
    unittest.main()
