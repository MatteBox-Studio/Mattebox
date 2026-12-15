"""Real owned-parent exit and native worker replacement with disposable keys."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from build_update_package import build
from update_package_format import sign_manifest
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from helpers.launcher_move_loop import observe_install_during_move


def run(probe,legacy_probe=None):
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    profile = 'win-x64' if sys.platform == 'win32' else 'linux-x64'
    executable = 'CRoundedFrame' + ('.exe' if sys.platform == 'win32' else '')
    with tempfile.TemporaryDirectory(prefix='frame-update-owned-') as directory:
        base = Path(directory)
        old, new = base / 'old', base / 'new'
        (old / 'runtime').mkdir(parents=True)
        # Shipping packages carry a separate Shell icon. Preserve that layout so
        # the desktop never needs to map the executable being replaced for icons.
        (old / 'runtime/branding').mkdir()
        shutil.copy2(Path(__file__).resolve().parents[2]/'ui_runtime/resources/branding/application.ico',
                     old / 'runtime/branding/application.ico')
        for path in (old / executable, old / 'runtime' / executable):
            shutil.copy2(probe, path)
        (old / 'runtime/old.txt').write_bytes(b'obsolete')
        (old / 'runtime/data.txt').write_bytes(b'old data')
        shutil.copytree(old, new)
        (new / 'runtime/old.txt').unlink()
        (new / 'runtime/data.txt').write_bytes(b'new data')
        (new / 'runtime/new.txt').write_bytes(b'new file')
        baseline = base / 'baseline.zip'
        compact_origin=base/'compact-origin.json'
        build(old, baseline, 'CRoundedFrame', profile, '0.2-release', key,baseline_output=compact_origin)
        intermediate=base/'intermediate';shutil.copytree(old,intermediate)
        (intermediate/'runtime/data.txt').write_bytes(b'intermediate data')
        (intermediate/'runtime/transient.txt').write_bytes(b'intermediate only')
        intermediate_package=base/'intermediate.zip';compact_latest=base/'compact-latest.json'
        build(intermediate,intermediate_package,'CRoundedFrame',profile,'0.2.1-release',key,
            cumulative_baseline=compact_origin.read_bytes(),baseline_output=compact_latest)
        with zipfile.ZipFile(intermediate_package) as archive:
            for name in ('runtime/update.manifest','runtime/update.signature'):
                (intermediate/name).write_bytes(archive.read(name))
        older = base / 'older.zip'
        build(old, older, 'CRoundedFrame', profile, '0.1-release', key)
        packages = []
        for kind, sources, version in [('full', [], '0.3-release'),
                                       ('patch', [baseline], '0.3-release'),
                                       ('cumulative', [older, baseline], '0.3-release'),
                                       ('same-version', [baseline], '0.2-release')]:
            archive = base / (kind + '.zip')
            info = build(new, archive, 'CRoundedFrame', profile, version, key, sources)
            packages.append((kind, archive, info))
        compact_package=base/'compact.zip'
        compact_info=build(new,compact_package,'CRoundedFrame',profile,'0.3-release',key,
            cumulative_baseline=compact_latest.read_bytes())
        packages.extend((kind,compact_package,compact_info) for kind in ('compact-origin','compact-intermediate'))
        with zipfile.ZipFile(baseline) as archive:
            for name in ('runtime/update.manifest', 'runtime/update.signature'):
                (old / name).write_bytes(archive.read(name))
        for kind, archive, info in packages:
            root = base / ('owned space-\u6d4b\u8bd5-' + kind)
            shutil.copytree(intermediate if kind=='compact-intermediate' else old, root)
            (root / 'config').mkdir()
            (root / 'config/probe-public-key.der').write_bytes(public)
            (root / 'config/settings.ini').write_bytes(b'keep user config')
            job = uuid.uuid4().hex
            subprocess.run([str(probe), '--prepare', str(root), job, str(archive)], check=True, timeout=30)
            env = os.environ.copy()
            if kind == 'full':
                env['FRAME_TEST_LEGACY_EXIT'] = '1'
            result = subprocess.run([str(root / 'runtime' / executable), '--handoff', str(root), job, info['manifest_id']],
                                    capture_output=True, timeout=30, env=env)
            if result.returncode:
                record = root / 'config/runtime/updates/jobs' / job / 'result'
                raise AssertionError((kind, result.returncode, result.stderr, record.read_bytes() if record.exists() else b'no result'))
            deadline = time.monotonic() + 30
            marker = root / 'config/restarted.txt'
            while not marker.exists() and time.monotonic() < deadline:
                time.sleep(0.02)  # Test observation only; production waits on OS handles/pidfds.
            record = root / 'config/runtime/updates/jobs' / job / 'result'
            assert marker.exists(), (kind, record.read_bytes() if record.exists() else b'no result')
            assert record.read_bytes().startswith(b'applied\n'), record.read_bytes()
            assert (root / 'runtime/data.txt').read_bytes() == b'new data'
            assert (root / 'runtime/new.txt').read_bytes() == b'new file'
            assert not (root / 'runtime/old.txt').exists()
            assert not (root / 'runtime/transient.txt').exists()
            assert (root / 'config/settings.ini').read_bytes() == b'keep user config'
            print(profile, kind, 'owned-parent handoff, replacement and relaunch passed', flush=True)
        if sys.platform == 'win32':
            root=base/'owned-native-move-loop';shutil.copytree(old,root)
            (root/'config').mkdir();(root/'config/probe-public-key.der').write_bytes(public)
            job=uuid.uuid4().hex;archive,info=packages[0][1:]
            subprocess.run([str(probe),'--prepare',str(root),job,str(archive)],check=True,timeout=30)
            job_root=root/'config/runtime/updates/jobs'/job
            (job_root/'presentation').write_bytes(b'1\n')
            worker=job_root/'worker.exe';journal=root/'config/runtime/updates/transaction/journal'
            def committed():
                # A fast normal relaunch may already have retired its committed
                # journal. The durable terminal receipt is the same commit proof.
                try:return ((journal.exists() and journal.read_bytes().startswith(b'1 1 ')) or
                            (job_root/'result').read_bytes().startswith(b'applied\n')) and (root/'runtime/data.txt').read_bytes()==b'new data' and (root/'config/restarted.txt').exists()
                except OSError:return False
            parent=subprocess.Popen([str(root/'runtime'/executable),'--handoff-hold',str(root),job,info['manifest_id']],
                                    stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
            try:
                assert parent.stdout.readline().strip()==b'READY', 'The owned updater did not acknowledge its waiting-parent phase'
                try:
                    observe_install_during_move(parent,worker,committed)
                except BaseException:
                    for name in ('result','authorize','presentation'):
                        path=job_root/name
                        print('move-loop diagnostic',name,path.read_bytes().strip() if path.exists() else b'missing',flush=True)
                    print('move-loop diagnostic journal',journal.read_bytes()[:256] if journal.exists() else b'missing',flush=True)
                    print('move-loop diagnostic new-data',(root/'runtime/data.txt').read_bytes(),flush=True)
                    raise
            finally:
                if parent.poll() is None:
                    parent.stdin.write(b'exit\n');parent.stdin.flush();parent.wait(timeout=15)
                parent.communicate(timeout=15)
            deadline=time.monotonic()+15
            while not (root/'config/restarted.txt').exists() and time.monotonic()<deadline:time.sleep(.02)
            assert (root/'config/restarted.txt').exists()
            assert (job_root/'result').read_bytes().startswith(b'applied\n')
            print(profile,'production parent-exit barrier and installation commit advance inside owned native move loop',flush=True)
        third=base/'third';shutil.copytree(new,third)
        (third/'runtime/data.txt').write_bytes(b'third data')
        (third/'runtime/third.txt').write_bytes(b'third file')
        third_patch=base/'third-exact.zip'
        third_info=build(third,third_patch,'CRoundedFrame',profile,'0.4-release',key,[packages[0][1]])
        wrong_base=base/'wrong-canonical-base.zip'
        with zipfile.ZipFile(third_patch) as source,zipfile.ZipFile(wrong_base,'w') as target:
            fields=dict(line.split('=',1) for line in source.read('runtime/update.manifest').decode().splitlines())
            fields['base_release_id']='0'*64
            raw=''.join(name+'='+value+'\n' for name,value in fields.items()).encode()
            for name in source.namelist():
                target.writestr(name,raw if name=='runtime/update.manifest' else sign_manifest(key,raw)
                    if name=='runtime/update.signature' else source.read(name))
        def deploy(root,archive,info,expected=b'applied\n'):
            marker=root/'config/restarted.txt';marker.unlink(missing_ok=True);job=uuid.uuid4().hex
            subprocess.run([str(probe),'--prepare',str(root),job,str(archive)],check=True,timeout=30)
            subprocess.run([str(root/'runtime'/executable),'--handoff',str(root),job,info['manifest_id']],check=True,timeout=30)
            deadline=time.monotonic()+30
            while not marker.exists() and time.monotonic()<deadline:time.sleep(.02)
            record=root/'config/runtime/updates/jobs'/job/'result'
            assert marker.exists(),'application was not relaunched'
            assert record.read_bytes().startswith(expected),record.read_bytes().rstrip(b' \n')
        for origin in ('full','patch'):
            root=base/('continuous-'+origin);shutil.copytree(old,root)
            (root/'config').mkdir();(root/'config/probe-public-key.der').write_bytes(public)
            (root/'config/settings.ini').write_bytes(b'keep user config')
            second=packages[0] if origin=='full' else packages[1]
            for label,archive,info in (second,('next-exact',third_patch,third_info)):
                if label=='next-exact':
                    import hashlib
                    deploy(root,wrong_base,dict(manifest_id=hashlib.sha256(raw).hexdigest()),b'failed\n')
                    assert (root/'runtime/data.txt').read_bytes()==b'new data'
                deploy(root,archive,info)
            assert (root/'runtime/data.txt').read_bytes()==b'third data'
            assert (root/'runtime/third.txt').read_bytes()==b'third file'
            assert (root/'config/settings.ini').read_bytes()==b'keep user config'
            print(profile,origin,'then exact update preserves program identity across transport manifests',flush=True)
        if legacy_probe:
            legacy=base/'legacy-source';shutil.copytree(old,legacy)
            for name in (executable,'runtime/'+executable):shutil.copy2(legacy_probe,legacy/name)
            legacy_full=base/'legacy-full.zip';build(legacy,legacy_full,'CRoundedFrame',profile,'0.2-release',key)
            legacy_second=base/'legacy-second';shutil.copytree(legacy,legacy_second)
            (legacy_second/'runtime/data.txt').write_bytes(b'new data')
            second_full=base/'legacy-second-full.zip';build(legacy_second,second_full,'CRoundedFrame',profile,'0.3-release',key)
            second_patch=base/'legacy-second-patch.zip'
            second_info=build(legacy_second,second_patch,'CRoundedFrame',profile,'0.3-release',key,[legacy_full])
            with zipfile.ZipFile(legacy_full) as archive:
                for name in ('runtime/update.manifest','runtime/update.signature'):(legacy/name).write_bytes(archive.read(name))
            (legacy/'config').mkdir();(legacy/'config/probe-public-key.der').write_bytes(public)
            deploy(legacy,second_patch,second_info)
            transition=base/'new-worker-transition.zip'
            transition_info=build(third,transition,'CRoundedFrame',profile,'0.4-release',key,[second_full])
            deploy(legacy,transition,transition_info)
            assert (legacy/'runtime/data.txt').read_bytes()==b'third data'
            print(profile,'actual legacy parent/launcher hands off to the new verified worker for the second exact update',flush=True)
        root=base/'owned space-\u6d4b\u8bd5-full'
        jobs=root/'config/runtime/updates/jobs';job=next(jobs.iterdir())
        before=(job/'result').read_bytes();(root/'config/restarted.txt').unlink()
        subprocess.run([str(root/executable),'--normal-launch'],check=True,timeout=30)
        deadline=time.monotonic()+30
        while not (root/'config/restarted.txt').exists() and time.monotonic()<deadline:time.sleep(.02)
        assert (root/'config/restarted.txt').exists()
        assert (job/'result').read_bytes()==before
        assert sorted(path.name for path in job.iterdir())==['result']
        assert (root/'config/settings.ini').read_bytes()==b'keep user config'
        print(profile,'normal launcher recovery collects staging and retains the reserved result',flush=True)
        root=base/'rejected-owned-handoff';shutil.copytree(old,root)
        (root/'config').mkdir();(root/'config/probe-public-key.der').write_bytes(public)
        for attempt in range(3):
            job=uuid.uuid4().hex
            subprocess.run([str(probe),'--prepare',str(root),job,str(packages[0][1])],check=True,timeout=30)
            (root/'config/runtime/updates/jobs'/job/'manifest').write_bytes(b'invalid signed metadata')
            subprocess.run([str(root/'runtime'/executable),'--handoff-rejection',str(root),job,packages[0][2]['manifest_id']],check=True,timeout=30)
            assert (root/'runtime/data.txt').read_bytes()==b'old data'
            assert not (root/'config/restarted.txt').exists()
        print(profile,'rejected handoff retains installation and reaps owned children/handles',flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--probe', required=True, type=Path)
    parser.add_argument('--legacy-probe',type=Path)
    args = parser.parse_args()
    run(args.probe.resolve(),args.legacy_probe.resolve() if args.legacy_probe else None)
