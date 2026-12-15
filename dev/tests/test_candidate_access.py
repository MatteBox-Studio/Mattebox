"""upstream shared-code parity across publishers, rebuilds, conflicts and recovery."""
import copy
import base64
import hashlib
import io
import os
import json
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from cryptography.hazmat.primitives.asymmetric import rsa
from candidate_access import CandidateCodeCodec,candidate_batch,recover_shared_code,sync_candidate_code,rotate_candidate_code,read_access


class Store:
    def __init__(self):self.data={}
    def get(self,name):return self.data.get(name)
    def put(self,name,value):self.data[name]=value


class Session:
    def __init__(self):self.access=None;self.etag=None;self.writes=0;self.winner=None;self.lost_response=False
    def gateway(self,url,token,value,method='POST'):
        assert url=='https://updates.invalid/admin/candidate-access'
        if method=='GET':return 200,dict(access=copy.deepcopy(self.access),etag=self.etag)
        if self.winner:
            self.access,self.etag=self.winner,'winner';self.winner=None;raise RuntimeError('conflict')
        if value['expectedEtag']!=self.etag:raise RuntimeError('conflict')
        self.access=copy.deepcopy(value['access']);self.etag='revision-'+str(self.writes);self.writes+=1
        if self.lost_response:raise RuntimeError('response lost')
        return 200,dict(access=copy.deepcopy(self.access),etag=self.etag)


class CandidateAccessTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):cls.key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    def batch(self,session,store,version='1.0-beta-1',source='a'*64,previous=None):
        return candidate_batch(store,version,source,session=session,origin='https://updates.invalid',
            token='test-only',key=self.key,product='Sample',previous=previous)

    def test_two_machines_and_rebuilds_share_one_remote_encrypted_code(self):
        session=Session();first_store=Store();first=self.batch(session,first_store)
        other=Store();self.assertEqual(self.batch(session,other,source='b'*64),first)
        self.assertEqual(session.writes,1)
        self.assertNotIn('code',session.access)
        self.assertEqual(len(base64.b64decode(session.access['sealed_code'])),self.key.key_size//8)
        self.assertEqual(json.loads(other.get('candidate-pending')),first)
        self.assertNotIn('candidate-code',other.data)

    def test_new_version_preserves_code_but_failed_publication_keeps_local_active_record(self):
        session=Session();store=Store();first=self.batch(session,store)
        store.put('candidate-code',json.dumps(first).encode())
        later=self.batch(session,store,'1.0-beta-2');self.assertEqual(later['code'],first['code'])
        self.assertEqual(session.access['version'],'1.0-beta-2')
        self.assertEqual(json.loads(store.get('candidate-code')),first)
        with self.assertRaisesRegex(RuntimeError,'newer'):self.batch(session,store)

    def test_new_publisher_preserves_code_across_multiple_versions(self):
        session=Session();first=self.batch(session,Store())
        for version in ('1.0-beta-2','1.0-beta-3','1.0'):
            current=self.batch(session,Store(),version)
            self.assertEqual(current['code'],first['code'])
            self.assertEqual(self.batch(session,Store(),version),current)
        self.assertEqual(session.writes,4)

    def test_initial_shared_record_preserves_existing_candidate_code(self):
        import hashlib
        session=Session();store=Store();saved=dict(version='1.0-beta-1',code='012345')
        store.put('candidate-code',json.dumps(saved).encode())
        result=self.batch(session,store,previous=dict(version=saved['version'],codeHash=hashlib.sha256(b'012345').hexdigest()))
        self.assertEqual(result['code'],'012345')

    def test_conflicting_publisher_reuses_winner_and_lost_response_is_recoverable(self):
        winner_session=Session();winner=self.batch(winner_session,Store())
        session=Session();session.winner=winner_session.access
        self.assertEqual(self.batch(session,Store()),winner)
        lost=Session();lost.lost_response=True;first=self.batch(lost,Store())
        self.assertEqual(first,self.batch(lost,Store()));self.assertEqual(lost.writes,1)

    def test_foreign_product_key_and_ciphertext_tampering_fail_closed(self):
        session=Session();self.batch(session,Store());codec=CandidateCodeCodec(self.key,'Sample')
        for product,key in [('Other',self.key),('Sample',rsa.generate_private_key(public_exponent=65537,key_size=2048))]:
            with self.assertRaises(RuntimeError):CandidateCodeCodec(key,product).open(session.access)
        damaged=copy.deepcopy(session.access);damaged['code_sha256']='0'*64
        with self.assertRaises(RuntimeError):codec.open(damaged)
        damaged=copy.deepcopy(session.access);damaged['sealed_code']='not base64'
        with self.assertRaises(RuntimeError):codec.open(damaged)

    def test_new_machine_recovers_and_synchronizes_without_replacing_signed_release(self):
        from cryptography.hazmat.primitives import serialization
        from update_package_format import sign_manifest
        shared=Session();original=self.batch(shared,Store());key=self.key
        version='1.0-beta-1';release_id='b'*64;old_code='000000' if original['code']!='000000' else '000001'
        payload=f'format=1\nproduct=Sample\nversion={version}\nrelease_id={release_id}\n'.encode()
        raw=json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode(),signature=base64.b64encode(sign_manifest(key,payload)).decode())).encode()
        application=dict(product='Sample',version=version,manifest_url='https://updates.invalid/manifest',
            public_key_der_base64=base64.b64encode(key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())
        class CandidateSession(Session):
            def __init__(self):
                super().__init__();self.access=shared.access;self.etag=shared.etag;self.state_etag='before';self.syncs=0
                self.state=dict(version=version,releaseId=release_id,snapshot='same-signed-snapshot',codeHash=hashlib.sha256(old_code.encode()).hexdigest())
            def gateway(self,url,token,value,method='POST'):
                if '/admin/state/' in url:return 200,dict(state=copy.deepcopy(self.state),etag=self.state_etag)
                if '/admin/candidate-code/sync/' in url:
                    assert value==dict(expectedEtag=self.state_etag,accessEtag=self.etag,releaseId=release_id)
                    self.state={**self.state,'codeHash':self.access['code_sha256']};self.state_etag='after';self.syncs+=1
                    return 200,dict(etag=self.state_etag,snapshot=self.state['snapshot'])
                return super().gateway(url,token,value,method)
            def request(self,url,headers=None):
                assert headers=={'X-Update-Code':original['code']}
                return io.BytesIO(raw)
        session=CandidateSession();store=Store()
        store.put('signing-key',key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
        result=sync_candidate_code(session,'https://updates.invalid','test-only',application,'linux-x64',store)
        self.assertTrue(result['verified']);self.assertEqual(session.syncs,1)
        self.assertEqual(json.loads(store.get('candidate-code')),original)
        self.assertEqual(session.state['snapshot'],'same-signed-snapshot')
        fresh=Store();fresh.put('signing-key',store.get('signing-key'))
        self.assertEqual(recover_shared_code(session,'https://updates.invalid','test-only',application,fresh,session.state),original['code'])
        self.assertNotIn('candidate-code',fresh.data)
        with self.assertRaisesRegex(RuntimeError,'synchronize'):
            recover_shared_code(session,'https://updates.invalid','test-only',application,fresh,{**session.state,'codeHash':'0'*64})

    def test_rotation_keeps_active_on_failure_and_verifies_both_platforms_after_lost_response(self):
        from cryptography.hazmat.primitives import serialization
        from update_package_format import sign_manifest
        from urllib.parse import parse_qs,urlsplit
        shared=Session();first=self.batch(shared,Store());key=self.key
        code='654321' if first['code']!='654321' else '123456'
        application=dict(product='Sample',version='1.0-beta-1',manifest_url='https://updates.invalid/manifest',
            public_key_der_base64=base64.b64encode(key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())
        class RotationSession(Session):
            def __init__(self,mode):
                super().__init__();self.mode=mode;self.access=copy.deepcopy(shared.access);self.etag=shared.etag
                self.states={p:dict(version=first['version'],codeHash=hashlib.sha256(first['code'].encode()).hexdigest(),
                    releaseId=hashlib.sha256(p.encode()).hexdigest(),snapshot=p+'-unchanged') for p in ('win-x64','linux-x64')}
            def gateway(self,url,token,value,method='POST'):
                if '/admin/state/' in url:return 200,dict(state=copy.deepcopy(self.states[url.split('/')[-2]]),etag='state')
                if url.endswith('/rotate'):
                    assert value['expectedAccessEtag']==self.etag and value['expectedStates']=={'win-x64':'state','linux-x64':'state'}
                    if self.mode=='failed':raise RuntimeError('rotation failed')
                    self.access=value['access'];self.etag='rotated'
                    self.states={p:{**v,'codeHash':value['access']['code_sha256']} for p,v in self.states.items()}
                    if self.mode=='lost':raise RuntimeError('response lost')
                    return 200,dict(verified=True)
                if url.endswith('/recover'):return 200,dict(recovered=True)
                return super().gateway(url,token,value,method)
            def request(self,url,headers=None):
                assert headers=={'X-Update-Code':code}
                state=self.states[parse_qs(urlsplit(url).query)['profile'][0]]
                payload=f"format=1\nproduct=Sample\nversion={first['version']}\nrelease_id={state['releaseId']}\n".encode()
                return io.BytesIO(json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode(),
                    signature=base64.b64encode(sign_manifest(key,payload)).decode())).encode())
        for mode in ('normal','lost','failed'):
            session=RotationSession(mode);store=Store();store.put('candidate-code',json.dumps(first).encode())
            store.put('signing-key',key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
            if mode=='failed':
                with self.assertRaisesRegex(RuntimeError,'failed'):rotate_candidate_code(session,'https://updates.invalid','test',application,'win-x64',store,code=code)
                self.assertEqual(json.loads(store.get('candidate-code')),first)
            else:
                result=rotate_candidate_code(session,'https://updates.invalid','test',application,'win-x64',store,code=code)
                self.assertEqual(result['profiles'],['win-x64','linux-x64']);self.assertTrue(result['verified'])
                self.assertEqual(json.loads(store.get('candidate-code'))['code'],code)


@unittest.skipUnless(os.environ.get('FRAME_CANDIDATE_ACCESS_LIVE')=='1','Explicit managed-proxy live acceptance required')
class LiveCandidateAccessTests(unittest.TestCase):
    def test_existing_template_candidate_is_recoverable_on_a_second_publisher_without_repacking(self):
        from generate_application_info import load_application
        from publisher_secrets import PublisherSecrets
        from update_cloudflare import GatewaySession
        root=Path(__file__).resolve().parents[2];application=load_application(root/'dev/config/application.json')
        store=PublisherSecrets(application['product']);token=store.get('gateway-token').decode();session=GatewaySession()
        origin=application['manifest_url'].rsplit('/manifest',1)[0]
        read=lambda:{profile:{channel:session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')[1]
            for channel in ('public','candidate')} for profile in ('win-x64','linux-x64')}
        before=read();evidence=[]
        for profile,states in before.items():
            if not states['candidate']['state']:continue
            first=sync_candidate_code(session,origin,token,application,profile,store)
            second=Store();second.put('signing-key',store.get('signing-key'))
            result=sync_candidate_code(session,origin,token,application,profile,second)
            self.assertEqual(first,result);self.assertIn('candidate-code',second.data)
            fresh=Store();fresh.put('signing-key',store.get('signing-key'))
            recovered=recover_shared_code(session,origin,token,application,fresh,states['candidate']['state'])
            self.assertEqual(recovered,json.loads(second.get('candidate-code'))['code'])
            evidence.append(dict(profile=profile,version=result['version'],release_id=result['release_id'],
                second_publisher_verified=True,rebuild=False,reupload=False))
        self.assertTrue(evidence,'At least one existing candidate is required for live acceptance')
        self.assertEqual(read(),before)
        report=root/'build/update-channel/candidate-access-acceptance.json'
        report.parent.mkdir(parents=True,exist_ok=True)
        report.write_text(json.dumps(dict(schema=1,evidence=evidence,release_slots_unchanged=True),indent=2),encoding='utf-8')
        print('Shared candidate authorization recovered; release slots unchanged',flush=True)

    @unittest.skipUnless(os.environ.get('FRAME_CANDIDATE_ROTATION_LIVE')=='1','Explicit rotation/restoration acceptance required')
    def test_rotation_and_restoration_preserve_every_public_and_candidate_release_identity(self):
        from generate_application_info import load_application
        from publisher_secrets import PublisherSecrets
        from update_cloudflare import GatewaySession
        from candidate_access import configured_codec
        root=Path(__file__).resolve().parents[2];application=load_application(root/'dev/config/application.json')
        store=PublisherSecrets(application['product']);token=store.get('gateway-token').decode();session=GatewaySession()
        origin=application['manifest_url'].rsplit('/manifest',1)[0]
        read=lambda:{p:{c:session.gateway(origin+'/admin/state/'+p+'/'+c,token,None,method='GET')[1]['state']
            for c in ('public','candidate')} for p in ('win-x64','linux-x64')}
        before=read();profile=next(p for p,v in before.items() if v['candidate'])
        sync_candidate_code(session,origin,token,application,profile,store)
        codec=configured_codec(application,store);old=codec.open(read_access(session,origin,token)['access'])
        result=None
        try:
            result=rotate_candidate_code(session,origin,token,application,profile,store)
            self.assertTrue(result['verified'])
            with session.request(application['manifest_url']+'?profile='+profile+'&channel=candidate',
                headers={'X-Update-Code':old},allow=(403,)) as response:self.assertEqual(response.status,403)
        finally:
            if codec.open(read_access(session,origin,token)['access'])!=old:
                rotate_candidate_code(session,origin,token,application,profile,store,code=old)
        self.assertEqual(read(),before)
        report=root/'build/update-channel/candidate-rotation-acceptance.json'
        report.write_text(json.dumps(dict(schema=1,profiles=result['profiles'],rotation_verified=True,
            original_code_restored=True,release_identities_unchanged=True),indent=2),encoding='utf-8')
        print('Candidate code rotation verified and original code restored; releases unchanged',flush=True)


if __name__=='__main__':unittest.main()
