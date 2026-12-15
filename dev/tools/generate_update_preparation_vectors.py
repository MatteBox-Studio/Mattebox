"""Additive preflight-failure vectors; the disposable signing key is never saved."""
import base64
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from build_update_package import build
from update_package_format import sign_manifest


def generate(identity=False,alias=False):
    name='update_preparation_identity_alias.json' if alias else ('update_preparation_identity.json' if identity else 'update_preparation.json')
    output=Path(__file__).resolve().parents[1]/'tests/fixtures'/name
    if output.exists():raise SystemExit('Preserve existing preparation vectors')
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    b64=lambda value:base64.b64encode(value).decode('ascii')
    cases=[]
    with tempfile.TemporaryDirectory() as directory:
        for profile in ('win-x64','linux-x64'):
            root=Path(directory)/profile;(root/'runtime').mkdir(parents=True)
            executable='CRoundedFrame'+('.exe' if profile.startswith('win-') else '')
            for path in (root/executable,root/'runtime'/executable):path.write_bytes(b'\0invalid updater image')
            archive=Path(directory)/(profile+'.zip')
            info=build(root,archive,'CRoundedFrame',profile,'0.3-release',key)
            body=archive.read_bytes();prefix='asset.'+profile+'.'
            fields=dict(format='1',product='CRoundedFrame',version='0.3-release',release_id=info['release_id'])
            fields.update({prefix+'url':b64(b'https://updates.invalid/preparation.zip'),prefix+'file_name':b64(b'preparation.zip'),
                prefix+'size':str(len(body)),prefix+'sha256':hashlib.sha256(body).hexdigest(),prefix+'base_version':b64(b'*')})
            payload=''.join(name+'='+value+'\n' for name,value in fields.items()).encode('ascii')
            variants=[('matching',fields)]
            if identity or alias:
                mismatch=dict(fields,release_id='b'*64)
                legacy=dict(fields);legacy.pop('release_id')
                bridge=dict(fields,version='0.4-release',release_id='b'*64)
                bridge[prefix+'minimum_version']=b64(b'0.3-release')
                full='full.'+profile+'.'
                bridge.update({full+name[len(prefix):]:value for name,value in fields.items() if name.startswith(prefix) and not name.endswith('base_version')})
                bridge[full+'target_version']=b64(b'0.3-release')
                bridge[full+'password_revision']=b64(b'1')
                current_full=dict(bridge,version='0.3-release')
                variants += [('mismatched',mismatch),('legacy',legacy),('bridge',bridge),('current-full-mismatched',current_full)]
                if alias:variants=[('alias-full-mismatched',dict(current_full,version='0.3.0-release'))]
            for name,variant in variants:
                payload=''.join(name+'='+value+'\n' for name,value in variant.items()).encode('ascii')
                cases.append(dict(name=name,profile=profile,archive=b64(body),envelope=dict(schema=1,payload=b64(payload),signature=b64(sign_manifest(key,payload)))))
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    output.write_text(json.dumps(dict(publicKeyDer=b64(public),cases=cases),indent=2)+'\n',encoding='utf-8')


if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--identity',action='store_true');parser.add_argument('--identity-alias',action='store_true')
    args=parser.parse_args();generate(args.identity,args.identity_alias)
