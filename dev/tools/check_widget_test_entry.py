"""Widget contracts must use the same shared application style as production."""
from pathlib import Path
import re

ROOT=Path(__file__).resolve().parents[2]


def violations(root=ROOT):
    cmake=(root/'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
    targets=set(re.findall(r'target_link_libraries\((\w+)\s+(?:PRIVATE|PUBLIC)\s+frame_ui\b',cmake))
    declarations=dict(re.findall(r'(?:qt_)?add_executable\((\w+)\s+\$\{PROJECT_SOURCE_DIR\}/(dev/tests/[\w.]+)',cmake))
    errors=[]
    helper=(root/'dev/tests/helpers/widget_test_entry.h').read_text(encoding='utf-8')
    if 'QTemporaryDir' not in helper or 'RuntimePaths::initialize(data.path(),false)' not in helper:
        errors.append('Widget tests must isolate the shared runtime data owner before creating controls')
    main=(root/'ui_runtime/cpp/main.cpp').read_text(encoding='utf-8')
    if 'ScrollStyle::install();' not in main:errors.append('main.cpp: production entry bypasses shared style installation')
    for target in sorted(targets):
        source=declarations.get(target)
        if not source:continue
        text=(root/source).read_text(encoding='utf-8')
        if re.search(r'setStyle\s*\(\s*new\s+ScrollStyle',text):errors.append(source+': duplicate application-style installation')
        if 'QTEST_MAIN(' in text:
            errors.append(source+': widget tests bypass the shared style entry')
        elif 'FRAME_WIDGET_TEST_MAIN(' not in text and 'WidgetTestEnvironment::install(' not in text:
            # Pure CPU bitmap benchmarks have no widget or scrollbar surface.
            if target!='IconPaintBenchmark':errors.append(source+': manual widget application bypasses the shared style entry')
    return errors


if __name__=='__main__':
    errors=violations()
    if errors:raise SystemExit('\n'.join(errors))
    print('Shared widget test application style verified')
