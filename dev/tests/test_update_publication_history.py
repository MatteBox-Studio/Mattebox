"""Publication CAS carries cumulative history without a second mutable pointer."""
import base64
import copy
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from urllib.parse import urlsplit,parse_qs
import zipfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from build_update_package import build
from publish_update import publication_packages,publish_artifacts
import update_publication_history as history
from update_package_format import sign_manifest,verify_inventory
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
import update_storage
from dev.tests.test_candidate_access import Session as SharedAccessSession


class Publisher:
    origin='https://updates.invalid';token='test-only-token'
    def __init__(self):self.files={};self.snapshots={};self.metadata_reads=[];self.uploads=[]
    def upload(self,path,profile,*,version,kind,expected_identity=None):
        raw=Path(path).read_bytes();digest=hashlib.sha256(raw).hexdigest()
        if expected_identity is not None and expected_identity!=dict(size=len(raw),sha256=digest):
            raise RuntimeError('Local artifact differs from signed preflight')
        url=self.origin+'/files/'+update_storage.key('Sample',profile,version,kind,digest,Path(path).suffix[1:])
        self.files[url]=raw;self.uploads.append(url)
        return dict(url=url,size=len(raw),sha256=digest)
    def snapshot(self,profile,digest,key=None):
        if key is not None:
            identity=update_storage.parse_key(key,'Sample')
            assert identity['profile']==profile and identity['kind']=='manifest'
            assert digest.startswith(identity['digest'])
        return self.snapshots[digest]
    def check_stored(self,url,size,sha):
        assert len(self.files[url])==size
        assert hashlib.sha256(self.files[url]).hexdigest()==sha
        return 'immutable'
    def read_zip_members(self,url,size,sha,members):
        self.check_stored(url,size,sha);self.metadata_reads.append((url,set(members)))
        with zipfile.ZipFile(io.BytesIO(self.files[url])) as archive:
            result={name:archive.read(name) for name in members}
        assert all(len(result[name])<=limit for name,limit in members.items())
        return result
    def read_metadata(self,url,size,sha,limit):
        self.check_stored(url,size,sha);assert size<=limit
        self.metadata_reads.append((url,{history.BASELINE_MEMBER}))
        return self.files[url]


class Session:
    def __init__(self,publisher):self.publisher=publisher;self.slots={'public':None,'candidate':None};self.generation=0;self.commits=[];self.readbacks=0;self.cleanups=0;self.access=SharedAccessSession()
    def prior(self,channel):return dict(state=copy.deepcopy(self.slots[channel]),etag=str(self.generation))
    def gateway(self,url,token,value,method='POST'):
        if url.endswith('/admin/candidate-access'):return self.access.gateway(url,token,value,method)
        if value['expectedEtag']!=str(self.generation):raise RuntimeError('Publication conflict')
        if '/admin/cleanup/' in url:
            assert self.readbacks>=len(self.commits)
            self.cleanups+=1
            self.generation+=1;return 200,dict(verified=True,removed=0,etag=str(self.generation))
        raw=json.dumps(value['envelope'],separators=(',',':')).encode()
        digest=hashlib.sha256(raw).hexdigest();self.publisher.snapshots[digest]=raw
        fields=dict(line.split('=',1) for line in base64.b64decode(value['envelope']['payload']).decode().splitlines())
        pointer=dict(snapshot=update_storage.key('Sample','win-x64',fields['version'],'manifest',digest),
            snapshotSha256=digest,version=fields['version'],releaseId=fields['release_id'])
        self.slots[value['channel']]=pointer;self.generation+=1;self.commits.append(value)
        return 200,dict(pointer,etag=str(self.generation))
    def request(self,url,headers=None,method='GET',**kwargs):
        self.readbacks+=1
        if method=='HEAD':
            state=self.slots['public'];raw=self.publisher.snapshots[state['snapshotSha256']]
            fields=dict(line.split('=',1) for line in base64.b64decode(json.loads(raw)['payload']).decode().splitlines())
            prefix='retail.win-x64.' if 'retail.win-x64.url' in fields else 'full.win-x64.'
            full=history.resource(fields,prefix)
            result=io.BytesIO();result.status=307 if '/download/' in url else 200
            result.headers=({'Location':full['url']+'?full=win-x64','Cache-Control':'no-store'} if result.status==307 else
                {'Content-Length':str(full['size']),'X-Artifact-Sha256':full['sha256'],
                 'Content-Disposition':'attachment; filename="'+full['url'].rsplit('/',1)[1]+'"'})
            return result
        channel=parse_qs(urlsplit(url).query)['channel'][0]
        digest=self.slots[channel]['snapshotSha256']
        result=io.BytesIO(self.publisher.snapshots[digest]);result.status=200;return result


