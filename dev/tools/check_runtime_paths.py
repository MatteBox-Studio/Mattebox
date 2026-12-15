"""Reject application data/settings owners outside RuntimePaths."""
from pathlib import Path
import re


def violations(root):
    errors = []
    source = root / 'ui_runtime/cpp'
    for path in source.rglob('*'):
        if path.suffix not in {'.cpp', '.h'}:
            continue
        relative = path.relative_to(source).as_posix()
        if relative in {'runtime/runtime_paths.cpp', 'runtime/runtime_paths.h'}:
            continue
        text = path.read_text(encoding='utf-8')
        if 'setCreateProcessArgumentsModifier' in text and relative not in {'runtime/background_process.cpp', 'runtime/file_locations.cpp'}:
            errors.append(relative + ': helper and interactive-terminal creation belong to their shared runtime owners')
        if re.search(r'QStandardPaths::(?:AppLocalDataLocation|AppDataLocation|AppConfigLocation|ConfigLocation|GenericConfigLocation|GenericDataLocation)', text):
            errors.append(relative + ': application data paths belong to RuntimePaths')
        if relative != 'windowing/imported/linux_helpers_core.cpp' and re.search(
                r'\bQSettings\s*[({]|\bQSettings\s+\w+\s*[;({]', text):
            errors.append(relative + ': settings construction bypasses RuntimePaths')
        if 'RuntimePaths::initialize(' in text and relative != 'main.cpp':
            errors.append(relative + ': only startup may select the active user-data root')
    exporter = (source / 'runtime/log_export.cpp').read_text(encoding='utf-8')
    if 'logs/source-' in exporter:
        errors.append('log_export.cpp: do not add numbered source folders')
    page = (source / 'ui/windows/template_window.cpp').read_text(encoding='utf-8')
    if 'startAutomatic(RuntimePaths::applicationRoot(),{RuntimePaths::logDirectory()})' not in page:
        errors.append('template_window.cpp: export one canonical log root beside the launcher')
    return errors


if __name__ == '__main__':
    errors = violations(Path(__file__).resolve().parents[2])
    if errors:
        raise SystemExit('\n'.join(errors))
    print('Runtime user-data and log-export ownership verified')
