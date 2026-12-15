# Microsoft Sysinternals VMMap

Downloaded from https://download.sysinternals.com/files/VMMap.zip on 2026-11-27.
Microsoft Authenticode signature of vmmap64.exe verified on download. The
included Eula.txt governs the Microsoft binaries; this directory is a local
diagnostic dependency and is not included in runtime distributions.

SHA-256:
- vmmap64.exe: 0b3731c524e6ba716f15087d85eae7e6225b6b51d4ae2fa6c142ff1523f57046
- vmmap.exe: a834987f7b6098027e3392366f3985f5644bbef7396406e2a43e5688ddc00bbdf
- vmmap64a.exe: 9d258bf8db6b9d35e953d16c8e2490bf0217cb75bec203287da1c2cc31f0a277

For an explicitly identified process, `vmmap64.exe -p PID output.csv` exports
a local snapshot. It reports allocation categories, not necessarily allocation
stacks or object ownership. Reports may expose process and module information.
