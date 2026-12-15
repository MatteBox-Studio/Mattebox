import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace
from contextlib import nullcontext
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import build_environment as environment
from check_template_identity import violations

class BuildEnvironmentTests(unittest.TestCase):
    def test_windows_background_processes_cannot_request_a_visible_console(self):
        calls=[]
        native=SimpleNamespace(STARTUPINFO=lambda:SimpleNamespace(dwFlags=0,wShowWindow=1),STARTF_USESHOWWINDOW=1,
                               CREATE_NO_WINDOW=0x08000000,run=lambda command,**kwargs:calls.append((command,kwargs)))
        with patch.object(environment.os,'name','nt'),patch.object(environment,'subprocess',native),patch('desktop_preview.preview_session',side_effect=lambda command:nullcontext(command)):
            environment.run_background(['wsl.exe','--','true'],creationflags=0)
            options=calls[0][1];self.assertEqual(options['creationflags'],native.CREATE_NO_WINDOW)
            self.assertEqual(options['startupinfo'].wShowWindow,0)
            self.assertEqual(options['startupinfo'].dwFlags&1,1)
            with self.assertRaises(ValueError):environment.run_background(['wsl.exe'],startupinfo=object())
        with patch.object(environment.os,'name','posix'):
            self.assertEqual(environment.background_process_options(),{})
    def test_wsl_uses_host_default_or_explicit_configuration_without_product_name(self):
        with patch.dict(os.environ,{'FRAME_WSL_DISTRO':''}):
            self.assertEqual(environment.wsl_command('/work',['python3','build.py']),['wsl.exe','--cd','/work','--','python3','build.py'])
        with patch.dict(os.environ,{'FRAME_WSL_DISTRO':'Builder'}):
            self.assertEqual(environment.wsl_command('/work',['true'])[:3],['wsl.exe','-d','Builder'])
    def test_linux_sdk_discovery_requires_one_existing_sdk_or_explicit_path(self):
        with tempfile.TemporaryDirectory() as directory,patch.object(environment.Path,'home',return_value=Path(directory)):
            with patch.dict(os.environ,{'QT_PREFIX':'','FRAME_LINUX_QT_VERSION':'6.8.2'}):
                with self.assertRaises(RuntimeError):environment.linux_qt_sdk()
                sdk=Path(directory)/'.local/share/custom-toolchains/Qt/6.8.2/gcc_64'
                marker=sdk/'lib/cmake/Qt6/Qt6Config.cmake';marker.parent.mkdir(parents=True);marker.touch()
                self.assertEqual(environment.linux_qt_sdk(),sdk)
                second=Path(directory)/'Qt/6.8.2/gcc_64/lib/cmake/Qt6/Qt6Config.cmake';second.parent.mkdir(parents=True);second.touch()
                with self.assertRaises(RuntimeError):environment.linux_qt_sdk()
    def test_brand_gate_rejects_renamed_document_and_accepts_generic_template(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);docs=root/'dev/docs';docs.mkdir(parents=True)
            document=docs/'renamed.md';document.write_text('SP migration',encoding='utf-8')
            self.assertEqual(len(violations(root)),1)
            document.write_text('Application update pipeline',encoding='utf-8')
            self.assertEqual(violations(root),[])

if __name__=='__main__':unittest.main()
