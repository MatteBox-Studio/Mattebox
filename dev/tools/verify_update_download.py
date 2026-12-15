"""Verify public fixed links and immutable HEAD identity, never download full bytes."""
import argparse
import base64
import json
from pathlib import Path
from urllib.parse import urlsplit
from generate_application_info import load_application
from update_cloudflare import GatewaySession
from update_package_format import verify_discovery
from update_publication_history import resource
import update_storage

ROOT=Path(__file__).resolve().parents[2]


def read_public(session,application,profile):
    with session.request(application['manifest_url']+'?profile='+profile+'&channel=public') as response:
        if response.status!=200:raise RuntimeError('Public manifest is unavailable')
        raw=response.read(256*1024+1)
    verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),application['product'])
    return raw


def verify(session,application,profile,*,expected=None):
    if profile not in update_storage.RULES['profiles']:raise ValueError('Unsupported update platform')
    raw=expected if expected is not None else read_public(session,application,profile)
    fields=verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),application['product'])
    prefix=('retail.' if 'retail.'+profile+'.url' in fields else 'full.')+profile+'.'
    full=resource(fields,prefix);origin=application['manifest_url'].rsplit('/manifest',1)[0]
    endpoint=origin+'/download/'+profile
    with session.request(endpoint,method='HEAD',allow=(307,),follow_redirects=False) as response:
        if response.status!=307 or response.headers.get('Cache-Control')!='no-store':
            raise RuntimeError('Fixed public download must use a noncached temporary redirect')
        target=response.headers.get('Location','')
    url=urlsplit(target)
    if (url.scheme!='https' or url.netloc!=urlsplit(origin).netloc or url.username or url.password
        or url.query!='full='+profile or url.fragment or not url.path.startswith('/files/')):
        raise ValueError('Fixed public download escaped the product gateway')
    object_key=url.path[len('/files/'):];identity=update_storage.parse_key(object_key,application['product'])
    if (identity['profile']!=profile or (not identity['legacy'] and identity['kind']!='full')
        or not update_storage.matches_digest(object_key,application['product'],full['sha256'])):
        raise ValueError('Fixed public download must resolve to this platform full package')
    with session.request(target,method='HEAD',headers={'Accept-Encoding':'identity'},follow_redirects=False) as response:
        filename=url.path.rsplit('/',1)[1]
        if (response.status!=200 or response.headers.get('Content-Length')!=str(full['size'])
            or response.headers.get('X-Artifact-Sha256')!=full['sha256']
            or response.headers.get('Content-Encoding','identity')!='identity'
            or response.headers.get('Content-Disposition')!='attachment; filename="'+filename+'"'):
            raise RuntimeError('Fixed public full package differs from signed discovery')
    if read_public(session,application,profile)!=raw:raise RuntimeError('Public release changed during fixed-link verification')
    return dict(profile=profile,version=fields['version'],package_version=full['target_version'],release_id=fields['release_id'],download_url=endpoint,
        artifact_url=target,sha256=full['sha256'],size=full['size'],verified=True,full_body_downloaded=False)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile',choices=update_storage.RULES['profiles'])
    parser.add_argument('--report',type=Path,default=ROOT/'build/update-channel/manual-download-acceptance.json')
    args=parser.parse_args();application=load_application(ROOT/'dev/config/application.json');session=GatewaySession()
    evidence=[verify(session,application,profile) for profile in ([args.profile] if args.profile else update_storage.RULES['profiles'])]
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(dict(schema=1,evidence=evidence),indent=2),encoding='utf-8')
    print(json.dumps(evidence,indent=2))


if __name__=='__main__':main()
