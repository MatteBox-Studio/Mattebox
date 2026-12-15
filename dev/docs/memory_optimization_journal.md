# Memory optimization journal

## 2026-11-30: scale churn cache ordering

The real-window acceptance entry used ten 85--200 percent round trips and
natural idle with automatic memory release disabled. On one current Windows
machine, the prior project QtGui recorded 31.46 MiB private resident at 1 s,
31.35 MiB at 10 s and 20.29 MiB at 30 s, with 186, 185 and 44 tracked engines.
The cache-order candidate recorded 33.33, 24.59 and 20.75 MiB with 186, 72
and 31 engines. A repeated candidate run recorded 34.02, 26.15 and 20.65 MiB.
The candidate accelerates the existing first 10 s maintenance, not immediate
one-second retirement. These are process samples from an instrumented acceptance
entry, not the installed user process, a guaranteed upper bound or full process-tree
peak. Official QtGui in the same workflow measured 39.68 MiB at 1 and 10 s and
26.08 MiB at 30 s. Artifacts are build/scale-real-entry-{project,official,
cache-candidate,cache-repeat}.txt and may be removed by normal build cleanup.

Qt's prior decreaseCache computed its live-engine cost before deleting
cache-exclusive QFontEngineData. A candidate moves that existing deletion ahead
of the accounting, preserving Qt's original eviction algorithm, maintenance
timer and live references. Active-font pixels and eight-thread DirectWrite
demand passed, as did the selected Windows/Linux single/workspace memory and
real-entry codec contracts at frozen source
6cdc33fce60cc9ce436a8934874a5b10622e64ae3eb16a67c5779fb78aed89f0.
Two night-card appearance checks failed identically under prior and candidate
QtGui in a separate pre-existing theme configuration; they are not fixed or
certified by this work. Physical DPI, native print and the user's long-running
installed process remain separate acceptance. No forced global cache clearing
or working-set trimming was used.

## 2026-11-29: DirectWrite lazy kerning prototype, not integrated

The isolated Qt 6.11.1 prototype defers the existing DirectWrite legacy
kerning-pair table until the first kerning request, guarded by Qt's recursive
font-database mutex. It does not change the shared SDK or packaged runtime.
The first-demand eight-thread, 100-iteration-per-thread probe passed on the
prototype; that one scenario is not a general thread-safety or shutdown proof.
The initial 145-frame comparison differed only in the first frame: the auto-start
checkbox was enabled in one run and disabled during its asynchronous query in
the other. A fresh comparison waited for that existing query to complete and
all 145 PNG frames matched byte-for-byte in decoded RGB pixels. This establishes
only the tested settings-page sequence, not all text or native presentation.

In that controlled diagnostic, one-second idle HeapSummary allocated bytes were
26.07 MiB with the SDK QtGui and 19.04 MiB with the prototype; observed isolated
desktop private-resident peaks were 51.73 MiB and 45.48 MiB respectively.
These are single diagnostic runs of a QtTest executable, not installed-product
or process-tree acceptance. The prototype build disables OpenSSL while the SDK
enables it; the Windows package uses the SDK Network module and Schannel, but
module ABI and feature interactions require explicit validation. Comparing DLL
exports found no missing SDK names and 57 additions, mostly Vulkan symbols;
export presence does not establish ABI compatibility. Controlled raw artifacts
remain under build/scale-lab-20261129-085118; preserve the patch and reproduce
them through maintained project tooling before any delivery.
The tracked project candidate was subsequently rebuilt from the pinned offline
source. Its independently deployed DLL passed the same eight-thread probe and
145 controlled settings-page frames, and the isolated Windows appearance,
shared-control, single-window and workspace CTest contracts. The current-source
workspace executable passed 24 cases with three explicit diagnostics skipped.
QtGui public and private feature macros match the SDK, although the full QtBase
OpenSSL configuration does not. Qt PrintSupport references this private engine
through its exported createHFONT method; native print-path compatibility is not
yet verified. These tests do not certify the distribution or final source tree.
The candidate also passed the production-entry image codec and component library
contracts. The SDK QtNetwork Schannel plugin loaded and completed a local
loopback TLS handshake with bidirectional payload using a disposable self-signed
certificate; peer verification was deliberately disabled, so this does not
establish certificate trust, external connectivity or update-service behavior.

## 2026-11-22: Linux allocator and process-tree diagnostics

The `realTreeTabMemoryLifecycle` diagnostic uses three local directory tabs,
expanded tree rows, three switch cycles, resizing and a 35-second idle in an
owned WSL desktop. The acceptance executable includes QtTest; these figures
are not a retail or remote-network result. Linux measurements before the
product-name-aware helper filter omitted differently named product helpers and
must not be cited as full process-tree totals. The corrected `r5` run observed
70.13 MiB simultaneous USS and 40.32 MiB private-dirty peaks. Five of the six
helpers present at its peak handled directory snapshots; one handled artwork.

In the separate diagnostic `r7-compact` run, main-process allocator data at
idle reported 11.42 MiB allocated, 9.43 MiB free and 3.13 MiB keepcost. An
explicit `malloc_trim` took 13.276 ms: USS changed from 46.87 to 42.85 MiB and
private-dirty from 23.18 to 18.30 MiB. A synchronous repaint then took
20.258 ms, with USS 44.59 MiB and private-dirty 18.62 MiB. These instrumented
samples include diagnostic allocations and one observed repaint; they do not
prove a durable normal-entry reduction or meeting the requested target.
No additional GUI-thread trim is admitted from this observation.

The separate `linux-allocator-asynchrony-probe` uses an owned QtCore event
loop and synthetic glibc allocations, not the product process. Across five
high-fragmentation trials per mode, synchronous trim took a median 57.16 ms
(maximum 62.84 ms) and the largest overlapping heartbeat gap was 64.50 ms;
background trim took a median 63.10 ms (maximum 68.59 ms), with a 3.92 ms
maximum overlapping heartbeat gap and a 2.48 ms maximum GUI allocation batch.
Low-fragmentation trim medians were 0.082/0.085 ms. Background execution
reduces direct event-loop blocking in this probe, but allocator locks remain
shared; these data do not establish a nonblocking guarantee, safe detached
owner lifecycle, or real application responsiveness. Source and 20 detailed
trial records are retained as `dev/artifacts/linux-allocator-asynchrony-probe.cpp`
and `dev/artifacts/linux-allocator-asynchrony-results.json`.

