"""Adversarial checks for every public capability and custom event entry."""
import copy
import json
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from check_interaction_contract import violations, ctest_registration, AXES

ROOT = Path(__file__).resolve().parents[2]


class InteractionContractTests(unittest.TestCase):
    def test_ctest_registration_accepts_configured_targets_but_not_arbitrary_expressions(self):
        for target in ('ExampleTests', '${FRAME_PRODUCT}Tests', '${FRAME_PRODUCT}Acceptance', '${FRAME_PRODUCT}'):
            match=ctest_registration('add_test(NAME contract COMMAND '+target+' --acceptance-test foo)', 'contract')
            self.assertIsNotNone(match);self.assertEqual(match[1],target)
        for target in ('${UNTRUSTED}Tests', '${FRAME_PRODUCT}Other', 'Bad;Target'):
            self.assertIsNone(ctest_registration('add_test(NAME contract COMMAND '+target+' --acceptance-test foo)', 'contract'))

    def setUp(self):
        self.temp = TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        shutil.copytree(ROOT / 'ui_runtime/cpp/ui', self.root / 'ui_runtime/cpp/ui')
        for name in ('file_shell_commands.h','file_shell_commands.cpp'):
            path=self.root/'ui_runtime/cpp/runtime'/name;path.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(ROOT/'ui_runtime/cpp/runtime'/name,path)
        for name in ('component_catalog.json', 'interaction_contracts.json'):
            path = self.root / 'dev/config' / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / 'dev/config' / name, path)
        cmake = self.root / 'ui_runtime/cpp/CMakeLists.txt'
        shutil.copyfile(ROOT / 'ui_runtime/cpp/CMakeLists.txt', cmake)
        self.path = self.root / 'dev/config/interaction_contracts.json'
        self.data = json.loads(self.path.read_text(encoding='utf-8'))
        for profile in self.data['profiles'].values():
            for row in profile['evidence']:
                path = self.root / row['file']; path.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / row['file'], path)

    def save(self, data):
        self.path.write_text(json.dumps(data), encoding='utf-8')

    def test_new_component_cannot_bypass_the_shared_title_move_owner(self):
        path=self.root/'ui_runtime/cpp/ui/controls/future_title_component.cpp'
        for code,expected in (
                ('void move(){ windowHandle()->startSystemMove(); }','beginTitleCommandMove'),
                ('void move(){ PostMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,0); }','shared window owner'),
                ('bool moved(){return distance>Theme::titleButtonDragThreshold;}','titleDragThresholdExceeded')):
            with self.subTest(code=code):
                path.write_text(code,encoding='utf-8')
                self.assertTrue(any(expected in error for error in violations(self.root)))

    def test_file_drag_activation_cannot_gain_a_second_owner(self):
        path=self.root/'ui_runtime/cpp/ui/controls/file_private_activation.cpp'
        path.write_text('void duplicate(){ if(message==WM_MOUSEACTIVATE) return; }',encoding='utf-8')
        self.assertTrue(any('file-drag mouse activation belongs to FileDragSource' in error for error in violations(self.root)))

    def test_current_graph(self):
        self.assertEqual(violations(ROOT), [])

    def test_synthetic_context_menu_cannot_replace_native_right_click_evidence(self):
        path=self.root/'dev/tests/popup_lifetime_test.cpp'
        source=path.read_text(encoding='utf-8')
        marker='void addressEditorContextMenuRetainsItsEditorAcrossRepeatedPopupSessions(){'
        self.assertIn(marker,source)
        path.write_text(source.replace(marker,marker+'QContextMenuEvent fabricated(QContextMenuEvent::Mouse,QPoint(),QPoint());',1),encoding='utf-8')
        self.assertTrue(any('native mouse route' in error for error in violations(self.root)))

    def test_editor_menu_cannot_materialize_a_delayed_clipboard_payload(self):
        path=self.root/'ui_runtime/cpp/ui/controls/text_input.cpp'
        source=path.read_text(encoding='utf-8');marker='void TextInput::contextMenuEvent(QContextMenuEvent *event){'
        self.assertIn(marker,source)
        path.write_text(source.replace(marker,marker+'auto payload=QApplication::clipboard()->text();',1),encoding='utf-8')
        self.assertTrue(any('clipboard payload' in error for error in violations(self.root)))

    def test_every_component_is_mandatory(self):
        for api in self.data['components']:
            with self.subTest(api=api):
                data = copy.deepcopy(self.data); del data['components'][api]; self.save(data)
                self.assertTrue(violations(self.root))

    def test_every_capability_axis_is_mandatory(self):
        for name in self.data['profiles']:
            for axis in AXES:
                with self.subTest(profile=name, axis=axis):
                    data = copy.deepcopy(self.data); del data['profiles'][name]['capabilities'][axis]; self.save(data)
                    self.assertTrue(violations(self.root))

    def test_new_component_and_existing_component_event_entries_are_rejected(self):
        new = self.root / 'ui_runtime/cpp/ui/controls/private_interaction.cpp'
        new.write_text('void Private::mousePressEvent(QMouseEvent *event) {}', encoding='utf-8')
        self.assertTrue(violations(self.root)); new.unlink()
        existing = self.root / 'ui_runtime/cpp/ui/controls/action_button.cpp'
        with existing.open('a', encoding='utf-8') as out:
            out.write('\nvoid Other::mousePressEvent(QMouseEvent *event) {}\n')
        self.assertTrue(any('event routes changed' in error for error in violations(self.root)))

    def test_missing_test_or_registration_or_unknown_owner_is_rejected(self):
        for mutation in ('test', 'registration', 'unrelated_registration', 'owner'):
            with self.subTest(mutation=mutation):
                data = copy.deepcopy(self.data); profile = data['profiles']['command']
                if mutation == 'test': profile['evidence'][0]['method'] = 'notAnExecutableTest'
                elif mutation == 'registration': profile['evidence'][0]['ctest'] = 'notRegistered'
                elif mutation == 'unrelated_registration': profile['evidence'][0]['ctest'] = 'appearance_contract'
                else: profile['capabilities']['input']['owner'] = 'PrivateButton'
                self.save(data); self.assertTrue(violations(self.root))


if __name__ == '__main__':
    unittest.main()
