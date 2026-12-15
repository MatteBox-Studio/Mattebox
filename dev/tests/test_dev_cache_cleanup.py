import os
from pathlib import Path
import subprocess
import time

import pytest

from dev.tools import clean_dev_cache as cleanup


@pytest.fixture(autouse=True)
def isolate_native_cache(tmp_path,monkeypatch):
    monkeypatch.setattr(cleanup,'native_cache_root',lambda:tmp_path/'native-cache')


def test_release_container_retains_only_actual_ui_build_roots(workspace):
    root,temp=workspace
    kept=[file(root,'build/release/windows/ui_runtime/compiled.obj'),
          file(root,'build/release/linux/ui_runtime/compiled.o'),
          file(root,'build/_install/lib/cmake/qmsetup/config.cmake'),
          file(root,'build/qt_windows_backend/plugin.dll')]
    junk=[file(root,'build/release/staging/failed/runtime.exe'),
          file(root,'build/release/reports/old/capture.png'),
          file(root,'build/release/unrecognized-run/compiled.obj'),
          file(root,'build/process_probe.exe'),file(root,'build/process_probe.obj')]
    items,_=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    paths={Path(item.path) for item in items}
    assert paths=={junk[0].parent,junk[1].parent,junk[2].parent,junk[3],junk[4]}
    assert all(not any(path==p or path in p.parents for path in paths) for p in kept)


def test_nested_delivery_archive_does_not_retain_neighboring_junk(workspace):
    root,temp=workspace
    package=file(root,'dist/backup/current/Application-v1.2-release-win-x64-0123456789ab.7z')
    junk=file(root,'dist/backup/current/diagnostic.log')
    items,_=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    assert {Path(item.path) for item in items}=={junk}
    assert package.exists()


def test_native_cache_reuses_exclusions_without_scanning_temp_twice(workspace,monkeypatch):
    root,temp=workspace;cache=cleanup.native_cache_root();cache.mkdir()
    file(cache,'build/ui_runtime/compiled.o');junk=file(cache,'build/new-run/log')
    monkeypatch.setattr(cleanup,'contained',lambda *args:None)
    import types
    monkeypatch.setattr(cleanup,'os',types.SimpleNamespace(name='posix'))
    calls=[]
    original=cleanup.plan
    def observe(*args,**options):
        calls.append(options.get('include_temp',True));return [],[]
    monkeypatch.setattr(cleanup,'plan',observe)
    cleanup.workspace_plan(root,temp,0,[],set(),full_scope=True)
    assert calls==[True,False]


@pytest.mark.skipif(os.environ.get('DEV_CLEAN_GUI_TEST')!='1',reason='Owned native desktop GUI stage')
@pytest.mark.parametrize('permanent',[False,True])
def test_real_gui_preview_and_disposal_mode_use_one_receipt(workspace,monkeypatch,permanent):
    import tkinter as tk
    from tkinter import ttk,messagebox
    import threading
    root,temp=workspace;item_path=file(root,'build/diagnostic/log')
    size,newest=cleanup.measure(item_path.parent)
    item=cleanup.Candidate(str(item_path.parent),str(root/'build'),size,newest)
    calls=[]
    monkeypatch.setattr(cleanup,'default_wsl_distro',lambda:None)
    monkeypatch.setattr(cleanup,'process_references',lambda:([],set()))
    monkeypatch.setattr(cleanup,'plan',lambda *args,**kw:([item],[]))
    monkeypatch.setattr(cleanup,'apply',lambda items,permanent=False:(calls.append((items,permanent)) or ([item.path],[])))
    monkeypatch.setattr(messagebox,'askyesno',lambda *args,**kw:True)
    class Inline:
        def __init__(self,target,**kw):self.target=target
        def start(self):self.target()
    monkeypatch.setattr(threading,'Thread',Inline)
    def drive(window):
        try:
            window.update()
            widgets=[];pending=list(window.winfo_children())
            while pending:
                widget=pending.pop();widgets.append(widget);pending.extend(widget.winfo_children())
            buttons=[widget for widget in widgets if isinstance(widget,ttk.Button)]
            scan=next(widget for widget in buttons if not widget.instate(['disabled']))
            clean=next(widget for widget in buttons if widget.instate(['disabled']))
            scan.invoke();window.update();assert not clean.instate(['disabled'])
            choice=next(widget for widget in widgets if isinstance(widget,ttk.Checkbutton))
            window.setvar(choice.cget('variable'),permanent)
            clean.invoke();window.update()
            assert calls==[([item],permanent)]
            assert window.winfo_width()>=800 and window.winfo_height()>=500
        finally:window.destroy()
    monkeypatch.setattr(tk.Tk,'mainloop',drive)
    cleanup.gui()


@pytest.fixture
def workspace(tmp_path, monkeypatch):
    monkeypatch.setattr(cleanup,'PRODUCT','application')
    root, temp = tmp_path / 'repo', tmp_path / 'temp'
    root.mkdir()
    temp.mkdir()
    subprocess.run(['git', 'init', '-q', str(root)], check=True)
    monkeypatch.setattr(cleanup.time, 'time', lambda: time.time_ns() / 1e9 + 30 * 86400)
    return root, temp


def file(root, relative):
    target = root / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(b'fixture')
    return target


def scan(workspace, references=(), pids=()):
    return cleanup.plan(*workspace, 7, list(references), set(pids))


