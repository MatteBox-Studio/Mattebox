"""Transport retries never replay publication/state mutation requests."""
from http.client import RemoteDisconnected
import io
from pathlib import Path
import sys
import ssl
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from update_cloudflare import GatewaySession


class ReadRetryTests(unittest.TestCase):
    def test_wrapped_handshake_eof_resets_and_timeouts_retry_only_idempotent_reads(self):
        import urllib.error
        for reason in (ConnectionResetError('reset'),TimeoutError('timeout'),
                       ssl.SSLEOFError('EOF'),FileNotFoundError(2,'handshake EOF')):
            for method in ('GET','HEAD','POST','PUT'):
                with self.subTest(reason=type(reason).__name__,method=method):
                    session=self.session(0)
                    def opened(request,timeout):
                        session.opener.calls+=1
                        if session.opener.calls==1:raise urllib.error.URLError(reason)
                        return io.BytesIO(b'data')
                    session.opener.open=opened
                    if method in ('GET','HEAD'):
                        with session.request('https://updates.example/state',method) as response:self.assertEqual(response.read(),b'data')
                        self.assertEqual(session.opener.calls,2)
                    else:
                        with self.assertRaises(urllib.error.URLError):session.request('https://updates.example/state',method)
                        self.assertEqual(session.opener.calls,1)
        session=self.session(0)
        def always_closed(request,timeout):
            session.opener.calls+=1;raise urllib.error.URLError(FileNotFoundError(2,'handshake EOF'))
        session.opener.open=always_closed
        with self.assertRaises(urllib.error.URLError):session.request('https://updates.example/state')
        self.assertEqual(session.opener.calls,3)

    def test_certificate_configuration_and_protocol_errors_are_not_disconnects(self):
        import urllib.error
        for reason in (ssl.SSLCertVerificationError('untrusted'),ssl.SSLError('wrong protocol'),
                       FileNotFoundError(2,'missing configuration','missing.pem')):
            session=self.session(0)
            def opened(request,timeout):
                session.opener.calls+=1;raise urllib.error.URLError(reason)
            session.opener.open=opened
            with self.assertRaises(urllib.error.URLError):session.request('https://updates.example/state')
            self.assertEqual(session.opener.calls,1)
    def session(self,failures):
        class Opener:
            calls=0
            def open(self,request,timeout):
                self.calls+=1
                if self.calls<=failures:raise RemoteDisconnected('transport closed')
                return io.BytesIO(b'verified by caller')
        session=GatewaySession.__new__(GatewaySession);session.opener=Opener()
        return session

    def test_only_safe_reads_retry_and_have_a_fixed_bound(self):
        for method in ('GET','HEAD'):
            session=self.session(1)
            with session.request('https://updates.example/state',method) as response:self.assertTrue(response.read())
            self.assertEqual(session.opener.calls,2)
            session=self.session(10)
            with self.assertRaises(RemoteDisconnected):session.request('https://updates.example/state',method)
            self.assertEqual(session.opener.calls,3)
        for method in ('POST','PUT','DELETE'):
            session=self.session(1)
            with self.assertRaises(RemoteDisconnected):session.request('https://updates.example/state',method)
            self.assertEqual(session.opener.calls,1)

    def test_tls_errors_are_not_retried(self):
        session=self.session(0)
        def rejected(request,timeout):
            session.opener.calls+=1
            raise ssl.SSLCertVerificationError('untrusted certificate')
        session.opener.open=rejected
        with self.assertRaises(ssl.SSLCertVerificationError):session.request('https://updates.example/state')
        self.assertEqual(session.opener.calls,1)


if __name__=='__main__':unittest.main()
