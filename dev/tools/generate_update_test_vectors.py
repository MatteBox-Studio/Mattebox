"""Create offline public-only RSA fixtures. The throwaway private key never leaves memory."""
import base64
import json
import argparse
import hashlib
from pathlib import Path
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--client', action='store_true')
    parser.add_argument('--package', action='store_true')
    parser.add_argument('--exact-bases',action='store_true')
    args = parser.parse_args()
    if args.exact_bases:
        exact_base_fixture();return
    if args.package:
        package_fixture()
        return
    if args.client:
        client_fixture()
        return
    path = ROOT / 'dev/tests/fixtures/update_protocol.json'
    if path.exists():
        raise SystemExit('Preserve the existing public test vectors')
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    encode = lambda value: base64.b64encode(value.encode()).decode()
    context = {'currentVersion': '3.0-beta-1', 'currentReleaseId': 'a' * 64, 'profile': 'win-x64'}
    prefix = 'asset.win-x64.'
    def asset(fields, name, target=None, base=None):
        values = {'url': encode('https://updates.invalid/update.7z'), 'size': '1234',
                  'sha256': 'c' * 64, 'file_name': encode('update.7z')}
        if target:
            values.update(target_version=encode(target), password_revision=encode('1'))
        if base:
            values['base_version'] = encode(base)
        fields.update({name + suffix: value for suffix, value in values.items()})
    def release(version='3.1-release', identity='b' * 64):
        fields = {'format': '1', 'version': version, 'release_id': identity, 'notes': encode('New functionality\n- Resume and verify')}
        asset(fields, prefix, base='*')
        return fields
    cases = []
    def add(name, fields, kind=None, valid=True, ctx=None, extra=''):
        payload = ('\n'.join(name + '=' + value for name, value in fields.items()) + '\n' + extra).encode()
        envelope = {'schema': 1, 'payload': base64.b64encode(payload).decode(),
                    'signature': base64.b64encode(key.sign(payload, padding.PKCS1v15(), hashes.SHA256())).decode()}
        cases.append({'name': name, 'context': ctx or context, 'valid': valid, 'kind': kind, 'envelope': envelope})
    add('cumulative', release(), 2)
    fields = release('4.0-release'); asset(fields, prefix + 'from.3.0-beta-1.', base='3.0-beta-1')
    add('exact-across-major', fields, 1)
    fields = release('4.0-release'); asset(fields, 'full.win-x64.', target='4.0-release')
    add('full-across-major', fields, 3)
    fields = release(); fields[prefix + 'minimum_version'] = encode('3.0-release'); asset(fields, 'full.win-x64.', target='3.0-release')
    add('baseline-full-bridge', fields, 3)
    add('same-version-new-identity', release('3.0-beta-1'), 2)
    add('same-version-same-identity', release('3.0-beta-1', 'a' * 64), 0)
    add('older-release-does-not-update', release('2.9-release'), 0)
    fields = release(); fields[prefix + 'minimum_version'] = encode('4.0-release')
    add('invalid-minimum', fields, valid=False)
    for name, suffix, value in [('digest', 'sha256', 'z' * 64), ('size', 'size', '999999999999999999999999'),
                                 ('http', 'url', encode('http://updates.invalid/update.7z')),
                                 ('fragment', 'url', encode('https://updates.invalid/update.7z#x')),
                                 ('credentials', 'url', encode('https://user:password@updates.invalid/update.7z'))]:
        fields = release(); fields[prefix + suffix] = value
        add('reject-' + name, fields, valid=False)
    fields = release(); asset(fields, prefix + 'from.3.0-beta-1.', base='2.0-release')
    add('bad-exact-does-not-fall-through', fields, valid=False)
    add('duplicate-field', release(), valid=False, extra='version=3.2-release\n')
    add('invalid-version', release('nightly'), valid=False)
    fields = release(); fields['asset.linux-x64.sha256'] = 'unrelated'
    add('platform-isolation', fields, 2)
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps({'publicKeyDer': base64.b64encode(public).decode(), 'cases': cases}, indent=2) + '\n', encoding='utf-8')


