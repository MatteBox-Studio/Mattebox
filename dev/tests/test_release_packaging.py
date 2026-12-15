"""Packaging layout contract without compiling or accessing the installed SDK."""
import importlib.util
import base64
import json
import shutil
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
import struct
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
SPEC = importlib.util.spec_from_file_location(
    'frame_packaging', Path(__file__).resolve().parents[1] / 'tools/package_release.py')
PACKAGING = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKAGING)


class ReleaseLayoutTests(unittest.TestCase):
    def test_image_plugins_are_release_only_and_require_jpeg(self):
        with tempfile.TemporaryDirectory() as directory:
            sdk=Path(directory);plugins=sdk/'plugins/imageformats';plugins.mkdir(parents=True)
            for windows in (True,False):
                with self.assertRaisesRegex(RuntimeError,'JPEG'):PACKAGING.image_plugins(sdk,windows)
                name='qjpeg.dll' if windows else 'libqjpeg.so';(plugins/name).write_bytes(b'codec')
                (plugins/('qjpegd.dll' if windows else 'libqsvg.so')).write_bytes(b'excluded')
                self.assertEqual(PACKAGING.image_plugins(sdk,windows),['imageformats/'+name])
                (plugins/name).unlink()
    def test_native_metadata_has_one_verifier_for_packaging_and_extracted_acceptance(self):
        import base64
        import hashlib
        from types import SimpleNamespace
        app=dict(product='Sample',version='1.2-release',public_key_der_base64=base64.b64encode(b'public').decode())
        expected=dict(product='Sample',version='1.2-release',update_protocol=1,public_key_sha256=hashlib.sha256(b'public').hexdigest())
        with patch.object(PACKAGING.subprocess,'run',return_value=SimpleNamespace(stdout=json.dumps(expected))) as run:
            PACKAGING.verify_native_application(Path('program'),app)
            self.assertEqual(run.call_args.args[0],['program','--application-info'])
        for key,value in [('product','Other'),('version','0.1-release'),('update_protocol',2),('public_key_sha256','f'*64)]:
            with patch.object(PACKAGING.subprocess,'run',return_value=SimpleNamespace(stdout=json.dumps(dict(expected,**{key:value})))):
                with self.assertRaisesRegex(RuntimeError,'metadata differs'):PACKAGING.verify_native_application(Path('program'),app)

    def test_release_defaults_reject_invalid_inputs_before_copying(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);source=root/'defaults';source.mkdir();target=root/'runtime/defaults'
            (source/'good.json').write_text('{"value":1}',encoding='utf-8')
            bad=source/'secret.txt';bad.write_bytes(b'not runtime data')
            with self.assertRaisesRegex(ValueError,'JSON'):PACKAGING.bundle_release_defaults(source,target)
            self.assertFalse(target.exists());bad.unlink()
            bad=source/'array.json';bad.write_bytes(b'[]')
            with self.assertRaisesRegex(ValueError,'objects'):PACKAGING.bundle_release_defaults(source,target)
            self.assertFalse(target.exists());bad.unlink()
            PACKAGING.bundle_release_defaults(source,target)
            self.assertEqual((target/'good.json').read_bytes(),(source/'good.json').read_bytes())

    def test_credentials_match_product_trust_anchor_without_exposing_private_key_in_build_args(self):
        import base64
        import hashlib
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        pem=key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption())
        public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
        application=dict(product='Sample',public_key_der_base64=base64.b64encode(public).decode())
        shared=dict(product='Sample',signing_key=base64.b64encode(pem).decode(),password=' leading \\ "quote" ',revision='1-'+'a'*32)
        _,record,envelope=PACKAGING.release_credentials(application,shared=shared)
        self.assertEqual(record.password,shared['password']);self.assertEqual(envelope,shared)
        self.assertEqual(record.fingerprint,hashlib.sha256(record.password.encode()).hexdigest())
        self.assertNotIn(record.password,repr(record))
        for invalid in (dict(shared,product='Other'),dict(shared,revision='bad'),dict(shared,password='bad\nline')):
            with self.assertRaises(ValueError):PACKAGING.release_credentials(application,shared=invalid)

    def test_tool_and_licenses_are_runtime_only_and_real_retail_export_uses_shared_filename(self):
        import hashlib
        import os
        import zipfile
        from cryptography.hazmat.primitives.asymmetric import rsa
        from build_update_package import build
        with tempfile.TemporaryDirectory() as directory:
            directory=Path(directory);profile='win-x64' if os.name=='nt' else 'linux-x64'
            stage=directory/('Sample-'+profile);(stage/'runtime').mkdir(parents=True)
            executable='Sample'+('.exe' if os.name=='nt' else '')
            for name in (executable,'runtime/'+executable):
                target=stage/name;target.write_bytes(b'program');target.chmod(0o755)
            PACKAGING.bundle_archive_tool(stage/'runtime',profile)
            if os.name!='nt':
                for path in (stage/'runtime').rglob('*'):
                    if path.is_file():path.chmod(0o755 if path.name in (executable,'7zzs') else 0o644)
            self.assertTrue((stage/'runtime/licenses/7zip/License.txt').is_file())
            expected={'7z.exe','7z.dll'} if profile=='win-x64' else {'7zzs'}
            self.assertEqual({item.name for item in (stage/'runtime/tools/7zip').iterdir()},expected)
            key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
            signed=directory/'signed.zip';build(stage,signed,'Sample',profile,'1.2-release',key)
            with zipfile.ZipFile(signed) as package:
                for name in ('runtime/update.manifest','runtime/update.signature'):(stage/name).write_bytes(package.read(name))
            password='test \u6d4b\u8bd5 password'
            record=PACKAGING.PasswordRecord('Sample','1-'+'a'*32,hashlib.sha256(password.encode()).hexdigest(),password)
            output=directory/'dist';output.mkdir()
            archive=PACKAGING.export_retail(stage,output,dict(product='Sample',version='1.2-release'),profile,record,key,directory)
            self.assertRegex(archive.name,r'^Sample-v1\.2-release-'+profile+r'-[a-f0-9]{12}\.7z$')
            self.assertFalse(any(output.glob('*.zip')))
            extracted,_=PACKAGING.full_package_archive.extract(archive,directory/'verify','Sample',profile,password=password,public_key=key.public_key())
            self.assertTrue((extracted/'runtime/tools/7zip').is_dir())

    def test_offline_bundle_uses_signed_zip_and_native_header(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        from update_package_format import verify_discovery
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);archive=root/'signed.zip';archive.write_bytes(b'signed update bytes')
            key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
            application=dict(product='Sample',version='1.2-release')
            destination=root/'update.crfoffline'
            PACKAGING.export_offline_bundle(archive,destination,application,'win-x64',key,{'release_id':'a'*64})
            with destination.open('rb') as stream:
                self.assertEqual(stream.read(7),b'CRFOFF1');size=struct.unpack('>I',stream.read(4))[0]
                envelope=stream.read(size);self.assertEqual(stream.read(),archive.read_bytes())
            public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
            fields=verify_discovery(envelope,public,'Sample',version='1.2-release')
            self.assertEqual(base64.b64decode(fields['asset.win-x64.file_name']),b'signed.zip')
            self.assertEqual(fields['asset.win-x64.sha256'],PACKAGING.file_hash(archive))
            self.assertEqual(fields['full.win-x64.target_version'],base64.b64encode(b'1.2-release').decode())

    def test_release_outputs_and_successful_staging_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'dev/config').mkdir(parents=True)
            (root / 'dev/config/application.json').write_text(json.dumps(dict(product='CRoundedFrame', version='0.2-release',
                manifest_url='', public_key_der_base64='')), encoding='utf-8')
            sdk = root / '.local/share/test-build-sdks/Qt/6.8.2/gcc_64'
            marker=sdk/'lib/cmake/Qt6/Qt6Config.cmake'
            marker.parent.mkdir(parents=True);marker.write_bytes(b'fixture')
            for plugin in ('libqxcb.so', 'libqwayland-egl.so', 'libqwayland-generic.so'):
                path = sdk / 'plugins/platforms' / plugin
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b'plugin')
            tls = sdk / 'plugins/tls/libqopensslbackend.so'
            tls.parent.mkdir(parents=True, exist_ok=True)
            tls.write_bytes(b'tls-plugin')
            image=sdk/'plugins/imageformats/libqjpeg.so';image.parent.mkdir(parents=True);image.write_bytes(b'image-plugin')
            shutil.copytree(PACKAGING.ROOT/'dev/third_party/expat-preview', root/'dev/third_party/expat-preview')
            for relative in ('ui_runtime/resources/branding/application-256.png',
                             'ui_runtime/resources/branding/application.ico',
                             'ui_runtime/config/ChangeLog.md',
                             'dev/third_party/qtbase/LICENSES/LGPL.txt',
                             'dev/third_party/qwindowkit/LICENSE',
                             'dev/third_party/qt_stream_scale/NOTICE.txt',
                             'dev/third_party/miniz-3.0.2/LICENSE',
                             'dev/third_party/openexr-3.5.2/LICENSE.md',
                             'dev/third_party/openexr-3.5.2/PATENTS',
                             'dev/third_party/imath-3.2.3/LICENSE.md',
                             'dev/third_party/openexr-3.5.2/external/deflate/COPYING',
                             'dev/third_party/openexr-3.5.2/external/OpenJPH/LICENSE',
                             'dev/third_party/openexr-3.5.2/external/zstd/LICENSE'):
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b'fixture')
            (root/'ui_runtime/config/ChangeLog.md').write_text('## v0.2 (2026-10-25)\n- fixture release\n',encoding='utf-8')
            defaults=root/'ui_runtime/config/defaults/example.json'
            defaults.parent.mkdir(parents=True)
            defaults.write_text('{"value":1}',encoding='utf-8')
            commands = []

            def run(command, **kwargs):
                commands.append([str(value) for value in command])
                if command[:2] == ['cmake', '--build']:
                    (Path(command[2]) / 'CRoundedFrame').write_bytes(b'executable')
                    (Path(command[2]) / 'CRoundedFrame-session').write_bytes(b'session-helper')
                    (Path(command[2]) / 'FrameLauncher').write_bytes(b'launcher')

            with patch.object(PACKAGING, 'ROOT', root), \
                    patch.object(PACKAGING.sys, 'platform', 'linux'), \
                    patch.object(PACKAGING.sys, 'argv', ['package_release.py']), \
                    patch.object(PACKAGING.Path, 'home', return_value=root), \
                    patch.object(PACKAGING, 'run', side_effect=run), \
                    patch.object(PACKAGING, 'linux_dependencies', return_value=[]):
                PACKAGING.main()
                archive = root / 'dist/CRoundedFrame-linux-x64.tar.xz'
                self.assertTrue(archive.is_file())
                self.assertEqual([path.name for path in archive.parent.iterdir()], [archive.name])
                self.assertFalse((root / 'dev/artifacts').exists())
                self.assertFalse((root / 'build/release/staging/CRoundedFrame-linux-x64').exists())
                self.assertTrue((root / 'build/release/reports/linux-x64-manifest.json').is_file())
                self.assertIn('-DBUILD_TESTING=OFF', commands[0])
                self.assertFalse(any('ctest' in command or
                                     any('validate_frame.py' in part for part in command)
                                     for command in commands))
                self.assertEqual(commands[0][commands[0].index('-B') + 1],
                                 str(root / 'build/release/linux'))
                with tarfile.open(archive) as package:
                    self.assertIn('CRoundedFrame-linux-x64/CRoundedFrame', package.getnames())
                    self.assertIn('CRoundedFrame-linux-x64/runtime/CRoundedFrame', package.getnames())
                    self.assertIn('CRoundedFrame-linux-x64/runtime/CRoundedFrame-session', package.getnames())
                    self.assertIn('CRoundedFrame-linux-x64/runtime/plugins/tls/libqopensslbackend.so', package.getnames())
                    self.assertIn('CRoundedFrame-linux-x64/runtime/plugins/imageformats/libqjpeg.so',package.getnames())
                    self.assertIn('CRoundedFrame-linux-x64/runtime/defaults/example.json',package.getnames())
                    children = {name.split('/')[1] for name in package.getnames() if '/' in name}
                    self.assertEqual(children, {'CRoundedFrame', 'runtime'})
                with self.assertRaisesRegex(RuntimeError, 'existing archive'):
                    PACKAGING.main()


if __name__ == '__main__':
    unittest.main()
