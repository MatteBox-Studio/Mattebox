"""One upstream-style encrypted candidate family shared by all product publishers."""
import base64
import hashlib
import json
import re
import secrets
import uuid
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding,rsa
from update_package_format import compare_publication_versions


class CandidateCodeCodec:
    def __init__(self,key,product):
        if not isinstance(key,rsa.RSAPrivateKey):raise TypeError('Candidate access requires the RSA update signing key')
        if not re.fullmatch('[A-Za-z][A-Za-z0-9_-]{0,63}',product):raise ValueError('Invalid product identity')
        self.key=key;self.product=product
        self.padding=padding.OAEP(mgf=padding.MGF1(hashes.SHA256()),algorithm=hashes.SHA256(),
            label=(product+':candidate-code-v1').encode('ascii'))

    def seal(self,code,version):
        if not re.fullmatch('[0-9]{6}',code):raise ValueError('Candidate code requires six ASCII digits')
        compare_publication_versions(version,version)
        return dict(schema=1,product=self.product,version=version,code_sha256=hashlib.sha256(code.encode()).hexdigest(),
            sealed_code=base64.b64encode(self.key.public_key().encrypt(code.encode('ascii'),self.padding)).decode('ascii'),
            revision=uuid.uuid4().hex)

    def open(self,value):
        try:
            if (not isinstance(value,dict) or value.get('schema')!=1 or value.get('product')!=self.product or
                not re.fullmatch('[a-f0-9]{64}',value.get('code_sha256','')) or
                not re.fullmatch('[a-f0-9]{32}',value.get('revision','')) or len(value.get('sealed_code',''))>2048):
                raise ValueError('Invalid shared candidate access record')
            compare_publication_versions(value['version'],value['version'])
            code=self.key.decrypt(base64.b64decode(value['sealed_code'],validate=True),self.padding).decode('ascii')
            if not re.fullmatch('[0-9]{6}',code) or hashlib.sha256(code.encode()).hexdigest()!=value['code_sha256']:
                raise ValueError('Shared candidate digest mismatch')
        except (ValueError,KeyError,TypeError,UnicodeError):
            raise RuntimeError('Shared candidate access cannot be verified or decrypted') from None
        return code


def read_access(session,origin,token):
    _,value=session.gateway(origin+'/admin/candidate-access',token,None,method='GET')
    if ('access' not in value or 'etag' not in value or
        (value['access'] is None)!=(value['etag'] is None) or
        (value['etag'] is not None and (not isinstance(value['etag'],str) or not 0<len(value['etag'])<=256))):
        raise RuntimeError('Invalid shared candidate access readback')
    return value


def local_code(store,version,expected_hash=None):
    for purpose in ('candidate-code','candidate-pending'):
        raw=store.get(purpose)
        if not raw:continue
        value=json.loads(raw);code=value.get('code','')
        if not re.fullmatch('[0-9]{6}',code):raise RuntimeError('Invalid local candidate authorization')
        if value.get('version')==version and (not expected_hash or hashlib.sha256(code.encode()).hexdigest()==expected_hash):
            return code
    return None


def candidate_batch(store,version,source_revision=None,*,session,origin,token,key,product,previous=None):
    if source_revision is not None and not re.fullmatch('[a-f0-9]{64}',source_revision):raise ValueError('Invalid source revision')
    compare_publication_versions(version,version);codec=CandidateCodeCodec(key,product)
    current=read_access(session,origin,token)
    previous_code=None
    if current['access']:
        previous_code=codec.open(current['access']);remote_version=current['access']['version']
        if remote_version==version:
            batch=dict(version=version,code=previous_code)
            store.put('candidate-pending',json.dumps(batch).encode());return batch
        if compare_publication_versions(remote_version,version)>0:
            raise RuntimeError('Shared candidate version is newer than the requested version')
    # Version identity changes, authorization does not. Only explicit rotation
    # may replace a verified shared code; publishers never rotate implicitly.
    active_hash=(previous or {}).get('codeHash') if (previous or {}).get('version')==version else None
    code=previous_code or local_code(store,version,active_hash)
    for _ in range(16):
        if code:break
        value=f'{secrets.randbelow(1000000):06d}'
        if value!=previous_code:code=value
    if not code:raise RuntimeError('Could not allocate a distinct candidate code')
    document=codec.seal(code,version)
    try:
        _,saved=session.gateway(origin+'/admin/candidate-access',token,dict(access=document,expectedEtag=current['etag']))
    except RuntimeError:
        winner=read_access(session,origin,token)
        if winner['etag']==current['etag'] or winner['access'] is None:raise
        code=codec.open(winner['access'])
        if winner['access']['version']!=version:raise RuntimeError('Another publisher established a different candidate version') from None
    else:
        actual=read_access(session,origin,token)
        if actual!=saved or actual['access']!=document:raise RuntimeError('Shared candidate access commit readback mismatch')
    batch=dict(version=version,code=code)
    # Only verified channel publication promotes pending authorization to active.
    store.put('candidate-pending',json.dumps(batch).encode());return batch


def configured_codec(application,store):
    if not application.get('public_key_der_base64'):raise RuntimeError('Configured product trust anchor is required')
    from deploy_update_channel import signing_key
    key,_=signing_key(application,store)
    return CandidateCodeCodec(key,application['product'])


