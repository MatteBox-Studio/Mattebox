"""Verify actual retail layers, signed inventory and extracted native GUI entry."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import re
from cryptography.hazmat.primitives import serialization
import full_package_archive
from full_package_password import password_record,validate_password
from generate_application_info import load_application
from publisher_secrets import PublisherSecrets
from update_package_format import release_identity
from build_environment import run_background
from verify_installed_browser import browser_entry_passed

ROOT=Path(__file__).resolve().parents[2]


def entry_receipt(root,release_id):
    if not re.fullmatch('[a-f0-9]{64}',release_id):raise RuntimeError('Invalid entry acceptance identity')
    return Path(root)/'build/release/reports'/('entry-acceptance-'+release_id+'.json')


def record_entry_acceptance(root,application,evidence,archive,source_revision):
    if (evidence.get('double_layer_verified') is not True or evidence.get('signed_inventory_verified') is not True
            or evidence.get('exit_code')!=0 or evidence.get('version')!=application['version']
            or evidence.get('profile') not in ('win-x64','linux-x64')
            or not re.fullmatch('[a-f0-9]{64}',source_revision)):
        raise RuntimeError('Incomplete native entry acceptance cannot certify publication')
    windows=evidence['profile']=='win-x64'
    if windows and not browser_entry_passed(evidence.get('browser_entry')):
        raise RuntimeError('Windows entry acceptance requires the registered This PC and folder probes')
    path=entry_receipt(root,evidence['release_id']);path.parent.mkdir(parents=True,exist_ok=True)
    value=dict(schema=1,product=application['product'],profile=evidence['profile'],version=application['version'],
        application_sha256=hashlib.sha256(json.dumps(application,sort_keys=True,separators=(',',':')).encode('utf-8')).hexdigest(),
        public_key_sha256=hashlib.sha256(base64.b64decode(application['public_key_der_base64'],validate=True)).hexdigest(),
        release_id=evidence['release_id'],source_snapshot_sha256=source_revision,archive_identity=archive,native_entry_verified=True)
    if windows:value['registered_browser_entry_verified']=True
    temporary=None
    try:
        with tempfile.NamedTemporaryFile(mode='w',encoding='utf-8',dir=path.parent,delete=False) as stream:
            temporary=Path(stream.name)
            json.dump(value,stream,indent=2);stream.flush();os.fsync(stream.fileno())
        temporary.replace(path)
    finally:
        if temporary is not None:temporary.unlink(missing_ok=True)


def require_entry_acceptance(root,application,profile,release_id,source_revision,archive=None):
    path=entry_receipt(root,release_id)
    try:
        if path.stat().st_size>16384:raise ValueError('oversized receipt')
        value=json.loads(path.read_text(encoding='utf-8'))
        if not isinstance(value,dict):raise ValueError('invalid receipt')
    except (OSError,ValueError):raise RuntimeError('Native entry acceptance is missing; run verify_retail_release.py for this target') from None
    expected=dict(schema=1,product=application['product'],profile=profile,version=application['version'],release_id=release_id,
        application_sha256=hashlib.sha256(json.dumps(application,sort_keys=True,separators=(',',':')).encode('utf-8')).hexdigest(),
        public_key_sha256=hashlib.sha256(base64.b64decode(application['public_key_der_base64'],validate=True)).hexdigest(),
        source_snapshot_sha256=source_revision,native_entry_verified=True)
    if profile=='win-x64':expected['registered_browser_entry_verified']=True
    if (any(value.get(key)!=item for key,item in expected.items())
            or archive is not None and value.get('archive_identity')!=archive):
        raise RuntimeError('Native entry acceptance differs from the product, source or archive; verify the current target again')


def wsl(path):
    path=Path(path).resolve()
    return '/mnt/'+path.drive[0].lower()+path.as_posix()[2:]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive',type=Path,required=True)
    parser.add_argument('--profile',choices=('win-x64','linux-x64'),required=True)
    parser.add_argument('--report',type=Path,required=True)
    parser.add_argument('--application-config',type=Path,default=ROOT/'dev/config/application.json')
    parser.add_argument('--password-stdin',action='store_true')
    parser.add_argument('--wayland',action='store_true',help='Use the existing native Wayland compositor, never an X11/offscreen fallback')
    parser.add_argument('--browser-entry',action='store_true',help='Also verify Windows registered folder commands, IPC reuse and native selected-item state')
    parser.add_argument('--inside-desktop',action='store_true',help=argparse.SUPPRESS)
    parser.add_argument('--entry-only',action='store_true',help=argparse.SUPPRESS)
    args=parser.parse_args();application=load_application(args.application_config.resolve())
    if args.entry_only:return verify(args,application)
    from update_upload import local_artifact
    from validate_frame import source_digest
    with local_artifact(args.archive.resolve()) as (_,identity):
        revision=source_digest(publication=True)
        verify(args,application)
        if source_digest(publication=True)!=revision:raise RuntimeError('Source changed during extracted entry acceptance')
    evidence=json.loads(args.report.read_text(encoding='utf-8'))
    record_entry_acceptance(ROOT,application,evidence,identity,revision)


def verify(args,application):
    if args.password_stdin:
        raw=sys.stdin.buffer.read(1025)
        if len(raw)>1024:raise ValueError('Password input exceeds bound')
        password=validate_password(raw.decode('utf-8'))
    else:
        store=PublisherSecrets(application['product'])
        if not store.get('full-package-password'):raise ValueError('Existing product retail password is required for acceptance')
        password=password_record(ROOT,application['product'],store=store).password
    if os.name=='nt' and args.profile=='linux-x64':
        from build_environment import wsl_command
        command=wsl_command(wsl(ROOT),['python3',
            'dev/tools/verify_retail_release.py','--archive',wsl(args.archive),'--profile',args.profile,
            '--report',wsl(args.report),'--application-config',wsl(args.application_config),'--password-stdin','--entry-only'])
        if args.wayland:command.append('--wayland')
        run_background(command,input=password.encode('utf-8'),check=True);return
    if args.profile!=('win-x64' if os.name=='nt' else 'linux-x64'):raise ValueError('Native platform entry acceptance requires its own platform')
    if args.wayland:
        if os.name=='nt' or not os.environ.get('WAYLAND_DISPLAY'):raise ValueError('Native Wayland compositor is unavailable')
        os.environ['QT_QPA_PLATFORM']='wayland'
    if os.name!='nt' and not args.inside_desktop and not args.wayland:
        # The desktop owns a private /tmp namespace. Extract there, not in the
        # caller's hidden /tmp, while carrying only the password via stdin.
        command=[sys.executable,str(ROOT/'dev/tools/isolated_linux_desktop.py'),'--',sys.executable,str(Path(__file__).resolve()),
            '--archive',str(args.archive.resolve()),'--profile',args.profile,'--report',str(args.report.resolve()),
            '--application-config',str(args.application_config.resolve()),'--password-stdin','--inside-desktop','--entry-only']
        run_background(command,input=password.encode('utf-8'),check=True);return
    public=serialization.load_der_public_key(base64.b64decode(application['public_key_der_base64'],validate=True))
    report=args.report.resolve();report.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='frame-retail-entry-') as directory:
        root,fields=full_package_archive.extract(args.archive,Path(directory)/'unpacked',application['product'],args.profile,password=password,public_key=public)
        if fields['version']!=application['version']:raise ValueError('Retail version differs from acceptance configuration')
        from package_release import verify_native_application
        executable=application['product']+('.exe' if os.name=='nt' else '')
        for binary in (root/executable,root/'runtime'/executable):verify_native_application(binary,application)
        _,files=full_package_archive.signed_inventory(root,public,application['product'],args.profile)
        identity=release_identity(application['product'],args.profile,fields['version'],list(files.values()))
        command=[sys.executable,str(ROOT/'dev/tools/verify_package_entry.py'),'--package',str(root),
            '--product',application['product'],'--report',str(report)]
        if os.name=='nt':
            command=[sys.executable,str(ROOT/'dev/tools/isolated_windows_desktop.py'),'--log',str(report.with_suffix('.desktop.log')),'--',*command]
        run_background(command,check=True)
        evidence=json.loads(report.read_text(encoding='utf-8'))
        if args.profile=='win-x64' or getattr(args,'browser_entry',False):
            if os.name!='nt':raise ValueError('Registered Windows browser entry acceptance requires Windows')
            browser_report=report.with_name(report.stem+'-browser.json')
            run_background([sys.executable,str(ROOT/'dev/tools/verify_installed_browser.py'),
                '--package',str(root),'--report',str(browser_report)],check=True)
            evidence['browser_entry']=json.loads(browser_report.read_text(encoding='utf-8'))
        evidence.update(profile=args.profile,version=fields['version'],archive=str(args.archive.resolve()),
            double_layer_verified=True,signed_inventory_verified=True,release_id=identity)
        report.write_text(json.dumps(evidence,indent=2),encoding='utf-8')
    print(json.dumps(dict(profile=args.profile,version=fields['version'],retail_entry_verified=True,report=str(report))))


if __name__=='__main__':main()
