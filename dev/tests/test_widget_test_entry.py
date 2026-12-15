import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from check_widget_test_entry import ROOT,violations


class WidgetEntryTests(unittest.TestCase):
    def test_current_entries(self):self.assertEqual(violations(),[])

    def test_new_and_existing_widget_entry_cannot_omit_style(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);cmake=ROOT/'ui_runtime/cpp/CMakeLists.txt';text=cmake.read_text(encoding='utf-8')
            paths=re.findall(r'(?:qt_)?add_executable\((?:\w+)\s+\$\{PROJECT_SOURCE_DIR\}/(dev/tests/[\w.]+)',text)
            for path in ['ui_runtime/cpp/CMakeLists.txt','ui_runtime/cpp/main.cpp','dev/tests/helpers/widget_test_entry.h',*paths]:
                source=ROOT/path;target=root/path;target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source,target)
            self.assertEqual(violations(root),[])
            source=root/'dev/tests/file_archive_test.cpp';before=source.read_text(encoding='utf-8')
            source.write_text(before.replace('FRAME_WIDGET_TEST_MAIN(','QTEST_MAIN('),encoding='utf-8');self.assertTrue(violations(root))
            source.write_text(before,encoding='utf-8')
            target=root/'dev/tests/new_widget_test.cpp';target.write_text('QTEST_MAIN(NewWidgetTest)',encoding='ascii')
            with (root/'ui_runtime/cpp/CMakeLists.txt').open('a',encoding='utf-8') as output:
                output.write('\nqt_add_executable(NewWidgetTests ${PROJECT_SOURCE_DIR}/dev/tests/new_widget_test.cpp)\ntarget_link_libraries(NewWidgetTests PRIVATE frame_ui Qt6::Test)\n')
            self.assertTrue(any('new_widget_test' in error for error in violations(root)))

    def test_shared_entry_cannot_write_the_normal_source_runtime_root(self):
        from unittest.mock import patch
        original=Path.read_text
        def read(path,*args,**kwargs):
            text=original(path,*args,**kwargs)
            return text.replace('RuntimePaths::initialize(data.path(),false)','true') if path.name=='widget_test_entry.h' else text
        with patch.object(Path,'read_text',read):self.assertTrue(any('runtime data' in error for error in violations()))


if __name__=='__main__':unittest.main()