The `r8` arena-max-one comparison observed 70.98 MiB USS and 41.45 MiB
private-dirty process-tree peaks, against 70.13/40.32 MiB for `r5` with its
normal allocator. The workloads and acceptance executable have comparable
scope, but do not establish a general allocator policy. No product-wide
arena setting was introduced. Full reports and source/build identities remain
under `dev/artifacts/memory-linux-tabs-20261122-r{5,6-diag,7-compact,8-arena1}`.

## 2026-11-18: MIME and WIC diagnostic boundaries

Two cold-process comparisons using the same stable synthetic directory observed
approximately 2.4 MiB additional live heap when Qt MIME lookup was prewarmed.
The matching non-prewarmed runs incurred the increase during the first tile
view. The sample is not installed-entry acceptance; raw process-tree samples
and binary fingerprints remain in build/tile-mime-20261118-b. A separate
20-name disposable Qt MIME helper took 61-87 ms and sampled 4-5.3 MiB private
resident, recorded in evidence/mime_probe_20261118.json. These figures do not
prove a net whole-process-tree saving or unchanged first-frame timing.

The Windows WIC probe used 4096x3072 synthetic TIFF, GIF and WebP inputs and a
512x512 crop. TIFF and GIF crop bytes matched the generated reference; the WebP
decoder returned failure. The GIF helper sampled roughly 13 MiB private-resident
peak. Results in evidence/wic_region_synthetic_20261118.json were collected
while probe runs overlapped, and therefore are diagnostic lower bounds rather
than isolated acceptance. Only first-frame pixels were covered; orientation,
color profiles, animation, cancellation and Linux remain unverified.

## 2026-11-18: synchronous tab manifest persistence

An opt-in `RuntimePathsTests::tabStoragePerformanceProbe` used isolated temporary
configuration, valid synthetic first-screen JSON and 30 consecutive location
read/update transactions on the Qt main thread. Two fresh Windows processes per
scenario ran on the warm local disk; an external psutil sampler recorded private
commit, working set and process write bytes while the test timed each call.
With 16 tabs the encrypted record was 141752 bytes, median 11.80–12.22 ms,
95th percentile 15.21–15.77 ms and 30 updates wrote 3.92–4.06 MiB. With 64
tabs it was 285312 bytes, median 17.55–17.91 ms, 95th percentile 19.94–23.58 ms,
and one run reached 64.50 ms; 30 updates wrote 7.89–8.17 MiB. With 256 tabs it
was 315220 bytes, median 23.14–26.03 ms, 95th percentile 29.07–33.38 ms and
30 updates wrote 9.02 MiB. Sampling observed private-commit growth of 0.76–3.37
MiB and working-set growth of 0.88–2.37 MiB across these samples. The sampler
recorded only 23–51 points per run: these are observed peaks, not rigorous
instantaneous maxima or a production-window measurement. The synchronous path
can exceed a frame budget; asynchronous owner integration must be remeasured on
the real multi-tab window, including close, cancellation and exit/reentry.

## 2026-11-17: preview session and resize investigation in progress

The current preview session was found to buffer and copy complete helper replies
and to cancel its running region when sending the next demand. The in-progress
repair streams bounded chunks into the existing mapped receiver and keeps one
running and one latest pending demand. The focused Windows contract passed its
session cases but failed BMP, TIFF and WebP region cases; this is not acceptance.
PNG backing source replacement and cancellation changes also remain unverified.
The latest focused rebuild was blocked by the existing runtime policy test's
source ownership line cap; its failure log is retained under dev/artifacts.

Historical isolated native sizing sampled an 8.05 MiB shadow CPU bitmap while
resizing and zero after exit. That run enabled automatic working-set release, so
its resident-memory drop cannot all be attributed to the bitmap. Current real
entry, same-size resident and commit measurements with automatic release disabled,
reverse-resize timing and visual checks are still required before changing its
reuse strategy. The old synthetic test entry is no longer present in current code.

## Native visible-region helper comparison - 2026-11-16

One synthetic8192x4096 Radiance RLE file (102268979 bytes) was sent to the
normal built executable's disposable shell helper. Center256x256 returned in
0.062s with3436544 bytes sampled private-resident peak; visible1024x896 in
0.156s with6840320 bytes. An old-style whole-image demand returned5792x2896 in
1.578s with130916352 bytes sampled helper private-resident peak. See
[the exact receipt](evidence/memory_20261116_synthetic_8k_helper.json).
This is one synthetic helper-only run at10ms sampling, not the user's image,
GUI/process-tree memory, interactive drag acceptance or proof of the global
memory targets. The generated96MiB fixture was retired after measurement.

This receipt originally led to a focus-tile-then-expanded-region presentation.
The real drag replay exposed its visible rectangle and duplicate sequential HDR
scan; the 2026-11-16 follow-up below supersedes that scheduler with one active
and one latest full visible crop. Native helper requests no longer start a separate
header-size process: the binary image reply already carries source dimensions.
Windows and Linux affected checks passed at source digest
74850ec7f3cae3786790e06aefed84bbd63caad159a02240a7db37afb71ce539.
Real8K drag, generic image regional decoding and installed idle attribution
are still open. The Windows Computer Use native pipe was unavailable during
this attempt; do not label the synthetic helper run as a real-window replay.

## Production baseline and native preview follow-up - 2026-11-15 evening

Native HDR/EXR region display follow-up: the existing DocumentPreview consumer
and binary helper now carry source rectangles. The initial implementation
displayed the overview, a focus tile, and then the expanded visible region; the
later real-drag correction recorded below replaces that duplicate scan path.
Source/view retirement or returning to overview releases regional detail. HDR
region scans stop after the last demanded line; EXR selects intersecting chunks.
The changed preview, EXR, real-entry, single/workspace, browser and shared-control
contracts passed on Windows and input-isolated Linux at frozen source digest
791fee215e6865a764f90e5e04f644da1c618bcbac62b2510e6453db3da55fe9.
This does not prove real8K drag latency, production memory goals or installed
idle retirement. Ordinary formats retain the previous whole-image detail path.

Native region decode foundation: FileNativeImage::previewRegion accepts a bounded
source rectangle. EXR samples only intersecting source chunks; Radiance streams
the input but produces only requested pixels. The independent alpha/gradient
and out-of-bounds regression passed with EXR, single-window and workspace
contracts on Windows and input-isolated Linux at source digest
1c96aa735931ea27ab40863a86f9a40ed5e5dc090ddd451a4bbda906601cc45d.
This API is not yet wired to ImageView, helper IPC, progressive tile receipt or
ordinary image formats; it does not yet reduce production preview memory or
prove center-first display. Installed retained-memory attribution remains open.

