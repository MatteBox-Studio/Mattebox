"""Build signed native full/exact/cumulative packages locally. Never uploads."""
import argparse
import base64
import hashlib
import json
import os
import shutil
from contextlib import ExitStack
from pathlib import Path
import zipfile
from update_package_format import inventory, encode_manifest, sign_manifest, verify_inventory, stream_sha256, release_identity
import update_baseline

ROOT = Path(__file__).resolve().parents[2]


def build(root, output, product, profile, version, private_key, baselines=(), *,
          cumulative_baseline=None, baseline_output=None, reset_baseline=False, revision_baseline=False):
    root, output = Path(root).resolve(), Path(output).resolve()
    if root == output or root in output.parents or output.exists():
        raise ValueError('Output must be new and outside the input distribution')
    if baselines and cumulative_baseline is not None:
        raise ValueError('Choose signed archive bases or one compact cumulative baseline')
    if (reset_baseline or revision_baseline) and cumulative_baseline is None:
        raise ValueError('Reset/revision requires an existing cumulative baseline')
    if baseline_output is not None:
        baseline_output=Path(baseline_output).resolve()
        baseline_temporary=baseline_output.with_name(baseline_output.name+'.tmp')
        if baseline_output==output or baseline_output==root or root in baseline_output.parents or baseline_output.exists() or baseline_temporary.exists():
            raise ValueError('Baseline output must be new and outside the input distribution')
        if len({output,output.with_name(output.name+'.tmp'),baseline_output,baseline_temporary})!=4:
            raise ValueError('Package and baseline outputs collide')
    source_is_zip=root.is_file()
    if source_is_zip:
        with zipfile.ZipFile(root) as source:
            names=source.namelist()
            if len(names)>200004 or len(names)!=len(set(names)):
                raise ValueError('Invalid full source ZIP inventory')
            for name,limit in [('runtime/update.manifest',16*1024*1024),('runtime/update.signature',16384)]:
                if source.getinfo(name).file_size>limit:raise ValueError('Full source metadata exceeds bound')
            fields,entries=verify_inventory(source.read('runtime/update.manifest'),source.read('runtime/update.signature'),
                private_key.public_key(),product,profile)
            if fields['kind']!='full' or fields['version']!=version:
                raise ValueError('Full source identity differs from requested target')
            if set(names)!=set(entries)|{'runtime/update.manifest','runtime/update.signature'}:
                raise ValueError('Full source contains unsigned files')
            files=[dict(entry,apply=True) for entry in entries.values()]
            for entry in files:
                if source.getinfo(entry['path']).file_size!=entry['size']:
                    raise ValueError('Full source payload size mismatch')
    else:files = inventory(root, product, profile)
    state=None;history_plan=None
    if cumulative_baseline is not None or baseline_output is not None:
        previous=update_baseline.decode(cumulative_baseline,private_key.public_key(),product,profile) if cumulative_baseline is not None else None
        complete=encode_manifest(product,profile,version,files)
        target=update_baseline.snapshot(complete,sign_manifest(private_key,complete),private_key.public_key(),product,profile)
        state=update_baseline.advance(previous,target,private_key.public_key(),product,profile,reset=reset_baseline)
        if cumulative_baseline is not None and (state['origin']!=target or revision_baseline):
            history_plan=update_baseline.plan(state,private_key.public_key(),product,profile,revision=revision_baseline)
    known = [];known_release_ids=[]
    for baseline in baselines:
        with zipfile.ZipFile(baseline) as archive:
            names = archive.namelist()
            if len(names) > 200004 or len(names) != len(set(names)):
                raise ValueError('Invalid baseline ZIP inventory')
            for name, limit in [('runtime/update.manifest', 16 * 1024 * 1024), ('runtime/update.signature', 16384)]:
                if archive.getinfo(name).file_size > limit:
                    raise ValueError('Baseline metadata exceeds bounds')
            payload, signature = archive.read('runtime/update.manifest'), archive.read('runtime/update.signature')
        base_fields, entries = verify_inventory(payload, signature, private_key.public_key(), product, profile)
        known.append((hashlib.sha256(payload).hexdigest(), entries))
        known_release_ids.append(release_identity(product,profile,base_fields['version'],list(entries.values())))
    removed = set()
    if known:
        target = {entry['path'] for entry in files}
        for _, entries in known:
            removed.update(set(entries) - target)
        for entry in files:
            entry['apply'] = any(entry['path'] not in entries or any(entries[entry['path']][field] != entry[field]
                for field in ('size', 'sha256', 'mode', 'critical')) for _, entries in known)
    if history_plan is not None:
        removed.update(history_plan['delete'])
        for entry in files:entry['apply']=entry['path'] in history_plan['apply']
    kind='patch' if known or history_plan is not None else 'full'
    base_id=known[0][0] if len(known)==1 else '*' if kind=='patch' else ''
    base_release_id=known_release_ids[0] if len(known)==1 else ''
    if history_plan is not None and revision_baseline:
        _,base_release_id=update_baseline.snapshot_identity(state['revision']['snapshot'],private_key.public_key(),product,profile)
    payload = encode_manifest(product, profile, version, files, kind, base_id, sorted(removed),base_release_id=base_release_id)
    signature = sign_manifest(private_key, payload)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + '.tmp')
    if temporary.exists():
        raise ValueError('Stale output exists; preserve it for inspection')
    owns_temporary=False;owns_baseline_temporary=False
    try:
        with temporary.open('xb') as stream:
            owns_temporary=True
            with ExitStack() as sources,zipfile.ZipFile(stream, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as archive:
                source=sources.enter_context(zipfile.ZipFile(root)) if source_is_zip else None
                for entry in files:
                    if entry['apply']:
                        if source is None:archive.write(root / entry['path'], entry['path'])
                        else:
                            with source.open(entry['path']) as reader,archive.open(entry['path'],'w',force_zip64=True) as writer:
                                shutil.copyfileobj(reader,writer,256*1024)
                archive.writestr('runtime/update.manifest', payload)
                archive.writestr('runtime/update.signature', signature)
            stream.flush();os.fsync(stream.fileno())
        # Validate bytes actually archived, not only the earlier source scan.
        with zipfile.ZipFile(temporary) as archive:
            for entry in files:
                if entry['apply']:
                    with archive.open(entry['path']) as stream:
                        if stream_sha256(stream) != entry['sha256']:
                            raise ValueError('Source changed while packaging')
        temporary.rename(output)
        if baseline_output is not None:
            encoded=update_baseline.encode(state,private_key,product,profile)
            baseline_output.parent.mkdir(parents=True,exist_ok=True)
            with baseline_temporary.open('xb') as stream:
                owns_baseline_temporary=True
                stream.write(encoded);stream.flush();os.fsync(stream.fileno())
            baseline_temporary.rename(baseline_output)
    except BaseException:
        if owns_temporary:temporary.unlink(missing_ok=True)
        if owns_baseline_temporary:baseline_temporary.unlink(missing_ok=True)
        raise
    return dict(manifest_id=hashlib.sha256(payload).hexdigest(), release_id=release_identity(product, profile, version, files), version=version, profile=profile,
                kind=kind, base_id=base_id, base_release_id=base_release_id,
                minimum_version=history_plan['minimum_version'] if history_plan is not None else '')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--profile', required=True, choices=('win-x64', 'linux-x64'))
    credentials = parser.add_mutually_exclusive_group()
    credentials.add_argument('--private-key', type=Path)
    credentials.add_argument('--private-key-stdin', action='store_true')
    parser.add_argument('--baseline', action='append', type=Path, default=[])
    parser.add_argument('--cumulative-baseline', type=Path)
    parser.add_argument('--baseline-output', type=Path)
    parser.add_argument('--reset-cumulative-baseline', action='store_true')
    parser.add_argument('--revision-baseline', action='store_true')
    parser.add_argument('--application-config', type=Path, default=ROOT / 'dev/config/application.json')
    args = parser.parse_args()
    from cryptography.hazmat.primitives import serialization
    from generate_application_info import load_application
    config = load_application(args.application_config.resolve())
    if args.private_key_stdin:
        import sys
        private = sys.stdin.buffer.read(16385)
        if len(private) > 16384:
            raise SystemExit('Signing key input exceeds bound')
    elif args.private_key:
        private = args.private_key.read_bytes()
    else:
        from publisher_secrets import PublisherSecrets
        private = PublisherSecrets(config['product']).get('signing-key')
        if not private:
            raise SystemExit('Product signing key is not available in OS credential storage')
    key = serialization.load_pem_private_key(private, password=None)
    public = key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    if not config['public_key_der_base64'] or public != base64.b64decode(config['public_key_der_base64'], validate=True):
        raise SystemExit('Signing key does not match the configured public trust anchor')
    # Credentials are read only on the development machine, never copied into output.
    if args.cumulative_baseline and args.cumulative_baseline.stat().st_size>update_baseline.LIMIT*2:
        raise SystemExit('Cumulative baseline exceeds bound')
    history=args.cumulative_baseline.read_bytes() if args.cumulative_baseline else None
    print(json.dumps(build(args.root,args.output,config['product'],args.profile,config['version'],key,args.baseline,
        cumulative_baseline=history,baseline_output=args.baseline_output,reset_baseline=args.reset_cumulative_baseline,
        revision_baseline=args.revision_baseline),indent=2))


if __name__ == '__main__':
    main()
