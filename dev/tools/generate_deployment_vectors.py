"""Create disposable public-only installer vectors; never persist the test key."""
import base64
import hashlib
import json
from pathlib import Path
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from update_package_format import encode_manifest, sign_manifest

ROOT = Path(__file__).resolve().parents[2]


def main():
    target = ROOT / 'dev/tests/fixtures/update_deployment.json'
    if target.exists():
        raise SystemExit('Preserve existing deployment vectors')
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    encode = lambda data: base64.b64encode(data).decode('ascii')
    rows = []
    for profile in ('win-x64', 'linux-x64'):
        launcher = 'CRoundedFrame' + ('.exe' if profile.startswith('win-') else '')
        old = {launcher: b'old launcher', 'runtime/' + launcher: b'old application',
               'runtime/data.txt': b'local compatible data', 'runtime/old.txt': b'old obsolete'}
        new = {launcher: b'new launcher', 'runtime/' + launcher: b'new application',
               'runtime/data.txt': old['runtime/data.txt'], 'runtime/new.txt': b'new data'}
        def files(contents, patch=False):
            return [dict(path=path, size=len(body), sha256=hashlib.sha256(body).hexdigest(),
                         mode=493 if profile.startswith('linux-') and 'data' not in path and not path.endswith('.txt') else 420,
                         critical=path in (launcher, 'runtime/' + launcher),
                         apply=not patch or old.get(path) != body) for path, body in contents.items()]
        baseline = encode_manifest('CRoundedFrame', profile, '0.2-release', files(old))
        for kind in ('full', 'patch'):
            payload = encode_manifest('CRoundedFrame', profile, '0.3-release', files(new, kind == 'patch'),
                kind, hashlib.sha256(baseline).hexdigest() if kind == 'patch' else '',
                ['runtime/old.txt'] if kind == 'patch' else [])
            rows.append(dict(profile=profile, kind=kind, manifest=encode(payload), signature=encode(sign_manifest(key, payload)),
                             baseline=encode(baseline), baselineSignature=encode(sign_manifest(key, baseline)),
                             old={path: encode(body) for path, body in old.items()}, new={path: encode(body) for path, body in new.items()}))
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    target.write_text(json.dumps(dict(publicKeyDer=encode(public), cases=rows), indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
