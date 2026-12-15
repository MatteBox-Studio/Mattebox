"""Retire only unreferenced, owned distribution archives after verified publication."""
from pathlib import Path
import stat
from update_storage import parse_key
from clean_dev_cache import contained, linked, ensure_idle, process_references, unlocked, recycle


def prune(root, product, profile, retained_names, retained_paths=(), *, apply=False,
          references=None, retire=None):
    root=Path(root).resolve();dist=root/'dist'
    report={'removed': [], 'candidates': [], 'skipped': []}
    if not dist.exists():return report
    if linked(dist):raise ValueError('Distribution root is linked')
    names=set(retained_names)
    if any(not isinstance(name,str) or Path(name).name!=name or '/' in name or '\\' in name for name in names):
        raise ValueError('Invalid retained artifact name')
    paths={Path(path).resolve() for path in retained_paths if path is not None}
    if references is None:references,_=process_references()
    retire=retire or recycle
    # Published outputs use at most one platform batch directory. Never recurse
    # through arbitrary user trees, extracted runtimes, junctions or symlinks.
    batches=[dist]
    for child in dist.iterdir():
        if child.is_dir() and not linked(child):batches.append(child)
    for batch in batches:
        for path in batch.iterdir():
            if linked(path) or not path.is_file() or path.name in names or path.resolve() in paths:continue
            try:identity=parse_key(profile+'/'+path.name,product)
            except ValueError:continue
            if identity['profile']!=profile or identity['kind'] not in ('full','exact','cumulative'):continue
            before=path.stat()
            if before.st_nlink!=1 or not stat.S_ISREG(before.st_mode):continue
            try:
                contained(path,dist);ensure_idle(path,dist,references);unlocked(path)
                after=path.stat()
                fingerprint=lambda value:(value.st_dev,value.st_ino,value.st_size,value.st_mtime_ns,value.st_ctime_ns)
                if fingerprint(before)!=fingerprint(after):raise ValueError('Artifact changed during cleanup admission')
                report['candidates'].append(str(path))
                if apply:
                    retire(path);report['removed'].append(str(path))
                    if batch!=dist and not any(batch.iterdir()):batch.rmdir()
            except (OSError,ValueError) as error:report['skipped'].append({'path':str(path),'reason':str(error)})
    return report