def test_protects_all_incremental_builds_and_unknown_directories(workspace):
    root, _ = workspace
    for name in ('ui_runtime/cpp_ui/build.ninja', 'worker_runtime/cache',
                 'third_party/archive', 'windows_capture/target', 'tests/CMakeCache.txt',
                 'tools/cache', 'unknown/cache'):
        file(root, 'build/' + name)
    file(root, '.tmp/beta5-freeze-e48ffb33/runtime')
    disposable = file(root, 'build/update-matrix-extracts/temporary')
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [disposable.parent]


def test_tracked_artifacts_never_cleaned(workspace):
    root, _ = workspace
    preserved = file(root, 'dev/artifacts/important/report.json')
    subprocess.run(['git', '-C', str(root), 'add', str(preserved)], check=True)
    file(root, 'dev/artifacts/unreferenced/report.json')
    items, skipped = scan(workspace)
    assert len(items) == 1
    assert any(item['reason'] == 'Git tracked evidence/source' for item in skipped)


def test_archived_evidence_requires_unchanged_head_and_no_reference(workspace):
    root, temp = workspace
    saved = file(root, 'dev/artifacts/old/report.json')
    subprocess.run(['git', '-C', str(root), 'add', str(saved)], check=True)
    subprocess.run(['git', '-C', str(root), '-c', 'user.name=fixture', '-c',
                    'user.email=fixture@example.invalid', 'commit', '-qm', 'fixture'], check=True)
    items, _ = cleanup.plan(root, temp, 0, [], set(), archived_artifacts=True)
    assert len(items) == 1 and items[0].backed_up
    saved.write_bytes(b'new work')
    assert cleanup.plan(root, temp, 0, [], set(), archived_artifacts=True)[0] == []


def test_referenced_untracked_evidence_is_preserved(workspace):
    root, _ = workspace
    evidence = file(root, 'dev/artifacts/selected/report.json')
    note = file(root, 'dev/docs/reference.md')
    note.write_text('dev/artifacts/selected/report.json', encoding='utf-8')
    subprocess.run(['git', '-C', str(root), 'add', str(note)], check=True)
    items, _ = scan(workspace)
    assert items == [] and evidence.exists()


def test_process_and_driver_paths_are_preserved(workspace):
    root, _ = workspace
    target = file(root, 'build/update-matrix-root/core.exe')
    items, skipped = scan(workspace, [str(target).replace('\\', '/').casefold()])
    assert not items and skipped[0]['reason'] == 'process/driver in use'


def test_temp_only_managed_patterns_and_dead_pid(workspace):
    _, temp = workspace
    file(temp, 'unrelated/cache')
    file(temp, 'App/hash/999/temp')
    file(temp, 'App/hash/123/temp')
    file(temp, 'app-overlay-validate-test/archive')
    items, _ = scan(workspace, pids=[123])
    assert {Path(item.path).name for item in items} == {'999', 'app-overlay-validate-test'}


def test_linux_legacy_update_trials_are_not_build_caches(workspace):
    root, temp = workspace
    file(temp, 'app-update-matrix-extract-old/file')
    file(temp, 'app-update-matrix-install-old/file')
    file(temp, 'app-release-build-v2/cache')
    file(temp, 'app-release-runtime-overlay/runtime')
    file(root, 'dist/linux-full-audit/file')
    file(root, 'dist/linux-full-proof/file')
    file(root, 'dist/supplement-audit-linux-x64/file')
    file(root, 'dist/application-linux-x64.update-baseline.json')
    items, _ = scan(workspace)
    assert {Path(item.path).name for item in items} == {
        'app-update-matrix-extract-old', 'app-update-matrix-install-old',
        'linux-full-audit', 'linux-full-proof', 'supplement-audit-linux-x64'}


def test_temp_only_scan_preserves_workspace(workspace):
    root, temp = workspace
    file(root, '.tmp/unfinished.py')
    file(root, 'build/update-matrix-extract/report')
    file(temp, 'app-overlay-validate-old/file')
    items, _ = cleanup.plan(root, temp, 0, [], set(), temp_only=True)
    assert {Path(item.path).name for item in items} == {'app-overlay-validate-old'}


def test_native_snapshot_uses_authoritative_git_protection(workspace):
    root, temp = workspace
    source = file(root, 'build/verification/keep.txt')
    subprocess.run(['git', '-C', str(root), 'add', '-f', str(source)], check=True)
    snapshot = temp / 'snapshot'
    file(snapshot, 'build/verification/keep.txt')
    file(snapshot, 'dist/application-linux-x64-smoke/generated')
    file(snapshot, 'build/worker_runtime/cache')
    items, skipped = cleanup.plan(snapshot, temp, 0, [], set(), git_root=root)
    assert {Path(item.path).name for item in items} == {'application-linux-x64-smoke'}
    assert any(item['reason'] == 'Git tracked evidence/source' for item in skipped)


def test_official_audit_temp_is_blocked_when_process_references_it(workspace):
    _, temp = workspace
    target = file(temp, 'app-network-official-audit/proxy')
    file(temp, 'app-ab-apt-smoke.old/lists')
    file(temp, 'app-worker-check/runtime')
    file(temp, 'pip-install-unknown/keep')
    items, _ = scan(workspace, [str(target).replace('\\', '/').casefold()])
    assert {Path(item.path).name for item in items} == {'app-ab-apt-smoke.old', 'app-worker-check'}


