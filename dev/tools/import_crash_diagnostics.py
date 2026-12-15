"""Import the pinned cross-platform native diagnostic owner during development."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCES = {
    'crash_diagnostics.cpp': '92a93b37b8a1d714813767f49a1ddd7fe1fe8a214cc20df364ee46ddde5689c2',
    'crash_diagnostics.h': 'f6cc39d470be280cbb539f2ce3f87df0ba14675841199598ebd3ea89d61b541e',
    'runtime_log_files.h': '4090a66e4504e2fac1e74ca1ec28c23fd79b801bd2371d31ad4fd906a3e461b8',
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    manifest = ROOT / 'dev/config/crash_diagnostics_import.json'
    if not args.reference:
        if not args.check:
            parser.error('--reference is required for generation')
        for name, digest in json.loads(manifest.read_text(encoding='utf-8'))['outputs'].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
                raise SystemExit('Native diagnostics output drift: ' + name)
        print('Native diagnostic provenance verified')
        return
    outputs = {}
    for name, digest in SOURCES.items():
        raw = (args.reference / 'ui_runtime/cpp/common' / name).read_bytes()
        if hashlib.sha256(raw).hexdigest() != digest:
            raise SystemExit('Pinned diagnostic source differs: ' + name)
        text = raw.decode('utf-8').replace('\r\n', '\n')
        text = text.replace('SpCrashDiagnostics', 'NativeDiagnostics').replace('SpRuntimeLogFiles', 'NativeDiagnosticFiles')
        text = text.replace('--sp-', '--frame-').replace('sp_crash_', 'CRoundedFrame-crash-')
        text = text.replace('SPDiagnostics.exe', 'FrameDiagnostics.exe')
        text = text.replace('writeProxyMiniDump', 'writeChildMiniDump').replace('runProxyCrashCaptureIfRequested', 'runChildCrashCaptureIfRequested')
        if name == 'crash_diagnostics.cpp':
            text = text.replace('        SetUnhandledExceptionFilter(unhandledExceptionFilter);',
                '        // Native diagnostics owns fatal evidence; a system crash dialog\n'
                '        // must not strand the process before the observer receives exit.\n'
                '        SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);\n'
                '        SetUnhandledExceptionFilter(unhandledExceptionFilter);')
            text = text.replace('        NativeDiagnosticFiles::consolidateLegacyDiagnosticLogs(logDirectory);\n', '')
            text = text.replace('    std::_Exit(3);',
                                '    #ifdef _WIN32\n    writeMiniDump(nullptr);\n    #endif\n    std::_Exit(3);')
            text = text.replace('    const bool observerRequested = argc > 1',
                '    if (argc == 5 && wcscmp(argv[1], L"--frame-capture-snapshot") == 0) {\n'
                '        const auto process = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(_wcstoui64(argv[2], nullptr, 10)));\n'
                '        const DWORD pid = wcstoul(argv[3], nullptr, 10);\n'
                '        *exitCode = ERROR_INVALID_PARAMETER;\n'
                '        if (process && pid && pid != GetCurrentProcessId() && GetProcessId(process) == pid) {\n'
                '            install(std::filesystem::path(argv[4]), "snapshot-helper");\n'
                '            *exitCode = writeChildMiniDump(process, pid, std::filesystem::path(argv[4])) ? 0 : 1;\n'
                '            CloseHandle(process);\n'
                '        }\n'
                '        LocalFree(argv); return true;\n'
                '    }\n'
                '    const bool observerRequested = argc > 1')
            text = text.replace('    struct sigaction action{};\n    action.sa_handler = SIG_DFL;',
                '    if (signalNumber == SIGUSR2) return;\n    struct sigaction action{};\n    action.sa_handler = SIG_DFL;')
            text = text.replace('            sigaction(signalNumber, &action, nullptr);\n#endif',
                '            sigaction(signalNumber, &action, nullptr);\n'
                '        action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;\n'
                '        sigaction(SIGUSR2, &action, nullptr);\n#endif')
            text = text.replace('"proxy-native-dump"', '"snapshot-native-dump"')
            text = text.replace('void appendRecord(const char *category, const char *detail) noexcept\n{',
                'std::filesystem::path diagnosticDirectory() {\n#ifdef _WIN32\n'
                '    return std::filesystem::path(gLogDirectory.data());\n#else\n'
                '    return std::filesystem::path(gLogPath.data()).parent_path();\n#endif\n}\n\n'
                'void appendRecord(const char *category, const char *detail) noexcept\n{')
        if name == 'crash_diagnostics.h':
            text = text.replace('#include <filesystem>', '#include <filesystem>\n#include <cstdint>')
            text = text.replace('namespace NativeDiagnostics {',
                'namespace NativeDiagnostics {\nstd::uintptr_t currentThreadId() noexcept;\nbool captureSnapshot(std::uintptr_t guiThread) noexcept;\nbool nativeThreadResponsive(std::uintptr_t guiThread) noexcept;')
            text = text.replace('namespace NativeDiagnostics {', 'namespace NativeDiagnostics {\nstd::filesystem::path diagnosticDirectory();')
        if name == 'runtime_log_files.h':
            start = text.index('inline void consolidateLegacyDiagnosticLogs(')
            end = text.index('inline void pruneFamily(', start)
            text = text[:start] + text[end:]
        target = 'ui_runtime/cpp/runtime/imported/' + name
        outputs[target] = '// Generated by dev/tools/import_crash_diagnostics.py; do not edit.\n' + text
    metadata = {'format': 1, 'sources': SOURCES,
                'outputs': {name: hashlib.sha256(text.encode('utf-8')).hexdigest() for name, text in outputs.items()},
                'adaptations': ['Namespace, helper, argument and dump product names only',
                                'Unrelated legacy product-log consolidation omitted',
                                'Capture a native Windows snapshot before explicit CRT and terminate fast exit',
                                'Identity-bound one-shot Windows snapshot entry; Linux nonfatal SIGUSR2 uses the same native frame collector',
                                'Windows native exception and exit observer; Linux alternate-stack registers, frames and mappings retained',
                                'Windows process-local fatal error-box suppression preserves caller flags and the existing native evidence observer']}
    outputs['dev/config/crash_diagnostics_import.json'] = json.dumps(metadata, indent=2) + '\n'
    for name, text in outputs.items():
        path = ROOT / name
        if args.check:
            if path.read_bytes() != text.encode('utf-8'):
                raise SystemExit('Native diagnostic extraction drift: ' + name)
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
