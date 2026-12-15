"""All-category offline cleanup; retain UI caches, reclaim idle non-UI build batches."""
from __future__ import annotations

import argparse
import ctypes
import fnmatch
from dataclasses import dataclass, asdict
import json
import hashlib
import os
import re
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import time
import sys

ROOT = Path(__file__).resolve().parents[2]
APPLICATION_CONFIG = ROOT / 'dev/config/application.json'
PRODUCT = json.loads(APPLICATION_CONFIG.read_text(encoding='utf-8')).get('product',ROOT.name) if APPLICATION_CONFIG.exists() else ROOT.name
BUILD_PREFIXES = ('smoke-', 'update-matrix-', 'network-merge-smoke',
                  'version-history-benchmark', 'worker-memory-validation',
                  'header-source-smoke', 'firefox-extension-acceptance',
                  'api-surface-', 'network-audit', 'linux-merge-', 'linux-update2-merge-preview-',
                  'plugin-catalog-publish', 'plugin-online-check', 'pytest-cache',
                  'reports', 'reference', 'verification', 'evidence', '_tmp_')
BUILD_LOOSE_SUFFIXES = ('.png', '.jpg', '.log', '.txt', '.json', '.py', '.tar')
TMP_PREFIXES = ('component_deploy_smoke', 'patch-qml-baseline', 'plugin-catalog-',
                'plugin-publish-snapshot-', 'private_subscription_smoke',
                'ui-input-release-check-', 'update-delta-final-smoke', '__pycache__')
TEMP_PREFIXES = ('app-overlay-validate-', 'app-launcher-validate-', 'app-settings-layout-',
                 'app-r2-', 'app-published-assets-', 'app-linux-release-stage-',
                 'network.test-firefox-profile')
TEMP_PREFIXES += ('app-hover-', 'app-delta-snapshot-', 'app-front-confirmation-smoke-',
                  'app-home-activity-smoke-', 'app-network-ui-', 'app-main-merge-lifecycle-',
                  'app-plugin-settings-smoke-', 'app-profile-gc-smoke-', 'app-runtime-log-smoke-',
                  'app-core-member-check-', 'app-core-zip-check-', 'app-snapshot-benchmark-',
                  'app-drag-frame-', 'app-random-browser-visible', 'pytest-of-',
                  'tst_chain_input_cleanup-', 'tst_app_group_sort-',
                  'ui-resources-font-cache', 'exthost-')
TEMP_PREFIXES += ('app-update-matrix-extract-', 'app-update-matrix-install-', 'app-full-drift-')
TEMP_PREFIXES += ('app-ab-apt-check.', 'app-ab-apt-smoke.',
                  'app-network-official-audit', 'app-worker-check')
DIST_PREFIXES = ('app-update-patch-', 'application-linux-x64-smoke',
                 'linux-full-audit', 'linux-full-proof', 'supplement-audit-linux-x64')
REPORT_CONTAINERS = ('verification', 'evidence', 'reports', 'reference','staging','archive-staging')
REBUILDABLE_BUILD_OWNERS = frozenset({'worker_runtime', 'windows_capture', 'windows_firewall_query'})
EMPTY_ROOT_DIRS = ('.agents', '.codex', '.locks')
PROTECTED_BUILD_OWNERS = frozenset({
    'ui_runtime',
    'third_party','tools','tests','dev-tests-native-linux',
    'runtime','private','credentials','secrets',
    'CMakeFiles','.cmake','.qt','_deps','qwindowkit','platforms',
    'qt_windows_backend','qt_windows_backend-prefix','_build','_install',
})
PROTECTED_BUILD_FILES = frozenset({
    'CMakeCache.txt','build.ninja','rules.ninja','.ninja_deps','.ninja_log',
    'cmake_install.cmake','CTestTestfile.cmake','compile_commands.json',
    'include-prefix.json','include-launcher.sha256',
})


def excluded_from_full_cleanup(root, boundary, child):
    """One exclusion owner for all-category maintenance; no disposable-name list."""
    if child.is_dir() and not linked(child) and (child/'.git').exists():return True
    if boundary==root/'build':
        if child.relative_to(boundary).parts in {('release','windows'),('release','linux')}:return True
        if child.name in REBUILDABLE_BUILD_OWNERS:return False
        if child.name in PROTECTED_BUILD_OWNERS or child.name in PROTECTED_BUILD_FILES:return True
        if child.is_file() and (child.name in {PRODUCT,PRODUCT+'.exe','FrameLauncher','FrameLauncher.exe'}
                or child.suffix.lower() in {'.dll','.lib','.a','.so'}):return True
    if boundary==root/'dist':
        if child.name in {'private','credentials','secrets'}:return True
        if child.is_file() and (re.match(r'(?i)^'+re.escape(PRODUCT)+r'(?:-update)?-v?\d+\.',child.name)
                or child.name.endswith(('.update-baseline.json','.manifest.json','.files.txt'))
                or child.suffix.lower() in {'.pem','.key','.pfx','.p12','.appcred'}
                or child.name in {'releases.json','update-manifest.json','candidate-access.json'}):return True
        if source_export(child.name):return True
    return False


