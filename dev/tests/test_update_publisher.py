"""Publisher preflight rejects unsigned bytes before any remote mutation."""
from pathlib import Path
import base64
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from build_update_package import build
from publish_update import package_identity, candidate_batch, publication_packages, promote_candidate, cleanup_after_verified_publication
from cryptography.hazmat.primitives.asymmetric import rsa
from update_package_format import sign_manifest


class PublisherTests(unittest.TestCase):
    def test_windows_publication_requires_extracted_folder_and_selection_acceptance(self):
        from types import SimpleNamespace
        from unittest.mock import patch
        import publish_update
        for profile in ('win-x64','linux-x64'):
            with self.subTest(profile=profile),tempfile.TemporaryDirectory() as directory:
                root=Path(directory);output=root/'delivery';calls=[]
                args=SimpleNamespace(profile=profile,notes=None,output=output,application_config=root/'application.json',channel='public')
                def run(command,**unused):
                    calls.append(command)
                    if '--update-package' in command:
                        output.mkdir();(output/('Sample-v1.0-'+profile+'-fixture.7z')).write_bytes(b'fixture')
                    elif profile=='win-x64' and '--browser-entry' not in command:
                        raise AssertionError('Windows release omitted real folder/selection entry acceptance')
                with patch.object(publish_update,'ROOT',root),patch.object(sys,'platform','win32'), \
                     patch('validate_frame.source_digest',return_value='a'*64), \
                     patch.object(publish_update,'release_notes_for_publish'), \
                     patch.object(publish_update,'require_bundled_changelog'), \
                     patch.object(publish_update,'run_background',side_effect=run):
                    publish_update.build_publication(args,dict(product='Sample',version='1.0'))
                self.assertEqual(len(calls),2)
                self.assertEqual('--browser-entry' in calls[1],profile=='win-x64')
                self.assertTrue(args.full_package.is_file())
                import json
                receipts=list((root/'build/release/publication-build').glob('*/upload-ready.json'))
                self.assertEqual(len(receipts),1)
                receipt=json.loads(receipts[0].read_text(encoding='utf-8'))
                self.assertFalse(receipt['network'])
                self.assertEqual(receipt['stage'],'upload-ready')
                self.assertIn(str(args.full_package),receipt['command'])

    def test_prepare_only_never_constructs_transport_or_remote_secrets(self):
        from unittest.mock import patch
        import publish_update
        with patch.object(sys,'argv',['publish_update.py','--profile','win-x64','--channel','public','--build','--apply','--prepare-only']), \
             patch.object(publish_update,'load_application',return_value=dict(product='Sample',version='1.0')), \
             patch.object(publish_update,'release_notes_for_publish'), \
             patch.object(publish_update,'build_publication') as prepare, \
             patch.object(publish_update,'GatewaySession',side_effect=AssertionError('Local preparation must not inspect proxy')), \
             patch.object(publish_update,'PublisherSecrets',side_effect=AssertionError('No remote publication preparation')):
            publish_update.main()
            prepare.assert_called_once()

    def test_exact_patch_cannot_contradict_its_signed_base_content_identity(self):
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            base=Path(directory);root=base/'product';(root/'runtime').mkdir(parents=True)
            for name,data in {'Sample.exe':b'launcher','runtime/Sample.exe':b'program','runtime/value':b'A'}.items():
                (root/name).write_bytes(data)
            previous=base/'previous.zip';build(root,previous,'Sample','win-x64','1.0-release',key)
            (root/'runtime/value').write_bytes(b'B')
            full,patch=base/'full.zip',base/'patch.zip';build(root,full,'Sample','win-x64','1.1-release',key)
            build(root,patch,'Sample','win-x64','1.1-release',key,[previous])
            invalid=base/'wrong-base.zip'
            with zipfile.ZipFile(patch) as source,zipfile.ZipFile(invalid,'w') as target:
                fields=dict(line.split('=',1) for line in source.read('runtime/update.manifest').decode().splitlines())
                fields['base_release_id']='0'*64
                raw=''.join(name+'='+value+'\n' for name,value in fields.items()).encode()
                for name in source.namelist():
                    target.writestr(name,raw if name=='runtime/update.manifest' else sign_manifest(key,raw)
                        if name=='runtime/update.signature' else source.read(name))
            with self.assertRaisesRegex(ValueError,'base release'):
                publication_packages(full,[(previous,invalid)],key,'Sample','win-x64')
    def test_external_product_configuration_cannot_change_during_promotion(self):
        from unittest.mock import patch
        import publish_update
        original=dict(product='Sample',version='1.2-release',manifest_url='https://updates.invalid/manifest')
        changed=dict(original,version='1.3-release')
        class Store:
            def get(self,name):return b'test-only-token'
        def promote(session,origin,token,application,profile,store,revision,source_check,after_verified=None):
            source_check()
            raise AssertionError('Changed product configuration must not reach promotion')
        with patch.object(sys,'argv',['publish_update.py','--profile','win-x64','--promote-candidate','--apply']), \
             patch('publish_update.load_application',side_effect=[original,original,changed]), \
             patch('publish_update.PublisherSecrets',return_value=Store()), \
             patch('publish_update.release_notes_for_publish',return_value='Fixture release notes'), \
             patch('publish_update.GatewaySession'), \
             patch('release_git_backup.prepare',return_value={}), \
             patch('publish_update.promote_candidate',side_effect=promote), \
             patch('validate_frame.source_digest',return_value='a'*64):
            with self.assertRaisesRegex(RuntimeError,'configuration changed'):publish_update.main()

    def test_cross_platform_retail_identity_uses_signed_modes_not_host_stat(self):
        import hashlib
        from unittest.mock import patch
        from full_package_password import PasswordRecord
        from publish_update import retail_package
        from update_package_format import inventory,encode_manifest,release_identity
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)/'sample-linux-x64';(root/'runtime').mkdir(parents=True)
            for name in ('Sample','runtime/Sample','runtime/libsample.so'):(root/name).write_bytes(b'program')
            files=inventory(root,'Sample','linux-x64')
            for item in files:item['mode']=0o755
            raw=encode_manifest('Sample','linux-x64','1.2-release',files)
            (root/'runtime/update.manifest').write_bytes(raw)
            (root/'runtime/update.signature').write_bytes(sign_manifest(key,raw))
            record=PasswordRecord('Sample','1-test',hashlib.sha256(b'password').hexdigest(),'password')
            identity=release_identity('Sample','linux-x64','1.2-release',files)
            (Path(directory)/'verified.7z').write_bytes(b'archive fixture; extraction is mocked')
            with patch('full_package_archive.extract',return_value=(root,dict(version='1.2-release'))), \
                 patch('update_package_format.inventory',side_effect=AssertionError('Host modes cannot define signed target identity')):
                result=retail_package(Path(directory)/'verified.7z',key,'Sample','linux-x64','1.2-release',identity,record)
            self.assertEqual(result['target_version'],'1.2-release')

    def test_retail_preflight_verifies_both_layers_and_exact_native_target(self):
        import hashlib
        import os
        from full_package_password import PasswordRecord
        from full_package_archive import create
        from publish_update import retail_package
        profile='win-x64' if os.name=='nt' else 'linux-x64'
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            directory=Path(directory);root=directory/('sample-'+profile);(root/'runtime').mkdir(parents=True)
            executable='Sample'+('.exe' if os.name=='nt' else '')
            for name in (executable,'runtime/'+executable):
                path=root/name;path.write_bytes(b'program');path.chmod(0o755)
            native=directory/'native.zip';info=build(root,native,'Sample',profile,'1.2-release',key)
            with zipfile.ZipFile(native) as archive:
                for name in ('runtime/update.manifest','runtime/update.signature'):(root/name).write_bytes(archive.read(name))
            record=PasswordRecord('Sample','1-'+'a'*32,hashlib.sha256(b'password').hexdigest(),'password')
            output=directory/'retail.7z';create(root,output,'Sample',profile,'1.2-release',record.password,key.public_key())
            result=retail_package(output,key,'Sample',profile,'1.2-release',info['release_id'],record)
            self.assertEqual(result['password_revision'],record.revision);self.assertNotIn('password',result)
            with self.assertRaisesRegex(ValueError,'differs'):
                retail_package(output,key,'Sample',profile,'1.2-release','b'*64,record)

    def test_promotion_uses_existing_signed_bytes_and_public_readback_without_private_key(self):
        import io
        import json
        import hashlib
        from cryptography.hazmat.primitives import serialization
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        source='a'*64
        application=dict(product='Sample',version='1.1-beta-10',manifest_url='https://updates.invalid/manifest',
            public_key_der_base64=base64.b64encode(key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())
        digest=hashlib.sha256(b'full package').hexdigest()
        from update_storage import key as storage_key
        target='https://updates.invalid/files/'+storage_key('Sample','win-x64','1.1-beta-10','full',digest)
        b64=lambda value:base64.b64encode(value.encode()).decode()
        payload=(f"format=1\nproduct=Sample\nversion=1.1-beta-10\nrelease_id={'b'*64}\nsource_snapshot_sha256={source}\n"
            +f"full.win-x64.url={b64(target)}\nfull.win-x64.file_name={b64(target.rsplit('/',1)[1])}\n"
            +f"full.win-x64.size=12\nfull.win-x64.sha256={digest}\n"
            +f"full.win-x64.target_version={b64('1.1-beta-10')}\nfull.win-x64.password_revision={b64('native-zip-1')}\n").encode()
        raw=json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode(),signature=base64.b64encode(sign_manifest(key,payload)).decode())).encode()
        class Store:
            def get(self,purpose):return json.dumps(dict(code='012345')).encode() if purpose=='candidate-pending' else None
        class Session:
            def __init__(self):self.commits=[];self.reads=[];self.candidate=True
            def gateway(self,url,token,value,method='POST'):
                if method=='GET':return 200,dict(etag='current',state=dict(releaseId='b'*64,snapshot='original',codeHash=hashlib.sha256(b'012345').hexdigest()) if self.candidate else None)
                if '/admin/cleanup/' in url:
                    assert len(self.reads)==5
                    return 200,dict(verified=True)
                self.commits.append(value);return 200,dict(snapshot='original',etag='committed')
            def request(self,url,headers=None,method='GET',**kwargs):
                self.reads.append((url,headers));response=io.BytesIO(raw if method=='GET' else b'')
                response.status=200;response.headers={}
                if '/download/' in url:
                    assert method=='HEAD' and kwargs['follow_redirects'] is False
                    response.status=307;response.headers={'Location':target+'?full=win-x64','Cache-Control':'no-store'}
                elif method=='HEAD':
                    assert url==target+'?full=win-x64' and kwargs['follow_redirects'] is False
                    response.headers={'Content-Length':'12','X-Artifact-Sha256':digest,
                        'Content-Disposition':'attachment; filename="'+target.rsplit('/',1)[1]+'"'}
                return response
        session=Session()
        result=promote_candidate(session,'https://updates.invalid','test-token',application,'win-x64',Store(),source,lambda:source)
        self.assertTrue(result['verified']);self.assertEqual(len(session.commits),1)
        self.assertEqual(session.reads[0][1],{'X-Update-Code':'012345'})
        from unittest.mock import patch
        empty=type('EmptyStore',(),{'get':lambda self,purpose:None})()
        with patch('publish_update.recover_shared_code',return_value='012345') as recovered:
            self.assertTrue(promote_candidate(Session(),'https://updates.invalid','test-token',application,'win-x64',empty,source,lambda:source)['verified'])
            recovered.assert_called_once()
        with self.assertRaisesRegex(RuntimeError,'Source changed'):
            promote_candidate(Session(),'https://updates.invalid','test-token',application,'win-x64',Store(),source,lambda:'c'*64)
        session=Session();session.candidate=False
        self.assertTrue(promote_candidate(session,'https://updates.invalid','test-token',application,'win-x64',Store(),source,lambda:source)['verified'])
        self.assertEqual(session.commits,[])

    def test_verified_commit_backs_up_before_cleanup_or_private_post_commit_metadata(self):
        import io,json
        from types import SimpleNamespace
        from unittest.mock import patch
        import publish_update
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        for channel in ('public','candidate'):
            with self.subTest(channel=channel):
                events=[]
                class Session:
                    envelope=None
                    def gateway(self,url,token,value,method='POST'):
                        if '/admin/cleanup/' in url:events.append('cleanup');return 200,dict(verified=True)
                        self.envelope=value['envelope'];return 200,dict(etag='after',snapshot='signed-snapshot')
                    def request(self,url,**kwargs):
                        events.append('readback');return io.BytesIO(json.dumps(self.envelope).encode())
                class Store:
                    def put(self,*args):events.append('private-metadata');raise OSError('fixture metadata lock')
                def backup(result):
                    self.assertTrue(result['verified']);events.append('backup')
                    return dict(result,local_git_backup=dict(status='complete'))
                session=Session();publisher=SimpleNamespace(origin='https://updates.invalid',token='fixture')
                with patch('publish_update.verify_public_download',side_effect=lambda *a,**k:events.append('download')), \
                     patch('publish_update.candidate_batch',return_value=dict(code='012345')):
                    def commit():
                        return publish_update.commit_release(session,publisher,dict(product='Sample',manifest_url='https://updates.invalid/manifest'),
                            'win-x64',channel,dict(etag='before',state=None),dict(version='0.1',release_id='b'*64),key,
                            'a'*64,lambda:'a'*64,Store(),after_verified=backup)
                    if channel=='candidate':
                        with self.assertRaises(OSError):commit()
                        self.assertEqual(events,['readback','backup','private-metadata'])
                    else:
                        self.assertEqual(commit()['local_git_backup']['status'],'complete')
                        self.assertEqual(events,['readback','download','backup','cleanup'])

    def test_pending_local_backup_keeps_verified_result_but_fails_the_pipeline(self):
        import io,json
        from unittest.mock import patch
        import publish_update
        output=io.StringIO()
        with patch('sys.stdout',output),self.assertRaises(SystemExit) as raised:
            publish_update.report_publication(dict(verified=True,local_git_backup=dict(status='pending')))
        self.assertEqual(raised.exception.code,2);self.assertTrue(json.loads(output.getvalue())['verified'])

    def test_cleanup_failure_reports_committed_release_recovery_without_republishing(self):
        class Session:
            def gateway(self,url,token,value):raise RuntimeError('cleanup interrupted')
        self.assertTrue(cleanup_after_verified_publication(Session(),'https://updates.invalid','test-token','win-x64','etag'))

    def test_cleanup_transport_failure_does_not_reject_an_already_verified_commit(self):
        from http.client import RemoteDisconnected
        import json
        for error in (RemoteDisconnected('response lost'),OSError('network unavailable'),
                      json.JSONDecodeError('truncated response','',0)):
            calls=[]
            class Session:
                def gateway(self,url,token,value):
                    calls.append((url,value))
                    raise error
            with self.subTest(error=type(error).__name__):
                self.assertTrue(cleanup_after_verified_publication(Session(),'https://updates.invalid','test-token','win-x64','etag'))
                self.assertEqual(calls,[('https://updates.invalid/admin/cleanup/win-x64',{'expectedEtag':'etag'})])

    def test_source_and_version_changes_keep_the_shared_code_without_explicit_rotation(self):
        import json
        from dev.tests.test_candidate_access import Session
        class Store:
            def __init__(self):self.data={}
            def get(self,name):return self.data.get(name)
            def put(self,name,value):self.data[name]=value
        store=Store()
        session=Session();key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        batch=lambda version,source:candidate_batch(store,version,source,session=session,origin='https://updates.invalid',token='test',key=key,product='Sample')
        old=batch('1.0-beta-10','a'*64)
        store.put('candidate-code',json.dumps(old).encode())
        new=batch('1.0-beta-10','b'*64)
        self.assertEqual(old['code'],new['code'])
        self.assertEqual(batch('1.0-beta-10','b'*64),new)
        self.assertEqual(json.loads(store.get('candidate-code')),old)
        later=batch('1.0-beta-11','c'*64)
        self.assertEqual(later['code'],old['code'])
        self.assertEqual(batch('1.0-beta-11','d'*64)['code'],later['code'])

    def test_exact_package_requires_matching_full_target_and_signed_base(self):
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'product'
            (root / 'runtime').mkdir(parents=True)
            (root / 'Sample.exe').write_bytes(b'launcher')
            app = root / 'runtime/Sample.exe'
            app.write_bytes(b'old')
            baseline = Path(directory) / 'baseline.zip'
            build(root, baseline, 'Sample', 'win-x64', '1.0-beta-9', key)
            app.write_bytes(b'new')
            full, patch = Path(directory) / 'full.zip', Path(directory) / 'patch.zip'
            build(root, full, 'Sample', 'win-x64', '1.0-beta-10', key)
            build(root, patch, 'Sample', 'win-x64', '1.0-beta-10', key, [baseline])
            packages = publication_packages(full, [(baseline, patch)], key, 'Sample', 'win-x64')
            self.assertEqual(packages[1]['base_version'], '1.0-beta-9')
            self.assertEqual(packages[1]['prefix'], 'asset.win-x64.from.1.0-beta-9.')
            with self.assertRaisesRegex(ValueError, 'base'):
                publication_packages(full, [(full, patch)], key, 'Sample', 'win-x64')
            app.write_bytes(b'different target')
            other = Path(directory) / 'other.zip'
            build(root, other, 'Sample', 'win-x64', '1.0-beta-10', key, [baseline])
            with self.assertRaisesRegex(ValueError, 'target'):
                publication_packages(full, [(baseline, other)], key, 'Sample', 'win-x64')
            omitted = Path(directory) / 'omitted.zip'
            patch_fields,_=package_identity(patch,key,'Sample','win-x64')
            index=next(index for index in range(int(patch_fields['file_count']))
                       if base64.b64decode(patch_fields[f'file.{index}.path'])==b'runtime/Sample.exe')
            with zipfile.ZipFile(patch) as source, zipfile.ZipFile(omitted,'w') as target:
                payload=source.read('runtime/update.manifest').replace(f'file.{index}.apply=1\n'.encode(),f'file.{index}.apply=0\n'.encode())
                target.writestr('runtime/update.manifest',payload)
                target.writestr('runtime/update.signature',sign_manifest(key,payload))
            with self.assertRaisesRegex(ValueError, 'omitted'):
                publication_packages(full, [(baseline, omitted)], key, 'Sample', 'win-x64')

    def test_candidate_batch_reuses_both_platforms_and_does_not_replace_active_on_failure(self):
        import json
        from dev.tests.test_candidate_access import Session
        class Store:
            def __init__(self):self.data={}
            def get(self,name):return self.data.get(name)
            def put(self,name,value):self.data[name]=value
        store=Store();session=Session();key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        batch=lambda version:candidate_batch(store,version,session=session,origin='https://updates.invalid',token='test',key=key,product='Sample')
        first=batch('1.0-beta-1')
        self.assertRegex(first['code'],'^[0-9]{6}$')
        self.assertEqual(batch('1.0-beta-1'),first)
        self.assertNotIn('candidate-code',store.data)
        store.put('candidate-code',json.dumps(first).encode())
        second=batch('1.0-beta-2')
        self.assertEqual(json.loads(store.get('candidate-code')),first)
        self.assertEqual(batch('1.0-beta-2'),second)
        with self.assertRaisesRegex(RuntimeError,'newer'):batch('1.0-beta-1')

    def test_signed_identity_and_unsigned_member_rejection(self):
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'product'
            (root / 'runtime').mkdir(parents=True)
            (root / 'Sample.exe').write_bytes(b'launcher')
            (root / 'runtime/Sample.exe').write_bytes(b'app')
            package = Path(directory) / 'full.zip'
            expected = build(root, package, 'Sample', 'win-x64', '1.0-release', key)
            fields, identity = package_identity(package, key, 'Sample', 'win-x64')
            self.assertEqual(identity, expected['release_id'])
            self.assertEqual(fields['version'], '1.0-release')
            with self.assertRaises(ValueError):
                package_identity(package, key, 'Other', 'win-x64')
            with zipfile.ZipFile(package, 'a') as archive:
                archive.writestr('runtime/unsigned.dll', b'injected')
            with self.assertRaisesRegex(ValueError, 'unsigned files'):
                package_identity(package, key, 'Sample', 'win-x64')


if __name__ == '__main__':
    unittest.main()
