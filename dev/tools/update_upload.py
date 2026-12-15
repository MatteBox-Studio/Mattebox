"""Resumable publisher upload; verify immutable remote bytes before publication."""
import hashlib
from http.client import RemoteDisconnected, IncompleteRead
from contextlib import contextmanager
import io
import json
import os
import stat
from collections import OrderedDict, deque
from concurrent.futures import ThreadPoolExecutor
from update_cloudflare import transient_transport_interruption
from pathlib import Path
from urllib.parse import urlsplit
import zipfile
import update_storage as storage
import base64
import re


def verified_release(publisher,pointer,application,profile):
    """Reconstruct a committed release from its immutable signed snapshot."""
    from update_package_format import verify_discovery
    match=re.fullmatch('snapshots/'+re.escape(profile)+'/([a-f0-9]{64})[.]json',pointer.get('snapshot',''))
    if match:raw=publisher.snapshot(profile,match[1])
    else:
        identity=storage.parse_key(pointer.get('snapshot',''),application['product'])
        digest=pointer.get('snapshotSha256','')
        if (identity['profile']!=profile or identity['kind']!='manifest' or identity['version']!=pointer['version']
            or not storage.matches_digest(pointer['snapshot'],application['product'],digest)):
            raise ValueError('Invalid previous publication snapshot')
        raw=publisher.snapshot(profile,digest,pointer['snapshot'])
    fields=verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),
        application['product'],version=pointer['version'])
    if fields['release_id']!=pointer['releaseId']:raise ValueError('Previous discovery differs from its channel pointer')
    return fields


@contextmanager
def local_artifact(source):
    """Pin one regular file handle for preflight or upload, never reopen its path."""
    source=Path(source)
    fingerprint=lambda value:(value.st_dev,value.st_ino,value.st_size,value.st_mtime_ns,value.st_ctime_ns)
    with source.open('rb') as stream:
        before=os.fstat(stream.fileno())
        if not stat.S_ISREG(before.st_mode) or not before.st_size:
            raise ValueError('Empty or non-regular update artifact')
        digest=hashlib.sha256()
        while block:=stream.read(256*1024):digest.update(block)
        def unchanged():
            if (fingerprint(os.fstat(stream.fileno()))!=fingerprint(before)
                or fingerprint(source.stat())!=fingerprint(before)):
                raise RuntimeError('Local artifact changed after preflight')
        unchanged();stream.seek(0)
        yield stream,dict(size=before.st_size,sha256=digest.hexdigest())
        unchanged()


def _read_range(session,url,size,etag,authorization,start,end):
    try:
        return _read_range_exact(session,url,size,etag,authorization,start,end)
    except _ShortArtifactRange:
        # Recover only a correctly identified response with an incomplete body.
        # Never reassemble bytes across representation changes.
        step=32*1024
        if end-start+1<=step:raise
        return b''.join(_read_range_exact(session,url,size,etag,authorization,offset,min(end,offset+step-1))
                        for offset in range(start,end+1,step))


class _ShortArtifactRange(RuntimeError):
    pass


def _read_range_exact(session,url,size,etag,authorization,start,end):
    expected=end-start+1
    if not 0<=start<=end<size or expected>256*1024:
        raise ValueError('Remote artifact range exceeds bound')
    headers={**authorization,'If-Match':etag,'Accept-Encoding':'identity','Range':f'bytes={start}-{end}'}
    for attempt in range(3):
        try:
            with session.request(url,headers=headers) as response:
                if (response.status!=206 or response.headers.get('ETag')!=etag
                    or response.headers.get('Content-Encoding','identity')!='identity'
                    or response.headers.get('Content-Range')!=f'bytes {start}-{end}/{size}'
                    or response.headers.get('Content-Length')!=str(expected)):
                    raise RuntimeError('Remote ZIP range changed representation')
                block=response.read(expected+1)
            if len(block)==expected:return block
        except Exception as error:
            if not transient_transport_interruption(error):raise
            if attempt==2:
                if isinstance(error,IncompleteRead):raise _ShortArtifactRange('Remote ZIP range length mismatch') from error
                raise
    raise _ShortArtifactRange(f'Remote ZIP range length mismatch for {start}-{end}: {len(block)}/{expected}')


