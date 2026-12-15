"""Bounded external sampling of an owned isolated mixed-workload process tree.

Requires the mixed HostAcceptance test in the normal application executable.
Preparation or --plan output is not a runtime acceptance result.
"""
import argparse
import hashlib
from collections import OrderedDict
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import re
from generate_application_info import load_application
from native_memory_regions import private_resident_bytes

ROOT = Path(__file__).resolve().parents[2]


def owned_process_role(executable, image, arguments, product, windows):
    """Admit only the owned executable, its product helpers, and diagnostics."""
    helper_options = {
        '--file-shell-window-host': 'shell-window-registration',
        '--file-shell-host': 'shell-command-worker',
        '--file-shell-artwork-host': 'shell-artwork',
        '--mime-classifier-host': 'mime-classifier',
        '--mime-classifier-session': 'mime-classifier',
        '--file-image-preview-host': 'image-preview',
        '--native-file-operation-host': 'native-file-operation',
        '--file-lock-resolution-host': 'file-lock-resolution',
    }
    helper_kind = next((kind for option, kind in helper_options.items() if option in arguments), None)
    suffix = '.exe' if windows else ''
    if image.parent != executable.parent:
        return None, None
    if image == executable:
        return ('helper', helper_kind) if helper_kind else ('main', None)
    if helper_kind and image == executable.parent / (product + suffix):
        return 'helper', helper_kind
    if image == executable.parent / ('FrameDiagnostics' + suffix):
        return 'diagnostic', None
    return None, None


def parse_linux_private_residency(text):
    values = {}
    for line in text.splitlines():
        name, separator, value = line.partition(':')
        if separator and name in {'Private_Clean', 'Private_Dirty'}:
            try:
                values[name] = int(value.strip().split()[0]) * 1024
            except (ValueError, IndexError):
                return None
    if set(values) != {'Private_Clean', 'Private_Dirty'}:
        return None
    return values['Private_Dirty'], values['Private_Clean']


def linux_private_residency(pid):
    try:
        text = Path('/proc', str(pid), 'smaps_rollup').read_text(encoding='ascii')
    except OSError:
        return None
    return parse_linux_private_residency(text)


