"""Frozen-source acceptance for the shared controls and native window shell."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from generate_application_info import load_application
from desktop_input_policy import require_interactive_desktop_authorization
from build_environment import run_background
from validation_suites import SCOPES, selection, ctest_pattern

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / 'dev/artifacts/acceptance'


def source_digest(root=None, *, publication=False):
    root=Path(root) if root is not None else ROOT
    digest = hashlib.sha256()
    if publication:
        paths=[]
        def repository(directory):
            names=subprocess.check_output(['git','-C',str(directory),'ls-files','--cached','--others','--exclude-standard','-z'])
            for name in set(names.decode('utf-8').split('\0'))- {''}:
                path=directory/name
                if path.is_dir() and not path.is_symlink():
                    if not (path/'.git').exists():
                        raise RuntimeError('Publication source directory is not an initialized repository')
                    repository(path)
                else:
                    paths.append(path)
        repository(root)
    else:
        paths = [root / name for name in ('CMakeLists.txt', 'AGENTS.md', 'README.md')]
        for directory in ('ui_runtime', 'dev/tools', 'dev/tests', 'dev/docs', 'dev/config', 'dev/assets', 'dev/third_party', 'dev/update_channel'):
            paths.extend(path for path in (root / directory).rglob('*')
                         if path.is_file() and '__pycache__' not in path.parts and '.git' not in path.parts and 'node_modules' not in path.parts)
    for path in sorted(paths,key=lambda value:value.relative_to(root).as_posix()):
        digest.update(path.relative_to(root).as_posix().encode('utf-8'))
        if publication:
            digest.update(b'\0')
            if not path.exists():
                digest.update(b'deleted\0')
                continue
        file_digest=hashlib.sha256()
        with path.open('rb') as stream:
            for block in iter(lambda:stream.read(256*1024),b''):
                file_digest.update(block)
        digest.update(file_digest.digest())
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--linux', action='store_true', help='Also run the existing Linux SDK pipeline from Windows')
    parser.add_argument('--suite', action='append', choices=SCOPES,
                        help='Required explicit scope; repeat to combine affected owners')
    parser.add_argument('--plan', action='store_true', help='Print selected checks without building or running')
    parser.add_argument('--ctest', action='append', default=[], help='Exact CTest name; repeat for affected contracts')
    parser.add_argument('--qt', action='append', default=[], help='Executable::testFunction; repeat to combine')
    parser.add_argument('--check', action='append', default=[], help='Repository Python check path')
    parser.add_argument('--python-test', action='append', default=[], help='unittest filename or glob under dev/tests')
    parser.add_argument('--rerun-failed', action='store_true', help='Retry the last captured failing Qt cases or indivisible CTest; diagnostic only')
    parser.add_argument('--phase', choices=('safe', 'all', 'linux'), default='safe',
                        help='Linux uses the input-isolated desktop; all still requires an authorized Windows session')
    args = parser.parse_args()
    if args.rerun_failed:
        if args.suite or args.ctest or args.qt or args.check or args.python_test or args.linux or args.phase == 'all':
            parser.error('--rerun-failed must be used alone with --phase safe or linux')
        retry = OUTPUT / ('qt-retry-linux.json' if args.phase == 'linux' or sys.platform != 'win32' else 'qt-retry-windows.json')
        try:
            previous = json.loads(retry.read_text(encoding='utf-8'))
            args.ctest = previous['ctest']; args.qt = previous['qt']
            if not isinstance(args.ctest, list) or not isinstance(args.qt, list) or not (args.ctest or args.qt):
                raise ValueError('empty or invalid retry')
        except (OSError, ValueError, KeyError, TypeError) as error:
            parser.error('No usable recorded failure to retry: ' + str(error))
    try:
        selected = selection(args.suite, args.ctest, args.qt, args.check, args.python_test, product=load_application(ROOT/'dev/config/application.json')['product'])
    except ValueError as error:
        parser.error(str(error))
    if args.rerun_failed:
        # The regular acceptance selection adds dependent suites. A retry is
        # explicitly diagnostic and must not silently repeat those suites.
        selected['ctest'] = list(dict.fromkeys(args.ctest))
        explicit = {}
        for item in args.qt:
            executable, function = item.split('::', 1)
            explicit.setdefault(executable, [])
            if function not in explicit[executable]: explicit[executable].append(function)
        selected['qt'] = list(explicit.items())
    for pattern in args.python_test:
        if not list((ROOT / 'dev/tests').glob(pattern)):
            parser.error('No Python tests match ' + pattern)
    for path in args.check:
        if not (ROOT / path).is_file():
            parser.error('Missing check: ' + path)
    if args.phase == 'all' and not selected['full']:
        parser.error('--phase all requires --suite full (authorized native Windows input)')
    if args.plan:
        print(json.dumps(dict(selected, linux=args.linux or args.phase == 'linux' or sys.platform != 'win32'), indent=2))
        return 0
    if args.phase == 'all':
        require_interactive_desktop_authorization()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    retry_paths = []
    if args.phase != 'linux' and sys.platform == 'win32': retry_paths.append(OUTPUT / 'qt-retry-windows.json')
    if args.phase == 'linux' or args.linux or sys.platform != 'win32': retry_paths.append(OUTPUT / 'qt-retry-linux.json')
    if not args.rerun_failed:
        for retry_path in retry_paths:
            retry_path.unlink(missing_ok=True)
    windows_failure_captured = False
    report = {'status': 'running', 'scope': args.phase, 'selection': selected, 'source_sha256': source_digest(), 'checks': [],
              'limits': ['Physical mixed-DPI monitors and Linux compositor acceptance remain separate.']}
    if args.phase != 'all':
        report['limits'].append('Windows native input and desktop presentation are not exercised by this scope.')
    if args.rerun_failed:
        report['limits'].append('Diagnostic retry only; passing it does not certify the original full contract or unrun checks.')
    target = OUTPUT / 'result.json'

    def save():
        target.write_text(json.dumps(report, indent=2), encoding='utf-8')

    def run(name, command, env=None):
        print(name, flush=True)
        log = OUTPUT / (name + '.log')
        with log.open('wb') as stream:
            result = run_background(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT)
        report['checks'].append({'name': name, 'exit_code': result.returncode, 'log': str(log)})
        save()
        if result.returncode:
            print(name + ' failed; see ' + str(log), file=sys.stderr)
        return result.returncode == 0

    save()
    try:
        for index, command in enumerate(selected['python']):
            run('selected-python-' + str(index), [sys.executable, *command])
        build_command=['cmd','/c',str(ROOT/'dev/tools/build_windows.cmd')]
        if not selected['full']:
            for name in selected['ctest']:build_command.extend(['--ctest',name])
            for executable, _ in selected['qt']:build_command.extend(['--qt',executable])
            if args.phase == 'all':build_command.extend(['--target',load_application(ROOT/'dev/config/application.json')['product']+'Acceptance'])
        windows_built = (selected['build'] and args.phase != 'linux' and sys.platform == 'win32'
                         and run('windows-build', build_command))
        if windows_built:
            env = dict(os.environ)
            env['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + env['PATH']
            ctest = r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
            if args.phase == 'safe':
                env['QT_QPA_PLATFORM'] = 'windows'
                env['QT_PLUGIN_PATH'] = str(ROOT / 'build') + ';' + r'C:\Qt\6.11.1\msvc2022_64\plugins'
                def isolated(name, command):
                    return run(name, [sys.executable, 'dev/tools/isolated_windows_desktop.py',
                        '--log', str(OUTPUT / (name + '-private.log')), '--', *command], env)
                if selected['full'] or selected['ctest']:
                    for name in ([None] if selected['full'] else selected['ctest']):
                        command = [ctest, '--test-dir', 'build', '--output-on-failure', '--no-tests=error']
                        if name:
                            command += ['-R', ctest_pattern([name])]
                        import time
                        started = time.time_ns()
                        okay = isolated('windows-isolated-contracts' + ('-' + name if name else ''), command)
                        if not okay:
                            from qt_failure_retry import ctest_failure, last_failed_contracts, write_failure
                            for failed in ([name] if name else last_failed_contracts(ROOT / 'build', started)):
                                write_failure(OUTPUT / 'qt-retry-windows.json', ctest_failure(ROOT / 'build', failed, ctest, started), merge=windows_failure_captured)
                                windows_failure_captured = True
                from cmake_test_targets import executable_artifact
                for executable, functions in selected['qt']:
                    result_path = OUTPUT / ('windows-' + executable + '-test.txt')
                    import time
                    started = time.time_ns()
                    okay = isolated('windows-' + executable, [str(executable_artifact(ROOT / 'build', executable)), *functions,
                        '-o', str(result_path) + ',txt'])
                    if not okay:
                        from qt_failure_retry import failed_methods, write_failure
                        try:
                            methods = failed_methods(result_path.read_text(encoding='utf-8', errors='replace'), executable) if result_path.stat().st_mtime_ns >= started else []
                        except OSError:
                            methods = []
                        write_failure(OUTPUT / 'qt-retry-windows.json', {'ctest': [], 'qt': methods or [executable + '::' + f for f in functions], 'original_contract': executable}, merge=windows_failure_captured)
                        windows_failure_captured = True
            else:
                import time
                started = time.time_ns()
                if not run('windows-contracts', [ctest, '--test-dir', 'build', '--output-on-failure'], env):
                    from qt_failure_retry import ctest_failure, last_failed_contracts, write_failure
                    for failed in last_failed_contracts(ROOT / 'build', started):
                        write_failure(OUTPUT / 'qt-retry-windows.json', ctest_failure(ROOT / 'build', failed, ctest, started), merge=windows_failure_captured)
                        windows_failure_captured = True
        if windows_built and args.phase == 'all':
            run('windows-native-caption-reference', [sys.executable, 'dev/tools/probe_native_caption.py'])
            for theme in ('dark', 'light'):
                command = [sys.executable, 'dev/tools/verify_widgets.py', '--continuous-only', '--dxgi']
                if theme == 'dark':
                    command.append('--dark')
                run('windows-presented-frames-' + theme, command)
            run('windows-desktop', [sys.executable, 'dev/tools/verify_widgets.py', '--settings',
                '--window-state-matrix','--drag-from-maximized','--maximize-window',
                '--resize-window', '--resize-matrix','--drag-caption'])
            run('windows-navigation-width', [sys.executable, 'dev/tools/verify_widgets.py',
                '--navigation-width', '--dark'])
            run('windows-large-caption-release', [sys.executable, 'dev/tools/verify_widgets.py',
                '--drag-caption','--caption-only','--drag-profile','natural','--drag-distance','large',
                '--drag-cycles','40','--caption-start-x','302','--caption-start-y','202',
                '--caption-size','1000','650','--caption-hover-controls','--dark'])
        if selected['build'] and (sys.platform != 'win32' or args.linux or args.phase == 'linux'):
            command = [sys.executable, 'dev/tools/build_linux.py', '--test', '--desktop']
            if not selected['full']:
                for scope in selected['scopes']:
                    command += ['--suite', scope]
                for option, values in (('--ctest', args.ctest), ('--qt', args.qt)):
                    for value in values:
                        command += [option, value]
            run('linux-build-contracts', command)
        report['final_source_sha256'] = source_digest()
        if report['source_sha256'] != report['final_source_sha256']:
            raise RuntimeError('Source changed during acceptance; results cannot certify the current tree')
        failures=[check['name'] for check in report['checks'] if check['exit_code']]
        if not report['checks']:
            raise RuntimeError('No checks executed; empty acceptance is not success')
        if failures:
            raise RuntimeError('Failed checks: ' + ', '.join(failures))
        report['status'] = 'passed-diagnostic-retry' if args.rerun_failed else 'passed-automated'
        if args.rerun_failed:
            for retry_path in retry_paths: retry_path.unlink(missing_ok=True)
    except Exception as error:
        report['status'] = 'failed'
        report['error'] = str(error)
        print(error, file=sys.stderr)
        return 1
    finally:
        save()
    print(('Diagnostic retry passed; original contract not certified for ' if args.rerun_failed else 'Acceptance passed for frozen source ') + report['source_sha256'])
    return 0


if __name__ == '__main__':
    from pipeline_resources import managed_entry
    managed_entry(ROOT, cache_root=Path.home() / '.cache/croundedframe' if sys.platform != 'win32' else None,
                  completion_report=OUTPUT / 'result.json')
    raise SystemExit(main())
