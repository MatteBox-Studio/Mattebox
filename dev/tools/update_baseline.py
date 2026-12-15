"""Compact signed cumulative history, adapted from upstream's baseline ownership.

Only the fixed origin, latest inventory and direct semantic predecessor survive.
Dirty paths retain intermediate changes and deletions even after a reversion.
There are no runtime files or private credentials in this publication metadata.
"""
import base64
import copy
import json
from update_package_format import (compare_publication_versions, safe_path,
                                   sign_manifest, verify_inventory, release_identity)

LIMIT = 64 * 1024 * 1024


def snapshot(payload, signature, public_key, product, profile):
    fields, _ = verify_inventory(payload, signature, public_key, product, profile)
    if fields['kind'] != 'full':
        raise ValueError('Baseline snapshots require complete signed inventories')
    return dict(payload=base64.b64encode(payload).decode('ascii'),
                signature=base64.b64encode(signature).decode('ascii'))


def _inventory(value, public_key, product, profile):
    if not isinstance(value, dict) or set(value) != {'payload', 'signature'}:
        raise ValueError('Invalid baseline snapshot')
    fields, files = verify_inventory(base64.b64decode(value['payload'], validate=True),
        base64.b64decode(value['signature'], validate=True), public_key, product, profile)
    if fields['kind'] != 'full':
        raise ValueError('Baseline snapshots require complete signed inventories')
    return fields['version'], files


def snapshot_identity(value,public_key,product,profile):
    version,files=_inventory(value,public_key,product,profile)
    return version,release_identity(product,profile,version,list(files.values()))


def _paths(value, product, profile):
    if not isinstance(value, list) or len(value) > 100000:
        raise ValueError('Invalid baseline dirty paths')
    executable = product + ('.exe' if profile.startswith('win-') else '')
    normalized = []
    for path in value:
        safe_path(path)
        if path != executable and not path.startswith('runtime/'):
            raise ValueError('Baseline path outside program inventory')
        if path.casefold() in ('runtime/update.manifest', 'runtime/update.signature'):
            raise ValueError('Reserved baseline path')
        normalized.append(path)
    if sorted(set(normalized)) != value or len({path.casefold() for path in value}) != len(value):
        raise ValueError('Noncanonical baseline dirty paths')
    return set(normalized)


def _changed(before, after):
    return {path for path in before.keys() | after.keys() if before.get(path) != after.get(path)}


def validate(state, public_key, product, profile):
    if (not isinstance(state, dict) or set(state) != {'schema', 'product', 'profile', 'origin', 'latest', 'dirty', 'revision'}
            or state['schema'] != 1 or state['product'] != product or state['profile'] != profile):
        raise ValueError('Incompatible cumulative baseline')
    first, original = _inventory(state['origin'], public_key, product, profile)
    latest, current = _inventory(state['latest'], public_key, product, profile)
    dirty = _paths(state['dirty'], product, profile)
    if compare_publication_versions(first, latest) > 0 or not _changed(original, current) <= dirty:
        raise ValueError('Baseline origin or dirty paths do not converge')
    revision = state['revision']
    if revision is not None:
        if not isinstance(revision, dict) or set(revision) != {'snapshot', 'dirty'}:
            raise ValueError('Invalid direct predecessor')
        version, previous = _inventory(revision['snapshot'], public_key, product, profile)
        if compare_publication_versions(version, latest) >= 0:
            raise ValueError('Direct predecessor must be an older version')
        if not _changed(previous, current) <= _paths(revision['dirty'], product, profile):
            raise ValueError('Direct predecessor dirty paths do not converge')
    return copy.deepcopy(state)


def advance(previous, target, public_key, product, profile, *, reset=False):
    version, files = _inventory(target, public_key, product, profile)
    if previous is None:
        return dict(schema=1, product=product, profile=profile, origin=target,
                    latest=target, dirty=[], revision=None)
    state = validate(previous, public_key, product, profile)
    old_version, old_files = _inventory(state['latest'], public_key, product, profile)
    order = compare_publication_versions(version, old_version)
    if order < 0:
        raise ValueError('Cumulative baseline cannot downgrade')
    if int(version.split('.')[0]) > int(old_version.split('.')[0]):
        reset = True
    changes = _changed(old_files, files)
    revision = state['revision']
    if order > 0:
        revision = dict(snapshot=state['latest'], dirty=sorted(changes))
    elif revision is not None:
        revision['dirty'] = sorted(set(revision['dirty']) | changes)
    state.update(origin=target if reset else state['origin'], latest=target,
                 dirty=[] if reset else sorted(set(state['dirty']) | changes), revision=revision)
    return validate(state, public_key, product, profile)


def plan(state, public_key, product, profile, *, revision=False):
    state = validate(state, public_key, product, profile)
    selected = state['revision'] if revision else dict(snapshot=state['origin'], dirty=state['dirty'])
    if selected is None:
        raise ValueError('No direct predecessor baseline')
    minimum, _ = _inventory(selected['snapshot'], public_key, product, profile)
    _, target = _inventory(state['latest'], public_key, product, profile)
    dirty = set(selected['dirty'])
    return dict(minimum_version=minimum, apply=sorted(dirty & target.keys()), delete=sorted(dirty - target.keys()))


def encode(state, private_key, product, profile):
    state = validate(state, private_key.public_key(), product, profile)
    payload = json.dumps(state, sort_keys=True, separators=(',', ':'), ensure_ascii=True).encode('ascii')
    if len(payload) > LIMIT:
        raise ValueError('Cumulative baseline exceeds bound')
    return json.dumps(dict(schema=1, payload=base64.b64encode(payload).decode('ascii'),
        signature=base64.b64encode(sign_manifest(private_key, payload)).decode('ascii')),
        separators=(',', ':')).encode('ascii')


def decode(raw, public_key, product, profile):
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding
    if len(raw) > LIMIT * 2:
        raise ValueError('Cumulative baseline exceeds bound')
    def unique(pairs):
        result = {}
        for name, value in pairs:
            if name in result:
                raise ValueError('Duplicate baseline field')
            result[name] = value
        return result
    envelope = json.loads(raw, object_pairs_hook=unique)
    if not isinstance(envelope, dict) or set(envelope) != {'schema', 'payload', 'signature'} or envelope['schema'] != 1:
        raise ValueError('Invalid signed baseline envelope')
    payload = base64.b64decode(envelope['payload'], validate=True)
    signature = base64.b64decode(envelope['signature'], validate=True)
    if len(payload) > LIMIT or len(signature) > 16384:
        raise ValueError('Cumulative baseline exceeds bound')
    public_key.verify(signature, payload, padding.PKCS1v15(), hashes.SHA256())
    return validate(json.loads(payload, object_pairs_hook=unique), public_key, product, profile)
