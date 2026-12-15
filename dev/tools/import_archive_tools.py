"""Development-only, hash-pinned import from official 7-Zip distribution archives."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tarfile
from update_package_format import stream_sha256

ROOT=Path(__file__).resolve().parents[2]


def install(path,raw,*,executable=False):
    if path.exists():
        if path.read_bytes()!=raw:raise ValueError('Imported archive tool drift: '+str(path))
    else:
        path.parent.mkdir(parents=True,exist_ok=True)
        with path.open('xb') as stream:stream.write(raw)
    if executable and os.name!='nt':path.chmod(0o755)


def import_tools(directory,bootstrap,root=ROOT,profiles=None):
    facts=json.loads((root/'dev/config/archive_tools.json').read_text(encoding='utf-8'))
    directory=Path(directory);destination=root/'dev/third_party/7zip'
    selected=list(facts['profiles']) if profiles is None else list(profiles)
    if not selected or any(profile not in facts['profiles'] for profile in selected):raise ValueError('Invalid archive tool profile')
    required={facts['profiles'][profile]['archive'] for profile in selected}
    if profiles is None:required.add('7z2604-src.tar.xz')
    for name in required:
        source=facts['sources'][name]
        path=directory/name
        with path.open('rb') as stream:digest=stream_sha256(stream)
        if digest!=source['sha256']:raise ValueError('Official source archive fingerprint mismatch: '+name)
    for profile in selected:
        tool=facts['profiles'][profile]
        archive=directory/tool['archive']
        for component in [tool,*tool.get('companions',[])]:
            if archive.name.endswith('.tar.xz'):
                with tarfile.open(archive) as source:
                    member=source.getmember(component['member'])
                    if not member.isfile() or member.size>8*1024*1024:raise ValueError('Invalid archive tool member')
                    raw=source.extractfile(member).read(8*1024*1024+1)
            else:
                result=subprocess.run([str(bootstrap),'e','-so',str(archive),component['member']],capture_output=True,check=True,
                    creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
                raw=result.stdout
            if len(raw)>8*1024*1024 or hashlib.sha256(raw).hexdigest()!=component['sha256']:
                raise ValueError('Imported archive tool fingerprint mismatch: '+profile)
            install(destination/component['file'],raw,executable=component['file'].endswith(('.exe','7zzs')))
    if profiles is None:
        with tarfile.open(directory/'7z2604-src.tar.xz') as source:
            for name in facts['licenses']:
                member=source.getmember(name)
                if not member.isfile() or member.size>256*1024:raise ValueError('Invalid archive license member')
                raw=source.extractfile(member).read(256*1024+1);raw.decode('utf-8')
                install(destination/'licenses'/Path(name).name,raw)
    return dict(version=facts['version'],profiles=selected,verified=True,licensesVerified=profiles is None)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,required=True)
    parser.add_argument('--bootstrap',type=Path,required=True)
    parser.add_argument('--profile',action='append',help='Import only the selected profile; existing licenses are not re-imported')
    args=parser.parse_args()
    print(json.dumps(import_tools(args.directory.resolve(),args.bootstrap.resolve(),profiles=args.profile),indent=2))


if __name__=='__main__':main()
