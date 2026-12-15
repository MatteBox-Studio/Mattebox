"""Explicit development-only import/check of frozen official EXR dependencies."""
import argparse
import concurrent.futures
import hashlib
import json
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
PACKAGES = (
    ('AcademySoftwareFoundation/openexr', 'v3.5.2', 'openexr-3.5.2'),
    ('AcademySoftwareFoundation/Imath', 'v3.2.3', 'imath-3.2.3'),
)


def request(url):
    # Never consult environment proxies or fall back to a direct connection.
    for attempt in range(3):
        try:
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({
                'http': 'http://127.0.0.1:1081', 'https': 'http://127.0.0.1:1081'}))
            req = urllib.request.Request(url, headers={
                'User-Agent': 'CRoundedFrame-development', 'Accept-Encoding': 'identity'})
            with opener.open(req, timeout=20) as response:
                return response.read(8 * 1024 * 1024 + 1)
        except OSError:
            if attempt == 2:
                raise


def include(repo, name):
    if '/' not in name:
        return True
    if repo.endswith('/openexr'):
        return name.startswith(('src/lib/', 'cmake/', 'external/')) or name == 'src/CMakeLists.txt'
    if repo.endswith('/Imath'):
        return name.startswith(('src/Imath/', 'config/', 'cmake/')) or name == 'src/CMakeLists.txt'
    return not name.startswith(('.github/', 'scripts/'))


def fetch(repo, tag, directory):
    tree = json.loads(request(f'https://api.github.com/repos/{repo}/git/trees/{tag}?recursive=1'))
    if tree.get('truncated'):
        raise RuntimeError('Incomplete upstream tree')
    target = ROOT / 'dev/third_party' / directory
    target.mkdir(parents=True, exist_ok=True)
    entries = [item for item in tree['tree'] if item['type'] == 'blob' and include(repo, item['path'])]

    def download(item):
        name = item['path']
        path = target / name
        if '..' in Path(name).parts or Path(name).is_absolute():
            raise RuntimeError('Invalid upstream path')
        data = path.read_bytes() if path.is_file() else None
        def git_hash(value):
            return hashlib.sha1(b'blob ' + str(len(value)).encode() + b'\0' + value).hexdigest()
        if data is None or git_hash(data) != item['sha']:
            data = request(f'https://raw.githubusercontent.com/{repo}/{tag}/{name}')
        if len(data) != item['size'] or git_hash(data) != item['sha']:
            raise RuntimeError('Upstream source identity mismatch: ' + name)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return name, hashlib.sha256(data).hexdigest()

    hashes = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        for name, digest in pool.map(download, entries):
            hashes[name] = digest
            if len(hashes) % 100 == 0:
                print(directory, len(hashes), '/', len(entries), flush=True)
    manifest = {'upstream': 'https://github.com/' + repo, 'version': tag,
                'tree_sha': tree['sha'], 'modifications': [], 'sha256': hashes}
    (target / 'frame-provenance.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print('Imported', directory, len(hashes), 'verified files', flush=True)


def check():
    for _, tag, directory in PACKAGES:
        target = ROOT / 'dev/third_party' / directory
        manifest = json.loads((target / 'frame-provenance.json').read_text(encoding='utf-8'))
        if manifest['version'] != tag or manifest['modifications']:
            raise RuntimeError('Unexpected dependency version or patch')
        for name, expected in manifest['sha256'].items():
            if hashlib.sha256((target / name).read_bytes()).hexdigest() != expected:
                raise RuntimeError('Frozen source changed: ' + directory + '/' + name)
    print('Official EXR dependency identities verified')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fetch', action='store_true', help='Explicitly authorized development download')
    args = parser.parse_args()
    if args.fetch:
        for package in PACKAGES:
            fetch(*package)
    check()
