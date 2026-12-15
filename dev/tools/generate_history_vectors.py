"""Public-only history fixtures; preserve the pinned upstream behavior baseline."""
import base64
import argparse
import hashlib
import json
from pathlib import Path
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from update_package_format import encode_manifest,release_identity,sign_manifest


def main():
    root=Path(__file__).resolve().parents[2]
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,default=root/'dev/tests/fixtures/update_history.json')
    parser.add_argument('--evolving-launcher',action='store_true')
    parser.add_argument('--legacy-first',action='store_true')
    parser.add_argument('--release-data',action='store_true')
    args=parser.parse_args();target=args.output
    if target.exists():raise SystemExit('Preserve existing history vectors')
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    b64=lambda value:base64.b64encode(value).decode('ascii')
    profiles={}
    for profile in ('win-x64','linux-x64'):
        executable='CRoundedFrame'+('.exe' if profile=='win-x64' else '')
        rows=[]
        for index,version in enumerate(('0.2-release','0.3-release','1.0-beta-1')):
            bodies={executable:b'stable root launcher','runtime/'+executable:b'application '+str(index).encode('ascii'),
                'runtime/data.txt':b'data '+str(index).encode('ascii'),'runtime/common.bin':b'common\n'*512}
            if args.evolving_launcher and index==2:bodies[executable]=b'new stable launcher'
            bodies['runtime/'+('old.txt' if index==0 else 'new.txt')]=b'extra '+str(index).encode('ascii')
            if args.release_data:
                bodies['runtime/defaults/demo.json']=json.dumps(dict(value=min(index,1)),sort_keys=True).encode('ascii')
                bodies['runtime/defaults/release-data.json']=json.dumps(dict(schema=1,product='CRoundedFrame',entries=[
                    dict(target='config/demo.json',source='runtime/defaults/demo.json',
                         policy='follow-defaults' if index==0 else 'replace-once',revision='' if index==0 else 'demo-1')]),sort_keys=True).encode('ascii')
            files=[dict(path=path,size=len(body),sha256=hashlib.sha256(body).hexdigest(),
                mode=0o755 if path.endswith(executable) else 0o644,critical=path.endswith(executable),apply=True)
                for path,body in bodies.items()]
            manifest=encode_manifest('CRoundedFrame',profile,version,files,history=False)
            if not args.legacy_first or index:
                manifest+=b'snapshot_id_format=readable-v1\nsnapshot_index_format=short-v1\nsnapshot_storage_format=delta-v1\n'
            rows.append(dict(version=version,releaseId=release_identity('CRoundedFrame',profile,version,files),
                manifest=b64(manifest),signature=b64(sign_manifest(key,manifest)),
                files={path:b64(body) for path,body in bodies.items()}))
        profiles[profile]=rows
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    target.write_text(json.dumps(dict(publicKeyDer=b64(public),profiles=profiles),indent=2)+'\n',encoding='utf-8')


if __name__=='__main__':main()
