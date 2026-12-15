"""Reject inherited product branding in template documentation and shipped notes."""
from pathlib import Path
import re
ROOT=Path(__file__).resolve().parents[2]
LEGACY=re.compile(r'\bSP\b|SimProxy|simproxy|SP-main|SP-Debian|sp-build',re.IGNORECASE)

def violations(root=ROOT):
    paths=[root/'README.md',*sorted((root/'dev/docs').glob('*.md')),
           *sorted((root/'dev/assets').rglob('*.txt'))]
    errors=[]
    for path in paths:
        if not path.is_file():continue
        text=path.read_text(encoding='utf-8')
        for number,line in enumerate(text.splitlines(),1):
            if LEGACY.search(line):errors.append(f'{path.relative_to(root)}:{number}: inherited product branding')
    return errors

if __name__=='__main__':
    errors=violations()
    if errors:raise SystemExit('\n'.join(errors))
    print('Template documentation and retail notes are product-neutral')
