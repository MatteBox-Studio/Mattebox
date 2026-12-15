"""从 build_windows.cmd --sdk-qt 的产物生成不含权重的 Windows 便携包。"""
import argparse
import json
import os
from pathlib import Path
import shutil
import tempfile
import zipfile

from full_package_archive import tool_path
from qt_sdk import windows_qt_prefix
from release_notes import first_changelog_release_notes

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / 'build'
SDK = BUILD / 'sdk'
VENDOR = ROOT / 'dev/third_party'


def copy(src, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dest)


def stage_windows(stage, python, ffmpeg, crt):
    runtime = stage / 'runtime'
    copy(SDK / 'FrameLauncher.exe', stage / 'MatteBox.exe')
    for name in ('MatteBox.exe', 'FrameDiagnostics.exe', 'libexpat-1.dll', 'qt.conf',
                 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'Qt6Network.dll', 'Qt6Svg.dll',
                 'platforms/qwindows.dll', 'imageformats/qgif.dll', 'imageformats/qico.dll',
                 'imageformats/qjpeg.dll', 'imageformats/qsvg.dll'):
        copy(SDK / name, runtime / name)
    copy(windows_qt_prefix() / 'plugins/tls/qschannelbackend.dll', runtime / 'tls/qschannelbackend.dll')
    if not (crt / 'msvcp140.dll').is_file():
        raise RuntimeError('找不到 MSVC x64 运行库，请传入 --crt')
    for dll in crt.glob('*.dll'):
        copy(dll, runtime / dll.name)
    for name in ('application.ico', 'application-256.png'):
        copy(ROOT / 'ui_runtime/resources/branding' / name, runtime / 'branding' / name.replace('-256', ''))
    copy(ROOT / 'ui_runtime/config/ChangeLog.md', runtime / 'ui_runtime/config/ChangeLog.md')
    for name in ('bridge', 'modules'):
        for script in (ROOT / name).glob('*.py' if name == 'bridge' else '*/*.py'):
            copy(script, runtime / script.relative_to(ROOT))
    for name in ('ffmpeg.exe', 'ffprobe.exe'):
        copy(ffmpeg / name, runtime / 'tools/ffmpeg' / name)
    common = runtime / 'common'
    for name in ('python.exe', 'pythonw.exe', 'python3.dll', 'python310.dll', 'LICENSE.txt'):
        copy(python / name, common / name)
    for name in ('DLLs', 'Lib'):
        shutil.copytree(python / name, common / name, ignore=shutil.ignore_patterns(
            '__pycache__', '*.pyc', 'direct_url.json', '*.pt', '*.ckpt', '*.safetensors', '*.onnx'))
    licenses = runtime / 'licenses'
    tool = tool_path('win-x64')
    for binary in (tool, tool.with_suffix('.dll')):
        copy(binary, runtime / 'tools/7zip' / binary.name)
    shutil.copytree(VENDOR / '7zip/licenses', licenses / '7zip')
    copy(VENDOR / '7zip/NOTICE.txt', licenses / '7zip/NOTICE.txt')
    shutil.copytree(VENDOR / 'qtbase/LICENSES', licenses / 'Qt')
    for source, name in [('expat-preview/LICENSE', 'Expat'), ('expat-preview/NOTICE.md', 'Expat-NOTICE'),
                         ('qwindowkit/LICENSE', 'QWindowKit'), ('miniz-3.0.2/LICENSE', 'miniz'),
                         ('imath-3.2.3/LICENSE.md', 'Imath'), ('openexr-3.5.2/LICENSE.md', 'OpenEXR'),
                         ('openexr-3.5.2/PATENTS', 'OpenEXR-PATENTS'),
                         ('openexr-3.5.2/external/deflate/COPYING', 'libdeflate'),
                         ('openexr-3.5.2/external/OpenJPH/LICENSE', 'OpenJPH'),
                         ('openexr-3.5.2/external/zstd/LICENSE', 'zstd')]:
        copy(VENDOR / source, licenses / (name + '.txt'))
    copy(BUILD / 'MatAnyone2-LICENSE.txt', licenses / 'MatAnyone2.txt')
    copy(BUILD / 'sam2-main/LICENSE', licenses / 'SAM2.txt')
    if {p.name for p in stage.iterdir()} != {'MatteBox.exe', 'runtime'}:
        raise RuntimeError('便携包根目录异常')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--python', type=Path, default=BUILD / 'python310')
    parser.add_argument('--ffmpeg', type=Path, default=ROOT.parent / '依赖/ffmpeg/bin')
    parser.add_argument('--crt', type=Path)
    args = parser.parse_args()
    crt = args.crt or Path(os.environ['VCToolsRedistDir']) / 'x64/Microsoft.VC143.CRT'
    config = json.loads((ROOT / 'dev/config/application.json').read_text(encoding='utf8'))
    version = config['version']
    first_changelog_release_notes((ROOT / 'ui_runtime/config/ChangeLog.md').read_text(encoding='utf8'), version)
    target = ROOT / 'dist' / f'MatteBox-{version}-win-x64-portable.zip'
    target.parent.mkdir(exist_ok=True)
    if target.exists():
        raise FileExistsError(target)
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        stage = Path(temp) / 'stage'
        stage_windows(stage, args.python, args.ffmpeg, crt)
        archive = Path(temp) / target.name
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as package:
            for file in stage.rglob('*'):
                if file.is_file():
                    if file.suffix.lower() == '.pth' and file.stat().st_size > 65536:
                        raise ValueError(f'包中发现疑似权重文件 {file}')
                    package.write(file, file.relative_to(stage))
        archive.rename(target)
    print(target, target.stat().st_size)


if __name__ == '__main__':
    main()
