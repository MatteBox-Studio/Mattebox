"""Offline, runtime-only native release packaging; never copy the build tree."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import struct
import tarfile
import tempfile
import zipfile
from generate_application_info import load_application
from release_privacy import validate_release_privacy
from full_package_password import PasswordRecord, password_record, validate_password, write_header
from release_notes import release_notes_for_publish,publication_day
import full_package_archive
import update_storage
from build_environment import run_background
from check_document_decoder import check as check_document_decoder
from cmake_cache_guard import check_cmake_cache
from qt_sdk import windows_qt_prefix

ROOT = Path(__file__).resolve().parents[2]


def run(args, **kwargs):
    return run_background([str(arg) for arg in args], check=True, **kwargs)


def copy(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def image_plugins(sdk,windows):
    directory=Path(sdk)/'plugins/imageformats'
    names=[('q'+codec+'.dll' if windows else 'libq'+codec+'.so')
           for codec in ('jpeg','gif','ico','webp','tiff')]
    if not (directory/names[0]).is_file():raise RuntimeError('JPEG image decoder missing from the build SDK')
    return ['imageformats/'+name for name in names if (directory/name).is_file()]


def bundle_release_defaults(source, destination):
    """Admit bounded, plain JSON defaults before the signed inventory is built."""
    source=Path(source)
    if not source.exists() and not source.is_symlink():return
    pending=[source];files=[];total=0
    while pending:
        path=pending.pop();info=path.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info,'st_file_attributes',0)&0x400:
            raise ValueError('Release defaults cannot contain links or reparse points')
        if stat.S_ISDIR(info.st_mode):
            pending.extend(path.iterdir())
            if len(pending)+len(files)>512:raise ValueError('Release defaults tree exceeds bound')
            continue
        if not stat.S_ISREG(info.st_mode) or path.suffix!='.json' or info.st_size>8*1024*1024:
            raise ValueError('Release defaults must be bounded JSON object files')
        total+=info.st_size
        if total>16*1024*1024 or len(files)>=129:raise ValueError('Release defaults batch exceeds bound')
        with path.open('r',encoding='utf-8') as stream:value=json.load(stream)
        if not isinstance(value,dict):raise ValueError('Release defaults must be JSON objects')
        files.append(path)
    for path in files:copy(path,Path(destination)/path.relative_to(source))


def file_hash(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def verify_native_application(binary,application):
    import base64
    expected=dict(product=application['product'],version=application['version'],update_protocol=1,
        public_key_sha256=hashlib.sha256(base64.b64decode(application['public_key_der_base64'],validate=True)).hexdigest())
    metadata=run_background([str(binary),'--application-info'],capture_output=True,
        check=True,timeout=15,encoding='utf-8')
    if len(metadata.stdout)>16384 or json.loads(metadata.stdout)!=expected:
        raise RuntimeError('Compiled launcher/runtime product metadata differs from release configuration')


def linux_dependencies(binary, sdk):
    output = run(['ldd', binary], capture_output=True, text=True,
                 env=dict(os.environ, LD_LIBRARY_PATH=str(sdk / 'lib'))).stdout
    if 'not found' in output:
        raise RuntimeError(output)
    return [Path(path) for path in re.findall(r'=> (/\S+)', output)]


def release_credentials(application, *, private=None, shared=None):
    """Load one product generation; Windows delegates it only via anonymous stdin."""
    import base64
    from cryptography.hazmat.primitives import serialization
    from publisher_secrets import PublisherSecrets
    if shared is not None:
        if set(shared)!={'signing_key','password','revision','product'} or shared['product']!=application['product']:
            raise ValueError('Invalid product packaging credential envelope')
        private=base64.b64decode(shared['signing_key'],validate=True)
        password=validate_password(shared['password']);revision=shared['revision']
        if not re.fullmatch('[1-9][0-9]*-[a-f0-9]{32}',revision):raise ValueError('Invalid full-package password generation')
        record=PasswordRecord(application['product'],revision,hashlib.sha256(password.encode('utf-8')).hexdigest(),password)
    else:
        private=private or PublisherSecrets(application['product']).get('signing-key')
        record=None
    if not private or len(private)>16384:raise ValueError('Product signing key is unavailable or exceeds bound')
    key=serialization.load_pem_private_key(private,password=None)
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    if public!=base64.b64decode(application['public_key_der_base64'],validate=True):
        raise ValueError('Signing key does not match the compiled product trust anchor')
    record=record or password_record(ROOT,application['product'])
    return key,record,dict(product=record.product,signing_key=base64.b64encode(private).decode('ascii'),
                           password=record.password,revision=record.revision)


def bundle_archive_tool(stage,profile):
    source=full_package_archive.tool_path(profile)
    copy(source,stage/'tools/7zip'/source.name)
    for component in full_package_archive.TOOLS['profiles'][profile].get('companions',[]):
        copy(ROOT/'dev/third_party/7zip'/component['file'],stage/'tools/7zip'/Path(component['file']).name)
    for license_name in ('License.txt','copying.txt','unRarLicense.txt'):
        copy(ROOT/'dev/third_party/7zip/licenses'/license_name,stage/'licenses/7zip'/license_name)
    copy(ROOT/'dev/third_party/7zip/NOTICE.txt',stage/'licenses/7zip/NOTICE.txt')


def export_retail(stage,output,application,profile,record,key,build):
    with tempfile.TemporaryDirectory(prefix='retail-output-',dir=build) as directory:
        raw=Path(directory)/'retail.7z'
        full_package_archive.create(stage,raw,application['product'],profile,application['version'],record.password,key.public_key())
        name=update_storage.key(application['product'],profile,application['version'],'full',file_hash(raw),'7z').rsplit('/',1)[1]
        # Delivery names retain branding; immutable remote storage keys stay canonical.
        name=application['product']+name[len(application['product']):]
        archive=output/name;owned=False
        try:
            with archive.open('xb') as target,raw.open('rb') as source:
                owned=True;shutil.copyfileobj(source,target,256*1024);target.flush();os.fsync(target.fileno())
        except Exception:
            if owned:archive.unlink(missing_ok=True)
            raise
    return archive


def export_offline_bundle(archive,destination,application,profile,key,package):
    """Write the native CRFOFF1 envelope around one signed update archive."""
    from cryptography.hazmat.primitives import serialization
    from update_package_format import sign_manifest,verify_discovery
    archive=Path(archive);destination=Path(destination)
    if destination.exists():raise RuntimeError('Refusing to overwrite an existing offline bundle: '+str(destination))
    encode=lambda value:base64.b64encode(value.encode('utf-8')).decode('ascii')
    common=dict(url=encode('https://offline.invalid/'+archive.name),size=str(archive.stat().st_size),
        sha256=file_hash(archive),file_name=encode(archive.name))
    values=dict(format='1',product=application['product'],version=application['version'],
        release_id=package['release_id'],notes=encode(''))
    prefix='asset.'+profile+'.';values.update({prefix+name:value for name,value in common.items()})
    values[prefix+'base_version']=encode('*');values[prefix+'minimum_version']=encode('*')
    prefix='full.'+profile+'.';values.update({prefix+name:value for name,value in common.items()})
    values[prefix+'base_version']=encode('');values[prefix+'target_version']=encode(application['version'])
    values[prefix+'password_revision']=encode('native-zip-1')
    payload=''.join(name+'='+value+'\n' for name,value in values.items()).encode('utf-8')
    envelope=json.dumps(dict(schema=1,payload=base64.b64encode(payload).decode('ascii'),
        signature=base64.b64encode(sign_manifest(key,payload)).decode('ascii')),separators=(',',':')).encode('utf-8')
    public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
    verify_discovery(envelope,public,application['product'],version=application['version'])
    destination.parent.mkdir(parents=True,exist_ok=True);owned=False
    try:
        with destination.open('xb') as target,archive.open('rb') as source:
            owned=True;target.write(b'CRFOFF1');target.write(struct.pack('>I',len(envelope)));target.write(envelope)
            shutil.copyfileobj(source,target,256*1024);target.flush();os.fsync(target.fileno())
    except Exception:
        if owned:destination.unlink(missing_ok=True)
        raise
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--linux', action='store_true')
    parser.add_argument('--output', type=Path, default=ROOT / 'dist')
    parser.add_argument('--update-package', type=Path, help='Also create a signed full update ZIP before removing staging')
    parser.add_argument('--offline-bundle',type=Path,help='Also create an importable signed CRFOFF1 offline bundle')
    parser.add_argument('--private-key-stdin', action='store_true', help='Receive the product signing key through the anonymous input pipe')
    parser.add_argument('--credentials-stdin',action='store_true',help='Receive bounded cross-platform release credentials through anonymous stdin')
    parser.add_argument('--application-config', type=Path, default=ROOT / 'dev/config/application.json')
    parser.add_argument('--publication',action='store_true',help='Prepare only the canonical first-heading publication date before packaging')
    parser.add_argument('--qtgui-candidate',action='store_true',help='Build an isolated Windows candidate package; never publish it')
    args = parser.parse_args()
    application = load_application(args.application_config.resolve())
    release_notes_for_publish(ROOT,application['version'],publication_date=publication_day() if args.publication else None)
    product = application['product']
    windows = sys.platform == 'win32'
    if args.qtgui_candidate and (not windows or args.linux or args.publication or args.update_package or args.offline_bundle):
        parser.error('QtGui candidate is restricted to an isolated local Windows package')
    if args.private_key_stdin and args.credentials_stdin:parser.error('Use one anonymous credential input')
    retail=bool(application['public_key_der_base64'])
    if (args.update_package or args.offline_bundle) and not retail:parser.error('Signed update packaging requires a configured product trust anchor')
    key=record=shared=None
    if retail:
        raw=sys.stdin.buffer.read(24577) if args.credentials_stdin or args.private_key_stdin else None
        if raw is not None and len(raw)>24576:raise ValueError('Packaging credential input exceeds bound')
        key,record,shared=release_credentials(application,
            private=raw if args.private_key_stdin else None,shared=json.loads(raw) if args.credentials_stdin else None)
    elif args.credentials_stdin or args.private_key_stdin:parser.error('Credential input requires a configured product trust anchor')
    if windows and args.linux:
        source = '/mnt/' + ROOT.drive[0].lower() + ROOT.as_posix()[2:]
        destination = args.output.resolve()
        linux_output = '/mnt/' + destination.drive[0].lower() + destination.as_posix()[2:]
        from build_environment import wsl_command
        command = wsl_command(source,['python3','dev/tools/package_release.py','--output',linux_output])
        if args.update_package:
            target = args.update_package.resolve()
            command.extend(['--update-package', '/mnt/' + target.drive[0].lower() + target.as_posix()[2:]])
        if args.offline_bundle:
            target=args.offline_bundle.resolve()
            command.extend(['--offline-bundle','/mnt/'+target.drive[0].lower()+target.as_posix()[2:]])
        if retail:command.append('--credentials-stdin')
        if args.publication:command.append('--publication')
        target=args.application_config.resolve()
        command.extend(['--application-config','/mnt/'+target.drive[0].lower()+target.as_posix()[2:]])
        run(command,**({'input':json.dumps(shared,ensure_ascii=True).encode('ascii')} if retail else {}))
        return
    # DrvFS cannot faithfully store Unix modes. Only the Linux runtime tree
    # lives in an owned native temporary workspace; logs/builds stay in build/.
    if not windows and retail:
        with tempfile.TemporaryDirectory(prefix='frame-release-posix-') as directory:
            return package(args,application,windows,key,record,Path(directory))
    return package(args,application,windows,key,record,ROOT/'build/release/staging')


def package(args,application,windows,key,record,stage_parent):
    check_document_decoder(ROOT)
    product=application['product'];retail=bool(application['public_key_der_base64'])
    platform = 'windows-x64' if windows else 'linux-x64'
    profile='win-x64' if windows else 'linux-x64'
    output = args.output.resolve()
    if args.qtgui_candidate and not output.is_relative_to((ROOT/'build').resolve()):
        raise ValueError('QtGui candidate packages must remain under build/')
    build = ROOT / 'build/release' / ('windows' if windows else 'linux')
    if args.qtgui_candidate:
        build = ROOT / 'build/release/windows-qtgui-candidate'
    check_cmake_cache(ROOT,build)
    reports = ROOT / 'build/release/reports'
    from build_environment import linux_qt_sdk
    sdk = windows_qt_prefix() if windows else linux_qt_sdk()
    stage = stage_parent / (product+'-'+profile if retail else product+'-'+platform)
    archive = output / (product + '-' + platform + ('.zip' if windows else '.tar.xz'))
    if stage.exists():
        raise RuntimeError('Refusing to overwrite an existing package: ' + str(stage))
    if not retail and archive.exists():
        raise RuntimeError('Refusing to overwrite an existing archive: ' + str(archive))
    build.mkdir(parents=True, exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)
    reports.mkdir(parents=True, exist_ok=True)
    configure = ['cmake', '-S', ROOT, '-B', build, '-G', 'Ninja',
                 '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF',
                 '-DFRAME_APPLICATION_CONFIG='+str(args.application_config.resolve()),
                 '-DCMAKE_PREFIX_PATH=' + str(sdk)]
    if retail:
        header=build/'private/full_package_secret.h';write_header(header,record)
        configure.append('-DFRAME_FULL_PACKAGE_SECRET='+str(header))
    else:configure.append('-DFRAME_FULL_PACKAGE_SECRET=')
    if windows:
        prefix = json.loads((ROOT / 'build/include-prefix.json').read_text(encoding='utf-8'))
        configure.append('-DWIDGETS_MSVC_INCLUDE_PREFIX=' + prefix)
        if args.qtgui_candidate:
            configure.extend(['-DFRAME_BUILD_QTGUI_CANDIDATE=ON','-DFRAME_TEST_QTGUI_CANDIDATE=ON'])
    with (reports / (platform + '-build.log')).open('w', encoding='utf-8') as log:
        run(configure, stdout=log, stderr=subprocess.STDOUT)
        run(['cmake', '--build', build, '--target', product, 'FrameLauncher', '--parallel', '2'],
            stdout=log, stderr=subprocess.STDOUT)
    executable = product + ('.exe' if windows else '')
    copy(build / executable, stage / executable)
    if not windows:
        copy(build / (product + '-session'), stage / (product + '-session'))
        run(['strip', '--strip-unneeded', stage / (product + '-session')])
    if windows:
        copy(build / 'FrameDiagnostics.exe', stage / 'FrameDiagnostics.exe')
        copy(ROOT / 'dev/third_party/expat-preview/libexpat-1.dll', stage / 'libexpat-1.dll')
        run([sdk / 'bin/windeployqt.exe', '--release', '--no-translations',
             '--no-opengl-sw', '--no-system-d3d-compiler', '--no-system-dxc-compiler',
             '--no-compiler-runtime',
             '--no-quick-import', '--no-qml', '--skip-plugin-types',
             'generic,qmltooling,imageformats,iconengines,networkinformation,tls',
             stage / executable])
        copy(build / 'qtgui_candidate/bin/Qt6Gui.dll', stage / 'Qt6Gui.dll')
        # Use the OS TLS provider, not an unused OpenSSL DLL distribution.
        copy(sdk / 'plugins/tls/qschannelbackend.dll', stage / 'tls/qschannelbackend.dll')
        for plugin in image_plugins(sdk,True):copy(sdk/'plugins'/plugin,stage/plugin)
        copy(build / 'platforms/qwindows.dll', stage / 'platforms/qwindows.dll')
        runtime = Path(os.environ['VCToolsRedistDir']) / 'x64/Microsoft.VC143.CRT'
        for library in runtime.glob('*.dll'):
            copy(library, stage / library.name)
        config = '[Paths]\nPrefix=.\nPlugins=.\n'
    else:
        plugins = ['tls/libqopensslbackend.so', 'platforms/libqxcb.so', 'platforms/libqwayland-egl.so',
                   'platforms/libqwayland-generic.so']
        plugins.extend(image_plugins(sdk,False))
        for category in ('xcbglintegrations', 'wayland-graphics-integration-client',
                         'wayland-shell-integration', 'wayland-decoration-client',
                         'platforminputcontexts'):
            plugins.extend(str(path.relative_to(sdk / 'plugins'))
                           for path in (sdk / 'plugins' / category).glob('*.so'))
        binaries = [stage / executable]
        for plugin in plugins:
            destination = stage / 'plugins' / plugin
            copy(sdk / 'plugins' / plugin, destination)
            binaries.append(destination)
        libraries = {}
        for binary in binaries:
            for dependency in linux_dependencies(binary, sdk):
                if dependency.is_relative_to(sdk) or dependency.name.startswith('libexpat.so'):
                    libraries[dependency.name] = dependency
        for name, source in libraries.items():
            destination = stage / 'lib' / name
            copy(source, destination)
            binaries.append(destination)
        for binary in binaries:
            relative = os.path.relpath(stage / 'lib', binary.parent)
            run(['patchelf', '--set-rpath', '$ORIGIN/' + relative, binary])
            run(['strip', '--strip-unneeded', binary])
        config = '[Paths]\nPrefix=.\nPlugins=plugins\nLibraries=lib\n'
        (stage / 'SYSTEM-REQUIREMENTS.txt').write_text(
            'Linux x86-64; built on Debian 12 (glibc 2.36).\n'
            'Requires system X11/XCB or Wayland, fontconfig/freetype, OpenGL/EGL and OpenSSL 3.\n'
            'Qt and its SDK-provided runtime dependencies are included.\n'
            'Video previews use the desktop thumbnail service (for example Tumbler); without one, file icons remain available.\n'
            'Run ./' + product + '; no Qt SDK or Python runtime is required.\n', encoding='utf-8')
    (stage / 'qt.conf').write_text(config, encoding='utf-8')
    copy(ROOT / 'ui_runtime/config/ChangeLog.md', stage / 'ui_runtime/config/ChangeLog.md')
    copy(ROOT / 'dev/third_party/expat-preview/LICENSE', stage / 'licenses/Expat.txt')
    copy(ROOT / 'dev/third_party/expat-preview/NOTICE.md', stage / 'licenses/Expat-NOTICE.md')
    if not windows:copy(ROOT / 'dev/third_party/expat-preview/LICENSE-linux', stage / 'licenses/Expat-linux.txt')
    bundle_release_defaults(ROOT/'ui_runtime/config/defaults',stage/'defaults')
    # Notices are runtime distribution requirements, not development debris.
    shutil.copytree(ROOT / 'dev/third_party/qtbase/LICENSES', stage / 'licenses/Qt')
    copy(ROOT / 'dev/third_party/qt_stream_scale/NOTICE.txt', stage / 'licenses/Qt-stream-scale-NOTICE.txt')
    for dependency in ('qwindowkit', 'miniz-3.0.2'):
        copy(ROOT / 'dev/third_party' / dependency / 'LICENSE',
             stage / 'licenses' / (dependency + '.txt'))
    for source, name in (
        ('openexr-3.5.2/LICENSE.md', 'OpenEXR.txt'),
        ('openexr-3.5.2/PATENTS', 'OpenEXR-PATENTS.txt'),
        ('imath-3.2.3/LICENSE.md', 'Imath.txt'),
        ('openexr-3.5.2/external/deflate/COPYING', 'libdeflate.txt'),
        ('openexr-3.5.2/external/OpenJPH/LICENSE', 'OpenJPH.txt'),
        ('openexr-3.5.2/external/zstd/LICENSE', 'zstd.txt'),
    ):
        copy(ROOT/'dev/third_party'/source, stage/'licenses'/name)
    if retail:bundle_archive_tool(stage,profile)
    copy(ROOT / 'ui_runtime/resources/branding/application-256.png', stage / 'branding/application.png')
    copy(ROOT / 'ui_runtime/resources/branding/application.ico', stage / 'branding/application.ico')
    runtime = stage / 'runtime'
    runtime.mkdir()
    for path in list(stage.iterdir()):
        if path != runtime:
            shutil.move(str(path), runtime / path.name)
    copy(build / ('FrameLauncher.exe' if windows else 'FrameLauncher'), stage / executable)
    if not windows:
        run(['strip', '--strip-unneeded', stage / executable])
        for path in stage.rglob('*'):
            if path.is_file():
                with path.open('rb') as stream:elf=stream.read(4)==b'\x7fELF'
                path.chmod(0o755 if elf else 0o644)
    if {path.name for path in stage.iterdir()} != {executable, 'runtime'}:
        raise RuntimeError('Package root must contain only launcher and runtime directory')
    if args.update_package or args.offline_bundle or retail:
        from cryptography.hazmat.primitives import serialization
        from build_update_package import build as build_update
        for binary in (stage / executable, runtime / executable):
            verify_native_application(binary,application)
        with tempfile.TemporaryDirectory(prefix='inventory-',dir=build) as directory:
            signed_path=args.update_package or Path(directory)/'full-native.zip'
            update_package=build_update(stage, signed_path, product, profile, application['version'], key)
            with zipfile.ZipFile(signed_path) as signed:
                for name in ('runtime/update.manifest', 'runtime/update.signature'):
                    (stage / name).write_bytes(signed.read(name))
            if args.offline_bundle:
                export_offline_bundle(signed_path,args.offline_bundle.resolve(),application,profile,key,update_package)
    forbidden = {'.pdb', '.obj', '.o', '.a', '.lib', '.py', '.cpp', '.h'}
    files = sorted(path for path in stage.rglob('*') if path.is_file())
    validate_release_privacy(stage, product)
    for path in files:
        if path.suffix.lower() in forbidden or 'Qt6Test' in path.name:
            raise RuntimeError('Unexpected development dependency: ' + str(path))
    manifest = [{'path': path.relative_to(stage).as_posix(), 'bytes': path.stat().st_size,
                 'sha256': file_hash(path)} for path in files]
    (reports / (platform + '-manifest.json')).write_text(
        json.dumps(manifest, indent=2), encoding='utf-8')
    if retail:
        archive=export_retail(stage,output,application,profile,record,key,build)
    elif windows:
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as package:
            for path in files:
                package.write(path, path.relative_to(stage.parent))
    else:
        with tarfile.open(archive, 'w:xz', preset=6) as package:
            package.add(stage, arcname=stage.name)
    runtime_bytes = sum(path.stat().st_size for path in files)
    shutil.rmtree(stage)
    print(json.dumps({'archive': str(archive), 'compressed_bytes': archive.stat().st_size,
                      'runtime_bytes': runtime_bytes,
                      'files': len(files)}, indent=2))


if __name__ == '__main__':
    from pipeline_resources import managed_entry
    managed_entry(Path(__file__).resolve().parents[2])
    main()
