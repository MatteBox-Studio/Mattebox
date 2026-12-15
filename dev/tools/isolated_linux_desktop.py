"""Run bounded desktop contracts on an owned, input-isolated Xephyr server."""
import argparse
import os
from pathlib import Path
import select
import signal
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack
from background_desktop_window import BackgroundDesktopWindow

from desktop_reference import (xephyr_command, _needs_private_x11_socket_namespace,
                               _isolate_automated_desktop_input, _terminate)


def namespace_command(arguments):
    # WSLg's host socket mount is not writable/sticky. Give only this process
    # tree a private /tmp while preserving its connection to the parent server.
    script = ('mount --make-rprivate /; mount -t tmpfs -o mode=1777 tmpfs /tmp; '
              'mkdir -m 1777 /tmp/.X11-unix; touch /tmp/.X11-unix/X0; '
              'mount --bind /mnt/wslg/.X11-unix/X0 /tmp/.X11-unix/X0; '
              'exec setpriv --reuid="$1" --regid="$2" --clear-groups "${@:3}"')
    # sudo intentionally resets the environment. Restore only desktop/test
    # configuration after setpriv, never into a privileged loader or shell.
    keys = {'DISPLAY', 'WAYLAND_DISPLAY', 'LD_LIBRARY_PATH','FRAME_DESKTOP_PREVIEW_DIRECTORY',
            'FRAME_MIXED_FIXTURES', 'FRAME_MIXED_MEMORY_REPORT',
            'FRAME_MEMORY_SINGLE_WINDOW', 'FRAME_MEMORY_WINDOW_COUNT', 'FRAME_WORKLOAD_HELPER_ATTRIBUTION',
            'FRAME_DIAG_TAB_DIRECTORIES', 'FRAME_DIAG_TAB_ROUNDS', 'FRAME_DIAG_TAB_STEPS',
            'FRAME_DIAG_TAB_RESIZE', 'FRAME_DIAG_IDLE_SECONDS', 'FRAME_DIAG_SKIP_MODE_CHURN',
            'FRAME_DIAG_HEAP_SUMMARY', 'FRAME_DIAG_LOCAL_FILE_OWNERS', 'FRAME_MEMORY_ALLOCATION_EVIDENCE',
            'FRAME_DIAG_ALLOCATOR_COMPACT',
            'FRAME_SIDEBAR_OBJECT_TRACE',
            'GLIBC_TUNABLES',
            'XDG_CURRENT_DESKTOP', 'DESKTOP_SESSION', 'XDG_SESSION_TYPE', 'QTEST_FUNCTION_TIMEOUT'}
    configuration = [f'{key}={value}' for key, value in sorted(os.environ.items())
                     if key in keys or key.startswith(('QT_', 'FRAMELESS_', 'WIDGETS_', 'FRAME_PIPELINE_RESOURCE_'))]
    return ['sudo', '-n', 'unshare', '--mount', '--propagation', 'private',
            'bash', '-ec', script, 'frame-desktop', str(os.getuid()), str(os.getgid()),
            'env', *configuration, sys.executable, str(Path(__file__).resolve()), '--namespace-child', *arguments]


def start_display(command_factory,env,log):
    read_fd,write_fd=os.pipe();server=None
    try:
        try:server=subprocess.Popen(command_factory(write_fd),env=env,pass_fds=(write_fd,),stdout=log,stderr=log,start_new_session=True)
        finally:os.close(write_fd)
        deadline=time.monotonic()+12;line=b''
        while b'\n' not in line and len(line)<64:
            remaining=deadline-time.monotonic()
            if remaining<=0 or not select.select([read_fd],[],[],remaining)[0]:raise RuntimeError('Owned display readiness timed out')
            chunk=os.read(read_fd,64-len(line))
            if not chunk:break
            line+=chunk
        number=line[:-1].decode('ascii') if line.endswith(b'\n') else ''
        if not number.isdecimal():
            log.flush();log.seek(0);details=log.read()[-2500:]
            raise RuntimeError('Owned display did not publish a display: '+details)
        return server,':'+number
    except BaseException:
        if server is not None:_terminate(server)
        raise
    finally:os.close(read_fd)