Follow-up validation completed on Windows and input-isolated Linux for native
adaptive HDR/EXR, binary image receipt, real-entry document preview and selected
single/workspace memory contracts, frozen digest
7e099df07c755b53dccf4fb763d58061e363e2de59362080823b2e67a339864f.
These contracts passing does not establish the user's production cold/peak/idle
targets. No installed-package reduction has been measured from this change.

Later installed PID33340 external EX2 sample: private resident34201600 bytes
(32.62MiB), private commit46821376 (44.65MiB), zero children. The user reported
33MB idle. Read-only x64 VirtualQueryEx/QueryWorkingSetEx metadata identified
two private allocation regions with10080256 and7090176 private-resident bytes;
next regions4448256 and3272704 bytes. Region size is not individual live-object
size and these must NOT yet be labelled fonts/images/leaks. Toolhelp heap walk
was bounded to20s and incomplete; no live/free conclusion can be drawn from it.

An explicitly named WPR instance CRFNativeHeap15 captured a fresh normal source
PID20444 with heap tracing enabled before launch. Decode schema was verified
with TDH: HeapAlloc is HeapHandle/AllocSize/AllocAddress, unlike the xperf text
column order. Do not use the first erroneous parser totals. Corrected capture:
567833 allocation/reallocation events, zero unmatched frees,6605152 observed
remaining requested bytes and21170 allocations. Local export symbols identify
QFontEngine::loadKerningPairs/QWindowsFontEngineDirectWrite::collectMetrics,
QImageTextureGlyphCache and image-reader stacks. Largest150 retained stack
groups include827392 kerning-table bytes,514816 glyph-cache bytes, and one
139-allocation image-read group totalling1429496 bytes. These are instrumented
cold-source results, not installed33MiB attribution or total process memory;
export symbols can be nearest symbols with displacement, not source lines.
The raw500MiB trace and resolved groups are under the owned artifact directory.
The tracing configuration was disabled again; native ETW session listing showed
no WPR heap sessions. Orphan default WPR metadata reported a stale recording
while stop reported no profiles; do not treat that metadata as live capture.

Visible-region candidate: the independent visible_demand.h/probe computes
source rectangles and physical output tiles from ImageView geometry, then sorts
the focus-containing tile first. An8192x4096 source viewed through600x900 at
DPR1.25 demands750x1125 pixels,3375000 bytes,15 tiles; independent probe verifies
exact coverage, no overlap and focus-first order. NOT integrated into production.
Required continuation: one public ImageView generation and overview owner,
DocumentPreview latest-demand cancellation, one helper job with progressive
tile receipts, bounded visible-detail ownership, source-fingerprint invalidation,
alpha/HDR mapping and zoom/pan stability. EXR must select intersecting source
chunks; Radiance/PNG sequential formats need bounded scan/index handling rather
than an unsupported claim of arbitrary parallel source access. Measure center
first-sharp and full-visible-sharp times separately. Whole-image64MiB admission
remains a known large-zoom problem until this is connected end to end.

Normal run_source.py (no acceptance/no-state flags), canonical source PID32840,
binary SHA and130 EX2 samples are in
dev/artifacts/production-baseline-20261115/normal-entry.json. At34.985s:
private resident16941056 bytes (16.16MiB), commit21200896 (20.22MiB);
observed main-process private-resident peak22564864 (21.52MiB). Helpers existed
at early samples and retired by the last sample; their memory is not included
in that main-process peak. No trimming. These values do NOT meet the goal.

Installed PID33340 was independently observed for30s: last private resident
24125440 (23.01MiB), commit30412800 (29.00MiB), no helper children. The main
window was minimized (native rectangle near -25600). This confirms retained
production memory requiring attribution; it does not disprove the user's27MB
visible-window observation or prove shadow CPU bytes from external counters.
Do not attribute its difference from source solely to entry/configuration:
matched size/state/workload and allocation evidence remain necessary.

WPR/WPA are installed; UMDH/CDB executables were not found in the SDK debugger
directory. Elevation via native cmd succeeded. Attaching HeapSnapshot to the
existing installed PID timed out; its ETL contained no heap provider events.
The failed27MiB snapshot ETL was removed after retaining event statistics and
failure logs. Future-process heap tracing was enabled for CRoundedFrame.exe,
then disabled. File-mode trace grew to3016753152 bytes and exhausted C: during
validation. Recording ended; raw heap data was losslessly gzip-compressed with
verified SHA256 to production-heap-raw.etl.gz (271634965 bytes). Temporary
compression used the existing writable shared cache and was removed after
verification. Do not repeat unbounded file-mode traces: configure a bounded
capture and disk headroom before another run. Instrumented memory is not normal
production acceptance. No root-cause allocation stack has yet been established.

The authorized ARGB4444 experiment saved2MiB source pixels at1024-square but
produced unacceptable banding and was rejected. It is NOT production policy.
One500-paint probe was about47percent slower; no persistent full conversion
copy was observed, but this is not proof of zero transient conversion cost.
RGBA16F is64bits/pixel, unlike ARGB4444 total16bits; do not conflate them.

Native HDR/EXR previews previously forced256 in DocumentPreview and used the
thumbnail helper. The new route uses the common FileImagePreview binary demand
path, preserving thumbnail<=256, alpha and HDR display mapping. EXR coordinate
arrays grow with bounded output; Radiance keeps streaming source rows. Native
failure fails closed instead of Qt full-source fallback. Initial Windows build,
EXR16pass/4fixture-skips, binary-preview3pass and DocumentPreview67pass completed;
the combined validation wrapper failed on disk exhaustion before real-entry and
memory contracts. These remaining checks and Linux evidence are pending.

## Adaptive image preview - 2026-11-15 (verification pending)

The user reproduced approximately18 to23MB title RAM after previewing
dev/assets/branding/application-source.png (1254x1254,936.72KiB compressed).
The existing FileDocumentPreview::loadSelection omitted imageSide and therefore
requested1024 unconditionally. A1024-square32-bit image is4MiB before transport
scratch, independent of the compressed file size. This is source attribution,
not a measured breakdown of that specific5MB increment.

The user authorized viewport-adaptive sampling. Initial demand now uses the
smaller physical viewport extent, at least256; ImageView reuses its existing
detail callback for image admission, resize, DPR change and wheel zoom.
Fit mode remains fit when detail replaces the raster. No new cache, worker,
timer or pixel owner. At320 logical pixels and DPR1.25 a square400px image is
640000 bytes versus4194304 bytes for1024px. This is a pixel-budget comparison,
NOT a measured production process improvement. Non-square images may request
another tier once source aspect ratio is known. Decoder source/pixel limits
remain unchanged. Resampling can differ slightly; the user approved this.

