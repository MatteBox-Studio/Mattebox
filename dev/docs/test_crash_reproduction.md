# Owned Windows test crash reproduction

Keep the original failed acceptance log unchanged. If further evidence is
needed, run the optional reproduction on an owned, non-input desktop using
64-bit Python. Choose a new log name and a new output directory for every run;
the debugger refuses an output directory that already exists.

```text
py -3.10-64 dev/tools/isolated_windows_desktop.py --timeout 240 --log dev/artifacts/acceptance/memory-reproduction-UNIQUE.log -- py -3.10-64 dev/tools/debug_owned_test.py --exe build/WorkspaceMemoryTests.exe --output dev/artifacts/acceptance/memory-reproduction-UNIQUE --timeout 180
```

The report explicitly identifies a separate reproduction. It is not a dump of
the original failure. The debugger records first-chance access violations,
which may be handled by the test process and do not alone prove a crash. The
dump contains stopped thread contexts; exception metadata is recorded in the
adjacent JSON rather than a minidump exception stream. Dump and stack data may
contain sensitive process memory: do not print or publish their contents.
The runner does not attach to existing processes or change system WER settings.

For the folder-tab regression, substitute `build/FolderTabRecoveryTests.exe`
and pass `--case partialPreviewDoesNotTreatExistingOffscreenRowsAsNew`; use a
different new log name and output directory. A case run cannot reproduce a
failure that requires earlier test cases or their asynchronous cleanup.
