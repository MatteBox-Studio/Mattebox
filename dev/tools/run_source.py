"""Launch the ready source UI; build only a missing entry or an explicit request."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
from generate_application_info import load_application
from build_environment import run_background,linux_qt_sdk

ROOT=Path(__file__).resolve().parents[2]


def launch(arguments,wait=False,root=ROOT,force_build=False):
    windows=sys.platform=='win32'
    product=load_application(root/'dev/config/application.json')['product']
    build=root/'build' if windows else Path.home()/'.cache'/product.lower()/'build'
    executable=build/(product+('.exe' if windows else ''))
    command=['cmd','/c',str(root/'dev/tools/build_windows.cmd'),'--target',product] if windows else [sys.executable,str(root/'dev/tools/build_linux.py'),'--target',product]
    log=root/'build/source-launch.log';log.parent.mkdir(parents=True,exist_ok=True)
    if force_build or not executable.is_file():
        print('Checking source build (may wait for the active build/validation owner). Log: '+str(log),flush=True)
        with log.open('wb') as stream:run_background(command,cwd=root,stdout=stream,stderr=subprocess.STDOUT,check=True)
    if not executable.is_file():raise RuntimeError('The canonical build did not produce the normal executable')
    sdk=Path('C:/Qt/6.11.1/msvc2022_64') if windows else linux_qt_sdk()
    environment=dict(os.environ,QT_PLUGIN_PATH=str(build)+os.pathsep+str(sdk/'plugins'))
    environment['FRAME_SOURCE_ROOT_HINT']=str(root.resolve())
    if windows:environment.update(PATH=str(sdk/'bin')+os.pathsep+environment.get('PATH',''),QT_SCALE_FACTOR='1')
    else:environment['LD_LIBRARY_PATH']=str(sdk/'lib')+os.pathsep+environment.get('LD_LIBRARY_PATH','')
    print('Starting source application: '+str(executable),flush=True)
    # This is the user-requested GUI, not a hidden build console. Tests isolate the desktop instead.
    if wait:return subprocess.run([str(executable),*arguments],cwd=root,env=environment).returncode
    subprocess.Popen([str(executable),*arguments],cwd=root,env=environment)
    return 0


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--wait',action='store_true')
    parser.add_argument('--build',action='store_true',help='Run the canonical incremental build before launching')
    args,arguments=parser.parse_known_args()
    try:return launch(arguments,args.wait,force_build=args.build)
    except (OSError,RuntimeError,subprocess.CalledProcessError) as error:
        print('Source launch failed: '+str(error)+'; see '+str(ROOT/'build/source-launch.log'),file=sys.stderr);return 1


if __name__=='__main__':raise SystemExit(main())
