"""Signed cumulative metadata follows the same immutable publication snapshot."""
import base64
from contextlib import contextmanager
from pathlib import Path
import re
import tempfile
import zipfile
import update_baseline as baseline
from build_update_package import build
from update_package_format import compare_publication_versions
from update_upload import verified_release

MEMBERS={'runtime/update.manifest':16*1024*1024,'runtime/update.signature':16384}
BASELINE_MEMBER='metadata/cumulative-baseline.json'


def resource(fields,prefix):
    size=fields.get(prefix+'size','')
    if not re.fullmatch('[1-9][0-9]{0,15}',size) or int(size)>1<<50:
        raise ValueError('Invalid stored resource size')
    digest=fields.get(prefix+'sha256','')
    if not re.fullmatch('[a-f0-9]{64}',digest):raise ValueError('Invalid stored resource digest')
    decode=lambda name:base64.b64decode(fields.get(prefix+name,''),validate=True).decode('utf-8')
    return dict(url=decode('url'),size=int(size),sha256=digest,file_name=decode('file_name'),
                target_version=decode('target_version'),password_revision=decode('password_revision'))


def read_previous(publisher,pointer,application,profile,public_key):
    if pointer is None:return None
    fields=verified_release(publisher,pointer,application,profile)
    product=application['product'];prefix='baseline.'+profile+'.'
    fallback_prefix='full.'+profile+'.' if 'full.'+profile+'.url' in fields else 'asset.'+profile+'.'
    fallback=resource(fields,fallback_prefix)
    publisher.check_stored(fallback['url'],fallback['size'],fallback['sha256'])
    if prefix+'url' in fields:
        artifact=resource(fields,prefix)
        if artifact['url'].endswith('.json'):
            raw=publisher.read_metadata(artifact['url'],artifact['size'],artifact['sha256'],baseline.LIMIT*2)
        else:
            members=publisher.read_zip_members(artifact['url'],artifact['size'],artifact['sha256'],{BASELINE_MEMBER:baseline.LIMIT*2})
            raw=members[BASELINE_MEMBER]
        state=baseline.decode(raw,public_key,product,profile)
    else:
        members=publisher.read_zip_members(fallback['url'],fallback['size'],fallback['sha256'],MEMBERS)
        seed=baseline.snapshot(members['runtime/update.manifest'],members['runtime/update.signature'],public_key,product,profile)
        state=baseline.advance(None,seed,public_key,product,profile)
    latest,identity=baseline.snapshot_identity(state['latest'],public_key,product,profile)
    if latest!=fields['version'] or identity!=fields['release_id']:
        raise ValueError('Stored cumulative baseline differs from published target')
    return dict(state=state,fallback=fallback,fields=fields)


def _full_snapshot(package,public_key,product,profile):
    with zipfile.ZipFile(package) as archive:
        for name,limit in MEMBERS.items():
            if archive.getinfo(name).file_size>limit:raise ValueError('Full target metadata exceeds bound')
        return baseline.snapshot(archive.read('runtime/update.manifest'),archive.read('runtime/update.signature'),public_key,product,profile)


@contextmanager
def prepare(full,previous,key,product,profile,version,staging,*,reset=False):
    public=key.public_key();target=_full_snapshot(full,public,product,profile)
    if baseline.snapshot_identity(target,public,product,profile)[0]!=version:
        raise ValueError('Full target version differs from publication')
    state=baseline.advance(previous['state'] if previous else None,target,public,product,profile,reset=reset)
    encoded=baseline.encode(state,key,product,profile)
    staging=Path(staging);staging.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='publication-',dir=staging) as temporary:
        directory=Path(temporary)
        primary=dict(path=Path(full),minimum_version='',base_version='*')
        revision=None
        if previous is not None:
            prior=baseline.encode(previous['state'],key,product,profile)
            if state['origin']!=target:
                primary['path']=directory/'cumulative.zip'
                result=build(full,primary['path'],product,profile,version,key,cumulative_baseline=prior,reset_baseline=reset)
                primary['minimum_version']=result['minimum_version']
            if state['revision'] is not None:
                path=directory/'revision.zip'
                result=build(full,path,product,profile,version,key,cumulative_baseline=prior,
                    reset_baseline=reset,revision_baseline=True)
                revision=dict(path=path,base_version=result['minimum_version'],base_release_id=result['base_release_id'])
        artifact=directory/'baseline.json'
        with artifact.open('xb') as stream:stream.write(encoded)
        fallback=previous['fallback'] if previous is not None and state['origin']!=target else None
        # A same-version replacement cannot advertise an older identity's full
        # package as the current release, even if the numeric spelling differs.
        if fallback is not None and (not fallback['target_version'] or
                compare_publication_versions(fallback['target_version'],version)==0):fallback=None
        yield dict(primary=primary,revision=revision,baseline=artifact,state=state,fallback=fallback)
