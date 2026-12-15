"""Pin the Windows adaptation and prevent explicit imports losing prior repairs."""
import hashlib
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
NAME = 'dev/third_party/qwindowkit/src/core/contexts/win32windowcontext.cpp'
sys.path.insert(0, str(ROOT / 'dev/tools'))
from import_window_core import outputs


class WindowsContextContract(unittest.TestCase):
    def test_generated_context_matches_pinned_manifest(self):
        manifest = json.loads((ROOT / 'ui_runtime/cpp/windowing/imported/manifest.json')
                              .read_text(encoding='utf-8'))
        raw = (ROOT / NAME).read_text(encoding='utf-8').encode('utf-8')
        self.assertEqual(hashlib.sha256(raw).hexdigest(), manifest['output_sha256'][NAME])

    def test_explicit_import_preserves_all_windows_adaptations(self):
        reference = ROOT.parent / 'reference'
        if not (reference / NAME).is_file():
            self.skipTest('Optional offline reference checkout is not present')
        expected = outputs(reference)[NAME]
        actual = (ROOT / NAME).read_text(encoding='utf-8').encode('utf-8')
        self.assertEqual(actual, expected)


if __name__ == '__main__':
    unittest.main()