Prepared regression cases: imageDetailDemandTracksPhysicalViewportAndPreservesFit,
squareImagePreviewInitialPixelsFollowViewportDemand and the existing
imagePreviewUsesBoundedWorkerAndSiblingSelection. Interaction/resource/source
ownership static checks passed. Runtime build, Windows/Linux behavior and real
run.cmd memory replay remain pending; another session owns the shared build.
Do not report the change as delivered or the overall memory targets as met.

## Status correction - 2026-11-15

This correction supersedes conflicting historical claims in
dev/docs/window_migration_matrix.md, especially its PageRevealOverlay and
13 MiB source-entry paragraphs near lines 4987-5030. The matrix now links this correction before its historical results. Historical
paragraphs are evidence of experiments, not proof of the current production
target. This journal is permanent project documentation, not disposable build
or acceptance output.

## Required final acceptance

- Use run.cmd -> build/CRoundedFrame.exe, with production initialization and
  restored real configuration. Preserve window shadows, animations and visuals.
- Desired cold private working set below 14 MiB; full-workflow peak below
  24 MiB; natural idle 14-16 MiB. These requirements are NOT achieved.
- Include browser tree/details/tiles, three tabs, text/image previews,
  settings/about/component pages, Items transition, window resize and
  minimize/restore. Record physical size, DPR, scale and configuration.
- Record private working set AND private commit separately. Title RAM is
  not private commit. Include helper processes in workload attribution.
- No forced working-set/global-cache clearing as optimization evidence.

## Invalid comparisons and measurement traps

- CRoundedFrameAcceptance uses a temporary user root. Acceptance switches
  skip parts of production startup. Even --acceptance-live currently has
  these differences. Its approximately 13 MiB result is NOT a run.cmd result.
- Normal and acceptance executables are separate targets. Do not add QtTest
  overhead to production merely to make the executables look alike.
- The default python here is 32-bit Python310-32. Earlier psutil USS/manual
  QueryWorkingSet parsing returned misleading approximately 2 MiB values.
  Use PROCESS_MEMORY_COUNTERS_EX2.PrivateWorkingSetSize or the established
  native process-statistics backend; verify structure/pointer widths.
- Summed nominal Qt font-engine costs can count multi-engine wrappers and
  their primary engines twice. They are NOT measured attributable heap bytes.
- An installed runtime can coexist with source. Identify exact PID/path;
  never infer that source startup forwarded to the installed process.
- Always recheck liveness: the user may have closed the source window.

## Current implementation and rejected routes

- PageReveal: the custom sibling overlay experiment caused black-line,
  discontinuous zoom and backing-store bleed regressions. It was reverted
  to the QGraphicsOpacityEffect route. Do NOT repeat that experiment based
  on old matrix claims that its pixel subsets proved full visual correctness.
- NavigationSplitter's visible divider is required. Removing its paint is
  NOT a fix for a line on the right edge during a transition.
- Theme::fontF now retains system hinting rather than PreferNoHinting.
  This was explicitly authorized as an experiment. Preview Ctrl-wheel
  remains independent; actual production memory savings are NOT measured.
- Native shadow bitmaps remain 32-bit layered-window DIBs. Symmetric corner
  generation does not by itself remove the native full-size upload surface.
  No final cold/restore memory reduction is certified for this owner.
- TitleStatus clears its visible sample when the monitor has no active
  demand; minimize/restore can show RAM -- MB pending a new sample. This
  explains the placeholder, NOT the actual increase reported by the user.

## Existing evidence worth preserving, not relabeling

Selected original stage counters and source-log SHA256 values are preserved in
[the permanent diagnostic dataset](evidence/memory_20261115_isolated_diagnostics.json).
These remain historical isolated diagnostics even after their raw build logs
are cleaned. The dataset does not turn them into production acceptance.

- build/browser-page-resize-report.txt and
  build/combined-page-resize-report.txt: isolated workflow diagnostics,
  useful for allocation-stage comparisons ONLY, not production acceptance.
- build/native-resize-memory-report.txt: synthetic native sizing diagnostics;
  physical SetWindowPos sizes differ from QWidget logical sizes at DPR 1.25.
- Last focused Windows validation passed with source digest
  6e2ce1337d237c340d895ce04465d5fba76789f823414e191377b07a8e55cf55:
  AppearanceTests::navigationResizeTargetPaintsDividerWithoutShrinkingItsGrabArea;
  DocumentPreviewTests::placeholderAndLoadingUseBodyFontAndPreviewWheelZoom;
  DocumentPreviewTests::richDocumentPreviewRespectsThemeAndWheelZoom.
  This is behavioral evidence, NOT memory acceptance or Linux parity.
- User reports real cold 18-19 MiB, restore 21 MiB, heavier churn around
  30 MiB with approximately 24 MiB retained. Do not substitute isolated
  13 MiB idle numbers for reproducing this workload.

## Remaining work

1. Revalidate live source and coordinate any active shared acceptance before edits.
2. Keep invalidated results explicitly marked; retain historical provenance.
3. Make automated workload traverse actual production initialization and
   configuration, or drive the unmodified production process externally.
   Ensure deterministic state and account for automation overhead separately.
4. Attribute restore/churn deltas to live shadow DIB/upload, Qt backing store,
   font engines, previews, model/query retention and heap committed/free space.
   Prefer allocation-stack evidence over estimated cache totals.
5. Each trial needs a unique output directory/log. validate_frame currently
   shares windows-build.log; concurrent runs overwrite failure evidence.

The Computer Use helper currently fails with native pipe unavailable. This
blocks that UI-driving route, not source/resource investigation. Do not claim
that full interactive production replay has run.

At the time of this entry another session owned title_tab_bar/folder_tabs and
filter/sidebar/memory acceptance. This is historical coordination context, not
a permanent freeze. The optimization goal was subsequently paused by the user.


## 2026-11-16: installed owners and image-region lifecycle