def run(command, timeout, interactive=False):
    if not interactive and 'microsoft' in os.uname().release.lower() and not os.environ.get('FRAME_DESKTOP_PREVIEW_DIRECTORY'):
        raise RuntimeError('Use the common Windows background launcher for read-only WSL previews; direct automated WSLg mapping is forbidden')
    with tempfile.TemporaryDirectory(prefix='croundedframe-desktop-') as directory:
        root = Path(directory)
        with (root / 'server.log').open('w+') as log,ExitStack() as lifetime:
            server_env=dict(os.environ)
            host=None
            preview=os.environ.get('FRAME_DESKTOP_PREVIEW_DIRECTORY') if not interactive else None
            if preview:
                parent,parent_display=start_display(lambda fd:['Xvfb','-displayfd',str(fd),'-screen','0','1920x1080x24','-nolisten','tcp','-noreset'],server_env,log)
                lifetime.callback(_terminate,parent);server_env['DISPLAY']=parent_display;server_env.pop('WAYLAND_DISPLAY',None)
            elif not interactive:
                host=BackgroundDesktopWindow('CRoundedFrame Linux Validation')
                lifetime.callback(host.close)
            def nested_command(fd):
                result=xephyr_command(fd,instance_name=root.name)
                if interactive:
                    result[result.index('-screen')+1]='1920x1080'
                    result+=['-resizeable','-title','CRoundedFrame Linux Preview']
                elif host:result+=['-parent',str(host.window)]
                return result
            server,display=start_display(nested_command,server_env,log)
            lifetime.callback(_terminate,server)
            manager = None
            child = None
            try:
                if not interactive:
                    _isolate_automated_desktop_input(display, server)
                env = dict(os.environ, DISPLAY=display, QT_QPA_PLATFORM='xcb',
                           XDG_CURRENT_DESKTOP='XFCE', DESKTOP_SESSION='xfce', XDG_SESSION_TYPE='x11')
                if not interactive:
                    env['WIDGETS_OWNED_XEPHYR_PID'] = str(server.pid)
                    env['WIDGETS_OWNED_X11_DISPLAY'] = display
                for name in ('WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'SESSION_MANAGER'):
                    env.pop(name, None)
                for name in ('HOME', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_RUNTIME_DIR'):
                    location = root / name.lower()
                    location.mkdir(mode=0o700)
                    env[name] = str(location)
                desktop_command = ['dbus-run-session', '--', 'xfce4-session'] if interactive else ['xfwm4', '--compositor=on']
                manager = subprocess.Popen(desktop_command, env=env,
                                           stdout=log, stderr=log, start_new_session=True)
                deadline = time.monotonic() + 15
                while time.monotonic() < deadline:
                    if manager.poll() is not None or server.poll() is not None:
                        raise RuntimeError('Owned desktop exited before readiness')
                    ready = subprocess.run(['xprop', '-root', '_NET_SUPPORTING_WM_CHECK'],
                                           env=env, capture_output=True, text=True)
                    if ready.returncode == 0 and 'window id #' in ready.stdout:
                        break
                    time.sleep(0.1)
                else:
                    raise RuntimeError('Owned window manager readiness timed out')
                print('Isolated desktop ready: ' + display, flush=True)
                if host:
                    host.show_below()
                    print('Owned Linux preview visible below normal windows; no activation request',flush=True)
                if preview:
                    from desktop_capture import DesktopCapture
                    capture=DesktopCapture(display,preview);lifetime.callback(capture.close)
                    print('Read-only desktop frames use the non-activating Windows viewer',flush=True)
                # Native file operations delegate to the desktop's D-Bus
                # provider. Give the owned test its own bus and activations in
                # this same mount namespace, never the user's desktop bus.
                execution = command if interactive else ['dbus-run-session', '--', *command]
                child = subprocess.Popen(execution, env=env, start_new_session=True)
                return child.wait(timeout=None if interactive else timeout)
            finally:
                if child is not None and not interactive:
                    # The command can finish before a bus-activated provider.
                    # Retire only this owned session group, even after wait().
                    try:
                        os.killpg(child.pid, signal.SIGTERM)
                    except ProcessLookupError:
                        pass
                for process in (child, manager):
                    if process is not None:
                        _terminate(process)
                log.seek(0)
                print(log.read()[-2000:], file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--namespace-child', action='store_true')
    parser.add_argument('--timeout', type=int, default=240)
    parser.add_argument('--interactive', action='store_true', help='Manual preview only; no automated input')
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.interactive:
        # Explicitly transfer manual previews out of automated task ownership.
        from pipeline_resources import TOKEN_KEY, ROOT_KEY
        os.environ.pop(TOKEN_KEY, None)
        os.environ.pop(ROOT_KEY, None)
    command = args.command
    if command[:1] == ['--']:
        command = command[1:]
    if sys.platform != 'linux' or not command or args.timeout <= 0:
        parser.error('A bounded command and Linux are required')
    if not args.namespace_child and _needs_private_x11_socket_namespace():
        return subprocess.call(namespace_command(sys.argv[1:]))
    return run(command, args.timeout, args.interactive)


if __name__ == '__main__':
    raise SystemExit(main())
