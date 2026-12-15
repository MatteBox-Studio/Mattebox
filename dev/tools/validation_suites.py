"""Shared, explicit validation scopes; no filename guesses or implicit full runs."""

SCOPES = {
    'icons': {
        'python': ['dev/tools/check_icon_assets.py'],
        'qt': [('CRoundedFrameTests', ['appsGridUsesBrightNightPngWithUnchangedDotGeometry',
                                      'symbolsUseSharedThemeAssetsAtEveryDpi'])],
    },
    'appearance': {'ctest': ['appearance_contract', 'widgets_contract']},
    'controls': {'ctest': ['widgets_contract', 'shared_feature_controls',
                            'shared_control_lifetimes', 'release_card_spacing',
                            'shared_control_ownership', 'shared_control_gate_tests',
                            'resource_ownership_contract', 'resource_gate_adversarial',
                            'single_window_memory_contract', 'workspace_memory_contract']},
    'window': {'ctest': ['application_behavior_contract','native_window_shell', 'title_menu_contract','folder_tabs_contract','folder_tab_cache_contract',
                         'shadow_cache', 'tst_native_client_geometry',
                         'window_open_events', 'real_host_qpa']},
    'runtime': {'ctest': ['application_behavior_contract','runtime_policy_contract', 'runtime_paths_contract',
                          'runtime_paths_ownership', 'runtime_paths_gate_adversarial',
                          'lifecycle_import_contract', 'desktop_shortcut_contract']},
    'packaging': {'python': ['-m', 'unittest', 'discover', '-s', 'dev/tests',
                             '-p', 'test_release_packaging.py']},
    'tooling': {'python': ['-m', 'unittest', 'discover', '-s', 'dev/tests',
                           '-p', 'test_acceptance_runner.py']},
    'cleanup': {'python': ['-m','pytest','-p','no:cacheprovider','dev/tests/test_dev_cache_cleanup.py','-q']},
    'full': {},
}


# Public owners may share geometry/input invariants across executable fixtures.
# Expand authored dependencies for every entry point, including Linux and --plan.
CONTRACT_DEPENDENCIES = {
    'document_preview_contract': {
        'ctest': ['document_preview_real_entry_contract','file_browser_contract','field_raster_contract',
                  'shared_control_lifetimes','single_window_memory_contract','workspace_memory_contract',
                  'shared_control_gate_tests'],
    },
    'folder_tabs_contract': {
        'ctest': ['native_window_shell','title_menu_contract','popup_lifetime_contract','shared_control_lifetimes','single_window_memory_contract','workspace_memory_contract','application_behavior_contract','folder_tab_cache_contract'],
        'qt': [('FieldRasterTests',['openBottomOutlineRetainsTheOtherPhysicalEdges','physicalEdgeClipNeverPaintsBeyondOnePixel','horizontalEdgeFadeMatchesTheSharedVerticalCurve','inactiveTabsRestoreBeforeTheirFirstSubmittedRows'])],
    },
    'tile_thumbnails_contract': {
        'ctest': ['normal_image_codec_contract','image_decode_contract'],
        'qt': [('FileBrowserTests', [
            'circularSelectionUsesPaintedVisibleItemsInEveryMode',
            'selectionModifiersExpansionAndEdgeScrollShareOwner']),
               ('FileHitTests', ['projectedRowsNeverInheritTheWholeViewsHoverOrSelectionState']),
               ('FileSynchronizationTests', ['wheelThenMoveDropPreservesTheScrolledViewport']),
               ('FieldRasterTests', ['aScrolledMoveKeepsItsAnchorInEveryPaintedFrame'])],
    },
}

FULL_FIXTURE_CONTRACTS={'FileBrowserTests':'file_browser_contract','FileHitTests':'file_hit_contract','FileSynchronizationTests':'file_synchronization_contract','FieldRasterTests':'field_raster_contract'}

def expand_dependencies(result):
    pending=list(result['ctest']);visited=set()
    while pending:
        name=pending.pop(0)
        if name in visited:continue
        visited.add(name)
        for kind,values in CONTRACT_DEPENDENCIES.get(name,{}).items():
            if kind=='qt':
                for executable,functions in values:
                    if FULL_FIXTURE_CONTRACTS.get(executable) in result['ctest']:continue
                    entry=next((row for row in result['qt'] if row[0]==executable),None)
                    if entry is None:entry=(executable,[]);result['qt'].append(entry)
                    for function in functions:
                        if function not in entry[1]:entry[1].append(function)
            else:
                for value in values:
                    if value not in result[kind]:
                        result[kind].append(value)
                        if kind=='ctest':pending.append(value)


def selection(scopes, ctests=(), qt=(), checks=(), python_tests=(), product=None):
    """Union scopes without duplicates; full cannot silently swallow a narrow scope."""
    if product is None:
        from pathlib import Path
        from generate_application_info import load_application
        product=load_application(Path(__file__).resolve().parents[2]/'dev/config/application.json')['product']
    scopes = list(dict.fromkeys(scopes or []))
    if any(scope not in SCOPES for scope in scopes):
        raise ValueError('Select at least one known validation suite')
    if 'full' in scopes and (len(scopes) != 1 or ctests or qt or checks or python_tests):
        raise ValueError('full must be selected alone')
    result = {'scopes': scopes, 'python': [], 'qt': [], 'ctest': [],
              'full': scopes == ['full']}
    import copy
    for scope in scopes:
        for kind, values in copy.deepcopy(SCOPES[scope]).items():
            values = [values] if kind == 'python' else values
            for value in values:
                if kind == 'qt' and value[0] == 'CRoundedFrameTests': value = (product+'Tests', value[1])
                if value not in result[kind]:
                    result[kind].append(value)
    for name in ctests:
        if not name or any(character not in 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-' for character in name):
            raise ValueError('--ctest requires an exact CTest name, not a regular expression')
        if name not in result['ctest']:
            result['ctest'].append(name)
    for value in qt:
        executable, separator, function = value.partition('::')
        method, tagged, dataset = function.partition(':')
        import re
        valid_dataset = not tagged or re.fullmatch(r'[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}', dataset)
        if not separator or not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]*', executable) or not method.isidentifier() or not valid_dataset:
            raise ValueError('--qt requires Executable::testFunction[:dataset]')
        entry = next((entry for entry in result['qt'] if entry[0] == executable), None)
        if entry is None:
            entry = (executable, [])
            result['qt'].append(entry)
        if function not in entry[1]:
            entry[1].append(function)
    from pathlib import PurePosixPath
    for check in checks:
        path = PurePosixPath(check)
        if '..' in path.parts or path.is_absolute() or path.suffix != '.py' or path.parts[:2] not in (('dev', 'tools'), ('dev', 'tests')):
            raise ValueError('--check requires a repository dev/tools or dev/tests Python path')
        if [check] not in result['python']:
            result['python'].append([check])
    for pattern in python_tests:
        if '/' in pattern or '\\' in pattern or not pattern.endswith('.py'):
            raise ValueError('--python-test requires a test filename or glob')
        command = ['-m', 'unittest', 'discover', '-s', 'dev/tests', '-p', pattern]
        if command not in result['python']:
            result['python'].append(command)
    if not result['full'] and not any(result[kind] for kind in ('python', 'qt', 'ctest')):
        raise ValueError('Select affected tests explicitly; full validation is never implicit')
    expand_dependencies(result)
    result['build'] = bool(result['full'] or result['qt'] or result['ctest'])
    result['native_gestures'] = result['full']
    return result


def ctest_pattern(names):
    import re
    return '^(' + '|'.join(re.escape(name) for name in names) + ')$'
