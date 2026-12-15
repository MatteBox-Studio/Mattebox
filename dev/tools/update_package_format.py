"""Development-only signed package format shared by publisher and fixture tools."""
import base64
import hashlib
import json
import re
from pathlib import Path, PurePosixPath


def valid_publication_version(value):
    return (isinstance(value, str) and len(value) <= 128
            and re.fullmatch(r'[0-9]+(?:\.[0-9]+){1,3}(?:-(?:alpha|beta)-[0-9]+(?:\.[0-9]+)*|-release)?', value) is not None)


def compare_publication_versions(left, right):
    from itertools import zip_longest
    def parts(value):
        if not valid_publication_version(value):
            raise ValueError('Invalid publication version')
        fields=value.split('-')
        return (tuple(map(int,fields[0].split('.'))),
                {'alpha':0,'beta':1,'release':2}.get(fields[1] if len(fields)>1 else 'release'),
                tuple(map(int,fields[2].split('.'))) if len(fields)>2 else ())
    a,b=parts(left),parts(right)
    for x,y in zip(a,b):
        if isinstance(x,int):
            order=(x>y)-(x<y)
        else:
            order=next(((p>q)-(p<q) for p,q in zip_longest(x,y,fillvalue=0) if p!=q),0)
        if order:
            return order
    return 0


def stream_sha256(stream):
    digest = hashlib.sha256()
    for chunk in iter(lambda: stream.read(256 * 1024), b''):
        digest.update(chunk)
    return digest.hexdigest()


def safe_path(value):
    if not isinstance(value, str) or not value or len(value.encode('utf-8')) > 4096:
        raise ValueError('Invalid package path length')
    if any(ord(ch) < 32 or ord(ch) == 127 or ch in '\\:*?"<>|' for ch in value):
        raise ValueError('Invalid package path character')
    path = PurePosixPath(value)
    if path.is_absolute() or str(path) != value or value.endswith('/'):
        raise ValueError('Noncanonical package path')
    for part in value.split('/'):
        if part in ('.', '..') or part.endswith(('.', ' ')):
            raise ValueError('Unsafe package path component')
        if re.fullmatch(r'con|prn|aux|nul|com[1-9]|lpt[1-9]', part.split('.')[0], re.IGNORECASE):
            raise ValueError('Reserved package path component')
    return value


def inventory(root, product, profile):
    root = Path(root)
    executable = product + ('.exe' if profile.startswith('win-') else '')
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,63}', product):
        raise ValueError('Invalid product ID')
    if profile not in ('win-x64', 'linux-x64'):
        raise ValueError('Unsupported package profile')
    expected = {executable, 'runtime'}
    if {path.name for path in root.iterdir()} != expected:
        raise ValueError('Fresh package root must contain only launcher and runtime')
    result = []
    for path in sorted(root.rglob('*')):
        if path.is_symlink():
            raise ValueError('Package links are prohibited')
        if path.is_dir():
            continue
        if not path.is_file():
            raise ValueError('Package special files are prohibited')
        relative = safe_path(path.relative_to(root).as_posix())
        if relative in ('runtime/update.manifest', 'runtime/update.signature'):
            continue
        with path.open('rb') as stream:
            digest = stream_sha256(stream)
        critical = relative in (executable, 'runtime/' + executable) or path.suffix.lower() in ('.dll', '.so') or '.so.' in path.name
        mode = 0o755 if profile.startswith('linux-') and (path.stat().st_mode & 0o111 or relative in (executable, 'runtime/' + executable)) else 0o644
        result.append(dict(path=relative, size=path.stat().st_size, sha256=digest, mode=mode, critical=critical, apply=True))
    names = {item['path'].casefold() for item in result}
    if len(names) != len(result) or not {executable.casefold(), ('runtime/' + executable).casefold()} <= names:
        raise ValueError('Missing executable or colliding package paths')
    if not result or len(result) > 100000:
        raise ValueError('Invalid package file count')
    return result


def encode_manifest(product, profile, version, files, kind='full', base_id='', removed=(), *, base_release_id='',history=True):
    if not valid_publication_version(version):
        raise ValueError('Invalid package version')
    if kind not in ('full', 'patch') or (kind == 'patch' and base_id != '*' and not re.fullmatch('[a-f0-9]{64}', base_id)):
        raise ValueError('Invalid package kind/base identity')
    fields = dict(format=1, product=product, profile=profile, version=version, kind=kind,
                  base_id=base_id, file_count=len(files), delete_count=len(removed))
    if base_release_id:
        if kind!='patch' or not re.fullmatch('[a-f0-9]{64}',base_release_id):
            raise ValueError('Invalid exact base release identity')
        fields['base_release_id']=base_release_id
    if history:
        fields.update(snapshot_id_format='readable-v1',snapshot_index_format='short-v1',snapshot_storage_format='delta-v1')
    for index, entry in enumerate(files):
        for name in ('path', 'size', 'sha256', 'mode', 'apply', 'critical'):
            value = entry[name]
            if name == 'path':
                value = base64.b64encode(safe_path(value).encode('utf-8')).decode('ascii')
            elif isinstance(value, bool):
                value = int(value)
            fields[f'file.{index}.{name}'] = value
    for index, path in enumerate(removed):
        fields[f'delete.{index}'] = base64.b64encode(safe_path(path).encode('utf-8')).decode('ascii')
    return ''.join(f'{name}={value}\n' for name, value in fields.items()).encode('utf-8')


def sign_manifest(private_key, payload):
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding
    return private_key.sign(payload, padding.PKCS1v15(), hashes.SHA256())


