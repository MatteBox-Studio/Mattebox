"""Locate the pinned Windows Qt SDK used by the build and release scripts."""
import os
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


def windows_qt_prefix():
    configured = os.environ.get('MATTEBOX_QT_PREFIX')
    candidates = ([Path(configured)] if configured else []) + [
        ROOT.parent / '依赖/QT6.11.1/msvc2022_64',
        Path('C:/Qt/6.11.1/msvc2022_64'),
    ]
    for candidate in candidates:
        if (candidate / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
            return candidate.resolve()
    searched = ', '.join(str(path) for path in candidates)
    raise FileNotFoundError('Qt 6.11.1 MSVC SDK not found; checked: ' + searched)