- Installed PID 33340, executable SHA256 e69d07ee497566a49c9a925e440a66eb5bfe4b4de91ba284301750a6ad0fc442: a read-only, stable snapshot of matching release `.text`/`.data` counters found zero thumbnail entries, zero mapped thumbnail/page-reveal/image-preview bytes and zero CPU shadow bytes. Icon raster cache was 254 KiB. [Counter evidence](evidence/memory_20261116_installed_owner_counters.json). This snapshot cannot attribute the remaining private memory; it does not prove the source cache fix solves installed idle. A subsequent read attempt failed with Windows error 299 and must not be treated as a fresh snapshot.
- Prepared thumbnail ownership formerly associated the worker owner with cached pixels even when the budget owner differed; release could therefore leave the presentation allocation retained. In the focused Windows test, loading 6,316,032 cache bytes raised private resident memory from 3.04 to 9.07 MiB; release reduced cache bytes to 526,336 and private resident memory to 3.74 MiB. These are isolated test measurements, not production acceptance. Lease generation and destruction retirement prevent stale results from recreating a retired allocation. Windows and input-isolated Linux affected contracts passed at frozen source f00d82810d945a5dfd6a7e133cee9209279d8500292cc43dc83b93dc02c9a082.
- Native HDR/EXR previews now request focus then an expanded visible region, retain the current completed region while moving, and retain at most one previous region within a 4 MiB limit. The scheduler bounds pending requests and cancels on retirement. A synthetic 8K helper comparison is recorded in [helper evidence](evidence/memory_20261116_synthetic_8k_helper.json); it is not an interactive GUI or production-process peak. Ordinary image codecs do not yet use this regional path.
- A cloned installed runtime without its launcher and without tracing measured a lower cold value, but omitted normal launcher initialization and cannot establish a production baseline. Elevated heap tracing was cancelled; Computer Use native pipe was unavailable. No real interactive pan/churn/idle acceptance was established by these checks. The live installed process must remain undisturbed, and its unresolved private-memory owners need direct attribution before a production idle claim.


### Installed counter reread and diagnostic bitness

A subsequent read-only snapshot of installed PID 33340 using the 64-bit
Python runtime again found zero prepared/presentation thumbnails, zero mapped
thumbnail/page-reveal/image-preview bytes, zero CPU shadow bytes, and 254 KiB
of icon raster cache. The earlier Windows error 299 came from running the
64-bit target reader under the default 32-bit Python, not evidence of process
exit or a changed cache state. Use the 64-bit interpreter explicitly for this
reader; it checks the executable hash and release section identity. The process
had approximately 46.0 MiB private commit at this observation. This is not
private resident memory and these counters do not explain its remainder.


### Historical heap capture extraction limit

The retained production-heap-raw.etl.gz contains a 3,016,753,152-byte ETL;
the system drive had only about 2.55 GB free. A guarded extraction into an
NTFS-compressed disposable directory stopped when free space reached 1 GiB.
Only the newly created partial ETL was removed, restoring free space to about
2.55 GB; the original compressed capture is intact. The trace was not parsed
and does not yet provide installed-process allocation attribution. A future
extraction needs sufficient verified private local space or a streaming ETL
reader; do not repeat an unbounded extraction or use shared storage for
potentially sensitive trace contents without an appropriate privacy review.


### Installed search and shell cache counters

A read-only x64 snapshot of installed PID 33340, using the same verified
release executable hash and byte-identical `.text`/`.data` map, found the
search result registry's retained cache uninitialized/empty (zero entries and
zero maximum/cost), and shell command inventory holding 8 entries with a
nominal serialized cost of 33,916 bytes against its 1 MiB budget. See
[evidence](evidence/memory_20261116_installed_query_counters.json). QCache
cost is not actual heap usage; QVariant metadata can cost more than its JSON
size. These counters exclude retained search results as the current source of
the installed process's large residual, but cannot establish the exact heap
cost of the shell inventory or explain the residual private memory.


### Historical trace sparse and prefix investigation

A full streaming survey of the compressed historical ETL verified its SHA256
as ea007b6d0701decdb5262fae468a526ea5b616036f8b4b467117ef1e820e5037.
None of its 64 KiB blocks were entirely zero, so a sparse-file extraction
would not reduce the required 3,016,753,152 bytes. A 32 MiB NTFS-compressed
sample occupied 33,509,376 bytes, also insufficient for the available disk.
A guarded 256 MiB prefix opened with xperf only when lost events were
explicitly allowed; it reported 17 lost buffers and no attributable process
identity in the heap view. The prefix therefore cannot establish this user's
installed-process live allocations. Both temporary samples were removed and
the original gzip retained; no new trace was recorded.


### Pending tab preparation callback cycle

The FileBrowser tab preparation pump held itself by shared_ptr while pending
directory callbacks could be destroyed on browser close, leaving a cycle with
the captured completion and preparation state.
FolderTabsTests::closingBrowserRetiresPendingTabPreparation failed before the
fix because the captured lifetime token remained live after window destruction.
Replacing the pump's self-reference with a weak_ptr made this test and the
existing repeated shared-admission test pass; selected Windows and Linux
single/workspace memory checks passed at source digest
7bf5494173a2510367474f3da9bdccc5cf0d2abf3b4396d3c999488b7d4fa86c.
This demonstrates a cancellation leak, not the byte size retained in the
installed process and not achievement of the production memory targets.


### Real source cold remeasurement after tab-cycle fix

Normal run_source.py launched the canonical build/CRoundedFrame.exe without
acceptance flags or cache clearing. At 34.83 seconds the main process had
16,199,680 bytes (15.45 MiB) private resident and 20,414,464 bytes (19.47 MiB)
private commit; its sampled private-resident peak was 22,544,384 bytes
(21.50 MiB). Early helper processes were not included in that main-process
peak. The exact binary hash, process identity and sample endpoints are in
[evidence](evidence/memory_20261116_source_cold_after_tab_cycle.json). The
owned source process was closed after sampling; the installed process was not
changed. This cold-only run did not open tabs or exercise the leak, and cannot
quantify its savings or prove any multi-page peak/idle target.


### Normal source cold process-tree measurement

The normal source launcher was sampled with main and recursive child private
resident bytes, without cache clearing or acceptance flags. One cold run
peaked at 40,439,808 bytes (38.57 MiB) summed across observed processes at
0.531 seconds: main 18,432,000 bytes and five helpers. A separate eight-second
role-identification run peaked at 35,717,120 bytes (34.06 MiB), with main
23,842,816 bytes, three --file-shell-artwork-host children and one
--file-shell-host child. All children had exited by its last sample. See
[evidence](evidence/memory_20261116_source_process_tree.json). This identifies
startup helper concurrency as a substantial process-tree peak; 250 ms sampling
and sequential process reads can miss peaks, and this is not installed idle
attribution or the full page/tab/preview workflow. Reducing helper concurrency
requires proving artwork readiness, timeout, cancellation and UI latency, not
just lowering a thread count. Both owned test processes were closed.


### Startup helper role and lifetime limits

