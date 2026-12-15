"""Compare MIME prewarming in isolated, identical tree-to-tile workloads.

Diagnostic evidence only. The caller supplies an existing read-only directory
and a freshly built WorkspaceMemoryTests executable. No builds or cache clears.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
from generate_application_info import load_application
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
PRODUCT=load_application(ROOT/'dev/config/application.json')['product']


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def directory_stamp(directory):
    rows = []
    with os.scandir(directory) as entries:
        for entry in entries:
            stat = entry.stat(follow_symlinks=False)
            rows.append((entry.name, stat.st_size, stat.st_mtime_ns, stat.st_mode))
    encoded = json.dumps(sorted(rows), ensure_ascii=True, separators=(',', ':')).encode('ascii')
    return {'entries': len(rows), 'sha256': hashlib.sha256(encoded).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--exe', type=Path, default=ROOT / 'build/WorkspaceMemoryTests.exe')
    parser.add_argument('--repeat', type=int, default=2, choices=(1, 2, 3))
    args = parser.parse_args()
    if sys.platform != 'win32':
        raise SystemExit('This diagnostic currently requires the owned Windows desktop runner.')
    import psutil
    from native_memory_regions import private_resident_bytes
    directory, executable, output = args.directory.resolve(), args.exe.resolve(), args.output.resolve()
    if not directory.is_dir() or not executable.is_file() or output.exists():
        raise SystemExit('Provide an existing directory and built executable and a fresh output directory.')
    output.mkdir(parents=True)
    baseline = directory_stamp(directory)
    exe_hash = sha256(executable)
    app = executable.parent / (PRODUCT+'.exe')
    if not app.is_file():
        raise SystemExit('The matching helper executable is missing beside the test.')
    app_hash = sha256(app)
    results = []
    for iteration in range(args.repeat):
        for variant in (('after', 'warm') if iteration % 2 == 0 else ('warm', 'after')):
            prefix = output / f'{iteration + 1}-{variant}'
            environment = os.environ.copy()
            environment.update({'FRAME_MIME_PROBE_ROOT': str(directory), 'FRAME_MIME_PROBE_VARIANT': variant,
                                'FRAME_MIME_PROBE_OUTPUT': str(prefix) + '.json', 'QT_QPA_PLATFORM': 'windows',
                                'QT_PLUGIN_PATH': str(executable.parent) + r';C:\Qt\6.11.1\msvc2022_64\plugins'})
            environment['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + environment.get('PATH', '')
            command = [sys.executable, str(ROOT / 'dev/tools/isolated_windows_desktop.py'),
                       '--timeout', '120', '--log', str(prefix) + '-desktop.json', '--', str(executable),
                       'diagnosticTileMimePrewarm', '-o', str(prefix) + '-test.txt,txt']
            startup = subprocess.STARTUPINFO()
            startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            with (output / f'{iteration + 1}-{variant}-launcher.log').open('wb') as log, \
                    (output / f'{iteration + 1}-{variant}-samples.jsonl').open('w', encoding='utf-8') as samples:
                process = subprocess.Popen(command, cwd=ROOT, env=environment, stdout=log, stderr=subprocess.STDOUT,
                                           startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
                owner = psutil.Process(process.pid)
                maximum, missing, count = 0, 0, 0
                while process.poll() is None:
                    rows = []
                    try:
                        children = owner.children(recursive=True)
                    except psutil.Error:
                        children = []
                    roots = []
                    for child in children:
                        try:
                            if Path(child.exe()).resolve() == executable:
                                roots.append(child)
                        except (OSError, psutil.Error):
                            missing += 1
                    owned = {}
                    for root in roots:
                        try:
                            for child in [root, *root.children(recursive=True)]:
                                owned[child.pid] = child
                        except psutil.Error:
                            missing += 1
                    for child in owned.values():
                        try:
                            image = Path(child.exe()).resolve()
                            identity = child.create_time()
                            resident = private_resident_bytes(child.pid)
                            if resident is None:
                                missing += 1
                            else:
                                commit = child.memory_info().private
                                if child.create_time() == identity:
                                    rows.append({'pid': child.pid, 'birth': identity, 'image': image.name,
                                                 'privateResidentBytes': resident, 'privateCommitBytes': commit})
                        except (OSError, psutil.Error):
                            missing += 1
                    total = sum(row['privateResidentBytes'] for row in rows)
                    maximum = max(maximum, total)
                    samples.write(json.dumps({'epochMs': time.time_ns() // 1000000, 'processes': rows,
                                              'privateResidentBytes': total}) + '\n')
                    count += 1
                    time.sleep(.02)
                code = process.wait()
            report_path = Path(str(prefix) + '.json')
            test_path = Path(str(prefix) + '-test.txt')
            success = (code == 0 and report_path.is_file() and test_path.is_file() and
                       'PASS   : WorkspaceMemoryTests::diagnosticTileMimePrewarm()' in
                       test_path.read_text(encoding='utf-8', errors='replace'))
            results.append({'variant': variant, 'iteration': iteration + 1, 'success': success,
                            'sampleCount': count, 'missingProcessSamples': missing,
                            'sampledPeakPrivateResidentBytes': maximum,
                            'report': report_path.name, 'samples': prefix.name + '-samples.jsonl'})
            if not success or directory_stamp(directory) != baseline or sha256(executable) != exe_hash or sha256(app) != app_hash:
                raise SystemExit('Diagnostic failed or inputs changed; preserve the partial evidence directory.')
    report = {'diagnosticOnly': True, 'directory': str(directory), 'directoryStamp': baseline,
              'testSha256': exe_hash, 'helperSha256': app_hash, 'samplingIntervalMs': 20,
              'limitations': ['Qt exposes no noninitializing MIME-provider state query',
                              'Sampled process-tree peaks are lower bounds',
                              'Prewarm shifts work and is not production acceptance',
                              'This test entry is not a normal installed launch'], 'runs': results}
    (output / 'summary.json').write_text(json.dumps(report, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
