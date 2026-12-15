"""CMake metadata routes arbitrary warm/cold tests to only their real targets."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from cmake_test_targets import request_codemodel, resolve, selected_targets,with_application_entry,needs_owned_native_phase_tests,executable_artifact


class QtGuiDeploymentContractTests(unittest.TestCase):
    def test_runtime_copy_excludes_sdk_gui_and_build_checks_deployed_hash(self):
        root=Path(__file__).resolve().parents[2]
        cmake=(root/'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
        for target in ('${FRAME_PRODUCT}','${FRAME_PRODUCT}Acceptance'):
            self.assertIn('$<FILTER:$<TARGET_RUNTIME_DLLS:'+target+'>,EXCLUDE,',cmake)
        self.assertIn('add_custom_target(qtgui_candidate_runtime ALL',cmake)
        self.assertIn('add_dependencies(qtgui_candidate_runtime ${FRAME_PRODUCT}Acceptance)',cmake)
        build=(root/'dev/tools/build_windows.py').read_text(encoding='utf-8')
        self.assertIn('Project QtGui deployment mismatch',build)
        self.assertIn("digest(candidate)!=digest(deployed)",build)


class CMakeTargetsTest(unittest.TestCase):
    def test_owned_native_phase_target_is_explicit_and_defaults_off(self):
        self.assertFalse(needs_owned_native_phase_tests())
        self.assertFalse(needs_owned_native_phase_tests(['other_contract'],['OwnedNativePhaseDispatchTestsExtra::case'],['OtherTarget']))
        self.assertTrue(needs_owned_native_phase_tests(qt=['OwnedNativePhaseDispatchTests']))
        self.assertTrue(needs_owned_native_phase_tests(qt=['OwnedNativePhaseDispatchTests::blockedNativePhaseDoesNotMultiplyOrBlockOtherTargets']))
        self.assertTrue(needs_owned_native_phase_tests(ctests=['owned_native_phase_dispatch_contract']))
        self.assertTrue(needs_owned_native_phase_tests(targets=['OwnedNativePhaseDispatchTests']))

    def test_executable_artifact_resolves_nested_output_and_rejects_escape(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as directory:
            build=Path(directory).resolve();nested=build/'private'/'AnyTests.exe'
            with patch('cmake_test_targets.target_models',return_value=[dict(name='AnyTests',type='EXECUTABLE',artifacts=[dict(path='private/AnyTests.exe')])]):
                self.assertEqual(executable_artifact(build,'AnyTests'),nested)
            with patch('cmake_test_targets.target_models',return_value=[dict(name='AnyTests',type='EXECUTABLE',artifacts=[dict(path='../escape/AnyTests.exe')])]):
                with self.assertRaises(ValueError):executable_artifact(build,'AnyTests')

    def test_ui_dependency_keeps_the_normal_entry_without_widening_backend_checks(self):
        with tempfile.TemporaryDirectory() as directory:
            build=Path(directory);self.fixture(build);reply=build/'.cmake/api/v1/reply'
            model=json.loads((reply/'model.json').read_text(encoding='utf-8'))
            for name in ('frame_ui','CRoundedFrame','ExampleApp'):
                (reply/(name+'.json')).write_text(json.dumps(dict(name=name,id=name,artifacts=[])),encoding='utf-8')
                model['configurations'][0]['targets'].append(dict(jsonFile=name+'.json'))
            (reply/'model.json').write_text(json.dumps(model),encoding='utf-8')
            tests=json.loads((reply/'AnyTests.json').read_text(encoding='utf-8'));tests['dependencies']=[dict(id='frame_ui')]
            (reply/'AnyTests.json').write_text(json.dumps(tests),encoding='utf-8')
            self.assertEqual(with_application_entry(build,['AnyTests']),['AnyTests','CRoundedFrame'])
            self.assertEqual(with_application_entry(build,['OtherProbe']),['OtherProbe'])
            self.assertEqual(with_application_entry(build,[]),[])
            self.assertEqual(with_application_entry(build,['OtherProbe'],preserve=True),['CRoundedFrame','OtherProbe'])
            self.assertEqual(with_application_entry(build,['AnyTests'],product='ExampleApp'),['AnyTests','ExampleApp'])

    def fixture(self, build):
        reply = build / '.cmake/api/v1/reply'
        reply.mkdir(parents=True)
        references = []
        for name in ('AnyTests', 'OtherProbe', 'UnrelatedTests'):
            file = name + '.json'
            (reply / file).write_text(json.dumps(dict(name=name, artifacts=[dict(path='bin/' + name)])), encoding='utf-8')
            references.append(dict(jsonFile=file))
        (reply / 'model.json').write_text(json.dumps(dict(configurations=[dict(name='Release', targets=references)])), encoding='utf-8')
        (reply / 'index-current.json').write_text(json.dumps(dict(reply={'codemodel-v2': dict(jsonFile='model.json')})), encoding='utf-8')

    def test_native_and_script_probe_arguments_select_only_their_own_targets(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory).resolve();self.fixture(build)
            info = dict(tests=[dict(name='arbitrary_contract', command=[str(build/'bin/AnyTests')]),
                dict(name='script_contract', command=[sys.executable, 'script.py', '--probe', str(build/'bin/OtherProbe')]),
                dict(name='source_only', command=[sys.executable, 'check.py'])])
            self.assertEqual(resolve(build, info, ['script_contract','arbitrary_contract'], []), ['AnyTests','OtherProbe'])
            self.assertEqual(resolve(build, info, ['source_only'], []), [])
            self.assertEqual(resolve(build, info, [], ['AnyTests::case']), ['AnyTests'])
            for ctests, qt in ((['unknown'], []), ([], ['Unknown::case'])):
                with self.assertRaises(ValueError):resolve(build, info, ctests, qt)
            with self.assertRaises(ValueError):
                resolve(build,dict(tests=[dict(name='orphan',command=[str(build/'Unknown')])]),['orphan'],[])

    def test_cold_ctest_requires_traced_command_instead_of_silently_building_all(self):
        with tempfile.TemporaryDirectory() as directory:
            build=Path(directory).resolve();self.fixture(build)
            info=dict(tests=[dict(name='new_contract')])
            with self.assertRaises(ValueError):resolve(build,info,['new_contract'],[])
            self.assertEqual(resolve(build,info,['new_contract'],[],{'new_contract':['python','script.py','$<TARGET_FILE:OtherProbe>']}),['OtherProbe'])
            with self.assertRaises(ValueError):resolve(build,info,['new_contract'],[],{'new_contract':['$<TARGET_FILE:Missing>']})

    @unittest.skipUnless(shutil.which('cmake') and shutil.which('ctest'), 'Existing CMake tools required')
    def test_real_cold_cmake_registration_is_resolved_without_compiling_unrelated_targets(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);build=root/'out'
            # NONE keeps this contract independent of an installed compiler.
            (root/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.24)\nproject(RouteFixture NONE)\n'
                'enable_testing()\nadd_custom_target(AnyTests COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_BINARY_DIR}/AnyTests")\n'
                'add_custom_target(UnrelatedTests COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_BINARY_DIR}/UnrelatedTests")\n'
                'add_test(NAME cold_contract COMMAND AnyTests)\n',encoding='ascii')
            request_codemodel(build)
            command=['cmake','-S',str(root),'-B',str(build)]
            subprocess.run(command,check=True,capture_output=True)
            self.assertEqual(selected_targets(build,command,['cold_contract']),['AnyTests'])
            self.assertFalse((build/'AnyTests').exists())
            self.assertFalse((build/'UnrelatedTests').exists())


if __name__=='__main__':unittest.main()