The role-identification run observed three artwork-host processes and one
shell-host process at overlapping times; the former were last seen by 1.391
seconds and the latter by 0.547 seconds. Their sampled individual peak private
residencies were approximately 1.98, 3.61, 1.98 and 6.55 MiB respectively.
See [sample evidence](evidence/memory_20261116_helper_lifetimes.json).
The --file-shell-artwork-host executable also handles directory snapshots and
searches through separate local/network pools; its process flag alone cannot
identify the operation. SystemFileIcons has its own two-worker pool, and
FileOperations eagerly starts creation-type discovery on construction. Neither
the specific requests nor their critical-path latency have yet been attributed.
Do not serialize the pools or defer creation discovery based solely on these
process names: directory isolation and first-menu readiness need preservation.


### Artwork batch duplicate-key finding

SystemFileIcons::preparePresentation currently deduplicates paths, while
category() maps ordinary file associations to a shared type:<suffix> cache
key. A directory with several ordinary files of the same extension can thus
submit multiple rows for the same shared artwork key in a single helper batch.
The existing entry also compares and persists a per-file modification stamp
even for type-wide association icons. Windows type artwork uses the registered
extension association and Linux uses MatchExtension; item/application artwork
remains path-specific. A safe repair must coalesce by semantic key, retain the
largest requested physical side, distinguish per-item content changes, update
type stamp/persisted cache compatibility, and keep completion/invalidations
correct. The current evidence is source inspection, not a measurement of the
installed process or proof this is the observed startup helper peak.


### Shared type-artwork admission

SystemFileIcons now normalizes type-wide modification stamps consistently
with its existing single-item request and coalesces duplicate type keys within
one presentation batch, retaining the largest admitted side. Item and
application keys retain their own stamps. Selected Windows/Linux checks and
single/workspace contracts passed at frozen source
0b9b9cce29a68b0fad37c59e6e4e213c256f4c25b85697e7a2db64c483d2e793.
One uncontrolled normal source cold sample after the change had 29,634,560
bytes (28.26 MiB) process-tree private-resident peak and 16,707,584 bytes
(15.93 MiB) main private resident at 7.78 seconds; see
[evidence](evidence/memory_20261116_after_type_artwork.json). Different cache
and scheduling state prevent claiming causal savings from comparing single
runs; 250 ms sequential samples can miss peaks. Installed idle and full
page/tab/preview churn remain unmeasured and unsolved.


### Preview binary transport duplication

Source inspection shows the imagePreview helper creates its decoded QImage
and then a full-size QByteArray binary reply in FileImagePreview::inHelper.
FileShellCommands::call accumulates the complete reply in a QByteArray in the
parent; FileImagePreview::fromReply allocates a mapped raster and copies every
row into it. At 4096 x 4096 ARGB32 each complete pixel surface is 64 MiB,
before metadata and process overhead. These buffers exist in different
processes and lifetimes can overlap; this is a structural upper-cost finding,
not a measured 192 MiB allocation or proof of installed idle retention.
A streaming parent receiver could validate the existing 20-byte header and
copy bounded chunks directly to the mapped raster, retiring it on malformed
frames, timeout, cancellation or helper failure; helper-side full reply would
remain until separately addressed. Real process-tree peak, partial/trailing
frames, source dimensions, alpha, cancellation, EXR/HDR regions, normal image
formats and first-frame latency must be checked before claiming an improvement.


### Streaming preview reply and motion progress

The parent imagePreview receiver now validates the existing 20-byte header
and copies at most 16 KiB at a time directly into one mapped final raster.
Incomplete, excess and invalid replies fail closed and release that mapping;
the helper still constructs its full reply. This removes the parent's full
reply QByteArray, but no real process-tree byte saving has yet been measured.
Native preview keeps the initial focus-first request; later movement queues the
latest whole visible/prefetched region and permits the current one to finish,
so repeated motion cannot continually replace the viewport work with center
tiles. The existing per-consumer and global lane limits remain. The focused
fragmented/malformed protocol, continuous motion and native region tests plus
selected Windows and input-isolated Linux image/single/workspace contracts
passed at source digest e2f41418d35ac9838ffb09ce70c9f32f0ad3fa5d0af6d9ffd91930fba5e6aff4.
A prior test failure exposed EOF handling and was fixed before this pass.
Actual 8K GUI pan latency and process-tree peak/idle remain unverified.

### Correction: acceptance-live startup differences

Current main.cpp confirms --acceptance-live uses a temporary user root and
skips desktop integration and desktop-identity registration, but it still
initializes the update controller and restores navigation. Plain --acceptance
skips additional startup work. Earlier statements grouping both variants as
skipping the update controller were wrong. The exact original 13 MiB window's
flags and same-state configuration have not been established; the measured
difference to the user's source or installed window is still unattributed.


### Installed idle and allocator-settlement attribution

The installed configuration inspected on 2026-11-16 contains
`performance/autoTrimMemory=false`. Before this repair that one setting disabled
both optional working-set release and ordinary page/child allocator settlement.
PerformancePolicy now keeps ordinary post-paint `HeapOptimizeResources`
compaction independent while the setting still disables background sampling,
pressure response and `EmptyWorkingSet`. This is a shared-owner lifetime fix,
not a setting rewrite, timer, forced cache clear or acceptance shortcut.

The measured effect is small: the current page-only single-window workflow with
Settings, About, every Component Library category, Items warp and Files return
measured 14.35 MiB first Files, 22.03 MiB after page churn and 20.10 MiB after
32 seconds with automatic release still disabled. The prior comparable idle was
about 20.32 MiB. After page retirement the evidence still contains five
roughly 0.4-0.5 MiB allocations plus one 1 MiB allocation, retained 33 px font
engines and about 11.9 MiB busy heap in the broader workflow. Font-cache
ablation previously removed about 3.8 MiB, but global QFontCache clearing is
diagnostic-only and prohibited as a product repair. Do not report the allocator
switch separation as the 32-to-15 MiB solution.

The already-running installed PID reported about 46.9 MiB Private Bytes while
its UI used a private-resident metric near 32 MiB; these counters are not
interchangeable. WPR HeapSnapshot is installed, but Windows rejected snapshot
configuration for that PID with `0xd0000061`. The attempt ended without an
active recording. The original 13 MiB window remains an unproven, unmatched
entry/configuration sample rather than a production baseline.

Follow-up native-region measurement corrected a DPI hypothesis before any
code change: 990 x 704 logical pixels already becomes about 1236 x 880 physical
pixels at the host's 125 percent scale in both entries. The production and test
manifests have the same DPI content. Current production-entry custom chrome
measured 16.26 MiB private resident at that client size, while the workspace
fixture measured 14.35 MiB first Files. The remaining roughly 1.9 MiB entry
difference is therefore attributed to owners omitted by the fixture (runtime
log, single-instance channel, application window policy, update controller and
startup restoration), not to a lower-DPI test surface. The two approximately
4.35 and 4.19 MiB committed private allocations are still area-level window
costs, but they occur in the real entry too.


