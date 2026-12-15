"""Fixed public link verification must be bounded HEAD, signed and same-origin."""
import base64
import hashlib
import io
import json
from pathlib import Path
import sys
import unittest
from urllib.parse import urlsplit
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from update_package_format import sign_manifest
from verify_update_download import verify
from update_cloudflare import SameOriginRedirect
import update_storage


class Response(io.BytesIO):
    def __init__(self,body=b'',status=200,headers=None):
        super().__init__(body);self.status=status;self.headers=headers or {}


class DownloadLinkTests(unittest.TestCase):
    def setUp(self):
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        digest=hashlib.sha256(b'full package').hexdigest();profile='win-x64';prefix='full.'+profile+'.'
        self.target='https://updates.invalid/files/'+update_storage.key('Sample',profile,'1.0-release','full',digest)+'?full='+profile
        b64=lambda value:base64.b64encode(value.encode()).decode()
        fields=dict(format='1',product='Sample',version='1.0-release',release_id='a'*64)
        fields.update({prefix+'url':b64('https://updates.invalid/files/releases/win-x64/'+digest+'.zip'),
            prefix+'file_name':b64('legacy.zip'),prefix+'size':'12',prefix+'sha256':digest,
            prefix+'target_version':b64('1.0-release'),prefix+'password_revision':b64('native-zip-1')})
        payload=''.join(name+'='+value+'\n' for name,value in fields.items()).encode()
        self.raw=json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode(),signature=base64.b64encode(sign_manifest(key,payload)).decode())).encode()
        public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
        self.application=dict(product='Sample',manifest_url='https://updates.invalid/manifest',public_key_der_base64=base64.b64encode(public).decode())
        self.headers={'Content-Length':'12','X-Artifact-Sha256':digest,
            'Content-Disposition':'attachment; filename="'+urlsplit(self.target).path.rsplit('/',1)[1]+'"'}

    def session(self,*,target=None,headers=None,drift=False):
        fixture=self
        class Session:
            calls=[]
            def request(self,url,method='GET',**kwargs):
                self.calls.append((url,method,kwargs))
                if '/manifest?' in url:
                    count=sum('/manifest?' in item[0] for item in self.calls)
                    return Response(fixture.raw+(b' ' if drift and count>1 else b''))
                if '/download/' in url:
                    assert method=='HEAD' and kwargs['follow_redirects'] is False
                    return Response(status=307,headers={'Location':target or fixture.target,'Cache-Control':'no-store'})
                assert method=='HEAD' and kwargs['follow_redirects'] is False
                return Response(headers=headers if headers is not None else fixture.headers)
        return Session()

    def test_legacy_alias_redirect_is_current_public_full_without_downloading_its_body(self):
        session=self.session();result=verify(session,self.application,'win-x64')
        self.assertTrue(result['verified']);self.assertFalse(result['full_body_downloaded'])
        self.assertEqual(result['artifact_url'],self.target)
        self.assertEqual([row[1] for row in session.calls],['GET','HEAD','HEAD','GET'])

    def test_foreign_platform_cross_origin_and_mismatched_hash_are_rejected(self):
        for target in (self.target.replace('updates.invalid','other.invalid'),
                       self.target.replace('/files/win-x64/','/files/linux-x64/'),
                       self.target+'&code=012345',self.target.replace('full=win-x64','full=linux-x64'),self.target.split('?')[0]):
            with self.subTest(target=target),self.assertRaises(ValueError):verify(self.session(target=target),self.application,'win-x64')
        with self.assertRaises(RuntimeError):verify(self.session(headers={}),self.application,'win-x64')

    def test_pointer_drift_and_invalid_signature_never_report_success(self):
        with self.assertRaisesRegex(RuntimeError,'changed'):verify(self.session(drift=True),self.application,'win-x64')
        bad=dict(self.application,public_key_der_base64=base64.b64encode(b'bad key').decode())
        with self.assertRaises(ValueError):verify(self.session(),bad,'win-x64')

    def test_nonfollowing_redirect_still_rejects_cross_origin(self):
        import urllib.request
        request=urllib.request.Request('https://updates.invalid/download/win-x64',method='HEAD')
        policy=SameOriginRedirect(False)
        self.assertIsNone(policy.redirect_request(request,None,302,'Found',{},self.target))
        with self.assertRaises(RuntimeError):policy.redirect_request(request,None,302,'Found',{},'https://other.invalid/full.zip')


if __name__=='__main__':unittest.main()