def exact_base_fixture():
    path=ROOT/'dev/tests/fixtures/update_exact_bases.json'
    if path.exists():raise SystemExit('Preserve existing exact-base vectors')
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048);cases=[]
    encode=lambda value:base64.b64encode(value.encode()).decode('ascii')
    for profile in ('win-x64','linux-x64'):
        context=dict(currentVersion='1.1-beta-1',currentReleaseId='a'*64,profile=profile)
        prefix='asset.'+profile+'.';exact=prefix+'from.1.1-beta-1.'
        def asset(fields,name,filename,base='',target=''):
            values=dict(url=encode('https://updates.invalid/'+filename),size='1234',sha256='c'*64,
                file_name=encode(filename),base_version=encode(base))
            if target:values.update(target_version=encode(target),password_revision=encode('1'))
            fields.update({name+suffix:value for suffix,value in values.items()})
        def release(proof='a'*64,version='1.2-release'):
            fields=dict(format='1',version=version,release_id='b'*64,notes=encode('Resume and verify'))
            asset(fields,prefix,'cumulative.zip','*');asset(fields,exact,'exact.zip','1.1-beta-1')
            fields[exact+'base_release_id']=proof;return fields
        def add(name,fields,kind,valid=True,ctx=None,filename=''):
            payload=''.join(name+'='+value+'\n' for name,value in fields.items()).encode()
            envelope=dict(schema=1,payload=base64.b64encode(payload).decode(),
                signature=base64.b64encode(key.sign(payload,padding.PKCS1v15(),hashes.SHA256())).decode())
            cases.append(dict(name=profile+'-'+name,context=ctx or context,envelope=envelope,valid=valid,kind=kind,filename=filename))
        add('matching-content',release(),1)
        add('different-content',release('e'*64),2)
        add('unknown-content',release(),2,ctx=dict(context,currentReleaseId=''))
        fields=release();fields.pop(exact+'base_release_id');add('legacy-exact',fields,1)
        add('malformed-proof',release('bad'),0,False)
        fields=release('e'*64);fields[exact+'sha256']='z'*64;add('bad-exact-never-falls-through',fields,0,False)
        fields=release('e'*64);fields[exact+'url']=encode('http://updates.invalid/exact.zip');add('bad-url-never-falls-through',fields,0,False)
        fields=release('e'*64);fields[prefix+'sha256']='z'*64;add('bad-fallback-is-rejected',fields,0,False)
        fields=release('e'*64,'2.0-release');asset(fields,'full.'+profile+'.','full.zip',target='2.0-release')
        asset(fields,'retail.'+profile+'.','retail.7z',target='2.0-release')
        add('cross-major-retail-fallback',fields,3,filename='retail.7z')
        fields=release();fields['asset.unrelated.from.1.1-beta-1.base_release_id']='bad';add('platform-isolation',fields,1)
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    path.write_text(json.dumps(dict(publicKeyDer=base64.b64encode(public).decode(),cases=cases),indent=2)+'\n',encoding='utf-8')


def client_fixture():
    path = ROOT / 'dev/tests/fixtures/update_client.json'
    if path.exists():
        raise SystemExit('Preserve the existing public client vectors')
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    body = b'x' * (1024 * 1024 + 7)
    encode = lambda value: base64.b64encode(value.encode()).decode()
    fields = {'format': '1', 'version': '0.3-release', 'release_id': 'b' * 64,
              'notes': encode('New functionality\n- Resume and verify')}
    for profile in ('win-x64', 'linux-x64'):
        for name, value in {'url': encode('https://updates.invalid/update.7z'),
                            'size': str(len(body)), 'sha256': hashlib.sha256(body).hexdigest(),
                            'file_name': encode('update.7z'), 'base_version': encode('*')}.items():
            fields['asset.' + profile + '.' + name] = value
    payload = ('\n'.join(name + '=' + value for name, value in fields.items()) + '\n').encode()
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    envelope = {'schema': 1, 'payload': base64.b64encode(payload).decode(),
                'signature': base64.b64encode(key.sign(payload, padding.PKCS1v15(), hashes.SHA256())).decode()}
    path.write_text(json.dumps({'publicKeyDer': base64.b64encode(public).decode(), 'envelope': envelope}, indent=2) + '\n', encoding='utf-8')


