"""Generate public application metadata; never reads publisher credentials."""
import argparse
import base64
import json
from pathlib import Path
import re
from urllib.parse import urlsplit
from update_package_format import valid_publication_version

ROOT = Path(__file__).resolve().parents[2]


def load_application(source):
    value = json.loads(source.read_text(encoding='utf-8'))
    if set(value)-{'short_name'} != {'product', 'version', 'manifest_url', 'public_key_der_base64'}:
        raise ValueError('Unexpected application metadata fields (no private credentials allowed)')
    if 'short_name' in value and (not isinstance(value['short_name'],str) or not value['short_name'].strip() or len(value['short_name'])>64):
        raise ValueError('Invalid short display name')
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,63}', value['product']):
        raise ValueError('Invalid product ID')
    if not valid_publication_version(value['version']):
        raise ValueError('Invalid application version')
    key = base64.b64decode(value['public_key_der_base64'], validate=True)
    if len(key) > 16384 or bool(key) != bool(value['manifest_url']):
        raise ValueError('Configure public key and manifest URL together')
    if value['manifest_url']:
        url = urlsplit(value['manifest_url'])
        if url.scheme != 'https' or not url.hostname or url.username or url.password or url.fragment:
            raise ValueError('Manifest URL requires HTTPS without credentials or fragments')
        url.port
    return value


def generate(source):
    value = load_application(source)
    lines = ['// Generated public metadata; never include private credentials.', '#pragma once',
             'namespace ApplicationInfo {']
    lines.append('inline constexpr char shortName[] = '+json.dumps(value.get('short_name',value['product']),ensure_ascii=True)+';')
    for name, field in [('product', 'product'), ('version', 'version'),
                        ('manifestUrl', 'manifest_url'), ('publicKeyBase64', 'public_key_der_base64')]:
        lines.append('inline constexpr char ' + name + '[] = ' + json.dumps(value[field], ensure_ascii=True) + ';')
    return '\n'.join(lines + ['}', ''])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--source', type=Path, default=ROOT / 'dev/config/application.json')
    args = parser.parse_args()
    content = generate(args.source)
    if not args.output.exists() or args.output.read_text(encoding='utf-8') != content:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(content, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
