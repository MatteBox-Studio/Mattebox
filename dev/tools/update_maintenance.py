"""Control product-wide maintenance; profile selects the public resume check."""
import argparse
import base64
import json
from pathlib import Path
from generate_application_info import load_application
from publisher_secrets import PublisherSecrets
from update_cloudflare import GatewaySession
from update_package_format import verify_discovery
import update_storage

ROOT=Path(__file__).resolve().parents[2]


def origin(application):
    return application['manifest_url'].rsplit('/manifest',1)[0]


def policy(session,application,token,profile):
    if profile not in update_storage.RULES['profiles']:raise ValueError('Unsupported update platform')
    _,value=session.gateway(origin(application)+'/admin/maintenance',token,None,method='GET')
    if type(value.get('paused')) is not bool or (value.get('etag') is not None and not isinstance(value['etag'],str)):
        raise RuntimeError('Invalid maintenance policy readback')
    return value


def verify_client(session,application,profile,paused):
    url=application['manifest_url']+'?profile='+profile+'&channel=public'
    with session.request(url,headers={'User-Agent':application['product']+'-Update/1'},allow=(503,)) as response:
        raw=response.read(256*1024+1)
        if len(raw)>256*1024:raise RuntimeError('Maintenance readback exceeds bound')
        if paused:
            if response.status!=503 or response.headers.get('Cache-Control')!='no-store':
                raise RuntimeError('Ordinary client was not paused')
            marker=json.loads(raw)
            if marker.get('schema')!=1 or marker.get('state')!='maintenance':
                raise RuntimeError('Service failure is not a maintenance response')
        else:
            if response.status!=200:raise RuntimeError('Ordinary client updates did not resume')
            verify_discovery(raw,base64.b64decode(application['public_key_der_base64'],validate=True),application['product'])


def change(session,application,token,profile,paused):
    if type(paused) is not bool:raise ValueError('Maintenance pause must be boolean')
    previous=policy(session,application,token,profile)
    _,saved=session.gateway(origin(application)+'/admin/maintenance',token,
        dict(paused=paused,profile=profile,expectedEtag=previous['etag']))
    actual=policy(session,application,token,profile)
    if actual!=saved or actual['paused']!=paused:raise RuntimeError('Maintenance policy changed during verification')
    verify_client(session,application,profile,paused)
    return dict(product=application['product'],scope='product',verification_profile=profile,**actual,verified=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=('pause','resume','status'))
    parser.add_argument('--profile',default='win-x64',choices=update_storage.RULES['profiles'],help='Resume verification platform; pause always affects the whole product')
    parser.add_argument('--apply',action='store_true')
    args=parser.parse_args();application=load_application(ROOT/'dev/config/application.json')
    if args.action!='status' and not args.apply:
        print(json.dumps(dict(product=application['product'],profile=args.profile,action=args.action,network=False)));return
    token=PublisherSecrets(application['product']).get('gateway-token').decode('utf-8');session=GatewaySession()
    result=(policy(session,application,token,args.profile) if args.action=='status' else
        change(session,application,token,args.profile,args.action=='pause'))
    print(json.dumps(result,indent=2))


if __name__=='__main__':main()
