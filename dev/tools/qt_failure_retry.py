"""Capture exact Qt failures without treating a diagnostic retry as acceptance."""
import json
from pathlib import Path
import re
import subprocess

FAILURE = re.compile(r'^FAIL!\s*:\s*([A-Za-z][A-Za-z0-9_]*)::([A-Za-z_][A-Za-z0-9_]*)(?:\(([^()]*)\))?', re.MULTILINE)
DATASET = re.compile(r'[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}\Z')


def failed_methods(text, executable):
    methods = []
    for match in FAILURE.finditer(text):
        method, dataset = match.group(2), match.group(3)
        if method in ('initTestCase', 'cleanupTestCase'):
            return []
        # A Qt class name need not equal its executable name. The CTest command
        # owns the executable; data tags are optional and may need full-method retry.
        item = executable + '::' + method
        if dataset and DATASET.fullmatch(dataset):
            item += ':' + dataset
        if item not in methods:
            methods.append(item)
    return methods


def ctest_failure(build, name, ctest='ctest', started_ns=0):
    command = [ctest, '--test-dir', str(build), '--show-only=json-v1', '-R', '^' + re.escape(name) + '$']
    try:
        tests = json.loads(subprocess.check_output(command, text=True))['tests']
        if len(tests) != 1:
            raise ValueError('CTest did not identify one test')
        args = tests[0]['command']
        output = next(args[i + 1] for i, value in enumerate(args[:-1]) if value == '-o')
        path = Path(output.rsplit(',', 1)[0])
        if path.stat().st_mtime_ns < started_ns:
            raise ValueError('Stale Qt result')
        executable = Path(args[0]).stem
        methods = failed_methods(path.read_text(encoding='utf-8', errors='replace'), executable)
        if methods:
            return {'ctest': [], 'qt': methods, 'original_contract': name}
    except (OSError, ValueError, KeyError, IndexError, StopIteration, subprocess.SubprocessError):
        pass
    # Crashes, startup failures and non-Qt tests cannot be narrowed safely.
    return {'ctest': [name], 'qt': [], 'original_contract': name}


def last_failed_contracts(build, started_ns=0):
    path = Path(build) / 'Testing/Temporary/LastTestsFailed.log'
    try:
        if path.stat().st_mtime_ns < started_ns:
            return []
        names = []
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            number, separator, name = line.partition(':')
            if separator and number.isdigit() and re.fullmatch(r'[A-Za-z0-9_-]+', name) and name not in names:
                names.append(name)
        return names
    except OSError:
        return []


def write_failure(path, failure, merge=False):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if merge and path.exists():
        previous = json.loads(path.read_text(encoding='utf-8'))
        for kind in ('ctest', 'qt'):
            failure[kind] = list(dict.fromkeys(previous[kind] + failure[kind]))
    path.write_text(json.dumps(failure, indent=2) + '\n', encoding='utf-8')
