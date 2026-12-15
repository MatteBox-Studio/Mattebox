import sys
import unittest
import os
import json
import subprocess
import tempfile
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from msvc_dependencies import normalized, PREFIX
from build_environment import run_background


class MsvcDependencies(unittest.TestCase):
    def test_localized_records_use_ninja_utf8_not_console_codepage(self):
        prefix='\u6ce8\u610f: \u5305\u542b\u6587\u4ef6: '
        path='  C:\\source\\\u6587\u4ef6.h\r\n'
        for codec in ('utf-8','cp936'):
            self.assertEqual(normalized((prefix+path).encode(codec),prefix,'cp936'),PREFIX+path.encode('utf-8'))

    def test_diagnostics_and_non_records_remain_unchanged(self):
        for line in (b'warning C4100\r\n',b'file.cpp\r\n',b'  not an include\n'):
            self.assertEqual(normalized(line,'Note: including file: ','cp936'),line)

    @unittest.skipUnless(sys.platform=='win32','MSVC native dependency contract')
    def test_real_ninja_recompiles_after_included_header_changes(self):
        root=Path(__file__).resolve().parents[2]
        cache={}
        for line in (root/'build/CMakeCache.txt').read_text(encoding='utf-8').splitlines():
            if '=' in line and not line.startswith(('#','//')):
                key,value=line.split('=',1);cache[key.split(':')[0]]=value
        compiler=cache['CMAKE_CXX_COMPILER'];ninja=cache['CMAKE_MAKE_PROGRAM']
        prefix=json.loads((root/'build/include-prefix.json').read_text(encoding='utf-8'))
        with tempfile.TemporaryDirectory(prefix='frame-msvc-deps-') as temporary:
            directory=Path(temporary)
            (directory/'main.cpp').write_text('#include "value.h"\nint value(){return VALUE;}\n',encoding='ascii')
            header=directory/'value.h';header.write_text('#define VALUE 3\n',encoding='ascii')
            command=subprocess.list2cmdline([sys.executable,str(root/'dev/tools/msvc_dependencies.py'),prefix,compiler,'/nologo','/showIncludes','/c','main.cpp','/Fomain.obj'])
            (directory/'build.ninja').write_text('msvc_deps_prefix = Note: including file: \nrule cxx\n  command = '+command.replace('$','$$')+'\n  deps = msvc\nbuild main.obj: cxx main.cpp\n',encoding='utf-8')
            run_background([ninja],cwd=directory,check=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            before=(directory/'main.obj').read_bytes()
            deps=run_background([ninja,'-t','deps'],cwd=directory,check=True,stdout=subprocess.PIPE).stdout
            self.assertIn(b'value.h',deps)
            header.write_text('#define VALUE 7\n',encoding='ascii')
            stamp=(directory/'main.obj').stat().st_mtime_ns+1000000000
            os.utime(header,ns=(stamp,stamp))
            run_background([ninja],cwd=directory,check=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            self.assertNotEqual((directory/'main.obj').read_bytes(),before)


if __name__=='__main__':unittest.main()