class Store:
    def __init__(self):self.values={}
    def get(self,name):return self.values.get(name)
    def put(self,name,value):self.values[name]=value


class PublicationHistoryTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.base=Path(self.temporary.name);self.root=self.base/'product';(self.root/'runtime').mkdir(parents=True)
        for path in ('Sample.exe','runtime/Sample.exe'):(self.root/path).write_bytes(b'program')
        self.key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        self.application=dict(product='Sample',version='1.0-release',manifest_url='https://updates.invalid/manifest',
            public_key_der_base64=base64.b64encode(self.key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)).decode())
        self.publisher=Publisher();self.session=Session(self.publisher);self.store=Store();self.index=0

    def publish(self,version,*,channel='public',reset=False,prior=None,source_check=None):
        self.application['version']=version;self.index+=1;full=self.base/f'full-{self.index}.zip'
        build(self.root,full,'Sample','win-x64',version,self.key)
        packages=publication_packages(full,[],self.key,'Sample','win-x64')
        prior=prior or self.session.prior(channel)
        pointer=prior['state'] or (self.session.slots['public'] if channel=='candidate' else None)
        previous=history.read_previous(self.publisher,pointer,self.application,'win-x64',self.key.public_key())
        with history.prepare(full,previous,self.key,'Sample','win-x64',version,self.base/'staging',reset=reset) as prepared:
            staging=prepared['baseline'].parent
            result=publish_artifacts(self.session,self.publisher,self.application,'win-x64',channel,prior,
                packages,b'notes',self.key,'a'*64,source_check or (lambda:'a'*64),self.store,prepared)
        self.assertFalse(staging.exists());self.assertTrue(full.exists())
        fields=dict(line.split('=',1) for line in base64.b64decode(self.session.commits[-1]['envelope']['payload']).decode().splitlines())
        return result,fields

    def resource(self,fields,prefix):return history.resource(fields,prefix+'win-x64.')

    def supplement(self,*,prior=None,source_check=None):
        import publish_update
        full=self.base/f'full-{self.index}.zip'
        packages=publication_packages(full,[],self.key,'Sample','win-x64')
        archive=self.base/'retail.7z';archive.write_bytes(b'verified retail fixture')
        retail=dict(path=archive,target_version=self.application['version'],password_revision='1-'+'a'*32,
            archive_identity=dict(size=archive.stat().st_size,sha256=hashlib.sha256(archive.read_bytes()).hexdigest()))
        return publish_update.supplement_full(self.session,self.publisher,self.application,'win-x64',
            prior or self.session.prior('public'),packages,retail,self.key,'a'*64,
            source_check or (lambda:'a'*64),self.store)

    def test_full_supplement_preserves_all_existing_assets_baseline_and_notes(self):
        self.publish('1.0-release');_,before=self.publish('1.1-release')
        uploads=len(self.publisher.uploads);result=self.supplement()
        after=dict(line.split('=',1) for line in base64.b64decode(self.session.commits[-1]['envelope']['payload']).decode().splitlines())
        self.assertTrue(result['verified']);self.assertEqual(result['release_id'],before['release_id'])
        self.assertEqual({name:value for name,value in after.items() if not name.startswith('retail.')},before)
        self.assertEqual(len(self.publisher.uploads),uploads+1)
        self.assertTrue(self.publisher.uploads[-1].endswith('.7z'))
        self.assertEqual(self.resource(after,'retail.')['target_version'],'1.1-release')
        with self.assertRaisesRegex(ValueError,'already'):self.supplement()

    def test_full_supplement_rejects_changed_content_version_missing_release_and_stale_source(self):
        self.publish('1.0-release');before=copy.deepcopy(self.session.slots);uploads=len(self.publisher.uploads)
        with self.assertRaisesRegex(ValueError,'existing'):self.supplement(prior=dict(state=None,etag='0'))
        self.application['version']='1.1-release'
        with self.assertRaisesRegex(ValueError,'version'):self.supplement()
        self.application['version']='1.0-release'
        (self.root/'runtime/Sample.exe').write_bytes(b'changed content')
        (self.base/f'full-{self.index}.zip').unlink()
        build(self.root,self.base/f'full-{self.index}.zip','Sample','win-x64','1.0-release',self.key)
        with self.assertRaisesRegex(ValueError,'content'):self.supplement()
        self.assertEqual(len(self.publisher.uploads),uploads);self.assertEqual(self.session.slots,before)

    def test_full_supplement_source_and_cas_conflicts_do_not_move_the_public_slot(self):
        self.publish('1.0-release');before=copy.deepcopy(self.session.slots)
        with self.assertRaisesRegex(RuntimeError,'Source changed'):self.supplement(source_check=lambda:'b'*64)
        self.assertEqual(self.session.slots,before)
        prior=self.session.prior('public');self.session.generation+=1
        with self.assertRaisesRegex(RuntimeError,'conflict'):self.supplement(prior=prior)
        self.assertEqual(self.session.slots,before)

    def test_replaced_preflight_archive_never_commits_a_release(self):
        full=self.base/'target.zip';build(self.root,full,'Sample','win-x64',self.application['version'],self.key)
        packages=publication_packages(full,[],self.key,'Sample','win-x64')
        self.assertEqual(packages[0]['archive_identity'],dict(size=full.stat().st_size,sha256=hashlib.sha256(full.read_bytes()).hexdigest()))
        with history.prepare(full,None,self.key,'Sample','win-x64',self.application['version'],self.base/'staging') as prepared:
            full.write_bytes(full.read_bytes()+b'replaced after signed preflight')
            with self.assertRaisesRegex(RuntimeError,'preflight'):
                publish_artifacts(self.session,self.publisher,self.application,'win-x64','public',self.session.prior('public'),
                    packages,b'notes',self.key,'a'*64,lambda:'a'*64,self.store,prepared)
        self.assertEqual(self.publisher.uploads,[]);self.assertEqual(self.session.commits,[])

    def test_origin_full_is_retained_and_intermediate_changes_converge_after_remote_restore(self):
        (self.root/'runtime/value').write_bytes(b'A');_,first=self.publish('1.0-release')
        origin=self.resource(first,'full.')
        (self.root/'runtime/value').write_bytes(b'B');(self.root/'runtime/transient').write_bytes(b'temp')
        self.publish('1.1-release')
        (self.root/'runtime/value').write_bytes(b'A');(self.root/'runtime/transient').unlink()
        _,latest=self.publish('1.2-release')
        self.assertEqual(self.resource(latest,'full.'),origin)
        self.assertEqual(base64.b64decode(latest['asset.win-x64.minimum_version']),b'1.0-release')
        self.assertIn('asset.win-x64.from.1.1-release.url',latest)
        artifact=self.resource(latest,'asset.')
        with zipfile.ZipFile(io.BytesIO(self.publisher.files[artifact['url']])) as archive:
            self.assertIn('runtime/value',archive.namelist())
            fields,_=verify_inventory(archive.read('runtime/update.manifest'),archive.read('runtime/update.signature'),self.key.public_key(),'Sample','win-x64')
            self.assertEqual(base64.b64decode(fields['delete.0']),b'runtime/transient')
        self.assertTrue(all(members=={history.BASELINE_MEMBER} for _,members in self.publisher.metadata_reads))

    def test_reset_and_major_reset_refresh_full_and_keep_predecessor_slot(self):
        self.publish('1.0-release')
        for version,reset,predecessor in [('1.1-release',True,'1.0-release'),('2.0-release',False,'1.1-release')]:
            _,fields=self.publish(version,reset=reset)
            self.assertEqual(self.resource(fields,'full.')['target_version'],version)
            self.assertEqual(self.resource(fields,'asset.')['url'],self.resource(fields,'full.')['url'])
            self.assertIn('asset.win-x64.from.'+predecessor+'.url',fields)

    def test_candidate_history_does_not_advance_public_and_same_version_full_is_refreshed(self):
        _,public=self.publish('1.0-beta-1');pointer=copy.deepcopy(self.session.slots['public'])
        old=self.resource(public,'full.')['url'];(self.root/'runtime/Sample.exe').write_bytes(b'candidate')
        _,candidate=self.publish('1.0-beta-1',channel='candidate')
        self.assertEqual(self.session.slots['public'],pointer)
        self.assertNotEqual(self.resource(candidate,'full.')['url'],old)
        self.assertIsNotNone(self.store.get('candidate-code'))

    def test_legacy_first_snapshot_bootstraps_from_signed_full_metadata_only(self):
        self.publish('1.0-release');envelope=copy.deepcopy(self.session.commits[-1]['envelope'])
        payload='\n'.join(line for line in base64.b64decode(envelope['payload']).decode().splitlines() if not line.startswith('baseline.')).encode()+b'\n'
        envelope['payload']=base64.b64encode(payload).decode();envelope['signature']=base64.b64encode(sign_manifest(self.key,payload)).decode()
        raw=json.dumps(envelope,separators=(',',':')).encode();digest=hashlib.sha256(raw).hexdigest()
        self.publisher.snapshots[digest]=raw;self.session.slots['public']['snapshot']='snapshots/win-x64/'+digest+'.json'
        self.publish('1.1-release')
        self.assertEqual(self.publisher.metadata_reads[0][1],set(history.MEMBERS))

    def test_source_drift_and_stale_cas_leave_the_previous_pointer_unchanged(self):
        self.publish('1.0-release');previous=copy.deepcopy(self.session.slots)
        stale=self.session.prior('public');self.session.generation+=1
        with self.assertRaisesRegex(RuntimeError,'conflict'):self.publish('1.1-release',prior=stale)
        self.assertEqual(self.session.slots,previous)
        with self.assertRaisesRegex(RuntimeError,'Source changed'):self.publish('1.1-release',source_check=lambda:'b'*64)
        self.assertEqual(self.session.slots,previous);self.assertEqual(len(self.session.commits),1)

    def test_fixed_download_failure_after_commit_never_runs_cleanup(self):
        from unittest.mock import patch
        self.publish('1.0-release');cleanups=self.session.cleanups
        with patch('publish_update.verify_public_download',side_effect=RuntimeError('fixed link mismatch')):
            with self.assertRaisesRegex(RuntimeError,'fixed link mismatch'):
                self.publish('1.1-release')
        self.assertEqual(self.session.slots['public']['version'],'1.1-release')
        self.assertEqual(len(self.session.commits),2)
        self.assertEqual(self.session.cleanups,cleanups)


