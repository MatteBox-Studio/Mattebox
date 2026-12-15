"""Maintenance control verifies the real client response, not only the marker."""
import io
import json
import os
import hashlib
from pathlib import Path
import sys
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from update_maintenance import change,policy,verify_client


class Response(io.BytesIO):
    def __init__(self,status,body,headers=None):
        super().__init__(body);self.status=status;self.headers=headers or {}


class Session:
    def __init__(self):self.value=dict(paused=False,etag=None);self.calls=[];self.status=503;self.body=b'{"schema":1,"state":"maintenance"}'
    def gateway(self,url,token,value,method='POST'):
        self.calls.append((url,value,method))
        if method=='POST':
            assert value['expectedEtag']==self.value['etag']
            self.value=dict(paused=value['paused'],etag='fresh')
        return 200,dict(self.value)
    def request(self,url,headers=None,allow=()):
        assert headers=={'User-Agent':'Sample-Update/1'} and allow==(503,)
        self.calls.append((url,headers,'GET'))
        return Response(self.status,self.body,{'Cache-Control':'no-store'})


class MaintenanceTests(unittest.TestCase):
    application=dict(product='Sample',manifest_url='https://updates.invalid/manifest',public_key_der_base64='a2V5')
    def test_pause_uses_policy_cas_and_checks_actual_user_admission(self):
        session=Session();result=change(session,self.application,'test-token','win-x64',True)
        self.assertTrue(result['verified']);self.assertTrue(result['paused'])
        self.assertEqual([row[2] for row in session.calls],['GET','POST','GET','GET'])
        self.assertTrue(all(row[0].endswith('/admin/maintenance') for row in session.calls[:3]))
        self.assertEqual(session.calls[1][1]['profile'],'win-x64')
        self.assertEqual(result['scope'],'product')

    def test_backend_error_is_never_reported_as_verified_maintenance(self):
        for body in (b'{"error":"unavailable"}',b'{"schema":1,"state":"other"}',b'{}',b'x'*262145):
            session=Session();session.body=body
            with self.subTest(body=body[:30]),self.assertRaises(RuntimeError):
                change(session,self.application,'test-token','win-x64',True)

    def test_resume_requires_a_real_signed_discovery(self):
        session=Session();session.status=200;session.body=b'signed bytes'
        with patch('update_maintenance.verify_discovery',return_value={}) as verify:
            result=change(session,self.application,'test-token','linux-x64',False)
            self.assertFalse(result['paused']);verify.assert_called_once_with(b'signed bytes',b'key','Sample')
        with self.assertRaises(ValueError):verify_client(session,self.application,'linux-x64',False)

    def test_invalid_profile_and_flag_never_start_network(self):
        session=Session()
        with self.assertRaises(ValueError):policy(session,self.application,'test-token','other')
        with self.assertRaises(ValueError):change(session,self.application,'test-token','win-x64','true')
        self.assertEqual(session.calls,[])


@unittest.skipUnless(os.environ.get('FRAME_UPDATE_MAINTENANCE_LIVE')=='1','Explicit managed-proxy live acceptance required')
class LiveMaintenanceTests(unittest.TestCase):
    def test_independent_product_pause_resume_preserves_both_release_slots(self):
        import base64
        from generate_application_info import load_application
        from publisher_secrets import PublisherSecrets
        from update_cloudflare import GatewaySession
        from update_maintenance import origin
        from verify_update_download import verify as verify_download,read_public
        from update_package_format import verify_discovery
        root=Path(__file__).resolve().parents[2]
        application=load_application(root/'dev/config/application.json');store=PublisherSecrets(application['product'])
        token=store.get('gateway-token').decode();session=GatewaySession();base=origin(application);evidence=[]
        for profile in ('win-x64','linux-x64'):
            before={channel:session.gateway(base+'/admin/state/'+profile+'/'+channel,token,None,method='GET')[1]
                    for channel in ('public','candidate')}
            previous=policy(session,application,token,profile);owned=None
            try:
                _,owned=session.gateway(base+'/admin/maintenance',token,
                    dict(profile=profile,paused=True,expectedEtag=previous['etag']))
                self.assertEqual(policy(session,application,token,profile),owned)
                verify_client(session,application,profile,True)
                for other in ('win-x64','linux-x64'):verify_client(session,application,other,True)
                raw=read_public(session,application,profile)
                fields=verify_discovery(raw,base64.b64decode(application['public_key_der_base64']),application['product'])
                asset=base64.b64decode(fields['full.'+profile+'.url']).decode()
                user={'User-Agent':application['product']+'-Update/1'}
                with session.request(asset,method='HEAD',headers=user,allow=(503,)) as response:
                    self.assertEqual(response.status,503);self.assertEqual(response.headers.get('Cache-Control'),'no-store')
                for headers in ({'User-Agent':application['product']+'-Developer/1'},
                    {'User-Agent':application['product']+'-Update/1','Authorization':'Bearer '+token}):
                    with session.request(application['manifest_url']+'?profile='+profile+'&channel=public',headers=headers) as response:
                        self.assertEqual(response.status,200)
                tested_code=False
                candidate=before['candidate']['state']
                if candidate:
                    for purpose in ('candidate-code','candidate-pending'):
                        saved=store.get(purpose)
                        if not saved:continue
                        code=json.loads(saved)['code']
                        if hashlib.sha256(code.encode()).hexdigest()!=candidate['codeHash']:continue
                        with session.request(application['manifest_url']+'?profile='+profile+'&channel=candidate',
                            headers={**user,'X-Update-Code':code}) as response:self.assertEqual(response.status,200)
                        tested_code=True;break
                download=verify_download(session,application,profile)
                evidence.append(dict(profile=profile,paused_verified=True,manual_download_verified=download['verified'],
                    active_code_verified=tested_code,release_id=fields['release_id']))
            finally:
                if owned:
                    current=policy(session,application,token,profile)
                    if current['etag']!=owned['etag']:raise RuntimeError('Maintenance changed externally; refusing to overwrite it')
                    change(session,application,token,profile,previous['paused'])
            after={channel:session.gateway(base+'/admin/state/'+profile+'/'+channel,token,None,method='GET')[1]
                   for channel in ('public','candidate')}
            self.assertEqual(after,before)
            evidence[-1].update(restored=True,release_slots_unchanged=True)
            print(profile,'maintenance paused/verified/restored; release slots unchanged',flush=True)
        report=root/'build/update-channel/maintenance-acceptance.json';report.parent.mkdir(parents=True,exist_ok=True)
        report.write_text(json.dumps(dict(schema=1,evidence=evidence),indent=2),encoding='utf-8')


if __name__=='__main__':unittest.main()
