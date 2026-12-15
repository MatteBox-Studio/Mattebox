"""Migration plans require signed remote facts and never infer versions from local config."""
import base64
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives import serialization
from build_update_package import build
from update_package_format import sign_manifest
from migrate_update_storage import plan,apply


class Publisher:
    origin='https://updates.invalid';token='test-token'
    def __init__(self,files):self.files=files
    def snapshot(self,profile,digest,key=None):
        raw=self.files[key or f'snapshots/{profile}/{digest}.json']
        assert hashlib.sha256(raw).hexdigest()==digest
        return raw
    def read_zip_members(self,url,size,sha,members):
        raw=self.files[url.split('/files/',1)[1]]
        assert len(raw)==size and hashlib.sha256(raw).hexdigest()==sha
        with zipfile.ZipFile(io.BytesIO(raw)) as archive:return {name:archive.read(name) for name in members}
    def verify(self,url,size,sha):
        raw=self.files[url.split('/files/',1)[1]]
        assert len(raw)==size and hashlib.sha256(raw).hexdigest()==sha


class Session:
    def __init__(self,publisher,state):self.publisher=publisher;self.state=state;self.calls=[]
    def gateway(self,url,token,value,method='POST'):
        self.calls.append((url,value))
        if '/storage/list' in url:
            return 200,dict(objects=[dict(key=key,size=len(raw),etag='"stable"') for key,raw in self.publisher.files.items()],cursor=None)
        if '/admin/state/' in url:
            profile,channel=url.rsplit('/',2)[-2:]
            return 200,dict(state=self.state if (profile,channel)==('win-x64','public') else None,etag='generation')
        if url.endswith('/storage/move'):
            self.publisher.files[value['target']]=self.publisher.files[value['source']];return 200,{}
        raise AssertionError(url)


class StorageMigrationTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        root=Path(self.temp.name);(root/'runtime').mkdir()
        (root/'Sample.exe').write_bytes(b'launcher');(root/'runtime/Sample.exe').write_bytes(b'program')
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        output=root.parent/(root.name+'-target.zip');self.addCleanup(lambda:output.unlink(missing_ok=True))
        result=build(root,output,'Sample','win-x64','1.2-release',key)
        raw=output.read_bytes();digest=hashlib.sha256(raw).hexdigest();self.package='releases/win-x64/'+digest+'.zip'
        self.fields=dict(format='1',product='Sample',version='1.2-release',release_id=result['release_id'],
            **{'full.win-x64.url':base64.b64encode(('https://updates.invalid/files/'+self.package).encode()).decode(),
               'full.win-x64.size':str(len(raw)),'full.win-x64.sha256':digest})
        payload=''.join(name+'='+value+'\n' for name,value in self.fields.items()).encode()
        envelope=dict(schema=1,payload=base64.b64encode(payload).decode(),signature=base64.b64encode(sign_manifest(key,payload)).decode())
        snapshot=json.dumps(envelope,separators=(',',':')).encode();self.snapshot='snapshots/win-x64/'+hashlib.sha256(snapshot).hexdigest()+'.json'
        self.publisher=Publisher({self.package:raw,self.snapshot:snapshot})
        state=dict(snapshot=self.snapshot,version='1.2-release',releaseId=result['release_id'],codeHash='')
        self.session=Session(self.publisher,state)
        self.application=dict(product='Sample',version='99.0-release',public_key_der_base64=base64.b64encode(
            key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())

    def test_plan_uses_native_signed_versions_and_retains_channel_identity(self):
        prepared=plan(self.session,self.publisher,self.application)
        self.assertEqual(len(prepared['moves']),2)
        package=next(move for move in prepared['moves'] if move['source']==self.package)
        self.assertTrue(package['target'].startswith('win-x64/sample-v1.2-release-win-x64-'))
        self.assertNotIn('99.0',package['target'])
        self.assertEqual(prepared['slots']['win-x64']['public'],self.session.state)
        self.assertFalse(any('/storage/move' in url for url,_ in self.session.calls))

    def test_changed_channel_stops_before_retiring_any_old_object(self):
        prepared=plan(self.session,self.publisher,self.application)
        self.session.state=dict(self.session.state,releaseId='b'*64)
        with self.assertRaisesRegex(RuntimeError,'Channel changed'):
            apply(self.session,self.publisher,self.application,prepared)
        self.assertIn(self.package,self.publisher.files);self.assertIn(self.snapshot,self.publisher.files)
        self.assertFalse(any('/storage/retire' in url for url,_ in self.session.calls))

    def test_pointer_identity_mismatch_fails_without_mutation(self):
        self.session.state['releaseId']='0'*64
        with self.assertRaisesRegex(ValueError,'Channel identity'):
            plan(self.session,self.publisher,self.application)
        self.assertFalse(any('/storage/move' in url for url,_ in self.session.calls))


@unittest.skipUnless(os.environ.get('FRAME_UPDATE_STORAGE_LIVE')=='1','Explicit isolated product storage acceptance required')
class LiveStorageTests(unittest.TestCase):
    def test_unpublished_probe_pins_cleanup_and_reference_identity_on_both_platforms(self):
        from update_cloudflare import GatewaySession
        from publisher_secrets import PublisherSecrets
        from update_upload import ArtifactPublisher
        from migrate_update_storage import inventory
        root=Path(__file__).resolve().parents[2]
        application=json.loads((root/'dev/config/application.json').read_text(encoding='utf-8'))
        origin=application['manifest_url'].rsplit('/manifest',1)[0]
        token=PublisherSecrets(application['product']).get('gateway-token').decode('utf-8')
        session=GatewaySession();publisher=ArtifactPublisher(session,origin,token,application['product'])
        evidence=[]
        for profile in ('win-x64','linux-x64'):
            before={}
            for channel in ('public','candidate'):
                _,value=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
                before[channel]=value['state']
            with tempfile.TemporaryDirectory() as directory:
                probe=Path(directory)/'storage-probe.json'
                probe.write_bytes(json.dumps(dict(schema=1,purpose='unpublished-cleanup-probe',nonce=os.urandom(16).hex())).encode('ascii'))
                artifact=publisher.upload(probe,profile,version=application['version'],kind='baseline')
            object_key=artifact['url'].split('/files/',1)[1]
            with session.request(artifact['url'],allow=(403,)) as response:self.assertEqual(response.status,403)
            counts=[]
            for step in range(2):
                _,prior=session.gateway(origin+'/admin/state/'+profile+'/public',token,None,method='GET')
                _,cleaned=session.gateway(origin+'/admin/cleanup/'+profile,token,dict(expectedEtag=prior['etag']))
                self.assertTrue(cleaned['verified']);counts.append(cleaned['removed'])
                present=any(item['key']==object_key for item in inventory(session,origin,token))
                self.assertEqual(present,step==0,'Current-generation pin must survive once; stale unpublished probe must retire')
            for channel in ('public','candidate'):
                _,value=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
                self.assertEqual(value['state'],before[channel]);self.assertIsNone(value['cleanup'])
            evidence.append(dict(profile=profile,removed=counts,private_probe_retired=True,release_slots_unchanged=True))
            print(profile,'real R2 pin/deletion/readback passed; release slots unchanged',flush=True)
        report=root/'build/update-channel/storage-cleanup-acceptance.json'
        with report.open('w',encoding='utf-8') as stream:json.dump(dict(schema=1,evidence=evidence),stream,indent=2)


if __name__=='__main__':unittest.main()
