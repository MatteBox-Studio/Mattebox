import json
import subprocess
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import run_source


class SourceLauncherTests(unittest.TestCase):
    def configure(self,root,product):
        path=root/'dev/config/application.json'
        path.parent.mkdir(parents=True)
        path.write_text(json.dumps(dict(product=product,version='0.1',manifest_url='',
                                        public_key_der_base64='')),encoding='utf-8')


    def test_normal_entry_is_built_before_launch_and_arguments_are_preserved(self):
        for platform in ('win32','linux'):
            with self.subTest(platform=platform),tempfile.TemporaryDirectory() as temporary:
                root=Path(temporary);home=root/'home';calls=[]
                self.configure(root,'ExampleApp')
                build=root/'build' if platform=='win32' else home/'.cache/exampleapp/build'
                executable=build/('ExampleApp.exe' if platform=='win32' else 'ExampleApp')
                def run(command,**options):
                    calls.append((command,options))
                    if len(calls)==1:executable.parent.mkdir(parents=True,exist_ok=True);executable.write_bytes(b'fixture')
                    return SimpleNamespace(returncode=0)
                with patch.object(run_source.sys,'platform',platform),patch.object(run_source.Path,'home',return_value=home),patch.object(run_source,'linux_qt_sdk',return_value=root/'sdk'),patch.object(run_source,'run_background',side_effect=run),patch.object(run_source.subprocess,'run',side_effect=run):
                    output=io.StringIO()
                    with contextlib.redirect_stdout(output):self.assertEqual(run_source.launch(['--screenshot','a path.png'],True,root),0)
                    self.assertIn('Checking source build',output.getvalue());self.assertIn('Starting source application',output.getvalue())
                self.assertIn('--target',calls[0][0]);self.assertEqual(calls[0][0][-1],'ExampleApp')
                self.assertEqual(calls[1][0],[str(executable),'--screenshot','a path.png'])
                self.assertEqual(calls[1][1]['cwd'],root)
                self.assertNotIn('startupinfo',calls[1][1]);self.assertNotIn('creationflags',calls[1][1])

    def test_failed_or_missing_entry_never_launches_an_unbuilt_binary(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            self.configure(root,'ExampleApp')
            with patch.object(run_source,'run_background',side_effect=subprocess.CalledProcessError(1,['build'])),patch.object(run_source.subprocess,'Popen') as spawn:
                with self.assertRaises(subprocess.CalledProcessError):run_source.launch([],False,root)
                spawn.assert_not_called()
            with patch.object(run_source,'run_background',return_value=SimpleNamespace(returncode=0)),patch.object(run_source.subprocess,'Popen') as spawn:
                with self.assertRaises(RuntimeError):run_source.launch([],False,root)
                spawn.assert_not_called()

    def test_root_cmd_delegates_to_the_same_source_owner(self):
        text=(run_source.ROOT/'run.cmd').read_text(encoding='utf-8')
        self.assertIn('dev\\tools\\run_source.py',text)
        self.assertIn('%*',text)
        self.assertNotIn('start ""',text)

    def test_ready_source_entry_never_waits_for_an_unrelated_validation_build(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);executable=root/'build/ExampleApp.exe';executable.parent.mkdir();executable.write_bytes(b'fixture')
            self.configure(root,'ExampleApp')
            with patch.object(run_source.sys,'platform','win32'),patch.object(run_source,'run_background') as build,patch.object(run_source.subprocess,'Popen') as spawn:
                self.assertEqual(run_source.launch([],False,root),0);build.assert_not_called()
                self.assertEqual(spawn.call_args.args[0],[str(executable)])
                self.assertNotIn('startupinfo',spawn.call_args.kwargs);self.assertNotIn('creationflags',spawn.call_args.kwargs)
            with patch.object(run_source.sys,'platform','win32'),patch.object(run_source,'run_background',return_value=SimpleNamespace(returncode=0)) as build,patch.object(run_source.subprocess,'Popen'):
                self.assertEqual(run_source.launch([],False,root,force_build=True),0)
                self.assertEqual(build.call_args.args[0][-2:],['--target','ExampleApp'])


if __name__=='__main__':unittest.main()
