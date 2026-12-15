"""Verify the explicitly imported document SAX runtime and public API baseline."""
from pathlib import Path
import hashlib
import json


def check(root):
    directory = root / 'dev/third_party/expat-preview'
    manifest = json.loads((directory / 'manifest.json').read_text(encoding='utf-8'))
    if manifest.get('runtime') != 'expat_2.7.5' or not manifest.get('provenance'):
        raise ValueError('Missing document SAX runtime provenance')
    if set(manifest.get('files', {})) != {'libexpat-1.dll', 'expat.h', 'expat_external.h',
                                         'LICENSE', 'LICENSE-linux', 'expat.def', 'NOTICE.md'}:
        raise ValueError('Incomplete document SAX dependency inventory')
    for name, expected in manifest['files'].items():
        if Path(name).name != name or hashlib.sha256((directory / name).read_bytes()).hexdigest() != expected:
            raise ValueError('Document SAX dependency drift: ' + name)


if __name__ == '__main__':
    check(Path(__file__).resolve().parents[2])
    print('Pinned Expat runtime, C API headers and MIT notice verified')