def test_full_package_drift_trials_preserve_active_and_unknown(workspace):
    _, temp = workspace
    stale = file(temp, 'app-full-drift-stage-old/output')
    active = file(temp, 'app-full-drift-live/output')
    file(temp, 'app-full-unknown/keep')
    items, _ = scan(workspace, [str(active).replace('\\', '/').casefold()])
    assert [Path(item.path) for item in items] == [stale.parent]


def test_test_runner_started_after_preview_preserves_test_tree(workspace, monkeypatch):
    _, temp = workspace
    target = file(temp, 'pytest-of-user/pytest-123/input')
    items, _ = scan(workspace)
    monkeypatch.setattr(cleanup, 'process_references', lambda: (['python -m pytest suite'], set()))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=workspace[0])
    assert not removed and skipped and target.exists()


def test_maintenance_apt_archives_preserve_toolchains_and_partial(workspace):
    root, temp = workspace
    home = temp / 'home'
    relative = '.local/share/app-build-roots/debian12-amd64'
    archive = file(home, relative + '/var/cache/apt/archives/cached.deb')
    for suffix in ('var/cache/apt/archives/lock', 'var/cache/apt/archives/partial/live.deb',
                   'tmp/app-release-build-v2/object.o', 'usr/bin/compiler'):
        file(home, relative + '/' + suffix)
    items, _ = cleanup.plan(root, temp, 0, [], set(), maintenance_home=home)
    assert [Path(item.path) for item in items] == [archive]
    busy, skipped = cleanup.plan(root, temp, 0, [str(home / relative).replace('\\', '/').casefold()],
                                 set(), maintenance_home=home)
    assert not busy and skipped


def test_managed_trash_does_not_delete_personal_trash(workspace, monkeypatch):
    root, temp = workspace
    home = temp / 'home'
    safe = file(home, '.local/share/Trash/files/10/output')
    personal = file(home, '.local/share/Trash/files/personal/keep')
    receipt = file(home, '.local/share/Trash/info/10.trashinfo')
    receipt.write_text('[Trash Info]\nPath=/tmp/App-tests/10\n', encoding='utf-8')
    receipt = file(home, '.local/share/Trash/info/personal.trashinfo')
    receipt.write_text('[Trash Info]\nPath=/home/user/Documents\n', encoding='utf-8')
    items, _ = cleanup.plan(root, temp, 0, [], {10}, maintenance_home=home,permanent=True)
    assert [Path(item.path) for item in items] == [safe.parent]
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], {10}))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=root)
    assert removed == [str(safe.parent)] and not skipped
    assert personal.exists()


def test_maintenance_scope_is_rechecked_during_apply(workspace, monkeypatch):
    root, temp = workspace
    home = temp / 'home'
    archive = file(home, '.local/share/app-build-roots/debian12-amd64/var/cache/apt/archives/a.deb')
    items, _ = cleanup.plan(root, temp, 0, [], set(), maintenance_home=home)
    assert items and items[0].scope_root == str(home)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    items[0].scope_root = str(temp / 'another-home')
    assert not cleanup.apply(items, permanent=True, repository_root=root)[0]
    assert archive.exists()


def test_apply_receipt_rejects_new_or_changed_candidates(workspace, monkeypatch, capsys):
    import io
    import json
    import sys
    from dataclasses import asdict
    root, temp = workspace
    old = file(root, 'build/update-matrix-old/a')
    items, _ = cleanup.plan(root,temp,0,[],set(),source_exports=True,archived_artifacts=True,full_scope=True)
    receipt = [asdict(items[0])]
    file(root, 'build/update-matrix-new/b')
    monkeypatch.setattr(cleanup, 'ROOT', root)
    monkeypatch.setattr(cleanup.tempfile, 'gettempdir', lambda: str(temp))
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    monkeypatch.setattr(cleanup, 'default_wsl_distro', lambda: None)
    monkeypatch.setattr(sys, 'stdin', io.StringIO(json.dumps(receipt)))
    monkeypatch.setattr(sys, 'argv', ['clean_dev_cache.py', '--apply', '--permanent', '--apply-receipt'])
    cleanup.main()
    result = json.loads(capsys.readouterr().out)
    assert result['removed'] == [str(old.parent)]
    assert (root / 'build/update-matrix-new/b').exists()


@pytest.mark.skipif(os.name != 'nt', reason='Windows WSL dispatcher')
def test_all_safe_wsl_privileges_and_receipt_are_explicit(monkeypatch):
    calls = []
    def invoke(command, input_text=None):
        calls.append((command, input_text))
        return subprocess.CompletedProcess(command, 0, stdout='{"bytes": 0}')
    monkeypatch.setattr(cleanup, 'run', invoke)
    cleanup.wsl_temp_cleanup('Debian', 0, True, True, workspace=True,
                             all_safe=True, receipt=[])
    command, payload = calls[0]
    assert command[4:7] == ['sudo', '-n', '--']
    assert '--all' in command and '--apply-receipt' in command and payload == '[]'
    cleanup.wsl_temp_cleanup('Debian', 0, True, all_safe=True)
    assert 'sudo' not in calls[1][0] and '--permanent' not in calls[1][0]