def source_export(name):
    return bool(re.match(r'[A-Za-z0-9_-]+-linux-(?:source|overlay)-since-',name))


def scan_units(root,boundary,path,skipped):
    """Split only containers with exclusions; unrelated completed batches stay whole."""
    try:
        if excluded_from_full_cleanup(root,boundary,path):return
        if not path.is_dir() or linked(path):
            yield path;return
        if boundary==root/'build' and path==boundary/'release':
            for child in path.iterdir():yield from scan_units(root,boundary,child,skipped)
            return
        if boundary==root/'dist':
            def protected(item):
                if excluded_from_full_cleanup(root,boundary,item):return True
                return item.is_dir() and not linked(item) and any(protected(child) for child in item.iterdir())
            if any(protected(child) for child in path.iterdir()):
                for child in path.iterdir():yield from scan_units(root,boundary,child,skipped)
                return
        yield path
    except OSError as error:skipped.append({'path':str(path),'reason':str(error)})
# tst_rollback_menu_preview.qml writes this via grabToImage/saveToFile;
# it is generated output, not a fixture read by the test.
TMP_GENERATED_OUTPUTS = {'rollback-preview.png'}


def run(command, input_text=None):
    return subprocess.run(command, capture_output=True, text=True, encoding='utf-8',
                          errors='replace', check=True, input=input_text,
                          **({'creationflags': subprocess.CREATE_NO_WINDOW} if os.name == 'nt' else {}))


def linked(path: Path) -> bool:
    info = path.lstat()
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, 'st_file_attributes', 0) & getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400))


def owned_entries(path: Path, allow_links=False):
    """Walk owned entries only; internal links are opaque, never traversed."""
    pending = [path]
    while pending:
        item = pending.pop()
        is_link = linked(item)
        info = item.lstat()
        if is_link:
            if not allow_links or item == path:
                raise ValueError('linked path')
        elif item.is_dir():
            pending.extend(item.iterdir())
        elif not stat.S_ISREG(info.st_mode):
            raise ValueError('special file')
        yield item, info, is_link


def measure(path: Path, allow_links=False, link_state=None):
    """One pass; reject links/special files and use the newest descendant timestamp."""
    total, newest = 0, 0.0
    for item, info, is_link in owned_entries(path, allow_links):
        newest = max(newest, info.st_mtime, info.st_ctime)
        if is_link:
            identity = (str(item.relative_to(path)), link_identity(item),
                        info.st_dev, info.st_ino, info.st_size,
                        info.st_mtime_ns, info.st_ctime_ns)
            if link_state is not None:
                digest = int.from_bytes(hashlib.sha256(repr(identity).encode('utf-8')).digest(), 'big')
                link_state['digest'] = link_state.get('digest', 0) ^ digest
                link_state['count'] = link_state.get('count', 0) + 1
        elif stat.S_ISREG(info.st_mode):
            total += info.st_size
    return total, newest


def link_identity(path):
    """Hash opaque Windows reparse data, including WSL links, without following it."""
    if os.name!='nt':return os.readlink(path)
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p,
                                ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p]
    kernel.CreateFileW.restype=ctypes.c_void_p
    kernel.DeviceIoControl.argtypes=[ctypes.c_void_p,ctypes.c_ulong,ctypes.c_void_p,ctypes.c_ulong,
                                    ctypes.c_void_p,ctypes.c_ulong,ctypes.POINTER(ctypes.c_ulong),ctypes.c_void_p]
    kernel.DeviceIoControl.restype=ctypes.c_int
    kernel.CloseHandle.argtypes=[ctypes.c_void_p]
    handle=kernel.CreateFileW(str(path),0,7,None,3,0x02200000,None)
    if handle==ctypes.c_void_p(-1).value:raise ctypes.WinError(ctypes.get_last_error())
    try:
        buffer=ctypes.create_string_buffer(16384);size=ctypes.c_ulong()
        if not kernel.DeviceIoControl(handle,0x900A8,None,0,buffer,len(buffer),ctypes.byref(size),None):
            raise ctypes.WinError(ctypes.get_last_error())
        return hashlib.sha256(buffer.raw[:size.value]).hexdigest()
    finally:kernel.CloseHandle(handle)


def link_signature(state):
    return f"{state.get('count', 0)}:{state.get('digest', 0):064x}"


