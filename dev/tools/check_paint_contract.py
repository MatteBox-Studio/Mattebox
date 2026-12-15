"""Build gate: UI hairlines belong to PixelPaint, not local DPR/pen recipes."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
ui = root / 'ui_runtime/cpp/ui'
files = list((ui / 'controls').glob('*.cpp'))
files += list((ui / 'pages').glob('*.cpp'))
files += [root / 'ui_runtime/cpp/windowing/title_bar.cpp']
errors = []
for path in files:
    source = path.read_text(encoding='utf-8')
    for pattern in (r'\bQPen\s*\(', r'\bdrawLine\s*\(',
                    r'QFrame::(?:VLine|HLine)',
                    r'\bdevicePixelRatioF\s*\([^)]*\)\s*;',
                    r'adjusted\(\s*\.5\s*,\s*\.5\s*,\s*-\.5\s*,\s*-\.5'):
        for match in re.finditer(pattern, source):
            errors.append(f'{path.relative_to(root)}:{source.count(chr(10), 0, match.start())+1}: local hairline recipe')
for name in ('selection_band.cpp', 'surface.cpp', 'action_button.cpp', 'app_menu.cpp', 'file_table.cpp'):
    if 'PixelPaint::' not in (ui / 'controls' / name).read_text(encoding='utf-8'):
        errors.append(name + ': missing shared physical paint owner')
if errors:
    raise SystemExit('\n'.join(errors))
print('Physical paint ownership verified; icon artwork and soft shadows are separate.')
