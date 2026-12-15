"""One-level encrypted retail wrapper; secrets travel through anonymous stdin only."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading

from update_package_format import safe_path,stream_sha256,verify_inventory,inventory

ROOT=Path(__file__).resolve().parents[2]
CONTRACT=json.loads((ROOT/'dev/config/full_package_archive.json').read_text(encoding='utf-8'))
TOOLS=json.loads((ROOT/'dev/config/archive_tools.json').read_text(encoding='utf-8'))


class ArchiveError(ValueError):
    pass


def tool_path(profile=None):
    profile=profile or ('win-x64' if os.name=='nt' else 'linux-x64')
    facts=TOOLS['profiles'][profile];path=ROOT/'dev/third_party/7zip'/facts['file']
    if path.is_symlink() or not path.is_file():raise ArchiveError('Pinned archive tool is missing')
    with path.open('rb') as stream:digest=stream_sha256(stream)
    if digest!=facts['sha256']:raise ArchiveError('Pinned archive tool integrity mismatch')
    for component in facts.get('companions',[]):
        companion=ROOT/'dev/third_party/7zip'/component['file']
        if companion.parent!=path.parent or companion.is_symlink() or not companion.is_file():
            raise ArchiveError('Pinned archive tool component is missing')
        with companion.open('rb') as stream:digest=stream_sha256(stream)
        if digest!=component['sha256']:raise ArchiveError('Pinned archive tool component integrity mismatch')
    return path


def run_tool(arguments,*,password=None,cwd=None,limit=CONTRACT['listing_limit'],timeout=180,tool=None,check=True):
    if password is not None and (not password or '\n' in password or '\r' in password or '\0' in password or len(password.encode('utf-8'))>1024):
        raise ArchiveError('Archive password must be one nonempty line')
    if any(value.startswith('-p') for value in arguments):raise ArchiveError('Password switches belong to the private transport')
    command=[str(tool or tool_path()),*map(str,arguments),'-sccUTF-8','-scsUTF-8','-bsp0']
    # Creation asks for a new password with -p. Extraction/test must omit it:
    # a bare -p there means an explicitly empty password, not a stdin prompt.
    if password is not None and arguments[0] in ('a','u'):command.append('-p')
    process=subprocess.Popen(command,cwd=cwd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
    chunks=[];received=0;overflow=False
    def read_output():
        nonlocal received,overflow
        while True:
            chunk=process.stdout.read(32768)
            if not chunk:break
            received+=len(chunk)
            if received>limit:
                overflow=True;process.kill();break
            chunks.append(chunk)
    reader=threading.Thread(target=read_output);reader.start()
    try:
        try:
            if password is not None:process.stdin.write((password+'\n').encode('utf-8'))
            process.stdin.close()
        except BrokenPipeError:pass
        try:status=process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill();process.wait();raise ArchiveError('Archive operation timed out') from None
    finally:
        if process.poll() is None:process.kill();process.wait()
        reader.join();process.stdout.close()
    if overflow:raise ArchiveError('Archive listing exceeds bound')
    output=b''.join(chunks).decode('utf-8',errors='strict')
    if check and status:
        if 'Wrong password' in output or 'Can not open encrypted archive' in output:raise ArchiveError('Wrong archive password')
        raise ArchiveError('Archive operation failed with exit '+str(status))
    return status,output


def listing(archive,password=None,*,tool=None):
    _,output=run_tool(['l','-slt','-ba',str(archive)],password=password,tool=tool)
    entries=[];current={}
    for line in output.splitlines()+['']:
        if line.strip() in ('Enter password:','Enter password (will not be echoed):'):continue
        if not line:
            if current:entries.append(current);current={}
            continue
        name,separator,value=line.partition(' = ')
        if not separator or not name or name in current:raise ArchiveError('Invalid structured archive listing')
        current[name]=value
    if not entries or len(entries)>CONTRACT['file_limit']:raise ArchiveError('Archive entry count exceeds bound')
    seen=set();files=set();total=0
    for entry in entries:
        name=entry.get('Path','').replace('\\','/');safe_path(name);entry['Path']=name
        if name.casefold() in seen:raise ArchiveError('Colliding archive paths')
        seen.add(name.casefold())
        if entry.get('Folder')!='+' and not entry.get('Attributes','').startswith('D'):files.add(name.casefold())
        attributes=entry.get('Attributes','')
        if entry.get('Symbolic Link') or entry.get('Hard Link') or any(value.startswith('l') for value in attributes.split()):
            raise ArchiveError('Archive links are prohibited')
        if 'Size' not in entry or not entry['Size'].isdigit():raise ArchiveError('Invalid archive entry size')
        total+=int(entry['Size'])
        if total>CONTRACT['expanded_limit']:raise ArchiveError('Expanded archive exceeds bound')
    for entry in entries:
        parts=entry['Path'].casefold().split('/')
        if any('/'.join(parts[:index]) in files for index in range(1,len(parts))):
            raise ArchiveError('Archive file shadows a directory')
    return entries,total


def _empty_destination(destination):
    destination=Path(destination).absolute()
    if any(path.is_symlink() for path in (destination,*destination.parents)):raise ArchiveError('Unsafe extraction destination')
    destination.mkdir(parents=True,exist_ok=True)
    if any(destination.iterdir()):raise ArchiveError('Extraction destination must be empty')
    return destination


def _extract(archive,destination,password=None,*,tool=None):
    entries,total=listing(archive,password,tool=tool)
    if shutil.disk_usage(destination).free<total+CONTRACT['space_reserve']:raise ArchiveError('Insufficient extraction space')
    run_tool(['x',str(archive),'-o'+str(destination),'-y'],password=password,tool=tool)
    for path in destination.rglob('*'):
        if path.is_symlink() or (not path.is_file() and not path.is_dir()):raise ArchiveError('Extracted links or special files are prohibited')
        safe_path(path.relative_to(destination).as_posix())
    return entries


def _unix_mode(entry):
    modes=[value for value in entry.get('Attributes','').split() if len(value)==10 and value[0] in '-dl']
    if len(modes)!=1:raise ArchiveError('Linux archive is missing Unix permission attributes')
    permissions=modes[0][1:];result=0
    for index,value in enumerate(permissions):
        expected='rwx'[index%3]
        if value not in ('-',expected):raise ArchiveError('Special Unix permissions are prohibited')
        if value==expected:result|=1<<(8-index)
    return result


def signed_inventory(root,public_key,product,profile):
    root=Path(root);manifest=root/'runtime/update.manifest';signature=root/'runtime/update.signature'
    if (manifest.is_symlink() or signature.is_symlink() or not manifest.is_file()
        or manifest.stat().st_size>16*1024*1024 or not signature.is_file() or signature.stat().st_size>16384):
        raise ArchiveError('Missing bounded signed full inventory')
    return verify_inventory(manifest.read_bytes(),signature.read_bytes(),public_key,product,profile)


def extract(archive,destination,product,profile,*,password=None,public_key,tool=None):
    archive=Path(archive).absolute();destination=_empty_destination(destination)
    if archive.is_symlink():raise ArchiveError('Unsafe archive source')
    with archive.open('rb') as stream:
        if stream.read(6)!=b"7z\xbc\xaf'\x1c":raise ArchiveError('Retail archive must be a real 7z container')
    root_names={product+'-'+profile,product.lower()+'-'+profile}
    entries=_extract(archive,destination,password,tool=tool)
    inner_names={name+CONTRACT['inner_suffix'] for name in root_names}
    found={entry['Path'] for entry in entries if entry['Path'] in inner_names}
    if len(found)>1:raise ArchiveError('Duplicate retail inner archive')
    if found:
        inner=destination/next(iter(found))
        if {entry['Path'] for entry in entries}!={inner.name,CONTRACT['note_name']}:
            raise ArchiveError('Retail wrapper must contain exactly one standard inner archive and the note')
        payload=destination/'payload';payload.mkdir()
        entries=_extract(inner,payload,tool=tool)
        parent=payload
    else:
        parent=destination
    found_roots={path.name for path in parent.iterdir()}
    if len(found_roots)!=1 or not found_roots.issubset(root_names):raise ArchiveError('Unexpected archive root entries')
    root_name=next(iter(found_roots));root=parent/root_name
    if not root.is_dir():raise ArchiveError('Missing standard application root')
    parent=root.parent
    if {path.name for path in parent.iterdir()}!={root_name}:raise ArchiveError('Unexpected archive root entries')
    fields,expected=signed_inventory(root,public_key,product,profile)
    if fields['kind']!='full':raise ArchiveError('Retail archive must be a full package')
    actual=inventory(root,product,profile)
    if set(expected)!={item['path'] for item in actual}:raise ArchiveError('Retail archive file set differs from signature')
    for item in actual:
        if any(item[name]!=expected[item['path']][name] for name in ('size','sha256','critical')):
            raise ArchiveError('Retail archive payload differs from signed inventory')
    if profile.startswith('linux-'):
        # A Windows-mounted staging filesystem cannot represent Unix mode bits.
        # Verify the stored archive attributes, not that filesystem's emulation.
        stored={entry['Path']:entry for entry in entries}
        for item in actual:
            if _unix_mode(stored[root_name+'/'+item['path']])!=expected[item['path']]['mode']:
                raise ArchiveError('Retail Unix permissions differ from signed inventory')
    return root,fields


def create(root,output,product,profile,version,password,public_key,*,tool=None):
    root=Path(root).absolute();output=Path(output).absolute();tool=tool or tool_path()
    if root.name not in {product+'-'+profile,product.lower()+'-'+profile}:raise ArchiveError('Nonstandard retail application root')
    inventory(root,product,profile)
    if output.exists():raise ArchiveError('Retail output already exists')
    # POSIX scratch must share native filesystem semantics with the runtime
    # staging tree, not inherit a potentially full Windows source volume.
    staging=ROOT/'build/release/archive-staging' if os.name=='nt' else Path(tempfile.gettempdir())
    staging.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='retail-',dir=staging) as directory:
        stage=Path(directory);wrapper=stage/'wrapper';wrapper.mkdir()
        inner=wrapper/(product+'-'+profile+CONTRACT['inner_suffix'])
        run_tool(['a',str(inner),root.name,'-t7z','-mx'+str(CONTRACT['inner_level']),
            '-md='+CONTRACT['dictionary'],'-mmt='+str(CONTRACT['threads'])],cwd=root.parent,tool=tool)
        note=(ROOT/'dev/assets/full_package/README.txt').read_text(encoding='utf-8').format(product=product,directory=root.name,
            executable=product+('.exe' if profile.startswith('win-') else ''))
        (wrapper/CONTRACT['note_name']).write_text(note,encoding='utf-8',newline='\n')
        outer=stage/'retail.7z'
        run_tool(['a',str(outer),'.','-t7z','-mx'+str(CONTRACT['outer_level']),'-mhe=on'],password=password,cwd=wrapper,tool=tool)
        status,_=run_tool(['l','-slt',str(outer)],check=False,tool=tool)
        if status==0:raise ArchiveError('Retail archive headers are not encrypted')
        run_tool(['t',str(outer)],password=password,tool=tool)
        _,fields=extract(outer,stage/'verification',product,profile,password=password,public_key=public_key,tool=tool)
        if fields['version']!=version:raise ArchiveError('Retail version differs from signed inventory')
        output.parent.mkdir(parents=True,exist_ok=True);owned=False
        try:
            with output.open('xb') as target,outer.open('rb') as source:
                owned=True;shutil.copyfileobj(source,target,256*1024);target.flush();os.fsync(target.fileno())
        except Exception:
            if owned:output.unlink(missing_ok=True)
            raise
    return output