def test_build_started_after_preview_preserves_apt_archive(workspace, monkeypatch):
    root, temp = workspace
    home = temp / 'home'
    archive = file(home, '.local/share/app-build-roots/debian12-amd64/var/cache/apt/archives/a.deb')
    items, _ = cleanup.plan(root, temp, 0, [], set(), maintenance_home=home)
    monkeypatch.setattr(cleanup, 'process_references', lambda: (['python build_linux_release.py'], set()))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=root)
    assert not removed and skipped and archive.exists()


@pytest.mark.skipif(os.name != 'nt', reason='Windows WSL dispatcher')
def test_wsl_permission_failure_is_reported_not_hidden(monkeypatch):
    def denied(command):
        raise subprocess.CalledProcessError(1, command, stderr='sudo: a password is required')
    monkeypatch.setattr(cleanup, 'run', denied)
    result = cleanup.wsl_temp_cleanup('Debian', 0, all_safe=True)
    assert not result['candidates'] and 'password' in result['skipped'][0]['reason']


def test_usage_is_read_only_and_does_not_weaken_cleanup_measure(workspace, monkeypatch):
    root, _ = workspace
    target = file(root, 'build/verification/run/known')
    broken = file(root, 'build/verification/run/broken')
    original = cleanup.linked
    def inaccessible(path):
        if path == broken:
            raise OSError('unreadable entry')
        return original(path)
    monkeypatch.setattr(cleanup, 'linked', inaccessible)
    report = cleanup.usage(target.parent)
    assert report['logical_bytes'] == len(b'fixture')
    assert report['skipped'] and target.exists() and broken.exists()
    assert scan(workspace)[0] == []


def test_one_unsafe_report_does_not_hide_other_disposable_reports(workspace, monkeypatch):
    root, _ = workspace
    safe = file(root, 'build/verification/completed/report')
    unsafe = file(root, 'build/verification/unsafe/linked')
    original = cleanup.linked
    monkeypatch.setattr(cleanup, 'linked', lambda path: path == unsafe or original(path))
    items, skipped = scan(workspace)
    assert [Path(item.path) for item in items] == [safe.parent]
    assert any(item['path'].endswith('unsafe') for item in skipped)


@pytest.mark.skipif(os.name != 'nt', reason='Windows WSL dispatcher')
def test_wsl_cleanup_uses_same_owner_and_explicit_permanent_flag(monkeypatch):
    commands = []
    def invoke(command):
        commands.append(command)
        return subprocess.CompletedProcess(command, 0, stdout='{"bytes": 0}')
    monkeypatch.setattr(cleanup, 'run', invoke)
    assert cleanup.wsl_temp_cleanup('Debian', 0) == {'bytes': 0}
    assert '--native-workspace' in commands[0] and '--all' in commands[0] and '--apply' not in commands[0]
    assert '--permanent' not in commands[0]
    assert commands[0][:5] == ['wsl.exe', '-d', 'Debian', '--', 'python3']
    assert commands[0][5].startswith('/mnt/')
    cleanup.wsl_temp_cleanup('Debian', 3, True, True)
    assert '--apply' in commands[1] and '--permanent' in commands[1]


def test_expanded_test_outputs_without_build_cache_removal(workspace):
    root, temp = workspace
    for relative in ('build/codec-report.json', 'build/api-surface-copy/file',
                     'build/verification/session/file'):
        file(root, relative)
    file(temp, 'app-hover-old/file')
    file(temp, 'ui-resources-font-cache123.tmp')
    file(temp, 'debian-offline-driver/archive.zip')
    file(root, 'build/ui_runtime/cpp_ui/CMakeCache.txt')
    items, _ = scan(workspace)
    assert len(items) == 5
    assert not any('debian-offline' in item.path or 'cpp_ui' in item.path for item in items)


def test_temporary_root_executable_not_formal_outputs(workspace):
    root, _ = workspace
    temporary = file(root, 'build/_tmp_fg_live_image.exe')
    file(root, 'build/App.exe')
    file(root, 'build/ui_runtime/cpp_ui/bin/App.exe')
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [temporary]


def test_active_pytest_preserves_system_test_tree(workspace):
    _, temp = workspace
    target = file(temp, 'pytest-of-user/pytest-123/file')
    items, skipped = scan(workspace, ['python -m pytest some_tests'])
    assert not items and skipped[0]['reason'] == 'test runner active'
    assert target.exists()


def test_managed_app_tests_only_dead_pid_directories(workspace):
    root, temp = workspace
    dead = file(temp, 'App-tests/9999/temp/old')
    live = file(temp, 'App-tests/123/temp/live')
    file(temp, 'App-tests/unknown/keep')
    items, _ = cleanup.plan(root, temp, 0, [], {123})
    assert [Path(item.path) for item in items] == [dead.parents[1]]
    assert live.exists()


def test_recent_descendant_preserves_whole_directory(workspace, monkeypatch):
    root, _ = workspace
    file(root, 'build/update-matrix-root/recent')
    monkeypatch.setattr(cleanup.time, 'time', lambda: time.time_ns() / 1e9)
    assert scan(workspace)[0] == []