def disposable_batch(boundary, root, child):
    """Recognize generated batch roles, not individual dated experiment names."""
    if boundary == root / 'build':
        return child.name.endswith('-verification')
    if boundary == root / 'dist':
        return (child.name.startswith('supplement-audit-')
                or fnmatch.fnmatchcase(child.name, '*-test-*-package')
                or any(child.name == f'application-{platform}-{arch}-migration-local'
                       for platform in ('win', 'linux') for arch in ('x64', 'x86')))
    return False


def usage(path: Path):
    """Read-only logical-size inventory; skipped links/errors are explicit.

    Never use this permissive inventory to authorize deletion. Cleanup keeps
    using measure(), which rejects the entire candidate on an unsafe entry.
    """
    total, files, skipped = 0, 0, []
    pending = [path]
    while pending:
        item = pending.pop()
        try:
            if linked(item):
                skipped.append({'path': str(item), 'reason': 'linked path'})
                continue
            info = item.stat()
            if stat.S_ISDIR(info.st_mode):
                pending.extend(item.iterdir())
            elif stat.S_ISREG(info.st_mode):
                total += info.st_size
                files += 1
        except OSError as error:
            skipped.append({'path': str(item), 'reason': str(error)})
    return {'path': str(path), 'logical_bytes': total, 'files': files, 'skipped': skipped}


def process_references():
    import psutil
    references = []
    pids = set()
    inspect_open_files=True
    for process in psutil.process_iter():
        pids.add(process.pid)
        if process.pid == os.getpid():
            continue
        try:
            references.extend([process.exe(), process.cwd(), *process.cmdline()])
            if inspect_open_files:
                try:references.extend(item.path for item in process.open_files())
                except OSError as error:
                    inspect_open_files=False
                    print('Open-file inventory unavailable; native per-file lock checks remain enforced: '+str(error),file=sys.stderr)
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            # Windows file locks are additionally checked before any removal.
            continue
    if os.name == 'nt':
        drivers = run(['powershell', '-NoProfile', '-NonInteractive', '-Command',
                       'Get-CimInstance Win32_SystemDriver | Select-Object -ExpandProperty PathName'])
        references.extend(drivers.stdout.splitlines())
    return [value.replace('\\', '/').casefold() for value in references if value], pids


@dataclass
class Candidate:
    path: str
    boundary: str
    bytes: int
    newest: float
    backed_up: bool = False
    allow_links: bool = False
    link_signature: str = ''
    scope_root: str = ''
    full_scope: bool = False


def archived_unchanged(root: Path, path: Path):
    relative = path.relative_to(root).as_posix()
    run(['git', '-C', str(root), 'diff', '--quiet', 'HEAD', '--', relative])
    saved = set(run(['git', '-C', str(root), 'ls-tree', '-r', '--name-only', 'HEAD', '--', relative]).stdout.splitlines())
    actual = {file.relative_to(root).as_posix() for file in path.rglob('*') if file.is_file()}
    if not saved or actual != saved:
        raise ValueError('artifact contains files not backed up in HEAD')


def contained(path: Path, boundary: Path):
    # Reject linked ancestors too; resolving a junction must never broaden scope.
    if path == boundary or not path.is_relative_to(boundary):
        raise ValueError('outside cleanup boundary')
    for parent in (path, *path.parents):
        if linked(parent):
            raise ValueError('linked ancestor')
        if parent == boundary:
            break
    if not path.resolve().is_relative_to(boundary.resolve()):
        raise ValueError('resolved outside boundary')


def desktop_home():
    # sudo must not switch the maintenance scope to /root or another worktree.
    if os.name == 'posix' and os.geteuid() == 0 and os.environ.get('SUDO_USER'):
        import pwd
        return Path(pwd.getpwnam(os.environ['SUDO_USER']).pw_dir)
    return Path.home()


def apt_archive_entries(home, skipped):
    """Only downloaded .deb files; never apt locks, partials or build trees."""
    bases=(home/'.local/share/app-build/roots',home/'.local/share/app-build-roots',
           home/'.local/share/build-roots',native_cache_root()/'roots')
    build_roots=[]
    for base in bases:
        try:
            if base.is_dir():
                contained(base,home);build_roots.extend(base.iterdir())
        except (OSError,ValueError) as error:skipped.append({'path':str(base),'reason':str(error)})
    for build_root in build_roots:
        archives = build_root / 'var/cache/apt/archives'
        if archives.is_dir():
            try:
                contained(archives, home)
            except (OSError, ValueError) as error:
                skipped.append({'path': str(archives), 'reason': str(error)})
                continue
            for path in archives.glob('*.deb'):
                yield path, archives


