"""Pinned HTTP ranges read only ZIP metadata, never claim whole-object proof."""
import hashlib
import io
from pathlib import Path
import sys
import unittest
import zipfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from update_upload import ArtifactPublisher


class Response(io.BytesIO):
    def __init__(self,data,status,headers):
        super().__init__(data);self.status=status;self.headers=headers


class Session:
    def __init__(self,data):self.data=data;self.requests=[];self.fault=None;self.transferred=0
    def request(self,url,method='GET',headers=None):
        self.requests.append((url,method,headers));size=len(self.data)
        if method=='HEAD':return Response(b'',200,{'Content-Length':str(size),'ETag':'"immutable"'})
        if 'Range' not in headers:
            self.transferred+=size
            return Response(self.data,200,{'ETag':'"immutable"'})
        start,end=map(int,headers['Range'].removeprefix('bytes=').split('-'))
        body=self.data[start:end+1];self.transferred+=len(body)
        values={'Content-Length':str(len(body)),'Content-Range':f'bytes {start}-{end}/{size}','ETag':'"immutable"'}
        status=206
        if self.fault=='etag':values['ETag']='"changed"'
        if self.fault=='range':values['Content-Range']=f'bytes 0-{end}/{size}'
        if self.fault=='encoding':values['Content-Encoding']='gzip'
        if self.fault=='status':status=200
        if self.fault=='truncated':body=body[:-1]
        return Response(body,status,values)


class RemoteMetadataTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        stream=io.BytesIO()
        with zipfile.ZipFile(stream,'w',compression=zipfile.ZIP_STORED) as archive:
            archive.writestr('runtime/program.bin',b'x'*(10*1024*1024))
            archive.writestr('runtime/update.manifest',b'signed inventory')
            archive.writestr('runtime/update.signature',b'signature')
        cls.data=stream.getvalue();cls.sha=hashlib.sha256(cls.data).hexdigest()
        cls.url='https://updates.invalid/files/releases/win-x64/'+cls.sha+'.zip'

    def publisher(self):
        session=Session(self.data)
        return session,ArtifactPublisher(session,'https://updates.invalid','not-a-real-token')

    def test_only_bounded_metadata_is_read_and_whole_verification_is_not_skipped(self):
        session,publisher=self.publisher()
        values=publisher.read_zip_members(self.url,len(self.data),self.sha,
            {'runtime/update.manifest':16384,'runtime/update.signature':16384})
        self.assertEqual(values,{'runtime/update.manifest':b'signed inventory','runtime/update.signature':b'signature'})
        self.assertLessEqual(session.transferred,256*1024)
        self.assertTrue(all(request[2]['If-Match']=='"immutable"' for request in session.requests if request[1]=='GET'))
        before=session.transferred;publisher.verify(self.url,len(self.data),self.sha)
        self.assertEqual(session.transferred-before,len(self.data))

    def test_changed_or_ignored_ranges_fail_closed(self):
        for fault in ('etag','range','encoding','status','truncated'):
            session,publisher=self.publisher();session.fault=fault
            with self.subTest(fault=fault),self.assertRaises(RuntimeError):
                publisher.read_zip_members(self.url,len(self.data),self.sha,{'runtime/update.manifest':16384})

    def test_foreign_urls_and_bad_identity_receive_no_authorization(self):
        session,publisher=self.publisher()
        for url,size,sha in [('https://foreign.invalid/files/releases/win-x64/'+self.sha+'.zip',len(self.data),self.sha),
                             (self.url,True,self.sha),(self.url,len(self.data),'../admin/state')]:
            with self.assertRaises(ValueError):publisher.read_zip_members(url,size,sha,{'runtime/update.manifest':16384})
        self.assertEqual(session.requests,[])

    def test_member_size_limits_are_enforced_before_decompression(self):
        session,publisher=self.publisher()
        with self.assertRaises(ValueError):publisher.read_zip_members(self.url,len(self.data),self.sha,{'runtime/program.bin':1})
        self.assertLessEqual(session.transferred,256*1024)
        for limits in ({'runtime/update.manifest':-1},{'runtime/update.manifest':129*1024*1024}):
            with self.assertRaises(ValueError):publisher.read_zip_members(self.url,len(self.data),self.sha,limits)


if __name__=='__main__':unittest.main()