@pytest.mark.parametrize('gui_mode', [False, True])
def test_cli_and_gui_default_to_no_waiting_period(monkeypatch, gui_mode):
    import sys
    captured = []
    monkeypatch.setattr(sys, 'argv', ['clean_dev_cache.py'] + (['--gui'] if gui_mode else []))
    monkeypatch.setattr(cleanup, 'gui', lambda days: captured.append(days))
    monkeypatch.setattr(cleanup, 'default_wsl_distro', lambda: None)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    def capture_plan(root, temp, days, *args, **kwargs):
        captured.append(days)
        return [], []
    monkeypatch.setattr(cleanup, 'plan', capture_plan)
    cleanup.main()
    assert captured == [0]


def test_only_maximum_scope_is_exposed_and_used_by_default(monkeypatch):
    import sys
    captured=[]
    monkeypatch.setattr(sys,'argv',['clean_dev_cache.py'])
    monkeypatch.setattr(cleanup,'default_wsl_distro',lambda:None)
    monkeypatch.setattr(cleanup,'process_references',lambda:([],set()))
    def capture(root,temp,days,references,pids,**kwargs):
        captured.append((days,kwargs));return [],[]
    monkeypatch.setattr(cleanup,'plan',capture)
    cleanup.main()
    days,options=captured[0]
    assert days==0 and options['source_exports'] and options['archived_artifacts']


@pytest.mark.parametrize('option',['--days','--temp-only','--include-source-exports',
                                  '--include-archived-artifacts','--keep-archived-artifacts'])
def test_obsolete_cleanup_scope_flags_are_rejected(monkeypatch,option):
    import sys
    monkeypatch.setattr(sys,'argv',['clean_dev_cache.py',option])
    with pytest.raises(SystemExit) as error:cleanup.main()
    assert error.value.code==2


def test_full_scope_includes_modified_and_referenced_evidence_but_not_source(workspace,monkeypatch):
    root,temp=workspace
    evidence=file(root,'dev/artifacts/current/report.json')
    source=file(root,'.tmp/tracked-source.py')
    note=file(root,'dev/docs/reference.md')
    note.write_text('dev/artifacts/current/report.json',encoding='utf-8')
    subprocess.run(['git','-C',str(root),'add','.'],check=True)
    items,skipped=cleanup.plan(root,temp,0,[],set(),source_exports=True,
                              archived_artifacts=True,full_scope=True)
    assert [Path(item.path) for item in items]==[evidence.parent]
    recycled=[]
    monkeypatch.setattr(cleanup,'recycle',lambda path:recycled.append(path))
    monkeypatch.setattr(cleanup,'process_references',lambda:([],set()))
    removed,blocked=cleanup.apply(items,repository_root=root)
    assert removed==[str(evidence.parent)] and not blocked
    assert recycled==[evidence.parent] and source.exists()


def test_full_scope_is_exclusion_based_not_garbage_prefix_based(workspace):
    root,temp=workspace
    disposable=[file(root,'build/a-new-unrecognized-experiment/report'),
                file(root,'build/windows_capture/target/cache'),
                file(root,'build/worker_runtime/objects/cache'),
                file(root,'build/new-native-cache/CMakeCache.txt'),
                file(root,'.tmp/arbitrary-new-output/payload'),
                file(root,'dist/new-trial-name/program'),
                file(temp,'arbitrary-temporary-diagnostic/log')]
    protected=[file(root,'build/ui_runtime/cpp_ui/object.obj'),
               file(root,'dist/application-v3.1-release-win-x64-0123456789ab.7z'),
               file(root,'build/'+cleanup.PRODUCT+'.exe')]
    items,_=cleanup.plan(root,temp,0,[],set(),source_exports=True,archived_artifacts=True,full_scope=True)
    assert {Path(item.path) for item in items}=={path.parent for path in disposable}
    assert all(path.exists() for path in protected)


def test_full_scope_preserves_ui_but_reclaims_non_ui_build_batches(workspace):
    root, temp = workspace
    ui = file(root, 'build/ui_runtime/cpp_ui/objects/keep.obj')
    batches = [file(root, 'build/windows_capture/debug/deps/old.lib').parents[1],
               file(root, 'build/windows_capture/i686-pc-windows-msvc/debug/deps/old.lib').parents[2],
               file(root, 'build/worker_runtime/win-x86-qt5.15/stage/old.dll').parents[1],
               file(root, 'build/windows_firewall_query/objects/old.obj').parent]
    file(root, 'build/windows_capture/debug/Cargo.lock')
    file(root, 'build/windows_firewall_query/CMakeCache.txt')
    items, _ = cleanup.plan(root, temp, 0, [], set(), full_scope=True)
    selected = {Path(item.path) for item in items}
    assert set(batches).issubset(selected)
    assert all(not ui.is_relative_to(path) for path in selected)


def test_one_active_non_ui_batch_does_not_hide_idle_siblings(workspace):
    root, temp = workspace
    live = file(root, 'build/windows_capture/guardian-program-live/guardian.exe')
    idle = file(root, 'build/windows_capture/guardian-program-old/guardian.exe')
    source = file(root, 'build/windows_capture/independent/.git/config')
    items, skipped = cleanup.plan(root, temp, 0,
        [str(live).replace('\\', '/').casefold()], set(), full_scope=True)
    assert {Path(item.path) for item in items} == {idle.parent}
    assert any(item['path'] == str(live.parent) and item['reason'] == 'process/driver in use'
               for item in skipped)
    assert source.exists()


