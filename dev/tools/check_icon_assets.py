"""Check the flat, theme-paired PNG library; no preview generation at runtime."""
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]


def validate(root=ROOT):
    manifest = json.loads((root / 'dev/config/symbol_assets.json').read_text(encoding='utf-8'))
    sources = manifest.get('source_sha256', {})
    if set(sources) != {'dev/tools/icon_assets.cpp', 'ui_runtime/cpp/ui/theme/symbol_definitions.h'}:
        raise RuntimeError('Missing icon exporter source provenance')
    for relative, expected_hash in sources.items():
        normalized = (root / relative).read_bytes().replace(b'\r\n', b'\n')
        if hashlib.sha256(normalized).hexdigest() != expected_hash:
            raise RuntimeError('Icon exporter source drift: ' + relative)
    definitions = (root / 'ui_runtime/cpp/ui/theme/symbol_definitions.h').read_text(encoding='utf-8')
    expected = {name: int(code, 16) for name, code in re.findall(r'\{"([a-z-]+)",0x([0-9a-f]+)\}', definitions)}
    entries = manifest['entries']
    pairs = {(e['variant'], e['id']) for e in entries}
    if len(pairs) != len(entries) or pairs != {(theme, name) for theme in ('light', 'dark') for name in expected}:
        raise RuntimeError('Export registry drift or duplicate IDs')
    base = root / 'ui_runtime/resources/icons/ui'
    for entry in entries:
        asset = base / entry['variant'] / (entry['id'] + '.png')
        if expected[entry['id']] != entry['codepoint']:
            raise RuntimeError(f'Codepoint drift: {asset}')
        if hashlib.sha256(asset.read_bytes()).hexdigest() != entry['sha256']:
            raise RuntimeError(f'Asset drift: {asset}')
    library = {}
    for theme in ('light', 'dark'):
        files = list((base / theme).iterdir())
        if any(not p.is_file() or p.suffix != '.png' for p in files):
            raise RuntimeError(f'Theme directory must contain flat PNG files only: {theme}')
        hashes = {}
        for asset in files:
            digest = hashlib.sha256(asset.read_bytes()).hexdigest()
            if digest in hashes:
                raise RuntimeError(f'Duplicate PNG: {asset} and {hashes[digest]}')
            hashes[digest] = asset.name
        library[theme] = {p.stem for p in files}
    if library['light'] != library['dark']:
        raise RuntimeError('Light/dark icon IDs do not match')
    if not set(expected) <= library['light']:
        raise RuntimeError('Missing exported icons')
    return library


if __name__ == '__main__':
    result = validate()
    print(f"Validated {len(result['light'])} flat PNG IDs in both themes")
