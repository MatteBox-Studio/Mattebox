"""Commit a verified release snapshot on the current branch without changing working files."""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
import urllib.request


def git(root,*args,index=None,input=None,env_overrides=None):
    env=dict(os.environ,GIT_OPTIONAL_LOCKS='0')
    if env_overrides:env.update(env_overrides)
    for name in ('GIT_DIR','GIT_WORK_TREE','GIT_INDEX_FILE'):env.pop(name,None)
    if index is not None:env['GIT_INDEX_FILE']=str(index)
    result=subprocess.run(['git','-c','commit.gpgsign=false','-C',str(root),*args],env=env,
        input=input,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    if result.returncode:raise RuntimeError(result.stderr.decode('utf-8',errors='replace').strip())
    return result.stdout


def local_config(root,key):
    result=subprocess.run(['git','-C',str(root),'config','--local','--get',key],capture_output=True)
    if result.returncode==1:return ''
    result.check_returncode()
    return result.stdout.decode('utf-8').strip()


def push_github(root,commit):
    destination=local_config(root,'releasebackup.githubRepository')
    if not destination:return dict(status='not-configured')
    if not re.fullmatch(r'[A-Za-z0-9-]+/[A-Za-z0-9_.-]+',destination):
        raise ValueError('Invalid GitHub backup repository')
    account=destination.split('/')[0]
    proxy=local_config(root,'releasebackup.githubProxy') or 'http://127.0.0.1:1081'
    env={'GCM_INTERACTIVE':'never','GIT_TERMINAL_PROMPT':'0','HTTPS_PROXY':proxy,'HTTP_PROXY':proxy}
    # The initial backup can exceed the proxy's chunked request limits.
    options=('-c',f'http.proxy={proxy}','-c','http.version=HTTP/1.1',
             '-c','http.postBuffer=134217728','-c',f'credential.https://github.com.username={account}')
    query=f'protocol=https\nhost=github.com\nusername={account}\n\n'.encode()
    credentials=dict(line.split('=',1) for line in git(root,*options,'credential','fill',input=query,env_overrides=env).decode().splitlines() if '=' in line)
    token=credentials.get('password')
    if not token:raise ValueError('GitHub backup credential is unavailable')
    opener=urllib.request.build_opener(urllib.request.ProxyHandler({'https':proxy}))
    request=urllib.request.Request(f'https://api.github.com/repos/{destination}',headers={
        'Authorization':f'Bearer {token}','User-Agent':'ReleaseGitBackup','Accept':'application/vnd.github+json'})
    with opener.open(request,timeout=20) as response:
        repository=json.load(response)
    if repository.get('full_name')!=destination or repository.get('private') is not True or not repository.get('permissions',{}).get('push'):
        raise ValueError('GitHub backup requires write access to the configured private repository')
    url=f'https://{account}@github.com/{destination}.git'
    git(root,*options,'push',url,f'{commit}:refs/heads/main',env_overrides=env)
    remote=git(root,*options,'ls-remote',url,'refs/heads/main',env_overrides=env).decode().split()
    if remote!=[commit,'refs/heads/main']:raise RuntimeError('GitHub main did not verify against the backup commit')
    return dict(status='complete',repository=destination,ref='refs/heads/main',commit=commit)

def prepare(root,source_revision):
    root=Path(root).resolve()
    actual=Path(git(root,'rev-parse','--show-toplevel').decode().strip()).resolve()
    if actual!=root:raise ValueError('Release backup must own the exact repository root')
    head=git(root,'rev-parse','HEAD').decode().strip()
    original=Path(git(root,'rev-parse','--git-path','index').decode().strip())
    if not original.is_absolute():original=root/original
    directory=root/'build/release/git-backups';directory.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='index-',dir=directory) as temporary:
        staged=Path(temporary)/'staged';working=Path(temporary)/'working'
        if original.exists():shutil.copy2(original,staged)
        else:git(root,'read-tree','--empty',index=staged)
        staged_tree=git(root,'write-tree',index=staged).decode().strip()
        git(root,'read-tree',head,index=working)
        git(root,'add','-A','--','.',index=working)
        for entry in git(root,'ls-files','--stage','-z',index=working).split(b'\0'):
            if entry.startswith(b'160000 '):
                child=root/entry.split(b'\t',1)[1].decode('utf-8')
                if git(child,'status','--porcelain','--untracked-files=all'):
                    raise ValueError('Dirty nested repository requires its own verified backup: '+str(child))
        tree=git(root,'write-tree',index=working).decode().strip()
    if git(root,'rev-parse','HEAD').decode().strip()!=head:raise RuntimeError('HEAD changed during backup preparation')
    return dict(schema=1,root=str(root),head=head,tree=tree,staged_tree=staged_tree,source_revision=source_revision)


