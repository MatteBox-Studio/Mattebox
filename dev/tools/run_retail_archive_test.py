"""Create disposable signed retail fixtures and run the native extractor contract."""
import base64
import json
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from build_update_package import build
from update_package_format import sign_manifest
import full_package_archive as retail


def main():
    with tempfile.TemporaryDirectory(prefix='frame-retail-test-') as directory:
        directory=Path(directory);profile='win-x64' if os.name=='nt' else 'linux-x64'
        root=directory/('sample-'+profile);(root/'runtime').mkdir(parents=True)
        executable='Sample'+('.exe' if os.name=='nt' else '')
        for name in (executable,'runtime/'+executable):
            target=root/name;target.write_bytes(b'invalid executable');target.chmod(0o755)
        (root/'runtime/space name.txt').write_bytes(b'signed data')
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        signed=directory/'full.zip';info=build(root,signed,'Sample',profile,'1.2-release',key)
        with zipfile.ZipFile(signed) as package:
            for name in ('runtime/update.manifest','runtime/update.signature'):(root/name).write_bytes(package.read(name))
        password=' leading "quote" \\ \u6d4b\u8bd5 '
        retail.create(root,directory/'retail.7z','Sample',profile,'1.2-release',password,key.public_key())
        retail.run_tool(['a',str(directory/'plain.7z'),root.name,'-t7z','-mx1'],cwd=root.parent)
        (root/'config').mkdir()
        (root/'config/settings.ini').write_bytes(b'private configuration')
        retail.run_tool(['a',str(directory/'portable.7z'),'.','-t7z','-mx1'],cwd=root)
        wrapper=directory/'unsafe';wrapper.mkdir()
        (wrapper/'extra.txt').write_bytes(b'not a signed root')
        retail.run_tool(['a',str(directory/'invalid.7z'),'.','-t7z','-mx1'],cwd=wrapper)
        public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
        b64=lambda value:base64.b64encode(value).decode('ascii')
        archive=directory/'retail.7z';prefix='full.'+profile+'.'
        fields=dict(format='1',product='Sample',version='1.2-release',release_id=info['release_id'])
        fields.update({prefix+'url':b64(b'https://updates.invalid/retail.7z'),prefix+'file_name':b64(b'retail.7z'),
            prefix+'size':str(archive.stat().st_size),prefix+'sha256':hashlib.sha256(archive.read_bytes()).hexdigest(),
            prefix+'target_version':b64(b'1.2-release'),prefix+'password_revision':b64(b'2-retail-test')})
        payload=''.join(name+'='+value+'\n' for name,value in fields.items()).encode('ascii')
        envelope=dict(schema=1,payload=b64(payload),signature=b64(sign_manifest(key,payload)))
        (directory/'manifest.json').write_text(json.dumps(envelope),encoding='utf-8')
        paired=dict(fields)
        for name,value in fields.items():
            if name.startswith(prefix):paired['retail.'+profile+'.'+name[len(prefix):]]=value
        paired.update({prefix+'url':b64(b'https://updates.invalid/native.zip'),prefix+'file_name':b64(b'native.zip'),
            prefix+'size':str(signed.stat().st_size),prefix+'sha256':hashlib.sha256(signed.read_bytes()).hexdigest(),
            prefix+'password_revision':b64(b'native-zip-1')})
        variants={}
        for name,changes in (('paired',{}),('foreign-target',{'retail.'+profile+'.target_version':b64(b'1.1-release')}),
                             ('invalid-revision',{'retail.'+profile+'.password_revision':b64(b'bad revision')})):
            values=dict(paired,**changes);data=''.join(name+'='+value+'\n' for name,value in values.items()).encode('ascii')
            variants[name]=dict(schema=1,payload=b64(data),signature=b64(sign_manifest(key,data)))
        fixture=directory/'fixture.json'
        fixture.write_text(json.dumps(dict(directory=str(directory),profile=profile,tool=str(retail.tool_path()),
            password=password,publicKey=base64.b64encode(public).decode('ascii'),variants=variants)),encoding='utf-8')
        command=sys.argv[1:]
        if len(command)==1:command+=['-o','-,txt']
        result=subprocess.run(command,env=dict(os.environ,FRAME_RETAIL_FIXTURE=str(fixture)))
        raise SystemExit(result.returncode)


if __name__=='__main__':main()
