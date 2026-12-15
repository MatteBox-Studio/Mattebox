# Developer Authorization And Memory Policy Parity

Evidence date: 2026-10-20. Reference: sibling `reference` source checkout.
This is a scoped implementation/evidence record, not a full-platform acceptance
certificate. CRoundedFrame remains native Qt Widgets without a QML runtime.

## Owners And Reference Boundaries

- Target policy: `ui_runtime/cpp/runtime/performance_policy.{h,cpp}`.
- Target sampling: `ui_runtime/cpp/runtime/resource_monitor.{h,cpp}` and the
  existing imported current-process counters.
- Key path: `RuntimePaths::developerKeyFile()` in
  `ui_runtime/cpp/runtime/runtime_paths.cpp`, under `config/developer.key`.
- Native extraction: `dev/tools/import_lifecycle_backend.py`, generated
  `ui_runtime/cpp/runtime/imported/native_lifecycle_backend.cpp`, generated
  `hot_memory_trim_policy.h`, and `dev/config/lifecycle_import.json`.
- upstream reference directory: `ui_runtime/cpp/ui_runtime/src`. Relevant sources are
  `runtime_performance.cpp`, `runtime_app_lifecycle.cpp`, `runtime_app.cpp`, and
  `runtime_hot_memory_trim_policy.h`.

upstream's public RuntimeApp/RuntimePerformance owners, QML engine operations, proxy
state, and page trees are not imported. The target reuses native helpers and the
complete pure decision policy, with application-specific thresholds and Widgets
lifecycle integration. The import happens only during development, never at
application startup.

## Authorization Contract

`PerformancePolicy::unlock()` validates the exact supplied string against the
nonempty `FRAMELESS_DEVELOPER_PASSWORD` override, otherwise `developer/password`,
otherwise `code`. An empty environment override falls back to configuration.

upstream `RuntimePerformance::persistDeveloperUnlock()` returns immediately when its
in-memory developer flag and on-disk developer grant are both valid. The target
now does the same after password validation: a repeated successful unlock neither
rewrites a valid container nor emits another `changed` signal. Incorrect input
still fails even when already unlocked. If the key needs repair, persistence is
attempted, but `changed` is emitted only on a locked-to-unlocked transition.

Machine identity uses `QSysInfo::machineUniqueId()` with the imported Unix
machine-id fallbacks. Missing identity prevents persistent authorization.
SHA-256 hashes/proofs are adapted to separate application domains:

| Purpose | Product-Specific Domain |
| --- | --- |
| Machine hash | `<product>.developer.machine.v1` |
| Developer proof | `<product>.developer.key.v1` |
| Chain proof | `<product>.chain-editor.key.v1` |

The prefix comes from the compiled product identity in lowercase. Domain bytes
retain their existing terminating NUL and QByteArray construction. The target does not
accept an upstream key as a CRoundedFrame key. Retaining the scoped chain-proof helper
does not add a chain-editor feature or share the developer unlock flag.

- Version 1 validates the legacy developer proof only.
- Version 2 validates purpose-specific entries in `grants`.
- Malformed/wrong-machine containers are rejected and removal is attempted.
- A structurally valid version-2 container with a bad developer proof grants no
  developer access, but may remain on disk. Do not delete it merely for parity.
- New persistence uses `QSaveFile`; owner read/write permissions are requested.
- A key path occupied by a directory fails persistence. Failed lock deletion
  leaves the current in-memory unlocked state unchanged.
- Locking does not reset the saved resource profile or automatic cleanup choice.

This is local feature authorization, NOT a security boundary, credential vault,
or tamper-resistant licensing mechanism. Proofs use no secret; a local actor able
to modify files/code can reproduce or bypass them.

## Exact Threshold And Rearm Policy

upstream `runtime_performance.cpp` uses 60/80 MiB for low-memory/normal mode. The target
intentionally uses **30/50 MiB**, respectively. These are reclamation triggers,
not guaranteed process-memory limits. Native counter conversion uses 1024-based
MiB even where UI labels say MB.

Profiles are `auto`, `normal`, and `low-memory`; invalid values normalize to
`auto`. Auto selects low-memory only for detected physical RAM > 0 and <= 4096
MiB; unknown RAM selects normal. An explicit legacy `lowMemoryMode=false` maps
to normal, not auto; the legacy value is used only without a saved profile.

The complete imported decision function evaluates in this exact order:

1. Pending system-pressure reclamation: trim, bypassing cooldown/hysteresis.
2. Resident >= threshold + 30 MiB: trim, also bypassing cooldown/hysteresis.
3. Previous attempt within 60000 ms: cooldown.
4. Resident < threshold: below threshold.
5. Armed rearm boundary >= threshold and resident < rearm: growth hysteresis.
6. Otherwise: trim.

Growth is `max(8 MiB, threshold * 0.10)`. Next rearm is
`clamp(stableResident + growth, threshold, threshold + 30 MiB)`.

| Target tier | Trigger | Growth floor | Maximum rearm / bypass boundary |
| --- | --- | --- | --- |
| Low-memory | 30 MiB | 8 MiB | 60 MiB |
| Normal | 50 MiB | 8 MiB | 80 MiB |

