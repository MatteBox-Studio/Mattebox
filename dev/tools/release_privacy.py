"""Streaming first-party privacy gate adapted from upstream's reviewed release owner."""
from pathlib import Path
import re

USER_PATH = re.compile(
    rb'(?:[a-z]:[\\/]users[\\/]|(?:(?<![a-z0-9_./:\\])|(?<=file://))/(?:home|Users)/)'
    rb'[^\\/\x00\r\n]{1,128}[\\/]', re.I)


def validate_release_privacy(directory: Path, product: str):
    owned = {product.lower(), product.lower() + '.exe', 'qwindows.dll'}
    for path in directory.rglob('*'):
        if path.is_symlink() or not path.is_file() or path.name.lower() not in owned:
            continue
        with path.open('rb') as stream:
            carry = b''
            for chunk in iter(lambda: stream.read(1024 * 1024), b''):
                content = carry + chunk
                wide = [content[offset:].decode('utf-16-le', errors='ignore').encode('utf-8') for offset in (0, 1)]
                if any(USER_PATH.search(value) for value in (content, *wide)):
                    raise RuntimeError('Release contains personal build path: ' + str(path.relative_to(directory)))
                carry = content[-512:]
