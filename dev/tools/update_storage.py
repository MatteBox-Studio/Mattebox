"""One publication storage/naming contract shared with the Worker bundler."""
import json
from pathlib import Path
import re

RULES=json.loads((Path(__file__).resolve().parents[1]/'config/update_storage.json').read_text(encoding='utf-8'))


def parse_key(key,product):
    if not isinstance(key,str) or not re.fullmatch('[A-Za-z][A-Za-z0-9_-]{0,63}',product):
        raise ValueError('Invalid storage key or product')
    legacy=re.fullmatch(RULES['legacy_pattern'],key)
    if legacy:
        folder,profile,digest,extension=legacy.groups()
        if (folder=='releases' and extension=='zip') or (folder=='snapshots' and extension=='json'):
            return dict(profile=profile,version=None,kind='legacy' if folder=='releases' else 'manifest',
                        digest=digest,extension=extension,legacy=True)
    product_pattern='(?:'+ '|'.join(re.escape(name) for name in dict.fromkeys((product,product.lower())))+')'
    pattern=RULES['canonical_pattern'].replace('{version}',RULES['version_pattern']).replace('{product}',product_pattern)
    match=re.fullmatch(pattern,key)
    if not match:raise ValueError('Storage key is outside the product contract')
    profile,folder,label,version,cumulative,digest,extension=match.groups()
    if len(version)>128:raise ValueError('Storage version exceeds bound')
    kind={'-update':'cumulative' if cumulative else 'exact','-baseline':'baseline','-manifest':'manifest',None:'full'}[label]
    if cumulative and label!='-update':raise ValueError('Invalid cumulative storage label')
    if ((kind in ('baseline','manifest') and (folder!='metadata' or extension!='.json'))
        or (kind in ('full','exact','cumulative') and (folder is not None or extension not in ('.zip','.7z','.tar.xz')))
        or (kind in ('exact','cumulative') and extension!='.zip')):
        raise ValueError('Storage kind/container mismatch')
    return dict(profile=profile,version=version,kind=kind,digest=digest,extension=extension[1:],legacy=False)


def key(product,profile,version,kind,digest,extension=None):
    if not isinstance(digest,str) or not re.fullmatch('[a-f0-9]{64}',digest):raise ValueError('Invalid storage digest')
    if profile not in RULES['profiles'] or kind not in ('full','exact','cumulative','baseline','manifest'):
        raise ValueError('Invalid storage profile/kind')
    if not isinstance(version,str) or len(version)>128 or not re.fullmatch(RULES['version_pattern'],version):
        raise ValueError('Invalid storage version')
    label={'full':'','exact':'-update','cumulative':'-update','baseline':'-baseline','manifest':'-manifest'}[kind]
    extension=extension or ('json' if kind in ('baseline','manifest') else 'zip')
    suffix='-cumulative' if kind=='cumulative' else ''
    filename=f'{product}{label}-v{version}-{profile}{suffix}-{digest[:RULES["digest_prefix_length"]]}.{extension}'
    folder='metadata/' if kind in ('baseline','manifest') else ''
    value=f'{profile}/{folder}{filename}'
    parse_key(value,product)
    return value


def matches_digest(key_value,product,digest):
    return bool(re.fullmatch('[a-f0-9]{64}',digest)) and digest.startswith(parse_key(key_value,product)['digest'])