def finalize(prepared,publication):
    if publication.get('verified') is not True:raise ValueError('Only verified publication may finalize a backup')
    root=Path(prepared['root']).resolve()
    fields=[publication[k] for k in ('product','version','profile','channel','release_id')]
    product,version,profile,channel,identity=fields
    if channel not in ('public','candidate') or not re.fullmatch('[a-f0-9]{64}',identity) or not re.fullmatch('[a-f0-9]{64}',prepared['source_revision']):
        raise ValueError('Invalid verified release identity')
    if any(not re.fullmatch('[A-Za-z0-9][A-Za-z0-9._-]{0,127}',part) for part in (product,version,profile)):
        raise ValueError('Invalid release backup component')
    ref=git(root,'symbolic-ref','-q','HEAD').decode().strip()
    if not ref.startswith('refs/heads/'):
        raise RuntimeError('Release backup requires a current branch')
    current=git(root,'rev-parse','HEAD').decode().strip()
    current_tree=git(root,'rev-parse','HEAD^{tree}').decode().strip()
    if current_tree==prepared['tree']:
        commit=current
    else:
        if current!=prepared['head']:
            raise RuntimeError('Current branch advanced since release preparation')
        if git(root,'write-tree').decode().strip()!=prepared['staged_tree']:
            raise RuntimeError('Staged changes changed since release preparation')
        message=json.dumps(dict(publication=publication,source_revision=prepared['source_revision']),
                           sort_keys=True).encode('utf-8')
        name=local_config(root,'releasebackup.authorName') or 'CRoundedFrame Release Backup'
        email=local_config(root,'releasebackup.authorEmail') or 'release-backup@localhost'
        identity={f'GIT_{role}_{field}':value for role in ('AUTHOR','COMMITTER')
                  for field,value in (('NAME',name),('EMAIL',email))}
        commit=git(root,'commit-tree',prepared['tree'],'-p',current,env_overrides=identity,
                   input=b'Verified release workspace backup\n\n'+message+b'\n').decode().strip()
        git(root,'update-ref',ref,commit,current)
    git(root,'read-tree',commit)
    return dict(status='complete',ref=ref,commit=commit,tree=prepared['tree'],
                staged_tree=prepared['staged_tree'])


def save(path,record):
    temporary=None
    try:
        with tempfile.NamedTemporaryFile(mode='w',encoding='utf-8',dir=path.parent,prefix='receipt-',suffix='.tmp',delete=False) as stream:
            temporary=Path(stream.name)
            json.dump(record,stream,indent=2);stream.flush();os.fsync(stream.fileno())
        temporary.replace(path)
    finally:
        if temporary is not None:temporary.unlink(missing_ok=True)


def after_verified(prepared,publication):
    publication={**publication,'channel':publication.get('channel','public')}
    if publication.get('verified') is not True:raise ValueError('Unverified publication cannot be backed up')
    if not re.fullmatch('[a-z0-9-]{1,64}',publication['profile']) or publication['channel'] not in ('public','candidate') or not re.fullmatch('[a-f0-9]{64}',publication['release_id']):
        raise ValueError('Invalid publication receipt identity')
    directory=Path(prepared['root'])/'build/release/git-backups'
    receipt=directory/(publication['profile']+'-'+publication['channel']+'-'+publication['release_id']+'-'+prepared['source_revision'][:12]+'.json')
    record=dict(prepared=prepared,publication=publication)
    if receipt.exists():
        previous=json.loads(receipt.read_text(encoding='utf-8'))
        if previous.get('backup',{}).get('status')=='complete':record=previous
    if record.get('backup',{}).get('status')!='complete':
        save(receipt,record)
        try:record['backup']=finalize(prepared,publication)
        except (OSError,ValueError,RuntimeError) as error:
            record['backup']=dict(status='pending',error=str(error),receipt=str(receipt))
        save(receipt,record)
    remote=dict(status='waiting-for-local-backup')
    if record['backup']['status']=='complete':
        remote=record.get('github_backup',{})
        if remote.get('status')!='complete':
            try:remote=push_github(Path(prepared['root']),record['backup']['commit'])
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as error:
                remote=dict(status='pending',error=str(error),receipt=str(receipt))
    record['github_backup']=remote
    save(receipt,record)
    return {**publication,'local_git_backup':record['backup'],'github_git_backup':remote}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt',type=Path,required=True)
    args=parser.parse_args();record=json.loads(args.receipt.read_text(encoding='utf-8'))
    result=after_verified(record['prepared'],record['publication'])
    print(json.dumps(result,indent=2))
    raise SystemExit(0 if result['local_git_backup']['status']=='complete' and result['github_git_backup']['status']!='pending' else 2)
