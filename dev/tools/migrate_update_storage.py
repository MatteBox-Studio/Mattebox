"""Verify and relocate an existing product channel without changing signed releases."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
from urllib.parse import urlsplit

from cryptography.hazmat.primitives import serialization
from generate_application_info import load_application
from publisher_secrets import PublisherSecrets
from update_cloudflare import GatewaySession
from update_package_format import verify_discovery, verify_inventory, release_identity
from update_upload import ArtifactPublisher
import update_storage

ROOT=Path(__file__).resolve().parents[2]
MEMBERS={'runtime/update.manifest':16*1024*1024,'runtime/update.signature':16384}


def inventory(session,origin,token):
    result=[];cursor=None;seen=set()
    while True:
        from urllib.parse import urlencode
        suffix='?'+urlencode({'cursor':cursor}) if cursor else ''
        _,page=session.gateway(origin+'/admin/storage/list'+suffix,token,None,method='GET')
        result.extend(page['objects'])
        if len(result)>50000:raise ValueError('Storage inventory exceeds migration bound')
        cursor=page.get('cursor')
        if not cursor:return result
        if cursor in seen:raise ValueError('Storage inventory cursor did not advance')
        seen.add(cursor)


def plan(session,publisher,application):
    product=application['product'];origin=publisher.origin;token=publisher.token
    public_der=base64.b64decode(application['public_key_der_base64'],validate=True)
    public=serialization.load_der_public_key(public_der)
    objects=inventory(session,origin,token);moves=[];slots={};references={}
    for profile in update_storage.RULES['profiles']:
        slots[profile]={}
        for channel in ('public','candidate'):
            _,prior=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
            state=prior['state'];slots[profile][channel]=state
            if state is None:continue
            parsed=update_storage.parse_key(state['snapshot'],product)
            digest=parsed['digest'] if parsed['legacy'] else state['snapshotSha256']
            raw=publisher.snapshot(profile,digest,None if parsed['legacy'] else state['snapshot'])
            fields=verify_discovery(raw,public_der,product,version=state['version'])
            if fields['release_id']!=state['releaseId']:raise ValueError('Channel identity differs from signed snapshot')
            for name,value in fields.items():
                if name.startswith(('asset.'+profile+'.','full.'+profile+'.')) and name.endswith('.url'):
                    url=base64.b64decode(value,validate=True).decode('utf-8');parsed_url=urlsplit(url)
                    if parsed_url.scheme+'://'+parsed_url.netloc!=origin or not parsed_url.path.startswith('/files/') or parsed_url.query or parsed_url.fragment:
                        raise ValueError('Foreign signed resource')
                    prefix=name[:-3];references.setdefault(parsed_url.path[7:],[]).append((fields,prefix,profile))
    for item in objects:
        source=item['key']
        if not source.startswith(('releases/','snapshots/')):continue
        parsed=update_storage.parse_key(source,product);profile=parsed['profile'];digest=parsed['digest']
        if not parsed['legacy']:continue
        if parsed['kind']=='manifest':
            raw=publisher.snapshot(profile,digest)
            fields=verify_discovery(raw,public_der,product)
            target=update_storage.key(product,profile,fields['version'],'manifest',digest)
        else:
            url=origin+'/files/'+source
            members=publisher.read_zip_members(url,item['size'],digest,MEMBERS)
            fields,entries=verify_inventory(members['runtime/update.manifest'],members['runtime/update.signature'],public,product,profile)
            identity=release_identity(product,profile,fields['version'],list(entries.values()))
            refs=references.get(source,[])
            for discovery,prefix,owner_profile in refs:
                declared=discovery.get(prefix+'sha256')
                if declared!=digest or discovery.get(prefix+'size')!=str(item['size']) or owner_profile!=profile:
                    raise ValueError('Signed resource identity mismatch')
                target_version=base64.b64decode(discovery.get(prefix+'target_version',''),validate=True).decode('utf-8')
                if target_version and target_version!=fields['version']:
                    raise ValueError('Full fallback version differs from package')
                if not target_version and fields['version']!=discovery['version']:
                    raise ValueError('Application package version differs from discovery')
                if fields['version']==discovery['version'] and identity!=discovery['release_id']:
                    raise ValueError('Native package identity differs from signed discovery')
            kind='full' if fields['kind']=='full' else 'exact' if fields.get('base_id')!='*' or any('.from.' in prefix for _,prefix,_ in refs) else 'cumulative'
            target=update_storage.key(product,profile,fields['version'],kind,digest)
        moves.append(dict(source=source,target=target,size=item['size'],sha256=digest,expectedEtag=item['etag']))
    return dict(schema=1,product=product,origin=origin,moves=moves,slots=slots,
                receipt_ids=sorted({match[1] for item in objects if (match:=re.fullmatch(r'internal/uploads/([a-f0-9]{64})/descriptor\.json',item['key']))}))


def apply(session,publisher,application,prepared):
    origin=publisher.origin;token=publisher.token
    for move in prepared['moves']:
        session.gateway(origin+'/admin/storage/move',token,move)
        # Verify the whole immutable copy once, before retiring the source.
        if move['target'].endswith('.json'):
            publisher.snapshot(update_storage.parse_key(move['target'],application['product'])['profile'],move['sha256'],move['target'])
        else:publisher.verify(origin+'/files/'+move['target'],move['size'],move['sha256'])
        print('Verified copy:',move['target'],flush=True)
    for profile,expected_slots in prepared['slots'].items():
        current={};etags={}
        for channel in ('public','candidate'):
            _,prior=session.gateway(origin+'/admin/state/'+profile+'/'+channel,token,None,method='GET')
            current[channel]=prior['state'];etags[channel]=prior['etag']
        if current!=expected_slots:
            raise RuntimeError('Channel changed during migration; no old objects retired')
        if any(current.values()):session.gateway(origin+'/admin/storage/finalize/'+profile,token,dict(expectedEtags=etags))
    for move in prepared['moves']:
        session.gateway(origin+'/admin/storage/retire',token,move)
        if not move['source'].startswith('snapshots/'):
            # The old address must still support exact conditional range reads.
            expected=min(move['size'],4096)
            headers={'Authorization':'Bearer '+token,'Range':f'bytes=0-{expected-1}',
                     'If-Match':move['expectedEtag'],'Accept-Encoding':'identity'}
            with session.request(origin+'/files/'+move['source'],headers=headers) as response:
                if response.status!=206 or len(response.read(expected+1))!=expected:
                    raise RuntimeError('Legacy range compatibility failed')
    for identity in prepared['receipt_ids']:
        session.gateway(origin+'/admin/storage/receipts',token,dict(identity=identity))
    for profile in update_storage.RULES['profiles']:
        session.gateway(origin+'/admin/storage/aliases/'+profile,token,{})
    session.gateway(origin+'/admin/storage/owner',token,{})
    after=inventory(session,origin,token)
    leftovers=[item['key'] for item in after if item['key'].startswith(('releases/','snapshots/','channels/','internal/'))]
    if leftovers:raise RuntimeError('Unmigrated legacy objects remain: '+json.dumps(leftovers))
    if any(len(item['key'].split('/'))>3 for item in after):raise RuntimeError('Storage exceeds three-level contract')
    return dict(schema=1,product=application['product'],migrated=True,
                roots=sorted({item['key'].split('/')[0] for item in after}),objects=after)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply',action='store_true')
    parser.add_argument('--compact-aliases',action='store_true',help='Consolidate legacy alias sidecars without relocating packages again')
    args=parser.parse_args();application=load_application(ROOT/'dev/config/application.json')
    token=PublisherSecrets(application['product']).get('gateway-token')
    if not token:raise RuntimeError('Product gateway credential unavailable')
    session=GatewaySession();origin=application['manifest_url'].rsplit('/manifest',1)[0]
    publisher=ArtifactPublisher(session,origin,token.decode('utf-8'),application['product'])
    if args.compact_aliases:
        if not args.apply:raise ValueError('Alias compaction requires --apply')
        result=[]
        for profile in update_storage.RULES['profiles']:
            _,value=session.gateway(origin+'/admin/storage/aliases/'+profile,publisher.token,{})
            result.append(value)
        print(json.dumps(result,indent=2));return
    prepared=plan(session,publisher,application)
    report=apply(session,publisher,application,prepared) if args.apply else prepared
    output=ROOT/'build/update-channel'/('storage-migration-result.json' if args.apply else 'storage-migration-plan.json')
    output.parent.mkdir(parents=True,exist_ok=True)
    with output.open('w',encoding='utf-8') as stream:json.dump(report,stream,indent=2,ensure_ascii=True)
    summary=report if args.apply else dict(product=prepared['product'],moves=prepared['moves'],
        receipt_count=len(prepared['receipt_ids']),mutation=False)
    print(json.dumps(summary,indent=2,ensure_ascii=True))


if __name__=='__main__':main()
