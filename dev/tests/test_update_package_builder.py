"""Local-only package production uses disposable in-memory signing keys."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
sys.path.insert(0, str(TOOLS))
from build_update_package import build
from update_package_format import verify_inventory, safe_path, valid_publication_version, encode_manifest, sign_manifest
from update_package_format import compare_publication_versions
from cryptography.hazmat.primitives.asymmetric import rsa


class UpdatePackageBuilderTests(unittest.TestCase):
    def test_exact_base_content_identity_is_the_same_after_full_or_patch_installation(self):
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            base=Path(directory);root=base/'product';(root/'runtime').mkdir(parents=True)
            for name,data in {'Sample.exe':b'launcher','runtime/Sample.exe':b'program','runtime/value':b'A'}.items():
                (root/name).write_bytes(data)
            first=base/'first.zip';build(root,first,'Sample','win-x64','1.0-release',key)
            (root/'runtime/value').write_bytes(b'B')
            full,patch=base/'second-full.zip',base/'second-patch.zip'
            second=build(root,full,'Sample','win-x64','1.1-release',key)
            build(root,patch,'Sample','win-x64','1.1-release',key,[first])
            (root/'runtime/value').write_bytes(b'C');results=[]
            for index,previous in enumerate((full,patch)):
                output=base/f'third-{index}.zip'
                result=build(root,output,'Sample','win-x64','1.2-release',key,[previous]);results.append(result)
                self.assertEqual(result['base_release_id'],second['release_id'])
                with zipfile.ZipFile(output) as archive:
                    fields,_=verify_inventory(archive.read('runtime/update.manifest'),archive.read('runtime/update.signature'),key.public_key(),'Sample','win-x64')
                self.assertEqual(fields['base_release_id'],second['release_id'])
            self.assertNotEqual(results[0]['base_id'],results[1]['base_id'])
            self.assertEqual(results[0]['base_release_id'],results[1]['base_release_id'])
    def test_compact_cumulative_packages_include_intermediate_reversions_and_deletions(self):
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            base=Path(directory);root=base/'product';(root/'runtime').mkdir(parents=True)
            for path,data in {'Sample.exe':b'launcher','runtime/Sample.exe':b'program','runtime/value':b'A'}.items():
                (root/path).write_bytes(data)
            first_state,second_state,third_state=(base/(name+'.json') for name in ('first','second','third'))
            build(root,base/'first.zip','Sample','win-x64','1.0-release',key,baseline_output=first_state)
            (root/'runtime/value').write_bytes(b'B');(root/'runtime/transient').write_bytes(b'temporary')
            build(root,base/'second.zip','Sample','win-x64','1.1-release',key,
                cumulative_baseline=first_state.read_bytes(),baseline_output=second_state)
            (root/'runtime/value').write_bytes(b'A');(root/'runtime/transient').unlink()
            final=base/'third.zip'
            result=build(root,final,'Sample','win-x64','1.2-release',key,
                cumulative_baseline=second_state.read_bytes(),baseline_output=third_state)
            self.assertEqual(result['kind'],'patch');self.assertEqual(result['base_id'],'*')
            self.assertEqual(result['minimum_version'],'1.0-release')
            full=base/'target-full.zip';build(root,full,'Sample','win-x64','1.2-release',key)
            from_full=base/'from-full.zip'
            streamed=build(full,from_full,'Sample','win-x64','1.2-release',key,cumulative_baseline=second_state.read_bytes())
            self.assertEqual(streamed['release_id'],result['release_id'])
            with zipfile.ZipFile(final) as a,zipfile.ZipFile(from_full) as b:
                self.assertEqual(a.namelist(),b.namelist())
                for name in a.namelist():self.assertEqual(a.read(name),b.read(name))
            with zipfile.ZipFile(final) as archive:
                self.assertIn('runtime/value',archive.namelist());self.assertNotIn('Sample.exe',archive.namelist())
                fields,_=verify_inventory(archive.read('runtime/update.manifest'),archive.read('runtime/update.signature'),key.public_key(),'Sample','win-x64')
                import base64
                self.assertEqual(base64.b64decode(fields['delete.0']),b'runtime/transient')
            reset=build(root,base/'reset.zip','Sample','win-x64','2.0-release',key,
                cumulative_baseline=third_state.read_bytes(),baseline_output=base/'reset.json')
            self.assertEqual(reset['kind'],'full')
            predecessor=build(root,base/'revision.zip','Sample','win-x64','2.0-release',key,
                cumulative_baseline=third_state.read_bytes(),reset_baseline=True,revision_baseline=True)
            self.assertEqual(predecessor['kind'],'patch');self.assertEqual(predecessor['minimum_version'],'1.2-release')
            with self.assertRaises(ValueError):
                build(root,base/'refused.zip','Sample','win-x64','2.0-release',key,baseline_output=first_state)
            self.assertFalse((base/'refused.zip').exists())

    def test_signed_metadata_matches_native_rejection_contract(self):
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        files=[dict(path=path,size=1,sha256='a'*64,mode=0o644,critical=True,apply=True)
               for path in ('Sample.exe','runtime/Sample.exe')]
        payload=encode_manifest('Sample','win-x64','1.0-release',files)
        fields=dict(line.split('=',1) for line in payload.decode().splitlines())
        cases=[{'version':'1.2.3.4.5'},{'kind':'unknown'},{'base_release_id':'bad'},
               {'base_release_id':'a'*64},{'file.0.size':'-1'},
               {'file.0.size':str((1<<50)+1)},{'file.0.mode':'511'}, {'file.0.apply':'2'},
               {'file.0.critical':'2'},{'file.0.critical':'0'},{'file.0.apply':'0'},
               {'delete_count':'1','delete.0':'cnVudGltZS9vbGQudHh0'},
               {'file.1.path':'U2FtcGxlLmV4ZQ=='}, {'file.1.path':'cnVudGltZS91cGRhdGUubWFuaWZlc3Q='}]
        for changes in cases:
            with self.subTest(changes=changes):
                altered=dict(fields,**changes)
                content=''.join(f'{name}={value}\n' for name,value in altered.items()).encode()
                with self.assertRaises(ValueError):
                    verify_inventory(content,sign_manifest(key,content),key.public_key(),'Sample','win-x64')

    def test_publication_versions_match_shared_native_matrix(self):
        cases = json.loads((Path(__file__).parent / 'fixtures/update_version_matrix.json').read_text(encoding='utf-8'))
        for version in cases['publication_valid']:
            self.assertTrue(valid_publication_version(version), version)
        for version in cases['publication_invalid']:
            self.assertFalse(valid_publication_version(version), version)
        self.assertFalse(valid_publication_version('1.' + '2' * 128))
        for left,a in enumerate(cases['ordered']):
            for right,b in enumerate(cases['ordered']):
                self.assertEqual(compare_publication_versions(a,b),(left>right)-(left<right),(a,b))

    def test_full_exact_and_cumulative_keep_complete_target_inventory(self):
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'distribution'
            (root / 'runtime').mkdir(parents=True)
            for name, data in [('CRoundedFrame.exe', b'launcher'), ('runtime/CRoundedFrame.exe', b'old'), ('runtime/old.txt', b'old data')]:
                (root / name).write_bytes(data)
            old = Path(directory) / 'old.zip'
            build(root, old, 'CRoundedFrame', 'win-x64', '0.2-release', key)
            (root / 'runtime/CRoundedFrame.exe').write_bytes(b'new')
            (root / 'runtime/old.txt').unlink()
            exact = Path(directory) / 'exact.zip'
            build(root, exact, 'CRoundedFrame', 'win-x64', '0.3-release', key, [old])
            with zipfile.ZipFile(exact) as archive:
                self.assertNotIn('CRoundedFrame.exe', archive.namelist())
                self.assertIn('runtime/CRoundedFrame.exe', archive.namelist())
                fields, files = verify_inventory(archive.read('runtime/update.manifest'), archive.read('runtime/update.signature'), key.public_key(), 'CRoundedFrame', 'win-x64')
                self.assertEqual(len(files), 2)
                self.assertEqual(fields['delete_count'], '1')
                self.assertEqual(fields['file.0.apply'], '0')
            cumulative = Path(directory) / 'cumulative.zip'
            result = build(root, cumulative, 'CRoundedFrame', 'win-x64', '0.4-release', key, [old, exact])
            self.assertEqual(result['base_id'], '*')
            with self.assertRaises(ValueError):
                build(root, root / 'inside.zip', 'CRoundedFrame', 'win-x64', '0.4-release', key)
            wrong = rsa.generate_private_key(public_exponent=65537, key_size=2048)
            with self.assertRaises(Exception):
                build(root, Path(directory) / 'wrong.zip', 'CRoundedFrame', 'win-x64', '0.4-release', wrong, [old])

    def test_nonportable_paths_are_rejected(self):
        for value in ('../outside', 'runtime/CON', 'runtime/a.', 'runtime/a ', 'runtime/a:b', 'runtime//a', '/absolute'):
            with self.subTest(value=value), self.assertRaises(ValueError):
                safe_path(value)


if __name__ == '__main__':
    unittest.main()
