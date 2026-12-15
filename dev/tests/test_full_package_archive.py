"""Real pinned 7-Zip tests; disposable signing keys and no publisher credentials."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from cryptography.hazmat.primitives.asymmetric import rsa
from build_update_package import build
import full_package_archive as archive


class FullArchiveTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.directory=Path(self.temp.name);self.profile='win-x64' if os.name=='nt' else 'linux-x64'
        self.root=self.directory/('Sample-'+self.profile);(self.root/'runtime').mkdir(parents=True)
        self.executable='Sample.exe' if os.name=='nt' else 'Sample'
        for path in (self.root/self.executable,self.root/'runtime'/self.executable):
            path.write_bytes(b'program');path.chmod(0o755)
        (self.root/'runtime/space name.txt').write_bytes(b'payload')
        (self.root/'runtime'/'\u6d4b\u8bd5.txt').write_bytes(b'utf8 filename')
        self.key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        self.signed=self.directory/'full.zip';build(self.root,self.signed,'Sample',self.profile,'1.2-release',self.key)
        with zipfile.ZipFile(self.signed) as package:
            for name in ('runtime/update.manifest','runtime/update.signature'):(self.root/name).write_bytes(package.read(name))

    def test_real_double_wrapper_preserves_stdin_passwords_and_native_signed_inventory(self):
        for index,password in enumerate(('plain test','a "quote" \\ tail \u6d4b\u8bd5',' leading and trailing ')):
            with self.subTest(index=index):
                output=self.directory/f'retail-{index}.7z'
                archive.create(self.root,output,'Sample',self.profile,'1.2-release',password,self.key.public_key())
                names={entry['Path'] for entry in archive.listing(output,password)[0]}
                self.assertEqual(names,{'Sample-'+self.profile+'.7z',archive.CONTRACT['note_name']})
                root,fields=archive.extract(output,self.directory/f'extracted-{index}','Sample',self.profile,password=password,public_key=self.key.public_key())
                self.assertEqual(fields['version'],'1.2-release')
                self.assertEqual((root/'runtime/space name.txt').read_bytes(),b'payload')
                if os.name!='nt':
                    self.assertEqual((root/self.executable).stat().st_mode&0o777,0o755)
                    self.assertEqual((root/'runtime/space name.txt').stat().st_mode&0o777,0o644)
                with self.assertRaises(archive.ArchiveError):
                    archive.extract(output,self.directory/f'wrong-{index}','Sample',self.profile,password='wrong password',public_key=self.key.public_key())
                with self.assertRaisesRegex(archive.ArchiveError,'already exists'):
                    archive.create(self.root,output,'Sample',self.profile,'1.2-release',password,self.key.public_key())

    def test_plain_legacy_single_layer_is_accepted_without_recursive_archive_discovery(self):
        legacy=self.root.with_name(self.root.name.lower());self.root.rename(legacy);self.root=legacy
        output=self.directory/'legacy.7z'
        archive.run_tool(['a',str(output),self.root.name,'-t7z','-mx1'],cwd=self.root.parent)
        root,_=archive.extract(output,self.directory/'legacy-extracted','Sample',self.profile,public_key=self.key.public_key())
        self.assertEqual((root/self.executable).read_bytes(),b'program')

    def test_invalid_password_and_inline_secret_flags_fail_before_process_creation(self):
        for password in ('','line\nbreak','line\rbreak','nul\0byte','x'*1025):
            with self.assertRaisesRegex(archive.ArchiveError,'one nonempty line'):
                archive.run_tool(['i'],password=password)
        with self.assertRaisesRegex(archive.ArchiveError,'private transport'):
            archive.run_tool(['i','-psecret'])

    @unittest.skipIf(os.name=='nt','POSIX archive scratch must not use the mounted source disk')
    def test_posix_wrapper_verification_uses_native_temporary_disk(self):
        temporary_directory=tempfile.TemporaryDirectory
        locations=[]
        def observe(*args,**kwargs):
            locations.append(kwargs.get('dir'))
            return temporary_directory(*args,**kwargs)
        with patch.object(archive.tempfile,'TemporaryDirectory',side_effect=observe):
            archive.create(self.root,self.directory/'native-temp.7z','Sample',self.profile,
                '1.2-release','test password',self.key.public_key())
        self.assertEqual(locations[0],Path(tempfile.gettempdir()))


if __name__=='__main__':unittest.main()
