"""Acceptance failures must not hide unexecuted platform checks."""
import importlib.util
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))

SOURCE = Path(__file__).resolve().parents[1] / 'tools/validate_frame.py'
spec = importlib.util.spec_from_file_location('acceptance_runner', SOURCE)
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class AcceptanceRunnerTest(unittest.TestCase):
    def test_rerun_failed_plans_only_recorded_qt_cases(self):
        from contextlib import redirect_stdout
        from io import StringIO
        import json
        with TemporaryDirectory() as directory:
            output = Path(directory)
            (output / 'qt-retry-linux.json').write_text(json.dumps({'ctest': [], 'qt': ['DocumentPreviewTests::bad:case']}), encoding='utf-8')
            stream = StringIO()
            with patch.object(runner, 'OUTPUT', output), patch.object(runner.sys, 'argv', ['validate_frame.py', '--phase', 'linux', '--rerun-failed', '--plan']), redirect_stdout(stream):
                self.assertEqual(runner.main(), 0)
            plan = json.loads(stream.getvalue())
            self.assertEqual(plan['qt'], [['DocumentPreviewTests', ['bad:case']]])
            self.assertEqual(plan['ctest'], [])
            (output / 'qt-retry-linux.json').write_text(json.dumps({'ctest': ['document_preview_contract'], 'qt': []}), encoding='utf-8')
            stream = StringIO()
            with patch.object(runner, 'OUTPUT', output), patch.object(runner.sys, 'argv', ['validate_frame.py', '--phase', 'linux', '--rerun-failed', '--plan']), redirect_stdout(stream):
                self.assertEqual(runner.main(), 0)
            plan = json.loads(stream.getvalue())
            self.assertEqual(plan['ctest'], ['document_preview_contract'])
            self.assertEqual(plan['qt'], [])

    def test_document_preview_requires_real_entry_and_memory_contracts(self):
        result=runner.selection([],['document_preview_contract'],[],[],[])
        for name in ('document_preview_real_entry_contract','single_window_memory_contract','workspace_memory_contract','file_browser_contract'):
            self.assertIn(name,result['ctest'])
        self.assertTrue(result['build'])

    def test_tile_contract_includes_shared_geometry_and_input_acceptance(self):
        result=runner.selection([],['tile_thumbnails_contract'],[],[],[])
        methods=dict(result['qt'])['FileBrowserTests']
        self.assertIn('circularSelectionUsesPaintedVisibleItemsInEveryMode',methods)
        self.assertIn('selectionModifiersExpansionAndEdgeScrollShareOwner',methods)
        self.assertIn('projectedRowsNeverInheritTheWholeViewsHoverOrSelectionState',dict(result['qt'])['FileHitTests'])
        self.assertTrue(result['build']);self.assertFalse(result['native_gestures'])

    def test_whole_fixture_selection_does_not_repeat_its_dependency_methods(self):
        result=runner.selection([],['tile_thumbnails_contract','file_browser_contract','file_hit_contract','file_synchronization_contract','field_raster_contract'],[],[],[])
        self.assertEqual(result['qt'],[])

    def test_contract_dependencies_are_idempotent_and_tooling_stays_build_free(self):
        explicit='FileBrowserTests::selectionModifiersExpansionAndEdgeScrollShareOwner'
        result=runner.selection([],['tile_thumbnails_contract'],[explicit],[],[])
        methods=dict(result['qt'])['FileBrowserTests']
        self.assertEqual(methods.count(explicit.split('::')[1]),1)
        tooling=runner.selection([],[],[],['dev/tools/check_resource_contract.py'],[])
        self.assertFalse(tooling['build']);self.assertEqual(tooling['qt'],[])

    def test_source_fingerprint_uses_platform_independent_relative_path_order(self):
        import hashlib
        import subprocess
        with TemporaryDirectory() as directory:
            root=Path(directory)
            subprocess.run(['git','init',str(root)],check=True,capture_output=True)
            inputs={'CMakeLists.txt':b'cmake','AGENTS.md':b'rules','README.md':b'readme',
                    'dev/tools/a.py':b'lower','dev/tools/B.py':b'upper'}
            for name,value in inputs.items():
                path=root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(value)
            for publication in (False,True):
                digest=hashlib.sha256()
                for name in sorted(inputs):
                    digest.update(name.encode('utf-8'))
                    if publication:digest.update(b'\0')
                    digest.update(hashlib.sha256(inputs[name]).digest())
                self.assertEqual(runner.source_digest(root,publication=publication),digest.hexdigest())

    def test_frozen_identity_covers_runtime_note_assets(self):
        with TemporaryDirectory() as directory:
            root=Path(directory)
            for name in ('CMakeLists.txt','AGENTS.md','README.md'):(root/name).write_bytes(b'fixture')
            assets=root/'dev/assets/full_package';assets.mkdir(parents=True)
            note=assets/'README.txt';note.write_bytes(b'first')
            before=runner.source_digest(root);note.write_bytes(b'second')
            self.assertNotEqual(runner.source_digest(root),before)

    def test_publication_source_identity_covers_root_inputs_but_not_git_or_ignored_outputs(self):
        import subprocess
        with TemporaryDirectory() as directory:
            root=Path(directory)
            subprocess.run(['git','init',str(root)],check=True,capture_output=True)
            (root/'.gitignore').write_text('/build/\n/private/\n',encoding='utf-8')
            (root/'entry.py').write_text('first\n',encoding='utf-8')
            before=runner.source_digest(root,publication=True)
            subprocess.run(['git','-C',str(root),'add','.'],check=True,capture_output=True)
            self.assertEqual(runner.source_digest(root,publication=True),before)
            (root/'build').mkdir();(root/'build/output').write_bytes(b'ignored')
            (root/'private').mkdir();(root/'private/key').write_bytes(b'ignored secret fixture')
            self.assertEqual(runner.source_digest(root,publication=True),before)
            (root/'entry.py').write_text('second\n',encoding='utf-8')
            changed=runner.source_digest(root,publication=True);self.assertNotEqual(changed,before)
            (root/'new-root-input').write_bytes(b'new')
            self.assertNotEqual(runner.source_digest(root,publication=True),changed)
            (root/'new-root-input').unlink();(root/'entry.py').unlink()
            self.assertNotEqual(runner.source_digest(root,publication=True),before)

    def test_default_runs_windows_contracts_only_inside_owned_desktop(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner.os, 'environ', {'PATH': ''}), \
                    patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.sys, 'platform', 'win32'), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--suite', 'full']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)) as execute:
                self.assertEqual(runner.main(), 0)
                self.assertEqual(execute.call_count, 2)
                call = execute.call_args
                self.assertEqual(call.kwargs['env']['QT_QPA_PLATFORM'], 'windows')
                self.assertIn('dev/tools/isolated_windows_desktop.py', call.args[0])
                self.assertIn('--no-tests=error', call.args[0])

    def test_linux_phase_never_launches_interactive_windows_drivers(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner.os, 'environ', {}), \
                    patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.sys, 'platform', 'win32'), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--suite', 'full', '--phase', 'linux']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)) as execute:
                self.assertEqual(runner.main(), 0)
                self.assertEqual(execute.call_count, 1)
                self.assertIn('dev/tools/build_linux.py', execute.call_args.args[0])

    def test_default_blocks_before_launching_any_process(self):
        with patch.object(runner.os, 'environ', {}), \
                patch.object(runner.sys, 'argv', ['validate_frame.py', '--suite', 'full', '--phase', 'all']), \
                patch.object(runner.subprocess, 'run') as execute:
            with self.assertRaisesRegex(RuntimeError, 'system mouse'):
                runner.main()
            execute.assert_not_called()

    def test_capture_failure_keeps_later_checks_and_failure_status(self):
        with TemporaryDirectory() as directory:
            calls = []

            def execute(command, **kwargs):
                calls.append(command)
                return SimpleNamespace(returncode=int('--continuous-only' in command))

            with patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.subprocess, 'run', side_effect=execute), \
                    patch.object(runner.sys, 'platform', 'win32'), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--suite', 'full', '--phase', 'all', '--linux']), \
                    patch.object(runner.os, 'environ', dict(runner.os.environ, CROUNDEDFRAME_ALLOW_INTERACTIVE_INPUT='1')):
                self.assertEqual(runner.main(), 1)
            self.assertTrue(any('--settings' in command for command in calls))
            self.assertTrue(any('dev/tools/build_linux.py' in command for command in calls))
            import json
            report = json.loads((Path(directory) / 'result.json').read_text(encoding='utf-8'))
            self.assertEqual(report['status'], 'failed')
            self.assertEqual(sum(check['exit_code'] != 0 for check in report['checks']), 2)

    def test_no_selection_cannot_start_full_regression(self):
        with patch.object(runner.sys, 'argv', ['validate_frame.py']), \
                patch.object(runner.subprocess, 'run') as execute:
            with self.assertRaises(SystemExit) as error:
                runner.main()
            self.assertEqual(error.exception.code, 2)
            execute.assert_not_called()

    def test_plan_has_no_build_or_report_side_effects(self):
        with patch.object(runner.sys, 'argv', ['validate_frame.py', '--qt', 'AnyTests::someCase', '--plan']), \
                patch.object(runner.subprocess, 'run') as execute, \
                patch.object(runner, 'source_digest') as digest:
            self.assertEqual(runner.main(), 0)
            execute.assert_not_called()
            digest.assert_not_called()

    def test_generic_python_scope_never_builds_or_launches_linux(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--python-test', 'test_release_packaging.py', '--linux']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)) as execute:
                self.assertEqual(runner.main(), 0)
                self.assertEqual(execute.call_count, 1)
                self.assertIn('test_release_packaging.py', execute.call_args.args[0])

    def test_generic_qt_scope_is_forwarded_to_linux_without_native_gestures(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.sys, 'platform', 'win32'), \
                    patch.object(runner.os, 'environ', dict(runner.os.environ, PATH='')), \
                    patch('cmake_test_targets.executable_artifact', return_value=Path(directory) / 'private' / 'AnyTests.exe'), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--qt', 'AnyTests::someCase', '--linux']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)) as execute:
                self.assertEqual(runner.main(), 0)
                commands = [call.args[0] for call in execute.call_args_list]
                self.assertEqual(len(commands), 3)
                self.assertTrue(any('someCase' in command for command in commands))
                self.assertTrue(any(str(Path(directory) / 'private' / 'AnyTests.exe') in command for command in commands))
                self.assertIn('AnyTests::someCase', commands[-1])
                self.assertNotIn('ctest', ' '.join(commands[1]))
                self.assertIn('--qt',commands[0])
                self.assertIn('AnyTests',commands[0])

    def test_selection_is_repeatable_and_rejects_unsafe_or_ambiguous_inputs(self):
        from validation_suites import selection, SCOPES
        original = repr(SCOPES)
        selected = selection(['icons'], qt=['CRoundedFrameTests::extraCase'])
        self.assertIn('extraCase', selected['qt'][0][1])
        self.assertEqual(repr(SCOPES), original)
        self.assertNotIn('extraCase', selection(['icons'])['qt'][0][1])
        for kwargs in ({'scopes': ['full', 'icons']}, {'scopes': [], 'qt': ['../Bad::test']},
                       {'scopes': [], 'ctests': ['.*']}, {'scopes': [], 'checks': ['../bad.py']}):
            with self.assertRaises(ValueError):
                selection(**kwargs)

    def test_qt_dataset_selection_preserves_the_exact_case_and_rejects_options(self):
        from validation_suites import selection
        result=selection([],qt=['AnyTests::someCase:filesystem','AnyTests::someCase:synthetic','AnyTests::someCase:filesystem'])
        self.assertEqual(result['qt'],[('AnyTests',['someCase:filesystem','someCase:synthetic'])])
        for value in ['AnyTests::someCase:', 'AnyTests::someCase:-o','AnyTests::someCase:../escape','AnyTests::someCase:one:two','AnyTests::someCase:bad\ncase']:
            with self.assertRaises(ValueError):selection([],qt=[value])

    def test_source_drift_rejects_selected_success(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', side_effect=['before', 'after']), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--suite', 'packaging']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)):
                self.assertEqual(runner.main(), 1)

    def test_linux_generic_scope_does_not_enter_full_desktop_pipeline(self):
        import runpy
        from unittest.mock import mock_open
        with TemporaryDirectory() as directory:
            with patch.object(sys, 'platform', 'linux'), \
                    patch.object(sys, 'argv', ['build_linux.py', '--test', '--desktop',
                                              '--qt', 'AnyTests::someCase', '--ctest', 'appearance_contract']), \
                    patch.object(runner.os, 'environ', dict(runner.os.environ, DISPLAY=':private')), \
                    patch.object(Path, 'home', return_value=Path(directory)), \
                    patch.object(Path, 'exists', return_value=True), \
                    patch.object(Path, 'open', mock_open()), \
                    patch('generate_application_info.load_application', return_value={'product':'CRoundedFrame'}), \
                    patch('pipeline_resources.managed_entry'), \
                    patch('cmake_cache_guard.check_cmake_cache'), \
                    patch('build_environment.linux_qt_sdk',return_value=Path(directory)/'Qt'), \
                    patch('cmake_test_targets.selected_targets',return_value=['AnyTests','AppearanceTests']), \
                    patch('cmake_test_targets.target_models',return_value=[{'name':'CRoundedFrame','id':'entry'},{'name':'AnyTests','id':'any','dependencies':[{'id':'ui'}]},{'name':'AppearanceTests','id':'appearance'},{'name':'frame_ui','id':'ui'}]), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0,stdout='')) as execute:
                with self.assertRaises(SystemExit) as error:
                    runpy.run_path(str(SOURCE.parent / 'build_linux.py'), run_name='__main__')
                self.assertEqual(error.exception.code, 0)
                commands = [call.args[0] for call in execute.call_args_list]
                self.assertEqual(len(commands), 4)  # configure, build, one CTest, one Qt function
                self.assertIn('someCase', commands[-1])
                self.assertIn('^(appearance_contract)$', commands[-2])
                self.assertIn('--no-tests=error', commands[-2])
                self.assertIn('--target',commands[1])
                self.assertEqual(set(commands[1][commands[1].index('--target')+1:]),{'AnyTests','AppearanceTests','CRoundedFrame'})
                self.assertTrue(all('verify_linux_native_gestures.py' not in ' '.join(command) for command in commands))

    def test_each_ctest_name_is_checked_independently(self):
        with TemporaryDirectory() as directory:
            with patch.object(runner, 'OUTPUT', Path(directory)), \
                    patch.object(runner, 'source_digest', return_value='unchanged'), \
                    patch.object(runner.sys, 'platform', 'win32'), \
                    patch.object(runner.os, 'environ', dict(runner.os.environ, PATH='')), \
                    patch.object(runner.sys, 'argv', ['validate_frame.py', '--ctest', 'exists', '--ctest', 'missing']), \
                    patch.object(runner.subprocess, 'run', return_value=SimpleNamespace(returncode=0)) as execute:
                self.assertEqual(runner.main(), 0)
                commands = [call.args[0] for call in execute.call_args_list]
                self.assertEqual(len(commands), 3)
                self.assertIn('^(exists)$', commands[1])
                self.assertIn('^(missing)$', commands[2])
                self.assertTrue(all('--no-tests=error' in command for command in commands[1:]))


if __name__ == '__main__':
    unittest.main()