def managed_trash_entries(home, skipped):
    """Only receipts for this cleaner's known temporary roles, never user trash."""
    from urllib.parse import unquote
    boundary = home / '.local/share/Trash/files'
    info = boundary.parent / 'info'
    if not boundary.is_dir():
        return
    try:
        contained(boundary, home)
        contained(info, home)
    except (OSError, ValueError) as error:
        skipped.append({'path': str(boundary), 'reason': str(error)})
        return
    for path in boundary.iterdir():
        receipt = info / (path.name + '.trashinfo')
        try:
            if not receipt.is_file() or linked(receipt):
                continue
            original = next((unquote(line[5:]) for line in receipt.read_text(encoding='utf-8').splitlines()
                             if line.startswith('Path=')), '')
            origin = Path(original)
            if ((origin.parent == Path('/tmp') and origin.name.startswith(TEMP_PREFIXES))
                    or (origin.parent == Path('/tmp/App-tests') and origin.name.isdecimal())):
                yield path, boundary
        except (OSError, ValueError) as error:
            skipped.append({'path': str(path), 'reason': str(error)})


def ensure_idle(path, boundary, references):
    identity = str(path).replace('\\', '/').casefold()
    if any(identity in reference for reference in references):
        raise ValueError('process/driver in use')
    if path.name.startswith(('pytest-of-', 'tst_')) and any(
            'pytest' in reference or 'qmltestrunner' in reference for reference in references):
        raise ValueError('test runner active')
    if boundary.parts[-4:] == ('var', 'cache', 'apt', 'archives'):
        build_root = boundary.parents[3]
        identity = str(build_root).replace('\\', '/').casefold()
        if any(identity in reference or 'build_linux_release.py' in reference
               or 'build_worker_runtime.py' in reference or 'apt-get' in reference
               or 'dpkg' in reference for reference in references):
            raise ValueError('build/package manager active')


