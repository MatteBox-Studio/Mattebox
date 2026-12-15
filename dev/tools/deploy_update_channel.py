"""One product configuration -> isolated Cloudflare update channel. No upstream writes."""
import argparse
import base64
from datetime import datetime, timezone, timedelta
import hashlib
import json
from pathlib import Path
import re
import secrets
from urllib.parse import urlsplit
import subprocess
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from publisher_secrets import PublisherSecrets
from update_cloudflare import CloudflareSession

ROOT = Path(__file__).resolve().parents[2]


def resources(product, manifest_url=""):
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,63}', product):
        raise ValueError('Invalid product ID')
    slug = product.lower().replace('_', '-').rstrip('-')
    legacy_slug = slug[:34].rstrip('-')
    suffix = hashlib.sha256(product.encode('ascii')).hexdigest()[:12]
    legacy_name = f'{legacy_slug}-{suffix}-updates'
    host = urlsplit(manifest_url).hostname or ''
    if re.fullmatch(re.escape(legacy_name) + r'\.[a-z0-9-]+\.workers\.dev', host):
        name = legacy_name
    else:
        if len(slug) > 55:
            raise ValueError('Product ID is too long for a short update resource name')
        name = f'{slug}-updates'
    return dict(worker=name, bucket=name)


def rate_limit_namespace(product):
    resources(product)
    return str(1000000 + int(hashlib.sha256(('rate-limit:' + product).encode('ascii')).hexdigest()[:12], 16))


def atomic_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + '.tmp')
    with temporary.open('w', encoding='utf-8', newline='\n') as stream:
        json.dump(value, stream, indent=2, ensure_ascii=True); stream.write('\n')
        stream.flush()
        import os
        os.fsync(stream.fileno())
    temporary.replace(path)


def signing_key(config, store):
    stored = store.get('signing-key')
    if not stored:
        if config['public_key_der_base64']:
            raise RuntimeError('Configured trust anchor has no local signing key; do not silently rotate it')
        key = rsa.generate_private_key(public_exponent=65537, key_size=3072)
        stored = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())
        store.put('signing-key', stored)
    key = serialization.load_pem_private_key(stored, password=None)
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    if config['public_key_der_base64'] and base64.b64decode(config['public_key_der_base64'], validate=True) != public:
        raise RuntimeError('Local signing key does not match the existing product trust anchor')
    return key, base64.b64encode(public).decode('ascii')


