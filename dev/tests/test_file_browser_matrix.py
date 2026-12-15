import json
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from check_file_browser_matrix import ROOT, violations


class FileBrowserMatrixTests(unittest.TestCase):
    def test_repository(self):
        self.assertEqual(violations(), [])

    def test_missing_mode_feature_entry_and_test_fail(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            paths = ['dev/config/file_browser_matrix.json', 'dev/tests/file_browser_test.cpp','dev/tests/file_hit_test.cpp','dev/tests/tile_thumbnails_test.cpp',
                     'ui_runtime/cpp/ui/controls/file_browser.h', 'ui_runtime/cpp/CMakeLists.txt']
            matrix = json.loads((ROOT / paths[0]).read_text(encoding='utf-8'))
            paths += ['ui_runtime/cpp/'+row['owner'] for row in matrix['native_contracts']]
            paths += ['dev/tests/'+row['source'] for row in matrix['native_contracts']]
            paths += ['ui_runtime/cpp/' + row['owner'] for row in matrix['features']]
            paths += ['ui_runtime/cpp/ui/pages/file_properties_page.cpp','ui_runtime/cpp/ui/pages/file_property_capabilities.h']
            for name in set(paths):
                target = root / name; target.parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(ROOT / name, target)
            self.assertEqual(violations(root), [])
            owner=root/'ui_runtime/cpp/ui/pages/file_properties_page.cpp'
            original=owner.read_text(encoding='utf-8')
            owner.write_text(original+'\nvoid unregistered(){row(u"New","propertiesUnregistered");}\n',encoding='utf-8')
            self.assertTrue(violations(root),'Unregistered property fields must fail the gate')
            owner.write_text(original,encoding='utf-8')
            manifest = root / paths[0]
            for field in ('feature', 'entry', 'test', 'mode','reference','boundary','reference_case','native_row','native_entry','native_test','native_ctest'):
                value = json.loads(json.dumps(matrix))
                if field == 'feature': value['features'].pop()
                elif field == 'mode': value['modes'].append('Unregistered')
                elif field == 'reference': value['reference_cases']=[]
                elif field == 'reference_case': value['reference_cases'].pop()
                elif field == 'boundary': value['adaptations'].pop('acceptance_boundary')
                elif field == 'native_row': value['native_contracts'].pop()
                elif field.startswith('native_'): value['native_contracts'][0][field.removeprefix('native_')]='__unregistered_contract_marker__'
                else: value['features'][0][field] = '__unregistered_contract_marker__'
                manifest.write_text(json.dumps(value), encoding='utf-8')
                self.assertTrue(violations(root), field)
            manifest.write_text(json.dumps(matrix), encoding='utf-8')
            for name, forbidden in (
                ('ui_runtime/cpp/ui/controls/text_input.cpp', 'delete m_trailing'),
                ('ui_runtime/cpp/ui/controls/file_row_actions.cpp', 'delete m_panel'),
                ('ui_runtime/cpp/ui/models/system_file_icons.cpp', '=load('),
                ('ui_runtime/cpp/ui/models/system_file_icons.cpp', 'QStandardPaths::standardLocations'),
                ('ui_runtime/cpp/ui/pages/files_page.cpp', 'QDesktopServices::openUrl'),
                ('ui_runtime/cpp/ui/models/local_files.cpp', 'QFileSystemModel'),
                ('ui_runtime/cpp/ui/models/local_files.cpp', 'QStorageInfo'),
                ('ui_runtime/cpp/ui/models/file_directory_model.cpp', 'QFileInfo'),
                ('ui_runtime/cpp/ui/models/file_directory_model.cpp', 'canonicalFilePath'),
                ('ui_runtime/cpp/ui/delegates/file_delegate.cpp', 'drawRoundedRect'),
                ('ui_runtime/cpp/ui/delegates/file_delegate.cpp', '#0078d4'),
                ('ui_runtime/cpp/ui/delegates/file_delegate.cpp', 'Icons::zip'),
                ('ui_runtime/cpp/ui/controls/file_browser.cpp', 'browserEmpty'),
                ('ui_runtime/cpp/ui/controls/item_attention.cpp', 'roundedSurface'),
                ('ui_runtime/cpp/ui/controls/item_attention.cpp', 'PositionAtCenter'),
                ('ui_runtime/cpp/ui/controls/item_attention.cpp', '->setValue('),
            ):
                target = root / name
                original = target.read_text(encoding='utf-8')
                target.write_text(original + '\n// ' + forbidden, encoding='utf-8')
                self.assertTrue(violations(root), forbidden)
                target.write_text(original, encoding='utf-8')
            target=root/'ui_runtime/cpp/runtime/file_locations.cpp'
            original=target.read_text(encoding='utf-8')
            target.write_text(original.replace('BrowserLocation browserLocation(QString address){','BrowserLocation browserLocation(QString address){\n    SHParseDisplayName();',1),encoding='utf-8')
            self.assertTrue(violations(root),'Synchronous Shell binding must fail lexical admission')
            target.write_text(original,encoding='utf-8')
            target=root/'ui_runtime/cpp/ui/controls/app_menu.cpp'
            original=target.read_text(encoding='utf-8')
            target.write_text(original.replace('setFocusProxy(isVisible()?editor:nullptr)','setFocusProxy(editor)'),encoding='utf-8')
            self.assertTrue(violations(root),'Hidden popup focus ownership must fail')
            target.write_text(original,encoding='utf-8')
            target=root/'ui_runtime/cpp/ui/pages/archive_files_page.cpp';original=target.read_text(encoding='utf-8')
            target.write_text(original.replace('ExtractionLayout::AlongsideEachArchive','ExtractionLayout::IntoDirectory'),encoding='utf-8')
            self.assertTrue(violations(root),'named extraction cannot share one first-archive target')
            target.write_text(original,encoding='utf-8')
            for name, required in (
                ('ui_runtime/cpp/ui/controls/file_browser.cpp','SystemFileIcons::instance()->cacheReady()'),
                ('ui_runtime/cpp/ui/controls/file_browser.cpp','SystemFileIcons::instance()->preparePresentation'),
                ('ui_runtime/cpp/ui/controls/file_browser.cpp','FilePresentationCandidates::select'),
                ('dev/tests/tile_thumbnails_test.cpp','firstFrameRestoresPerFileShortcutIcons'),
                ('dev/tests/tile_thumbnails_test.cpp','firstFrameWaitsForUncachedShortcutArtwork'),
            ):
                target=root/name;original=target.read_text(encoding='utf-8')
                target.write_text(original.replace(required,'removedArtworkBarrier'),encoding='utf-8')
                self.assertTrue(violations(root),name)
                target.write_text(original,encoding='utf-8')
            for name in ('ui_runtime/cpp/ui/controls/file_tree.cpp','ui_runtime/cpp/ui/delegates/file_delegate.cpp'):
                target=root/name;original=target.read_text(encoding='utf-8')
                target.write_text(original.replace('ItemAttention::paint','privateAttentionPaint'),encoding='utf-8')
                self.assertTrue(violations(root),name)
                target.write_text(original,encoding='utf-8')



if __name__ == '__main__':
    unittest.main()
