"""Import the reference palette bitmap and paired caption icons offline."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ASSETS = {'ui_runtime/resources/color_wheel.png': 'ui_runtime/resources/images/color_wheel.png',
          **{f'ui_runtime/resources/icons/ui/{mode}/palette.png':
             f'ui_runtime/resources/icons/ui/{mode}/palette.png' for mode in ('light', 'dark')}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=ROOT)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    entries = {}
    for target, source in ASSETS.items():
        raw = (args.source / source).read_bytes()
        entries[target] = {'source': source, 'sha256': hashlib.sha256(raw).hexdigest()}
        path = ROOT / target
        if args.check:
            if not path.exists() or path.read_bytes() != raw:
                raise SystemExit('Appearance asset drift: ' + target)
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(raw)
    manifest = ROOT / 'dev/config/appearance_assets.json'
    encoded = json.dumps(entries, indent=2) + '\n'
    if args.check:
        if manifest.read_text(encoding='utf-8') != encoded:
            raise SystemExit('Appearance asset manifest drift')
    else:
        manifest.write_text(encoded, encoding='utf-8')


if __name__ == '__main__':
    main()