def plan(root: Path, temp: Path, days: int, references, pids, source_exports=False, only_exports=False,
         archived_artifacts=False, archived_references=False, temp_only=False, git_root=None,
         maintenance_home=None, full_scope=False, permanent=False, include_temp=True):
    git_root = git_root or root
    tracked = run(['git', '-C', str(git_root), 'ls-files', '-z']).stdout.split('\0')
    tracked = [root / name for name in tracked if name]
    cutoff = time.time() - days * 86400
    candidates, skipped = [], []
    locations = [(root / '.tmp', TMP_PREFIXES), (root / 'build', BUILD_PREFIXES),
                 (root / 'dev/artifacts', None), (root / 'dist', DIST_PREFIXES)]
    if include_temp:locations.append((temp,TEMP_PREFIXES))
    if full_scope:
        locations.append((root / 'temp', None))
    if temp_only:
        locations = [(temp, TEMP_PREFIXES)]
    if only_exports:
        locations = []
    entries = []
    if include_temp and maintenance_home is not None and not only_exports and not temp_only:
        entries.extend(apt_archive_entries(maintenance_home, skipped))
        for item in managed_trash_entries(maintenance_home, skipped):
            if permanent:entries.append(item)
            else:skipped.append({'path':str(item[0]),'reason':'already in trash; not recyclable again'})
    if not only_exports and not temp_only:
        legacy_temp = root / 'temp'
        if not full_scope and legacy_temp.is_dir() and not linked(legacy_temp):
            for directory in legacy_temp.iterdir():
                if (directory.name.startswith('plugin-publish-') and directory.is_dir()
                        and not linked(directory)
                        and not any(files for _, _, files in os.walk(directory))):
                    entries.append((directory, legacy_temp))
        for name in EMPTY_ROOT_DIRS:
            directory = root / name
            if directory.is_dir() and not linked(directory) and not any(directory.iterdir()):
                entries.append((directory, root))
        pytest_cache = root / '.pytest_cache'
        if pytest_cache.exists():
            entries.append((pytest_cache, root))
    for boundary, prefixes in locations:
        if not boundary.exists():
            continue
        if linked(boundary):
            skipped.append({'path': str(boundary), 'reason': 'linked boundary'})
            continue
        children=(unit for child in boundary.iterdir() for unit in scan_units(root,boundary,child,skipped)) if full_scope else boundary.iterdir()
        for child in children:
            if full_scope:
                try:
                    if excluded_from_full_cleanup(root,boundary,child):continue
                    if maintenance_home is not None and (child==maintenance_home or maintenance_home.is_relative_to(child)):continue
                    if boundary==temp and child.name in ('App','App-tests'):continue
                except OSError as error:
                    skipped.append({'path':str(child),'reason':str(error)});continue
            non_ui_build = full_scope and child.name in REBUILDABLE_BUILD_OWNERS
            if (boundary == root / 'build' and (child.name in REPORT_CONTAINERS or non_ui_build)
                    and child.is_dir() and not linked(child)):
                # Separate test runs: one linked/locked report must not hide
                # all completed siblings or justify following its link.
                for report in child.iterdir():
                    try:
                        # Known non-UI build owners contain disposable batches,
                        # not formal root binaries. Inspect siblings separately:
                        # one mapped guardian must not retain all Rust targets.
                        exclusion_boundary = child if non_ui_build else boundary
                        if full_scope and excluded_from_full_cleanup(root,exclusion_boundary,report):continue
                        entries.append((report,boundary))
                    except OSError as error:
                        skipped.append({'path':str(report),'reason':str(error)})
                continue
            if (full_scope or prefixes is None or child.name.startswith(prefixes)
                    or disposable_batch(boundary, root, child)
                    or (boundary == root / '.tmp' and child.is_file())
                    or (boundary == root / 'build' and child.is_file()
                        and child.name.endswith(BUILD_LOOSE_SUFFIXES))):
                entries.append((child, boundary))
    if source_exports and not temp_only and (root / 'dist').is_dir():
        exports = []
        for child in (root / 'dist').iterdir():
            if source_export(child.name):
                for suffix in ('.manifest.json', '.files.txt', '.zip'):
                    if child.name.endswith(suffix) and child.is_file() and not linked(child):
                        exports.append((child, child.name[:-len(suffix)]))
                        break
        newest = {}
        for child, batch in exports:
            companions = {item.name for item, name in exports if name == batch}
            if batch + '.zip' in companions and companions.intersection(
                    {batch + '.manifest.json', batch + '.files.txt'}):
                newest[batch] = max(newest.get(batch, 0), child.stat().st_mtime)
        keep = set(sorted(newest, key=newest.get, reverse=True)[:2])
        entries.extend((child, root / 'dist') for child, batch in exports if batch not in keep)
    # Managed runtime temp: only dead numeric PID directories, not whole trees.
    managed = temp / 'App'
    test_managed = temp / 'App-tests'
    if include_temp and not only_exports and test_managed.is_dir() and not linked(test_managed):
        for child in test_managed.iterdir():
            if child.name.isdecimal() and int(child.name) not in pids:
                entries.append((child, test_managed))
    if include_temp and not only_exports and managed.is_dir() and not linked(managed):
        for project in managed.iterdir():
            if not project.is_dir() or linked(project):
                continue
            for child in project.iterdir():
                if child.name.isdecimal() and int(child.name) not in pids:
                    entries.append((child, managed))
    for path, boundary in entries:
        try:
            contained(path, boundary)
            backed_up = False
            if any(file == path or file.is_relative_to(path) for file in tracked):
                if archived_artifacts and git_root == root and boundary == root / 'dev/artifacts':
                    if not full_scope:archived_unchanged(root, path)
                    backed_up = True
                else:
                    raise ValueError('Git tracked evidence/source')
            ensure_idle(path, boundary, references)
            if not full_scope and (boundary in (root / 'dev/artifacts', root / '.tmp')
                    or disposable_batch(boundary, root, path)) and not (
                    (backed_up and archived_references and boundary == root / 'dev/artifacts')
                    or (boundary == root / '.tmp' and path.name in TMP_GENERATED_OUTPUTS)):
                reference_key = (path.relative_to(root).as_posix()
                                 if disposable_batch(boundary, root, path) else path.name)
                result = subprocess.run(['git', '-C', str(git_root), 'grep', '-l', '-F',
                                         reference_key, '--', 'dev/docs', 'dev/tests',
                                         ':(exclude)dev/tests/test_dev_cache_cleanup.py'],
                                        capture_output=True,
                                        **({'creationflags': subprocess.CREATE_NO_WINDOW} if os.name == 'nt' else {}))
                if result.returncode != 1:
                    raise ValueError('referenced evidence or reference check failed')
            allow_links = boundary in (root / 'build', root / 'dist', temp)
            link_state = {}
            size, newest = measure(path, allow_links, link_state)
            if not full_scope and newest > cutoff:
                raise ValueError('recent files')
            candidates.append(Candidate(str(path), str(boundary), size, newest, backed_up,
                                        allow_links, link_signature(link_state),
                                        str(maintenance_home) if maintenance_home is not None
                                        and boundary.is_relative_to(maintenance_home) else '', full_scope))
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            skipped.append({'path': str(path), 'reason': str(error)})
    return candidates, skipped


