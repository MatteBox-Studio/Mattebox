import hashlib
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from update_upload import ArtifactPublisher, artifact_bytes


class Response(io.BytesIO):
    status = 200

    def __init__(self, data, size, etag='"stable"'):
        super().__init__(data)
        self.headers = {'Content-Length': str(size), 'ETag': etag}


class Session:
    def __init__(self, payload, completed=False, corrupt=False):
        self.payload = payload
        self.completed = completed
        self.corrupt = corrupt
        self.parts = {1: b'x' * (5 * 1024 * 1024)}
        self.sent = []
        self.get_count = 0
        self.head_count = 0
        self.etag = '"stable"'

    def gateway(self, url, token, value, method='POST', allow=()):
        if url.endswith('/admin/uploads'):
            return 200, dict(value, complete=self.completed, partBytes=5 * 1024 * 1024)
        if url.endswith('/complete'):
            self.completed = True
            return 200, {}
        index = int(url.rsplit('/', 1)[1])
        return (200, dict(partNumber=index, etag='receipt')) if index in self.parts else (404, {})

    def request(self, url, method='GET', data=None, headers=None):
        if method == 'PUT':
            import json
            index = int(url.rsplit('/', 1)[1])
            self.sent.append(index)
            self.parts[index] = data
            raw = json.dumps(dict(partNumber=index, etag='receipt')).encode()
            return Response(raw, len(raw))
        if method == 'HEAD':
            self.head_count += 1
            return Response(b'', len(self.payload), self.etag)
        self.read_headers = headers
        self.get_count += 1
        data = b'!' + self.payload[1:] if self.corrupt else self.payload
        if headers and 'Range' in headers:
            start,end=map(int,headers['Range'][6:].split('-'))
            response=Response(data[start:end+1],end-start+1,self.etag);response.status=206
            response.headers['Content-Range']=f'bytes {start}-{end}/{len(data)}'
            return response
        return Response(data, len(data), self.etag)


