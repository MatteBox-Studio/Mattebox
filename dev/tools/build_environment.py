"""Product-neutral build-host selection; never downloads or alters system defaults."""
import os
import subprocess
import sys
from pathlib import Path

def background_process_options():
    if os.name != 'nt':return {}
    startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
    return {'creationflags':subprocess.CREATE_NO_WINDOW,'startupinfo':startup}

def run_background(command,**kwargs):
    policy=background_process_options()
    if policy:
        if 'startupinfo' in kwargs:raise ValueError('Background launch visibility cannot be overridden')
        policy['creationflags']|=kwargs.pop('creationflags',0)
        if not kwargs.get('capture_output'):
            kwargs.setdefault('stdout',sys.stdout);kwargs.setdefault('stderr',sys.stderr)
    if os.name=='nt' and command and os.path.basename(str(command[0])).lower()=='wsl.exe' and '--interactive' not in command:
        from desktop_preview import preview_session
        with preview_session(command) as background:return subprocess.run(background,**(kwargs|policy))
    return subprocess.run(command,**(kwargs|policy))

def wsl_command(directory,arguments):
    command=['wsl.exe']
    distro=os.environ.get('FRAME_WSL_DISTRO','').strip()
    if distro:command.extend(['-d',distro])
    return [*command,'--cd',str(directory),'--',*map(str,arguments)]

def linux_qt_sdk():
    configured=os.environ.get('QT_PREFIX')
    if configured:return Path(configured)
    version=os.environ.get('FRAME_LINUX_QT_VERSION','6.8.2')
    home=Path.home()
    candidates={home/'Qt'/version/'gcc_64'}
    candidates.update((home/'.local/share').glob('*/Qt/'+version+'/gcc_64'))
    matches=sorted(path for path in candidates if (path/'lib/cmake/Qt6/Qt6Config.cmake').is_file())
    if len(matches)!=1:raise RuntimeError('Set QT_PREFIX to one existing Linux Qt SDK; no SDK is downloaded automatically')
    return matches[0]