def prune_completed_handoffs(root: Path, archive: Path, manifest: Path):
    """Called only after successful source-export verification; one retention owner."""
    contained(archive, root / 'dist')
    contained(manifest, root / 'dist')
    metadata = json.loads(manifest.read_text(encoding='utf-8'))
    if metadata.get('archive') != archive.name:
        raise ValueError('handoff manifest identity mismatch')
    digest = hashlib.sha256()
    with archive.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    if digest.hexdigest() != metadata.get('archive_sha256'):
        raise ValueError('handoff archive hash mismatch')
    references, pids = process_references()
    candidates, skipped = plan(root, Path(tempfile.gettempdir()), 0, references, pids,
                               source_exports=True, only_exports=True)
    candidates = [item for item in candidates if Path(item.path) not in (archive, manifest)]
    removed, blocked = apply(candidates, permanent=True, repository_root=root)
    return {'removed': removed, 'skipped': skipped + blocked}


def unlocked(path: Path, allow_links=False):
    if os.name != 'nt':
        return
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateFileW.restype = ctypes.c_void_p
    kernel.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_ulong, ctypes.c_ulong,
                                 ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_void_p]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    for item, info, is_link in owned_entries(path, allow_links):
        if is_link or not stat.S_ISREG(info.st_mode):
            continue
        handle = kernel.CreateFileW(str(item), 0, 0, None, 3, 0x80, None)
        if handle == ctypes.c_void_p(-1).value:
            raise OSError('file in use or inaccessible')
        kernel.CloseHandle(handle)


def recycle(path: Path):
    if os.name != 'nt':
        run(['gio', 'trash', str(path)])
        return
    class Operation(ctypes.Structure):
        _fields_ = [('hwnd', ctypes.c_void_p), ('wFunc', ctypes.c_uint),
                    ('pFrom', ctypes.c_wchar_p), ('pTo', ctypes.c_wchar_p),
                    ('fFlags', ctypes.c_ushort), ('aborted', ctypes.c_int),
                    ('mapping', ctypes.c_void_p), ('title', ctypes.c_wchar_p)]
    operation = Operation()
    operation.wFunc, operation.pFrom = 3, str(path) + '\0\0'
    # Ask before any non-recyclable item would be permanently deleted.
    operation.fFlags = 0x40 | 0x10 | 0x4 | 0x4000 | 0x8000  # Do not follow reparse points.
    status=ctypes.windll.shell32.SHFileOperationW(ctypes.byref(operation))
    if status or operation.aborted:
        raise OSError(f'recycle failed/cancelled: shell_status={status}, aborted={bool(operation.aborted)}')


def apply(candidates, permanent=False, repository_root=ROOT, git_root=None):
    references, pids = process_references()
    tracked = [repository_root / name for name in run(
        ['git', '-C', str(git_root or repository_root), 'ls-files', '-z']).stdout.split('\0') if name]
    removed, skipped = [], []
    for candidate in candidates:
        path, boundary = Path(candidate.path), Path(candidate.boundary)
        try:
            contained(path, boundary)
            if candidate.scope_root:
                contained(boundary, Path(candidate.scope_root))
            if any(file == path or file.is_relative_to(path) for file in tracked):
                if candidate.backed_up and boundary == repository_root / 'dev/artifacts':
                    if not candidate.full_scope:archived_unchanged(repository_root, path)
                else:
                    raise ValueError('Git tracked since preview')
            if (boundary.name in ('App', 'App-tests') and path.name.isdecimal()
                    and int(path.name) in pids):
                raise ValueError('PID became active')
            ensure_idle(path, boundary, references)
            link_state = {}
            size, newest = measure(path, candidate.allow_links, link_state)
            if (size, newest) != (candidate.bytes, candidate.newest):
                raise ValueError('changed since preview')
            if candidate.link_signature and link_signature(link_state) != candidate.link_signature:
                raise ValueError('links changed since preview')
            unlocked(path, candidate.allow_links)
            if permanent:
                if path.is_dir():
                    shutil.rmtree(path)
                else:
                    path.unlink()
            else:
                if candidate.scope_root and path.is_relative_to(Path(candidate.scope_root)/'.local/share/Trash'):
                    raise ValueError('Already in recycle bin; permanent deletion was not authorized')
                recycle(path)
            removed.append(candidate.path)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            skipped.append({'path': candidate.path, 'reason': str(error)})
    return removed, skipped


def wsl_temp_cleanup(distro, days, apply_cleanup=False, permanent=False, workspace=False,
                     all_safe=False, receipt=None):
    """Delegate to this owner; never scan another worktree or stop WSL."""
    if os.name != 'nt':
        raise ValueError('WSL delegation requires Windows')
    script = Path(__file__).resolve()
    if len(script.drive) != 2 or script.drive[1] != ':':
        raise ValueError('WSL cleanup requires a local drive path')
    linux_script = '/mnt/' + script.drive[0].lower() + script.as_posix()[2:]
    command = ['wsl.exe', '-d', distro, '--', 'python3', linux_script,'--native-workspace','--all']
    if all_safe:
        if not apply_cleanup or permanent:command[4:4] = ['sudo', '-n', '--']
    if apply_cleanup:
        command.append('--apply')
    if permanent:
        command.append('--permanent')
    if receipt is not None:
        command.append('--apply-receipt')
    try:
        result = run(command, input_text=json.dumps(receipt)) if receipt is not None else run(command)
        return json.loads(result.stdout)
    except subprocess.CalledProcessError as error:
        return {'bytes': 0, 'candidates': [], 'skipped': [{'path': distro,
                'reason': (error.stderr or str(error)).strip()}]}


