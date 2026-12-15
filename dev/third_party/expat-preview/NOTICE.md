# Expat document-preview dependency

Windows x64 runtime: Expat 2.7.5, imported without modification from the local
Git for Windows `mingw64/bin/libexpat-1.dll`. Its only PE imports are the Windows
system libraries KERNEL32.dll and msvcrt.dll; no MinGW runtime is added.
The accompanying MIT license is retained. No network download occurred.

The unmodified public C API headers are the compatible Expat 2.5.0 baseline from
the existing Debian 12 development SDK. Only stable APIs present in both versions
are used; this is not a claim that the supplied headers are 2.7.5 source.
Linux builds use their installed Expat development SDK, with its maintained OS
security updates; packages include the resolved runtime and its copyright notice.

`manifest.json` pins every imported input. The authored `.def` exposes only the
stable API used here and creates a native MSVC import library during development.
The distribution contains the runtime and notices, not headers/import libraries.

Upstream: https://github.com/libexpat/libexpat
Git for Windows dependencies: https://github.com/git-for-windows/git-sdk-64