def test_compiler_marker_alone_cannot_exempt_an_unknown_generated_batch(workspace):
    root, temp = workspace
    generated = file(root, 'build/new-native-cache/CMakeCache.txt')
    file(root, 'build/new-native-cache/objects/cache.obj')
    ui = file(root, 'build/ui_runtime/cpp_ui/CMakeCache.txt')
    items, _ = cleanup.plan(root, temp, 0, [], set(), full_scope=True)
    assert {Path(item.path) for item in items} == {generated.parent}
    assert ui.exists()


def test_full_scope_includes_legacy_temp_without_name_or_empty_directory_filters(workspace):
    root,temp=workspace
    disposable=file(root,'temp/arbitrary-build-experiment/report')
    tracked=file(root,'temp/fixture/source.py')
    repository=file(root,'temp/independent-repository/.git/config')
    subprocess.run(['git','-C',str(root),'add',str(tracked)],check=True)
    items,_=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    assert {Path(item.path) for item in items}=={disposable.parent}
    assert tracked.exists() and repository.exists()


def test_full_scope_report_children_use_the_same_repository_exclusions(workspace):
    root,temp=workspace
    disposable=file(root,'build/reports/arbitrary-run/report')
    repository=file(root,'build/reports/independent-repository/.git/config')
    items,_=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    assert {Path(item.path) for item in items}=={disposable.parent}
    assert repository.exists()


def test_full_scope_has_no_age_filter_even_for_future_dated_outputs(workspace):
    root,temp=workspace
    output=file(root,'build/arbitrary-future-dated-run/report')
    future=time.time()+365*86400
    os.utime(output,(future,future))
    items,_=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    assert {Path(item.path) for item in items}=={output.parent}


def test_open_file_inventory_error_does_not_abort_all_cleanup_or_discard_process_paths(monkeypatch):
    import psutil
    calls=[]
    class Process:
        pid=987654321
        def exe(self):return '/owned/running/program'
        def cwd(self):return '/owned/running'
        def cmdline(self):return ['program','/owned/evidence/report']
        def open_files(self):calls.append(True);raise OSError('system handle inventory resource limit')
    monkeypatch.setattr(psutil,'process_iter',lambda:[Process(),Process()])
    monkeypatch.setattr(cleanup,'run',lambda args:subprocess.CompletedProcess(args,0,stdout=''))
    references,pids=cleanup.process_references()
    assert len(calls)==1 and '/owned/evidence/report' in references and 987654321 in pids


def test_full_scope_never_treats_live_managed_temp_root_as_a_candidate(workspace):
    root,temp=workspace
    file(temp,'App/hash/123/live');dead=file(temp,'App/hash/999/dead')
    file(temp,'App-tests/123/live')
    items,_=cleanup.plan(root,temp,0,[],{123},full_scope=True)
    assert {Path(item.path) for item in items}=={dead.parent}


def test_one_unreadable_exclusion_does_not_abort_all_other_cleanup_categories(workspace,monkeypatch):
    root,temp=workspace;blocked=file(temp,'unreadable/log');good=file(temp,'ordinary/log')
    original=cleanup.excluded_from_full_cleanup
    def exclude(root,boundary,child):
        if child==blocked.parent:raise PermissionError('cannot inspect this entry')
        return original(root,boundary,child)
    monkeypatch.setattr(cleanup,'excluded_from_full_cleanup',exclude)
    items,skipped=cleanup.plan(root,temp,0,[],set(),full_scope=True)
    assert [Path(item.path) for item in items]==[good.parent]
    assert any(item['path']==str(blocked.parent) for item in skipped)


def test_recycle_mode_never_purges_existing_trash(workspace,monkeypatch):
    root,temp=workspace;home=temp/'home'
    target=file(home,'.local/share/Trash/files/10/report')
    receipt=file(home,'.local/share/Trash/info/10.trashinfo')
    receipt.write_text('[Trash Info]\nPath=/tmp/App-tests/10\n',encoding='utf-8')
    items,skipped=cleanup.plan(root,temp,0,[],set(),maintenance_home=home,full_scope=True)
    assert not items
    assert any(item['path']==str(target.parent) and 'already in trash' in item['reason'] for item in skipped)
    monkeypatch.setattr(cleanup,'process_references',lambda:([],set()))
    monkeypatch.setattr(cleanup,'recycle',lambda path:pytest.fail('Already trashed data must not be re-trashed'))
    removed,blocked=cleanup.apply(items,repository_root=root)
    assert not removed and not blocked and target.exists()


def test_legacy_plugin_publish_only_empty_trees_are_reclaimed(workspace):
    root, _ = workspace
    empty = root / 'temp/plugin-publish-old'
    (empty / '.git/objects/2b').mkdir(parents=True)
    file(root, 'temp/plugin-publish-with-data/.git/config')
    file(root, 'temp/unknown/keep')
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [empty]


def test_loose_tmp_files_cleaned_except_tracked_or_referenced(workspace):
    root, _ = workspace
    disposable = file(root, '.tmp/old-preview.png')
    referenced = file(root, '.tmp/needed-fixture.py')
    tracked = file(root, '.tmp/saved-script.py')
    note = file(root, 'dev/docs/reference.md')
    note.write_text('needed-fixture.py', encoding='utf-8')
    subprocess.run(['git', '-C', str(root), 'add', str(note), str(tracked)], check=True)
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [disposable]
    assert referenced.exists() and tracked.exists()