def native_cache_root():
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,63}',PRODUCT):raise ValueError('Invalid project cache identity')
    return desktop_home()/'.cache'/PRODUCT.lower()


def workspace_plan(root,temp,days,references,pids,**options):
    items,skipped=plan(root,temp,days,references,pids,**options)
    cache=native_cache_root()
    if os.name=='posix' and root!=cache and cache.exists():
        contained(cache,cache.parent)
        extra,blocked=plan(cache,temp,days,references,pids,**dict(options,include_temp=False))
        items.extend(extra);skipped.extend(blocked)
    return items,skipped


def native_workspace():
    """Only this repository's canonical WSL snapshot, not arbitrary user paths."""
    if os.name != 'posix' or 'microsoft' not in os.uname().release.lower():
        raise ValueError('native workspace delegation requires WSL')
    if not ROOT.as_posix().startswith('/mnt/'):
        raise ValueError('authoritative Git root must be the mounted Windows repository')
    target=native_cache_root()
    if target.exists() or target.is_symlink():contained(target,target.parent)
    return target


def default_wsl_distro():
    if os.name != 'nt' or not shutil.which('wsl.exe'):
        return None
    configured=os.environ.get('FRAME_WSL_DISTRO','').strip()
    if configured:return configured
    result = subprocess.run(['wsl.exe','--exec','printenv','WSL_DISTRO_NAME'],capture_output=True,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    return result.stdout.decode('utf-8',errors='replace').strip() if result.returncode==0 else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true')
    parser.add_argument('--permanent', action='store_true')
    parser.add_argument('--gui', action='store_true')
    parser.add_argument('--all', action='store_true',help='All existing cleanup categories (the only scope, also the default)')
    parser.add_argument('--apply-receipt', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--wsl-distro',
                        help='Also scan Linux temp and this repository native snapshot in explicit WSL')
    parser.add_argument('--native-workspace', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--usage', action='store_true',
                        help='Include read-only sizes of workspace build/dist/runtime and temp')
    args = parser.parse_args()
    if args.gui and args.wsl_distro:
        parser.error('WSL and temporary-only cleanup currently use the CLI confirmation path')
    if args.wsl_distro and os.name != 'nt':
        parser.error('--wsl-distro is available only on Windows')
    if args.apply_receipt and not args.apply:
        parser.error('--apply-receipt requires --apply')
    if args.gui:
        return gui(0)
    if os.name == 'nt' and not args.wsl_distro:
        args.wsl_distro = default_wsl_distro()
    references, pids = process_references()
    workspace_root = native_workspace() if args.native_workspace else ROOT
    disk_root=next(path for path in (workspace_root,*workspace_root.parents) if path.exists())
    free_before = shutil.disk_usage(disk_root).free
    candidates, skipped = workspace_plan(workspace_root, Path(tempfile.gettempdir()), 0, references, pids,
                               source_exports=True, archived_artifacts=True, full_scope=True, git_root=ROOT,
                               maintenance_home=desktop_home() if os.name == 'posix' else None,permanent=args.permanent)
    if args.apply_receipt:
        receipt = json.load(sys.stdin)
        candidates = [item for item in candidates if asdict(item) in receipt]
    report = {'candidates': [asdict(item) for item in candidates], 'skipped': skipped,
              'bytes': sum(item.bytes for item in candidates)}
    report['filesystem_free_before'] = free_before
    report['workspace_root'] = str(workspace_root)
    if args.usage:
        report['usage'] = [usage(path) for path in (
            workspace_root / 'build', workspace_root / 'dist',
            workspace_root / 'ui_runtime', Path(tempfile.gettempdir())) if path.exists()]
    if args.apply:
        report['removed'], report['cleanup_skipped'] = apply(
            candidates, args.permanent, repository_root=workspace_root, git_root=ROOT)
    if args.wsl_distro:
        report['wsl'] = wsl_temp_cleanup(args.wsl_distro, 0, args.apply, args.permanent,
                                       workspace=True, all_safe=True)
    report['filesystem_free_after'] = shutil.disk_usage(disk_root).free
    print(json.dumps(report, indent=2, ensure_ascii=True))


def gui(days=0):
    import tkinter as tk
    from tkinter import messagebox, ttk
    import threading
    window = tk.Tk()
    window.title('开发缓存清理')
    window.geometry('820x560')
    ttk.Label(window, text='保留 UI 构建缓存、运行组件、用户配置、源码和固定测试输入。').pack(pady=8)
    permanent = tk.BooleanVar(value=False)
    ttk.Checkbutton(window, text='永久删除（立即释放空间，不能从回收站恢复）', variable=permanent).pack(anchor='w', padx=12)
    ttk.Label(window, text='默认移入回收站；清理目录中除明确排除项外，其他内容全部纳入。').pack(anchor='w', padx=12)
    ttk.Label(window, text='全部清理类别；不按天数、文档引用或 Git 备份筛除历史证据。').pack(anchor='w', padx=12)
    output = tk.Text(window, wrap='none')
    output.pack(fill='both', expand=True, padx=12, pady=8)
    status = tk.StringVar(value='点击扫描查看可清理清单，不会自动删除。')
    ttk.Label(window, textvariable=status).pack()
    controls = ttk.Frame(window)
    controls.pack(pady=8)
    state = {'items': [], 'wsl': None}
    distro = default_wsl_distro()

    def finish(value, error, cleaning):
        scan_button.config(state='normal')
        if error:
            status.set('检查失败，未继续清理。')
            messagebox.showerror('检查失败', error)
            return
        output.delete('1.0', 'end')
        if cleaning:
            removed, skipped = value
            state['items'] = []
            status.set(f'已处理 {len(removed)} 项，跳过 {len(skipped)} 项。')
            output.insert('end', '\n'.join(removed) + '\n\n' + json.dumps(skipped, indent=2, ensure_ascii=False))
        else:
            items, skipped, wsl_report = value
            state['items'] = items
            state['wsl'] = wsl_report
            linux_items = (wsl_report or {}).get('candidates', [])
            total_bytes = sum(item.bytes for item in items) + (wsl_report or {}).get('bytes', 0)
            total_skipped = len(skipped) + len((wsl_report or {}).get('skipped', []))
            status.set(f'可清理 {len(items) + len(linux_items)} 项，共 {total_bytes / 1024**3:.2f} GiB；跳过 {total_skipped} 项。')
            output.insert('end', '\n'.join(f'{item.bytes / 1024**2:.1f} MiB  {item.path}' for item in items))
            output.insert('end', '\n\n跳过：\n' + json.dumps(skipped, indent=2, ensure_ascii=False))
            if wsl_report is not None:
                output.insert('end', '\n\nWSL: ' + json.dumps(wsl_report, indent=2, ensure_ascii=False))
            clean_button.config(state='normal' if items or (wsl_report or {}).get('candidates') else 'disabled')

    def start(cleaning=False):
        selected_days = 0
        selected_items = list(state['items'])
        linux_receipt = (state.get('wsl') or {}).get('candidates', [])
        delete = permanent.get()
        if cleaning and not messagebox.askyesno('确认清理',
                f'处理清单中的 {len(selected_items) + len(linux_receipt)} 项？\n' + ('永久删除，不能撤销。' if delete else '移入回收站。')):
            return
        scan_button.config(state='disabled')
        clean_button.config(state='disabled')
        status.set('正在处理，请稍候…')

        def work():
            try:
                if cleaning:
                    removed, skipped = apply(selected_items, delete)
                    if distro:
                        report = wsl_temp_cleanup(distro, selected_days, True, delete, workspace=True,
                                                  all_safe=True, receipt=linux_receipt)
                        removed += report.get('removed', [])
                        skipped += report.get('skipped', []) + report.get('cleanup_skipped', [])
                    result = removed, skipped
                else:
                    references, pids = process_references()
                    items, skipped = workspace_plan(ROOT, Path(tempfile.gettempdir()), selected_days, references, pids,
                                          source_exports=True,archived_artifacts=True,full_scope=True,
                                          maintenance_home=desktop_home() if os.name == 'posix' else None,permanent=delete)
                    report = wsl_temp_cleanup(distro, selected_days, permanent=delete,workspace=True, all_safe=True) if distro else None
                    result = items, skipped, report
                window.after(0, finish, result, None, cleaning)
            except Exception as error:
                window.after(0, finish, None, str(error), cleaning)
        threading.Thread(target=work, daemon=True).start()

    scan_button = ttk.Button(controls, text='扫描', command=start)
    scan_button.pack(side='left', padx=8)
    clean_button = ttk.Button(controls, text='清理清单', command=lambda: start(True), state='disabled')
    clean_button.pack(side='left', padx=8)
    window.mainloop()


if __name__ == '__main__':
    main()
