"""Publish one verified product/profile through its isolated update gateway."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import zipfile
import tempfile
import subprocess
import sys

from generate_application_info import load_application
from publisher_secrets import PublisherSecrets
from update_cloudflare import GatewaySession
from update_package_format import verify_inventory, release_identity, sign_manifest, compare_publication_versions, verify_discovery
from update_upload import ArtifactPublisher,local_artifact,verified_release
import update_publication_history
from candidate_access import candidate_batch,recover_shared_code,sync_candidate_code,rotate_candidate_code
from verify_update_download import verify as verify_public_download
from release_notes import release_notes_for_publish,require_bundled_changelog,publication_day
from build_environment import run_background

ROOT = Path(__file__).resolve().parents[2]


def build_publication(args,application):
    """Compose the existing native package and entry owners, never bypass them."""
    from validate_frame import source_digest
    release_notes_for_publish(ROOT,application['version'],args.notes,publication_date=publication_day())
    args.notes=None
    revision=source_digest(publication=True)
    parent=ROOT/'build/release/publication-build';parent.mkdir(parents=True,exist_ok=True)
    job=Path(tempfile.mkdtemp(prefix=args.profile+'-',dir=parent))
    output=args.output.resolve() if args.output else ROOT/'dist'/job.name
    if output.exists() and any(output.iterdir()):raise ValueError('Publication build requires an empty delivery directory')
    native=job/'full-native.zip'
    if args.profile=='win-x64':
        if sys.platform!='win32':raise ValueError('Windows publication requires the native Windows build host')
        command=['cmd','/c',str(ROOT/'dev/tools/package_windows.cmd')]
    else:
        command=[sys.executable,str(ROOT/'dev/tools/package_release.py')]
        if sys.platform=='win32':command.append('--linux')
    command+=['--output',str(output),'--update-package',str(native),'--publication','--application-config',str(args.application_config.resolve())]
    with (job/'package.log').open('wb') as log:
        run_background(command,cwd=ROOT,check=True,stdout=log,stderr=subprocess.STDOUT)
    if source_digest(publication=True)!=revision:raise RuntimeError('Source changed during publication build')
    archives=list(output.glob(application['product']+'-v*-'+args.profile+'-*.7z'))
    if len(archives)!=1:raise RuntimeError('Publication build must produce exactly one retail archive')
    require_bundled_changelog(native,ROOT,application['version'])
    entry=[sys.executable,str(ROOT/'dev/tools/verify_retail_release.py'),'--archive',str(archives[0]),
        '--profile',args.profile,'--report',str(job/'entry.json'),'--application-config',str(args.application_config.resolve())]
    if args.profile=='win-x64':entry.append('--browser-entry')
    with (job/'entry.log').open('wb') as log:
        run_background(entry,cwd=ROOT,check=True,stdout=log,stderr=subprocess.STDOUT)
    if source_digest(publication=True)!=revision:raise RuntimeError('Source changed during publication entry acceptance')
    args.package=native;args.full_package=archives[0]
    resume=[sys.executable,str(ROOT/'dev/tools/publish_update.py'),'--package',str(native),
        '--full-package',str(archives[0]),'--profile',args.profile,'--channel',args.channel,
        '--application-config',str(args.application_config.resolve()),'--apply']
    checkpoint=dict(stage='upload-ready',network=False,source_revision=revision,command=resume,
        package=str(native),full_package=str(archives[0]),entry_report=str(job/'entry.json'))
    receipt=job/'upload-ready.json'
    receipt.write_text(json.dumps(checkpoint,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(dict(stage='upload-ready',network=False,receipt=str(receipt))),flush=True)


def retail_package(path,key,product,profile,version,release_id,password):
    import full_package_archive
    staging=ROOT/'build/release/retail-preflight';staging.mkdir(parents=True,exist_ok=True)
    with local_artifact(path) as (_,archive_identity), tempfile.TemporaryDirectory(prefix='verified-',dir=staging) as directory:
        root,fields=full_package_archive.extract(path,Path(directory)/'payload',product,profile,
            password=password.password,public_key=key.public_key())
        _,entries=full_package_archive.signed_inventory(root,key.public_key(),product,profile)
        actual=release_identity(product,profile,fields['version'],list(entries.values()))
        if fields['version']!=version or actual!=release_id:raise ValueError('Retail package differs from the signed native target')
    return dict(path=Path(path),password_revision=password.revision,target_version=version,archive_identity=archive_identity)


def _verified_package(path, key, product, profile):
    with local_artifact(path) as (stream,identity), zipfile.ZipFile(stream) as archive:
        names = archive.namelist()
        if len(names) > 200004 or len(set(names)) != len(names):
            raise ValueError('Invalid package inventory')
        for name, limit in [('runtime/update.manifest', 16 * 1024 * 1024), ('runtime/update.signature', 16384)]:
            if archive.getinfo(name).file_size > limit:
                raise ValueError('Package metadata exceeds bound')
        manifest=archive.read('runtime/update.manifest')
        fields, entries = verify_inventory(manifest,
            archive.read('runtime/update.signature'), key.public_key(), product, profile)
        # No network mutation until every declared payload has been verified.
        expected = {'runtime/update.manifest', 'runtime/update.signature'}
        for index in range(len(entries)):
            prefix = 'file.' + str(index) + '.'
            if fields.get(prefix + 'apply') != '1':
                continue
            name = base64.b64decode(fields[prefix + 'path'], validate=True).decode('utf-8')
            entry = entries[name]
            expected.add(name)
            if archive.getinfo(name).file_size != entry['size']:
                raise ValueError('Package payload size mismatch')
            digest = hashlib.sha256()
            with archive.open(name) as stream:
                while block := stream.read(256 * 1024):
                    digest.update(block)
            if digest.hexdigest() != entry['sha256']:
                raise ValueError('Package payload digest mismatch')
        if set(names) != expected:
            raise ValueError('Package contains unsigned files')
    return (fields,release_identity(product,profile,fields['version'],list(entries.values())),
        identity,hashlib.sha256(manifest).hexdigest())


def package_identity(path,key,product,profile):
    return _verified_package(path,key,product,profile)[:2]


def publication_packages(full, exact, key, product, profile):
    fields,identity,archive_identity,_ = _verified_package(full,key,product,profile)
    if fields.get('kind') != 'full':
        raise ValueError('Publication requires a full target package')
    result = [dict(path=full, prefix='asset.' + profile + '.', base_version='*',
                   version=fields['version'], release_id=identity,archive_identity=archive_identity)]
    seen = set()
    for baseline, patch in exact:
        base,base_release_id,_,base_id = _verified_package(baseline,key,product,profile)
        target,target_id,archive_identity,_ = _verified_package(patch,key,product,profile)
        if target.get('kind') != 'patch' or target.get('base_id') != base_id:
            raise ValueError('Exact patch does not match signed base inventory')
        if target.get('base_release_id') and target['base_release_id']!=base_release_id:
            raise ValueError('Exact patch base release differs from signed inventory')
        if target_id != identity or target['version'] != fields['version']:
            raise ValueError('Exact patch target differs from full target')
        validate_patch_plan(base, target)
        version = base['version']
        if version in seen:
            raise ValueError('Ambiguous exact base version')
        seen.add(version)
        result.append(dict(path=patch, prefix='asset.' + profile + '.from.' + version + '.',
                           base_version=version, base_release_id=base_release_id,
                           version=fields['version'], release_id=identity,archive_identity=archive_identity))
    return result


def validate_patch_plan(base, target):
    def inventory(fields):
        result={}
        for index in range(int(fields['file_count'])):
            prefix=f'file.{index}.'
            path=base64.b64decode(fields[prefix+'path'],validate=True).decode('utf-8')
            result[path]=(tuple(fields[prefix+name] for name in ('size','sha256','mode','critical')),
                          fields[prefix+'apply'])
        return result
    original, replacement=inventory(base),inventory(target)
    for path,(metadata,apply) in replacement.items():
        if apply=='0' and (path not in original or original[path][0]!=metadata):
            raise ValueError('Patch omitted a file that differs from its signed base')
    removed={base64.b64decode(target[f'delete.{index}'],validate=True).decode('utf-8')
             for index in range(int(target['delete_count']))}
    if removed!=set(original)-set(replacement):
        raise ValueError('Patch deletion plan does not converge from its signed base')


def verify_release_envelope(raw, application, source_revision):
    return verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),
        application['product'],version=application['version'],source_revision=source_revision)


def cleanup_after_verified_publication(session,origin,token,profile,etag):
    try:
        _,result=session.gateway(origin+'/admin/cleanup/'+profile,token,dict(expectedEtag=etag))
        return result.get('verified') is not True
    except (RuntimeError,OSError,json.JSONDecodeError):
        # The release is already committed and read back. Cleanup has a durable
        # recovery entry; do not misreport a successful release as uncommitted.
        return True


def finish_local_cleanup(result,session,origin,token,application,profile,retained_paths=(),keep=False):
    """Post-commit maintenance never changes an already verified release result."""
    if not result.get('verified') or keep:return result
    try:
        from local_release_cleanup import prune
        publisher=ArtifactPublisher(session,origin,token,application['product'])
        retained=set()
        for channel in ('public','candidate'):
            _,state=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
            if state['state'] is None:continue
            fields=verified_release(publisher,state['state'],application,profile)
            for name,value in fields.items():
                if name.endswith('.file_name'):
                    retained.add(base64.b64decode(value,validate=True).decode('utf-8'))
        if not retained:raise RuntimeError('No signed retained archive inventory; local cleanup stopped')
        report=prune(ROOT,application['product'],profile,retained,retained_paths,apply=True)
        result['local_cleanup']=report;result['local_cleanup_pending']=bool(report['skipped'])
    except (OSError,RuntimeError,ValueError,KeyError,json.JSONDecodeError) as error:
        result['local_cleanup_pending']=True;result['local_cleanup_error']=str(error)
    return result


def promote_candidate(session, origin, token, application, profile, store, source_revision, source_check, after_verified=None):
    _,prior=session.gateway(origin+'/admin/state/'+profile+'/candidate',token,None,method='GET')
    state=prior['state']
    code=None
    if state:
        for purpose in ('candidate-code','candidate-pending'):
            raw=store.get(purpose)
            if raw:
                candidate=json.loads(raw)
                value=candidate.get('code','')
                if len(value)==6 and value.isascii() and value.isdigit() and hashlib.sha256(value.encode('ascii')).hexdigest()==state['codeHash']:
                    code=value
                    break
        if code is None:
            code=recover_shared_code(session,origin,token,application,store,state)
    channel='candidate' if state else 'public'
    url=application['manifest_url']+'?profile='+profile+'&channel='+channel
    with session.request(url,headers={'X-Update-Code':code} if code else {}) as response:
        before=response.read(256*1024+1)
    fields=verify_release_envelope(before,application,source_revision)
    if source_check()!=source_revision:
        raise RuntimeError('Source changed before candidate promotion')
    if state:
        if fields.get('release_id')!=state['releaseId']:
            raise RuntimeError('Signed candidate differs from publication pointer')
        _,result=session.gateway(origin+'/admin/promote/'+profile,token,
            dict(expectedEtag=prior['etag'],releaseId=state['releaseId'],sourceSnapshot=source_revision))
        if result['snapshot']!=state['snapshot']:
            raise RuntimeError('Promoted snapshot differs from tested candidate')
    with session.request(application['manifest_url']+'?profile='+profile+'&channel=public') as response:
        after=response.read(256*1024+1)
    if after!=before:
        raise RuntimeError('Promoted public envelope differs from tested candidate bytes')
    verify_public_download(session,application,profile,expected=after)
    publication=dict(product=application['product'],profile=profile,channel='public',version=fields['version'],
        release_id=fields['release_id'],promoted=True,verified=True)
    if after_verified:publication=after_verified(publication)
    pending=cleanup_after_verified_publication(session,origin,token,profile,result['etag'] if state else prior['etag'])
    return dict(publication,cleanup_pending=pending)


def publish_artifacts(session,publisher,application,profile,channel,prior,packages,notes,key,
                      source_revision,source_check,secrets,history,retail=None,after_verified=None):
    version=application['version'];release_id=packages[0]['release_id']
    b64=lambda value:base64.b64encode(value.encode('utf-8')).decode('ascii')
    values=dict(format='1',product=application['product'],version=version,release_id=release_id,
        source_snapshot_sha256=source_revision,notes=base64.b64encode(notes).decode('ascii'))
    def slot(prefix,artifact,**extra):
        values.update({prefix+'url':b64(artifact['url']),prefix+'size':str(artifact['size']),
            prefix+'sha256':artifact['sha256'],prefix+'file_name':b64(artifact['file_name'])})
        values.update({prefix+name:b64(value) for name,value in extra.items()})
    def upload(path,kind):
        verified=next((item['archive_identity'] for item in [*packages,*([retail] if retail else [])]
            if Path(item['path'])==Path(path)),None)
        artifact=publisher.upload(path,profile,version=version,kind=kind,expected_identity=verified)
        return dict(artifact,file_name=artifact['url'].rsplit('/',1)[1])
    primary=history['primary']
    artifact=upload(primary['path'],'full' if Path(primary['path'])==Path(packages[0]['path']) else 'cumulative')
    slot('asset.'+profile+'.',artifact,base_version='*',minimum_version=primary['minimum_version'])
    fallback=None if retail else history['fallback']
    if fallback is None:
        fallback=upload(packages[0]['path'],'full')
        fallback.update(target_version=version,password_revision='native-zip-1')
    slot('full.'+profile+'.',fallback,base_version='',target_version=fallback['target_version'],
         password_revision=fallback['password_revision'])
    if retail:
        slot('retail.'+profile+'.',upload(retail['path'],'full'),target_version=retail['target_version'],
             password_revision=retail['password_revision'])
    slot('baseline.'+profile+'.',upload(history['baseline'],'baseline'))
    explicit={package['prefix'] for package in packages[1:]}
    for package in packages[1:]:
        slot(package['prefix'],upload(package['path'],'exact'),base_version=package['base_version'])
        values[package['prefix']+'base_release_id']=package['base_release_id']
    revision=history['revision']
    if revision is not None:
        prefix='asset.'+profile+'.from.'+revision['base_version']+'.'
        if prefix not in explicit:
            fields,identity=package_identity(revision['path'],key,application['product'],profile)
            if identity!=release_id or fields['kind']!='patch' or fields['base_id']!='*':
                raise ValueError('Generated predecessor patch differs from signed target')
            if fields.get('base_release_id')!=revision.get('base_release_id'):
                raise ValueError('Generated predecessor base release identity changed')
            slot(prefix,upload(revision['path'],'exact'),base_version=revision['base_version'])
            if fields.get('base_release_id'):values[prefix+'base_release_id']=fields['base_release_id']
    return commit_release(session,publisher,application,profile,channel,prior,values,key,
        source_revision,source_check,secrets,after_verified=after_verified)


def commit_release(session,publisher,application,profile,channel,prior,values,key,
                   source_revision,source_check,secrets,after_verified=None):
    version=values['version'];release_id=values['release_id']
    payload=''.join(name+'='+value+'\n' for name,value in values.items()).encode('utf-8')
    envelope=dict(schema=1,payload=base64.b64encode(payload).decode('ascii'),
        signature=base64.b64encode(sign_manifest(key,payload)).decode('ascii'))
    if len(json.dumps(envelope).encode())>256*1024:raise ValueError('Release envelope exceeds bound')
    request=dict(envelope=envelope,channel=channel,expectedEtag=prior['etag'])
    if channel=='candidate':
        batch=candidate_batch(secrets,version,source_revision,session=session,origin=publisher.origin,
            token=publisher.token,key=key,product=application['product'],previous=prior['state'])
        code=batch['code'].encode('ascii');request['codeHash']=hashlib.sha256(code).hexdigest()
    if source_check()!=source_revision:
        raise RuntimeError('Source changed during publication; channel pointer not committed')
    _,result=session.gateway(publisher.origin+'/admin/releases/'+profile,publisher.token,request)
    headers={'X-Update-Code':code.decode('ascii')} if channel=='candidate' else {}
    with session.request(application['manifest_url']+'?profile='+profile+'&channel='+channel,headers=headers) as response:
        readback=response.read(256*1024+1)
        if len(readback)>256*1024 or json.loads(readback)!=envelope:
            raise RuntimeError('Published pointer readback mismatch')
    if channel=='public':verify_public_download(session,application,profile,expected=readback)
    publication=dict(product=application['product'],profile=profile,channel=channel,version=version,
        release_id=release_id,verified=True,snapshot=result['snapshot'])
    if after_verified:publication=after_verified(publication)
    if channel=='candidate':secrets.put('candidate-code',json.dumps(batch).encode('utf-8'))
    pending=cleanup_after_verified_publication(session,publisher.origin,publisher.token,profile,result['etag'])
    return dict(publication,cleanup_pending=pending)


def supplement_full(session,publisher,application,profile,prior,packages,retail,key,
                    source_revision,source_check,secrets,after_verified=None):
    if prior['state'] is None:raise ValueError('Full supplement requires an existing public release')
    fields=verified_release(publisher,prior['state'],application,profile)
    if (fields['version']!=application['version'] or packages[0]['version']!=fields['version']
        or retail['target_version']!=fields['version']):
        raise ValueError('Full supplement version differs from the published version')
    if packages[0]['release_id']!=fields['release_id']:
        raise ValueError('Full supplement content differs from the published target')
    prefix='retail.'+profile+'.'
    if prefix+'url' in fields:raise ValueError('Published release already contains a retail full package')
    existing=update_publication_history.resource(fields,'full.'+profile+'.')
    if existing['url'].endswith('.7z') and existing['target_version']==fields['version']:
        raise ValueError('Published release already contains a retail full package')
    if len(packages)!=1 or Path(retail['path']).suffix.lower()!='.7z':
        raise ValueError('Full supplement cannot change update assets')
    for name,value in fields.items():
        if name.endswith('.url'):
            resource=update_publication_history.resource(fields,name[:-3])
            publisher.check_stored(resource['url'],resource['size'],resource['sha256'])
    artifact=publisher.upload(retail['path'],profile,version=fields['version'],kind='full',
        expected_identity=retail['archive_identity'])
    b64=lambda value:base64.b64encode(value.encode('utf-8')).decode('ascii')
    values=dict(fields,source_snapshot_sha256=source_revision)
    values.update({prefix+'url':b64(artifact['url']),prefix+'file_name':b64(artifact['url'].rsplit('/',1)[1]),
        prefix+'size':str(artifact['size']),prefix+'sha256':artifact['sha256'],
        prefix+'target_version':b64(retail['target_version']),prefix+'password_revision':b64(retail['password_revision'])})
    return commit_release(session,publisher,application,profile,'public',prior,values,key,
        source_revision,source_check,secrets,after_verified=after_verified)


def report_publication(result):
    print(json.dumps(result,indent=2))
    if any(result.get(key,{}).get('status')=='pending' for key in ('local_git_backup','github_git_backup')):
        raise SystemExit(2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path)
    parser.add_argument('--build',action='store_true',help='Prepare ChangeLog date, build, verify native entry and publish through the same admission gates')
    parser.add_argument('--prepare-only',action='store_true',help='With --build --apply, finish local packaging and entry verification without inspecting the proxy; save an upload-ready resume command')
    parser.add_argument('--output',type=Path,help='Empty delivery directory for --build')
    parser.add_argument('--full-package',type=Path,help='Verified encrypted retail 7z; native ZIP remains the old-client fallback')
    parser.add_argument('--supplement-full',action='store_true',help='Add the missing retail full package without changing existing published program content')
    parser.add_argument('--profile', required=True, choices=('win-x64', 'linux-x64'))
    parser.add_argument('--channel', choices=('public', 'candidate'))
    parser.add_argument('--notes', type=Path)
    parser.add_argument('--promote-candidate', action='store_true')
    parser.add_argument('--sync-candidate-code',action='store_true',help='Recover the shared shared candidate family without rebuilding packages')
    parser.add_argument('--rotate-candidate-code',action='store_true',help='Explicitly replace the code across every platform of the same candidate family')
    parser.add_argument('--cleanup',action='store_true',help='Resume verified remote and local product cleanup without republishing')
    parser.add_argument('--keep-local-release-history',action='store_true',help='Keep older local distribution archives after publication')
    parser.add_argument('--reset-cumulative-baseline',action='store_true')
    parser.add_argument('--exact', nargs=2, action='append', type=Path, default=[],
                        metavar=('SIGNED_BASELINE', 'SIGNED_PATCH'))
    parser.add_argument('--apply', action='store_true')
    parser.add_argument('--application-config', type=Path, default=ROOT / 'dev/config/application.json')
    args = parser.parse_args()
    if args.prepare_only and not(args.build and args.apply):parser.error('--prepare-only requires --build --apply')
    from validate_frame import source_digest
    application = load_application(args.application_config.resolve())
    if args.output and not args.build:parser.error('--output requires --build')
    if args.build:
        if args.package or args.full_package or args.exact or args.supplement_full or args.promote_candidate or args.cleanup or args.sync_candidate_code or args.rotate_candidate_code or not args.channel:
            parser.error('--build requires a channel and cannot replace supplied packages or metadata operations')
        release_notes_for_publish(ROOT,application['version'],args.notes)
        if not args.apply:
            print(json.dumps(dict(product=application['product'],version=application['version'],profile=args.profile,build=True,network=False,date_changed=False)));return
        build_publication(args,application)
        if args.prepare_only:return
    publishing=not(args.cleanup or args.sync_candidate_code or args.rotate_candidate_code)
    notes_text=None
    if publishing:
        if not(args.promote_candidate or args.supplement_full) and (not args.package or not args.channel):
            parser.error('Publication requires --package or --build, and --channel')
        notes_text=release_notes_for_publish(ROOT,application['version'],args.notes,
            publication_date=publication_day() if args.apply and not(args.promote_candidate or args.supplement_full) else None)
    def source_snapshot():
        if load_application(args.application_config.resolve())!=application:
            raise RuntimeError('Product configuration changed during publication')
        return source_digest(publication=True)
    source_revision = source_snapshot()
    from cryptography.hazmat.primitives import serialization
    secrets = PublisherSecrets(application['product'])
    backup_prepared = None
    if args.apply and publishing:
        import release_git_backup
        backup_prepared = release_git_backup.prepare(ROOT, source_revision)
    def backup_verified(result):
        return release_git_backup.after_verified(backup_prepared, result)
    if args.sync_candidate_code or args.rotate_candidate_code:
        if args.sync_candidate_code and args.rotate_candidate_code:parser.error('Select synchronization or rotation, not both')
        if args.package or args.full_package or args.notes or args.exact or args.channel or args.reset_cumulative_baseline or args.promote_candidate or args.cleanup or args.supplement_full:
            parser.error('Code synchronization cannot rebuild, promote or clean a release')
        if not args.apply:
            print(json.dumps(dict(product=application['product'],profile=args.profile,synchronization=args.sync_candidate_code,
                rotation=args.rotate_candidate_code,network=False)));return
        session=GatewaySession();origin=application['manifest_url'].rsplit('/manifest',1)[0]
        token=secrets.get('gateway-token').decode('utf-8')
        operation=sync_candidate_code if args.sync_candidate_code else rotate_candidate_code
        print(json.dumps(operation(session,origin,token,application,args.profile,secrets),indent=2));return
    if args.cleanup:
        if args.package or args.full_package or args.notes or args.exact or args.channel or args.reset_cumulative_baseline or args.promote_candidate or args.supplement_full:
            parser.error('Cleanup cannot replace publication inputs')
        if not args.apply:
            print(json.dumps(dict(product=application['product'],profile=args.profile,cleanup=True,network=False)));return
        session=GatewaySession();origin=application['manifest_url'].rsplit('/manifest',1)[0]
        token=secrets.get('gateway-token').decode('utf-8')
        _,prior=session.gateway(origin+'/admin/state/'+args.profile+'/public',token,None,method='GET')
        _,result=session.gateway(origin+'/admin/cleanup/'+args.profile,token,dict(expectedEtag=prior['etag']))
        report_publication(finish_local_cleanup(result,session,origin,token,application,args.profile,
            keep=args.keep_local_release_history));return
    if args.promote_candidate:
        if args.package or args.full_package or args.notes or args.exact or args.channel or args.reset_cumulative_baseline or args.supplement_full:
            parser.error('Candidate promotion cannot rebuild or replace publication inputs')
        if not args.apply:
            print(json.dumps(dict(product=application['product'],profile=args.profile,promotion=True,network=False)))
            return
        session=GatewaySession()
        origin=application['manifest_url'].rsplit('/manifest',1)[0]
        token=secrets.get('gateway-token').decode('utf-8')
        result=promote_candidate(session,origin,token,application,args.profile,secrets,source_revision,source_snapshot,after_verified=backup_verified)
        report_publication(finish_local_cleanup(result,session,origin,token,application,args.profile,
            keep=args.keep_local_release_history))
        return
    if args.supplement_full and (args.channel!='public' or not args.full_package or not args.package
            or args.notes or args.exact or args.reset_cumulative_baseline):
        parser.error('Full supplement requires --channel public, --package and --full-package; notes, exact assets and baseline reset must remain unchanged')
    if not args.package or not args.channel:
        parser.error('Publication requires --package and --channel; notes come from ChangeLog.md')
    require_bundled_changelog(args.package,ROOT,application['version'])
    key = serialization.load_pem_private_key(secrets.get('signing-key'), password=None)
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    if public != base64.b64decode(application['public_key_der_base64'], validate=True):
        raise RuntimeError('Product signer does not match configured trust anchor')
    packages = publication_packages(args.package, args.exact, key, application['product'], args.profile)
    version,release_id=packages[0]['version'],packages[0]['release_id']
    if version != application['version']:
        raise RuntimeError('Package version differs from product configuration')
    retail=None
    if args.full_package:
        from full_package_password import password_record
        retail=retail_package(args.full_package,key,application['product'],args.profile,version,release_id,
            password_record(ROOT,application['product'],store=secrets))
    notes = notes_text.encode('utf-8')
    if len(notes) > 64 * 1024:
        raise RuntimeError('Release notes exceed bound')
    notes.decode('utf-8')
    if not args.apply:
        print(json.dumps(dict(product=application['product'], profile=args.profile,
            version=version, release_id=release_id, channel=args.channel, network=False)))
        return
    from verify_retail_release import require_entry_acceptance
    require_entry_acceptance(ROOT,application,args.profile,release_id,source_revision,
                             retail['archive_identity'] if retail else None)
    session = GatewaySession()
    origin = application['manifest_url'].rsplit('/manifest', 1)[0]
    token = secrets.get('gateway-token').decode('utf-8')
    _, prior = session.gateway(origin + '/admin/state/' + args.profile + '/' + args.channel,
        token, None, method='GET')
    if args.channel=='public':
        _,candidate=session.gateway(origin+'/admin/state/'+args.profile+'/candidate',token,None,method='GET')
        if candidate['state']:
            raise RuntimeError('Existing candidate must be promoted, not bypassed')
    if prior['state']:
        order=compare_publication_versions(version,prior['state']['version'])
        if order<0:
            raise RuntimeError('Publication cannot downgrade a channel')
    publisher = ArtifactPublisher(session, origin, token, application['product'])
    for channel in ('public','candidate'):
        _,published=session.gateway(origin+'/admin/state/'+args.profile+'/'+channel,token,None,method='GET')
        publisher.adopt_published(published['state'],application,args.profile)
    if args.supplement_full:
        result=supplement_full(session,publisher,application,args.profile,prior,packages,retail,key,
            source_revision,source_snapshot,secrets,after_verified=backup_verified)
        report_publication(finish_local_cleanup(result,session,origin,token,application,args.profile,
            [args.package,args.full_package,*(path for pair in args.exact for path in pair)],args.keep_local_release_history));return
    previous_pointer=prior['state']
    if previous_pointer is None and args.channel=='candidate':
        _,public_state=session.gateway(origin+'/admin/state/'+args.profile+'/public',token,None,method='GET')
        previous_pointer=public_state['state']
    previous=update_publication_history.read_previous(publisher,previous_pointer,application,args.profile,key.public_key())
    with update_publication_history.prepare(args.package,previous,key,application['product'],args.profile,
            application['version'],ROOT/'build/release/publication',reset=args.reset_cumulative_baseline) as history:
        result=publish_artifacts(session,publisher,application,args.profile,args.channel,prior,packages,notes,key,
            source_revision,source_snapshot,secrets,history,retail,after_verified=backup_verified)
    report_publication(finish_local_cleanup(result,session,origin,token,application,args.profile,
        [args.package,args.full_package,*(path for pair in args.exact for path in pair)],args.keep_local_release_history))


if __name__ == '__main__':
    main()