def package_fixture():
    path = ROOT / 'dev/tests/fixtures/update_package.json'
    if path.exists():
        raise SystemExit('Preserve the existing public package vectors')
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    cases = []
    encode = lambda value: base64.b64encode(value.encode()).decode()
    def add(name, fields, profile, valid=True, extra=''):
        payload = ('\n'.join(name + '=' + str(value) for name, value in fields.items()) + '\n' + extra).encode()
        cases.append({'name': name, 'profile': profile, 'valid': valid,
                      'manifest': base64.b64encode(payload).decode(),
                      'signature': base64.b64encode(key.sign(payload, padding.PKCS1v15(), hashes.SHA256())).decode()})
    for profile in ('win-x64', 'linux-x64'):
        executable = 'CRoundedFrame' + ('.exe' if profile.startswith('win-') else '')
        fields = {'format': 1, 'product': 'CRoundedFrame', 'profile': profile,
                  'version': '0.3-release', 'kind': 'full', 'base_id': '', 'file_count': 3, 'delete_count': 0}
        for index, (relative, content, critical) in enumerate([(executable, 'launcher', 1),
                ('runtime/' + executable, 'application', 1), ('runtime/data.txt', 'data', 0)]):
            prefix = f'file.{index}.'
            for name, value in {'path': encode(relative), 'size': len(content),
                                'sha256': hashlib.sha256(content.encode()).hexdigest(),
                                'mode': 493 if critical and profile.startswith('linux-') else 420,
                                'apply': 1, 'critical': critical}.items():
                fields[prefix + name] = value
        add('full', fields, profile)
        patch = dict(fields, kind='patch', base_id='a' * 64, delete_count=1)
        patch.update({'file.0.apply': 0, 'file.2.apply': 0, 'delete.0': encode('runtime/old.txt')})
        add('patch', patch, profile)
        invalid = [
            ('outside-runtime', 'file.2.path', encode('config/settings.ini')),
            ('traversal', 'file.2.path', encode('runtime/../outside')),
            ('backslash', 'file.2.path', encode('runtime\\outside')),
            ('alternate-stream', 'file.2.path', encode('runtime/data:stream')),
            ('device', 'file.2.path', encode('runtime/CON.txt')),
            ('trailing-dot', 'file.2.path', encode('runtime/data.')),
            ('wrong-product', 'product', 'AnotherProduct'),
            ('bad-size', 'file.2.size', '18446744073709551616'),
            ('bad-hash', 'file.2.sha256', 'z' * 64),
            ('full-omitted-file', 'file.2.apply', 0),
            ('missing-critical-entry', 'file.0.critical', 0),
        ]
        for name, field, value in invalid:
            changed = dict(fields); changed[field] = value
            add(name, changed, profile, False)
        changed = dict(patch); changed['delete.0'] = encode('runtime')
        add('delete-runtime-root', changed, profile, False)
        changed = dict(patch); changed['file.2.path'] = encode('runtime/a/kept.txt'); changed['delete.0'] = encode('runtime/a')
        add('delete-ancestor', changed, profile, False)
        add('duplicate-field', fields, profile, False, 'version=0.4-release\n')
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    path.write_text(json.dumps({'publicKeyDer': base64.b64encode(public).decode(), 'cases': cases}, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
