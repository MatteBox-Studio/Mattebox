"""Fail-closed public capability graph and custom event-route inventory.

This is an architectural gate, not a substitute for executing its behavior tests.
Qt backends are explicit delegation edges; drawing/factory reuse is insufficient.
The inventory is authored evidence and is never refreshed by build/validation.
"""
from collections import Counter
import json
from pathlib import Path
import re
from check_file_mutation_contract import body

AXES = {'input', 'activation', 'selection', 'drag', 'edit', 'popup', 'retirement', 'layout'}
HANDLERS = r'(?:eventFilter|event|mouse\w+Event|key\w+Event|wheelEvent|focus\w+Event|drag\w+Event|dropEvent|startDrag|hideEvent|leaveEvent)'
TARGET = r'(?:[A-Za-z_][A-Za-z0-9_-]*|\$\{FRAME_PRODUCT\}(?:Tests|Acceptance)?)'


def ctest_registration(cmake, contract):
    return re.search(r'add_test\(NAME\s+' + re.escape(contract) + r'\s+COMMAND\s+(' + TARGET + r')(?=\s|\))([^)]*)\)', cmake) if contract else None


def route_inventory(source):
    # Counts also catch adding another branch for an already observed event.
    events = Counter(re.findall(r'\bQEvent::(\w+)', source))
    handlers = Counter(re.findall(r'\b(' + HANDLERS + r')\s*\([^;{}]*\)\s*(?:override\s*)?\{', source))
    return {'events': dict(sorted(events.items())), 'handlers': dict(sorted(handlers.items()))}