### Native regions and raster-owner correction

Read-only region sampling of the long-running installed PID 33340 measured
40.85 MiB private commit and 27.01 MiB grouped private-resident pages. Its
largest resident allocation bases were 9.28, 5.48, 4.24, 2.38 and 1.20 MiB.
A current real source `--no-state` cold process measured 15.65 MiB private
commit and 16.85 MiB grouped private-resident pages, with largest bases 4.24,
3.89, 1.85 and 1.09 MiB. The installed process therefore has genuinely large
extra allocation regions; this is not explained by sub-megabyte service
owners. Region shape alone does not identify their allocator or resource
owner. The earlier matching installed-owner counter snapshot reported zero
mapped thumbnail, page-reveal and image-preview bytes and zero CPU shadow
bytes, so the installed 13.84/7.98 MiB committed regions must not be labelled
preview mappings without allocation stacks.

WorkspaceMemoryTests and the real-entry host evidence now record all three
MappedRaster domains. A one-cycle all-page run measured 13.78 MiB private
resident after cold worker expiry, 21.87 MiB after page traversal and 19.74
MiB after a 32-second natural idle. Active heap rose from 5.03 to 9.29 MiB;
estimated font engines rose from 2.34 to 3.93 MiB. Image-preview and page-reveal
mappings were zero at page and idle checkpoints. The focused native HDR
zoom/fold test now requires ImagePreview mapped bytes to rise while detail is
visible and return exactly to the initial value after shared-owner retirement.

The Windows shadow CPU DIB already returns to the shared workspace after
synchronous `UpdateLayeredWindow` and resets as soon as no opening/hiding fade
or live resize needs it. The opening fade is 160 ms; the first one-second page
checkpoint records zero shadow CPU bytes. A historical 32-second sample was
the next observation point, not a 32-second shadow-retirement delay. Do not add
a timer or duplicate shadow owner for this path.

### Historical 13 MiB and page-cache attribution correction

The raw 13.50 MiB samples are in `memory-038/source-cold-idle` and belong to
`HostAcceptance::sourceColdEntryAfterNaturalIdle`, whose logged client was
989 x 704 and whose command line used the acceptance entry. They are not a
same-entry, same-size measurement of the current 1236 x 880 production window.
The current real production entry at that larger client measures about 16.8
MiB private resident; shrinking it to about 1050 x 650 measured about 14.8 MiB.
Do not cite the 13.50 MiB acceptance sample as a production-entry regression
baseline without matching client pixels, entry integrations and source hash.

A page-only cache ablation after 32 seconds measured 19.98 MiB private resident
and 9.29 MiB live heap. Clearing QPixmapCache changed neither value. The
diagnostic-only QFontCache clear reduced them to 17.64 and 6.40 MiB,
respectively. The approximately 2.4 MiB resident / 2.9 MiB heap tail is thus
owned by Qt font engines; stock Qt 6.11 has a hard-coded 4 MiB minimum font
cache cost and does not naturally evict this below that floor. Global cache
clearing remains diagnostic-only because it affects every live window and can
cause cold glyph recreation. The remaining live-heap delta versus cold is
about 1.37 MiB, while outgoing page widget trees are already destroyed.
## 2026-11-16 installed tail, native preview motion, and starfield ownership

- A read-only x64 `VirtualQuery` plus private-working-set sample of the user-owned
  installed PID 33340 measured 27.97 MiB private resident and 40.89 MiB private
  committed. Its largest resident allocation groups were 9.54, 5.85, 4.25 and
  4.00 MiB. The latter pair matches the visible main backing store and the
  Windows layered-shadow surface; the first pair is the old binary's retained
  heap/high-water storage. That process started from the 2026-11-15 installed
  binary and does not contain the current ordinary `HeapOptimizeResources`
  lifecycle settlement. This explains why the installed process cannot validate
  the current source repair, but does not dismiss its measured high tail.
- The current production-entry page workflow measured 17.75 MiB private working
  set / 4.77 MiB allocated heap cold and 26.27 / 14.74 MiB after all pages,
  three tree tabs, text/image preview, mode churn and preview retirement. Font
  engines rose from 24 / an estimated 3.25 MiB to 56 / 10.09 MiB. Preview mapped
  rasters and the CPU shadow bitmap were zero at settlement. The remaining tail
  is therefore not a hidden preview image or retained page widget tree. Global
  `QFontCache::clear()` remains diagnostic-only and prohibited in production.
- Native HDR/EXR viewport demand no longer performs a 256-pixel focus decode and
  then rereads the source for the full visible crop. One in-flight crop may
  finish, pending movement coalesces to one latest crop, and generation checks
  reject stale presentation. This removes the visible center-detail rectangle,
  duplicate sequential HDR scans and cancel/restart starvation while retaining
  bounded one-active/one-pending demand and retirement.
- The first attempted stale-underlay repair incorrectly made the root-sized
  `StarfieldWidget` fill its entire surface black. That hid the title bar and
  navigation while their input remained live. The corrected ownership keeps
  the root overlay transparent except for stars and makes the existing
  `itemsStarfieldPageBackground` own an opaque black `QPalette::Window` fill.
  Thus the central viewport cannot retain the previous browser frame, while
  chrome remains visible and no additional full-window raster is introduced.

The current full source-page workflow then measured 26.60 MiB private resident
and 14.83 MiB allocated heap immediately after page, tab, text/image preview and
mode churn. After a diagnostic 32-second natural idle it measured 21.28 MiB and
11.02 MiB respectively. The 32 seconds is an observation interval, not a product
delay: ordinary page settlement is immediate and the existing monitor heartbeat
performs a second allocator optimization after late Qt cache retirement. Windows
still reported 19.94 MiB heap committed after that optimization, so allocator
high-water retention and the 11.02 MiB of live owners remain open; this result
does not satisfy the 15-16 MiB idle target.

## 2026-11-17 live shadow workspace diagnostic