class UploadTests(unittest.TestCase):
    def test_lost_part_reset_timeout_and_incomplete_receipts_reuse_server_proof(self):
        from http.client import IncompleteRead
        payload=b'x'*(5*1024*1024)+b'final-part'
        for failure in (ConnectionResetError('reset'),TimeoutError('timeout'),IncompleteRead(b'')):
            with self.subTest(failure=type(failure).__name__):
                class Lost(Session):
                    def request(self,url,method='GET',data=None,headers=None):
                        response=super().request(url,method,data,headers)
                        if method=='PUT':raise failure
                        return response
                with tempfile.TemporaryDirectory() as directory:
                    path=Path(directory)/'payload.zip';path.write_bytes(payload);session=Lost(payload)
                    ArtifactPublisher(session,'https://updates.example','private').upload(path,'linux-x64')
                    self.assertEqual(session.sent,[2])
    def test_large_object_uses_bounded_ordered_ranges_and_retries_only_short_range(self):
        import threading
        block=256*1024;payload=b'a'*block+b'b'*block+b'c'*100
        class ShortRange(Session):
            lock=threading.Lock()
            def __init__(self,data):super().__init__(data);self.requests={}
            def request(self,url,method='GET',data=None,headers=None):
                response=super().request(url,method,data,headers)
                if method=='GET':
                    start,end=map(int,headers['Range'][6:].split('-'))
                    self.assert_bounds=(end-start+1)<=block
                    with self.lock:self.requests[start]=self.requests.get(start,0)+1;attempt=self.requests[start]
                    if start==block and attempt==1:
                        response=Response(self.payload[start:end],end-start+1,self.etag);response.status=206
                        response.headers['Content-Range']=f'bytes {start}-{end}/{len(self.payload)}'
                return response
        session=ShortRange(payload);digest=hashlib.sha256(payload).hexdigest()
        publisher=ArtifactPublisher(session,'https://updates.example','private')
        publisher.verify('https://updates.example/files/releases/win-x64/'+digest+'.zip',len(payload),digest)
        self.assertTrue(session.assert_bounds);self.assertEqual(session.requests,{0:1,block:2,2*block:1})

    def test_range_identity_failures_and_middle_corruption_never_certify_an_object(self):
        block=256*1024;payload=b'a'*block+b'b'*block+b'c'*100;digest=hashlib.sha256(payload).hexdigest()
        for mutation in ('etag','encoding','position','size','content','short'):
            with self.subTest(mutation=mutation):
                class Changed(Session):
                    def request(self,url,method='GET',data=None,headers=None):
                        response=super().request(url,method,data,headers)
                        start=int(headers['Range'][6:].split('-')[0]) if method=='GET' else -1
                        if method=='GET' and (start==block or mutation=='short' and block<=start<2*block):
                            if mutation=='etag':response.headers['ETag']='"new"'
                            elif mutation=='encoding':response.headers['Content-Encoding']='gzip'
                            elif mutation=='position':response.headers['Content-Range']='bytes 0-1/2'
                            elif mutation=='size':response.headers['Content-Length']='1'
                            else:
                                data=bytearray(response.getvalue())
                                if mutation=='content':data[10]^=1
                                else:del data[-1:]
                                altered=Response(bytes(data),len(data),self.etag);altered.status=206;altered.headers=response.headers
                                response=altered
                        return response
                publisher=ArtifactPublisher(Changed(payload),'https://updates.example','private')
                with self.assertRaisesRegex(RuntimeError,'range|digest mismatch'):
                    publisher.verify('https://updates.example/files/releases/win-x64/'+digest+'.zip',len(payload),digest)
                self.assertEqual(publisher._verified,{})

    def test_persistently_truncated_large_range_is_recovered_with_pinned_subranges(self):
        block=256*1024
        payload=bytes(range(251))*2100
        class TruncatesLargeRanges(Session):
            def request(self,url,method='GET',data=None,headers=None):
                response=super().request(url,method,data,headers)
                if method=='GET' and int(response.headers['Content-Length'])>32*1024:
                    short=Response(response.getvalue()[:32*1024],32*1024,self.etag)
                    short.status=response.status
                    short.headers=response.headers
                    return short
                return response
        session=TruncatesLargeRanges(payload)
        self.assertEqual(b''.join(artifact_bytes(session,'https://updates.example/artifact',len(payload),
                                                 session.etag,{})),payload)

    def test_large_verification_never_has_more_than_eight_live_responses(self):
        import threading
        block=256*1024;payload=b'a'*(19*block)+b'end'
        class Concurrent(Session):
            def __init__(self):
                super().__init__(payload);self.lock=threading.Lock();self.barrier=threading.Barrier(8);self.active=0;self.peak=0
            def request(self,url,method='GET',data=None,headers=None):
                response=super().request(url,method,data,headers)
                if method!='GET':return response
                session=self;start=int(headers['Range'][6:].split('-')[0])
                class Tracked(Response):
                    def read(self,count=-1):
                        if start<8*block:session.barrier.wait(timeout=5)
                        return super().read(count)
                    def __exit__(self,*args):
                        with session.lock:session.active-=1
                        return super().__exit__(*args)
                tracked=Tracked(response.getvalue(),len(response.getvalue()),session.etag);tracked.status=206;tracked.headers=response.headers
                with session.lock:session.active+=1;session.peak=max(session.peak,session.active)
                return tracked
        session=Concurrent();digest=hashlib.sha256(payload).hexdigest()
        ArtifactPublisher(session,'https://updates.example','private').verify('https://updates.example/files/releases/win-x64/'+digest+'.zip',len(payload),digest)
        self.assertEqual(session.peak,8);self.assertEqual(session.active,0);self.assertEqual(session.get_count,20)
    def test_lost_part_response_recovers_receipt_without_reuploading_accepted_bytes(self):
        from http.client import RemoteDisconnected
        payload=b'x'*(5*1024*1024)+b'final-part'
        class LostResponse(Session):
            def request(self,url,method='GET',data=None,headers=None):
                response=super().request(url,method,data,headers)
                if method=='PUT' and len(self.sent)==1:raise RemoteDisconnected('response lost after acceptance')
                return response
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'payload.zip';path.write_bytes(payload)
            session=LostResponse(payload)
            result=ArtifactPublisher(session,'https://updates.example','private').upload(path,'linux-x64')
            self.assertEqual(session.sent,[2]);self.assertEqual(result['size'],len(payload))

    def test_part_retry_is_bounded_and_reuses_the_identical_buffer(self):
        from http.client import RemoteDisconnected
        payload=b'x'*(5*1024*1024)+b'final-part'
        for failures in (1,10):
            class Interrupted(Session):
                attempts=[]
                def request(self,url,method='GET',data=None,headers=None):
                    if method=='PUT':
                        self.attempts.append(data)
                        if len(self.attempts)<=failures:raise RemoteDisconnected('not accepted')
                    return super().request(url,method,data,headers)
            with tempfile.TemporaryDirectory() as directory:
                path=Path(directory)/'payload.zip';path.write_bytes(payload)
                session=Interrupted(payload)
                publisher=ArtifactPublisher(session,'https://updates.example','private')
                if failures==1:publisher.upload(path,'linux-x64')
                else:
                    with self.assertRaises(RemoteDisconnected):publisher.upload(path,'linux-x64')
                self.assertEqual(len(session.attempts),2 if failures==1 else 3)
                self.assertTrue(all(part==b'final-part' for part in session.attempts))

    def test_head_metadata_hash_never_overrides_the_signed_resource_digest(self):
        class Changed(Session):
            def request(self,*args,**kwargs):
                response=super().request(*args,**kwargs)
                response.headers['X-Artifact-Sha256']='0'*64
                return response
        session=Changed(b'original',completed=True);digest=hashlib.sha256(b'original').hexdigest()
        publisher=ArtifactPublisher(session,'https://updates.example','private')
        with self.assertRaisesRegex(RuntimeError,'metadata hash mismatch'):
            publisher.verify('https://updates.example/files/releases/win-x64/'+digest+'.zip',8,digest)
        self.assertEqual(session.get_count,0)

    def test_committed_signed_resources_reuse_head_proof_across_publisher_instances(self):
        import base64
        import json
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        from update_package_format import sign_manifest
        import update_storage
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        application=dict(product='Sample',public_key_der_base64=base64.b64encode(key.public_key().public_bytes(
            serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())
        digest=hashlib.sha256(b'original').hexdigest()
        artifact=update_storage.key('Sample','win-x64','1.2-release','full',digest)
        url='https://updates.example/files/'+artifact
        payload=(f"format=1\nproduct=Sample\nversion=1.2-release\nrelease_id={'b'*64}\nsource_snapshot_sha256={'c'*64}\n"
            +f"full.win-x64.url={base64.b64encode(url.encode()).decode()}\nfull.win-x64.size=8\nfull.win-x64.sha256={digest}\n").encode()
        raw=json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode(),
            signature=base64.b64encode(sign_manifest(key,payload)).decode())).encode()
        pointer=dict(version='1.2-release',releaseId='b'*64,snapshot='snapshots/win-x64/'+hashlib.sha256(raw).hexdigest()+'.json',
            objectEtags={artifact:'"stable"'})
        for legacy in (False,True):
            session=Session(b'original',completed=True)
            publisher=ArtifactPublisher(session,'https://updates.example','private','Sample')
            publisher.snapshot=lambda *args:raw
            saved={name:value for name,value in pointer.items() if not legacy or name!='objectEtags'}
            publisher.adopt_published(saved,application,'win-x64')
            publisher.verify(url,8,digest)
            self.assertEqual(session.get_count,0);self.assertEqual(session.head_count,1)
            if not legacy:
                session.etag='"replaced"'
                with self.assertRaisesRegex(RuntimeError,'Published resource object changed'):publisher.verify(url,8,digest)
                self.assertEqual(session.get_count,0)
        publisher=ArtifactPublisher(Session(b'original'),'https://updates.example','private','Sample')
        publisher.snapshot=lambda *args:raw
        with self.assertRaisesRegex(ValueError,'channel pointer'):
            publisher.adopt_published(dict(pointer,releaseId='d'*64),application,'win-x64')
        self.assertEqual(publisher._published,{})

    def test_in_place_change_during_upload_cannot_be_reported_as_verified(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'update.zip';path.write_bytes(b'original')
            class Changed(Session):
                def gateway(self,url,*args,**kwargs):
                    if url.endswith('/admin/uploads'):path.write_bytes(b'replaced')
                    return super().gateway(url,*args,**kwargs)
            with self.assertRaisesRegex(RuntimeError,'changed after preflight'):
                ArtifactPublisher(Changed(b'original',completed=True),'https://updates.example','private').upload(path,'win-x64')

    def test_preflight_identity_change_is_rejected_before_any_upload_admission(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'update.zip';path.write_bytes(b'original')
            expected=dict(size=8,sha256=hashlib.sha256(b'original').hexdigest())
            path.write_bytes(b'replaced')
            class NoNetwork:
                def gateway(self,*args,**kwargs):raise AssertionError('Changed input must not reach the gateway')
            with self.assertRaisesRegex(RuntimeError,'preflight'):
                ArtifactPublisher(NoNetwork(),'https://updates.example','private').upload(
                    path,'win-x64',expected_identity=expected)

    def test_retail_upload_keeps_the_actual_7z_container_in_the_canonical_key(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'retail.7z';path.write_bytes(b'original')
            publisher=ArtifactPublisher(Session(b'original',completed=True),'https://updates.example','private','Sample')
            result=publisher.upload(path,'linux-x64',version='1.2-release',kind='full')
            self.assertRegex(result['url'],r'/files/linux-x64/Sample-v1\.2-release-linux-x64-[a-f0-9]{12}\.7z$')

    def test_canonical_names_and_complete_descriptor_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'update.zip';path.write_bytes(b'original')
            for kind in ('full','exact','cumulative','baseline'):
                session=Session(b'original',completed=True)
                publisher=ArtifactPublisher(session,'https://updates.example','private','Sample')
                result=publisher.upload(path,'win-x64',version='1.2-release',kind=kind)
                self.assertTrue(result['url'].startswith('https://updates.example/files/win-x64/'))
                self.assertNotIn('/packages/',result['url'])
            class Changed(Session):
                def gateway(self,*args,**kwargs):
                    status,value=super().gateway(*args,**kwargs)
                    value['sha256']='0'*64
                    return status,value
            with self.assertRaisesRegex(RuntimeError,'descriptor changed identity'):
                ArtifactPublisher(Changed(b'original',completed=True),'https://updates.example','private','Sample').upload(
                    path,'win-x64',version='1.2-release',kind='full')

    def test_foreign_or_mutable_verification_never_sends_publisher_credentials(self):
        publisher=ArtifactPublisher(None,'https://updates.example','private')
        digest='a'*64
        for url in ('https://other.example/files/releases/win-x64/'+digest+'.zip',
                    'https://updates.example/other.zip',
                    'https://updates.example/files/releases/win-x64/'+digest+'.zip?redirect=1'):
            with self.assertRaises(ValueError):
                publisher.verify(url,1,digest)
    def test_verified_immutable_resource_is_reused_only_within_one_publisher_transaction(self):
        session = Session(b'original', completed=True)
        publisher = ArtifactPublisher(session, 'https://updates.example', 'private')
        digest = hashlib.sha256(session.payload).hexdigest()
        url = 'https://updates.example/files/releases/win-x64/' + digest + '.zip'
        publisher.verify(url, len(session.payload), digest)
        publisher.verify(url, len(session.payload), digest)
        self.assertEqual(session.head_count, 2)
        self.assertEqual(session.get_count, 1)
        session.etag = '"changed"'
        session.corrupt = True
        with self.assertRaisesRegex(RuntimeError, 'digest mismatch'):
            publisher.verify(url, len(session.payload), digest)
        self.assertEqual(session.get_count, 2)
        with self.assertRaisesRegex(RuntimeError, 'digest mismatch'):
            ArtifactPublisher(session, 'https://updates.example', 'private').verify(url, len(session.payload), digest)
        self.assertEqual(session.get_count, 3)

    def test_resume_skips_receipted_parts_and_verifies_remote(self):
        payload = b'x' * (5 * 1024 * 1024) + b'tail'
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'update.zip'
            path.write_bytes(payload)
            session = Session(payload)
            result = ArtifactPublisher(session, 'https://updates.example', 'private').upload(path, 'win-x64')
        self.assertEqual(session.sent, [2])
        self.assertEqual(result['sha256'], hashlib.sha256(payload).hexdigest())
        self.assertEqual(session.read_headers['If-Match'], '"stable"')

    def test_completed_object_still_requires_full_hash_verification(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'update.zip'
            path.write_bytes(b'original')
            session = Session(b'original', completed=True, corrupt=True)
            with self.assertRaisesRegex(RuntimeError, 'digest mismatch'):
                ArtifactPublisher(session, 'https://updates.example', 'private').upload(path, 'linux-x64')
        self.assertFalse(session.sent)

    def test_invalid_profile_never_contacts_server(self):
        with self.assertRaises(ValueError):
            ArtifactPublisher(None, 'https://updates.example', 'private').upload('missing.zip', '../other')

    def test_bounded_raw_metadata_requires_pinned_hash_without_full_artifact_proof(self):
        session=Session(b'{"signed":"state"}',completed=True)
        publisher=ArtifactPublisher(session,'https://updates.example','private','Sample')
        import update_storage
        digest=hashlib.sha256(session.payload).hexdigest()
        url=publisher.origin+'/files/'+update_storage.key('Sample','linux-x64','1.2-release','baseline',digest)
        self.assertEqual(publisher.read_metadata(url,len(session.payload),digest,1024),session.payload)
        self.assertEqual(publisher._verified,{})
        self.assertEqual(publisher.metadata_bytes_read,len(session.payload))
        session.corrupt=True
        with self.assertRaisesRegex(ValueError,'identity mismatch'):
            publisher.read_metadata(url,len(session.payload),digest,1024)
        with self.assertRaisesRegex(ValueError,'exceeds bound'):
            publisher.read_metadata(url,len(session.payload),digest,1)


@unittest.skipUnless(os.environ.get('FRAME_PUBLISHED_RESOURCE_LIVE')=='1','Explicit managed-proxy live acceptance required')
class LivePublishedResourceTests(unittest.TestCase):
    def test_existing_signed_releases_are_reused_without_downloading_archives(self):
        import json
        from generate_application_info import load_application
        from publisher_secrets import PublisherSecrets
        from update_cloudflare import GatewaySession
        root=Path(__file__).resolve().parents[2];application=load_application(root/'dev/config/application.json')
        origin=application['manifest_url'].rsplit('/manifest',1)[0]
        token=PublisherSecrets(application['product']).get('gateway-token').decode()
        transport=GatewaySession();heads=[]
        class HeadOnly:
            def request(self,url,method='GET',*args,**kwargs):
                if url.startswith(origin+'/files/'):
                    if method!='HEAD':raise AssertionError('Published archives must not be downloaded again')
                    heads.append(url)
                return transport.request(url,method,*args,**kwargs)
        read=lambda:{profile:{channel:transport.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')[1]
            for channel in ('public','candidate')} for profile in ('win-x64','linux-x64')}
        before=read();profiles=[]
        for profile,channels in before.items():
            resources=set();has_etags=False
            for _ in range(2):
                publisher=ArtifactPublisher(HeadOnly(),origin,token,application['product'])
                for value in channels.values():
                    publisher.adopt_published(value['state'],application,profile)
                    has_etags|=bool(value['state'] and value['state'].get('objectEtags'))
                self.assertTrue(publisher._published)
                for url,(size,digest,_) in publisher._published.items():
                    publisher.verify(url,size,digest);resources.add(url)
            profiles.append(dict(profile=profile,resources=len(resources),fresh_publishers=2,registered_etags=has_etags))
        self.assertEqual(read(),before)
        report=root/'build/update-channel/published-resource-live-acceptance.json'
        report.parent.mkdir(parents=True,exist_ok=True)
        report.write_text(json.dumps(dict(schema=1,profiles=profiles,head_requests=len(heads),
            full_archive_gets=0,release_slots_unchanged=True),indent=2),encoding='utf-8')
        print('Both platform signed releases reused with HEAD only; all slots unchanged',flush=True)


if __name__ == '__main__':
    unittest.main()
