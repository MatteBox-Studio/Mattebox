"""Build with the compiler's actual localized include prefix, not a stale cache."""
import json
from generate_application_info import load_application
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import argparse
import hashlib
from cmake_test_targets import request_codemodel, selected_targets,with_application_entry,needs_owned_native_phase_tests
from build_environment import run_background,background_process_options
from cmake_cache_guard import check_cmake_cache
from pipeline_resources import managed_entry
from qt_sdk import windows_qt_prefix
managed_entry(Path(__file__).resolve().parents[2])

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--ctest',action='append',default=[])
parser.add_argument('--qt',action='append',default=[])
parser.add_argument('--target',action='append',default=[])
parser.add_argument('--build-dir',help='isolated build directory under the project root')
parser.add_argument('--configuration',choices=('Release','RelWithDebInfo'),default='Release')
parser.add_argument('--qtgui-candidate',action='store_true',help='Build isolated QtGui candidate without deploying it')
parser.add_argument('--test-qtgui-candidate',action='store_true',help='Use candidate QtGui in an isolated test build')
parser.add_argument('--sdk-qt',action='store_true',help='Use installed Qt in an isolated build')
args=parser.parse_args()
if args.sdk_qt:
    if args.qtgui_candidate or args.test_qtgui_candidate:parser.error('Choose one Qt variant')
    args.build_dir=args.build_dir or 'build/sdk'

root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='widgets-msvc-') as temp:
    probe=run_background(['cl','/nologo','/showIncludes','/c',
        str(root/'dev/tools/msvc_include_probe.cpp'),'/Fo'+str(Path(temp)/'probe.obj')],
        stdout=subprocess.PIPE,stderr=subprocess.STDOUT,check=True)
    prefix=None
    for encoding in ('utf-8','mbcs'):
        try:
            text=probe.stdout.decode(encoding)
        except UnicodeDecodeError:
            continue
        for line in text.splitlines():
            match=re.search(r'[A-Za-z]:[\\/].*stddef\.h',line)
            if match:
                prefix=line[:match.start()].rstrip()+' '
                break
        if prefix:break
    if not prefix:raise SystemExit('Cannot detect MSVC include dependency prefix')
build=(root/args.build_dir).resolve() if args.build_dir else root/'build'
if not build.is_relative_to((root/'build').resolve()) or (args.configuration!='Release' and build==(root/'build').resolve()):
    raise SystemExit('Symbol builds require an isolated directory under the project build directory')
check_cmake_cache(root,build)
stamp=build/'include-prefix.json'
previous=json.loads(stamp.read_text(encoding='utf-8')) if stamp.exists() else None
launcher_stamp=build/'include-launcher.sha256'
launcher_digest=hashlib.sha256((root/'dev/tools/msvc_dependencies.py').read_bytes()).hexdigest()
launcher_changed=not launcher_stamp.exists() or launcher_stamp.read_text(encoding='ascii')!=launcher_digest
configure=['cmake','-S',str(root),'-B',str(build),'-G','Ninja',
    '-DCMAKE_BUILD_TYPE='+args.configuration,'-DCMAKE_PREFIX_PATH='+str(windows_qt_prefix()),
    '-DWIDGETS_MSVC_INCLUDE_PREFIX='+prefix,
    '-DFRAME_FIRST_SCREEN_PROFILE='+('ON' if os.environ.get('FRAME_FIRST_SCREEN_PROFILE')=='1' else 'OFF'),
    '-DFRAME_OWNED_NATIVE_PHASE_TESTS='+('ON' if needs_owned_native_phase_tests(args.ctest,args.qt,args.target) else 'OFF'),
    '-DFRAME_SDK_QT='+('ON' if args.sdk_qt else 'OFF'),
    '-DFRAME_BUILD_QTGUI_CANDIDATE='+('OFF' if args.sdk_qt else 'ON'),
    '-DFRAME_TEST_QTGUI_CANDIDATE='+('OFF' if args.sdk_qt else 'ON')]
scoped=bool(args.ctest or args.qt or args.target)
if scoped:request_codemodel(build)
run_background(configure,check=True)
command=['cmake','--build',str(build),'--parallel',os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL','2')]
if scoped:
    targets=selected_targets(build,configure,args.ctest,[*args.qt,*args.target])
    if not targets:raise SystemExit(0)
    targets=with_application_entry(build,targets,product=load_application(root/'dev/config/application.json')['product'],preserve=(previous!=prefix or launcher_changed) and (build/(load_application(root/'dev/config/application.json')['product']+'.exe')).exists())
    if any(name in targets for name in (load_application(root/'dev/config/application.json')['product'],load_application(root/'dev/config/application.json')['product']+'Acceptance')):
        if not args.sdk_qt:targets=sorted(set(targets)|{'qtgui_candidate_runtime'})
    print('Build targets including normal UI entry: '+', '.join(targets),flush=True)
    command.extend(['--target',*targets])
if previous!=prefix or launcher_changed:command.append('--clean-first')
with (build/'compile.log').open('w',encoding='utf-8') as stream:
    with subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,**background_process_options()) as process:
        for raw in process.stdout:
            try:line=raw.decode('utf-8')
            except UnicodeDecodeError:line=raw.decode('mbcs',errors='backslashreplace')
            stream.write(line)
        code=process.wait()
if code:
    output=(build/'compile.log').read_text(encoding='utf-8')[-5000:]
    print(output.encode(sys.stdout.encoding or 'utf-8',errors='backslashreplace').decode(sys.stdout.encoding or 'utf-8'))
    raise SystemExit(code)
if not args.sdk_qt and (not scoped or 'qtgui_candidate_runtime' in targets):
    candidate=build/'qtgui_candidate/bin/Qt6Gui.dll'; deployed=build/'Qt6Gui.dll'
    def digest(path):
        value=hashlib.sha256()
        with path.open('rb') as stream:
            for block in iter(lambda:stream.read(256*1024),b''):value.update(block)
        return value.digest()
    if not candidate.is_file() or not deployed.is_file() or digest(candidate)!=digest(deployed):
        raise SystemExit('Project QtGui deployment mismatch; refusing to certify this build')
stamp.write_text(json.dumps(prefix),encoding='utf-8')
launcher_stamp.write_text(launcher_digest,encoding='ascii')
print('Build succeeded; native include dependencies enabled.')