def test_rollback_preview_is_generated_output_not_input(workspace):
    root, _ = workspace
    output = file(root, '.tmp/rollback-preview.png')
    reference = file(root, 'dev/tests/preview.qml')
    reference.write_text('saveToFile("rollback-preview.png")', encoding='utf-8')
    subprocess.run(['git', '-C', str(root), 'add', str(reference)], check=True)
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [output]
    assert reference.read_text(encoding='utf-8')=='saveToFile("rollback-preview.png")'


def test_only_empty_optional_root_dot_directories_are_reclaimed(workspace):
    root, _ = workspace
    (root / '.agents').mkdir()
    file(root, '.codex/settings.json')
    file(root, '.cargo/config.toml')
    file(root, '.wrangler/cache/account.json')
    file(root, '.vscode/tasks.json')
    file(root, '.githooks/pre-commit')
    items, _ = scan(workspace)
    assert [Path(item.path).name for item in items] == ['.agents']


def test_new_git_tracking_after_preview_blocks_delete(workspace, monkeypatch):
    root, _ = workspace
    target = file(root, 'build/update-matrix-root/source')
    items, _ = scan(workspace)
    subprocess.run(['git', '-C', str(root), 'add', '-f', str(target)], check=True)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=root)
    assert removed == [] and skipped[0]['reason'] == 'Git tracked since preview'
    assert target.exists()


def test_links_rejected_without_following(workspace):
    root, temp = workspace
    external = file(temp, 'external/keep')
    target = root / '.tmp/component_deploy_smoke'
    target.parent.mkdir()
    try:
        target.symlink_to(external.parent, target_is_directory=True)
    except OSError:
        pytest.skip('symlink permission unavailable')
    assert scan(workspace)[0] == []
    assert external.read_bytes() == b'fixture'


def test_changed_since_preview_skips_deletion(workspace, monkeypatch):
    root, _ = workspace
    target = file(root, 'build/update-matrix-root/file')
    items, _ = scan(workspace)
    target.write_bytes(b'changed fixture')
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=root)
    assert removed == [] and skipped and target.exists()


def test_permanent_delete_only_fixture_and_retains_build(workspace, monkeypatch):
    root, _ = workspace
    kept = file(root, 'build/ui_runtime/cpp_ui/object.obj')
    disposable = file(root, 'build/update-matrix-root/file')
    items, _ = scan(workspace)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    removed, skipped = cleanup.apply(items, permanent=True, repository_root=root)
    assert len(removed) == 1 and skipped == []
    assert not disposable.exists() and kept.read_bytes() == b'fixture'


def test_boundary_root_itself_cannot_be_deleted(workspace, monkeypatch):
    root, _ = workspace
    size, newest = cleanup.measure(root)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    item = cleanup.Candidate(str(root), str(root), size, newest)
    assert cleanup.apply([item], permanent=True, repository_root=root)[0] == []
    assert root.exists()


def test_dist_retains_release_inputs_and_credentials(workspace):
    root, _ = workspace
    for name in ('application-win-x64.update-baseline.json', 'update-manifest-win-x64.json',
                 'application-r2-publisher.appcred', 'application-update-v3.0-beta-6-win-x64.7z',
                 'application-win-x64.update-baseline.json.pending', 'linux-source-overlay/code'):
        file(root, 'dist/' + name)
    target = file(root, 'dist/app-update-patch-test/temporary')
    items, _ = scan(workspace)
    assert [Path(item.path) for item in items] == [target.parent]


def test_shared_batch_roles_cover_validation_and_both_platform_audits(workspace):
    root, _ = workspace
    names = ('build/network-verification', 'build/media-verification',
             'dist/example-test-20261014-package',
             'dist/application-win-x64-migration-local',
             'dist/supplement-audit-win-x64', 'dist/supplement-audit-linux-x64')
    for name in names:
        file(root, name + '/generated')
    assert {Path(item.path).relative_to(root).as_posix() for item in scan(workspace)[0]} == set(names)


def test_internal_directory_link_does_not_hide_owned_batch(workspace, monkeypatch):
    root, temp = workspace
    external = file(temp, 'external/keep')
    batch = file(root, 'build/verification/completed/generated').parent
    link = batch / 'external-link'
    if os.name == 'nt':
        subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(external.parent)],
                       check=True, capture_output=True)
    else:
        link.symlink_to(external.parent, target_is_directory=True)
    items, skipped = scan(workspace)
    assert [Path(item.path) for item in items] == [batch]
    assert not skipped
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    removed, blocked = cleanup.apply(items, permanent=True, repository_root=root)
    assert removed == [str(batch)] and not blocked
    assert not batch.exists()
    assert external.read_bytes() == b'fixture'


def test_new_batch_role_still_preserves_referenced_evidence(workspace):
    root, _ = workspace
    target = file(root, 'build/example-verification/generated')
    note = file(root, 'dev/docs/current.md')
    note.write_text('build/example-verification/generated', encoding='utf-8')
    subprocess.run(['git', '-C', str(root), 'add', str(note)], check=True)
    assert scan(workspace)[0] == []
    assert target.exists()


