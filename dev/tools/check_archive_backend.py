"""Pin native archive sources to the reviewed upstream release, without network."""
import hashlib
from pathlib import Path
import tarfile


def check(root):
    directory = root / 'dev/third_party'
    package = directory / 'miniz-3.0.2.tar.gz'
    expected = 'c4b4c25a4eb81883448ff8924e6dba95c800094a198dc9ce66a292ac2ef8e018'
    if hashlib.sha256(package.read_bytes()).hexdigest() != expected:
        raise ValueError('Native ZIP release archive hash mismatch')
    names = ('miniz.c', 'miniz.h', 'miniz_common.h', 'miniz_tdef.c', 'miniz_tdef.h',
             'miniz_tinfl.c', 'miniz_tinfl.h', 'miniz_zip.c', 'miniz_zip.h', 'LICENSE')
    with tarfile.open(package, 'r:gz') as archive:
        for name in names:
            source = 'miniz-3.0.2/' + name
            with archive.extractfile(source) as stream:
                if (directory / source).read_bytes() != stream.read():
                    raise ValueError('Native ZIP source drift: ' + source)


if __name__ == '__main__':
    check(Path(__file__).resolve().parents[2])
    print('Pinned native ZIP sources verified')
