"""Fail-closed coverage and real-demo requirements for public controls."""
from pathlib import Path
import json
import shutil
import sys
import unittest
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from check_component_catalog import violations

ROOT = Path(__file__).resolve().parents[2]


class ComponentCatalogTest(unittest.TestCase):
    def fixture(self, root):
        for name in ('dev/config/component_catalog.json', 'dev/config/component_owner_baseline.json', 'dev/docs/window_migration_matrix.md', 'ui_runtime/cpp/ui/pages/component_library_page.cpp'):
            target = root / name; target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
        shutil.copytree(ROOT / 'ui_runtime/cpp/ui/controls', root / 'ui_runtime/cpp/ui/controls')
        matrix = json.loads((root / 'dev/config/component_catalog.json').read_text(encoding='utf-8'))
        for row in matrix['components']:
            if 'host' in row:
                name = 'ui_runtime/cpp/ui/' + row['host']
                target = root / name; target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / name, target)

    def test_real_inventory_is_complete(self):
        self.assertEqual(violations(ROOT), [])
    def test_card_list_variant_cannot_be_omitted(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"table-card-list"','"missing-card-list"'),encoding='utf-8')
            self.assertTrue(any('FileTable: missing registered catalogue variant' in error for error in violations(root)))
    def test_interactive_surface_variant_cannot_be_omitted(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"surface-interactive"','"missing-interactive"'),encoding='utf-8')
            self.assertTrue(any('Surface: missing registered catalogue variant' in error for error in violations(root)))
    def test_perspective_surface_requires_registration_and_demo(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            catalog=root/'dev/config/component_catalog.json';data=json.loads(catalog.read_text(encoding='utf-8'))
            row=next(row for row in data['components'] if row['api']=='Surface');row['variants'].remove('surface-perspective')
            catalog.write_text(json.dumps(data),encoding='utf-8')
            self.assertTrue(any('Surface: missing registered catalogue variant' in error for error in violations(root)))
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"surface-perspective"','"missing-perspective"'),encoding='utf-8')
            self.assertTrue(any('Surface: missing registered catalogue variant' in error for error in violations(root)))
    def test_inline_confirmation_is_a_mandatory_public_variant(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"inline-confirmation"','"missing-confirmation"'),encoding='utf-8')
            self.assertTrue(any('ActionButton: missing registered catalogue variant' in error for error in violations(root)))
    def test_circular_check_variants_cannot_be_omitted(self):
        for variant in ('circle-checked','circle-unchecked','circle-disabled'):
            with TemporaryDirectory() as directory:
                root=Path(directory);self.fixture(root)
                page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
                page.write_text(page.read_text(encoding='utf-8').replace('"'+variant+'"','"missing-circle"'),encoding='utf-8')
                self.assertTrue(any('CheckBox: missing registered catalogue variant' in error for error in violations(root)))
    def test_icon_text_variant_cannot_be_omitted(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"icon-text-plain"','"missing-plain"'),encoding='utf-8')
            self.assertTrue(any('missing registered catalogue variant' in error for error in violations(root)))

    def test_menu_presentations_cannot_be_omitted(self):
        for variant in ('menu-commands','menu-paired-commands','menu-check-list','menu-form','menu-bookmark-tree','menu-history','menu-reorderable-commands','menu-retained-selection','menu-transient-selection','menu-context-target'):
            with TemporaryDirectory() as directory:
                root=Path(directory);self.fixture(root)
                page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
                page.write_text(page.read_text(encoding='utf-8').replace('"'+variant+'"','"missing-menu"'),encoding='utf-8')
                self.assertTrue(any('missing registered catalogue variant' in error for error in violations(root)))

    def test_hover_label_reveal_variant_cannot_be_omitted(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"hover-label-reveal"','"missing-reveal"'),encoding='utf-8')
            self.assertTrue(any('ActionButton: missing registered catalogue variant' in error for error in violations(root)))

    def test_new_or_renamed_header_fails(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            (root / 'ui_runtime/cpp/ui/controls/new_control.h').write_text('class NewControl : public QWidget {};', encoding='utf-8')
            self.assertTrue(any('missing from catalogue' in error for error in violations(root)))

    def test_complete_palette_demo_is_required(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            page=root/'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('"palette-with-presets"','"missing-palette"'),encoding='utf-8')
            self.assertTrue(any('ColorPalettePopup: missing registered catalogue variant' in error for error in violations(root)))

    def test_new_owner_requires_existing_component_review(self):
        with TemporaryDirectory() as directory:
            root=Path(directory);self.fixture(root)
            baseline=root/'dev/config/component_owner_baseline.json'
            names=json.loads(baseline.read_text(encoding='utf-8'));names.remove('ActionButton')
            baseline.write_text(json.dumps(names),encoding='utf-8')
            self.assertTrue(any('ActionButton: new component requires' in error for error in violations(root)))
            catalog=root/'dev/config/component_catalog.json';data=json.loads(catalog.read_text(encoding='utf-8'))
            row=next(row for row in data['components'] if row['api']=='ActionButton')
            row['reuse_review']={'reviewed':['NoSuchOwner'],'missing_capability':'example','matrix':'nonexistent-matrix-reference-7d9a'}
            catalog.write_text(json.dumps(data),encoding='utf-8')
            self.assertTrue(any('reviewed owner must name' in error for error in violations(root)))
            self.assertTrue(any('acceptance matrix reference must exist' in error for error in violations(root)))
            row['reuse_review']['reviewed']=['AppMenu'];catalog.write_text(json.dumps(data),encoding='utf-8')
            self.assertFalse(any('ActionButton: new component requires' in error or 'ActionButton: reviewed owner' in error for error in violations(root)))

    def test_missing_real_demo_fails(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            page = root / 'ui_runtime/cpp/ui/pages/component_library_page.cpp'
            page.write_text(page.read_text(encoding='utf-8').replace('new NoticeTip', 'new OtherTip'), encoding='utf-8')
            self.assertTrue(any('NoticeTip: missing' in error for error in violations(root)))

    def test_widget_cannot_claim_infrastructure_exemption(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            path = root / 'dev/config/component_catalog.json'
            data = json.loads(path.read_text(encoding='utf-8'))
            row = next(row for row in data['components'] if row['api'] == 'TextInput')
            row.pop('category'); row.pop('use'); row.update(carrier='ActionButton', reason='Pretend internal')
            path.write_text(json.dumps(data), encoding='utf-8')
            self.assertTrue(any('visible widgets require' in error for error in violations(root)))

    def test_new_class_inside_existing_header_fails(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            path = root / 'ui_runtime/cpp/ui/controls/text_input.h'
            with path.open('a', encoding='utf-8') as output:
                output.write('\nclass HiddenWidget : public QWidget {};\n')
            self.assertTrue(any('every new public class' in error for error in violations(root)))
    def test_demo_must_be_named_in_its_registered_category(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            path = root / 'dev/config/component_catalog.json'
            data = json.loads(path.read_text(encoding='utf-8'))
            next(row for row in data['components'] if row['api'] == 'NoticeTip')['category'] = 2
            path.write_text(json.dumps(data), encoding='utf-8')
            self.assertTrue(any('NoticeTip: missing' in error for error in violations(root)))
    def test_future_control_cannot_use_a_page_composite_exclusion(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            path = root / 'dev/config/component_catalog.json'
            data = json.loads(path.read_text(encoding='utf-8'))
            row = next(row for row in data['components'] if row['api'] == 'TextInput')
            row.pop('category'); row.update(host='pages/layout_settings_page.cpp', reason='Pretend approved')
            path.write_text(json.dumps(data), encoding='utf-8')
            self.assertTrue(any('unapproved catalogue exclusion' in error for error in violations(root)))
    def test_excluded_composite_still_requires_its_real_entry(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); self.fixture(root)
            path = root / 'ui_runtime/cpp/ui/pages/about_page.cpp'
            path.write_text(path.read_text(encoding='utf-8').replace('new UpdateCard', 'new OtherCard'), encoding='utf-8')
            self.assertTrue(any('real production entry' in error for error in violations(root)))


if __name__ == '__main__':
    unittest.main()
