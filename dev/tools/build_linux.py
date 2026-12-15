"""Offline Linux build, native or delegated from Windows to existing WSL."""
from pathlib import Path
import os
import subprocess
import sys
import argparse
from validation_suites import SCOPES, selection, ctest_pattern
from cmake_test_targets import request_codemodel, selected_targets,with_application_entry
from build_environment import wsl_command,linux_qt_sdk,run_background
from cmake_cache_guard import check_cmake_cache
from generate_application_info import load_application

ROOT = Path(__file__).resolve().parents[2]
if sys.platform == 'win32':
    source = '/mnt/' + ROOT.drive[0].lower() + ROOT.as_posix()[2:]
    raise SystemExit(run_background(wsl_command(source,['python3','dev/tools/build_linux.py',*sys.argv[1:]])).returncode)

from pipeline_resources import managed_entry
product = load_application(ROOT / 'dev/config/application.json')['product']
managed_entry(ROOT, cache_root=Path.home() / '.cache' / product.lower())

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--test', action='store_true')
parser.add_argument('--desktop', action='store_true')
parser.add_argument('--suite', action='append', choices=SCOPES)
parser.add_argument('--ctest', action='append', default=[])
parser.add_argument('--qt', action='append', default=[])
parser.add_argument('--target', action='append', default=[])
parser.add_argument('--asan', action='store_true', help='Use an isolated AddressSanitizer debug build')
args = parser.parse_args()
selected = None

sdk = linux_qt_sdk()
selected = selection(args.suite, args.ctest, args.qt, product=product) if (args.suite or args.ctest or args.qt) else None
build = Path.home() / '.cache' / product.lower() / ('asan-build' if args.asan else 'build')
check_cmake_cache(ROOT,build)
if not (sdk / 'lib/cmake/Qt6/Qt6Config.cmake').exists():
    raise SystemExit('Existing Qt SDK not found; no packages downloaded: ' + str(sdk))
configure=['cmake', '-S', str(ROOT), '-B', str(build), '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=' + ('RelWithDebInfo' if args.asan else 'Release'), '-DCMAKE_PREFIX_PATH=' + str(sdk),
    '-DFRAME_FIRST_SCREEN_PROFILE=' + ('ON' if os.environ.get('FRAME_FIRST_SCREEN_PROFILE')=='1' else 'OFF')]
if args.asan:
    configure.extend(['-DCMAKE_CXX_FLAGS=-fsanitize=address -fno-omit-frame-pointer',
                      '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address',
                      '-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=address'])
scoped=bool((selected and not selected['full']) or args.target)
if scoped:request_codemodel(build)
subprocess.run(configure, check=True)
command=['cmake', '--build', str(build), '--parallel', os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL','2')]
if scoped:
    targets=selected_targets(build,configure,selected['ctest'] if selected else [],
        [*((row[0] for row in selected['qt']) if selected else ()),*args.target])
    targets=with_application_entry(build,targets,product=product)
    if targets:command.extend(['--target',*targets])
log = ROOT / 'dev/artifacts/windowing/linux-build.log'
log.parent.mkdir(parents=True, exist_ok=True)
with log.open('w', encoding='utf-8') as stream:
    result = subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT) if not scoped or targets else None
if result is not None and result.returncode:
    print(log.read_text(encoding='utf-8')[-6000:])
    raise SystemExit(result.returncode)
if (build / product).is_file():
    mapping = build / '.frame-source-root'
    temporary_mapping = build / '.frame-source-root.tmp'
    temporary_mapping.write_text(os.path.relpath(ROOT, build) + '\n', encoding='utf-8')
    temporary_mapping.replace(mapping)
