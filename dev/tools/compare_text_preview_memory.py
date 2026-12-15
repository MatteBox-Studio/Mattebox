#!/usr/bin/env python3
"""Run paired, isolated HostAcceptance text-preview diagnostics.

This is instrumented --acceptance-live, not normal or installed entry evidence.
Run only after coordinating shared builds and desktop/memory sampling.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def records(report):
    result = {}
    for line in report.read_text(encoding="utf-8", errors="replace").splitlines():
        marker = "about-lifecycle {"
        if marker in line:
            sample = json.loads(line[line.index(marker) + len("about-lifecycle "):])
            stage = sample["stage"]
            if stage in result:
                raise ValueError(f"duplicate stage: {stage}")
            result[stage] = sample
    for stage in ("source-tree-3-tabs", "source-preview-image", "source-preview-retired",
                  "source-pages-settled", "source-pages-natural-idle"):
        if stage not in result or "diagnosticMemory" not in result[stage]:
            raise ValueError(f"missing stage or heap summary: {stage}")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True, help="Frozen CRoundedFrameAcceptance executable")
    parser.add_argument("--output", type=Path, required=True, help="New, non-existing evidence directory")
    parser.add_argument("--browser-root", type=Path, required=True, help="Same existing local directory for every run")
    parser.add_argument("--pairs", type=int, default=2)
    parser.add_argument("--idle-seconds", type=int, default=32)
    parser.add_argument("--timeout-seconds", type=int, default=240)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    browser_root = args.browser_root.resolve(strict=True)
    if not exe.is_file() or not browser_root.is_dir():
        parser.error("exe must be a file and browser-root must be a directory")
    if exe.stem.lower() != "croundedframeacceptance":
        parser.error("use CRoundedFrameAcceptance, not the production CRoundedFrame executable")
    if not 1 <= args.pairs <= 20 or not 1 <= args.idle_seconds <= 300:
        parser.error("pairs must be 1..20 and idle-seconds must be 1..300")
    args.output.mkdir(parents=True, exist_ok=False)
    output = args.output.resolve()
    executable_hash = digest(exe)
    runs = []
    for pair in range(args.pairs):
        # Alternate order to expose order-dependent machine state.
        for with_text in ((False, True) if pair % 2 == 0 else (True, False)):
            if digest(exe) != executable_hash:
                raise RuntimeError("executable changed during paired diagnostic")
            name = f"pair-{pair + 1:02d}-{'text' if with_text else 'control'}"
            report = output / (name + ".txt")
            env = os.environ.copy()
            for key in list(env):
                if key.startswith("FRAME_DIAG_") or key.startswith("FRAME_MEMORY_"):
                    del env[key]
            env.update(FRAME_DIAG_HEAP_SUMMARY="1", FRAME_MEMORY_ALLOCATION_EVIDENCE="1",
                       FRAME_DIAG_IDLE_SECONDS=str(args.idle_seconds),
                       FRAME_DIAG_REAL_BROWSER_ROOT=str(browser_root), FRAME_DIAG_SKIP_MODE_CHURN="1")
            if not with_text:
                env["FRAME_DIAG_SKIP_TEXT_PREVIEW"] = "1"
            app = [str(exe), "--acceptance-live", str(report), "--acceptance-test", "sourcePageWorkflowLifecycle"]
            if os.name == "nt":
                desktop = ROOT / "dev/tools/isolated_windows_desktop.py"
                command = [sys.executable, str(desktop), "--timeout", str(args.timeout_seconds),
                           "--log", str(output / (name + ".desktop.log")), "--", *app]
                startup = subprocess.STARTUPINFO()
                startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
                options = {"startupinfo": startup, "creationflags": subprocess.CREATE_NO_WINDOW}
            else:
                desktop = ROOT / "dev/tools/isolated_linux_desktop.py"
                command = [sys.executable, str(desktop), "--timeout", str(args.timeout_seconds), "--", *app]
                options = {}
            started = time.time()
            with (output / (name + ".launcher.log")).open("wb") as log:
                result = subprocess.run(command, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT,
                                        timeout=args.timeout_seconds + 30, **options)
            if result.returncode != 0:
                raise RuntimeError(f"{name} exited {result.returncode}; preserve its report")
            samples = records(report)
            if with_text != ("source-preview-text" in samples):
                raise ValueError(f"unexpected text stage in {name}")
            runs.append({"pair": pair + 1, "withText": with_text, "startedUnix": started,
                         "elapsedSeconds": time.time() - started, "report": report.name,
                         "samples": samples})
    if digest(exe) != executable_hash:
        raise RuntimeError("executable changed during paired diagnostic")
    comparisons = []
    for pair in range(1, args.pairs + 1):
        control = next(r for r in runs if r["pair"] == pair and not r["withText"])
        text = next(r for r in runs if r["pair"] == pair and r["withText"])
        stages = {}
        for stage in ("source-tree-3-tabs", "source-preview-image", "source-preview-retired",
                      "source-pages-settled", "source-pages-natural-idle"):
            a, b = control["samples"][stage], text["samples"][stage]
            stages[stage] = {key: b["diagnosticMemory"][key] - a["diagnosticMemory"][key]
                             for key in ("heap_allocated", "heap_committed", "ws_private")}
        baseline = stages["source-tree-3-tabs"]
        adjusted = {stage: {key: value - baseline[key] for key, value in values.items()}
                    for stage, values in stages.items()}
        comparisons.append({"pair": pair, "textMinusControlMiB": stages,
                            "adjustedForPrePreviewDifferenceMiB": adjusted})
    summary = {"schema": 1, "scope": "instrumented acceptance-live; not normal or installed entry",
               "limitations": ["owned isolated desktop; separate processes and temporary user roots", "image preview is present in both arms",
                               "stage samples do not identify an allocation owner", "no process-tree peak measurement"],
               "executable": str(exe), "sha256": executable_hash, "browserRoot": str(browser_root),
               "idleSeconds": args.idle_seconds, "runs": runs, "comparisons": comparisons}
    (output / "comparison.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"Wrote {output / 'comparison.json'}; this is diagnostic evidence only.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
