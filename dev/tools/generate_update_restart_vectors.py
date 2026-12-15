"""Generate additive restart-decision fixtures with a disposable signing key."""
import base64
import hashlib
import json
from pathlib import Path
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from update_package_format import sign_manifest, encode_manifest


def generate():
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    b64 = lambda value: base64.b64encode(value).decode('ascii')
    values = {}
    for name, content in [('local', b'original package'), ('latest', b'replacement package')]:
        fields = dict(format='1', version='0.3-beta-10', release_id=hashlib.sha256(content).hexdigest())
        for profile in ('win-x64', 'linux-x64'):
            prefix = 'asset.' + profile + '.'
            fields.update({prefix + 'url': b64(('https://updates.invalid/' + name + '.zip').encode()),
                           prefix + 'file_name': b64((name + '.zip').encode()),
                           prefix + 'size': str(len(content)), prefix + 'sha256': hashlib.sha256(content).hexdigest(),
                           prefix + 'base_version': b64(b'*')})
        payload = ''.join(name + '=' + value + '\n' for name, value in fields.items()).encode()
        values[name] = dict(body=b64(content), envelope=dict(schema=1, payload=b64(payload), signature=b64(sign_manifest(key, payload))))
    values['publicKeyDer'] = b64(key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo))
    values['installed']={}
    for profile in ('win-x64','linux-x64'):
        executable='CRoundedFrame'+('.exe' if profile.startswith('win-') else '')
        files=[dict(path=path,size=16,sha256=hashlib.sha256(b'baseline content').hexdigest(),
                    mode=0o644 if profile.startswith('win-') else 0o755,critical=True,apply=True)
               for path in (executable,'runtime/'+executable)]
        payload=encode_manifest('CRoundedFrame',profile,'0.3-beta-10',files)
        values['installed'][profile]=dict(manifest=b64(payload),signature=b64(sign_manifest(key,payload)))
    path = Path(__file__).resolve().parents[1] / 'tests/fixtures/update_restart.json'
    path.write_text(json.dumps(values, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    generate()