def artifact_bytes(session,url,size,etag,authorization):
    """Read every byte of one pinned object, with at most 2 MiB in flight.

    Bounded ranges survive truncated long responses without restarting a whole
    object. Ordered consumption keeps the caller's full-file hash authoritative.
    """
    block_size=256*1024
    if size<=block_size:
        with session.request(url,headers={**authorization,'If-Match':etag,'Accept-Encoding':'identity'}) as response:
            if response.status!=200 or response.headers.get('ETag')!=etag or response.headers.get('Content-Encoding','identity')!='identity':
                raise RuntimeError('Remote verification representation changed')
            yield response.read(size+1)
        return
    count=(size+block_size-1)//block_size
    def fetch(index):
        start=index*block_size
        return _read_range(session,url,size,etag,authorization,start,min(size,start+block_size)-1)
    with ThreadPoolExecutor(max_workers=min(8,count)) as pool:
        pending=deque();next_index=0
        while next_index<min(8,count):
            pending.append(pool.submit(fetch,next_index));next_index+=1
        try:
            while pending:
                data=pending.popleft().result()
                yield data
                if next_index<count:
                    pending.append(pool.submit(fetch,next_index));next_index+=1
        finally:
            for future in pending:future.cancel()


class _ArtifactRanges(io.RawIOBase):
    """Seekable ZIP metadata reader with a pinned representation and bounded I/O."""
    BLOCK=64*1024
    BUDGET=64*1024*1024

    def __init__(self,session,url,size,etag,authorization):
        self.session,self.url,self.size,self.etag=session,url,size,etag
        self.authorization=authorization;self.position=0;self.received=0
        self.blocks=OrderedDict()

    def seekable(self):return True
    def readable(self):return True
    def tell(self):return self.position

    def seek(self,offset,whence=io.SEEK_SET):
        if whence not in (io.SEEK_SET,io.SEEK_CUR,io.SEEK_END):raise ValueError('Invalid seek mode')
        position=offset+(self.position if whence==io.SEEK_CUR else self.size if whence==io.SEEK_END else 0)
        if position<0 or position>self.size:raise ValueError('ZIP seek outside signed artifact')
        self.position=position;return position

    def read(self,size=-1):
        count=self.size-self.position if size<0 else min(size,self.size-self.position)
        if count>self.BUDGET:raise ValueError('ZIP metadata read exceeds bound')
        chunks=[]
        while count:
            index=self.position//self.BLOCK
            block=self.blocks.get(index)
            if block is None:
                start=index*self.BLOCK;end=min(self.size,start+self.BLOCK)-1
                expected=end-start+1
                if self.received+expected>self.BUDGET:raise ValueError('ZIP metadata read budget exhausted')
                block=_read_range(self.session,self.url,self.size,self.etag,self.authorization,start,end)
                self.received+=expected;self.blocks[index]=block
                if len(self.blocks)>4:self.blocks.popitem(last=False)
            else:self.blocks.move_to_end(index)
            offset=self.position%self.BLOCK;part=block[offset:offset+count]
            chunks.append(part);self.position+=len(part);count-=len(part)
        return b''.join(chunks)


