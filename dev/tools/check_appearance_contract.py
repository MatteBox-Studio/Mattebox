"""Pinned appearance assets/native counters and no runtime code generation."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def validate(root=ROOT):
    assets = json.loads((root / 'dev/config/appearance_assets.json').read_text(encoding='utf-8'))
    counters = json.loads((root / 'dev/config/process_stats_import.json').read_text(encoding='utf-8'))
    for relative, expected in {**{name: record['sha256'] for name, record in assets.items()},
                               **counters['outputs']}.items():
        if hashlib.sha256((root / relative).read_bytes()).hexdigest() != expected:
            raise RuntimeError('Pinned appearance/resource import drift: ' + relative)
    palette = (root / 'ui_runtime/cpp/ui/controls/color_palette_popup.cpp').read_text(encoding='utf-8')
    for token in ('new AppMenu(', 'new ActionButton(', 'new TextInput(', 'new ScaleSlider(',
                  'new ColorWheel(', 'ThemeAppearance::instance()', 'panel->finish()'):
        if token not in palette:
            raise RuntimeError('Palette must reuse shared owners: ' + token)
    if 'QSettings' in palette or 'QColorDialog' in palette or 'new QTimer' in palette:
        raise RuntimeError('Palette must not persist or schedule private preview loops')
    if 'viewport()->setAutoFillBackground(false)' not in palette:
        raise RuntimeError('Palette viewport must not paint a competing rectangular background')
    if 'panel->setAutoFillBackground(false)' not in palette:
        raise RuntimeError('QScrollArea content must not re-enable a competing rectangular fill')
    theme=(root/'ui_runtime/cpp/ui/theme/theme.cpp').read_text(encoding='utf-8')
    if 'sharedRoundedInput' not in theme or 'p.setColor(QPalette::Base,Qt::transparent)' not in theme:
        raise RuntimeError('Native text inputs must preserve the shared rounded surface')
    appearance=(root/'ui_runtime/cpp/ui/theme/theme_appearance.cpp').read_text(encoding='utf-8')
    if 'Theme::surface=surfaceTone(' not in appearance:
        raise RuntimeError('Cards/toolbars must share the hue-responsive surface owner')
    for path in (root / 'ui_runtime/cpp').rglob('*.cpp'):
        if 'dev/tools/import_' in path.read_text(encoding='utf-8') and '/imported/' not in path.as_posix():
            raise RuntimeError('Runtime may not execute a developer importer: ' + str(path))


if __name__ == '__main__':
    validate()
    print('Appearance/resource owners and pinned imports verified')
