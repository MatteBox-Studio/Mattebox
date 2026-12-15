"""Reject relocated CMake trees without modifying their existing contents."""
from pathlib import Path
import os


def check_cmake_cache(source, build):
    source, build = Path(source), Path(build)
    cache = build / 'CMakeCache.txt'
    if not cache.exists():
        return
    try:
        values = {}
        for line in cache.read_text(encoding='utf-8').splitlines():
            for name in ('CMAKE_HOME_DIRECTORY', 'CMAKE_CACHEFILE_DIR'):
                prefix = name + ':INTERNAL='
                if line.startswith(prefix):
                    if name in values:
                        raise ValueError('duplicate ' + name)
                    values[name] = line[len(prefix):]
        if set(values) != {'CMAKE_HOME_DIRECTORY', 'CMAKE_CACHEFILE_DIR'} or not all(values.values()):
            raise ValueError('missing CMake cache directory identity')
        normalize = lambda value: os.path.normcase(os.path.realpath(os.path.abspath(value)))
        if (normalize(values['CMAKE_HOME_DIRECTORY']) != normalize(source) or
                normalize(values['CMAKE_CACHEFILE_DIR']) != normalize(build)):
            raise ValueError('the recorded source or build directory differs from the current location')
    except (OSError, UnicodeError, ValueError) as error:
        raise RuntimeError(
            'CMake cache cannot be safely reused: ' + str(cache) + ' (' + str(error) + '). '
            'Preserve the old build directory and move it aside when no build or release is running; '
            'then run the build again to configure a fresh directory.'
        ) from error