def verify_discovery(raw, public_key_der, product, *, version=None, source_revision=None):
    from cryptography.hazmat.primitives import serialization, hashes
    from cryptography.hazmat.primitives.asymmetric import padding
    if len(raw)>256*1024:raise ValueError('Release envelope exceeds bound')
    envelope=json.loads(raw)
    if not isinstance(envelope,dict) or envelope.get('schema')!=1:raise ValueError('Invalid release envelope schema')
    payload=base64.b64decode(envelope['payload'],validate=True)
    signature=base64.b64decode(envelope['signature'],validate=True)
    public=serialization.load_der_public_key(public_key_der)
    public.verify(signature,payload,padding.PKCS1v15(),hashes.SHA256())
    fields={}
    for line in payload.decode('utf-8').split('\n'):
        if not line:continue
        name,separator,value=line.partition('=')
        if not name or not separator or name in fields or '\r' in line or '\0' in line:
            raise ValueError('Invalid signed release field')
        fields[name]=value
    if (fields.get('format')!='1' or fields.get('product')!=product
            or not valid_publication_version(fields.get('version'))
            or not re.fullmatch('[a-f0-9]{64}',fields.get('release_id',''))
            or (version is not None and fields['version']!=version)):
        raise ValueError('Signed product/version differs from requested publication')
    if source_revision is not None and fields.get('source_snapshot_sha256')!=source_revision:
        raise ValueError('Current source differs from tested candidate')
    return fields


def release_identity(product, profile, version, files):
    lines = [product, profile, version]
    for entry in sorted(files, key=lambda value: value['path']):
        lines.extend(str(int(entry[name])) if name == 'critical' else str(entry[name])
                     for name in ('path', 'size', 'sha256', 'mode', 'critical'))
    return hashlib.sha256(('\n'.join(lines) + '\n').encode('utf-8')).hexdigest()


def verify_inventory(payload, signature, public_key, product, profile):
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding
    if len(payload) > 16 * 1024 * 1024 or len(signature) > 16384:
        raise ValueError('Package metadata exceeds bounds')
    public_key.verify(signature, payload, padding.PKCS1v15(), hashes.SHA256())
    fields = {}
    for line in payload.decode('utf-8').split('\n'):
        if not line:
            continue
        name, separator, value = line.partition('=')
        if not name or not separator or name in fields or len(line.encode('utf-8')) > 16384 or '\r' in line or '\0' in line:
            raise ValueError('Invalid or duplicate signed package field')
        fields[name] = value
    if fields.get('format') != '1' or fields.get('product') != product or fields.get('profile') != profile:
        raise ValueError('Incompatible baseline package')
    if not valid_publication_version(fields.get('version')) or fields.get('kind') not in ('full','patch'):
        raise ValueError('Invalid package identity')
    if fields['kind']=='patch' and fields.get('base_id')!='*' and not re.fullmatch('[a-f0-9]{64}',fields.get('base_id','')):
        raise ValueError('Invalid package base identity')
    if fields.get('base_release_id') and (fields['kind']!='patch'
            or not re.fullmatch('[a-f0-9]{64}',fields['base_release_id'])):
        raise ValueError('Invalid exact base release identity')
    for name,supported in (('snapshot_id_format','readable-v1'),('snapshot_index_format','short-v1'),('snapshot_storage_format','delta-v1')):
        if fields.get(name) and fields[name]!=supported:raise ValueError('Unsupported history capability')
    def unsigned(value, bound):
        if not re.fullmatch('[0-9]+',value) or len(value)>20 or int(value)>bound:
            raise ValueError('Invalid unsigned package number')
        return int(value)
    count = unsigned(fields['file_count'],100000)
    removed = unsigned(fields['delete_count'],100000)
    if not count or (fields['kind']=='full' and removed):
        raise ValueError('Invalid baseline file count')
    files = {}
    paths = set()
    executable = product + ('.exe' if profile.startswith('win-') else '')
    def owned_path(encoded):
        name=safe_path(base64.b64decode(encoded,validate=True).decode('utf-8'))
        folded=name.casefold()
        if (name!=executable and not name.startswith('runtime/')) or folded in ('runtime/update.manifest','runtime/update.signature') or folded in paths:
            raise ValueError('Invalid or colliding baseline path')
        paths.add(folded)
        return name
    for index in range(count):
        prefix = f'file.{index}.'
        name = owned_path(fields[prefix+'path'])
        digest = fields[prefix + 'sha256']
        if not re.fullmatch('[a-f0-9]{64}', digest):
            raise ValueError('Invalid baseline digest')
        size=unsigned(fields[prefix+'size'],1<<50)
        mode=unsigned(fields[prefix+'mode'],0o755)
        if mode not in (0o644,0o755) or fields[prefix+'apply'] not in ('0','1') or fields[prefix+'critical'] not in ('0','1'):
            raise ValueError('Invalid package file flags')
        if fields['kind']=='full' and fields[prefix+'apply']!='1':
            raise ValueError('Full package omitted a target file')
        files[name] = dict(path=name,size=size,sha256=digest,mode=mode,critical=fields[prefix+'critical']=='1')
    for index in range(removed):
        owned_path(fields[f'delete.{index}'])
    for name in paths:
        parts=name.split('/')
        if any('/'.join(parts[:index]) in paths for index in range(1,len(parts))):
            raise ValueError('Package file or deletion shadows a directory')
    for name in (executable,'runtime/'+executable):
        if name not in files or not files[name]['critical'] or (profile.startswith('linux-') and files[name]['mode']!=0o755):
            raise ValueError('Missing critical package executable')
    if fields.get('release_id') and not re.fullmatch('[a-f0-9]{64}',fields['release_id']):
        raise ValueError('Invalid package release identity')
    return fields, files
