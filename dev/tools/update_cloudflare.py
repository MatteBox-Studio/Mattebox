"""Authenticated Cloudflare transport with one explicit, fail-closed proxy route."""
import json
from http.client import RemoteDisconnected,IncompleteRead
import os
from pathlib import Path
import re
import shutil
import socket
import ssl
import subprocess
import urllib.error
import urllib.parse
import urllib.request


def transient_transport_interruption(error):
    if isinstance(error,urllib.error.HTTPError):return False
    reason=error.reason if isinstance(error,urllib.error.URLError) else error
    if isinstance(reason,ssl.SSLCertVerificationError):return False
    # Windows OpenSSL may report a peer's handshake EOF as ENOENT without a
    # filename. An actual missing certificate/configuration path is not retried.
    return isinstance(reason,(ConnectionError,TimeoutError,IncompleteRead,ssl.SSLEOFError)) or (
        isinstance(reason,FileNotFoundError) and reason.filename is None)


class SameOriginRedirect(urllib.request.HTTPRedirectHandler):
    def __init__(self,follow=True):
        super().__init__();self.follow=follow

    def redirect_request(self, request, file, code, message, headers, url):
        old, new = urllib.parse.urlsplit(request.full_url), urllib.parse.urlsplit(url)
        if new.scheme != 'https' or (old.scheme, old.netloc) != (new.scheme, new.netloc):
            raise RuntimeError('Cross-origin or non-HTTPS redirect refused')
        if not self.follow:return None
        return super().redirect_request(request, file, code, message, headers, url)


class GatewaySession:
    def __init__(self):
        self.proxy = os.environ.get('UPDATE_PROXY_URL', 'http://127.0.0.1:1081')
        parsed = urllib.parse.urlsplit(self.proxy)
        if parsed.scheme != 'http' or parsed.hostname not in ('127.0.0.1', 'localhost', '::1') or not parsed.port or parsed.port == 19080:
            raise RuntimeError('An existing managed local HTTP proxy is required; direct fallback is prohibited')
        with socket.create_connection((parsed.hostname, parsed.port), timeout=5):
            pass
        self.environment = dict(os.environ, WRANGLER_SEND_METRICS='false', WRANGLER_SEND_ERROR_REPORTS='false', NODE_USE_ENV_PROXY='1')
        for key in ('HTTP_PROXY', 'HTTPS_PROXY', 'ALL_PROXY', 'http_proxy', 'https_proxy', 'all_proxy'):
            self.environment[key] = self.proxy
        self.environment['NO_PROXY'] = self.environment['no_proxy'] = 'localhost,127.0.0.1,::1'
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({'http': self.proxy, 'https': self.proxy}), SameOriginRedirect())

    def request(self, url, method='GET', data=None, headers=None, allow=(),follow_redirects=True):
        if urllib.parse.urlsplit(url).scheme != 'https':
            raise RuntimeError('Only HTTPS remote requests are permitted')
        request = urllib.request.Request(url, data=data, method=method,
            headers={'User-Agent': 'NativeUpdate-Publisher/1', **(headers or {})})
        attempts=3 if method in ('GET','HEAD') else 1
        for attempt in range(attempts):
            try:
                opener=self.opener if follow_redirects else urllib.request.build_opener(
                    urllib.request.ProxyHandler({'http':self.proxy,'https':self.proxy}),SameOriginRedirect(False))
                return opener.open(request, timeout=60)
            except urllib.error.HTTPError as error:
                if error.code in allow:
                    return error
                # Server bodies are bounded; authorization is never part of errors.
                detail = error.read(16384).decode('utf-8', errors='replace')
                if getattr(self, 'token', None):
                    detail = detail.replace(self.token, '[redacted]')
                raise RuntimeError('HTTPS request failed (' + str(error.code) + '): ' + detail) from None
            except Exception as error:
                if not transient_transport_interruption(error) or attempt+1==attempts:raise

    def gateway(self, url, token, value, method='POST', allow=()):
        data = None if value is None else json.dumps(value, separators=(',', ':')).encode('utf-8')
        with self.request(url, method, data, {'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'}, allow) as response:
            raw = response.read(256 * 1024 + 1)
            if len(raw) > 256 * 1024:
                raise RuntimeError('Gateway metadata exceeded bound')
            return response.status, json.loads(raw)


class CloudflareSession(GatewaySession):
    def __init__(self, root, account=None):
        super().__init__()
        self.root = Path(root)
        self.node = shutil.which('node')
        self.entry = self.root / 'dev/update_channel/node_modules/wrangler/bin/wrangler.js'
        if not self.node or not self.entry.is_file():
            raise RuntimeError('Install the pinned dev/update_channel npm dependencies through the managed proxy first')
        who = json.loads(self.wrangler(['whoami', '--json']).stdout)
        accounts = who.get('accounts', [])
        chosen = [item for item in accounts if item.get('id') == account] if account else accounts
        if not who.get('loggedIn') or len(chosen) != 1:
            raise RuntimeError('Select one authorized Cloudflare account explicitly')
        self.account = chosen[0]['id']
        if not re.fullmatch('[a-f0-9]{32}', self.account):
            raise RuntimeError('Invalid Cloudflare account identity')
        credential = json.loads(self.wrangler(['auth', 'token', '--json']).stdout)
        self.token = credential.get('token')
        if not isinstance(self.token, str) or not self.token:
            raise RuntimeError('Wrangler did not provide an authenticated token')

    def wrangler(self, arguments, config=None, input_text=None):
        print('Cloudflare: ' + ' '.join(arguments[:3]), flush=True)
        command = [self.node, str(self.entry), *arguments]
        if config:
            command.extend(['--config', str(config)])
        result = subprocess.run(command, cwd=self.root / 'dev/update_channel', env=self.environment,
                                input=input_text, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=180)
        if result.returncode:
            detail = result.stderr[-6000:]
            for secret in (getattr(self, 'token', None), input_text):
                if secret:
                    detail = detail.replace(secret, '[redacted]').replace(secret.strip(), '[redacted]')
            raise RuntimeError('Wrangler ' + arguments[0] + ' failed: ' + detail)
        return result

    def api(self, path, method='GET', value=None, allow=()):
        data = None if value is None else json.dumps(value).encode('utf-8')
        with self.request('https://api.cloudflare.com/client/v4' + path, method, data,
                          {'Authorization': 'Bearer ' + self.token, 'Content-Type': 'application/json'}, allow) as response:
            if response.status in allow:
                return None
            raw = response.read(4 * 1024 * 1024 + 1)
            if len(raw) > 4 * 1024 * 1024:
                raise RuntimeError('Cloudflare metadata exceeded bound')
            result = json.loads(raw)
        if not result.get('success'):
            raise RuntimeError('Cloudflare rejected the request: ' + str(result.get('errors', [])))
        return result.get('result')