def violations(root):
    path = root / 'dev/config/interaction_contracts.json'
    try:
        matrix = json.loads(path.read_text(encoding='utf-8'))
        assert matrix['schema'] == 1
        components, profiles, routes = (matrix[key] for key in ('components', 'profiles', 'event_routes'))
        assert all(isinstance(value, dict) for value in (components, profiles, routes))
    except (OSError, ValueError, KeyError, AssertionError, TypeError):
        return ['Missing or invalid mandatory interaction capability matrix']
    catalog = json.loads((root / 'dev/config/component_catalog.json').read_text(encoding='utf-8'))
    public = {row['api']: row for row in catalog['components']}
    errors = []
    if components.keys() != public.keys():
        errors.append('Interaction matrix must cover exactly every public component')
    cmake = (root / 'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
    for name, profile in profiles.items():
        if not isinstance(profile, dict) or set(profile.get('capabilities', {})) != AXES:
            errors.append(name + ': every capability needs an owner or explicit non-applicability'); continue
        for axis, binding in profile['capabilities'].items():
            if not isinstance(binding, dict) or not binding.get('reason'):
                errors.append(name + '/' + axis + ': missing ownership rationale'); continue
            if set(binding) == {'not_applicable', 'reason'} and binding['not_applicable'] is True:
                continue
            owner = binding.get('owner')
            native_parent = owner in {'QObject', 'QLayout'} and binding.get('backend') == 'qt-native'
            if (owner not in public and not native_parent) or not binding.get('backend') in {'public', 'qt-native'}:
                errors.append(name + '/' + axis + ': unregistered capability owner/backend')
        evidence = profile.get('evidence', [])
        if not evidence:
            errors.append(name + ': missing executable behavior evidence')
        for test in evidence:
            file, method, contract = (test.get(key, '') for key in ('file', 'method', 'ctest'))
            entry = root / file
            if (not file.startswith('dev/tests/') or not entry.is_file() or
                    not re.search(r'\bvoid\s+' + re.escape(method) + r'\s*\(', entry.read_text(encoding='utf-8')) or not method):
                errors.append(name + ': missing executable test ' + method)
            registration = ctest_registration(cmake, contract)
            if not registration:
                errors.append(name + ': missing CTest registration ' + contract)
            else:
                target = registration[1]
                target_sources = re.findall(r'(?:qt_add_executable|target_sources)\(\s*' + re.escape(target) + r'(?=\s|\))([^)]*)\)', cmake)
                if not any(file in sources for sources in target_sources):
                    errors.append(name + ': behavior test is not compiled into its registered CTest target')
                if '--acceptance-test' in registration[2] and method not in re.findall(r'--acceptance-test\s+(\w+)', registration[2]):
                    errors.append(name + ': CTest does not execute the registered behavior method')
    for api, names in components.items():
        if not isinstance(names, list) or not names or len(names) != len(set(names)) or any(name not in profiles for name in names):
            errors.append(api + ': missing or invalid capability profiles')
    observed = {}
    base = root / 'ui_runtime/cpp/ui'
    for file in base.rglob('*'):
        if file.suffix not in {'.cpp', '.h', '.hpp'}:
            continue
        inventory = route_inventory(file.read_text(encoding='utf-8'))
        if any(inventory.values()):
            observed[file.relative_to(base).as_posix()] = inventory
    if observed.keys() != routes.keys():
        errors.append('Custom event entry added/removed without interaction ownership review: ' +
                      ', '.join(sorted(observed.keys() ^ routes.keys())))
    for file, inventory in observed.items():
        row = routes.get(file, {})
        if row.get('inventory') != inventory:
            errors.append(file + ': event routes changed without capability matrix review')
        if row.get('profile') not in profiles or not row.get('reason'):
            errors.append(file + ': custom event adapter lacks an audited capability owner')
    for file in base.rglob('*.cpp'):
        source=file.read_text(encoding='utf-8')
        if file.name.startswith('file_') and file.relative_to(base).as_posix() != 'controls/file_drag_source.cpp' and re.search(r'\bWM_MOUSEACTIVATE\b', source):
            errors.append(file.relative_to(base).as_posix() + ': file-drag mouse activation belongs to FileDragSource')
        if re.search(r'\bstartSystemMove\s*\(',source):
            errors.append(str(file.relative_to(base))+': title dragging must enter FramelessWindow::beginTitleCommandMove')
        if re.search(r'\b(?:SendMessageW?|PostMessageW?|DefWindowProcW?)\s*\([^;]*\b(?:SC_MOVE|WM_NCLBUTTONDOWN|0x[Ff]012)\b',source):
            errors.append(str(file.relative_to(base))+': native caption dispatch belongs to the shared window owner')
        if 'titleButtonDragThreshold' in source:
            errors.append(str(file.relative_to(base))+': title drag admission must use Theme::titleDragThresholdExceeded')
    context_test=root/'dev/tests/popup_lifetime_test.cpp'
    if context_test.is_file():
        scope=body(context_test.read_text(encoding='utf-8'),'addressEditorContextMenuRetainsItsEditorAcrossRepeatedPopupSessions')
        if 'm_input.mouse(' not in scope or 'QContextMenuEvent' in scope:
            errors.append('External editor right-click evidence must use the native mouse route without manufacturing its context event')
    editor=body((base/'controls/text_input.cpp').read_text(encoding='utf-8'),'TextInput::contextMenuEvent')
    if re.search(r'(?:clipboard\s*\(\)\s*|\bclipboard\s*)->\s*(?:text|image|pixmap)\s*\(',editor):
        errors.append('Opening an editor context menu must query clipboard formats, never render the clipboard payload')
    shell_header=(root/'ui_runtime/cpp/runtime/file_shell_commands.h').read_text(encoding='utf-8')
    shell_source=(root/'ui_runtime/cpp/runtime/file_shell_commands.cpp').read_text(encoding='utf-8')
    local_source=(base/'models/local_files.cpp').read_text(encoding='utf-8')
    browser_source=(base/'controls/file_browser.cpp').read_text(encoding='utf-8')+(base/'controls/file_browser_tabs.cpp').read_text(encoding='utf-8')
    if not re.search(r'readDirectory\([^;]+PathRequestClass\s+requestClass\s*\);',shell_header):
        errors.append('Every directory read must explicitly classify foreground or speculative scheduling')
    for owner in ('foregroundNetworkPathWorkers','speculativeNetworkPathWorkers'):
        if owner not in shell_source:errors.append('Missing isolated remote directory scheduling owner: '+owner)
    if local_source.count('FileShellCommands::PathRequestClass::')<2:
        errors.append('Production directory reads must classify their scheduling lane')
    if browser_source.count('prepareLocation(')<2 or browser_source.count('{},true)')<2:
        errors.append('Tree/tab restoration must use the speculative directory lane')
    return errors


if __name__ == '__main__':
    errors = violations(Path(__file__).resolve().parents[2])
    if errors:
        raise SystemExit('\n'.join(errors))
    print('All public component capabilities and custom event adapters verified')