def recover_shared_code(session,origin,token,application,store,state):
    current=read_access(session,origin,token)
    if not current['access'] or current['access']['version']!=state['version']:
        raise RuntimeError('Shared authorization for this candidate is unavailable; synchronize it before promotion')
    code=configured_codec(application,store).open(current['access'])
    if hashlib.sha256(code.encode()).hexdigest()!=state['codeHash']:
        raise RuntimeError('Candidate authorization differs from the shared family; synchronize before promotion')
    store.put('candidate-pending',json.dumps(dict(version=state['version'],code=code)).encode())
    return code


def sync_candidate_code(session,origin,token,application,profile,store):
    from update_package_format import verify_discovery
    _,before=session.gateway(origin+'/admin/state/'+profile+'/candidate',token,None,method='GET')
    state=before['state']
    if not state:raise RuntimeError('There is no candidate to synchronize')
    codec=configured_codec(application,store)
    batch=candidate_batch(store,state['version'],session=session,origin=origin,token=token,key=codec.key,
        product=application['product'],previous=state)
    shared=read_access(session,origin,token)
    if codec.open(shared['access'])!=batch['code']:raise RuntimeError('Shared code changed before synchronization')
    _,saved=session.gateway(origin+'/admin/candidate-code/sync/'+profile,token,
        dict(expectedEtag=before['etag'],accessEtag=shared['etag'],releaseId=state['releaseId']))
    _,after=session.gateway(origin+'/admin/state/'+profile+'/candidate',token,None,method='GET')
    expected={**state,'codeHash':hashlib.sha256(batch['code'].encode()).hexdigest()}
    if after['state']!=expected or after['etag']!=saved['etag'] or saved['snapshot']!=state['snapshot']:
        raise RuntimeError('Candidate synchronization readback mismatch')
    with session.request(application['manifest_url']+'?profile='+profile+'&channel=candidate',
        headers={'X-Update-Code':batch['code']}) as response:raw=response.read(256*1024+1)
    fields=verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),
        application['product'],version=state['version'])
    if fields['release_id']!=state['releaseId']:raise RuntimeError('Candidate changed after code synchronization')
    store.put('candidate-code',json.dumps(batch).encode())
    return dict(product=application['product'],profile=profile,version=state['version'],release_id=state['releaseId'],synced=True,verified=True)


def rotate_candidate_code(session,origin,token,application,profile,store,*,code=None):
    import update_storage
    from update_package_format import verify_discovery
    if profile not in update_storage.RULES['profiles']:raise ValueError('Unsupported update platform')
    before={platform:session.gateway(origin+'/admin/state/'+platform+'/candidate',token,None,method='GET')[1]
        for platform in update_storage.RULES['profiles']}
    selected=before[profile]['state']
    if not selected:raise RuntimeError('There is no candidate to rotate')
    codec=configured_codec(application,store);shared=read_access(session,origin,token)
    if not shared['access'] or shared['access']['version']!=selected['version']:
        raise RuntimeError('Shared candidate version disagrees with the selected candidate')
    old=codec.open(shared['access'])
    if code is None:
        for _ in range(16):
            code=f'{secrets.randbelow(1000000):06d}'
            if code!=old:break
    if not isinstance(code,str) or not re.fullmatch('[0-9]{6}',code) or code==old:
        raise ValueError('New candidate code must be six different ASCII digits')
    batch=dict(version=selected['version'],code=code)
    store.put('candidate-pending',json.dumps(batch).encode())
    access=codec.seal(code,selected['version'])
    try:
        session.gateway(origin+'/admin/candidate-code/rotate',token,dict(access=access,expectedAccessEtag=shared['etag'],
            expectedStates={platform:value['etag'] for platform,value in before.items()}))
    except RuntimeError:
        # A lost response may follow a committed rotation. The shared gateway
        # coordinator first recovers any incomplete journal, never blindly retries.
        session.gateway(origin+'/admin/candidate-code/recover',token,{})
        actual=read_access(session,origin,token)
        if not actual['access'] or actual['access']['version']!=batch['version'] or codec.open(actual['access'])!=code:raise
    actual=read_access(session,origin,token)
    if not actual['access'] or actual['access']['version']!=batch['version'] or codec.open(actual['access'])!=code:
        raise RuntimeError('Candidate rotation authorization readback mismatch')
    changed=[]
    for platform,value in before.items():
        _,after=session.gateway(origin+'/admin/state/'+platform+'/candidate',token,None,method='GET')
        state=value['state']
        if state and state['version']==batch['version']:
            expected={**state,'codeHash':hashlib.sha256(code.encode()).hexdigest()}
            if after['state']!=expected:raise RuntimeError('Candidate rotation changed its signed release identity')
            with session.request(application['manifest_url']+'?profile='+platform+'&channel=candidate',
                headers={'X-Update-Code':code}) as response:raw=response.read(256*1024+1)
            fields=verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),
                application['product'],version=state['version'])
            if fields['release_id']!=state['releaseId']:raise RuntimeError('Candidate changed during rotation verification')
            changed.append(platform)
        elif after['state']!=state:raise RuntimeError('Another candidate family changed during rotation')
    store.put('candidate-code',json.dumps(batch).encode())
    return dict(product=application['product'],version=batch['version'],profiles=changed,rotated=True,verified=True)
