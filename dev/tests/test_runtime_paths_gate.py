import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    'runtime_paths_gate', Path(__file__).resolve().parents[1] / 'tools/check_runtime_paths.py')
GATE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(GATE)


class RuntimePathsGateTest(unittest.TestCase):
    def test_rejects_private_settings_and_numbered_log_owners(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'ui_runtime/cpp'
            page = source / 'ui/windows/template_window.cpp'
            page.parent.mkdir(parents=True)
            page.write_text('startAutomatic(RuntimePaths::applicationRoot(),{RuntimePaths::logDirectory()})', encoding='utf-8')
            exporter = source / 'runtime/log_export.cpp'
            exporter.parent.mkdir()
            exporter.write_text('logs/runtime.log', encoding='utf-8')
            self.assertEqual(GATE.violations(root), [])
            for content in ('QSettings settings;', 'auto value=QSettings();',
                            'QSettings value("private.ini",QSettings::IniFormat);',
                            'QSettings value{};', 'QStandardPaths::AppLocalDataLocation',
                            'child.setCreateProcessArgumentsModifier(modifier);',
                            'RuntimePaths::initialize("another-root");'):
                path = source / 'new_page.h'
                path.write_text(content, encoding='utf-8')
                self.assertTrue(GATE.violations(root), content)
            path.unlink()
            exporter.write_text('logs/source-2/runtime.log', encoding='utf-8')
            self.assertTrue(GATE.violations(root))


if __name__ == '__main__':
    unittest.main()