def completed_workload(output, test, single, windows=8):
    log = output / 'host-test.txt'
    if not log.is_file() or not re.search(
            r'^PASS\s*:\s*HostAcceptance::' + re.escape(test) + r'\(\)',
            log.read_text(encoding='utf-8', errors='replace'), re.MULTILINE):
        return False
    if test != 'mixedUserOperationsKeepResourceLifetimesBounded':
        return True
    try:
        report = json.loads((output / 'host.json').read_text(encoding='utf-8'))
        target = 1 if single else windows
        live_stage = str(target) + '-live-windows-preview-complete'
        return (report.get('singleMainWindow') is single and report.get('liveWindowTarget') == target
                and report.get('autoTrim') is False
                and (single or any(row.get('stage') == live_stage
                                   for row in report.get('mainProcessSamples', [])))
                and any(row.get('stage') == 'natural-idle-32-seconds'
                        for row in report.get('mainProcessSamples', [])))
    except (OSError, ValueError, AttributeError):
        return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', action='store_true')
    parser.add_argument('--exe', type=Path)
    parser.add_argument('--fixtures', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--single', action='store_true')
    parser.add_argument('--windows', type=int, default=8, help='Total live window target for workspace mode (2..16)')
    parser.add_argument('--attribute-helpers', action='store_true', help='Record request type in the owned host diagnostic log')
    parser.add_argument('--capture-regions', action='store_true', help='On Linux, retain grouped mappings when the main-process USS reaches a new MiB high')
    parser.add_argument('--test', default='mixedUserOperationsKeepResourceLifetimesBounded', choices=('mixedUserOperationsKeepResourceLifetimesBounded','imageCodecPathsMatchTheNormalEntryAndItsHelper','realTreeTabMemoryLifecycle'))
    parser.add_argument('--seconds', type=int, default=600)
    args = parser.parse_args()
    if not 2 <= args.windows <= 16:
        raise SystemExit('--windows must be between 2 and 16')
    if not args.run:
        print('Plan only: isolated actual host acceptance, streaming20ms process-tree samples; no cache trim or user-window interaction.')
        return
    import psutil  # existing environment dependency; never install at runtime
    tree_tabs = args.test == 'realTreeTabMemoryLifecycle'
    if not args.exe or not args.output or (not tree_tabs and not args.fixtures):
        raise SystemExit('--exe and --output are required; mixed and codec tests also need --fixtures')
    executable, output = args.exe.resolve(), args.output.resolve()
    product = load_application(ROOT / 'dev/config/application.json')['product']
    fixtures = args.fixtures.resolve() if args.fixtures else None
    if not executable.is_file() or (fixtures is not None and not (fixtures / 'workload.json').is_file()):
        raise SystemExit('Compiled host and verified fixture layout required')
    if output.exists():
        raise SystemExit('Use a fresh evidence directory; preserve prior results')
    output.mkdir(parents=True)
    binary_hash = hashlib.sha256(executable.read_bytes()).hexdigest()
    fixture_hash = hashlib.sha256((fixtures / 'workload.json').read_bytes()).hexdigest() if fixtures else None
    environment = dict(os.environ)
    environment.pop('QT_PLUGIN_PATH', None)
    environment.pop('QT_QPA_PLATFORM_PLUGIN_PATH', None)
    environment.pop('FRAME_WORKLOAD_HELPER_ATTRIBUTION', None)
    if args.attribute_helpers:
        environment['FRAME_WORKLOAD_HELPER_ATTRIBUTION'] = '1'
    if fixtures is not None:
        environment['FRAME_MIXED_FIXTURES'] = str(fixtures)
    environment['FRAME_MIXED_MEMORY_REPORT'] = str(output / 'host.json')
    environment['FRAME_MEMORY_SINGLE_WINDOW'] = '1' if args.single else '0'
    environment['FRAME_MEMORY_WINDOW_COUNT'] = '1' if args.single else str(args.windows)
    environment.pop('FRAME_MEMORY_CACHE_ABLATION', None)
    environment.pop('FRAME_MEMORY_CONTINUOUS', None)  # no second high-rate sampler
    app = [str(executable), '--acceptance', str(output / 'host-test.txt'),
           '--acceptance-test', args.test]
    if os.name == 'nt':
        tool = ROOT / 'dev/tools/isolated_windows_desktop.py'
        command = [sys.executable, str(tool), '--timeout', str(args.seconds), '--log', str(output / 'desktop.log'), '--', *app]
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        options = {'startupinfo': startup, 'creationflags': subprocess.CREATE_NO_WINDOW}
    else:
        tool = ROOT / 'dev/tools/isolated_linux_desktop.py'
        command = [sys.executable, str(tool), '--timeout', str(args.seconds), '--', *app]
        options = {}
    history = OrderedDict()
    aggregate = {}
    peak_breakdowns = {}
    region_snapshots = []
    captured_main_uss = 0
    start = time.monotonic()
    last, maximum_gap, count = start, 0., 0
    with (output / 'launcher.log').open('wb') as launcher, (output / 'samples.jsonl').open('w', encoding='utf-8', buffering=65536) as samples:
        process = subprocess.Popen(command, cwd=ROOT, env=environment, stdout=launcher, stderr=subprocess.STDOUT, **options)
        parent = psutil.Process(process.pid)
        while process.poll() is None:
            now = time.monotonic()
            maximum_gap = max(maximum_gap, now - last)
            last = now
            owned = []
            try:
                descendants = parent.children(recursive=True)
            except psutil.Error:
                descendants = []
            for child in descendants:
                try:
                    image=Path(child.exe()).resolve()
                    identity = (child.pid, child.create_time())
                    arguments = child.cmdline()
                    role, helper_kind = owned_process_role(executable, image, arguments, product, os.name == 'nt')
                    if role is None:
                        continue
                    memory = child.memory_info()
                    row = {'pid': child.pid, 'birth': identity[1], 'role': role, 'rssBytes': memory.rss}
                    if helper_kind: row['helperKind'] = helper_kind
                    if os.name == 'nt':
                        row['privateCommitBytes'] = memory.private
                        resident = private_resident_bytes(child.pid)
                        if resident is not None:
                            row['privateResidentBytes'] = resident
                        else:
                            row['privateResidentUnavailable'] = True
                    else:
                        # Match Windows private working-set semantics with
                        # non-shareable dirty residency. Keep Linux USS and
                        # reclaimable file-backed private-clean pages visible.
                        row['ussBytes'] = child.memory_full_info().uss
                        residency = linux_private_residency(child.pid)
                        if residency is None:
                            row['privateResidentUnavailable'] = True
                        else:
                            row['privateResidentBytes'], row['privateCleanBytes'] = residency
                        if args.capture_regions and role == 'main' and row['ussBytes'] >= captured_main_uss + 1024*1024:
                            captured_main_uss = row['ussBytes']
                            grouped = {}
                            for mapping in child.memory_maps(grouped=True):
                                private = mapping.private_clean + mapping.private_dirty
                                if not private:
                                    continue
                                key = mapping.path or '[anonymous]'
                                item = grouped.setdefault(key, {'path': key, 'privateCleanBytes': 0, 'privateDirtyBytes': 0, 'rssBytes': 0, 'sizeBytes': 0})
                                item['privateCleanBytes'] += mapping.private_clean
                                item['privateDirtyBytes'] += mapping.private_dirty
                                item['rssBytes'] += mapping.rss
                                item['sizeBytes'] += mapping.size
                            region_snapshots.append({'elapsedMs': (now-start)*1000, 'pid': child.pid,
                                'ussBytes': row['ussBytes'],
                                'mappings': sorted(grouped.values(), key=lambda item: item['privateCleanBytes']+item['privateDirtyBytes'], reverse=True)})
                    row['threads'] = child.num_threads()
                    cpu = child.cpu_times()
                    row['cpuSeconds'] = cpu.user + cpu.system
                    if os.name == 'nt':
                        row['handles'] = child.num_handles()
                    else:
                        row['fds'] = child.num_fds()
                    if not child.is_running() or child.create_time() != identity[1]:
                        continue  # fail closed if the PID exited or was reused
                    owned.append(row)
                    retained = history.setdefault(identity, {'pid': child.pid, 'birth': identity[1], 'role': role})
                    if helper_kind: retained['helperKind'] = helper_kind
                    for key in ('rssBytes', 'privateCommitBytes', 'privateResidentBytes', 'privateCleanBytes', 'ussBytes', 'threads', 'handles', 'fds', 'cpuSeconds'):
                        if key in row:
                            retained[key + 'ObservedMax'] = max(retained.get(key + 'ObservedMax', 0), row[key])
                    history.move_to_end(identity)
                    while len(history) > 512:
                        history.popitem(last=False)
                except (psutil.Error, OSError):
                    continue
            totals = {}
            for key in ('rssBytes', 'privateCommitBytes', 'privateResidentBytes', 'privateCleanBytes', 'ussBytes'):
                if owned and all(key in row for row in owned):
                    totals[key] = sum(row.get(key, 0) for row in owned)
                    maximum = key + 'ObservedMax'
                    if totals[key] > aggregate.get(maximum, 0):
                        aggregate[maximum] = totals[key]
                        peak_breakdowns[key] = {'elapsedMs': (now-start)*1000, 'processes': owned}
            samples.write(json.dumps({'epochNs': time.time_ns(), 'elapsedMs': (now-start)*1000, 'processes': owned, 'totals': totals}) + '\n')
            count += 1
            if now - start > args.seconds + 30:
                # The common isolated-desktop owner owns timeout/cleanup. Never
                # enumerate or terminate any unrelated/installed application.
                raise TimeoutError('Isolated launcher exceeded its own bounded timeout; inspect launcher.log')
            time.sleep(.02)
        code = process.wait()
    completed = completed_workload(output, args.test, args.single, args.windows)
    report = {'exitCode': code, 'workloadCompleted': completed, 'samples': count, 'requestedIntervalMs': 20, 'maxObservedGapMs': maximum_gap*1000,
              'executable': str(executable), 'executableSha256': binary_hash,
              'executableUnchanged': hashlib.sha256(executable.read_bytes()).hexdigest() == binary_hash,
              'fixtureManifestSha256': fixture_hash,
              'singleMainWindow': args.single, 'liveWindowTarget': 1 if args.single else args.windows,
              'helperAttributionEnabled': args.attribute_helpers, 'aggregate': aggregate, 'peakBreakdowns': peak_breakdowns,
              'regionSnapshots': region_snapshots,
              'processes': list(history.values()),
              'scope': 'owned application and FrameDiagnostics descendants with verified image directory; excludes Python/X11 validation harness and unrelated installed windows',
              'peakSemantics': 'observed simultaneous samples, not exact transient high-water marks; do not sum per-process maxima',
              'rssSemantics': 'sum may double-count shared pages; private commit and USS have distinct platform meanings',
              'privateResidentSemantics': 'Windows kernel PROCESS_MEMORY_COUNTERS_EX2 private working set; Linux smaps_rollup Private_Dirty; aggregate omitted unless every observed process supplies the metric',
              'linuxUssSemantics': 'Linux USS is retained separately as ussBytes, including reclaimable file-backed Private_Clean pages that Windows private working set does not count',
              'observerRetention': 'streamed samples; at most512 compact process-summary records'}
    (output / 'process-tree.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(report, indent=2))
    raise SystemExit(code or (0 if report['executableUnchanged'] and completed else 2))


if __name__ == '__main__':
    if '--run' in sys.argv:
        from pipeline_resources import managed_entry
        managed_entry(ROOT)
    main()
