"""Encrypted retail -> production preflight -> real owned exit/replacement."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from build_update_package import build
import full_package_archive as retail
from update_package_format import sign_manifest


def run(parent,worker,portable=False):
    profile='win-x64' if os.name=='nt' else 'linux-x64'
    executable='CRoundedFrame'+('.exe' if os.name=='nt' else '')
    key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    b64=lambda value:base64.b64encode(value).decode('ascii')
    password=' private "quote" \\ \u6d4b\u8bd5 '
    with tempfile.TemporaryDirectory(prefix='frame-retail-handoff-') as temporary:
        directory=Path(temporary)
        old=directory/'old';(old/'runtime').mkdir(parents=True)
        for name in (executable,'runtime/'+executable):shutil.copy2(worker,old/name)
        (old/'runtime/data.txt').write_bytes(b'old data')
        (old/'runtime/obsolete.txt').write_bytes(b'remove')
        new=directory/('croundedframe-'+profile);shutil.copytree(old,new)
        (new/'runtime/data.txt').write_bytes(b'new data')
        (new/'runtime/obsolete.txt').unlink()
        (new/'runtime/new.txt').write_bytes(b'new file')
        # The production process barrier accepts only the actual installed
        # runtime path. Run the parent there, never weaken its ownership check.
        shutil.copy2(parent,old/'runtime'/executable)
        if os.name=='nt':
            for library in parent.parent.glob('*.dll'):shutil.copy2(library,old/'runtime'/library.name)
        versions={}
        for tree,version in ((old,'0.2-release'),(new,'1.0-release')):
            archive=directory/(tree.name+'.zip')
            versions['old' if tree==old else 'new']=build(tree,archive,'CRoundedFrame',profile,version,key,
                baselines=(directory/'old.zip',) if portable and tree==new else ())
            with zipfile.ZipFile(archive) as package:
                for name in ('runtime/update.manifest','runtime/update.signature'):
                    (tree/name).write_bytes(package.read(name))
        encrypted=directory/'retail.7z'
        if portable:
            (new/'config').mkdir()
            (new/'config/settings.ini').write_bytes(b'do not replace live settings')
            retail.run_tool(['a',str(encrypted),'.','-t7z','-mx1','-mhe=on'],cwd=new,password=password)
        else:
            retail.create(new,encrypted,'CRoundedFrame',profile,'1.0-release',password,key.public_key())
        prefix='full.'+profile+'.'
        fields=dict(format='1',product='CRoundedFrame',version='1.0-release',release_id=versions['new']['release_id'])
        fields.update({prefix+'url':b64(b'https://updates.invalid/retail.7z'),
            prefix+'file_name':b64(b'retail.7z'),prefix+'size':str(encrypted.stat().st_size),
            prefix+'sha256':hashlib.sha256(encrypted.read_bytes()).hexdigest(),
            prefix+'target_version':b64(b'1.0-release'),prefix+'password_revision':b64(b'2-test')})
        payload=''.join(name+'='+value+'\n' for name,value in fields.items()).encode('ascii')
        manifest=directory/'manifest.json'
        manifest.write_text(json.dumps(dict(schema=1,payload=b64(payload),signature=b64(sign_manifest(key,payload)))),encoding='utf-8')
        root=directory/'owned space-\u6d4b\u8bd5';shutil.copytree(old,root)
        # Every signed offline format must repair the installed updater itself.
        # The marker makes the old launcher reject apply-job while the signed
        # package launcher remains healthy; selecting the old worker therefore
        # fails this complete replacement transaction.
        with (root/executable).open('ab') as stream:stream.write(b'CRF_TEST_STALE_INSTALLED_UPDATER_V1')
        (root/'config').mkdir();(root/'config/probe-public-key.der').write_bytes(public)
        (root/'config/settings.ini').write_bytes(b'keep user settings')
        subprocess.run([str(worker),'--history-mark',str(root)],check=True,capture_output=True,timeout=15)
        command=[str(root/'runtime'/executable),str(root),str(manifest),str(encrypted),str(retail.tool_path()),'apply']
        for secret,code,mode in ((b'',6,'apply'),(b'wrong',7,'apply'),(password.encode('utf-8'),8,'cancel')):
            command[-1]=('portable-' if portable else '')+mode
            result=subprocess.run(command,input=secret,capture_output=True,timeout=60)
            assert result.returncode==code,(code,result.returncode,result.stderr)
            assert (root/'runtime/data.txt').read_bytes()==b'old data'
            assert not (root/'config/restarted.txt').exists()
            assert encrypted.is_file()
            jobs=root/'config/runtime/updates/jobs'
            assert not jobs.exists() or not list(jobs.iterdir())
        command[-1]='portable-apply' if portable else 'apply'
        result=subprocess.run(command,input=password.encode('utf-8'),capture_output=True,timeout=60)
        assert result.returncode==0,(result.returncode,result.stderr)
        deadline=time.monotonic()+30
        while not (root/'config/restarted.txt').exists() and time.monotonic()<deadline:time.sleep(.02)
        outcomes={str(path.relative_to(root)):path.read_bytes()[:1024]
            for path in (root/'config/runtime/updates/jobs').glob('*/result')}
        assert (root/'config/restarted.txt').is_file(),outcomes
        assert (root/'runtime/data.txt').read_bytes()==b'new data'
        assert (root/'runtime/new.txt').read_bytes()==b'new file'
        assert not (root/'runtime/obsolete.txt').exists()
        assert (root/'config/settings.ini').read_bytes()==b'keep user settings'
        records=list((root/'config/runtime/updates/jobs').glob('*/result'))
        assert len(records)==1 and records[0].read_bytes().startswith(b'applied\n')
        # Protect the complete old public version before hosting preparation at
        # the exact owned runtime path. File replacement must be atomic because
        # snapshots may share immutable program inodes with the active version.
        subprocess.run([str(worker),'--history-save',str(root)],check=True,capture_output=True,timeout=30)
        versions=subprocess.run([str(worker),'--history-list',str(root)],check=True,capture_output=True,timeout=15).stdout.decode('utf-8').splitlines()
        assert len(versions)==1,versions
        temporary_parent=root/'runtime'/'next-parent'
        shutil.copy2(parent,temporary_parent);os.replace(temporary_parent,root/'runtime'/executable)
        if os.name=='nt':
            for library in parent.parent.glob('*.dll'):shutil.copy2(library,root/'runtime'/library.name)
        (root/'config/restarted.txt').unlink()
        result=subprocess.run([str(root/'runtime'/executable),'--history',str(root),versions[0]],capture_output=True,timeout=60)
        assert result.returncode==0,(result.returncode,result.stderr)
        deadline=time.monotonic()+30
        while not (root/'config/restarted.txt').exists() and time.monotonic()<deadline:time.sleep(.02)
        assert (root/'config/restarted.txt').is_file()
        assert (root/'runtime/data.txt').read_bytes()==b'old data'
        assert (root/'runtime/obsolete.txt').is_file()
        assert not (root/'runtime/new.txt').exists()
        assert (root/executable).read_bytes()==worker.read_bytes()
        assert (root/'config/settings.ini').read_bytes()==b'keep user settings'
        for path in (root/'config/runtime/updates').rglob('*'):
            if path.is_file() and path.stat().st_size<1024*1024:
                assert password.encode('utf-8') not in path.read_bytes()
        print(profile,'portable 7z' if portable else 'encrypted double-7z', 'password retry/cancel, major update, real history switch/relaunch, stable launcher and settings preservation passed',flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parent',type=Path,required=True)
    parser.add_argument('--worker',type=Path,required=True)
    args=parser.parse_args();run(args.parent.resolve(),args.worker.resolve());run(args.parent.resolve(),args.worker.resolve(),portable=True)
