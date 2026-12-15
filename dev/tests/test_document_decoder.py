"""Imported preview decoders must never drift silently."""
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('document_decoder_gate', ROOT / 'dev/tools/check_document_decoder.py')
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


class DocumentDecoderContract(unittest.TestCase):
    def test_windows_autocrlf_checkout_preserves_the_imported_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);repository=root/'repository';repository.mkdir()
            shutil.copy2(ROOT/'.gitattributes',repository/'.gitattributes')
            shutil.copytree(ROOT/'dev/third_party/expat-preview',repository/'dev/third_party/expat-preview')
            def git(*arguments):
                return subprocess.run(['git','-c','core.autocrlf=true','-C',str(repository),*arguments],check=True,capture_output=True)
            git('init');git('add','.')
            checkout=root/'checkout';git('checkout-index','--all','--prefix='+checkout.as_posix()+'/')
            gate.check(checkout)

    def test_missing_inventory_member_is_not_a_valid_review(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);destination=root/'dev/third_party/expat-preview'
            shutil.copytree(ROOT/'dev/third_party/expat-preview',destination)
            path=destination/'manifest.json';manifest=json.loads(path.read_text(encoding='utf-8'))
            manifest['files'].pop('LICENSE')
            path.write_text(json.dumps(manifest),encoding='utf-8')
            with self.assertRaisesRegex(ValueError,'Incomplete'):
                gate.check(root)

    def test_current_import_is_pinned(self):
        gate.check(ROOT)

    def test_runtime_and_api_changes_are_rejected(self):
        for name in ('libexpat-1.dll', 'expat.h', 'LICENSE', 'expat.def'):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                destination = root / 'dev/third_party/expat-preview'
                shutil.copytree(ROOT / 'dev/third_party/expat-preview', destination)
                with (destination / name).open('ab') as output:
                    output.write(b'drift')
                with self.assertRaisesRegex(ValueError, 'dependency drift'):
                    gate.check(root)