Windows uses private working set, not committed Private Bytes. Its immediate
post-EmptyWorkingSet sample is artificially low: the next ordinary check sets
bounded rearm and returns without another trim. Linux private threshold decisions
use Private_Dirty + Private_Hugetlb, while title memory uses USS, including
Private_Clean. A separate Linux clean-mapping branch requires USS >= tier trigger
and Private_Clean >= 16 MiB; it can run even when private trimming is suppressed.

Physical and commit pools are independent. Enter pressure at available memory
<= max(512 MiB, 5% of pool total); remain pressured through
<= max(768 MiB, 8%). Missing/invalid pool metrics do not themselves trigger
reclamation. A new pressure entry arms work; sustained pressure alone does not
continuously rearm it.

## Lifecycle And Backend Caveats

ResourceMonitor emits a completion heartbeat even for unchanged values; clearing
the presentation sample is not a completed sample. Background sampling is
owner-scoped, independent of visible title counters. In-flight stale results are
invalidated on clearing/reconfiguration. Ordinary Windows checks are limited to
15-second intervals; Linux automatic monitoring is pressure-driven.

Ordinary cleanup, resize release, automatic checks, and pressure intent have
separate pending state. Busy interaction, popups, theme transitions, and pending
frame settlement defer execution. Frame settlement belongs to the shared window
owner, not a page-specific timer. Hide/destruction must retire a pending barrier.
Queued completion runs after the initiating callback unwinds.

Disabling automatic trimming cancels automatic/pressure intent and resets
rearm/cooldown, but preserves ordinary allocator cleanup and unconditional idle
resize release. Re-enabling reconciles current pressure state. A resize release
also satisfies coalesced pressure work. Stop cancels pending work and releases
the existing monitor subscription without recreating a singleton during teardown.

Windows uses imported heap optimization/compaction and `EmptyWorkingSet`.
Linux uses `malloc_trim(0)` and safe file-mapping `MADV_PAGEOUT`, never destructive
`MADV_DONTNEED`; the legacy `dontneed` diagnostic choice maps to PAGEOUT. Mapping
selection retains the upstream read-only/file-backed/clean-page restrictions. Kernel
support and swap availability affect results. Backend results distinguish
completion/failure from allocator release; PAGEOUT acceptance does not prove
that resident memory fell.

`FRAME_DIAG_SKIP_MEMORY_RELEASE` suppresses actual release for lifecycle
measurement. Working-set drops, allocator trim calls, or successful backend
invocation cannot substitute for destruction/resource-ownership evidence.

## Provenance Checks

Run from the CRoundedFrame root, offline:

```text
python dev/tools/import_lifecycle_backend.py --check
python -m unittest discover -s dev/tests -p test_lifecycle_import.py
```

Both passed on 2026-10-20; the unittest run had 2 passing tests. The importer
checks exact reproducibility against the sibling reference, including source and
output manifest hashes. The manifest-only test also validates output hashes
without requiring a reference installation. Do not hand-edit generated files.

Recorded normalized UTF-8 output SHA-256 values:

```text
native_lifecycle_backend.cpp
6a5539f3582ac80d2fbe33d0f592b2a23b40025bbf3850de3cc992365d8b8243
hot_memory_trim_policy.h
fb3330cad6dd8b73c3972fc6ea8d8972b9d4d99e2e2d2720932ae8df5bbbd662
```

`dev/config/lifecycle_import.json` records the four upstream source SHA-256 values and
the explicit adaptations. Subsequent import/source changes require a fresh check.

## Native Evidence And Limits

Focused before-fix evidence: `build/release/reports/key-parity-before.txt`:
12 passed, 2 failed. Failures were the repeated-unlock signal count and valid-key
byte preservation. Password precedence, legacy proof, invalid-key rejection,
persistence failure, and lock-failure cases passed before the fix.

After the normal full incremental Windows build, the complete `RuntimePolicyTests`
suite ran on an owned non-input Windows desktop using
`dev/tools/isolated_windows_desktop.py`:

- `build/release/reports/runtime-policy-key-after.txt`: **33 passed, 0 failed,
  1 skipped**, 908 ms, Windows 10 x64, Qt 6.11.1 / MSVC 2022.
- `runtime-policy-key-after-runner.json`: exit 0; input desktop remained Default;
  no desktop switch. Scope is native-window contracts, not physical input or
  presented-frame acceptance.
- The skip was `linuxBackendReportsNoopWithoutInventingRelease`.
- Authorization fixtures used only the temporary RuntimePaths root. Environment
  overrides were restored; rewrite detection used preserved JSON bytes, not
  timestamp timing.
- Runtime coverage includes unchanged-sample completion, pressure entry/pool
  independence, disable/re-enable and cancellation, busy/frame deferral, resize
  coalescing, stale-sample clearing, shutdown, and independent sampling owners.

The tested policy and test source SHA-256 values were:

```text
ui_runtime/cpp/runtime/performance_policy.cpp
0aa80c813ff3b8da66dde346862ebb1dc093740e124a4a6c22a95e3d8a92ff41
dev/tests/runtime_policy_test.cpp
c94377a6375e85a7d17ab6990e28ad1dc2ac5380bdecc3debee1b5b6727a6056
```

No new Linux build or Linux execution of these added tests was performed in this
validation. Shared source/import checks and Windows compilation do not establish
Linux runtime parity, real memory savings, leak freedom, or full UI acceptance.
Later source changes require a rebuild and fresh evidence; these results do not
certify a later package or another executor's subsequent UI edits.