class ArtifactPublisher:
    def __init__(self, session, origin, token, product=None):
        self.session = session
        self.origin = origin.rstrip('/')
        self.token = token
        self.product = product
        parsed = urlsplit(self.origin)
        if parsed.scheme != 'https' or not parsed.hostname or parsed.username or parsed.password or parsed.path or parsed.query or parsed.fragment:
            raise ValueError('An HTTPS gateway origin without credentials or a path is required')
        self._verified = {}
        self._published = {}
        self.metadata_bytes_read=0

    def adopt_published(self,pointer,application,profile):
        if pointer is None:return
        if application['product']!=self.product:raise ValueError('Published proof belongs to another product')
        fields=verified_release(self,pointer,application,profile)
        etags=pointer.get('objectEtags',{})
        if not isinstance(etags,dict):raise ValueError('Invalid published object ETags')
        pending=dict(self._published)
        for name,value in fields.items():
            if not name.endswith('.url') or not any(name.startswith(kind+'.'+profile+'.') for kind in ('asset','full','retail','baseline')):continue
            prefix=name[:-3];url=base64.b64decode(value,validate=True).decode('utf-8')
            size=fields.get(prefix+'size','');digest=fields.get(prefix+'sha256','')
            if not re.fullmatch('[1-9][0-9]{0,15}',size) or int(size)>1<<50 or not re.fullmatch('[a-f0-9]{64}',digest):
                raise ValueError('Invalid signed published resource')
            parsed=urlsplit(url);key=parsed.path.removeprefix('/files/')
            if (urlsplit(self.origin).netloc!=parsed.netloc or parsed.scheme!='https' or parsed.query or parsed.fragment
                or not parsed.path.startswith('/files/') or not storage.matches_digest(key,self.product,digest)
                or storage.parse_key(key,self.product)['profile']!=profile):raise ValueError('Foreign published artifact')
            etag=etags.get(key,'')
            if not isinstance(etag,str) or len(etag)>256:raise ValueError('Invalid published object ETag')
            proof=(int(size),digest,etag);previous=pending.get(url)
            if previous and (previous[:2]!=proof[:2] or (previous[2] and etag and previous[2]!=etag)):
                raise RuntimeError('Conflicting immutable published resource')
            pending[url]=(proof[0],proof[1],etag or (previous[2] if previous else ''))
        if len(pending)>512:raise ValueError('Published proof inventory exceeds bound')
        self._published=pending

    def snapshot(self,profile,digest,key=None):
        if profile not in ('win-x64','linux-x64') or len(digest)!=64 or any(ch not in '0123456789abcdef' for ch in digest):
            raise ValueError('Invalid immutable discovery snapshot')
        endpoint='/admin/snapshots/'+profile+'/'+digest+'.json'
        if key is not None:
            identity=storage.parse_key(key,self.product)
            if identity['profile']!=profile or identity['kind']!='manifest' or not storage.matches_digest(key,self.product,digest):
                raise ValueError('Invalid immutable discovery snapshot key')
            endpoint='/admin/objects/'+key
        with self.session.request(self.origin+endpoint,
                headers={'Authorization':'Bearer '+self.token,'Accept-Encoding':'identity'}) as response:
            if response.status!=200 or response.headers.get('Content-Encoding','identity')!='identity':
                raise RuntimeError('Release snapshot unavailable')
            raw=response.read(256*1024+1)
        if len(raw)>256*1024 or hashlib.sha256(raw).hexdigest()!=digest:
            raise ValueError('Release snapshot identity mismatch')
        return raw

    def check_stored(self,url,size,sha):
        return self._head(url,size,sha)[1]

    def upload(self, source, profile, *, version=None, kind=None, expected_identity=None):
        if profile not in ('win-x64', 'linux-x64'):
            raise ValueError('Unsupported update profile')
        with local_artifact(source) as (stream,identity):
            if expected_identity is not None and identity!=expected_identity:
                raise RuntimeError('Local artifact differs from signed preflight')
            return self._upload(Path(source),stream,identity,profile,version,kind)

    def _upload(self,source,stream,identity,profile,version,kind):
        size,sha=identity['size'],identity['sha256']
        if version is not None or kind is not None:
            extension='7z' if source.suffix.lower()=='.7z' else None
            key = storage.key(self.product,profile,version,kind,sha,extension)
            upload_id = hashlib.sha256(key.encode('utf-8')).hexdigest()
        else:
            key = 'releases/' + profile + '/' + sha + '.zip'
            upload_id = sha
        _, descriptor = self.session.gateway(self.origin + '/admin/uploads', self.token,
            dict(key=key, size=size, sha256=sha))
        if descriptor.get('key') != key or descriptor.get('size') != size or descriptor.get('sha256') != sha:
            raise RuntimeError('Remote upload descriptor changed identity')
        base = self.origin + '/admin/uploads/' + upload_id
        if not descriptor.get('complete'):
            if descriptor.get('key') != key or descriptor.get('size') != size or descriptor.get('sha256') != sha:
                raise RuntimeError('Remote upload descriptor changed identity')
            part_bytes = descriptor.get('partBytes')
            if not isinstance(part_bytes, int) or isinstance(part_bytes, bool) or not 5 * 1024 * 1024 <= part_bytes <= 16 * 1024 * 1024:
                raise RuntimeError('Invalid bounded multipart chunk size')
            count = (size + part_bytes - 1) // part_bytes
            if count > 10000:
                raise RuntimeError('Artifact exceeds multipart limit')
            for index in range(1, count + 1):
                endpoint = base + '/' + str(index)
                status, receipt = self.session.gateway(endpoint, self.token, None, method='GET', allow=(404,))
                block = stream.read(part_bytes)
                expected = min(part_bytes, size - (index - 1) * part_bytes)
                if len(block) != expected:
                    raise RuntimeError('Local artifact changed during upload')
                if status == 200:
                    if receipt.get('partNumber') != index or not receipt.get('etag'):
                        raise RuntimeError('Invalid persisted upload receipt')
                    continue
                self._upload_part(endpoint,index,block)
            if stream.read(1):
                raise RuntimeError('Local artifact grew during upload')
            self.session.gateway(base + '/complete', self.token, {})
        url = self.origin + '/files/' + key
        self.verify(url, size, sha)
        return dict(url=url, size=size, sha256=sha)

    def _upload_part(self,endpoint,index,block):
        for attempt in range(3):
            try:
                with self.session.request(endpoint,'PUT',block,
                        {'Authorization':'Bearer '+self.token,'Content-Type':'application/octet-stream'}) as response:
                    raw=response.read(65537)
                    if len(raw)>65536:raise RuntimeError('Upload receipt exceeds bound')
                    receipt=json.loads(raw)
            except Exception as error:
                if not transient_transport_interruption(error) or attempt==2:raise
                status,receipt=self.session.gateway(endpoint,self.token,None,method='GET',allow=(404,))
                if status==404:continue
            if receipt.get('partNumber')!=index or not receipt.get('etag'):
                raise RuntimeError('Invalid uploaded part receipt')
            return

    def _head(self,url,size,sha):
        if (not isinstance(sha,str) or len(sha)!=64 or any(ch not in '0123456789abcdef' for ch in sha)
                or not isinstance(size,int) or isinstance(size,bool) or not 0<size<=1<<50):
            raise ValueError('Invalid signed remote artifact identity')
        parsed, origin = urlsplit(url), urlsplit(self.origin)
        expected_paths = {'/files/releases/' + profile + '/' + sha + '.zip' for profile in ('win-x64', 'linux-x64')}
        valid_path = parsed.path in expected_paths
        if not valid_path and self.product and parsed.path.startswith('/files/'):
            valid_path = storage.matches_digest(parsed.path[7:],self.product,sha)
        if (parsed.scheme, parsed.netloc) != (origin.scheme, origin.netloc) or not valid_path or parsed.query or parsed.fragment:
            raise ValueError('Remote artifact must belong to this immutable product gateway')
        authorization={'Authorization':'Bearer '+self.token}
        with self.session.request(url, 'HEAD', headers=authorization) as response:
            etag = response.headers.get('ETag')
            if response.status != 200 or response.headers.get('Content-Length') != str(size) or not etag:
                raise RuntimeError('Remote artifact identity is incomplete')
            metadata_hash=response.headers.get('X-Artifact-Sha256')
            if metadata_hash and metadata_hash!=sha:raise RuntimeError('Remote artifact metadata hash mismatch')
        return authorization,etag

    def read_metadata(self,url,size,sha,limit):
        if not isinstance(limit,int) or not 0<size<=limit<=128*1024*1024:
            raise ValueError('Remote metadata exceeds bound')
        authorization,etag=self._head(url,size,sha)
        with self.session.request(url,headers={**authorization,'If-Match':etag,'Accept-Encoding':'identity'}) as response:
            if response.status!=200 or response.headers.get('ETag')!=etag or response.headers.get('Content-Encoding','identity')!='identity':
                raise RuntimeError('Remote metadata changed representation')
            raw=response.read(size+1)
        self.metadata_bytes_read+=len(raw)
        if len(raw)!=size or hashlib.sha256(raw).hexdigest()!=sha:
            raise ValueError('Remote metadata identity mismatch')
        return raw

    def read_zip_members(self,url,size,sha,members):
        if (not isinstance(members,dict) or not 0<len(members)<=16
            or any(not isinstance(limit,int) or isinstance(limit,bool) or limit<=0 for limit in members.values())
            or sum(members.values())>128*1024*1024):
            raise ValueError('Remote metadata extraction exceeds bound')
        authorization,etag=self._head(url,size,sha)
        with _ArtifactRanges(self.session,url,size,etag,authorization) as stream:
            try:
                with zipfile.ZipFile(stream) as archive:
                    names=archive.namelist()
                    if len(names)>200004 or len(names)!=len(set(names)):
                        raise ValueError('Invalid remote ZIP inventory')
                    result={}
                    for name,limit in members.items():
                        info=archive.getinfo(name)
                        if info.file_size>limit or info.compress_type not in (zipfile.ZIP_STORED,zipfile.ZIP_DEFLATED):
                            raise ValueError('Remote ZIP metadata exceeds contract')
                        with archive.open(info) as entry:
                            value=entry.read(limit+1)
                            if len(value)!=info.file_size or len(value)>limit:
                                raise ValueError('Remote ZIP metadata size mismatch')
                            result[name]=value
                    return result
            finally:self.metadata_bytes_read+=stream.received

    def verify(self, url, size, sha):
        authorization,etag=self._head(url,size,sha)
        proof = (size, sha, etag)
        published=self._published.get(url)
        if published:
            if published[:2]!=proof[:2] or (published[2] and published[2]!=etag):
                raise RuntimeError('Published resource object changed')
            self._verified[url]=proof
            return
        if self._verified.get(url) == proof:
            return
        self._verified.pop(url, None)
        digest = hashlib.sha256()
        received = 0
        for block in artifact_bytes(self.session,url,size,etag,authorization):
            received += len(block)
            if received > size:
                raise RuntimeError('Remote artifact exceeds signed size')
            digest.update(block)
        if received != size or digest.hexdigest() != sha:
            raise RuntimeError(f'Remote artifact digest mismatch; publication prohibited (expected bytes={size}, received={received}, sha256={digest.hexdigest()})')
        if len(self._verified) >= 256:
            self._verified.pop(next(iter(self._verified)))
        self._verified[url] = proof
