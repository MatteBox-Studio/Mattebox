"""Run inside the owned desktop; exercise the extracted native package entry."""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import time
import hashlib
import sys


def complete_png(path):
    try:
        with path.open('rb') as stream:
            if stream.read(8) != b'\x89PNG\r\n\x1a\n':
                return False
            stream.seek(-12, os.SEEK_END)
            return stream.read(12) == b'\0\0\0\0IEND\xaeB`\x82'
    except (OSError, ValueError):
        return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--trace-window-state', action='store_true')
    parser.add_argument('--product')
    args = parser.parse_args()
    package = args.package.resolve()
    from generate_application_info import load_application
    import re
    args.product=args.product or load_application(Path(__file__).resolve().parents[2]/'dev/config/application.json')['product']
    if not re.fullmatch('[A-Za-z][A-Za-z0-9_-]{0,63}',args.product):raise ValueError('Invalid package product')
    executable = args.product+('.exe' if os.name == 'nt' else '')
    assert {path.name for path in package.iterdir()} == {executable, 'runtime'}
    root=Path(__file__).resolve().parents[2]
    manifest=json.loads((root/'dev/config/application_icon.json').read_bytes())
    icon_assets={}
    for name,source in (('application.png','application-256.png'),('application.ico','application.ico')):
        asset=package/'runtime/branding'/name
        digest=hashlib.sha256(asset.read_bytes()).hexdigest()
        if digest!=manifest['outputs']['ui_runtime/resources/branding/'+source]:
            raise RuntimeError('Packaged application icon differs from pinned artwork: '+name)
        icon_assets[name]=digest
    work = args.report.resolve().parent / 'unrelated working directory'
    work.mkdir(parents=True, exist_ok=True)
    image = work / 'launch \u6d4b\u8bd5 image.png'
    if image.exists():
        raise RuntimeError('Refusing to reuse an old screenshot')
    environment = dict(os.environ)
    for key in ('QT_PLUGIN_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'LD_LIBRARY_PATH',
                'WIDGETS_THEME', 'WIDGETS_UI_SCALE'):
        environment.pop(key, None)
    if os.name == 'nt':
        environment['PATH'] = os.path.join(os.environ['SystemRoot'], 'System32')
    command = [str(package / executable), '--screenshot', image.name]
    if args.trace_window_state:
        command.append('--trace-window-state')
    with subprocess.Popen(command,
                          cwd=work, env=environment) as process:
        deadline = time.monotonic() + 30
        while not complete_png(image) and time.monotonic() < deadline:
            if process.poll() not in (None, 0):
                raise RuntimeError('Launcher failed: ' + str(process.returncode))
            time.sleep(.05)
        if not complete_png(image):
            raise RuntimeError('Runtime did not publish a complete PNG before the deadline')
        process.wait(timeout=5)
        if process.returncode:
            raise RuntimeError('Launcher failed: ' + str(process.returncode))
    with image.open('rb') as stream:
        header = stream.read(24)
    assert header[:8] == b'\x89PNG\r\n\x1a\n'
    width, height = struct.unpack('>II', header[16:24])
    assert width > 300 and height > 200
    from PIL import Image
    with Image.open(image) as rendered:
        colors=rendered.convert('RGB').resize((128,96)).getcolors(128*96)
        assert colors is None or len(colors)>20,'Packaged entry produced a blank frame'
    native_identity=None
    if os.name=='nt':
        identity_report=args.report.resolve().with_name(args.report.stem+'-window-identity.json')
        subprocess.run([sys.executable,str(root/'dev/tools/verify_windows_application_icon.py'),
            '--executable',str(package/'runtime'/executable),'--launcher',str(package/executable),
            '--product',args.product,'--report',str(identity_report)],check=True)
        native_identity=json.loads(identity_report.read_text(encoding='utf-8'))
    args.report.write_text(json.dumps({
        'package': str(package), 'entries': [executable, 'runtime'],
        'cwd_independent': True, 'unicode_and_space_argument': True,
        'without_sdk_environment': True, 'screenshot': str(image),
        'trace_window_state_requested': args.trace_window_state,
        'width': width, 'height': height, 'exit_code': process.returncode,
        'application_icon_assets':icon_assets,'native_window_identity':native_identity,
        'qt_platform_requested':environment.get('QT_QPA_PLATFORM','platform-default'),
    }, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
