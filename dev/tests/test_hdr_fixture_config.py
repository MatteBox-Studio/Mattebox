"""External HDR samples are opt-in in a renamed template checkout."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class HdrFixtureConfigurationTests(unittest.TestCase):
    def test_unset_and_explicit_roots(self):
        source=(ROOT/'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
        start=source.index('  set(FRAME_HDR_FIXTURE_ROOT ')
        end=source.index('  target_compile_definitions(ExrThumbnailTests PRIVATE FRAME_EXR_REAL_SAMPLES=',start)
        fragment=source[start:end]
        self.assertNotIn('CRoundedFrame',fragment)
        with tempfile.TemporaryDirectory() as directory:
            base=Path(directory).as_posix()
            script=Path(directory)/'fixture.cmake'
            script.write_text('set(PROJECT_BINARY_DIR "'+base+'/build")\n'+fragment+'\nmessage("selected=${FRAME_HDR_SAMPLES}")\n',encoding='utf-8')
            for configured,expected in ((None,base+'/build/unconfigured-external-hdr-fixtures'),(base+'/custom',base+'/custom')):
                args=['cmake']+(['-DFRAME_HDR_FIXTURE_ROOT='+configured] if configured else [])+['-P',str(script)]
                result=subprocess.run(args,text=True,capture_output=True,check=True)
                self.assertIn('selected='+expected,result.stderr)


if __name__ == '__main__':
    unittest.main()
