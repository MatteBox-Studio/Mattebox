"""Validate native lifecycle provenance without requiring a reference installation."""
import hashlib
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'dev/tools'))
from import_lifecycle_backend import outputs


class LifecycleImportTest(unittest.TestCase):
    def test_native_outputs_match_manifest(self):
        manifest = json.loads((ROOT / 'dev/config/lifecycle_import.json').read_text(encoding='utf-8'))
        for name, expected in manifest['outputs'].items():
            raw = (ROOT / name).read_text(encoding='utf-8').encode('utf-8')
            self.assertEqual(hashlib.sha256(raw).hexdigest(), expected, name)

    def test_explicit_import_is_reproducible(self):
        reference = ROOT.parent / 'reference'
        if not (reference / 'ui_runtime/cpp/ui_runtime/src/runtime_app_lifecycle.cpp').is_file():
            self.skipTest('Offline upstream reference checkout is not present')
        for name, content in outputs(reference).items():
            self.assertEqual((ROOT / name).read_text(encoding='utf-8'), content, name)


if __name__ == '__main__':
    unittest.main()
