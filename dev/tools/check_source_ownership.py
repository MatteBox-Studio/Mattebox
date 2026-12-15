"""Build gate for source size, recorded responsibility audits and pinned imports."""
import argparse
import hashlib
import json
from pathlib import Path

AUDIT_LIMIT = 1500
HARD_LIMIT = 2000
SUFFIXES = {'.cpp', '.cc', '.cxx', '.h', '.hpp', '.py', '.qml', '.js'}
SCOPES = ('ui_runtime', 'dev/tools', 'dev/tests')


def audit(root, policy):
    errors, inventory = [], []
    for directory in SCOPES:
        for path in (root / directory).rglob('*'):
            if not path.is_file() or path.suffix not in SUFFIXES or '__pycache__' in path.parts:
                continue
            relative = path.relative_to(root).as_posix()
            raw = path.read_bytes()
            lines = len(raw.decode('utf-8-sig').splitlines())
            inventory.append((lines, relative))
            if lines <= AUDIT_LIMIT:
                continue
            imported = policy.get('imported', {}).get(relative)
            if imported:
                manifest = root / imported.get('manifest', '')
                expected = json.loads(manifest.read_text(encoding='utf-8')).get('output_sha256', {}).get(relative)
                if (not imported.get('owner') or not imported.get('reason')
                        or lines > imported.get('max_lines', 0)
                        or expected != hashlib.sha256(raw).hexdigest()):
                    errors.append(f'{relative}:{lines}: imported backend cap/provenance failed')
                continue
            if lines > HARD_LIMIT:
                errors.append(f'{relative}:{lines}: exceeds {HARD_LIMIT}; move a complete responsibility behind the existing owner')
                continue
            record = policy.get('audits', {}).get(relative, {})
            if (not all(record.get(key) for key in ('owner', 'responsibility', 'split_plan', 'regression_evidence'))
                    or record.get('source_sha256') != hashlib.sha256(raw).hexdigest()
                    or lines > record.get('max_lines', 0)):
                errors.append(f'{relative}:{lines}: exceeds {AUDIT_LIMIT} without a current responsibility audit')
    known = {name for _, name in inventory}
    for group in ('audits', 'imported'):
        for name in policy.get(group, {}):
            if name not in known:
                errors.append(f'{name}: stale {group} record')
    return errors, sorted(inventory, reverse=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args()
    policy = json.loads((args.root/'dev/config/source_ownership.json').read_text(encoding='utf-8'))
    errors, inventory = audit(args.root, policy)
    if errors:
        raise SystemExit('\n'.join(errors))
    print('Source ownership gate passed; largest files:')
    for lines, name in inventory[:6]:
        print(f'{lines:5} {name}')


if __name__ == '__main__':
    main()