def test_changed_internal_link_receipt_blocks_cleanup(workspace, monkeypatch):
    root, temp = workspace
    external = file(temp, 'external/keep')
    batch = file(root, 'build/verification/completed/generated').parent
    link = batch / 'external-link'
    if os.name == 'nt':
        subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(external.parent)],
                       check=True, capture_output=True)
    else:
        link.symlink_to(external.parent, target_is_directory=True)
    items, _ = scan(workspace)
    items[0].link_signature = 'invalid-preview-receipt'
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    assert cleanup.apply(items, permanent=True, repository_root=root)[0] == []
    assert batch.exists() and external.exists()


def test_source_exports_opt_in_and_keep_two_batches(workspace):
    root, temp = workspace
    for batch in range(3):
        for suffix in ('.zip', '.manifest.json'):
            target = file(root, f'dist/app-main-linux-source-since-{batch}-20260901{suffix}')
            os.utime(target, (1000 + batch, 1000 + batch))
    assert scan(workspace)[0] == []
    items, _ = cleanup.plan(root, temp, 7, [], set(), True)
    assert len(items) == 2
    assert all('-0-' in item.path for item in items)


def test_verified_handoff_success_prunes_only_old_exports(workspace, monkeypatch):
    import hashlib
    import json
    root, _ = workspace
    current = None
    for batch in range(3):
        archive = file(root, f'dist/app-main-linux-source-since-{batch}-20260901.zip')
        manifest = archive.with_suffix('.manifest.json')
        manifest.write_text(json.dumps({'archive': archive.name,
            'archive_sha256': hashlib.sha256(archive.read_bytes()).hexdigest()}), encoding='utf-8')
        os.utime(archive, (1000 + batch, 1000 + batch))
        os.utime(manifest, (1000 + batch, 1000 + batch))
        current = archive, manifest
    cache = file(root, 'build/update-matrix-root/keep')
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    result = cleanup.prune_completed_handoffs(root, *current)
    assert len(result['removed']) == 2
    assert len(list((root / 'dist').glob('*.zip'))) == 2
    assert cache.exists() and all(path.exists() for path in current)


def test_failed_handoff_hash_keeps_every_old_export(workspace):
    import json
    root, _ = workspace
    old = file(root, 'dist/app-main-linux-source-since-old-20260901.zip')
    archive = file(root, 'dist/app-main-linux-source-since-new-20261006.zip')
    manifest = archive.with_suffix('.manifest.json')
    manifest.write_text(json.dumps({'archive': archive.name, 'archive_sha256': 'bad'}), encoding='utf-8')
    with pytest.raises(ValueError, match='hash mismatch'):
        cleanup.prune_completed_handoffs(root, archive, manifest)
    assert old.exists() and archive.exists()


def test_orphan_metadata_does_not_replace_retained_complete_batch(workspace):
    root, temp = workspace
    for batch in range(2):
        file(root, f'dist/app-main-linux-source-since-{batch}-20260901.zip')
        file(root, f'dist/app-main-linux-source-since-{batch}-20260901.manifest.json')
    orphan = file(root, 'dist/app-main-linux-source-since-orphan-20260902.manifest.json')
    items, _ = cleanup.plan(root, temp, 0, [], set(), True, True)
    assert [item.path for item in items] == [str(orphan)]


@pytest.mark.skipif(os.name != 'nt', reason='Windows file locking')
def test_open_file_is_skipped(workspace, monkeypatch):
    root, _ = workspace
    target = file(root, 'build/update-matrix-root/file')
    items, _ = scan(workspace)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    with target.open('rb'):
        assert cleanup.apply(items, permanent=True, repository_root=root)[0] == []
    assert target.exists()


@pytest.mark.skipif(os.name != 'nt', reason='Windows recycle integration')
def test_recycle_only_isolated_fixture(workspace, monkeypatch):
    root, _ = workspace
    target = file(root, 'build/update-matrix-root/recyclable-fixture.txt')
    items, _ = scan(workspace)
    monkeypatch.setattr(cleanup, 'process_references', lambda: ([], set()))
    removed, skipped = cleanup.apply(items, repository_root=root)
    assert len(removed) == 1 and skipped == [] and not target.exists()


@pytest.mark.skipif(os.name != 'nt', reason='Windows junction recycle integration')
def test_recycling_parent_does_not_touch_junction_target(workspace):
    root, temp = workspace
    marker = file(temp, 'external/keep.txt')
    parent = root / 'disposable-worktree'
    parent.mkdir()
    subprocess.run(['cmd', '/c', 'mklink', '/J', str(parent / 'shared'), str(marker.parent)],
                   check=True, capture_output=True)
    cleanup.recycle(parent)
    assert not parent.exists() and marker.read_bytes() == b'fixture'


@pytest.mark.skipif(os.name!='nt',reason='Windows opaque reparse identity')
def test_reparse_measure_does_not_require_windows_readlink(workspace,monkeypatch):
    root,temp=workspace;marker=file(temp,'external/keep')
    parent=root/'build/update-matrix-wsl-links';parent.mkdir(parents=True)
    subprocess.run(['cmd','/c','mklink','/J',str(parent/'shared'),str(marker.parent)],
                   check=True,capture_output=True)
    monkeypatch.setattr(os,'readlink',lambda path:(_ for _ in ()).throw(ValueError('not a symbolic link')))
    state={};size,_=cleanup.measure(parent,True,state)
    assert size==0 and state['count']==1 and marker.exists()