An isolated native QWindow diagnostic with no PerformancePolicy or working-set
release exercised 81 outward and reverse sizing steps at DPR 1.25. Before the
capacity-admission correction, it observed 40 DIB handle changes, 9,080,400
live DIB bytes at the largest step, and private resident 4,902,912 -> 13,029,376
bytes. After checking actual raster size before applying growth allowance, one
run observed 2 handle changes, 8,616,200 DIB bytes and private resident
4,894,720 -> 12,767,232 bytes. The DIB retired to zero and private resident
returned to 4,907,008 bytes after the sizing loop exited. The after-run log is
`dev/artifacts/acceptance/windows-ShadowCacheTests-test.txt`; the before values
are a diagnostic receipt and the named file was subsequently overwritten.
These are sample points, not a continuously sampled process peak. One p95 was
45.56 ms before and 54.33 ms after; a single run cannot establish a cadence
improvement or regression. The shared source changed during validation, so the
run is not frozen-source acceptance or a real production-window measurement.

The full 32-bit workspace is needed by the current layered-window submission;
the shared controller fills its center as well as its edges to avoid exposing
unpainted rectangles during geometry synchronization. The committed Windows
layer and Qt backing store are separate costs. Releasing the workspace on every
frame would trade the live allocation for repeated allocation and processing;
cutting it into separate windows or changing its center would change the native
presentation route and is not an established visual-equivalent optimization.
Further reduction needs a measured candidate with exact pixel, native sizing,
reverse-movement and multi-window evidence; neither global working-set trimming
nor a change to the authored shadow is acceptance evidence.

## 2026-11-18 tree and tab recheck after snapshot rebinding

An isolated Windows `--acceptance-live` run used the source window's current
size, three existing directories, five tree/tab/view cycles and a 15-second
observation interval. The private resident samples were 17.60 MiB after opening
the three directories, 22.29 MiB after five cycles, and 20.78 MiB at the final
idle sample. Private commit at idle was 25.42 MiB. The trace is
`dev/docs/evidence/tree_tabs_20261118_after_snapshot_rebind.txt`. The test uses
a temporary user root and is not installed-entry or native-input acceptance;
the interval is a measurement, not a product delay. This does not meet the
requested stable memory level. The snapshot rebinding repair addresses repeated
captures and old model retirement, not the remaining MIME and font-cache costs.
In a separate one-cycle allocation diagnostic, the font-engine inventory stayed
at 24 from tree entry through the five-second idle sample, while allocated
heap rose approximately 6.74 to 9.58 MiB on first entering tiles. Therefore
that specific growth cannot be attributed to newly created font engines. The
diagnostic trace is `dev/docs/evidence/tree_tabs_allocation_20261118_after_snapshot_rebind.txt`;
its instrumentation and shorter workload make it separate from the five-cycle
measurement above.

## 2026-11-18 isolated DirectComposition shadow feasibility

`dev/tools/dcomp_device_probe.py` creates a hidden, noninteractive HWND and nine
DirectComposition surfaces including the center. It detects the project shadow
PNG's 49-pixel source border, uploads premultiplied pixels and commits nearest-
neighbor transforms for two synthetic sizes. In two x64 Python/Pillow runs,
after source loading and device creation, private working set rose about
8.5 MiB by the first commit; this excludes the additional device cost. The
current native sizing diagnostic observed roughly 8.2 MiB for its full DIB.
These are different fixtures: Python, Pillow lazy initialization, driver
allocations, pixel geometry and staging costs have not been isolated. The
hidden window supplies no pixel comparison, and Adapter3 video-memory accounting
was unavailable. DWM and GPU memory are not established. Do not claim either
savings or equivalence; further implementation is deferred until a comparable
native, whole-system pixel and memory experiment is justified.


## Installed cross-volume move, cancellation and process memory (2026-11-19)

The installed Windows process logged move id 6 from C:/project/CRoundedFrame to A:/ without a final receipt. A hidden native OperationStatusWindow reported cancelling at 66 percent, and one pooled thread remained CPU-active. These observations do not identify which transfer owned the window or thread; the user states the interrupted move concerned a different item. Do not attribute that cancellation to id 6 without independent evidence. An owned 25,740-empty-file C-to-A IFileOperation probe without undo recording peaked at 81.96 MiB sampled private resident; that is the isolated Shell process, not a whole-application peak. Two separate owned-desktop cancellation probes closed the native progress window at 66 percent, one without callbacks and one with equivalent per-item pathname callbacks; both returned cancellation. They do not reproduce the installed hang or establish the effects of system undo, locked project files, or concurrent user workloads. Do not conclude that the installed issue is fixed or that a helper would reduce whole-process peak memory. Files were present in both the C: and A: project directories at inspection; their history and completeness before inspection are not established: 5,438 remaining files were copied without overwrite and verified by SHA-256, empty directories were restored, and the original source files were preserved. Three pre-existing test-artifact junctions were recreated with their original targets, which remain unavailable; the original junctions were preserved. An owned dangling-junction cross-volume Shell probe returned ERROR_NOT_SAME_DEVICE with a partial target. The installed progress window named exr, matching one of those junctions, but its exact in-flight pathname was not established.

The production `NativeFileOperations` implementation was then exercised on an owned Windows desktop with 25,740 empty files, one held-open source file, cross-volume C-to-A movement and a close request at 66 percent. It returned cancelled; a separate 200 ms sampler recorded 63.24 MiB peak private resident, 67.20 MiB peak private commit, and approximately 11.30/15.78 MiB immediately before the test process exited. The probe disabled native undo recording and did not reproduce the installed hang. Sampling misses peaks between intervals and the final sample occurs during test cleanup, not a stable application idle checkpoint.

A further owned-desktop production-adapter probe added a dangling `exr` junction to the 25,740-file tree. The Shell delivered a failure for that junction, but closing its progress window at 66 percent still returned cancelled. Native undo recording was disabled to avoid changing the user's real Shell undo history. This narrows the installed case but does not prove its trigger.

The owned 66-percent cross-volume copy probe exposed an early directory receipt followed by user cancellation; the old all-roots override incorrectly reported success. NativeFileOperations now retires unverified directory/reparse receipts and their associated output paths on incomplete jobs, retaining separately completed file receipts. The repeated copy probe reported cancelled with zero completed directory roots. These changes do not identify the separate installed operation that remained inside the Windows Shell after cancellation.

After explicit user authorization to affect the Windows Shell undo list, the same owned-desktop 25,740-file move was repeated with native undo recording enabled, one held-open file and a dangling junction. The progress window was closed at 66 percent and the production adapter returned cancelled. A separate 200 ms process sampler recorded a 65.88 MiB sampled private-resident peak and a 9.84 MiB final sample before test-process exit; these are diagnostic samples, not whole-application acceptance. The installed user process remained in its earlier pending operation: a four-second process-wide I/O sample recorded 143072 other operations and zero read/write bytes, while the hot worker stack sampled inside Windows storage code. The counters do not attribute every operation to that thread. The actual installed hang was not reproduced by the owned undo-enabled fixture.