def deploy(root, current, *, account=None, source_expected=None, session_factory=CloudflareSession, store_factory=PublisherSecrets):
    root = Path(root); names = resources(current['product'], current['manifest_url']); store = store_factory(current['product'])
    key, public = signing_key(current, store)
    del key
    publisher_token = store.get('gateway-token')
    if not publisher_token:
        publisher_token = secrets.token_hex(32).encode('ascii'); store.put('gateway-token', publisher_token)
    owner = hashlib.sha256((current['product'] + '\n' + public).encode('ascii')).hexdigest()
    directory = root / 'build/update-channel' / names['worker']
    session = session_factory(root, account)
    prefix = '/accounts/' + session.account
    settings = session.api(prefix + '/workers/scripts/' + names['worker'] + '/settings', allow=(404,))
    if settings:
        bindings = {item['name']: item.get('text') for item in settings.get('bindings', []) if item.get('type') == 'plain_text'}
        if bindings.get('PRODUCT') != current['product'] or bindings.get('CHANNEL_OWNER') != owner or bindings.get('PUBLIC_KEY_BASE64') != public:
            raise RuntimeError('Existing Worker belongs to another product/signing identity; refused to overwrite')
    buckets = session.api(prefix + '/r2/buckets')
    bucket_exists = any(item['name'] == names['bucket'] for item in buckets['buckets'])
    if bucket_exists and not any(
        item.get('type') == 'r2_bucket' and item.get('name') == 'UPDATES'
        and item.get('bucket_name') == names['bucket']
        for item in (settings or {}).get('bindings', [])
    ):
        raise RuntimeError('R2 bucket name already exists without a verified product binding')
    subdomain = session.api(prefix + '/workers/subdomain')['subdomain']
    if not re.fullmatch('[a-z0-9-]+', subdomain):
        raise RuntimeError('Invalid workers.dev account subdomain')
    base_url = 'https://' + names['worker'] + '.' + subdomain + '.workers.dev'
    config = {'$schema': str(root / 'dev/update_channel/node_modules/wrangler/config-schema.json'),
        'name': names['worker'], 'account_id': session.account,
        'main': str(root / 'dev/update_channel/worker.ts'),
        'compatibility_date': datetime.now(timezone(timedelta(hours=8))).strftime('%Y-%m-%d'),
        'compatibility_flags': ['nodejs_compat'], 'workers_dev': True, 'preview_urls': False,
        'observability': {'enabled': True, 'head_sampling_rate': 1},
        'vars': {'PRODUCT': current['product'], 'CHANNEL_OWNER': owner, 'PUBLIC_KEY_BASE64': public,
                 'PROFILES': json.dumps(['win-x64', 'linux-x64'], separators=(',', ':'))},
        'secrets': {'required': ['PUBLISH_TOKEN']},
        'r2_buckets': [{'binding': 'UPDATES', 'bucket_name': names['bucket']}],
        'durable_objects': {'bindings': [{'name': 'RELEASE_COORDINATOR', 'class_name': 'ReleaseCoordinator'}]},
        'migrations': [{'tag': 'release-coordinator-v1', 'new_sqlite_classes': ['ReleaseCoordinator']}],
        'ratelimits': [{'name': 'UPDATE_CODE_ATTEMPTS', 'namespace_id': rate_limit_namespace(current['product']),
                        'simple': {'limit': 30, 'period': 60}}]}
    config_path = directory / 'wrangler.json'
    atomic_json(config_path, config)
    session.wrangler(['types', str(root / 'dev/update_channel/worker-configuration.d.ts')], config_path)
    session.wrangler(['deploy', '--dry-run', '--outdir', str(directory / 'dry-run')], config_path)
    subprocess.run([session.node, str(root / 'dev/update_channel/node_modules/typescript/lib/tsc.js'),
        '--noEmit', '--strict', '--skipLibCheck', '--resolveJsonModule', '--allowImportingTsExtensions', '--lib', 'es2022', '--target', 'es2022', '--module', 'esnext', '--moduleResolution', 'bundler',
        str(root / 'dev/update_channel/worker.ts')], cwd=root, check=True, env=session.environment)
    subprocess.run([session.node, '--test', str(root / 'dev/update_channel/worker.test.mjs')], cwd=root, check=True, env=session.environment)
    if not bucket_exists:
        session.wrangler(['r2', 'bucket', 'create', names['bucket']], config_path)
    # Provision the secret through stdin, never argv/config. A new Worker first
    # gets the same locked-down handler without the required-secret assertion;
    # only authenticated claiming/publication can initialize its private bucket.
    if not settings:
        bootstrap = dict(config); bootstrap.pop('secrets')
        bootstrap_path = directory / 'provisioning.json'; atomic_json(bootstrap_path, bootstrap)
        session.wrangler(['deploy'], bootstrap_path)
    session.wrangler(['secret', 'put', 'PUBLISH_TOKEN'], config_path, input_text=publisher_token.decode('ascii') + '\n')
    session.wrangler(['deploy'], config_path)
    session.gateway(base_url + '/admin/claim', publisher_token.decode('ascii'), {})
    with session.request(base_url + '/health') as response:
        health = json.loads(response.read(65537))
    if health.get('product') != current['product'] or health.get('owner') != owner or not health.get('claimed'):
        raise RuntimeError('Deployed channel ownership readback failed')
    expected = hashlib.sha256(base64.b64decode(public)).hexdigest()
    if health.get('publicKeySha256') != expected:
        raise RuntimeError('Deployed public trust anchor readback failed')
    updated = dict(current, manifest_url=base_url + '/manifest', public_key_der_base64=public)
    source = root / 'dev/config/application.json'
    if json.loads(source.read_text(encoding='utf-8')) != (source_expected if source_expected is not None else current):
        raise RuntimeError('Application configuration changed during deployment; source not overwritten')
    atomic_json(source, updated)
    report = dict(schema=1, product=current['product'], worker=names['worker'], bucket=names['bucket'],
                  account_id=session.account, url=base_url, owner=owner, public_key_sha256=expected,
                  download_urls={profile:base_url+'/download/'+profile for profile in ('win-x64','linux-x64')},
                  worker_source_sha256=hashlib.sha256((root / 'dev/update_channel/worker.ts').read_bytes()).hexdigest())
    atomic_json(directory / 'deployment.json', report)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true', help='Create/verify only this product channel; requires authorization')
    parser.add_argument('--account-id')
    parser.add_argument('--initialize', metavar='PRODUCT', help='Explicitly initialize a cloned template with a distinct product identity')
    args = parser.parse_args()
    current = json.loads((ROOT / 'dev/config/application.json').read_text(encoding='utf-8'))
    expected = dict(current)
    if args.initialize and args.initialize != current['product']:
        resources(args.initialize)
        current.update(product=args.initialize, manifest_url='', public_key_der_base64='')
    if not args.apply:
        print(json.dumps(dict(product=current['product'], **resources(current['product'], current['manifest_url']), mutation=False), indent=2)); return
    print(json.dumps(deploy(ROOT, current, account=args.account_id, source_expected=expected), indent=2))


if __name__ == '__main__':
    main()
