"""Exercise extracted Windows folder/Win+E commands without changing global registration."""
import argparse
import json
import os
import subprocess
from pathlib import Path
from generate_application_info import load_application
import sys
from build_environment import run_background


def browser_entry_passed(result):
    return isinstance(result,dict) and result.get('system_registration_changed') is False and all(
        result.get(key) is True for key in ('this_pc_registered_default_command','win_e_registered_command',
            'folder_registered_command','existing_runtime_reused','committed_update_live_reentry',
            'external_selection_observed','installed_shortcut_unchanged'))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package',type=Path,required=True)
    parser.add_argument('--report',type=Path,required=True)
    args=parser.parse_args()
    if os.name!='nt':raise RuntimeError('Windows registered folder entry acceptance requires Windows')
    root=Path(__file__).resolve().parents[2]
    report=args.report.resolve();report.parent.mkdir(parents=True,exist_ok=True)
    if report.exists():raise RuntimeError('Use a fresh installed-entry receipt')
    package=args.package.resolve()
    executable=load_application(root/'dev/config/application.json')['product']+'.exe'
    if not (package/executable).is_file() or not (package/'runtime'/executable).is_file():
        raise RuntimeError('An extracted native package is required')
    # The retail build excludes tests. Refresh the probe from the same source
    # before trusting its receipt, even when a previous probe binary exists.
    run_background(['cmd','/c',str(root/'dev/tools/build_windows.cmd'),
                    '--target','RuntimePolicyTests'],cwd=root,check=True)
    environment=dict(os.environ,FRAME_INSTALLED_BROWSER_ROOT=str(package),FRAME_BROWSER_ENTRY_REPORT=str(report),
                     QT_PLUGIN_PATH=str(root/'build')+';C:/Qt/6.11.1/msvc2022_64/plugins')
    environment['PATH']='C:/Qt/6.11.1/msvc2022_64/bin;'+environment.get('PATH','')
    command=[sys.executable,str(root/'dev/tools/isolated_windows_desktop.py'),
             '--log',str(report.with_suffix('.desktop.log')),'--',str(root/'build/RuntimePolicyTests.exe'),
             'packagedFolderLauncherUsesRealEntryAndExistingWindow','-o',str(report.with_suffix('.test.txt'))+',txt']
    try:
        run_background(command,cwd=root,env=environment,check=True)
    except subprocess.CalledProcessError:
        # Preserve bounded owned-runtime evidence before the extractor retires
        # its temporary directory. Never copy settings or other installations.
        logs=package/'config/runtime/logs'
        entries=sorted(logs.glob('*.log'),key=lambda path:path.stat().st_mtime,reverse=True)[:4]
        for entry in entries:
            if entry.is_symlink():continue
            with entry.open('rb') as stream:
                stream.seek(max(0,entry.stat().st_size-65536))
                report.with_name(report.stem+'-'+entry.name).write_bytes(stream.read(65536))
        raise
    result=json.loads(report.read_text(encoding='utf-8'))
    if not browser_entry_passed(result):
        raise RuntimeError('Incomplete installed browser acceptance')
    result.update(package=str(package),scope='isolated registered command and real HWND/UIA evidence; physical Win+E input is separate')
    report.write_text(json.dumps(result,indent=2),encoding='utf-8')
    print(json.dumps(result))


if __name__=='__main__':main()