@unittest.skipUnless(os.environ.get('FRAME_UPDATE_HISTORY_LIVE')=='1','Explicit managed-proxy live acceptance required')
class LivePublicationHistoryTests(unittest.TestCase):
    def test_existing_independent_channels_bootstrap_from_ranges_without_private_key_or_publication(self):
        from update_upload import ArtifactPublisher
        from update_cloudflare import GatewaySession
        from publisher_secrets import PublisherSecrets
        root=Path(__file__).resolve().parents[2]
        application=json.loads((root/'dev/config/application.json').read_text(encoding='utf-8'))
        public=serialization.load_der_public_key(base64.b64decode(application['public_key_der_base64'],validate=True))
        token=PublisherSecrets(application['product']).get('gateway-token').decode('utf-8')
        session=GatewaySession();origin=application['manifest_url'].rsplit('/manifest',1)[0]
        for profile in ('win-x64','linux-x64'):
            for channel in ('public','candidate'):
                _,prior=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
                if prior['state'] is None:continue
                publisher=ArtifactPublisher(session,origin,token,application['product'])
                previous=history.read_previous(publisher,prior['state'],application,profile,public)
                self.assertIsNotNone(previous)
                self.assertLessEqual(publisher.metadata_bytes_read,2*1024*1024)
                print(profile,channel,'signed history readback; metadata bytes:',publisher.metadata_bytes_read,flush=True)


if __name__=='__main__':unittest.main()
