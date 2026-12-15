"""Deployment ownership/preflight contracts run without contacting Cloudflare."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from deploy_update_channel import deploy, resources, signing_key, rate_limit_namespace
from publisher_secrets import PublisherSecrets
from update_cloudflare import CloudflareSession


class Store:
    def __init__(self, entries=None):
        self.entries = dict(entries or {})

    def get(self, name):
        return self.entries.get(name)

    def put(self, name, value):
        self.entries[name] = value


class Session:
    account = 'a' * 32
    node = 'node'
    environment = {}

    def __init__(self, root, account, existing=None):
        self.root = root
        self.calls = []
        self.existing = existing
        self.vars = {}

    def api(self, path, method='GET', value=None, allow=()):
        self.calls.append(('api', path))
        if path.endswith('/settings'):
            return self.existing
        if path.endswith('/subdomain'):
            return {'subdomain': 'owner-test'}
        if path.endswith('/r2/buckets'):
            return {'buckets': []}
        raise AssertionError(path)

    def wrangler(self, arguments, config=None, input_text=None):
        self.calls.append(('wrangler', arguments))
        if config:
            self.vars = json.loads(Path(config).read_text(encoding='utf-8'))['vars']
        return None

    def gateway(self, *args, **kwargs):
        return 200, {'claimed': True}

    def request(self, url):
        import base64
        import hashlib
        import io
        return io.BytesIO(json.dumps(dict(product=self.vars['PRODUCT'], owner=self.vars['CHANNEL_OWNER'], claimed=True,
            publicKeySha256=hashlib.sha256(base64.b64decode(self.vars['PUBLIC_KEY_BASE64'])).hexdigest())).encode())


class ChannelDeploymentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        cls.pem = cls.key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())

    def config(self, product='DemoApp'):
        return dict(product=product, version='0.2-release', manifest_url='', public_key_der_base64='')

    def root(self, directory, current):
        root = Path(directory)
        (root / 'dev/config').mkdir(parents=True)
        (root / 'dev/config/application.json').write_text(json.dumps(current), encoding='utf-8')
        (root / 'dev/update_channel').mkdir()
        (root / 'dev/update_channel/worker.ts').write_text('// fixture\n', encoding='utf-8')
        return root

    def test_existing_manifest_preserves_legacy_names(self):
        product = 'CRoundedFrame'
        legacy = 'croundedframe-84832e8f170b-updates'
        manifest = f'https://{legacy}.owner-test.workers.dev/manifest'
        self.assertEqual(resources(product, manifest), dict(worker=legacy, bucket=legacy))
        self.assertEqual(resources(product)['bucket'], 'croundedframe-updates')

    def test_unbound_existing_bucket_is_not_reused(self):
        class OccupiedBucketSession(Session):
            def api(self, path, **kwargs):
                if path.endswith('/r2/buckets'):
                    return {'buckets': [{'name': 'demoapp-updates'}]}
                return super().api(path, **kwargs)

        with tempfile.TemporaryDirectory() as directory:
            current = self.config()
            root = self.root(directory, current)
            session = OccupiedBucketSession(root, None)
            with self.assertRaisesRegex(RuntimeError, 'without a verified product binding'):
                deploy(root, current, session_factory=lambda *_: session,
                       store_factory=lambda _: Store({'signing-key': self.pem}))
            self.assertFalse(any(kind == 'wrangler' for kind, _ in session.calls))

    def test_product_names_and_secret_namespaces_are_deterministic_and_isolated(self):
        names = [resources(value)['worker'] for value in ('DemoApp', 'demoapp', 'Demo_App', 'Demo-App', 'OtherApp')]
        self.assertEqual(names, ['demoapp-updates', 'demoapp-updates', 'demo-app-updates', 'demo-app-updates', 'otherapp-updates'])
        self.assertEqual(resources('DemoApp'), resources('DemoApp'))
        for name in names:
            self.assertLessEqual(len(name), 63)
        self.assertNotEqual(PublisherSecrets('DemoApp').target('signing-key'), PublisherSecrets('demoapp').target('signing-key'))
        namespaces=[rate_limit_namespace(product) for product in ('DemoApp','demoapp','Demo_App','OtherApp')]
        self.assertEqual(len(set(namespaces)),len(namespaces))
        self.assertEqual(rate_limit_namespace('DemoApp'),rate_limit_namespace('DemoApp'))
        self.assertNotIn('10001',namespaces)
        for invalid in ('../sp', 'sp/updates', '', '-bad', 'has spaces'):
            with self.assertRaises(ValueError):
                resources(invalid)

    def test_publisher_identity_is_explicit_instead_of_edge_blocked_python_default(self):
        session = CloudflareSession.__new__(CloudflareSession)
        from unittest.mock import Mock
        session.opener = Mock()
        session.request('https://example.test/health')
        request = session.opener.open.call_args.args[0]
        self.assertEqual(request.get_header('User-agent'), 'NativeUpdate-Publisher/1')

    def test_missing_or_wrong_private_key_cannot_silently_rotate_an_existing_channel(self):
        import base64
        current = self.config()
        current['public_key_der_base64'] = base64.b64encode(self.key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)).decode()
        with self.assertRaises(RuntimeError):
            signing_key(current, Store())
        key, public = signing_key(current, Store({'signing-key': self.pem}))
        self.assertEqual(public, current['public_key_der_base64'])

    def test_foreign_worker_fails_before_bucket_or_worker_mutation(self):
        current = self.config(); instances = []
        def factory(root, account):
            session = Session(root, account, {'bindings': [{'name': 'PRODUCT', 'type': 'plain_text', 'text': 'AnotherApp'}]})
            instances.append(session); return session
        with tempfile.TemporaryDirectory() as directory:
            root = self.root(directory, current)
            with self.assertRaises(RuntimeError), patch('deploy_update_channel.subprocess.run') as invoked:
                deploy(root, current, session_factory=factory, store_factory=lambda _: Store({'signing-key': self.pem}))
            invoked.assert_not_called()
            self.assertFalse(any(kind == 'wrangler' for kind, _ in instances[0].calls))
            self.assertEqual(json.loads((root / 'dev/config/application.json').read_text()), current)

    def test_source_config_changes_only_after_authenticated_health_readback(self):
        current = self.config(); instances = []
        def factory(root, account):
            session = Session(root, account); instances.append(session); return session
        with tempfile.TemporaryDirectory() as directory, patch('deploy_update_channel.subprocess.run'):
            root = self.root(directory, current)
            report = deploy(root, current, session_factory=factory, store_factory=lambda _: Store({'signing-key': self.pem}))
            updated = json.loads((root / 'dev/config/application.json').read_text())
            self.assertEqual(updated['manifest_url'], report['url'] + '/manifest')
            self.assertEqual(updated['product'], current['product'])
            self.assertTrue(updated['public_key_der_base64'])
            commands = [args for kind, args in instances[0].calls if kind == 'wrangler']
            self.assertLess(commands.index(next(args for args in commands if args[:2] == ['deploy', '--dry-run'])),
                            commands.index(next(args for args in commands if args[:3] == ['r2', 'bucket', 'create'])))


if __name__ == '__main__':
    unittest.main()
