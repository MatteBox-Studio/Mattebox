# Native ZIP Backend

- Upstream: https://github.com/richgel999/miniz
- Pinned release: 3.0.2
- Source archive: https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.0.2
- SHA-256: c4b4c25a4eb81883448ff8924e6dba95c800094a198dc9ce66a292ac2ef8e018
- License: upstream LICENSE retained in miniz-3.0.2.
- Unmodified upstream sources; CMake generates only the export macro header.
- Statically linked, no runtime interpreter or separate compression process.
- ZIP64 and DEFLATE level 6; callbacks use QFile for Unicode paths on both platforms.
- Runtime does not invoke examples, tests, generators, stdio or zlib compatibility APIs.
