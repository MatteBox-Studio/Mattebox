import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from cmake_cache_guard import check_cmake_cache


class CMakeCacheGuardTests(unittest.TestCase):
    def test_matching_and_fresh_build(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary) / 'source with spaces'
            build = root / 'build'
            build.mkdir(parents=True)
            check_cmake_cache(root, build)
            cache = build / 'CMakeCache.txt'
            cache.write_text(f'CMAKE_CACHEFILE_DIR:INTERNAL={build.as_posix()}\n'
                             f'CMAKE_HOME_DIRECTORY:INTERNAL={root.as_posix()}\n', encoding='utf-8')
            check_cmake_cache(root, build)
            self.assertTrue(cache.exists())

    def test_moved_source_or_build_preserves_everything(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary) / 'new source'
            build = root / 'build'
            build.mkdir(parents=True)
            cache = build / 'CMakeCache.txt'
            sentinel = build / 'release' / 'windows' / 'private.bin'
            sentinel.parent.mkdir(parents=True)
            sentinel.write_bytes(b'unchanged')
            for old_source, old_build in ((root / 'old', build), (root, root / 'old-build')):
                original = (f'CMAKE_CACHEFILE_DIR:INTERNAL={old_build.as_posix()}\n'
                            f'CMAKE_HOME_DIRECTORY:INTERNAL={old_source.as_posix()}\n')
                cache.write_text(original, encoding='utf-8')
                with self.assertRaisesRegex(RuntimeError, 'move it aside'):
                    check_cmake_cache(root, build)
                self.assertEqual(cache.read_text(encoding='utf-8'), original)
                self.assertEqual(sentinel.read_bytes(), b'unchanged')

    def test_incomplete_cache_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            build = Path(temporary) / 'build'
            build.mkdir()
            (build / 'CMakeCache.txt').write_text('CMAKE_HOME_DIRECTORY:INTERNAL=/old\n', encoding='utf-8')
            with self.assertRaisesRegex(RuntimeError, 'missing CMake cache'):
                check_cmake_cache(temporary, build)


if __name__ == '__main__':
    unittest.main()