print('Linux build:', build)
if selected and not selected['full']:
    env = dict(os.environ, LD_LIBRARY_PATH=str(sdk / 'lib'), QT_QPA_PLATFORM='offscreen')
    prefix = []
    if args.desktop:
        if not (os.environ.get('DISPLAY') or os.environ.get('WAYLAND_DISPLAY')):
            raise SystemExit('No Linux desktop display; cannot substitute offscreen acceptance')
        env.update(QT_QPA_PLATFORM='xcb' if os.environ.get('DISPLAY') else 'wayland',
                   FRAMELESS_FORCE_CUSTOM_CHROME='1')
        prefix = [sys.executable, str(ROOT / 'dev/tools/isolated_linux_desktop.py'), '--']
    for name in selected['ctest']:
        import time
        from qt_failure_retry import ctest_failure, write_failure
        started = time.time_ns()
        result = subprocess.run([*prefix, 'ctest', '--test-dir', str(build), '--output-on-failure',
                                 '--no-tests=error', '-R', ctest_pattern([name])], env=env)
        if result.returncode:
            write_failure(ROOT / 'dev/artifacts/acceptance/qt-retry-linux.json',
                          ctest_failure(build, name, started_ns=started))
            raise SystemExit(result.returncode)
    for executable, functions in selected['qt']:
        from qt_failure_retry import failed_methods, write_failure
        result = subprocess.run([*prefix, str(build / executable), *functions], env=env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        print(result.stdout, end='', flush=True)
        if result.returncode:
            methods = failed_methods(result.stdout, executable) or [executable + '::' + name for name in functions]
            write_failure(ROOT / 'dev/artifacts/acceptance/qt-retry-linux.json',
                          {'ctest': [], 'qt': methods, 'original_contract': executable})
            raise SystemExit(result.returncode)
    raise SystemExit(0)
if '--test' in sys.argv:
    env = dict(os.environ, LD_LIBRARY_PATH=str(sdk / 'lib'), QT_QPA_PLATFORM='offscreen')
    subprocess.run([sys.executable, '-m', 'unittest', 'discover', '-s',
                    str(ROOT/'dev/tests'), '-p', 'test_runtime_paths_gate.py'], check=True)
    subprocess.run([sys.executable, '-m', 'unittest', 'discover', '-s',
                    str(ROOT/'dev/tests'), '-p', 'test_windows_context_contract.py'], check=True)
    subprocess.run([sys.executable, '-m', 'unittest', 'discover', '-s',
                    str(ROOT/'dev/tests'), '-p', 'test_lifecycle_import.py'], check=True)
    for name in ('RuntimePathsTests', product+'Tests', 'ShadowCacheTests', 'tst_native_client_geometry'):
        subprocess.run([str(build / name)], env=env, check=True)
if '--desktop' in sys.argv:
    if not (os.environ.get('DISPLAY') or os.environ.get('WAYLAND_DISPLAY')):
        raise SystemExit('No Linux desktop display; desktop acceptance cannot run offscreen')
    env = dict(os.environ, LD_LIBRARY_PATH=str(sdk / 'lib'),
               QT_QPA_PLATFORM='xcb' if os.environ.get('DISPLAY') else 'wayland',
               FRAMELESS_FORCE_CUSTOM_CHROME='1')
    for name in (product+'Tests', 'WindowShellTests', 'ShadowCacheTests', 'TitleMenuTests', 'DesktopShortcutTests', 'AppearanceTests','FeatureControlsTests','ControlLifetimeTests','ReleaseSpacingTests','RuntimePolicyTests'):
        report=ROOT/'dev/artifacts/windowing'/('linux-desktop-'+name+'.txt')
        subprocess.run([sys.executable, str(ROOT / 'dev/tools/isolated_linux_desktop.py'),
                        '--', str(build/name), '-o', str(report)+',txt'], env=env, check=True)
        print(report.read_text(encoding='utf-8')[-700:])
    env['WIDGETS_UI_SCALE'] = '100'
    open_report=ROOT/'build/release/reports/window-open-events-data-linux.json'
    open_report.parent.mkdir(parents=True,exist_ok=True)
    subprocess.run([sys.executable, str(ROOT/'dev/tools/isolated_linux_desktop.py'),
                    '--', str(build/'WindowOpenBenchmark'), str(open_report)],env=env,check=True)
    env['FRAME_DIAG_SKIP_MEMORY_RELEASE'] = '1'
    report = ROOT/'dev/artifacts/windowing/linux-host-qpa.txt'
    subprocess.run([sys.executable, str(ROOT/'dev/tools/isolated_linux_desktop.py'),
                    '--', str(build/(product+'Acceptance')), '--acceptance', str(report)], env=env, check=True)
    print(report.read_text(encoding='utf-8')[-1000:])
    native_report=ROOT/'dev/artifacts/windowing/linux-native-gestures.json'
    subprocess.run([sys.executable, str(ROOT/'dev/tools/isolated_linux_desktop.py'),
                    '--', sys.executable, str(ROOT/'dev/tools/verify_linux_native_gestures.py'),
                    '--app', str(build/product), '--report', str(native_report)], env=env, check=True)
    print(native_report.read_text(encoding='utf-8')[-700:])
    tab_drag_report=ROOT/'dev/artifacts/windowing/linux-native-tab-drag.json'
    subprocess.run([sys.executable, str(ROOT/'dev/tools/isolated_linux_desktop.py'),
                    '--', sys.executable, str(ROOT/'dev/tools/verify_linux_native_tab_drag.py'),
                    '--test', str(build/'FolderTabsTests'), '--report', str(tab_drag_report)], env=env, check=True)
    print(tab_drag_report.read_text(encoding='utf-8')[-700:])
