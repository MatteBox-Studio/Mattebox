"""Resolve selected tests to actual CMake artifacts, without a feature whitelist."""
import json
import os
from pathlib import Path
import subprocess
import sys


def needs_owned_native_phase_tests(ctests=(), qt=(), targets=()):
    """Enable the private helper only for an explicit test selection."""
    executable = 'OwnedNativePhaseDispatchTests'
    return ('owned_native_phase_dispatch_contract' in ctests or executable in targets
            or any(item.split('::', 1)[0] == executable for item in qt))


def request_codemodel(build):
    query = Path(build) / '.cmake/api/v1/query/codemodel-v2'
    query.parent.mkdir(parents=True, exist_ok=True)
    query.touch()


def _read(directory, name):
    path = (directory / name).resolve()
    if not path.is_relative_to(directory.resolve()):
        raise ValueError('CMake reply escapes its owner')
    return json.loads(path.read_text(encoding='utf-8'))


def target_models(build):
    build = Path(build).resolve()
    reply = build / '.cmake/api/v1/reply'
    indices = list(reply.glob('index-*.json'))
    if not indices:
        raise ValueError('CMake did not produce the requested codemodel')
    index = json.loads(max(indices, key=lambda path: path.stat().st_mtime_ns).read_text(encoding='utf-8'))
    model = _read(reply, index['reply']['codemodel-v2']['jsonFile'])
    configurations = model['configurations']
    configuration = next((row for row in configurations if row['name'] == 'Release'), None)
    if configuration is None:
        if len(configurations) != 1:
            raise ValueError('Ambiguous CMake build configuration')
        configuration = configurations[0]
    return [_read(reply,reference['jsonFile']) for reference in configuration['targets']]


def artifact_targets(build):
    build=Path(build).resolve()
    artifacts, names = {}, set()
    for target in target_models(build):
        name = target['name']
        names.add(name)
        for artifact in target.get('artifacts', []):
            path = Path(artifact['path'])
            key = os.path.normcase(str((path if path.is_absolute() else build / path).resolve()))
            artifacts.setdefault(key, set()).add(name)
    return names, artifacts


def executable_artifact(build, name):
    """Resolve a selected executable from CMake, including private output dirs."""
    build = Path(build).resolve()
    matches = []
    for target in target_models(build):
        if target['name'] != name or target.get('type') != 'EXECUTABLE':
            continue
        for artifact in target.get('artifacts', []):
            path = Path(artifact['path'])
            path = (path if path.is_absolute() else build / path).resolve()
            if not path.is_relative_to(build):
                raise ValueError('CMake executable escapes its build directory')
            if path.name.casefold() in (name.casefold(), (name + '.exe').casefold()):
                matches.append(path)
    if len(matches) != 1:
        raise ValueError('Missing or ambiguous CMake executable artifact: ' + name)
    return matches[0]


def with_application_entry(build, selected, preserve=False, product=None):
    """A UI build also keeps its normal entry linked; backend-only checks stay narrow."""
    if product is None:
        from generate_application_info import load_application
        product=load_application(Path(__file__).resolve().parents[2]/'dev/config/application.json')['product']
    targets=target_models(build)
    by_name={row['name']:row for row in targets}
    by_id={row.get('id',row['name']):row for row in targets}
    if product not in by_name or not selected:return list(selected)
    def uses_ui(name):
        pending=[by_name.get(name,{})];seen=set()
        while pending:
            target=pending.pop();identity=target.get('id',target.get('name'))
            if identity in seen:continue
            seen.add(identity)
            if target.get('name')=='frame_ui':return True
            pending.extend(by_id.get(dep['id'],{}) for dep in target.get('dependencies',[]))
        return False
    return sorted(set(selected)|({product} if preserve or any(uses_ui(name) for name in selected) else set()))


def resolve(build, info, ctests, qt, traced=None):
    names, artifacts = artifact_targets(build)
    tests = {row['name']: row for row in info['tests']}
    result = set()
    for executable in qt:
        name = executable.split('::', 1)[0]
        if name not in names:
            raise ValueError('Unknown CMake executable target: ' + name)
        result.add(name)
    for name in ctests:
        if name not in tests:
            raise ValueError('Unknown CTest selection: ' + name)
        command = tests[name].get('command') or (traced or {}).get(name)
        if not command:
            raise ValueError('No build dependency metadata for CTest: ' + name)
        for position, argument in enumerate(command):
            if argument in names:
                result.add(argument)
            elif argument.startswith('$<TARGET_FILE:') and argument.endswith('>'):
                target = argument[len('$<TARGET_FILE:'):-1]
                if target not in names:
                    raise ValueError('Unknown generated target reference: ' + target)
                result.add(target)
            else:
                path = Path(argument)
                if path.is_absolute():
                    owned=artifacts.get(os.path.normcase(str(path.resolve())), ())
                    if position==0 and not owned and path.resolve().is_relative_to(Path(build).resolve()):
                        raise ValueError('CTest executable has no CMake build owner: '+argument)
                    result.update(owned)
    return sorted(result)


def _trace_commands(configure, files):
    command = [*configure, '--trace-expand', '--trace-format=json-v1']
    command.extend('--trace-source=' + name for name in sorted(files))
    tests = {}
    with subprocess.Popen(command, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='backslashreplace') as process:
        for line in process.stderr:
            try:
                event = json.loads(line)
            except ValueError:
                print(line, end='', file=sys.stderr)
                continue
            if event.get('cmd') != 'add_test':
                continue
            args = event['args']
            if args[0] == 'NAME':
                start = args.index('COMMAND') + 1
                stop = next((index for index in range(start, len(args))
                             if args[index] in ('CONFIGURATIONS', 'WORKING_DIRECTORY', 'COMMAND_EXPAND_LISTS')), len(args))
                tests[args[1]] = args[start:stop]
            else:
                tests[args[0]] = args[1:]
        if process.wait():
            raise subprocess.CalledProcessError(process.returncode, command)
    return tests


def selected_targets(build, configure, ctests=(), qt=()):
    info = json.loads(subprocess.run(['ctest', '--test-dir', str(build), '-C', 'Release', '--show-only=json-v1'],
                                    check=True, capture_output=True, text=True, encoding='utf-8').stdout)
    missing = [row for row in info['tests'] if row['name'] in ctests and not row.get('command')]
    traced = None
    if missing:
        # CTest omits commands for binaries not built yet. Trace only the
        # recorded definition files on this cold configure, not the whole SDK.
        graph = info['backtraceGraph']
        files = set()
        for row in missing:
            node = row.get('backtrace')
            while node is not None:
                frame = graph['nodes'][node]
                if 'file' in frame:
                    files.add(graph['files'][frame['file']])
                node = frame.get('parent')
        if not files:
            raise ValueError('Cold CTest selection has no definition trace')
        traced = _trace_commands(configure, files)
    result = resolve(build, info, ctests, qt, traced)
    print('Selected CMake targets: ' + (', '.join(result) if result else '(configure-only checks)'), flush=True)
    return result
