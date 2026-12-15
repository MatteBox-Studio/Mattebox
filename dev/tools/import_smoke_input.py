"""Explicit development import of the previously validated QPA input owner."""
import argparse
import hashlib
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    raw = args.source.read_bytes()
    text = raw.decode('utf-8').replace('\r\n', '\n')
    adaptations = {
        'const QPoint &pixelDelta = {}) {':
            'const QPoint &pixelDelta = {}, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {',
        'Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);':
            'Qt::NoButton, modifiers, Qt::NoScrollPhase, false);',
        'pixelDelta, angleDelta);': 'pixelDelta, angleDelta, modifiers);',
    }
    for original, replacement in adaptations.items():
        if text.count(original) != 1:
            raise SystemExit('Reference wheel contract changed; review adaptation: ' + original)
        text = text.replace(original, replacement)
    result = ('// Imported by import_smoke_input.py; do not edit.\n'
              '// Adaptation: explicit wheel keyboard modifiers on the same QPA stream.\n'
              '// Reference SHA256: ' + hashlib.sha256(raw).hexdigest() + '\n' + text)
    target = Path(__file__).resolve().parents[1] / 'tests/imported/runtime_smoke_input.h'
    if args.check:
        if target.read_text(encoding='utf-8') != result:
            raise SystemExit('QPA input reference drifted; review before regeneration')
    else:
        target.write_text(result, encoding='utf-8')


if __name__ == '__main__':
    main()
