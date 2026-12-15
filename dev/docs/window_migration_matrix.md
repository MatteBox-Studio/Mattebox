# Window Migration Matrix

## MatteBox 交互与定时任务

UiSchedule 跟随宿主销毁。验证连续修改只提交末次预览、停止播放后帧号不变、
重试遇成功即停止、关闭窗口后没有回调。画布滚轮使用 PointerInput，
检查中键平移后的点位、对比线平移和两端旋转。主窗口由 MatteBoxMainWindow 承载。

Shared directory and Shell submenu follow-up: FileBrowser/LocalFiles reuse
DirectoryFallback, including worker-reported remote mount evidence and a new
comparison after a failed reload. FileShellCommands/AppMenu reuse the existing
submenu worker for all pending visible root branches, with bounded queued work
and foreground admission reserved. Root prewarm runs in its own existing lane.
Check Windows mapped/UNC writes, failed-reload recovery, busy prefetch, popup
retirement, stable root geometry, and the two platform memory contracts.

Full Explorer comparison and acceptance ledger: [Arke / CRF takeover
matrix](explorer_takeover_parity.md). Current shared owners reviewed:
FileManagerIntegration, FileManagerTakeover/host, FileManagerChannel, the Shell
stand-in adapter, FilesPage, ChildWindowHost and the component catalogue.
Retain the existing UI path. Remove the duplicate pre-hide tab enumeration by
reusing its complete discovery scan; incomplete samples keep the existing
retry and close still takes a fresh sample. Counts and revision stamps are
charged only to the existing eight candidates, without a worker or timer.

Field export 03:38:26 UTC (PID 11220): four requests reached the observer, all
selected one item and committed Quit. First hide was posted at 9–15 ms, but
invisibility was observed at 214–242 ms; one visible SHOW per lease arrived
15–31 ms after GUI admission. There was no registered entry receipt for these
requests. File selection and final close already succeed. An isolated fixture
with a window in another process returned E_ACCESSDENIED for DWMWA_CLOAK; do
not use it for Explorer. The STA will resolve the location while the primary
prepares the existing recovery lease, rather than serializing those independent
steps. Only a current, validated request with a lease can hide Explorer; the
real view still has to confirm the path before dispatch. No new worker or timer.
This does not control frames shown before admission or guarantee that the
Explorer thread has processed the posted hide.

The dedicated Windows `--shell-folder` entry must register its selection
stand-in without waiting on a check or migration of every integration key. The
command itself supplies the validated target; the selected-file caller can be
waiting in Shell while unrelated association work runs. Keep reconciliation in
the primary runtime after claiming the browser channel. The existing
FileShellWindowAdapter and FileManagerChannel handle selection and forwarding;
no new helper or UI owner. Verify Shell verb dispatch, stand-in readiness and
launcher retirement with an isolated class key. Select delivery via the real
Shell API is a separate input-desktop probe.

Cold selection stand-in review: reuse FileShellWindowAdapter and its bootstrap
host, not a caller-specific route. An alternate parsing PIDL needs its own
hidden HWND and COM identity; otherwise Shell may associate both registrations
with one window and the view can resolve child PIDLs against the wrong folder
identity. Preserve the primary if alternate registration fails. The existing
200 ms settlement and 3 s lifetime end the bootstrap collection; revoke its
Shell registrations before the single selection delivery. At most two
temporary HWNDs and adapter objects per bootstrap, zero after retirement; live
browser registration retains its one externally owned HWND. Verify the real
Shell verb, selected-file delivery, empty expiry, and process retirement.

The packaged native launcher also needs to stay alive on the `--shell-folder`
route: the Shell caller launched it, not its Qt child. Reuse the native
launcher's readiness-event pattern with a per-launch event and an eight-second
ceiling, outside the installation lock. Both cold and forwarding runtimes
signal once the stand-in retires. Cold startup does not block its GUI while
waiting for selection. Unsupported routes signal by child exit. Ordinary
launches do not wait.

The existing folder-entry receipt includes a bounded bootstrap duration: time
to READY in the launching runtime, or time from registration to retirement in
the late-selection frame. The export fixture checks the field after actual IPC.
The extracted-package HWND probe excludes non-activating auxiliary surfaces.

Browser night background review: Surface and FieldRaster already own card and
descendant background painting; TitleTabBar samples the connected Surface.
The existing global switch cannot select one card, so Surface exposes an
instance opt-out; FilesPage opts out only its local-browser outer card. Night
uses uniform Theme::surface minus two RGB levels, day and other surfaces retain existing behavior.
Verify browser headers/rows/fades, connected tabs, both hosts and process memory.

2026-12-01 field retest, PID 2380 (export 01:12:50 UTC): the user saw CRF and
Explorer appear nearly together, then Explorer disappear. Five observer requests
each handed off one selected item and ended `window-gone`. The STA posted hide
22–99 ms after admission; the first hidden observation was 242–377 ms after
admission and preceded GUI admission in every request. Four leases counted one
visible SHOW and one additional hide post; one counted zero. The export does not
locate the SHOW relative to CRF presentation or record compositor frames. There
was no primary folder-entry receipt, observer crash or explicit restore. Do not
interpret successful takeover as no-flash, or absence of a primary receipt as
proof of the caller API. The empty-slot change's end-to-end effect on this
failure remains unproven; the field flash persists.

TitleStatus and ConsolePage use ResourceMonitor's shared display receipt.
Partial, invalid and hidden-window samples no longer replace unrelated valid
metrics. The previous TitleStatus-only empty-map fallback missed nonempty
receipts containing an unavailable RAM value. Test partial failure, recovery,
hide/reentry and explicit disable separately from raw memory-pressure receipts.

Shell menu artwork sizing: the right-click AppMenu/ActionButton and panorama
MenuList used different artwork extents, and the default Qt pixmap engine did
not upscale small provider bitmaps. Both now use Icons' shared command icon
resolver and Theme::actionIconSize; native artwork is cropped and aspect-fit
to that destination. Missing artwork leaves an empty slot instead of a fallback
glyph. Context rows reserve their icon column before late artwork arrives.
Verify blank rows and late artwork without geometry changes, and panorama pixels
at fractional DPI.

Breadcrumb and dialog review: the catalogue uses the same AppMenu and AppDialog
as production pages. AppMenu uses the shared icon slot, but authored command
rasters have different transparent margins; normalize those through RasterIcons
instead of per-command scales. Copy path precedes the system directory command.
AppDialog owns the scrim and broad shadow; its panel must not also submit a
zero-opacity SurfaceElevation sibling. Retained popups clear their alpha damage
before repainting. Verify command order, visible glyph bounds and partial scrim
repaint. The supplied screenshot shows a rectangular halo; the field compositor
sequence is not recorded.

2026-12-01 two-entry desktop replay: the registered stand-in received the file
with zero observed CabinetWClass create/show events. Direct `/n,/select`
timed out before hiding (`unused-lease`, 3010 ms). A read-only inspection of
the live ShellWindows collection showed an empty dispatch at index 0 and an
Explorer dispatch at index 1. Counting tabs previously returned Pending at the
empty slot without inspecting the real tab. Skip successful empty lookups,
retain Pending on HRESULT failure and require exactly one matching HWND. The
timeout log does not prove that this was its only cause. Neither Shell events
nor passing file selection measure compositor no-flash parity.

Reviewed shared Surface/FieldRaster, AppMenu/FileShellCommands and
AppDialog/FileArchive owners: hover highlights need the shared final alpha
quantization, saved native commands need artwork publication even before a final
context result, and the leading archive footer needs an installed 7-Zip GUI
handoff. Verify transformed glow at fractional DPI, delayed artwork without
root topology changes, primary archive form and the actual 7-Zip add dialog.

PID 10716: three successful observer handoffs each had one visible SHOW. CRF's
public visibility owner previously performed the first hide on the GUI thread
after candidate classification. Arke posts it directly from the Looking STA.
Prepare the existing recovery lease at discovery while the STA resolves the
folder. Only the STA may activate a prepared lease after its target, single-tab,
Shift, elevation and bypass checks. Preparation alone may neither hide nor show
a window. Keep the same eight leases and deadline; add one token-valued HWND
property only while hide is authorized. No new component, worker or timer.
Test cancellation of an unactivated lease and re-show/restore of an active one.

2026-12-01 field retest (PID 10716, requests 1–3): all three were admitted as
new Explorer windows, with view-based conceal requests at 58/11/13 ms and
hidden observations at 231/222/288 ms after admission. Each delivered one
selected item and ended window-gone. All three summaries counted exactly one
visible SHOW and one accepted hide post; no primary external-folder-entry was
logged. The user still observed a flash. Thus the direct-launch handoff test
verifies selection/retirement but does not establish field visual parity. These
samples don't timestamp the first displayed frame, identify the caller API, or
distinguish a queued SHOW from a compositor frame. No further timing change
or package is justified by this trace alone.

Card outline and console avatar review: Theme scales the opaque RGB 78 night
outline by the card's lightness ratio relative to the default slider position
at the same interface brightness. Surface and connected tabs share the outline.
The existing ActionButton avatar uses the accent and its contrast text color
when there is no uploaded image. Palette and avatar pixel tests cover the shared
roles; this adds no resource owner or animation.

PID 11600: each of three leased windows produced one visible SHOW and one
accepted re-hide post. This does not time the first compositor frame. Compared
Arke's Looking/Selecting and registered-event scan with the existing Shell STA,
visibility lease and browser handoff. Discovery must stop enumerating unrelated
Shell windows once the new HWND appears. Classify the actual folder first,
fallback to a provisional URL only if unavailable, and defer selection COM calls
until concealment. Keep the existing 8 candidates, single-tab/lease checks and
deadlines; no new timer, thread, registration or UI component. Verify real
direct selection handoff separately from registered-verb selection.

The authorized temporary-file `explorer.exe /n,/select` test reached new-window
admission but then retired at `protected-or-multiple-tabs` (170 ms), without a
CRF selection. This is a failure of the direct-launch test on the development
desktop, not a trace of the LAN client. The old combined result cannot identify
which check failed. An incomplete enumeration now retries until the existing
deadline; a confirmed multiple-tab or protected window is still excluded. The
Windows isolated takeover contract passed at 6efb588d5d95033a9b619e73264ebb1820f84e840f4f0528ff817458a10e365b.
Native retry skipped due to an existing folder window; the direct-launch
handoff and first visible frame remain unaccepted. No release package issued.

Archive and mapped-share review: TextInput and OptionSelect supply the optional
7z volume size and unit; FileArchive owns staged numbered output, and the existing
ArchiveProcess/FileOperations/TaskProgress chain supplies real CLI progress.
Portable update export keeps its single-file contract. LocalFiles and DirectoryFallback
cover silent remote providers alongside native notification, including recovery,
through the same reload admission. Theme owns the unified 8% night input fill and
card outline: RGB 75 at the default slider position, with the same small relative
lift as input wells. Cover shared colors, multipart output/conflict/cancel, real
encrypted progress and visible remote refresh/lifetime in affected contracts.

Compression progress review: AppDialog, TaskProgress, ActionButton and
ChildWindowHost remain the public presentation owners. The pinned CLI exposes
input size and file totals, integer percent and a current-item field; it does not
expose the GUI's exact live byte counters. Show estimated bytes/speed/ETA and
actual staging bytes; wait for the archive worker's pause acknowledgement.
Exercise dismiss-to-window, cancel while paused, completion and owner retirement.
The progress factory uses the same full-body Table Surface as the archive
browser. Its two metric groups retain their data layout, with the shared
settings text size and command row; no nested Settings card or default
application font for the metric labels. Check the actual handoff at multiple
UI scales, including the pause/cancel order and the full-body Surface.
Live progress review: the previous current-file QLabel wrapped based on each
receipt and numeric labels renegotiated grid widths. Promote UpdateCard's
existing single-line elision painter to a shared label and use it for changing
values and paths. Keep caption text stable during progress. Replay short and
long file names, changing numeric widths and the paused state in the actual
handed-off window; its frame, cells and footer must remain stationary.
At 150% scale a footer inside the scroll content fell below the viewport.
ChildWindowHost now accepts an optional footer factory and places that row
outside the scroll area with the shared page margins. Existing callers
without a footer retain their current content host.
Consecutive embedded dialogs use the catalogue's AppDialog replacement path:
prepare and show the successor before retiring the old overlay in the same
dispatch, preserving original focus. Archive form submission admits the job
and opens its progress overlay synchronously; compression remains on the
existing worker. Verify show/hide order and unchanged composited scrim pixels
through the real encrypted archive form, plus shared replacement focus.

Offline and live folder-tab review: FileBrowser/LocalFiles/WindowFolderTabs
remain the shared owners. Rebind a valid retained root before native fallback;
automatic and explicit reload receipts update the visible projection, with a
loaded-native fallback if recapture cannot represent it within budget. A lost
scroll anchor is not a reason to reject current rows. Failed child reads record
their error before reconciling the parent, and ambiguous mount failures do not
tear down the watcher. Verify cached restart, explicit refresh and external
save while the same tab stays selected. LocalFileSnapshot publishes the same
path tooltip role as the native model. Title-bar drops track the operation ID
and destination tab; external selection and tabs both dispatch the existing
result attention after the destination's first settled viewport paint.

December 1 follow-up: installed operation receipts confirm three successful
deletions (8, 7 and 1 items). The page-entry export records capture invalidation
and wrong-root reports, but does not contain a frame-by-frame casing trace.
Reuse LocalFiles' admitted directory receipt, WindowFolderTabs' retained rows,
FileBrowser's result presenter and ItemAttention's two-pulse animation as the
shared owners. A current successful read can recover a failed mutation revision;
an old receipt cannot. Page recreation and tab activation use the same retained
model commit for complete trees. Verify expanded descendants before selecting a
result anchor, and resolve identities again after projection reset or native
fallback instead of letting a scroll or a stale index consume the attention.
Acceptance covers same-tab deletion and refresh, expanded-branch copy/move,
archive output, deferred tab drops and first paint on page/tab reentry.
The expanded drop regression distinguishes a confirmed output from a Linux
desktop handoff. Thunar/Nemo/KIO dispatch has no item completion receipt;
it updates through the ordinary directory watcher and cannot itself trigger
result attention. The fixture also feeds a confirmed output to the shared
presenter on that route to check its publication and reset ordering.

PID 852 trace (2026-11-30): all three selected-file opens used the Shell
window observer; neither ZIP recorded a primary-channel folder entry. No caller
API or compositor frames are recorded. Review of the previous implementation,
FileManagerTakeover, its candidate STA, component catalogue and existing
visibility lease fixture found a gap: a native show during a blocking Shell
read or after GUI dispatch is not handled by the next candidate sample.
Subscribe to SHOW only on the admitted window's process/thread until release;
filter by exact HWND and current property token. No application-specific routing.
Test actual re-show without a subsequent Shell sample and normal restoration.
First appearance before admission remains outside the lease's scope.

Received-file incident, field PID 9644: three watcher handoffs completed and
a fourth source HWND disappeared before GUI admission. The primary log cannot
distinguish a short-lived registered launcher from a direct Explorer launch.
HEAD's FileManagerChannel and the production bootstrap already carry the actual
requests; carry bounded route and bootstrap-result tags there and record them
at primary delivery (including cold entry), rather than relying on forwarding
process stderr. This adds only fixed scalar fields per existing bounded request;
no new UI component, watcher or timer. Validate the actual exported ZIP after
channel forwarding. Field caller API and composition remain unobserved.

Generic folder verb follow-up: CRF's physical Directory/Drive and Computer
registrations, bootstrap Shell adapter and existing-window channel do not cover
callers resolving `Folder` itself. Arke registers both open and explore there.
Extend the existing reversible registration with only those two commands and
empty delegates; leave the superclass default verb alone. A dedicated launcher
argument separates this input from interactive address entry. Unsupported
namespace targets must be sent to the absolute system Explorer executable rather
than invoking the overridden shell verb again. No new widgets, timers, worker
or persistent cache. Test isolated association resolution, quoting, scope
migration, virtual fallback and restoration. Explicit explorer.exe launches
remain a different route; field caller API is unknown.

Received-file reveal, 2026-11-30: the Windows bootstrap emitted `READY\r\n`
on its stdout pipe. The launcher's LF-only equality check retired a successfully
registered stand-in. The existing readiness reader now accepts either exact line
ending and waits for a whole frame within its existing deadline. No association,
worker, timer or window policy changes. On the authorized development desktop,
`systemRevealSelectsReceivedFileBeforeBrowserCreation` registered the production
bootstrap for a temporary directory, issued SHOpenFolderAndSelectItems and
received the exact selected file through the resident channel. The passive
CabinetWClass create/show event count was zero. A separate existing-browser
probe verified actual selection and foreground. The cold fixture starts at the
launcher bootstrap, not at a third-party button or Windows verb resolution;
it does not establish which API the LAN messenger uses.

0.12 field regressions: the exported Windows log records two catalogue reads
of roughly 14 s including 6 s cleanup. FileShellCommands now consumes its
existing registered-catalogue frame before contextual prototypes complete;
the panorama retains a valid partial list on timeout and can enrich it once
on completion. Native context applicability and invocation remain separate.
WindowShadowPaint tapers the outer half of its shared Soft profile with a
zero-slope tail while preserving the inner curve and hint profile. FileBrowser
keeps one result-attention request for a live tab until its projection refreshes
after the native-directory receipt; ItemAttention uses the visible body rather
than the viewport area under the footer. SmoothScroll clamps an in-flight
programmatic reveal when that chrome shrinks the scrollbar range, instead of
starting the flash before the target comes into view. Validate timeout, shadow pixels,
actual operation receipts, navigation cancellation and both memory contracts.

2026-11-30 field export: PID 9464 confirmed presentation and successful Quit for
two new Explorer windows; the observer then exited with 0xc0000005 and no new
listener was recorded. No faulting stack or caller identity is present. Earlier
PID 10572 still followed the old immediate-restore sequence. Review of the
existing FileManagerTakeover, FileManagerIntegration and Shell event host found
that unexpected exit shared the explicit stop path without rearming observation.
The takeover, single-window memory and workspace memory contracts passed on
Windows and input-isolated Linux at frozen source
ffcc87b100b379c4c2a74724f482e8bb7890d9a75af34d2d07d40bdacdcd4629.
Evidence: dev/artifacts/explorer-observer-recovery-20261130/. The Windows
regression kills only an owned protocol-probe process, verifies replacement,
then verifies loss of registration ownership prevents a second replacement.
It does not reproduce the field access violation or measure Explorer flash.
Restore leases first, retry only while the setting is still owned, bound repeat
crashes, and seed existing windows again before admitting new candidates. Treat
null enumeration results as unavailable. Distinguish actual restore submission
from an already destroyed HWND. No new page, hook, resident worker or UI surface.

CardList row geometry: FileTable::rowContentRect excludes the last section's
bottom inset for both delegate painting and embedded command placement. Console
regression checks actual button centers before and after sorting. Night input
wells mix 35% of the card lift into the original base. The shared Theme input
fill applies 10% black to TextInput (including NumberInput) and WrappedTextInput,
no black tint to OptionSelect, and the previous 7% to unchecked indicators.
The palette regression requires a positive but smaller text field lift than
the card itself; input pixel tests distinguish text fields from selectors.
Day fill and resource lifetimes are unchanged.

Night idle input wells: ThemeAppearance retains the night base before applying
the card-only brightness lift. Theme::inputFillColor uses that base for plain
and wrapped text fields, selectors, square/circular checkboxes and file-list
selection circles. No extra raster or worker; palette regression checks card
adjustment changes the card but leaves the input fill and root unchanged.

Night card brightness defaults and resets to 10%; 100% adds 18 RGB levels. Existing preferences and the
0–100% range are preserved. TextInput, WrappedTextInput and OptionSelect reuse
Theme::inputFillColor: night idle fields use the earlier 7% black mix on the
pre-lift base; 16% over-darkened the wells after decoupling card brightness.
Day fill and the gradient alpha endpoints are unchanged.
Verify palette reset and shared input/select painting. No resource change.

Saved logical Shell leaves now use provisional static lookup only before root
admission. Previously a ready catalogue unconditionally skipped these preferences
even after a matching enabled native result. Completed and streamed native rows
use the existing common selection path; negative receipts remain authoritative.
Source-selection regression checks repeated identical selections reuse one lookup.

CardList bottom inset review: FileTable owns the single extended last row using
Surface::SettingsVerticalInset, and FileDelegate preserves the original content
and hover rectangle inside it. Ordinary rows and tables retain their sizes.
Insertion, deletion, sorting, scale and empty lists need geometry/input acceptance.
TaskProgress day selected rail darkening changes from 130 to 110; night is unchanged.

Palette reset reuses ActionButton Outline and ThemeAppearance's authored defaults.
It previews the active mode's primary color and interface brightness, plus the
night card brightness default, without altering the other mode or saved presets.
Cancel restores the opening snapshot; normal close commits via the existing owner.

TaskProgress rail review: Theme owns the new neutral progress-track role;
TaskProgress uses it for standard, Thin and selected rails. ScaleSlider retains
its existing accent track. Fill and warning colors, geometry and lifetimes are
unchanged; verify day/night rendered rails at each UI scale.
TaskProgress fill now uses a linear left-to-right brightness ramp anchored to
the full rail. Normal and warning fills keep their Theme base colors; partial
progress reveals only the corresponding portion, reaching QColor lighter(155)
at the full-rail endpoint. Verify both themes and
selected rails in FileHitTests and fractional-scale widget paint in UpdateUiTests.

Night card brightness review: existing ThemeAppearance preview/commit/cancel owns
one night-only scalar and persisted CardBrightness key. Surface, active tabs and
preview surfaces consume Theme::surface; the root brightness remains independent.
ColorPalettePopup reuses ScaleSlider inside its fixed-height brightness block,
compressing only that block for the night-only third row. No new raster or timer.
Check day isolation, cancel, preview-only rollback, persistence, both-mode popup
height and unchanged wheel/footer positions across scales before visual approval.

Night card banding: Surface and FieldRaster are the existing catalogue carrier
and shared painter. Reuse 51eb743's tiled final quantization only for translucent
night card fields. Retain the newer direct-brush sampling alignment for fallback,
day and root fields. Check dirty partitions, rendered gradient, day release and
single/workspace memory; visual preview requires approval before upload.

Night transparent card preview: ThemeAppearance owns the existing card raster;
Surface, FieldRaster and TitleTabBar reuse it. The opaque three-level comparison
is replaced by a neutral diagonal alpha ramp from 100% to 40% over the existing
root field; day mode is unchanged. User visual approval is required before upload.
Verify card/tab seams, theme transitions, scales and both memory contracts.

Page host edge fades are no longer installed in TemplateWindow or ChildWindowHost.
File-view header/footer fades remain owned by FileViewportFade and are unchanged.
ThemeAppearance::nightCardGradient is enabled; its neutral diagonal range is only
three RGB levels, so subtle presentation is intentional, not a disabled switch.
Verify both page hosts, file-view fades, themes, scroll and memory on both platforms.

Fade regression review: FileViewportFade owns both page and file bands, Surface
and Theme own their backgrounds, and PixelPaint owns the common alpha curve.
Painting a multi-layer night Surface at fractional painter opacity applies alpha
twice and darkens the composed result. Both band types now compose their themed
background once into a bounded transient image before applying the existing fade.
Verify real page and file bands, both edges, day/night, DPI and measured memory.

CardList column inset review: FileTable's shared FileHeader and FileDelegate own
header and row text placement; the catalogue's FileTable CardList is the same
public variant used by the console. Its first visible column retains the 20-unit
card-edge alignment; later columns return to the ordinary 10-unit leading inset.
Column reordering, hidden first columns, header/row alignment, day/night and scale
must be checked without changing standard table placement or creating resources.

Tree disclosure fractional-pixel alignment investigation: at DPR 1.25 a snapshot
whose top starts at logical y=33 is captured in a separate pixel grid and drawn
back at a fractional physical origin; measured sibling comparison found vertical
offset -1 physical pixel after background composition, without horizontal offset
in this controlled case. FileTree retains Qt's disclosure timing and child-band
snapshot, but paints the moving siblings using drawTree at an integral physical
pixel displacement. The viewport and edge projection share paintDisclosureAnimation.
No extra buffer or clock is allocated. The Windows 125% sibling-frame regression
requires the best horizontal and vertical offsets at expansion entry to both be zero.

Night window outline: Theme::windowOutlineColor remains the shared owner for
CornerClip and native border composition. Night alpha increases from 0.62 to 0.72
of outerOutlineColor; day and popup outlines remain unchanged. Verify actual
window edge, theme transitions, native system border and both-platform rendering.

Page-edge endpoint correction: the top band must mask the clipping boundary at
full curve strength on the first nonzero scroll pixel; scaling its opacity by
distance exposed a hard clipped glyph. Both endpoints now use the existing full
PixelPaint curve whenever overflow exists. Zero-overflow still retires bands.
Validate near-origin every pixel step, bottom reentry, theme/DPR and input.

Console perspective feasibility review (not implemented): the component catalogue
Surface owns cards, SurfaceElevation owns their sibling shadows, and EntrySlide
owns temporary non-interactive snapshot transitions. None owns interactive projective
transforms. A Qt Graphics View proxy can transform an embedded QWidget and the
Windows FeatureControlsTests::perspectiveProxyInteractionProbe exercised a button,
basic multiline input and synthetic IME commit at frozen source
164de0b34077f7d8c1878a37784a2c28cc3cafddeead67fa79c6e8faa11484e3.
This standalone probe does not establish Surface hierarchy, shadow, page scroll,
physical IME, native presentation or memory compatibility. Embedding an existing
Surface in a scene changes its parent and coordinate system, while its elevation
owner assumes a QWidget sibling and traverses scroll and navigation ancestors.
Do not enable that route on console cards until those assumptions are resolved.
The intended variant defaults off; acceptance covers hover movement, leave/disable,
basic multiline input, theme/scale, scrolling, shadow, reentry and measured
single-window/workspace memory on Windows and Linux. General complex-child input
and drag selection are outside the requested acceptance scope.

Console opt-in implementation review: Surface remains the card and elevation owner;
EntrySlide is a non-interactive transition and cannot provide pointer-following
rendering. Surface's optional graphics effect transforms the existing widget-tree
rendering without reparenting, and the existing sibling elevation remains stationary.
Mouse tracking is event-driven. Active rendering uses Qt's source pixmap; its
physical allocation is limited to 16 MiB, otherwise the untransformed source is
drawn. One effect and one idle motion animation belong to each enabled Surface;
disable and destruction retire them. Hover movement, leave, hide, scale, theme,
basic text input, scrolling, shadow and measured single/workspace memory remain
required acceptance. Arbitrary transformed child hit-testing is not promised.

Tree disclosure ghost correction: transparent Qt snapshot base alone did not
prevent FileDelegate and FileTree::drawBranches from painting the spatial Surface
field into native moving pixmaps. Both shared paths now omit background erasure
only when FileTree paints to a non-viewport snapshot device; ordinary viewport
painting retains its existing Surface background. Qt owns the same animation and
pixmaps; file chrome projection remains unchanged. Verify real intermediate
expand/collapse frames, selection, icons, header/footer and memory on both OSes.

Page fade endpoint admission now derives strength from remaining scroll distance
divided by band height, symmetrically at both endpoints. This avoids full-strength
appearance on a one-pixel overflow without an animation, timer or retained raster;
zero overflow still retires the band. Night card source comparison is enabled
for review; its no-halo neutral gradient requires separate pixel and memory gates.

Page-edge fade maximum opacity returns from 50 to 100 percent; shared curve,
header-height extent, root-background sampling and demand-only lifetime remain.

Tree disclosure base investigation: Qt's non-virtual snapshot renderer fills
its existing pixmaps with the tree's palette Base. FileTree now requests the
shared transparent item-base palette role, allowing its already-painted Surface
background to remain visible through empty snapshot pixels; Qt animation and
before/after pixmap owners are unchanged. This addresses the identified flat-base
mechanism only; actual white-flash and moving painted-row field differences need
intermediate-frame evidence on both platforms before a repair claim.

Tree snapshot correction: the proposed FileTree::drawTree override was invalid
because Qt's drawTree is non-virtual; it and its proposed test were removed.
Native disclosure white-flash remains unproven and unresolved. Do not claim the
flat palette fill was repaired without a viable shared route and frame evidence.

Page-edge bands use 50 percent maximum opacity with the same shared strong fade
curve and header-height extent; FileViewportFade's browser bands are unchanged.
Verify actual root-background composition, endpoints, scale and input.

Page edge softness correction: the page bands reuse the same PixelPaint::edgeFade
strong curve as the file bands, but the initial independent 24-unit extent made
the falloff visibly narrower. Both page edges now use Theme::headerHeight,
bounded to half the actual viewport. Page bands sample the root Theme background;
file bands continue sampling their ancestor Surface. Verify physical-pixel alpha
profiles, actual background continuity, endpoints, input and resource retirement.

Disclosure snapshot background review: last-known-good/current Qt native
QTreeView fills animation pixmaps with palette().base() before drawTree. The
existing FileTree/Surface field painter owns the actual viewport background;
FileTree::drawTree now paints that same field into the requested region before
Qt's ordinary rows, covering empty snapshot areas without changing animation,
pixmap allocation, timing or input. FileViewportFade continues using Qt's same
pixmaps. Verify expansion/collapse intermediate pixels including sparse trees,
header/footer, day/night, resize/DPR and process memory on both platforms.

Theme::secondaryTextColor is neutral gray #666666 by day and #a8a8a8 by night,
shared by CardList headers and secondary captions. This removes the prior blue
day cast and makes night text distinct from primary text. Verify contrast across
theme brightness, scale, disabled/selected states and native presentation.

Page edge fade review: component catalogue FileViewportFade owns file-view fades,
PixelPaint owns their alpha curve, Theme owns the root background and
TemplateWindow/ChildWindowHost own page scroll areas. Existing file fade assumes
QAbstractItemView header/footer and cannot be attached directly to QScrollArea;
extend that public owner with a page-host entry, not page-specific overlays.
At most two demand-created transparent bands use the existing backing store;
no-overflow creates neither. Verify endpoints, resize, theme/DPR, input,
page replacement, both hosts and measured single/workspace memory.

Night card comparison: component catalogue Surface, ThemeAppearance, FieldRaster,
TitleTabBar and existing precise-field producers were reviewed. Existing uniform
card has no source switch and old local halo is explicitly excluded. The new
source-only ThemeAppearance::nightCardGradient defaults false; true derives a
three-level broad neutral diagonal ramp in the same 48x48 surface allocation,
without sampling multicolor background or adding halo. Both modes must retain
active-tab/card connection and day pixels; both-platform raster, lifecycle and
actual process memory remain pending.

CardList last-row correction: all rows now share the same rounded Record row
paint route, including the last row; the separate square last-row fill was removed.
Horizontal extent, vertical gap, Surface clipping and standard tables remain
unchanged. Verify first/middle/last hover and selection at both themes and DPR.

ActionButton content inset derives from its actual content layout size hint and
own label font, not a hard-coded page font. Surface remains the public inset
metric owner; the existing page preserves full-card hit testing. The regression
must inspect actual child bounds after layout and across scale changes, rather
than infer padding from a design-height constant.

Disclosure inset follow-up: calculate ActionButton height from the larger of its
shared title font line and actual content-layout size hint, then add both Surface
vertical insets. Apply after all header children exist so 21-unit StatusBadge
does not consume the intended vertical padding. Console regression checks actual
caption geometry against both insets, not only a nominal button size.

Disclosure inset correction: the prior 15+2x14 design-height calculation used
nominal font pixels instead of actual line height and was effectively the old
44-unit height. ActionButton now calculates its opt-in vertical inset from the
shared title font's actual metrics plus twice the Surface inset on each scale.
Full-card input and standard ActionButton sizing remain unchanged.

Console disclosure header keeps its full-card ActionButton input area while its
design height is the shared 15-unit title size plus twice Surface::SettingsVerticalInset.
Surface owns the existing 16/14 settings inset constants; default card pixels do
not change. Verify scale, expand/collapse, hit bounds and both memory contracts.
Console spacing follow-up keeps the +2 design-unit disclosure padding inside
the ActionButton, so the top and bottom of the header still toggle the group.
The expanded table retains its own input boundary.

Update-card regression review: Surface is the single current settings-card inset
owner (16 horizontal); UpdateCard uses its existing contentLayout without an
override. The old update UI assertion hard-coded the pre-change 12-unit inset;
it now checks the actual public content margin instead. TaskProgress restores its
ellipsis default while console explicitly requests --. Verify update and console
unknown states, default track pixels, both platforms and memory contracts.

CardList last-row interaction is painted by PixelPaint::menuRowToCardEdge,
clipped by the same Surface interior while reaching its bottom contour. Other
rows keep the existing rounded row variant and vertical gap. No extra widget,
timer, retained image or worker. Verify selected and hovered last row, adjacent
rows, outlines, DPR, both themes and single/workspace measured memory.

FileTable CardList header uses the shared secondary text role; ordinary file
headers and row content remain unchanged. Verify day/night contrast, sort arrow,
scale and header boundaries without adding font or raster resources.

Console resource rails reuse TaskProgress with its opt-in Thin track (6 design
units instead of the standard 8); text, warning color, layout height and all
other consumers retain their existing behavior. No new resource, timer or cache.
Verify both tracks at multiple scales and themes, warning/unknown states and
single/workspace memory on Windows and Linux.

Field-log closing/retirement regression (2026-11-29): exported user log PID10572
request1 records observed-hidden at 294ms, GUI presented, Quit success at654ms,
then visibility restored immediately after retire. The generic retire handler
incorrectly cancelled an asynchronous native-destruction lease. Successful Quit
now marks that lease closing; ordinary request retirement cannot restore it. The
existing bounded safety timeout/owner shutdown still handles failed destruction.
The owned native fixture replays release(closed=true) then retire and asserts
the window remains hidden. This identifies a concrete post-Quit reshow route,
not proof of every compositor/provider cause. No user paths are copied here.

Affected automated acceptance: Windows takeover/runtime-policy/single-window/
workspace contracts passed at frozen source
3c11c6178307fce579b5b6d38be692614938bfc28714dfa459e70a9bdec270d8;
Linux passed those four contracts at
ebc201f8c6f9145d25bf000093eda0e2ad96300d667a84786378be736c7dd6ff.
The platform receipts therefore apply to different frozen workspaces, not a
single cross-platform source certification. They are archived independently in
dev/artifacts/explorer-closing-lease-20261129/{windows,linux}. Actual Explorer
compositor behavior, installed-binary identity and other external-entry routes
remain unverified; this closes the reproduced lease-state regression only.

Reported dual-visible takeover (2026-11-29): ShowWindowAsync success only queues
a native request; the prior concealed receipt did not prove IsWindowVisible was
false before GUI dispatch. The existing host must observe actual invisibility
before opening CRF and reissue hiding if Explorer shows itself during readiness.
Early URL admission must not wait behind full view/selection automation. Existing
visibility leases, namespace admission and failure restoration remain owners.
Arke additionally creates a temporary Shell stand-in before single-instance
forwarding; CRF currently registers only a real browser after creation. That cold
entry gap remains open, distinct from this proven async-hide ordering defect;
do not claim complete repair or native no-flash parity from isolated checks.

Automated integration acceptance passed on Windows and input-isolated Linux at
frozen source 2d0a37818ec38ef63f4818c08f03148379eb1ecf1be6cf2abca83a7db2be2a68:
takeover, runtime-policy, single-window and workspace memory contracts. Receipts
are independently archived at dev/artifacts/explorer-takeover-dual-visible-20261129/.
The visibility regression rejects visible/re-shown HWNDs and wrong lease tokens.
The bootstrap path compiled, but its real Shell lookup/selection, cold launch
process-tree costs and end-to-end dual-window presentation were not exercised by
these contracts. Thus the field-reported dual-visible behavior is NOT certified
repaired. Registered-entry versus watcher correlation and actual exported
real-entry diagnostics remain required before requesting another reproduction.
This post-run documentation update leaves accepted runtime/test inputs unchanged.

Cold-entry implementation now reuses FileShellWindowAdapter in a bounded
three-second bootstrap host before single-instance forwarding or GUI creation.
The forwarding launcher keeps that host alive; a 200 ms selection-series settle
forwards the exact selection through FileManagerChannel. It owns one hidden
stand-in HWND and the existing at-most-two registrations, retiring on exit.
Startup waits at most 1500 ms each for process and registration readiness;
failure is logged. This public-API route follows Arke's entry ordering without
copying its COM hierarchy. Native profile-folder/reveal acceptance remains open.

Interactive Surface day hover elevation is refined from 2.0 to 1.8 times idle;
default and night shadow strengths, geometry and resource ownership are unchanged.

Day shared Surface base shadow opacity is 0.14; night remains 0.40. The opt-in
interactive card day hover strength remains 2.0 times its idle strength. Verify
shadow clipping, both themes and measured process memory.

StatusBadge dot center now follows the actual text ink center using the shared
font metrics, matching the established PixelPaint::menuCheck baseline method;
compact counts and full pills share it. No new font family, cache, timer or raster.
Verify CJK, numbers, both themes, 85-200 percent and fractional DPR pixels.

Avatar status and compact StatusBadge now share statusSuccessTextColor in both
themes; the marker alias adds no separate color or resource. Verify theme changes,
avatar ring and badge contrast at normal/fractional scales.

Day shared Surface shadow base opacity is restored to 0.15; night remains 0.40.

Night shared Surface shadow base opacity increases from 0.30 to 0.40; day stays
0.20. The existing shared shadow owner, geometry and lifetime do not change.
Verify both themes, clipping and single/workspace memory on both platforms.

Day shared Surface shadow base opacity increases from 0.15 to 0.20; night stays
0.30. Existing per-surface hover strength remains multiplicative. Shadow geometry,
cache and lifecycle are unchanged; verify clipping and both memory contracts.

Day success text/compact marker uses shared Theme statusSuccessTextColor #008a45
instead of #007a3d; all StatusBadge consumers and model status text reuse it.
Night and avatar marker roles remain unchanged. Verify contrast on actual field,
theme transitions, scaling and Windows/Linux memory/appearance contracts.

Day ordinary text is refined from #030303 to #010101 through the same Theme role;
strong text remains pure black and night text remains unchanged.

Day shared Surface shadow opacity changes from 0.10 to 0.15; night remains 0.30.
All Surface elevation consumers share this role, including opt-in hover strength;
no shadow size, retained resource or lifecycle changes. Verify clipping, theme
transitions and single/workspace process memory on both platforms.

Day ordinary text uses shared Theme::dayTextColor #030303 rather than #050505;
strong text remains #000000, night values and semantic status colors are unchanged.
No resource is added. Verify text roles, day/night, contrast, scale and process
memory on Windows/Linux; raster antialiasing still blends edge pixels.

Console row deletion reuses the proxy-row ActionButton convention: plain idle
appearance with no persistent fill/outline, then the shared confirmation danger
state after the first activation. Confirmation, cancellation and keyboard paths
remain unchanged; verify both themes and scale.

Console row deletion now uses the same SmoothScroll layout transaction as
disclosure. Proxy indices still map to the source before deletion; confirmation
and row-command ownership remain unchanged. Verify sorted deletion at bottom,
scroll anchor, gradual tail release, repeated deletion and both memory contracts.

Browser/Console churn review: installed 0.12 logs on Dec 4 contain 805 invalidated
snapshot failure receipts. WindowFolderTabs now caps self-restarts at one per
capture chain, preserving the previous committed snapshot on failure. The
Console's prior show route requested This PC topology and capacity for every
drive; the shared FileVolumes owner now probes only the system drive on demand,
coalescing quick reentry. The observed resident takeover host serves Windows
Explorer integration; historical transient PIDs are not recorded by those logs.
Tree copy/paste review: FilesPage keyboard and menu commands share the existing
copy and paste actions. Same-parent nested tree copies use the selected rows'
actual parent outside the view root. Keep its destination across the Windows
posted notification for the same clipboard object; a different clipboard object,
selection, navigation or view change retires it. Mixed parents, cut and
ordinary paste keep their existing destination. Verify actual copies in both
destinations, invalidation even when the original selection returns, and memory
and helper retirement over repeated page transitions.
Preview format isolation: MarkdownView, used by both the catalogue and file
preview, keeps one text-only document. Qt's widget-level plain text import
reapplies the previous cursor character format to new text. Replace preview
payloads at the document level instead, keeping the panel's default font and
zoom. Verify Office to folder and plain text, new rich content, and reentry.
Console group alignment review: the catalogue's Surface has no separate width
policy; its existing horizontal layout owns the overview shadow inset. The
disclosure cards reuse that same inset in their layout without altering their
body or shadow painter. The existing FileTable/FileDelegate accepts Qt::FontRole
for explicit per-cell typography; the status model sets 12-unit DemiBold there,
while ordinary cells retain the shared row font. Verify real scroll-host edges,
expanded and collapsed geometry, status font and scaling on both platforms.
Row confirmation overflow review: the catalogue and Console both use FileTable,
WrapLayout and ActionButton. FileTable previously overwrote horizontal alignment
and reserved expanded width only for the label-preserving mode; reserve the
existing maximum confirmation presentation for all row-command layouts and
retain their authored horizontal alignment. Verify idle placement, every expansion
frame, cancellation, sorting, narrow viewport and multiple command siblings.
Status text review: Console and the catalogue use the same FileDelegate text
route. StatusBadge also uses native Qt text rather than a private raster. Qt
enables text antialiasing by default. Windows delegate captures at 13 physical
pixels resolved both default and vertically hinted DemiBold Chinese to Microsoft
YaHei UI Bold with visibly similar uneven strokes. The unhinted comparison had
more gradual coverage. Theme::compactLabelFont now requests no grid hinting.
Qt's native DirectWrite raster can still produce RGB subpixel coverage despite
NoSubpixelAntialias; the compact font keeps the native antialiasing strategy
instead of introducing a separate bitmap renderer. Console retains the same size
and weight via FontRole. Verify CJK ink
at multiple DPRs; physical monitor presentation remains separate.

Shared ActionButton avatar marker diameter is reduced from 16 to 13 design units;
the Theme success marker role brightens day fill while retaining night behavior.
The solid isolation ring and 45-degree placement remain shared. Verify marker
contrast, ring geometry, theme transition and fractional DPR on both platforms.
Avatar marker follow-up: component catalogue review found no separate avatar
status owner; Console uses the shared ActionButton and PixelPaint status circle.
Reduce its green fill diameter from 12 to 10 design units, keeping the two-unit
ring and 45-degree center. Verify ring and fill at day/night and fractional scale;
avatar disc, glow, layout and status color remain unchanged.
Status ripple review: the reference HTML uses a 2.6 s cycle, with a translucent
emerald disc expanding from 0.8 to 1.85 and fading by 70 percent of the cycle.
The catalogue ActivitySweep already owns the shared 1.5 s visible-consumer clock;
extend that owner with reusable circle pulse painting, rather than introduce a
second animation owner. ActionButton supplies its status geometry, and the
existing glow host paints overflow without enlarging layout or input. Verify
multiple consumers, hidden/minimized retirement, day/night, scale, status removal,
and glow/marker coexistence; compare measured window memory on both platforms.

StatusBadge day fill uses the shared success fill role with slightly lower
lightness; night fill and foreground/outline are unchanged. The profile system
caption uses the ordinary Theme text role instead of secondary text. Verify both
badge variants, day/night, contrast, scaling and measured window memory.

StatusBadge follow-up: the Console, catalogue and delegated pill already use
one painter; remove the opaque Online exception and use the same alpha for both
semantic colors. Measure and paint share the smaller font, and the shared
status dot shrinks by one unit. The December 2 CPU export contains a resource
snapshot with CPU sampling disabled, not a CPU timeline. StarfieldWidget had
an unconditional root update in addition to its overlay update; keep root
invalidation only while the rendered shade changes. This does not attribute
the reported periodic spikes or certify process CPU savings.

Final 0.12 visual follow-up: StatusBadge pill/count dots step down from 7 to 6
design units; the Console avatar and its ActionButton marker scale down together.
Console cards opt into shared Surface vertical insets and spacing (+2 design
units); overview gaps grow equally, without changing other pages. Day Surface
field delays the accent blend from 15% to 20% of the diagonal while retaining
its fully blended endpoint. The shared day card starting color uses its
established theme tint; the neutral-white mix was reverted after visual review.
Day card tint follow-up: the catalogue Surface samples and console cards share
ThemeAppearance's starting tone. Reduce the day head saturation factor from
0.45 to 0.15 at the existing HSL lightness; keep the field curve and endpoint.
Verify head lightness and reduced tint across accents and brightness settings.
The palette's shared ThemeAppearance owner supplies #499852 as the second
unsaved day preset; saved slots and the night default remain unchanged. Verify
default and persisted slots independently through PalettePresetTests.
Verify Console geometry, badge and avatar alignment,
day field pixels, and memory on both platforms.
Avatar glow review: the reference uses a tinted shadow offset below the
avatar. ActionButton reduces its avatar footprint to 64 design units and
uses the existing PixelPaint high-precision radial highlight with the
active accent and a downward offset in night mode. It keeps the existing
status ring and input owner. Check fractional-DPI glow and ring pixels.
Neon follow-up brightens the accent and moves the radial center toward the
lower edge, with room inside the avatar widget for the visible glow. Verify
visible alpha below the disc in night mode and transparent pixels there by day.
Clip regression: reserve the full finite falloff plus a transparent perimeter
in ActionButton without enlarging the visible avatar disc. Console disclosure
uses a separate three-unit gap before the headerless table; overview spacing
and row height are unchanged. Verify outer-edge alpha and first-row placement.
Avatar alignment follow-up: ActionButton centers the 54-unit disc in its
layout footprint and places the initial by glyph ink. A wider night falloff
uses the same PixelPaint renderer and reserves a transparent perimeter without
offsetting the image, text or status marker. Test alignment and glow pixels.
Avatar spacing regression: the last compact ActionButton occupied 68 units;
the 104-unit footprint bundled paint overflow with layout and hit geometry.
The catalogue's Surface elevation separates decoration from layout but uses a
sibling widget and a different shadow profile. The console's existing page
backing-store paint instead hosts the shared ActionButton glow using the same
PixelPaint falloff; the 68-unit button still owns input, image, initial and ring.
Verify the actual profile geometry, visible glow beyond the button, transparent
falloff edge, and day/night scaling in the console scroll host.
Night palette and avatar follow-up: ThemeAppearance supplies built-in dark slots
#2690BD and #62B451 separately from the active-theme default and saved presets.
ActionButton strengthens and widens the existing PixelPaint glow in the lower
side regions using a brush transform on the same tiles. Verify both sides,
the bottom falloff, and unchanged hover behavior for Surface cards.
Night top ambient review: the reference HTML uses a broad ellipse centered
above the viewport. ThemeAppearance composes its coverage in the existing
RGBA64 field using the current accent; the shared root transform includes
the title bar and the same underlay is inherited by cards. Verify top-center
coverage, fade to zero and the existing field and memory contracts.

StatusBadge centers both the dot and the visible text ink on the same pill
axis. The shared painter positions the text baseline explicitly instead of
mixing tight glyph bounds with Qt's independent font-line centering. Verify
CJK and compact counts with fractional-DPI pixel bounds.

December 3 Windows isolated-desktop CPU replay: `diagnosticPageCpuSampling`
opens the production TemplateWindow at 1080x680, enters starfield, files,
console and catalogue twice, and samples process CPU every 250 ms for ten
seconds per visit. 100% means one logical core. Restoring only the redundant
root update gave starfield steady means of 25.3/23.4%; removing it gave
19.9/20.5% and a repeat of 16.7/27.8%, so the CPU saving is not repeatable
from this sample. In the attributed repeat the GUI thread used 1390.6 of
1515.6 and 2281.3 of 2515.6 process CPU ms during starfield steady windows.
The isolated run did not reproduce recurring two-second spikes on other
pages or measure external Explorer/compositor processes. The opt-in fixture
does not add a runtime sampler or affect ordinary test runs.

Page CPU follow-up: TemplateWindow's explicit outer layout walk also visited
the incoming page before its separate final-size layout walk. Skip that subtree
in the outer walk and retain the final-size pass and browser restoration. The
opt-in diagnostic separates retirement, construction and final preparation.
Starfield keeps the same rendering and cadence while hoisting repeated values
out of the particle loop. Verify page pixel/lifecycle and memory contracts and
report measured timing separately from compositor latency.
File-page retirement previously formatted every loaded row before checking
the decoded cache budget. LocalFileSnapshot now enforces that budget during
the synchronous page capture; WindowFolderTabs retains its existing streamed
capture path. Check small expanded-tree first paint and rejection of oversized
captures without truncating a directory presented as complete.

Whole-transaction takeover audit (2026-11-29, automated scope accepted): reviewed registration
rollback/migration, primary-runtime admission, helper IPC, Shell candidate scan,
early URL versus confirmed view, visibility leases, GUI paint/selection receipt,
native commit and shutdown against local Arke's routes. Confirmed gaps include
late GUI success surviving lease timeout, selection-intent values masquerading
as actual selected rows, weak HWND retirement identity and COM-call reentrancy
invalidating candidate references. Repair these at existing integration/browser
owners; add adversarial lifecycle cases, not another UI shell. Keyboard saturation,
Shell restart, parent/helper crash, registration races, actual foreground rights
and native provider timing remain explicit audit boundaries until tested. No
automated subset establishes complete Arke parity or absence of all defects.

Final audit acceptance: Windows and input-isolated Linux each passed
file_manager_takeover_contract, runtime_policy_contract,
single_window_memory_contract and workspace_memory_contract at identical frozen
source 6f53dd4970d8dbf0970d0ced4e33e0e6484a02ffb713207b775de1713e1b775b.
The before/after digest matched; no passing subset or concurrent-source run is
substituted for this receipt. Independent evidence is archived in
dev/artifacts/explorer-takeover-audit-20261129/frozen-6f53dd4970d8/.
This accepts the automated lifecycle/selection/IPC regression scope only.
Real Explorer providers, foreground permission, keyboard saturation and
simultaneous parent/helper crashes remain the native acceptance boundaries
listed below. This post-run ledger change is documentation-only; runtime and
test inputs are unchanged and do not require another integration rerun.

Audit dispositions: fixed stale GUI success after restoration; exact presented
selection versus navigation intent; native incarnation token on hide/restore and
close; successful Quit without HWND destruction retaining its safety lease;
post-COM deadline/token recheck; serialized scan/advance/commit with at most 16
deferred commands; strict IPC selection types/absolute paths; callback-driven
integration destruction; Shell folder publication before reentrant OnNavigate.
Existing bounded register rollback, namespace exclusion, Shift, elevated-window,
single-tab and primary-runtime guards remain. Native timing, Windows foreground
permission, simultaneous GUI/helper crash and third-party provider reentrancy
need real-entry evidence; they are not certified by the synthetic wire fixture.

Explorer flash regression review (2026-11-29): the previous implementation
intentionally kept Explorer visible through selection settlement and GUI receipt,
unlike Arke's early LocationURL admission and hidden Selecting/Opening stages.
User authorized matching Arke's display timing. Reuse FileManagerTakeover's
bounded candidate/IPC owner; early file URL is provisional until real view
identity confirms it. A parent-acknowledged visibility lease precedes hiding,
so helper failure/disable restores the same native window. No existing window,
elevated process, Shift bypass or unsupported namespace is admitted. Quit still
requires successful GUI presentation and current native identity/selection.
Reviewed integration, channel, Shell adapter, shared child host, catalogue and
prior namespace incidents; no page-specific native owner or Folder registration.
Acceptance must cover early URL, mismatch, failure/cancel/exit restoration, failed
Quit, actual exported correlated hide/restore receipts and process-tree memory.
Native compositor no-flash equivalence remains separate from protocol tests.

Early-conceal automated acceptance passed on Windows and input-isolated Linux
at frozen source 9cfddb8dfa1f7a6750cd0cba846c446b7c7948b0fa3cfdf4b4beeaf023961e89:
file_manager_takeover_contract, runtime_policy_contract,
single_window_memory_contract and workspace_memory_contract. Evidence is archived
independently under dev/artifacts/explorer-takeover-20261129-early-conceal/.
The owned native fixture verifies actual visibility lease concealment, restoration
on cancellation and explicit release; exported ZIP checks retain early-URL and
concealed-stage correlation. Existing desktop Explorer and keyboard input were
not exercised. These receipts do not prove compositor no-flash timing or recovery
after simultaneous GUI/helper crashes. This post-acceptance update is ledger-only;
runtime and test inputs remain the accepted frozen inputs.

Tab detach incident diagnostics: WindowFolderTabs owns request correlation,
admission, source classification, capture, receipt, stale/cancel and commit;
FilesPage reports synchronous child-host duration. No paths or row contents are
logged. The supplied archive has no such correlation and cannot prove network
causation. TitleMenuTests::tabDetachDiagnosticsReachActualExport exercises the
real menu and actual exported ZIP; failure/stale and asynchronous helper-stage
correlation remain required before another field reproduction is requested.

Tab vertical detach review: HEAD/current TitleTabBar own the same 32-design-unit
vertical boundary; the public detach preview route now admits beyond 16 units,
leaving title drag threshold, horizontal reorder and cancellation unchanged.
verticalDetachUsesSharedPreviewAndCancelsWithoutChangingTheSession verifies the
exact boundary, return to tab row, Escape and successful release. Paired Windows/
Linux tests and measured memory remain required; physical input is separate.
Field log review: prior mapped-directory timeouts exist, and two independent
windows were subsequently created. No detach correlation was recorded, so this
does not establish whether the earlier failed menu activation was network-related.

Avatar crop backdrop refinement: ImageView's crop variant no longer fills its
rectangle with Theme::background; transparent space inherits AppDialog's shared
Surface backing and only the circular preview is painted. Ordinary image preview
and crop output are unchanged; no raster or resource is added.
Avatar crop edge: the catalogue and picker share ImageView and PixelPaint's
circular clip. Enable geometry antialiasing before applying the shared clip;
image filtering alone does not smooth the circle. Verify partial edge coverage
at integer and fractional DPR and unchanged square crop output.

Avatar crop review: existing ImageView owns image pan/wheel and PointerInput
cancellation; AppDialog owns apply/cancel. Add opt-in circular crop preview to
ImageView rather than a page renderer. The console requests at most 1024px decode
(4 MiB pixel demand), while applied output is a square 256px raster (256 KiB)
through the existing encrypted atomic avatar record. Drag and zoom clamp image
coverage to the crop; no new worker, timer, font family or persistent cache.
Cancel destroys dialog content without writing; failure leaves the prior avatar.
Verify non-square images, reposition, zoom, resize, cancel/apply, invalid input,
page retirement and measured single/workspace peaks on both platforms.

Night decorative range refinement: axes increase 40 percent from the original
.32/.255 to .448/.357, retaining the 90-percent peak and exponential profile.
The analytic 48x48 coverage leaves 226 untouched samples. Day path, raster sizes,
table allocation and source hue/lightness constraints remain unchanged.

Night decorative axes now grow exactly 30 percent from .32/.255 to .416/.3315;
the 90-percent peak and bounded exponential profile are unchanged. Analytic
coverage leaves 324 untouched samples at 48x48; neutral luminance, source hues,
adjacent smoothness and day identity remain acceptance assertions. Console
overview bottom reserve removes only the two-unit shadow offset to slightly
reduce the gap before the group section; spread and other page gaps are retained.

Night decoration adjustment: reviewed ThemeAppearance's existing precise-field
producer; reuse its 48x48 images and preserve neutral foundation, source hues and
day route. Coverage now uses bounded exp(-4*r^2), with axes .37/.295 versus
.32/.255 and blend 90 versus 85 percent. One immutable uint16 coverage table is
13824 bytes process-wide; no timer, worker or additional raster cache. Acceptance
requires hue/brightness, day identity, scale and process-memory checks.

Console spacing now directly reuses Theme::controlSpacing for both the page's
vertical card gaps and the overview's horizontal gaps; the former page-specific
minus-two and twelve-unit overrides are removed. Card insets and shadow allowance
are unchanged. Verify scaling and disclosure compensation with these metrics.

Console vertical spacing refinement removes the zero-height profile spacer that
still participated in layout gaps, and reduces the page gap by two design units.
Overview shadow allowance and profile top/leading insets remain intact. Verify
profile/overview/section spacing, scale and repeated disclosure anchors.

Overview inter-card gap is refined from 16 to 12 design units. CardList header
and cell text share a 20-unit inset, four units inside the disclosure title;
background and selected-row extents do not change. Standard FileTable insets
remain unchanged. Verify all columns, narrow widths, scale and theme.

Multi-disclosure correction: QLayout::SetMinimumSize can overwrite the temporary
content floor while a mutation activates nested layouts. SmoothScroll now stages
the explicit mutation under SetNoConstraint and restores the original constraint
after compensation is in the layout; the tail precedes terminal stretch items.
consoleMultipleDisclosuresRetainBottomViewport exercises all-expanded and last-
two-expanded collapse at maximum scroll across posted layout frames, then upward
release. Existing offset-only checks did not establish this ordering invariant.

Viewport compensation retains the full pre-mutation content extent, not only
enough range to admit the current scroll offset. Collapsing away from the bottom
therefore also transfers removed height to the shared tail; upward movement
consumes that tail. collapseAwayFromBottomRetainsFullExtent checks range and
offset preservation, supplementing the bottom-collapse regression.

Console overview spacing refinement: equal-width overview cards use a 16-design-
unit inter-card gap and three units less horizontal outer inset than the shared
shadow spread. Vertical shadow allowance, card interior metrics and resources
remain unchanged. Verify narrow/large widths, scales and edge shadow clipping.

Status cells use StatusBadge's shared measure/paint entry with model State and
the normal/abnormal caption; no per-row widgets, duplicate pill recipe or raster
cache. FileTable CardList and visible row commands are independent capabilities
of one table, now demonstrated together in one catalogue sample instead of two
redundant tables. Standard file tables retain their separate existing demo.

Console expanded rows follow the reference service list: FileTable CardList
hides its header, FileDelegate uses its existing status-dot role on the name,
and the status caption uses the shared semantic foreground without a pill.
Model column weights drive the name, sample GB size, status and command
placement. Keep visible ActionButton confirmation and SmoothScroll deletion
ownership; verify headerless geometry, semantic roles and sorted deletion.

Collapse anchor review: SmoothScroll already owns scroll motion and user intent;
extend it with one content-owned bottom spacer for explicit QScrollArea layout
mutations instead of per-card padding or a timer. Console disclosure calls that
shared entry. Acceptance must distinguish page-coordinate geometry from viewport
position, collapse at maximum scroll, upward compensation retirement, resizing,
content replacement and repeated mixed transitions. Implementation under test.

Console disclosure collapse explicitly clears the contained FileTable selection
and current index through Qt's shared selection owner; sorting/model content are
preserved. Reentry starts without an old selected row. The public console test
selects a row, collapses and asserts both selection and current index retire.

CardList header text now uses the same 16-unit leading/trailing inset as its
cells and disclosure content. The console disclosure command height is 44 rather
than 56 design units; compact header remains 28. These geometry changes reduce
the title-to-header gap without changing font families or ordinary table metrics.

CardList header backing follows the same parent-surface ownership as its body:
the header viewport is non-opaque and FileViewportFade does not erase its card
background. This leaves the original Surface perimeter visible rather than
painting a rectangular header over it. Standard view header fade is unchanged.
Verify left/right perimeter pixels, compact header, sort, DPR and theme changes.

Latest CardList presentation restores the public rounded row radius while
retaining edge-to-edge horizontal extent and native row gap. Its header uses the
existing compact 28-unit design height. Qt's preliminary rectangular highlight
is transparent only for CardList in Theme::palette; FileDelegate remains the
single selected/hovered row painter. This prevents a native rectangular fill from
escaping the rounded card while preserving selection data and keyboard input.

CardList corner correction supersedes the integer region-mask experiment below.
The opaque viewport contract was incompatible with leaving rounded corner pixels
untouched. Only CardList inherits the parent's backing-store pixels; its delegate
clips cell ink inside the one-physical-pixel Surface outline. No layout padding or
native mask is required at the last row. cardListLastRowPreservesSurfaceCorners
compares the selected row against the bare Surface corners in day and night.

CardList boundary review: delegate-only clipping cannot constrain viewport and
header backing; the shared FileTable CardList variant applies the ancestor
Surface rounded body as one widget mask. Standard FileTable remains unmasked.
The mask follows resize/show and clears on variant change; corner antialiasing,
header, row edges, input and Qt platform differences require validation.

SurfaceElevation edge admission follows NavigationSplitter edge/drag signals and
navigation child show/move/resize, in addition to scroll and ancestor geometry.
This covers initial page-edge settlement without relying on a later click; the
existing fragment and event-filter owner remain bounded per Surface. Verify the
first presented frame, visibility reversal, clipping, input and retirement.

CardList cell text uses a shared 16-unit inset while its row background reaches
the viewport edges. FileDelegate clips row painting to the ancestor Surface's
existing rounded body through PixelPaint; the detail layout reserves only the
two-unit outline boundary instead of a full-radius empty strip. Verify first and
last row backgrounds, clipping, scrollbar, narrow widths, DPR and theme changes.

Navigation-edge elevation review: HEAD and current SurfaceElevation use one
sibling shadow clipped by each card parent; NavigationSplitter and PageEdgeLayout
explain why a flush page edge clips it, while FileViewportFade cannot carry a
foreign sidebar shadow. No existing shared cross-boundary route exists. Extend
SurfaceElevation with at most one additional clipped, mouse-transparent shadow
fragment per edge-crossing Surface, parented to the existing NavigationSplitter.
The original sibling remains unchanged. Ancestor geometry/scroll events update
the fragment; hide, reparent and destruction retire it. No raster, native window,
timer or worker is added, but one bounded QWidget/backing-store region and event
filters per admitted Surface count as resources. Validate sidebar input, scroll,
animation, clipping, destruction, multiwindow and measured process memory.

Component-library Surface samples previously placed the card flush against the
sample widget, clipping its existing sibling shadow at that parent. The shared
gallery sample host now reserves Surface::elevationShadowInset and offset around
Surface demonstrations only; the Surface itself remains the shadow owner. Verify
all sample variants, hover, scales, day/night and measured component-page memory.

Confirmation motion correction: while the label expands, ActionButton uses its
existing leading square glyph slot without interpolating against the expanding
button width. The collapsed frame still centers in the actual current width;
the shared slot otherwise remains anchored, avoiding right-then-left movement.
Verify every motion frame, collapse/reversal, RTL and row layout geometry.

Disclosure siblings use Qt's Fixed vertical size policy so the shared top-aligned
scroll layout assigns each group its content height rather than redistributing
spare space between unrelated groups. The real-scroll regression now expands the
second group repeatedly and compares the first group's full geometry as well as
overview bounds. Hover shadow opt-in uses 2.0 day strength, retaining idle 1.0.
Verify scrollbar boundaries, narrow/wide sizes, theme/DPR and process memory.

CardList row correction: PixelPaint's record route keeps the same fixed
physical vertical gap as File rows while retaining zero horizontal inset and
zero radius. Console disclosure disables the existing Surface interactive state
while expanded and restores it when collapsed; table rows retain their own
hover/selection owner. Validate adjacency, both endpoints, rapid reversal,
theme/DPR and measured single/workspace memory.

Trash artwork provenance correction: the previous 192px source had alpha bounds
(12,0)-(168,192), visually left of its canvas despite centered button geometry.
The explicit offline symbol exporter now centers its visible trash ink, records
both theme outputs and source hashes, and does not regenerate at runtime.
FeatureControlsTest::trashSymbolArtworkIsOpticallyCentered checks both assets;
idle confirmation button pixel tests remain necessary at multiple sizes/DPR.

Day Surface shadow returns to its previous 0.10 shared opacity; night remains
0.30. Console cards retain default idle elevation and opt into the shared Surface
day-only hover strength 1.5, reverting to 1 on leave; other consumers are not
changed by this opt-in. No new shadow, raster, animation or worker is added.
Verify hover entry/exit and clipping, mixed windows, themes and process memory.

Compact status dots and FileDelegate status dots share Theme::statusDotSize (8
design units). Status error remains one Theme semantic, with a more saturated
night value and the existing danger color in day. The console table height is
derived from its real header and row-section lengths and updates on deletion;
the rounded Surface perimeter remains reserved. Verify both themes, empty/one/
multiple rows, sorting, deletion, scaling and native frame pixels.

Card-list boundary correction: the shared Surface remains the rounded outline
owner; the embedded FileTable reserves a two-unit side perimeter and one shared
surface radius below its viewport so the child cannot cover the outline or bottom
corners. Row hover spans the table viewport, not the outside of the card stroke.
Status text retains FileDelegate's standard rowFont; error text uses the existing
Theme::updateAttentionTextColor semantic, not a page-specific red. Verify actual
rounded corner/outline pixels for empty/populated lists, scrolling, resize, theme,
DPR and keyboard/mouse input; no new raster or worker is introduced.

Resource first frame correction: unknown CPU/memory/disk shows --, never a
loading caption or a fabricated current CPU computed since boot. CPU publishes
only an interval delta after its baseline; asynchronous volume capacity replaces
the same stable-width placeholder. TaskProgress measures value geometry using its
actual existing font and progressPlaceholderKeepsStableGeometry checks changes.
Asynchronous data arrival is not itself evidence of flicker; real-entry paint
capture remains required to distinguish expected updates from repeated clearing.

Card-list presentation review: FileTable owns the opt-in Standard/CardList API;
FileDelegate selects PixelPaint's zero-radius, zero-gap Record row route only for
CardList. Ordinary record/file views retain their previous rounded rows. Console
removes outer table insets so the row reaches both card edges; existing model,
sorting, selection, commands and editor lifetime remain unchanged. Catalogue
demonstrates table-card-list with an omission adversarial test. Verify pixel
edges, row input, sorting/deletion, themes/DPR and measured process memory.

Shared card refinement: Theme surface shadow opacity is 0.16 day / 0.30 night
without changing spread, raster ownership or allocation. The opt-in interactive
Surface preserves its authored field with a small theme-background tint on day
only, reducing white glare for idle and hover. FileTable sets vertical alignment
on the actual row-command layout, and regression measures the contained button
center using WrapLayout, not just a QHBoxLayout fixture or outer host center.
Validate all shared consumers, themes/DPR and measured process memory.

Avatar final presentation uses Theme::avatarFillColor with a stronger accent mix
than a slider track and no shadow route; uploaded artwork remains unchanged.
TaskProgress reserves pending-caption width with the same existing 13px demibold
font used for values, preventing loading text clipping without a font cache.

Folded status counts use StatusBadge's compact presentation: the shared semantic
green/red painter owns both the dot and count, with no page palette override or
Unicode dot. Same State input and theme functions as the profile status pill;
no new font family, cache, worker or timer. Verify colors in both themes and
after theme changes, count updates after sorted deletion, and compact sizing.

Reference correction preserves CRF's authored card fields and shared row hover
colors; reference influence is geometry, spacing, weight and shadow, not a neutral
replacement palette. Status text uses existing row font with demibold weight.
Avatar ring uses one physically aligned outer circle and a concentric inset, with
theme-background color rather than white. Console FileTable sorting stays enabled
and command deletion maps proxy identity to source. Verify sort both directions,
delete after sorting, field pixels, ring uniformity and all existing gates.

Confirmation command centering: ActionButton's idle confirmation glyph uses the
actual button-width center, then interpolates to the established leading square
slot while the confirmation label expands. This fixes layout-stretched idle
commands without page-specific offsets or artwork changes. Verify odd/even
widths, RTL, glyph scales, interrupted confirmation and DPR before acceptance.

Avatar marker ring correction: ActionButton's existing avatar route paints a
solid two-design-unit Theme-owned isolation ring through PixelPaint before the
status fill, not a physical hairline. The marker center remains on the 45-degree
perimeter and adds no cache, animation, worker or retained raster. Regression:
FeatureControlsTest::avatarStatusHasSolidUnclippedRing checks fill, ring and
containment at 100/125/150/200 percent in both themes; real fractional-DPR and
native screenshot acceptance remains distinct from these widget pixels.

Reference card consolidation: the interactive Surface variant paints a neutral
theme-owned body and outline rather than adding accent hover over the spatial
field. Content-only ActionButton suppresses action text even after QAction sync;
its child layout is the sole caption owner. Record status dots share the status
cell, not the name. Profile has twelve-unit top/leading inset and no additional
bottom spacer. Existing Theme font families and sizes are reused; no font cache,
animation or additional backing image is introduced. Native screenshot, selected
behavior and measured memory acceptance remain required on frozen inputs.

Reduced glyph review: Icons::paint is the shared runtime symbol entry; decoded
raster size already follows physical demand, but a fractional centered target
caused a second smooth filtering. Axis-aligned symbols now use an integer
physical destination of exactly the decoded size; rotated symbols retain their
existing transformed path. This applies to all raster symbols, not proxy-only
plus/close. Validate fractional DPR, scaling, odd/even sizes, theme tint, optical
padding, button hit sizes and cache/process memory before acceptance.

Day navigation selection reuses the same accent/filled-text semantic as the
existing primary panorama menu command instead of a low-saturation private mix;
hover and press derive from that accent. The selected flat sidebar and catalogue
ActionButton share Theme's Primary state colors in both themes: darkened accent
at rest, exact accent on hover, and a darker shade on press. Night foreground
still follows the actual fill. Unselected navigation and glass retain their roles.
Selection motion review: the catalogue and production windows share
SideNavigation::setCurrentPage. Sidebar clicks, title commands and programmatic
page selection share its 180 ms cubic ease-out; one flat selection background slides,
while page identity and accessibility update immediately. Verify interruption,
hide retirement and title/sidebar parity. Night brightness defaults to -0.40
through ThemeAppearance for fresh settings and reset, preserving saved values.
Theme's filled text/icon policy uses fill luminance across all hues (2.09:1
white threshold at night, revised from 1.9:1, versus 3.5:1 by day). The night
black switch moves from .503 to .452 linear luminance; disabled and glass contrast safeguards
stay independent. The ActionButton avatar brightens only its night outer edge.
Verify accent pixels, foreground, ring, interaction and scale on both platforms.
Catalogue ActionButton, the demo login and palette copy all use the shared
filled-command painter. Night flat commands resolve ink from the painted fill,
including hover and press, rather than from the unmodified accent. Day ink and
the glass painter keep their existing policies. Verify painted text and glyphs
on both sides of the threshold through the same ActionButton instance.
Flat Primary state review: the catalogue's text-only and icon/text buttons use
the same ActionButton fill resolver, which previously shared a darkened shade
between hover and press. Use that shade for idle, the original accent on hover
or popup activation, and a slightly darker idle shade on press. Verify all three
fills across themes and keep the existing Danger and glass state policies.
The reference HTML lights avatar fill and outline from the upper left. Theme
mixes the current accent into the night outline before applying the directional
white highlight, so uploaded and initial avatars both retain the theme hue.
PixelPaint retains the single physical-pixel circle edge. Verify edge hue and
the top-to-bottom brightness difference with green and cyan accents.
Uploaded avatars use the same ActionButton and aligned PixelPaint circle.
Paint the photo up to the edge and draw the outline above it; the old three-unit
inset exposed the darker fallback fill as a second ring. Verify both themes.
FileDelegate list hover uses a weaker night mix (65% of the existing lift);
MenuList, AppMenu and ActionButton retain their established hover colors.
Panorama's delegated application glyphs and AppMenu command rows now consume
the same menu glyph extent and ink fitting; native artwork keeps its own path.
The trimmed overlapping-window glyph uses 80% of the shared ink extent so it
does not dominate adjacent copy and delete symbols. The same raster key owns
both menu paths; compare visible ink and equality at 1, 1.25 and 2 DPR.

Surface interaction review: Surface is the existing card body, outline and
elevation owner. Its opt-in interactive variant uses the shared hover fill and
raises the existing sibling shadow from 0.55 to 1.0; default cards are unchanged.
Console overview and disclosure cards share this variant. Hover does not add a
raster, animation, input child or shadow owner. Verify nested table input,
enter/leave, themes, DPR, clipping, mixed windows and measured process memory.

Proxy add/remove commands retain their shared ActionButton size and hit target;
both glyphs use the same 82 percent presentation scale. Confirmation expansion,
row alignment, DPI and keyboard activation remain unchanged and require checks.

New-tab foreground admission: bookmark/address/item middle-clicks use the
existing FileBrowser::prepareNewTab and LocalFiles foreground directory reader.
An uncached root commits only after its own successful complete directory
receipt; same-key requests share the existing bounded waiters. Saved-tab tree
restoration remains speculative and does not wait for unrelated keys or icon
decoration. This removes intermittent empty first frames without a new worker,
timer or retained cache. Missing roots fail the new-tab request; existing saved
unavailable tabs keep their separate restoration behavior. Windows/Linux gates:
bookmarkMiddleClickDoesNotSubmitAnEmptyBrowserFrame, repeatedNewTabRequests,
middleFolderOpen, unavailableTabWithoutSnapshot and both memory contracts.

## Console page review (implementation and acceptance in progress)

Overview cards intentionally use Surface body/outline without elevation because
their equal-width host does not reserve external shadow spread; clipping a shared
shadow is forbidden. Other Surface consumers keep the public elevation default.
Visible row command hosts now vertically center their demand-sized content in the
native cell instead of stretching controls to row height. Verify command centers,
confirmation expansion, card outlines, themes, DPI and memory on both platforms.

Section title review: existing PageTitle is the public card-adjacent title owner.
It gains a Section variant and all variants use one four-unit leading inset;
component catalogue demonstrates regular, brand and section forms. Console uses
Section instead of a page-local heading. Verify every existing PageTitle host,
RTL, scaling, narrow width and card alignment on both themes/platforms.

First console sample uses the cumulative system CPU counters as an immediate
valid baseline, then interval deltas for later samples; memory is available in
the same system receipt and disk remains owned by asynchronous FileVolumes.
Collapsed group Surface has zero layout inset only because its full-size
ActionButton owns the original visual inset; the hidden detail is one hidden
widget, so no empty sublayout spacing creates a bottom strip. Verify first frame,
slow/failed disk, repeated disclosure and exact collapsed card bounds.

Dynamic layout acceptance includes FeatureControlsTest::
consoleDisclosureKeepsOverviewStableInScrollHost, exercising three viewport
sizes and repeated expansion/collapse in the real QScrollArea ownership pattern;
ProxySettingsCard retains its separate settings-page add/removal regression.
Both are required Windows/Linux behavior checks, not static gate substitutes.
Surface animates Console's existing detail clip through the layout while
SmoothScroll preserves the viewport. EntrySlide's page snapshots are not needed
for a live height transition. Check intermediate geometry, reversal, hide,
bottom-scroll compensation and row commands. SegmentedControl uses the existing
PixelPaint separator and layout spacing; its selection-motion test checks gaps
with and without a divider after selection changes.

Overview card layout follows the existing ProxySettingsCard top-aligned content
layout: no expanding spacer distributes spare vertical space among labels.
FeatureControlsTest::consolePageReleasesSamplingAndExpandsExamples compares
overview geometry before and after disclosure. Real scroll-host and multi-scale
geometry remain required; source compilation alone does not prove visual stability.

Console geometry follow-up: the three equal-height Surface cards share one
vertically fixed size-hint host, so unrelated disclosure cannot redistribute
their height. Avatar marker center follows the circular perimeter at 45 degrees,
using the same shared ActionButton/PixelPaint owners. Verify equal bounds and
stable height across repeated expansion, viewport sizes and scales; verify badge
alignment and clipping at fractional DPR and both themes. Acceptance pending.

Resource warning review: TaskProgress already owns warning fill painting; its
public widget now exposes that state. Console uses 90% as the warning threshold
for system CPU, memory and disk, and clears warning when samples are unavailable
or fall below threshold. No new timer, worker, raster or cache. Verify threshold
transitions, unavailable values, theme, scaling and both memory contracts.

Status component review: catalogue, ActionButton, SelectableLabel, Surface,
PixelPaint and FileDelegate do not provide a passive semantic pill with status
marker. StatusBadge owns one text and enum, paints via PixelPaint with no input,
timer or raster; FileDelegate exposes an opt-in model color for row-leading dots.
Verify success/error, theme changes, DPI, table selection, accessibility, model
replacement, page retirement and both-platform single/workspace process memory.

Overview layout uses shared Surface, TaskProgress and ordinary layout rows;
device/status captions and values align consistently, while resource values align
under their tracks. No new painting or retained resource. Verify long localized
values, narrow viewport, theme/scale and equal card bounds after disclosure.

The group header uses one full-width ActionButton as the input/hover owner;
its transparent status labels preserve inset text and cannot intercept clicks.
Expanded FileTable remains an independent interactive child. Verify clicks over
both counters, keyboard activation, collapse, hover geometry and theme/scale.

Avatar status review: catalogue and shared controls have no status-badge owner;
extend ActionButton's existing avatar presentation and PixelPaint circle route,
not a page-specific overlay. Its green marker denotes this running local process,
not network connectivity. The public color input permits a red offline status for
other consumers; verify both colors, clip, themes, scaling and resource retirement.

Console alignment correction: keep the three overview Surfaces in the same
horizontal layout and let them share its full height; top-align the page layout
instead of independently constraining each card. Folded group summaries contain
separate green/red counts driven by their model, and FileTable's existing
row-command factory supplies ActionButton's confirmation deletion. Acceptance
requires equal card bounds before/after every expansion, stable profile anchor,
summary after deletion, confirmation/cancellation, and both-platform memory.

Console group correction: reviewed FileTable/FileDelegate, ActionButton,
Surface, component catalogue and the previous file-name editor geometry. Group
children now use FileTable and model rows rather than page-owned row widgets;
normal and error examples have explicit model foreground colors. A shared
ActionButton radius variant handles the disclosure hover. Ordinary record cell
editors use the full visible cell; file/tree/tile names retain their existing
name geometry. Overview cards use maximum vertical policy to avoid stretching
when groups expand. Verify editable records, file rename, clipping, scrolling,
selection, theme/DPI, group state and memory on both platforms.

Console profile refinement: ActionButton's shared avatar presentation uses a
72-unit diameter and displays the host-name initial when no image is set; the
page title is removed, the profile/card gap increases by eight design units,
and only example group surfaces use the existing eight-unit content inset. No
new resource owner is added. Verify default and uploaded avatars, scaling,
group expansion, theme and measured single/workspace memory on both platforms.

The console profile is a plain layout without a Surface card; its existing
avatar, identity text and actions remain intact. The three overview cards retain
their shared Surface owner. Verify profile spacing, theme, scaling and retirement.

Avatar sizing regression review: ActionButton refreshMetrics owns command and
scale changes, so the former page-set fixed size was overwritten on icon changes.
The existing avatar presentation now owns an 80-design-unit square in that same
shared metric route; icon replacement and clearing keep the size. Console symbol
is regenerated as a dashboard chart rather than a terminal prompt. Verify actual
round clipping, keyboard focus, scale, icon replacement and page retirement, with
both-platform appearance and single/workspace memory contracts.

Reviewed the component catalogue, SideNavigation, PageTitle, Surface,
TaskProgress, ActionButton, AppMenu, FileVolumes, ResourceMonitor,
DocumentPreview and RuntimePaths encrypted user data. Existing process
CPU and memory are not system totals; ResourceMonitor's shared worker requires
system sampling on visible demand. The page composes existing controls, with
example-only expandable groups. Avatar decoding uses the existing shared preview
scheduler and encrypted atomic record; replacement and removal never delete
the selected source. Verify navigation, both themes and scaling, small windows,
sample priming/failure and visibility, avatar valid/invalid/replacement/removal,
cancellation and page retirement on Windows and Linux. Actual process memory
for cold, churn, concurrent windows, work/cancel and reentry remains required.

Scale churn ASCII-font experiment: reusing Theme::latinFont for ScaleSlider
and TitleStatus added a second font-definition family at the same sizes. In
the same isolated settings churn, engines increased from 192 to 212 and
one-second private commit increased from 43.38 to 49.39 MiB. The experiment
was rejected and both controls retain the original shared Theme::font owner.

ScaleSlider review: the existing shared ScaleSlider owns native handle geometry,
hit testing and gesture cancellation for settings, palette and view zoom. Its
track uses a 3-unit visual thickness and the thumb a 3-unit surface ring; only
the inner dot responds to pointer hover/press. No additional animation, timer,
buffer or input owner is added. Verify DPI, RTL, all three purposes, keyboard,
disabled state and real drag geometry on both platforms. Night window border
uses the existing shared window-outline owner at 0.62 of the outer alpha.

## Explorer takeover review (2026-11-28; implemented, native acceptance open)

Final automated acceptance (2026-11-29): frozen source
e033e5db2a74c15a1e99989e30206d68ef7b30855803a62884498f30facb82eb
passed Windows takeover, runtime-policy, single-window and workspace memory
contracts and the same four input-isolated Linux contracts across two runs on
identical inputs. Linux shellHelperRetirementOwnsOnlyIsolatedProcessGroups failed
once; its exact diagnostic retry passed, followed by the complete runtime-policy
contract and the two previously unexecuted memory contracts. The initial failed
report remains preserved and is not relabeled as a successful combined run.
Evidence: dev/artifacts/explorer-takeover-20261128/frozen-e033e5db/ contains the
original report, Windows receipts, Linux takeover receipt in the original log,
diagnostic retry and final Linux report. This closes the affected automated
scope, including alias-cookie retirement and bounded IPC changes. Native Explorer
observation/Quit, physical Win+E, foreground presentation, profile-PIDL batch
selection and enabled-observer process-tree memory/CPU remain unverified and
require separate native acceptance. No user Explorer or global association was
modified for these tests. This ledger update changes documentation only, not the
accepted runtime/test inputs; no full-suite rerun is implied or necessary.

Reviewed committed/current FileManagerIntegration, channel, Shell registration
and adapter, FileLocations, FilesPage::openDirectory, ChildWindowHost, component
catalogue and November namespace incidents. New Explorer observation and
direct-launch Win+E are missing. Extend the integration owner, not individual
pages. Arke reference review covers core folder_handler/takeover, app handler,
watcher, keyboard hook, stand-in selection, main routing and reveal/activation.
The user selected independent implementation of public Windows APIs, not AGPL
source copying. Preserve readiness and delayed-selection coordination; keep CRF's
physical registration rather than the retired Folder superclass. Existing HWNDs,
Shift, elevated windows and unsupported virtual locations remain system-owned.
GUI acceptance must verify presented directory/selection before Explorer Quit.
Required cases: late selection, stale receipts, changed native state, cancellation,
disable/exit, helper failure, restart, bounded admission, bypass, Win+E modifiers,
repeat/release and actual exported correlated diagnostics. Both-platform affected
checks and cold/churn/concurrent/work-cancel/reentry memory remain required;
native desktop replay is a separately authorized scope.

Additional reference gaps found during the full selection review: Shell callers
may use IFolderView::SelectAndPositionItems via the background IShellView object,
and desktop ParseDisplayName can produce a distinct PIDL for profile folders.
The existing FileShellWindowAdapter now owns both interfaces and up to two native
registrations, revoked together. No second COM stand-in hierarchy is introduced.
Both cookie identities are returned over the existing host IPC so asynchronous
parent-side retirement revokes the alias as well before killing a busy helper.
The existing host remains responsible for selection IPC. Restoration continues
through the existing setting and journal transaction; no separate CLI is added,
because restoring from a second process must also retire the live primary host.
The native batch fixture requires the separately authorized current-desktop Shell
probe: an initial private-desktop lookup hung and is retained as failed evidence,
not a reason to relabel private desktops as the real Shell. Default safe checks
skip that case. The protocol probe starts the real host without Shell discovery
or a keyboard hook and verifies bounded bypass admission and normal pipe exit.

Windows passed takeover, runtime policy and single/workspace memory contracts at
51ed69663b4a34d27b39dc6b44959314d66d7f66f14846c68649843a75c4a641.
Later safety changes require a fresh frozen run. Linux built and executed the
same affected contracts, but concurrent source changes invalidated that run's
frozen-source acceptance. The actual exported ZIP test verifies wire correlation,
admission/source/selection context, GUI outcome, native result, cancellation and
elapsed stage values without paths. Those simulated wire receipts are not a
native Explorer completion test. Actual Explorer observation/Quit, Win+E input,
foreground activation, enabled-host memory/CPU and profile-PIDL/batch native
selection remain unverified. Existing-window tabs are excluded, and commit
additionally requires exactly one native tab for the candidate HWND.

The broader application-behavior run found unrelated tray-hide timing and tray
menu-anchor failures; focused retries reproduced those two, while the artwork
cache failure passed on retry. They are not repaired or certified by this task.
Concurrent unrelated source edits also changed the ownership gate and global
retry record; no foreign source or audit was overwritten to force acceptance.

Follow-up safe acceptance: the four Windows contracts passed again at
20b41e9cad34aaa86e452986e57b583e896ec4d1bffc54a0c44e87e36f063f14;
six affected application-behavior functions (selection forwarding, native path
case, activation, startup admission, independent external entry and installation
exit) passed at 0a53cf16413fcb2cc9031e5d7ec152e9f1682b4db2cbdbed1db6b85340471d53.
The later same-directory reuse regression requests one fresh receipt through
FileBrowser's existing dirty-paint tracker; it adds no event adapter or clock.
Final frozen acceptance must include this follow-up. Unrelated concurrent source
changes and implementation edits during earlier runs invalidated several combined
Windows/Linux frozen reports even though their selected contracts passed.

Scale transaction font review: skipping generic font assignments for widgets
marked scaleManaged did not reduce the measured font-engine population or idle
commit, and that marker does not universally mean font ownership. The experiment
was rejected; the existing coordinator remains unchanged. No font quantization,
cache clearing or visual change was accepted as a memory fix.

Font-cache ordering review: QFontCache already owns both engine-data
references and engine eviction; Theme and individual widgets cannot safely
distinguish shared live engines. The existing cache transaction currently counts
references before retiring cache-exclusive engine data, inflating its usage floor
until another maintenance cycle. The Windows implementation changes that ordering only, without
new owners, timers or forced clearing. Acceptance requires existing and live
multi-window font references, fallback, exact text pixels, rapid scale churn,
latency, cold/work/idle/exit memory, both platforms and reproducible Qt build.
At frozen source 6cdc33fce60cc9ce436a8934874a5b10622e64ae3eb16a67c5779fb78aed89f0,
selected Windows/Linux memory, active-font and codec checks passed. Two real-window
candidate runs show earlier 10 s retirement; one-second tail and user's installed
entry remain unverified. Night-card failures reproduce independently with prior QtGui.

DirectWrite kerning review: Qt's existing QWindowsFontEngineDirectWrite
owns the legacy pair table and the existing QFontCache owns engine lifetime;
Theme and application controls cannot eliminate eager table allocation without
changing text semantics. The project Windows QtGui defers that same table until
first use, synchronized with Qt's existing font-database mutex. Each engine adds
one load-state flag; idle pair storage is zero before demand, while after demand
the existing font table remains subject to Qt's original bounds and retirement.
No extra worker, timer or global cache clear is introduced. The Windows default
build uses a pinned project-local QtGui; the SDK is not modified. At source
148b5fa8689dc06f6636401908be0494fd813ecde25ffd1f2338ebb73ffa09c5,
Windows/Linux selected appearance, single/workspace memory, shared controls,
real-entry image and component checks, and the eight-thread probe passed. A
separate 145-frame settings sequence matched the SDK DLL; Schannel loopback
handshake and a local extracted-package basic entry passed. QtBase configuration
differs in OpenSSL and Vulkan exports; native printing, complete ABI coverage,
registered browser package entry, physical mixed-DPI and native presentation
remain unverified. No publication is implied by these checks.

Fractional font conversion review: Theme::fontF is the existing single owner;
Qt's font request stores logical DPI in QFontPrivate, while QFontInfo resolves
an extra font engine merely to compute the pixel-to-point ratio. Reading that
existing request DPI avoids a second per-scale probe without changing the final
point size or hinting. No cache, timer, worker or platform branch is added.
Verify exact text pixels at fractional DPR, normal/bold, CJK and non-default
logical DPI; measure scale churn and natural idle without clearing Qt caches.

Near-origin header fade regression review: the HEAD shared FileViewportFade
painted native delegates into the header; current stationary masks use the real
viewport and avoid projected row copies. Qt tree/table calculate row coordinates
directly from their scrollbar, so simply moving the viewport to the header top
would shift rows and break selection and endpoint semantics. The existing owner
must cover only the previously clipped strip near the scroll origin, using the
same model/delegate and bounded to the header band, with no retained raster,
timer or alternate input. Test every near-start pixel step and compare original
row position, both endpoints, header text, selection and disclosure animation;
measure scroll work and single/workspace memory on both platforms.

Input hover and window outline review: PopupSurface already owns hover and popup
occlusion; its demand-only input outline transition interpolates from the shared
idle input outline to the previous button outline, reversing without a second
clock and retiring at completion. Theme::windowOutlineColor remains the shared
painted and native window-border source; only its dark alpha is reduced. Menu
outline and light window border are separate and unchanged. Test popup occlusion,
focus, rapid reversal, disabled state, destruction, theme transition and DPR.

Settings surfaces and inputs review: Surface owns the default card inset (16
logical pixels horizontally, 14 vertically); Table and explicitly inset surfaces retain their own metrics,
and AppDialog explicitly retains its 12-pixel layout. ProxySettingsCard uses one
disabled parent for all route controls and restores it after a rejected save.
OptionSelect and TextInput reuse Theme input fill/outline colors; NumberInput
inherits TextInput. Interactive-row transparent fills remain transparent.
Separator exposes a strength parameter for the first settings card only.
Acceptance covers initial/on/off/rejected proxy state, multi-route behavior,
day/night and scaling, input geometry and card/dialog/browser boundaries.
Day input fill restoration review: the component catalogue's TextInput,
WrappedTextInput, NumberInput and OptionSelect reuse Theme's shared input fill;
no new owner is needed. Day fill returns to Theme::surface, while night fill,
the previous idle outline and its hover interpolation remain unchanged, including
CheckBox's shared outline consumer. FeatureControlsTest checks actual TextInput and
OptionSelect pixels at four scales in both themes and independently checks the
previous outline formula and hover endpoints. Resource ownership is unchanged;
appearance, shared lifetime and both process-memory contracts remain required on
Windows and Linux. Native presentation and mixed-DPI monitors remain separate.

Overflow snapshot owner review: WindowFolderTabs already owns the bounded capture
queue and LocalFiles owns speculative directory reads. Cached native rows alone
cannot prove a queued overflow root still exists. Revalidate that root before
admission, preserving the previous authenticated token and reporting unsaved
state on failure. The existing overflow owner holds one verification bit per
queued tab; no timer or new worker. Tests cover offline and available roots,
saturation, supersession and user-facing failure.

Disclosure publication owner review: FileTree owns Qt's animation; LocalFileSnapshot
is the shared reset/presentation publication owner for both live and cached tab
receipts. Existing signal-only restoration cannot prevent a reset during motion.
The snapshot holds only the latest shared receipt during motion and commits on
the native finished signal; retirement cancels it. No timer, animation or row
copy is added. Acceptance requires real projection reset during both expansion
and collapse, repeated updates, view retirement and single/workspace memory.

Viewport fade owner review: Surface/PixelPaint already provide the shared
background/alpha curve. FileViewportFade uses two stationary sibling masks above
the real viewport rather than projecting rows or repainting masks from animation
callbacks. Header/footer geometry and input stay unchanged. Scroll changes only
endpoint visibility; resize/theme changes update geometry/appearance.
ControlLifetimeTests::stationaryFadeMasksKeepGeometryAndNeverProjectRows covers
ownership, fixed geometry and endpoint visibility. Native composited pixel and
scroll/animation acceptance and both-platform memory remain required.

FileViewportFade follow-up: header/footer binding establishes stacking order.
Geometry notifications must not repeatedly raise the masks then raise the
header over them again. No timer, row buffer or second paint owner is needed.
FileHitTests compares the deep tree's footer branch interior (one indent from
the edge, outside the rounded selection corner) with the same row's name area.
The cross-platform file drag regression timed out with the Linux GUI thread in
FileTable::resizeEvent / QTableView::updateGeometries / fitColumns. A queued
scrollbar layout temporarily undid viewport overdraw. If restoring it leaves
the previous viewport size unchanged, the resize notification is obsolete and
must not start another layout. FileHitTests::fileDragWheelAndEdgeScrollShareAllViewModes
exercises wheel and edge scrolling in all three modes. The separate installed
runtime startup spike has no matching stack sample.

Footer parity: the body layout slot bounds the native vertical scrollbar,
including its thumb at maximum; only the row viewport extends under the
footer. Bare footer space maps to the real row through SelectionBand, while
footer controls and overlapping widgets keep their own hits. The existing
ControlLifetimeTests footer pixel case checks the track bottom at mid-scroll,
one pixel before maximum and at maximum. FileHitTests checks hover, cover
retirement, click selection without scrolling, and drag scrolling.

Night card and active-tab foundations share `Theme::nightSurfaceLift=6`; the
former private lift of 9 is removed. Day colors, outlines and geometry remain
unchanged. Appearance night-field checks and FolderTabs active-tab/card edge
checks cover the shared value across scales.
Document preview declares the public Surface override `nightPreviewSurfaceLift=8`;
ordinary cards and active tabs stay at 6.

Shell submenu stability follow-up: exact context+group snapshots reuse completed
native children and visible foreground demand does not cancel/restart the same
speculative query. Catalogue registry commands read available static artwork in
the disposable helper. Runtime log directories are excluded from LocalFiles
watch ownership so append/delete cannot self-trigger tree reloads. FileTree user
disclosure restores the single 60 ms animation owner, including delayed network
receipts and later windows. Cross-context rejection, cancellation, icon fallback,
log-directory deletion and local/network animation regressions are required.

Backing-store ownership correlation (2026-11-27): matching installed PID 6936
QWidget/Qt backing-store metadata identifies a 999x1108 native QImage with
4427568 pixel bytes at allocation 0x1ec69f10000. VMMap reports that same
allocation as 4324 KiB private committed/resident; this is an actual root-window
backing-store attribution, not a region-shape guess. The current graph has one
browser/LocalFiles owner (156 nodes), six tabs and seven small snapshot projections;
the retained decoded budget is 1164184 bytes. The root image is needed while
visible; hidden/minimized backing-store waste is not established by this sample.
Observed main private residency later fell to about 26.13 MiB without target
calls or forced trimming; window/helper changes prevent attribution of that
drop to any one optimization. Evidence: memory_20261127_backing_owner_metadata.json.

Independent-window close churn (2026-11-27): an owned 12-cycle fixture with
automatic trimming disabled returned to 112 widgets after every child close
(200 while open). Closed private-working-set checkpoints rose 16.51 to 17.03
MiB, with 17.82 MiB after the fixture's additional three-window wave and 32s
idle. No unbounded widget accumulation is demonstrated, but this short synthetic
scenario does not establish the installed long-session floor or absence of
non-widget retention. Evidence: memory_20261127_child_churn12.json. Do not reduce
live window dimensions, disable authored shadows or clear the working set to
claim improvement; those are separate behavior changes, not ownership fixes.

Current installed-owner investigation (2026-11-27): executable SHA-256
98ed8b51c3b37c9aa2e701913834c7e49b557925f6eb2098cd1c968b756e1233
matches the local retail binary. Isolated relinking preserved .text/.data/.pdata
section hashes and RVAs; compiler-generated class layouts and matching Qt SDK
metadata were used for bounded read-only counters, without strings/pixels or
target calls. The QObject-owned and widget-rooted graph contains two browsers,
two nonretired LocalFiles models (43/107 nodes), seven LocalFileSnapshot objects
and two tab owners (six/one tabs). Decoded snapshot budget is 1163712 bytes;
this is an estimate, not measured residency. Widget-reachable font metadata
includes DirectWrite kerning tables, but four reads failed layout checks and
cached-only engines are not covered; Multi wrapper costs must not be summed with
their primary engines. Evidence: memory_20261127_current_owner_metadata.json.
No large retired model accumulation is established; remaining heap retention
and private-data ownership are unresolved, not a proven leak or achieved floor.

Archive member preview component review: BrowserPage reuses FileBrowser,
FileDocumentPreview, DocumentPreview and the verified FileArchive backend; no
new preview surface or page-specific decoder is introduced. One selected
non-directory/non-link member is read into bounded worker memory and wiped,
without a plaintext temporary file. `file_archive_contract`,
`document_preview_contract`, single/workspace memory and real archive-window
selection/retirement are required on both platforms.

Single-icon requested-size final acceptance: Windows and input-isolated Linux
passed file_thumbnail_cache_contract, system_file_icons_contract,
single_window_memory_contract, workspace_memory_contract and the explicit
singleIconReadRetainsOnlyRequestedPixels regression at frozen source
8b1f855a982c1b79513a31cb1de8d261a46eb1cccbdf1fb6858375baabf55768.
The regression additionally covers legacy unbound indexes and confirms the
Images domain still returns the original raster. The earlier Linux retained-tab
prefetch failure was not reproduced in this frozen acceptance; no test was
weakened to suppress it. Live installed resident reduction remains unmeasured.

Requested-size single icon receipts passed Windows file_thumbnail_cache_contract,
system_file_icons_contract, single_window_memory_contract, workspace_memory_contract
and the explicit singleIconReadRetainsOnlyRequestedPixels case; Linux passed
file_thumbnail_cache_contract, single_window_memory_contract, workspace_memory_contract
and that same case at frozen source
df5c77907ce7fa7bd20e8d88077d08b45b29a7015e34ed5e2abb39897ebd1fdf.
The installed d0f0fb5e0881e07afa003a1b8477871d5d19147bf2399be55550fe13790da5cb
process has 257 system artwork entries, all 64px, nominally 2230 KiB; the
previous historical-big-artwork optimization cannot remove further oversized
entries in that snapshot. Search cache is empty; Shell inventory is 8 entries
with 45510 nominal bytes. These read-only counters do not attribute the remaining
heap, nor prove a resident reduction from shortening single-read raster delivery.

Single icon receipt review: FileImageCacheStore's readIcons already limits
receipts to demand, whereas read returned the persisted full raster and relied
on SystemFileIcons to scale it after cross-thread delivery. The shared existing
limitIconEntry now applies to both single-read paths; no new component or
resource owner. FileThumbnailCacheTests::singleIconReadRetainsOnlyRequestedPixels
covers alpha/aspect, identical single/batch results and full-size disk preservation.
This shortens oversized-raster lifetime across delivery, not PNG decoder peak;
Windows/Linux and measured-process acceptance remain pending.

Passive artwork measured follow-up (2026-11-27): Windows/Linux
system_file_icons_contract, single_window_memory_contract and
workspace_memory_contract passed at frozen digest
1c393f27c7e76cd3e7b0037008308d662cbd3d7896911b8f1875b33ced1406f2.
The subsequent opt-in diagnosticPassiveArtworkMemoryComparison passed on
Windows at eaf137f45bbb697bb202fe8d7126fef785d93be67daa3c17d31de0735580af20:
12 identical-input 256px historical records retained 3145728 pixel bytes versus
196608 at 64px. Sampled private working-set deltas were 3.06640 and 0.19141 MiB
respectively (about 2.875 MiB less). Both variants run sequentially in one owned
test process, so allocator reuse and order remain confounders; this is not the
installed user's cache or a production peak/latency comparison. Full-size
disk-only presentation promotion preserves the authored 256px pixels in the
behavior regression. The preload decoder still transiently decodes full pixels;
no transient peak reduction or complete installed-tail repair is claimed.

Passive artwork memory review: the catalogue's FileBrowser/FileDelegate already
use SystemFileIcons and FileImageCacheStore; the existing preload warmSide and
presentation barrier provide both capabilities, so no new component is needed.
Installed hash-matched counters observed 259 artwork entries at 2871 KiB nominal
cost. Passive preload previously decoded historical entries up to 256 pixels,
regardless of current demand; it now uses 64 while explicit large presentation
preparation still reads the full disk record. Acceptance:
SystemFileIconsTests::passivePreloadDoesNotRetainUndemandedLargeArtwork and
cachedExecutableIsPresentOnFirstRestoredFrame; paired memory/latency and restored
large-icon pixels remain required, not inferred from the nominal cache budget.

Resource export review: component catalogue and existing LogExport, RuntimeLog,
ProcessStatsBackend, mapped raster and shared cache owners were reviewed. The
existing export lacks allocator and cache attribution; no new component or
background owner is introduced. Explicit ZIP support-info now includes bounded
resource counters, visible backing stores and Windows HeapSummary completeness.
TitleMenuTests::exportStreamsLogsAndRejectsConcurrentWork verifies actual ZIP
contents and privacy; Windows/Linux checks, measured export latency and process
memory remain pending. This is a current snapshot, not allocation stacks, a
history of prior growth, GPU accounting, or a diagnosis of an old running binary.

Requested Shell group reads reuse the existing isolated FileShellCommands helper
and skip unrelated association discovery, chooser and synthetic roots. Shell
provider initialization still determines actual latency. Existing native group
and cancellation checks plus real-provider latency and mixed-window memory remain
required; incomplete provider applicability must not be called resolved.

Static Shell capability is provisional only until the current selection's native
root has completed. That root vetoes a registered source it does not offer, so a
generic catalogue entry cannot surface for an inapplicable specialised type.
`sourceSelectionIsScopedAndInvalidatesDuringRefresh` covers pre-root admission
and post-root rejection; third-party dynamic-provider native evidence remains
separate.

Visible file-context root rows are frozen at popup construction. Late Shell
receipts may update shared discovery for the next popup but cannot insert or
remove a root row in the open popup; pending child resolvers remain scoped to
their child only. `contextPopupWaitsForNativeSnapshotAndNeverChangesVisibleRows`
covers delayed file/folder/mixed roots; real provider applicability and memory
remain required.

Shell pending-root artwork review: existing FileShellCommands owns selected and
catalogue metadata, AppMenu/ActionButton own visible commands and Icons owns
the bounded native icon cache; no new component is required. Pending saved
groups retain their existing icon and current-session receipts can enrich an
existing command without changing popup row structure. Regression:
FileShellPipelineTests::savedNativeGroupPublishesAStablePendingRootBeforeAdmission.
Real third-party callback artwork, per-provider dynamic submenu latency, source
applicability, platform and measured memory acceptance remain open. Catalogue
registration is not evidence that an arbitrary dynamic provider applies to a
particular selection; no title or product-specific admission is permitted.

System artwork refresh publication review: FileDelegate and all file views
reuse SystemFileIcons, the existing shared association/artwork owner; the
component catalogue's FileBrowser and FileDelegate paths require no new widget
or alternate icon owner. Individual and batch receipts use one publication
entry: a failed or empty receipt cannot overwrite an existing image, a matching
stamp can retain its prior raster, a changed item stamp cannot admit it, and a
successful current receipt replaces it. SystemFileIconsTests::
failedArtworkReceiptPreservesMatchingPriorImage covers shared publication;
real refresh, paired-platform and measured process-memory acceptance pending.

Startup root mismatch diagnostic: the existing FileBrowser viewport tracker
reports one populated root mismatch per view, including target, actual root,
first row and restoration state. FolderTabRecoveryTests::
mismatchedRootReportsOncePerView exercises the reporting path. Windows and
Linux regression, memory and the affected machine's live evidence remain
required; this diagnostic does not claim the startup defect is repaired.

Root recovery review: an unavailable root suppresses its entire recursive
filter, and an invalid retained projection returns through the existing native
directory owner. FolderTabRecoveryTests::unavailableRootDoesNotReadmitDescendants,
mismatchedRetainedProjectionRecoversTargetDirectory,
retainedProjectionRecoversLostViewRoot and
retainedProjectionRecoversRootLostDuringModelReset cover rejection and recovery. The
affected Windows shared-directory host still requires real-entry validation.
projectionRecoveryTransfersToReplacementView covers replacing an invalid
projection while its coalesced recovery is queued.

First-use preview hint component review: FileDocumentPreview already owns the
preview toggle, ActionButton supplies its public activation, NoticeTip supplies
the shared informational popup, and BrowserHints/RuntimePaths own shared delayed
readiness and persisted completion. No new component is needed. The hint anchors
to the existing toggle and completes only when that toggle opens the preview;
programmatic opening does not complete it. ApplicationBehaviorTests::
previewHintRequiresThePreviewToggleAndPersistsCompletion covers readiness,
programmatic opening, explicit opening and persisted completion. Cross-window,
hide/reentry, scale, Windows/Linux and actual process-memory acceptance remain
pending until measured; compilation or quotas are not acceptance evidence.

Qt's own source and Windows diagnostic show QTreeView's operation uses an
unconfigured 250 ms QVariantAnimation plus before/after pixmaps; the public style
hint only enables animation, not its duration. FileTree now uses the matching
SDK's existing WidgetsPrivate interface to set 60 ms, retaining the native model,
selection and animation owner. FileViewportFade projects the same native pixmaps
and coordinates for both chrome bands; no duplicate snapshots, timer or motion
are introduced. This is private-ABI-coupled to the pinned Qt version. Restoration,
rapid reversal, async reads, every-frame band pixels and measured work/cancel/idle
memory on Windows/Linux remain pending.

Menu Soft shadow depth is halved by day and reduced to 40 percent by night;
dialog depth remains independent. Shifted Soft shadows fill their rounded inner
region so the offset does not reveal a gap. Pixel and resource validation pending.

The shifted dialog shadow exposed the Soft profile's hollow interior below the
panel. The shared Soft owner now fills its own rounded interior at the gradient's
inner opacity before the consumer paints above it; this preserves the offset and
avoids a second shadow/raster. PopupSurface hint gradients remain hollow. Pixel
continuity, small dialogs, clipping and both platform resource acceptance pending.

Tree duration correction: an isolated Windows Qt 6.11 private diagnostic observed
the native QTreeView animation object at 250 ms despite the 60 ms style hint.
The user-requested 60 ms and synchronized top/footer animation remain unfulfilled;
do not report style-hint assertion as duration evidence. Qt owns before/after
snapshots, while FileViewportFade projects model rows separately. A shared route
must preserve restoration and both original bands without duplicating geometry.
AppMenu retains its inline backing and input owner with a broader Soft gradient;
AppDialog's broad gradient is shifted downward. Menu anchor/dismissal, cross-DPI
pixels, actual presentation and measured resource acceptance are pending.

The previous Soft profile stretched a source plateau across the outside of the
dialog body, so its falloff did not start at the card edge. WindowShadowPaint now
owns the existing PopupSurface edge/radial gradient as the shared implementation;
hint parameters remain unchanged and Soft uses the real card boundary and a
120-unit spread. No retained raster is introduced; gradient paint time and actual
process memory remain pending measurement, along with reference visual acceptance.

AppMenu shadow-press dismissal was bypassed by the existing command-drag branch
accepting points outside bodyRect; drag admission is now body-only. Menu shadow
press and existing in-body drag require paired platform checks. WindowShadowPaint
exposes a reusable Soft profile; Popup and Surface retain their original slicing.
AppDialog uses it behind its normal shadow. The ineffective FileTree 60 ms style
hint has been removed. Visual and resource acceptance
are pending; the live-tree retained-cache fixture previously failed its cold-cache
precondition on Linux and requires separate investigation.

Tree disclosure animation uses Qt's native FileTree route; restore, unloaded
admission and tab handoff retain their synchronous transactions. The collapsed
arrow uses the floating-point slot center and row hover enlarges only the leading
glyph; trailing row commands retain their size and pixels. AppDialog overlays
add a broad shadow with the shared WindowShadowPaint source behind the existing
Surface shadow. Prior validated baseline had no tree animation, and reuse-tab
commit already suppresses it; Surface and popup shadows share the source but no
existing dialog role has the requested spread. The broad layer reuses the overlay
backing rather than a new full-window raster. Pixel, performance, memory and native
desktop acceptance remain pending.

ActionButton's flat Danger appearance brightens on hover and retains the existing
darkened press; the primary appearance and the shared glass-material state logic
remain unchanged. Proxy route horizontal and vertical gaps use the same six-unit
scaled metric; narrow layouts still use WrapLayout. Windows/Linux visual and
resource acceptance remains pending.

The developer panel exposes the six-digit update code while locked and places the
default maintenance password in the password placeholder. The shared proxy owner
supports an explicit direct switch and up to 32 ordered, individually enabled
routes, migrating the prior single route. Transport failures advance through
enabled routes; authentication, TLS and protocol failures do not trigger an
implicit fallback. Configuration changes cancel and restart the current transfer.
Selected Windows/Linux control, update and memory acceptance is pending; native
desktop interaction, measured mixed-window memory and actual route endpoints are
not certified by simulated transport tests.
Proxy row controls use empty-caption CheckBox sizing and the shared ActionButton
inline confirmation, with the title aligned to the settings surface's content
inset. Visual, confirmation, scale and memory revalidation remains pending.
The title switch uses the shared tooltip and successful settings receipt to state
the active proxy/direct policy. Removed row slots shrink through the existing
layout; confirmation retains a stable command slot to avoid wrap oscillation.
The 32-slot admission limit includes retiring rows. Revalidation remains pending.
The proxy title switch alone uses an 18-unit shared checkbox indicator and a
two-unit taller title-aligned slot; ordinary checkbox metrics remain unchanged.
The delete command starts plain and uses ActionButton's red confirmation state.
Cross-scale and desktop visual acceptance remain pending.
Windows Qt 6.11 isolated settings-page reproduction observed the first proxy
row move two logical pixels while the title remained stationary during repeated
add/remove operations. The proxy Surface now uses the same top-aligned content
layout as DeveloperSettings, avoiding redistribution of spare vertical space;
the real-page repeated-operation regression and visual acceptance remain pending.

Icon cache reads can authenticate an atomic index snapshot and its
digest-bound sealed value without waiting for the writer lock. The value and
index are revalidated after decoding; a missing digest, replacement or changed
index is never trusted by this route. One batch parses and rechecks its index
once, and a separate thread holding the process mutex cannot block a bound
read. Older records stay readable through the existing locked route. FileThumbnailCacheTests::
contendedIconReadUsesOnlyIndexBoundSealedRecords,
contendedPreloadRejectsASealedSlotReplacedDuringDecode and
legacyIconIndexRemainsReadableWithoutTrustingUnlockedMetadata cover lock and
replacement boundaries. SystemFileIconsTests::
cachedExecutableIsPresentOnFirstRestoredFrame covers the original first-frame
behavior with a contended lock. Paired platform acceptance remains required.

FileReveal performs no existence, canonical-path or Shell COM query on its
caller thread. Its accepted-request result is distinct from the asynchronous
completion signal; an unavailable path produces one failure receipt. Windows
selection reuses the previous Explorer-view/selection/fallback sequence in a
bounded helper; Linux retains FileManager1 selection. TitleMenuTests::
revealSlowInspectionDoesNotBlockOtherRequestsOrOutliveOwner and
revealFallbackOpensParentNotArchive cover independent receipt, owner retirement,
the eight-request bound, invalid paths and parent fallback. Native Explorer
activation and selection against a real external view remain separate evidence.

A tab close or close-others action reentered from a model structural signal is
queued as one whole transaction and guarded by the tab-structure generation.
The old header and view stay paired until that signal finishes; no timer or
directory read gates the normal close. FolderTabRecoveryTests::
closeDuringModelChangeKeepsTabAndViewTogether exercises both actions through a
real insert signal and verifies a later tab move invalidates the queued close.

Linux allocator diagnostic: the current owned three-tab QtTest workload still
exceeds the requested process-tree target. Product-name-aware helper accounting
is required before comparing its samples. One instrumented idle malloc-trim
measured a 13.276 ms call, USS 46.87 to 42.85 MiB, and 44.59 MiB after repaint;
this is diagnostic evidence, not permission to add a synchronous GUI trim.
The detailed scope, separate arena-max-one comparison and limitations are in
the 2026-11-22 memory optimization journal entry.

Closing the active folder tab restores an unavailable neighbor's retained
rows without waiting for its directory. FolderTabsTests::
closingActiveTabRestoresUnavailableNetworkNeighbor verifies that the neighbor's
own root and rows were actually loaded before the test switches away; the
Linux Computer root can also contain one row and is not evidence of that load.

An ordinary folder snapshot retains already-known capacity for its ancestor
drive without initiating the unrelated This PC capacity wave. A Computer-root
snapshot retains its existing capacity demand and available values.
FileShellPipelineTests::ordinaryTabSnapshotDoesNotProbeAncestorVolumeCapacity
checks both paths; full visual and process-tree acceptance remain required.

Address navigation review: PathBar already submits identities to FileBrowser;
cached navigation previously committed rows without requesting a native listing.
Use the existing LocalFiles reload lane for cached entry, including the empty
Computer identity. Keep retained first-frame verification and cold admission;
tab and page restoration route through FileBrowser, not the title strip. The
address context menu reuses AppMenu and the existing system-directory helper
and Explorer takeover bypass. Check clicked ancestor/Computer identity, cached
folder and Computer publication, and navigation without an explicit refresh.

The December 2 crash dump matches the archived Windows executable and lands
in LocalFileSnapshot::parent, resolving an index into the replaced row storage.
All snapshot index consumers now check model identity and the published index
range. Archive progress replacement disconnects the retired overlay from the
operation before closing it. The export does not identify the failed archive
receipt or prove which event triggered the stale index. Exercise old and new
indexes, an invalid 7z followed by another command, and creation selection
through the same FileBrowser output presenter after the committed listing.

December 3 installed-process dump (12:20:38, PID 8892) matches the installed
Windows image (PE timestamp 0x6b0e4035). The access violation at RVA 0x35beb7
is in LocalFileSnapshot::index while reading the child list through a parent
index. The current shared generation/range check already rejects that parent
before touching row storage. The regression calls index with the retired parent
both after an empty reset and after republishing rows. The preceding file-menu
activity in the log does not establish which event retained the index.

Identical pending artwork from normal painting and first-screen preparation
shares its existing bounded worker and helper request. Different size, content
stamp and cache-only policy remain separate. The shared owner keeps weak consumer
lifetimes and retires callbacks on owner destruction or revision cancellation.
FileShellPipelineTests::identicalArtworkRequestsShareInFlightWork covers the
admission contract; first-screen artwork, cancellation and real process-tree
memory/latency evidence are also required. Acceptance is pending.

Windows association discovery extracts native artwork during the existing
handler enumeration and reuses it when projecting Shell menu rows. The original
extension still contributes its last nonempty icon for each display name,
including handlers without a stable identity; fallback text handlers and
multi-selection admission keep their existing rules. The temporary icon map is
owned by the same disposable Shell request and retires with it.
FileShellPipelineTests::nativeAssociationArtworkAgreesWithFullMenu compares
native association rows and their artwork against complete menu queries.

Toast single-line layout measures the selectable label and the actual rounded
horizontal layout margins at each scale. ControlLifetimeTest::
toastNativeMeasurementDoesNotOrphanChineseLastCharacter checks both short and
long Chinese messages, including 114 percent, on the affected platform. Long
messages continue to wrap within the existing screen-width cap.

Sidebar visibility starts its existing transition before synchronizing the
preference file. The transition owner flushes a pending setting when it settles
or is hidden; ApplicationBehaviorTests::sidebarVisibilityPersistsBeforeTheNextWindowIsShown
also covers hiding the window during the transition.

The global system-command catalogue starts its existing asynchronous warmup
when its first owner is created, rather than only when the chooser opens.
FileShellPipelineTests::prewarmedCatalogueDoesNotGrowDuringFirstVisiblePopup
checks warmup starts before the first popup and that an already warmed,
unchanged catalogue does not insert or remove visible rows during refresh.
An extremely early opening before the initial discovery completes can still
expose incremental rows; no persistent catalogue snapshot is claimed here.

Linux Thunar configuration-defined custom actions are discovered through the
XDG UCA configuration rather than the unrelated GIO association database.
FileShellPipelineTests::thunarCustomActionsRespectSelectionAndQuotePaths checks
directory/file admission and quoting of a path containing whitespace and an
apostrophe. The isolated provider has bounded input and no resident GUI cache.
Arbitrary binary thunarx providers and other file-manager-specific extension
interfaces remain outside this provider and require native host acceptance.

## Memory result corrections - 2026-11-15

Evening follow-up: normal source measured16.16MiB private resident at35s;
installed minimized process retained23.01MiB. Neither meets the goal and these
are not matched-workload comparisons. Native HDR/EXR now shares adaptive binary
preview demand; thumbnail<=256 and display mapping/alpha remain unchanged.
Windows decode/preview tests passed, but disk exhaustion interrupted the full
selected run; real-entry, memory and Linux acceptance remain pending. See the
permanent journal for exact counters and WPR capture limitations.

Adaptive image preview follow-up (implementation prepared, runtime verification
pending): FileDocumentPreview replaces fixed1024 initial demand with physical
viewport demand. ImageView's existing detail route also covers resize/DPR and
retains fit mode on replacement. New DocumentPreviewTests cases are
imageDetailDemandTracksPhysicalViewportAndPreservesFit and
squareImagePreviewInitialPixelsFollowViewportDemand. Existing sibling/zoom,
single-window/workspace and production memory acceptance remain required;
theoretical pixel savings are not measured process savings.

Read the permanent [memory optimization journal](memory_optimization_journal.md)
before reusing historical numbers below. The approximately 13 MiB isolated-entry
results do not certify normal run.cmd startup. Historical PageRevealOverlay
acceptance claims are superseded: that route caused visual regressions and was
reverted to QGraphicsOpacityEffect. Current production cold/peak/idle targets
remain unachieved; historical subset passes must not be reported as completion.

## 2026-11-11 large PNG first-screen admission

- The real Linux 64-pixel tile workload exposed a missing preview for an
  8192-pixel RGBA PNG: its 128-row source band exceeded the existing 2 MiB
  streaming limit. For a power-of-two scale, FilePngStream now accumulates
  premultiplied source rows into bounded per-output-pixel sums instead of
  allocating that band. Other oversized factors and color-managed inputs retain
  their existing fallback. Randomized 16/32/64/128/256-factor images and the
  supplied 8192-pixel file match Qt pixels on Windows and Linux.
- The corrected real-size viewport workload
  `memory-menu-charge-linux-20261111-r2` completed both eight-window cycles,
  including that PNG. It observed 54.46 MiB private dirty and 91.89 MiB USS
  process-tree peaks with a 30.5 ms maximum sampling gap; heavy-work idle was
  44.70 MiB private dirty. These numbers do not establish the requested Linux
  memory target. Windows `memory-menu-charge-windows-20261111-r2` observed a
  61.25 MiB private-working-set peak and 110 ms maximum sampling gap.
- The native-menu icon cache used at most 1,856 bytes in the measured Windows
  workload and zero in the Linux workload; it is not a meaningful idle-memory
  target in these scenarios. Existing pixel and lifecycle coverage remains.

## 2026-11-11 current mixed-workload measurements

- Windows eight-window run `memory-stream-png-windows-20261111-r7` completed;
  observed process-tree private working-set peak was 60.97 MiB and its
  maximum sampling gap was 109 ms. The later single-window run observed 49.75
  MiB peak and 32.39 MiB after heavy-work idle, with a 625 ms maximum gap.
- Linux eight-window mounted-path run `memory-stream-png-linux-20261111-r7`
  completed with 58.73 MiB private dirty and 94.43 MiB USS observed peaks;
  maximum sampling gap was 297 ms. Its single-window counterpart settled at
  45.36 MiB private dirty and 89.97 MiB USS after heavy work.
- The verified same-fixture native ext4 run
  `memory-stream-png-linux-ext4-20261111-r2` completed with 61.18 MiB private
  dirty and 92.58 MiB USS observed peaks, maximum sampling gap 478 ms, and
  maximum recorded tab readiness 115 ms. The owned fixture was removed after
  the run. These sampled peaks are lower bounds, and the target remains open.
- The diagnostic single-window mapping run
  `memory-stream-png-linux-single-regions-20261111-r1` observed about 23.63 MiB
  anonymous private dirty, 17.64 MiB heap private dirty, 11.89 MiB private-clean
  CJK regular/bold font mappings and 18.62 MiB private-clean Qt Gui/Core/Widgets
  at its highest captured main-process USS. These categories overlap neither
  each other nor a claim of unreclaimable memory; the measured binary includes
  the test acceptance entry and is not a retail-build measurement.
- `linux-retail-idle-20261111.json` separately samples the current
  BUILD_TESTING=OFF binary on an owned desktop with isolated configuration.
  At 20 seconds the main process used 21.27 MiB private dirty and 53.07 MiB
  USS. The acceptance command-line flag suppresses integration and update
  startup, and this idle-only probe is not a workload or package acceptance.
- The isolated single-window `memory-linux-stack-cache-zero-20261111-r1`
  experiment disabled glibc's exited-thread stack cache only in its own
  processes. Its observed heavy-work idle was 44.17 MiB private dirty and
  88.82 MiB USS, versus 43.37 MiB and 88.12 MiB in the comparable mapping
  run. It shows no memory improvement and is not product configuration.

## 2026-11-11 folder sharing and archive-result attention

- FilePropertiesPage owns the single-folder share control and submits through
  FileShellCommands' bounded helper. Windows reads existing share state and the
  stopped-service registry configuration; enabling a stopped Server service
  requires a clear user confirmation and OS elevation. The Everyone permission
  control offers read and full, preserving other principals. Multiple shares or
  unreadable state remain explicitly unavailable. file_share_contract exercises
  creation, permission changes, stale receipts and removal against a simulated
  NetAPI backend; the stopped-service cancellation check uses the real service
  without changing it. Real enabled-service and Linux sharing remain unverified.
- Compression publishes its committed archive path through the same result
  receipt used by extraction, so FileBrowser's shared attention owner can
  locate and flash it. 7z and ZIP menu regressions plus all browser modes are
  required on both platforms.

## 2026-11-11 window-shadow diagnostics

- Explicit log export records bounded Qt window, dialog overlay, surface shadow
  and Windows native shadow/owner geometry and visibility without window titles
  or paths. The reported orphan-shadow screenshot has not been reproduced; this
  adds evidence for the next occurrence and does not assert a repair.

## 2026-11-10 retained startup system artwork

- The prior thumbnail-demand optimization skipped the SystemFileIcons cache
  readiness barrier for details and tree, allowing generic icons to paint before
  already-persisted association artwork. All browser modes now retain the
  shared barrier; TileThumbnails' separate preview budget remains unchanged.
  The cold retained-snapshot first-paint regression covers all three modes and
  a partially populated icon cache. Windows/Linux acceptance is required.
- A later real report showed per-file shortcut artwork falling back on startup.
  Retained snapshots and live directory loading both require the shared cache
  barrier before the first populated frame. firstFrameRestoresPerFileShortcutIcons
  covers three view modes, both startup paths and distinct persisted item keys;
  current-source Windows/Linux gates and real-entry acceptance remain required.
- The same presentation transaction prepares missing visible Shell artwork,
  not only previously persisted entries. The uncached shortcut cases cover all
  modes and both startup paths. The first-frame diagnostic against the local
  Programs folder checks visible real shortcuts on an owned desktop; it is not
  evidence of another host's compositor or installed application.
- Physical icon records are not a cache hit unless the encrypted index can be
  acquired and authenticated. A lock left by a dead process is removed through
  QLockFile's owner check and retried before declaring a miss; byte statistics
  enumerate the bounded cache directory without taking the writer lock. Real
  misses use one framed helper session per existing artwork worker lane, reuse
  the PID across adjacent batches, and retire it with that lane. The real Programs
  probe must pass twice without fallback rows, while the cache diagnostic reports
  current disk records and actual bytes.
- A page may retire while that asynchronous preparation owns no view yet.
  ApplicationBehaviorTests::diagnosticsCanRetireAViewWhileArtworkIsPreparing
  blocks both artwork workers and exercises retirement with diagnostics enabled;
  the field-raster move test waits for the public restoration boundary before
  using the view and still checks every painted anchor during the operation.

## 2026-11-10 tile selection size

- FileBrowser's shared status reads selected file sizes from the existing model
  role and formats them with the same FileModel formatter as the size column.
  Multiple files show their sum; selections containing folders or unknown sizes
  do not claim a total. FeatureControlsTests covers selection and mode changes
  and the real local-file metadata path. The earlier tile-only checks passed on Windows
  and Linux at source fingerprint `481fd6ffc0972d7245c44b8758d5fedad90c7e2eca9f5238cbf74aeadbe6fae4`;
  the browser and single/workspace memory contracts passed on both platforms
  before adding the local-file test, with the product source unchanged.

## 2026-11-10 tile thumbnail model reset

- FileTiles retains its charged visible thumbnail demand through model resets
  and rebuilds demand on the next paint. The reset and zoom-slider regression,
  thumbnail contract, and single/workspace memory contracts passed on Windows
  and Linux for source fingerprint `a76e8b12c1794fdf2521f8d6e1c4fd36bd8e1e561e03317aa0be2eee2a4c5fe9`.
  The user confirmed on 2026-11-10 that the real-directory zoom no longer flickers.

## 2026-11-09 external memory audit and real retirement

- `measure_total_workload.py` records Windows kernel private working set beside
  private commit and RSS for the same verified process tree. Missing residency
  omits that sample's aggregate instead of publishing a partial sum. Linux USS
  remains a separate platform metric. `test_native_memory_regions.py` exercises
  actual touched private pages without trimming or reading target contents.
- The normal-entry mixed workload dismisses context menus after the existing
  `MenuShowProbe` observes their actual Show event; asynchronous native admission
  cannot be certified by a fixed 250 ms dismissal timer. The original failed
  capture remains under `dev/artifacts/memory-audit-20261109-installed`.
- Single/workspace memory fixtures now record `after_window_destroyed` after
  actual host destruction and deferred deletion, asserting that the host and
  native shadow bitmap leases retired. A hidden window sample alone is not
  destruction evidence. Windows/Linux affected contracts remain required;
  diagnostic cache ablation is explicitly excluded from normal acceptance.
- Thumbnail pixels belong to the live FileBrowser workspace, not one temporary
  tile view. Details/tiles replacement preserves the existing raster cache key;
  the last workspace and standalone tile consumer retire the existing memory
  LRU. Windows/Linux view-replacement, last-consumer and in-flight cancellation
  regressions cover both reuse and destruction without a second raster cache.
- External workload receipts require the requested Qt PASS plus the matching
  single/workspace mode, disabled automatic trim and final natural-idle sample.
  A SKIP, missing report or incomplete replay cannot certify a successful run.
  Linux namespace privilege-drop restoration forwards only the four explicit
  workload configuration keys, with environment-isolation regression coverage.
- The valid 2026-11-09 Linux normal-entry replay completed, but its post-image
  allocator retention remains under investigation: approximately 63.6 MiB free
  arena space after 32 seconds idle. A passing behavior replay is not evidence
  that memory optimization is complete; CPU-affinity diagnostics are separate
  from normal performance acceptance.

## 2026-11-07 folder-tab caption ownership

- NavigationSplitter submits one geometry allocation per sidebar animation
  step with the same endpoints, duration and easing. SideNavigation's content
  hint cannot impose a minimum during that transition. Shared viewport batching
  was rejected when the tile raster and matched motion checks regressed; list,
  tree and tile retain their previous pixel paths. Regression: sidebar width
  no-recoil, exact tile raster and real host motion cost.
- Native helper client pools use the established one-second idle retirement
  policy without changing active credits or transport isolation. The attributed
  Windows single/multi-window fixtures distinguish resident/committed bytes,
  native thread count, live backing stores and released shadow scratch.
- FileTiles resolves the same font and tile metrics once per active viewport
  paint. The scope is keyed by view and zoom, restores its predecessor on exit,
  and leaves label geometry and projected paint fallback unchanged. Recheck
  exact tile pixels and measured scroll, resize and sidebar frame intervals.
- File-operation receipts distinguish Linux desktop handoff from completion.
  The native copy/move fixture waits for actual output and source state, and
  tests one toast per receipt with distinct messages grouped independently.
  For same-folder copy, the isolated Thunar fixture chooses the provider's
  native Rename action and verifies both the original and duplicate bytes.

- TitleTabBar labels and their pooled close control use one visible-body
  vertical interval. Tight glyph bounds center Latin, CJK and descenders rather
  than the font line box. Silhouettes and public radii remain unchanged.
  tabGlyphsAndCloseShareTheVisibleBodyCenter checks rendered ink at 85-200%.
- Native menu tree insertion merges stable identities at every level. Explicit
  pending roots and derived child groups cannot form two Open With entries,
  regardless of arrival order. Repeated leaves keep one command. Regression:
  explicitNativeRootsAndTheirChildrenHaveOneIdentity plus real-popup single-group
  checks before and after late discovery. No new grouping or changed labels.
  Real-entry checks assert an admitted Open With group is interactive, including
  while its child data is pending. Interactive geometry compares clipped hit
  regions only for a real scroll viewport with remaining vertical range; menus,
  horizontal escape, settled edges and overlapping visible slots still fail.
- The native folder Explorer command is built once with its Shell artwork and
  shared by root, association and final replies. Cold entry never publishes an
  artwork-free variant that only becomes complete after reopening. Regression:
  folderExplorerArtworkIsCompleteAtEveryQueryPhase and first-popup child icons.
  Early native root descriptors also copy their existing HMENU bitmap through
  the same bounded menuBitmap encoder as the final walk; they do not wait for
  another open to acquire already-available native artwork.
  AppMenu presentation entries own menu-created source actions. A child-content
  replacement retires rows, original actions and connections together; borrowed
  application actions survive and can be presented again. Regression:
  menuClearRetiresOwnedCommandsAndPreservesBorrowedActions covers repeated single,
  paired and borrowed command rebuilds without orphan QObject growth.

- FilesPage root context menus prepare native root identities through the
  existing early service reply before constructing the popup. Selection changes
  during a right press can prepare the exact context before release. For Windows
  listing, association data binding is deferred until after root publication.
  Only potentially visible roots encode artwork in the early reply. Actual
  QueryContextMenu roots prove applicability; late replies do not change the
  visible root. contextPopupWaitsForNativeSnapshotAndNeverChangesVisibleRows
  covers cold files, folders, mixed selection, blocked workers and late refresh.
  scriptRunnerNeverLeaksIntoFolderOrMixedContextAtEitherAdmissionPhase checks
  the native PowerShell runner at early/root and full completion boundaries.

- Non-file pages unbind the browser and restore the ordinary caption. Returning
  restores the same descriptors, active tab and lock state. Regression:
  nonFilePagesRestoreTheNormalCaptionAndKeepTheTabSession.
- Sorted result reveal uses one shared viewport-intent generation. Explicit
  tree disclosure or scrolling supersedes pending positioning and cancels
  its running automatic scroll, while the existing flash can remain in place.
  Regression: dateSortedRevealYieldsImmediatelyToTreeDisclosure plus existing
  date-sorted and archive-receipt checks.
- Windows external shadow growth uses the successful native layer submission
  receipt from the pinned platform plugin. Resize invalidates stale receipts;
  UpdateRequest and Paint alone cannot grow it. Native contraction is unchanged.
  Verify committedShrinkContractsBeforePaintButGrowthWaits and the exposure
  fixture; actual composed display pixels remain a separate acceptance scope.
  Native position-only commits translate the existing footprint independently
  from growth admission, even if resize painting is still pending. They never
  publish larger shadow pixels. Regression:
  nativeMoveTranslatesCommittedPixelsWhileResizePaintIsPending covers both move
  directions with updates disabled, then permits growth only after submission.
  partialBackingStoreFlushCannotAdmitUnpaintedGrowth exercises an actual tiny
  QPA flush into the old backing surface after native growth. Full native dirty
  coverage is required before its size receipt can admit shadow growth.
  Empty-static-region resize releases the old backing DIB before replacement;
  Qt still copies explicitly retained static pixels. The native fixture reports
  OS peak commit and verifies those retained pixels independently of the window
  shadow ordering checks.

- WindowFolderTabs owns one metadata-only session per physical window. Main
  sessions persist through RuntimePaths; independent sessions never overwrite
  that record. Middle folder activation in views, favorites and addresses uses
  the same admission entry. The outgoing tab remains selected and interactive
  until the root, saved expanded families, first-viewport artwork and saved
  anchor are ready; the tab identity and restored view then commit together.
  Superseding activation, read failure and owner destruction retire the pending
  transaction without exposing an empty or structurally incomplete target.
  The preparation-user barrier retires before the restore callback runs; the
  callback must emit `restorationReady` itself and may not rely on a later model
  signal or a test-side `settleRestoration()` call to position an expanded tree.
  The prepared descriptor has a separate lifetime and remains available through
  that callback, so the restored target consumes the prepared rows instead of
  releasing the old view and entering a second asynchronous empty-view pass.
  Returning to one tab
  restores the normal caption. Cold restore retains first-screen verification.
  A same-window directory identity reuses and immediately activates its existing
  descriptor. Cold tree restoration admits saved expanded families before
  attaching their first visible row layout; directory readiness drives this
  transaction without timers or painting suppression. Missing cached rows are
  admitted by the native reader; only a failed read retires a saved expanded
  branch. Computer-root and nested cases include a deleted branch. The fresh-process
  FieldRasterTests::inactiveTabsRestoreBeforeTheirFirstSubmittedRows and
  liveTreeTabKeepsScrolledAnchorInEveryFrame capture every first/intermediate
  frame in all three modes, not only the final scrollbar.
- Unlocked vertical drag uses the existing FileDelegate preview through
  FileDragSource, and returns to reorder when brought back into the caption.
  Escape, hide, ungrab and deactivation retire its one-row preview. FilesPage
  supplies the shared ChildWindowHost layout factory; source removal requires
  a successful unchanged-generation receipt. Fresh children consume their
  initial state once, while ordinary reuse still navigates the live child.
  Distinct detached windows share a bounded geometry key and no tab persistence.
  Regression: verticalDetachUsesSharedPreviewAndCancelsWithoutChangingTheSession
  and detachCommitsOnlySuccessfulUnchangedReceiptsAndUsesTheSharedChildHost.
- TitleTabBar paints only the active tab's connecting silhouette. Inactive tabs
  retain neutral hover feedback and recess around the active bottom feet, with
  no gap between adjacent layout rectangles; the hover fill has a two-unit inset.
  The public Theme::actionRadius owns the inactive hover radius. The active
  inverse lower corner adds the three-unit gap and shares its adjacent hover
  corner's center, preserving an equal radial gap through each bend. Public
  button styles remain unchanged. A five-unit top inset and equal six-unit text
  insets preserve the silhouette. Hover keeps every tab rectangle fixed. The
  pooled close control follows a complete short label with a two-unit gap;
  where space is constrained it replaces the ellipsis tail and clips text
  before the command bounds. It never crosses the tab edge. Bottom and side hover
  insets use the same gap; the caption's continuation is painted independently
  on the first physical card row without changing the curved fit. Lock-to-label
  clearance is six units.
  Text width is measured on the actual widget device: four to eight Chinese
  glyph widths with room, compressing toward three only under width pressure.
  TitleBar's shared physical-pointer route retires
  hover on content entry without polling or per-tab observers.
- ToolTipTarget resolves virtual header text and its visible tab rectangle into
  the existing tooltip owner. A demand-only transparent continuation carrier
  paints the same active path across exactly one physical row at the card edge.
  Caption and continuation share the visible horizontal strip and PixelPaint's
  edge-fade curve. Only overflowing sides fade inward over eighteen units; there
  are no arrow buttons or raster masks. Wheel input uses SmoothScroll's scalar
  adapter. Fully offscreen active tabs retire the connection, preserving the
  card outline outside the strip. Geometry changes, overflow, unbind and collapse
  update or clear it. Title menu native exclusions contain only
  actual ActionButtons, including commands added after attachment; container gaps
  remain native caption. Cross-platform acceptance does not certify desktop
  presentation or native-input gestures.
  Caption/session references are weak in both hosts; the header may be destroyed
  before the session without leaving its continuation or observer attached.
  Regression: sessionCleanupSurvivesCaptionBeingDestroyedFirst plus cold-process exit.
- The existing caption and two menus share one transparent width-reveal owner.
  Collapsed content consumes zero width; popup operation retains its anchor.
  Full status text and the four-unit trailing gap remain protected. Regression:
  FolderTabsTests::commonHoverRadiusAndActiveInverseCornerRemainConcentric,
  FolderTabsTests::overflowConnectionIsClippedAndRetiresWithTheOffscreenTab,
  FieldRasterTests::horizontalEdgeFadeMatchesTheSharedVerticalCurve and
  folder_tabs_contract; cross-platform and measured
  process-memory acceptance remain separate gates before publication.

## 2026-11-06 motion, popup topology and fade commit follow-up

- Current-selection admission also gates saved native leaf and ordinary group
  descriptors before their asynchronous query completes. Preferences are not
  applicability evidence. The established OpenWith loading interaction remains
  explicit; file_shell_pipeline_contract covers both saved descriptor shapes.
- Catalogue mutations use MenuList's persistent top-row identity and pixel
  offset transaction; removed identities clamp the prior scrollbar position.
  Optional special commands follow one disabled shared separator, without model
  resets. Real FilesPage catalogue submenu/held-scroll replay runs five cycles.
- Title display uses the optional application short_name (CRF here), retaining
  the version and full product identity for packaging. Caption and title-menu
  button layouts use Theme::captionButtonSpacing=4; template export replaces
  an inherited alias with the new product name.
- SystemFileIcons owns per-file shortcut artwork through the existing disposable
  helper and shared cache. Explicit-size Shell image-factory output avoids
  helper/UI DPI disagreement; fallback native handles are released in the helper.
  The cold shortcut fixture compares exact Shell pixels before Explorer warmup.
- Windows GPU demand uses the existing monitor worker with a native PDH query,
  explicit warmup/unavailable stages and bounded scratch. Disable/hide/exit
  retire the query; Linux unsupported capability remains explicit. Native
  gpu_counter_contract verifies the provider here, not every remote GPU driver.
- FileTiles scopes already-painted background reuse to one viewport paint,
  with alternating rows excluded. Exact old per-cell erasure comparisons cover
  day/night, DPR1/1.25/1.5/2, selected rows and scrolled wrapped labels.
  Empty/nonlocal thumbnail paths are rejected before MIME classification and
  inactive selection avoids geometry lookup. Matched Windows night tile p95
  improved from55.4ms to25.2ms; remaining long frames are retained, not called
  a universal60Hz result. Receipts: tile-background-matched-windows.txt and
  tile-background-tray-linux.txt under dev/artifacts/menu-crash-20261106.
- The tray fixture must wait for the requested root identity before selecting
  its child. Linux's single computer-root row otherwise satisfies the old row
  count too early. Its initial root was invalid in the focused receipt; after
  admission,301 descendants and scroll400 pass on both platforms. The original
  failure is preserved; no directory-model behavior or timeout was relaxed.

- User export CRoundedFrame-logs-20261106-2 records UI-thread stack overflow
  0xc00000fd. The offline unwind resolves the exact prior runtime images from
  the retained native package and rejects mismatched PE timestamps; its trace
  is under build/user-menu-crash-unwind-20261106.txt. A stack overflow is not
  treated as proof of every reported performance symptom.
- AppMenu and MenuList each own one synchronous pointer reconciliation
  transaction. Native entered notifications use the same MenuList entry instead
  of assigning hover independently. Nested popup show/close/leave cannot
  reenter the current row notification; a synthetic viewport Leave is emitted
  only for an actual outstanding under-mouse state, cleared before dispatch.
  FileShellPipelineTests::popupTopologyCannotReenterARowTransition was red at
  depth8 and green at depth1; popupPointerRetirementDoesNotReenterTheSameList
  covers an overflowing list, preview replacement and held scrollbar moves.
- Shadow opacity animation is not a second geometry authority. With native
  sync suspended it reuses lastTargetRect, including opening frames; committed
  contraction and post-paint publication retain ownership. The new
  openingFadeCannotPublishUnpaintedGrowth regression was red at970x655 against
  an850x575 presented target. Preserve proposal, mixed-axis, exposure, fade,
  suspension, multi-window and retirement checks. Native commit tests do not
  certify atomic DWM presentation; a visible capture needs separate permission.
- Theme field rendering reuses one stack painter across the existing128x16
  tiles. Two inline cache-key/color records classify only mathematically exact
  opaque RGB8 uniform fields; gradients, fractional channels and rounded edges
  retain the precise path. No extra raster, thread, timer or pixel quota.
  Paired1280x800 DPR1/2 old/new hashes match; precise scratch demand remains
 24576 bytes and exact flat demand can avoid those buffers entirely.
- Field precision fixtures now inject explicit fractional card gradients;
  production neutral-card coverage asserts the requested absent center halo.
  The three outdated halo-dependent failures also reproduce on the unchanged
  renderer, recorded in original-renderer-characterization.txt under
  dev/artifacts/menu-crash-20261106. No precision thresholds were relaxed.
- resizeScrollAndNavigationCost exercises a1000-item normal template host in
  both themes, all three scrollbar views, resizing and sidebar animation.
  Theme/brightness/DPR and process counters accompany timings. The matched
  original-renderer sample is original-matched-motion.txt. Its sidebar duration
  includes an explicit180ms observation interval, not a frame-time metric.
  Standalone normal-entry480-size traces retain transient mismatches, long
  outliers and geometry-only scope instead of claiming final convergence is
  continuous visual acceptance. Required acceptance also includes popup,
  shared-control, application, appearance, field and single/workspace memory
  contracts on both platforms; current final-source receipts remain required.

## Current launch, menu and filesystem regression contracts

- Local request lane selection and This PC root classification share the DOS
  namespace lookup in FileLocations. Common targets use 512 UTF-16 units on
  the stack. Only an insufficient-buffer reply allocates the previous 32768-unit
  maximum, and the buffer dies with the query. No path result is cached. HGFS
  mapped drives are admitted to the remote lanes without opening the volume.
  Windows read-only Z: acceptance verifies its actual root receipt.

- Windows nested shadow submission copies only the presented raster, using the
  source DIB stride for each row. Its exceptional scratch budget is exactly
  raster width times height times four and ends with the synchronous submit.
  The owned 1024x768 to 80x60 regression measures 19,200 additional bytes
  and verifies immediate retirement. The ordinary settled path is separate.
- Closing the last child during its opening shadow fade cancels the animation
  without a completion signal. Native shadow destruction now clears that
  phase before reconciling shared scratch ownership, including when the main
  window remains visible. The owned close regression failed before the fix
  and passed after it. The Windows multi-window contract recorded shadow CPU
  storage at the idle checkpoint falling from 4,263,304 bytes to zero. This
  is owned bitmap capacity, separate from OS residency and process peaks.
- Title status publishes geometry, paint, accessibility text and tooltip only
  when the formatted sample changes. Font scaling still invalidates layout.

- Windows This PC default verb is part of the reversible file-manager
  registration. Existing open/explore commands alone left the merged shell
  default at `none`. The isolated registry contract covers the explicit verb.
  The production log-export action uses the same independent browser entry as
  external opens and selects the generated archive. TitleMenuTests exercises
  the real export action through selected rows and rejects external URL opens.
- Windows title memory uses the native private working-set counter on supported
  systems, with bounded page enumeration for older hosts and scratch diagnostics.
  The measurement is for one PID, including all windows in that process.

- Windows ordinary-window shadow eligibility now reconciles in both directions
  at the shared native move settlement. Previously syncShell only submitted
  ineligible states, leaving a transiently hidden normal shadow waiting for a
  later move. Normal eligibility additionally requires updates enabled and the
  current logical/native client size to match the committed content frame.
  Owned native-message regressions cover top-edge offsets 0/7/32, release with
  no later movement, transient eligibility loss and no shadow before the first
  content commit. Existing shrink/growth, exposure, suspension, stacking and
  resource-retirement cases remain selected. Windows ShadowCacheTests passed
  26 cases with 0 failures and 3 platform-only skips; evidence:
  dev/artifacts/shadow-settlement-final-20261104.txt. This is isolated native
  contract evidence. A separate owned native-message test passed the half-snap,
  maximize and fullscreen exclusion and return-to-normal transitions. Physical
  slow-drag/DWM reproduction and final rebuilt application acceptance are pending. The separate startup preparation regression remains
  tracked and is not declared resolved by this shadow result.

- Shared dirty submission now belongs to WindowServices for every Qt top-level
  QWidget, including ordinary popup/widget windows and frameless hosts. The
  previous LayoutRequest-only bridge missed state-only updates. Five isolated
  baseline routes were RED: programmatic state, mouse release, keyboard,
  standard header sorting and native WM button header sorting. The common
  observer now coalesces normal Qt dirty synchronization after update/layout
  and input delivery; it does not force full-window repaint or require another
  pointer event. Recursion is guarded and queued context/metadata retires with
  the window. Windows frameless+ordinary-widget routes and clean-input,
  coalescing/empty/later/layout regressions17 passed/0 failed; logs:
  dev/artifacts/shared-dirty-submission-20261104.txt. This is private-desktop
  native-window evidence, not physical-input/DWM or Linux acceptance. Shared
  Linux checks, normal rebuilt entry and resource/cost acceptance remain due.

- Startup revalidation is silent. Saved ancestor rows establish path identity only,
  so entering an ancestor requests its complete directory listing.
  FileSynchronizationTests::persistedFirstScreenRevalidatesWithoutReplacingTheView
  checks both rules across all three views.
- Startup first-screen persistence (user authorized): FileStartupSnapshot stores
  at most512 visible rows including ancestors and256KiB encoded metadata in the
  existing RuntimePaths encrypted location transaction. It does not scan or
  mirror the directory. Schema, identity, parent ordering and byte/row limits
  are checked; invalid/missing records retain ordinary interactive loading.
  Partial screens are explicitly startupPreview. LocalFiles seeds the existing
  identity model, preserves raw roles and the shared hidden-entry policy; after
  show, native receipts reconcile external additions/deletions without replacing
  the view. Bounded volume hints reuse FileVolumes, not a second capacity owner.
  TemplateWindow's shared whenPresentationPrepared handshake waits only for
  cached presentation, using presentationPrepared; startup showSavedState and
  taskbar/tray ApplicationWindowPolicy restore consume the same barrier before
  showing and after mapping final geometry. Native verification never gates it.
  Suspension cancels the one-shot request; policy generation/lifetime guards
  retire superseded restores without reactivating a hidden page.
  Three-mode first-shown-frame and external-mutation/resource regressions were
  added. Compilation/runtime/cold-process acceptance is still pending.

- 2026-11-03 source hang capture proved a dynamic tile-grid/selection mismatch:
  SelectionBand used invalid QListView::gridSize as a one-pixel stride. The
  shared FileTiles visible enumeration now uses minimum cell geometry and
  deduplicates native identities. Windows 10k-row / 1200x800 marquee reads144
  visible entries in1ms; tile contract35 passed /0 failed /4 fixture-only skips.
  Existing cross-mode selection and edge-scroll focused cases4/0 including
  init/cleanup. This is not Linux/native-input acceptance. The original user
  hang snapshot and exact-text-matched offline symbol mapping remain under
  dev/artifacts/source-hang-20261103-203502 and build/release/hang-203502.
  Diagnostic snapshot followed by clean exit is not an exception-crash finding.


- Directory completion now publishes both the directory row and one contiguous
  range of existing child rows on the first completed admission only. An already
  loaded unchanged refresh does not rescan every child. Child admission depends on parent loaded
  state, so parent-only dataChanged leaves standard Qt projections stale.
  The isolated standard-proxy regression was RED on Qt6.11 and is now GREEN;
  directory admission, connection order and 10k sparse identity cases also pass.
  Linux computer-large restoration acceptance is still pending. This reuses
  the existing model signal, with no timer, cache or full proxy reset.

- Night card halo saturation is capped at the authored #2488B2 default HSL
  saturation before its 1.45 material gain. Increasing color-wheel saturation
  cannot further amplify this halo source; lower saturation still weakens it.
  Hue follows the selected accent; 1.8x geometry, 42% blend and whole-window
  coordinates stay fixed. Background decoration and day behavior are unchanged.
  Windows private AppearanceTests analytic field and rendered hue cases pass;
  cross-platform integrated acceptance remains pending. No new allocations.

- Latest night foundation raises neutral RGB by3/255, without changing the
  decorative55% blend or halo source/strength. Palette and halo inputs are
  evaluated before this neutral base lift. Day remains unchanged.
- Card halo now uses uniform1.8x global-window scale and authored42% peak.
  Its dedicated opaque field already contains the card foundation; precision
  and legacy raster routes no longer overlay the same40% foundation again.
  This makes42% the final intended halo blend instead of attenuating it to25.2%.
  Resolved cards also avoid the unnecessary composite raster; shared scratch
  acceptance now requires the24KiB stripe buffers only for that route.
- Late-request characterization found that an earlier painted frame could
  swallow a newer request queued in the same batch. Evidence:
  dev/artifacts/layout-late-request-red-20261103. The shared owner retains its
  existing one-queued-commit behavior without guessing that an empty or earlier
  frame acknowledges a later layout. Experimental frame-revision state was
  removed. Repeated requests still coalesce; latest-request and empty-update
  regressions remain required. Current combined validation is pending.


- Latest night decoration uses the actual accent hue in every lobe, without
  hue rotation. Different authored lobe strengths and55% foundation blending
  retain soft spatial shading. This supersedes the earlier +/-20 and endpoint
  bias choices; day colors, foundation1/6 and card halo40% stay unchanged.
- Structural-frame deduplication now advances only on a root paint within an
  UpdateRequest dispatch. An empty update or an offscreen grab cannot cancel
  the queued real frame. The new empty-update regression complements the
  existing no-duplicate-submission check. Current validation is pending.


- Latest user choice restores night multicolor after inspecting the off preview.
  Decoration blends at55% with the existing foundation before the independent
  central halo; endpoint sources mix25% toward the actual-theme middle source.
  The authored +/-20 palette remains the outer bound. Day, foundation1/6,
  card40%, uniform scale and whole-window mapping stay unchanged. This selection
  supersedes the temporary off-preview note below; current acceptance pending.


- Current user-requested visual preview disables only the night multicolor
  background producer, retaining the authored foundation and independent central
  halos. This temporarily supersedes visible +/-20 decoration for review; the
  narrowed source palette remains available if the user restores decoration.
  Day variation, card40% strength, uniform scales and whole-window mapping stay
  unchanged. The disabled branch skips palette interpolation rather than adding
  an overlay. Preview is not yet a publication approval of this visual choice.


- The other authorized CRF chat's latest EXR/preview inputs are integrated for
  verification: decode-pipeline/plane reuse per compressed image, header-only
  dimensions through FileStatistics/owned helper and the shared properties row.
  The user-approved global preview admission is now normal4..36, with0 severe
  memory-pressure pause. Physical/commit headroom and CPU estimates share one
  sequenced budget; old receipts cannot override newer pressure. Queued paused
  demand subscribes to the existing ResourceMonitor and resumes without mouse
  or paint input, then unsubscribes. Cache8MiB and codec128MiB/32MiB budgets are
  unchanged; active process/worker overlap has a larger, resource-bound demand
  formula. New contract checks and real throughput/peak acceptance are pending.


- Directory completion now publishes the directory row's provisional/deferred
  state through standard dataChanged before directoryLoaded. A plain Qt proxy
  deterministically remained filtered without that notification; RED evidence:
  dev/artifacts/shared-layout-commit-red-20261103/model-admission-red.txt.
  This complements the projection-ready ordering contract; Linux Computer-root
  large-zoom restoration still requires the current-source rerun below.


- Latest user-approved night decorative endpoints are actual accent +/-20
  degrees, reduced from +/-33.48. This supersedes the wider values below.
  Foundation tint stays 1/6, card halo strength 40%, uniform scale 1.65x/1.25x
  and whole-window mapping. No day palette is changed.
- Shared layout-to-frame admission now belongs to WindowServices' existing
  application observer. Only LayoutRequest delivery resolves the owning
  FramelessWindow; nested content layouts and the shell share its coalesced
  requestPresentationFrame path. TemplateWindow no longer owns a page-specific
  commit. A frame revision skips the queued repaint if Qt already dispatched a
  newer frame. One scalar revision and at most one queued callback per window;
  no timer, per-control observer or raster is added. Initial RED and focused
  probes: dev/artifacts/shared-layout-commit-red-20261103. Final acceptance is
  pending; the adversarial lost first request does not establish the user's
  complete physical-input event sequence. Native idle-child and title-toggle
  click regressions independently cover no-pointer-movement message admission.


- Side-by-side v0.34/new appearance review retained the original night material
  blue correction for central halos. Source spectrum symmetry and final pixel
  family bounds remain separate checks; neither requires deleting this bounded
  optical calibration. Foundation tint stays 1/6, card strength 40%, whole-window
  mapping unchanged, uniform card scale 1.65x/background scale 1.25x.

- The user explicitly retained whole-window coordinates for card halos. The
  existing shared window mapping remains unchanged; do not recenter per card.
  Latest card halo strength is 40%, with uniform scale 1.65x in both axes and
  edge falloff. Background remains 1.25x. This supersedes the 36%/1.45x input.

- Final night RGB field now derives hue from the positive decorative palette
  mixture. Neutral foundation, 1/6 common tint intensity and positive spatial
  contrast intensity are calculated separately. The old signed mean-chroma
  subtraction generated hue 125.93 degrees from accent #2488B2, despite a valid
  +/-33.48-degree source palette (rendered-night-hue-red-20261103).
  renderedNightDecorationsStayInsideTheActualAccentHueFamily checks the public
  final background and card fields across six accents (including the user's #1F84B2) and three brightnesses;
  source-palette symmetry alone does not certify final pixels. Existing images,
  masks and cache budgets are reused; no per-window field owner is added.

- Latest stronger theme-centered decorative family keeps source hue endpoints
  +/-33.48 degrees and gain 1.8. The middle, actual-theme source contributes
  at 1.00 instead of 0.82 of the field's base blend strength in night only.
  The source decorative spectrum remains centered on actual accent. Central
  halo materials retain the original bounded night optical blue correction;
  removing it caused a cool-blue-gray to gray-green visual regression. The
  correction stays inside the retained source-family half span.
  Foundation tint remains 1/6; card halo remains 40%; the fixed field/mask allocation budgets remain unchanged.

- Sidebar no-pointer-movement click signals/current page passed both Qt and
  direct Windows client-message paths. A separate retained-dirty characterization
  failed because replacement content never painted (page-content-commit-red-20261103).
  TemplateWindow.preparePresentation now uses the existing coalesced exposed
  requestPresentationFrame owner, as restoration already did. This commits after
  synchronous layout, not after movement, with no timer or per-page redraw code.
  The regression observes real page paints/backing store across all five pages,
  expanded/collapsed navigation; suppressed first UpdateRequest is an explicit
  adversarial state, not proof of the user's exact native event sequence.

- Latest halo geometry uses strict uniform coordinate scaling, including edge
  falloff: background 1.25x and card 1.65x relative to the original 1.4/7.0
  profile. Both axes use the same scalar, preserving the original ellipse
  aspect ratio. Card center remains 40%. Two process-wide 4608-byte
  masks reuse the existing 48x48 fields, adding 4608 bytes total, no per-window
  raster or preview-time geometry work. Corresponding pixel formula is updated.
- Public Windows recycle and permanent deletion now enter the existing native
  operation lane with requester HWND, one batch, native progress/error/decision
  UI and cancellation. Permanent deletion no longer uses recursive Qt removal.
  History redo recycling uses the same adapter. Only the pre-existing bounded
  Shell PIDL receipts remain; no private file contents or backup policy is added.
  Locked temporary-file RED is retained in delete-native-ui-red-20261103.
  Failed LocalFiles operations report immediately even during pending directory
  refresh; successful model settlement retains its original ordering.

- 03Nov earlier decoration and shared halo range passed the Windows and Linux
  appearance contracts at source 2e4c571c40a12bcde94dd55ed55d0f8e55ae2cbe7b5573198f0d94875f39e924.
  Evidence is retained under dev/artifacts/night-stronger-broader-20261103.
- Directory receipts carry their existing LocalFiles request generation into
  FileDirectoryModel. An older parent result cannot retire or overwrite a newer
  admitted child; a later parent result still retires a genuinely removed child.
  One quint64 per existing cached node is released with that node, with no new
  cache, worker, timer or pixels. RED regression is retained under
  dev/artifacts/stale-parent-admission-red-20261103. The deterministic pending
  and complete cases passed on Windows/Linux; Linux first-menu pending admission
  also passed with the actual destination assertion, not just row count.

- Night defaults retain accent #2488B2, hue spread 0.60, foundation tint 1/6,
  card center 40%, decorative local gain 1.8 and source hue family centered on
  actual accent +/-33.48 degrees. The independent 0.65/2.8 and 0.35/1.65
  falloff edits are superseded by the uniform-coordinate profiles above.
  Day materials retain their original path.
- Pending native commands use ActionButton.setCommandPending: normal stable
  presentation while QAction remains disabled until native admission completes.
  Truly unavailable commands retain disabled appearance. Pages cannot own the
  pending presentation property; the shared-control adversarial gate rejects
  that bypass. Pixel/blocked-input coverage belongs to FeatureControlsTests and
  first-show metadata to the actual FileHitTests cold context-menu regression.
  Linux's retained 113-pass/one-failure popup run is kept under
  dev/artifacts/popup-pending-linux-first-failure-20261103. The diagnostic run
  recorded six first exposures while queries were pending. The acceptance
  observer now snapshots first exposure once and logs subsequent shows instead
  of allowing a later re-show to overwrite its first-frame state. A subsequent
  ready state cannot make the first-exposure pending assertion pass.
- Native UIA traversal stress retains both original 48-round data sets in
  FileAccessibilityTests. Synthetic and filesystem providers have separate
  serial CTest contracts, so the full pipeline executes both without sharing
  the directory-synchronization contract's process time budget. The standalone
  filesystem diagnostic took about 102 seconds; the earlier aggregate timeout
  remains preserved. No traversal, pixel, identity or memory assertion is dropped.

- 03Nov duplicate Open With: legacy group descriptors without category metadata
  reproduced two visible rows with the same group ID in the actual cold context
  menu. The shared command tree derives the owned category from stable identity;
  asynchronous reconciliation retires rows that move to another insertion slot.
  Legacy leaf selections also share one pending group descriptor. Saved choices
  and ordering remain intact. RED evidence: duplicate-openwith-red-20261103 and
  duplicate-native-group-red-20261103; initial Windows fix evidence:
  dev/artifacts/menu-dedup-win-fixed-20261103. Final cross-platform checks follow.
- Native directory completion is distinct from visible filter admission.
  Repeating the same FileViewFilter source previously disconnected/reconnected
  its receipt behind native observers; a deterministic regression proves this
  ordering defect. An unchanged source now preserves its connection, and live
  browser restoration settles through directoryReady after filter invalidation.
  Snapshot handoff retains its native receipt route. RED evidence:
  dev/artifacts/projection-order-red-20261103. Original Linux computer-large
  restoration failure remains retained; final checks must cover that data row.

- 03Nov final night materials: foundation tint retains one sixth of its prior
  strength. The precise background producer removes five sixths of the shared
  chromatic wash while retaining spatial color variation; central halos fade
  smoothly at field edges. Card halo peak mixing was reduced from 82% to 50%.
  Local decorative chromatic variation has an independent 1.5 gain, preserving
  the multicolor appearance without increasing the shared foundation wash.
  Existing shared images and geometry remain bounded.
  Full Windows appearance, field rendering, workspace lifetime and sixteen
  bookmark behavior functions passed for the latest materials at dcb91dac.
  Evidence: dev/artifacts/final-bookmarks-card50-win-20261103. Linux checks remain
  selected separately from service-dependent native move rows.
- Bookmark group row clicks toggle the existing collection expansion state;
  the disclosure arrow shares that owner. Repeated row clicks no longer start
  rename. The trailing alias command retains the shared inline field, IME and
  submission behavior. Mandatory executable coverage now includes row/arrow
  single-toggle semantics, child visibility, no double-click rename and button
  rename; the old slow-click acceptance was replaced by the requested behavior.
- 03Nov real production selection: the separately authorized current-desktop
  SHOpenFolderAndSelectItems call passed through the actual ChildWindowHost and
  public Shell registrar to a second, previously unselected fixture file. Its
  selected model row, unchanged main browser, reuse and destruction passed.
  The registrar HWND matched the child HWND. No Explorer create/show events or
  new Explorer windows were observed, and no global association was modified.
  Evidence: dev/artifacts/system-selection-final-20261103-6dad9deb, source
  7ad4d7d3ab2d2cdbdb47b726b851803cd31c974f7900167709450123a45bca55.
  Private-desktop Shell lookup failures remain preserved; they are not silently
  relabeled as production-role success. Automatic role tests and this explicit
  real-entry test remain distinct scopes.
- Final 0.35 real-entry acceptance also verifies that the independent child is
  the foreground window after the system call. It passed at 52fb7710 with no
  new Explorer windows or passive Explorer create/show events. Evidence:
  dev/artifacts/system-selection-foreground-035-b66ac82b. This closes the actual
  system-selection/independent-window acceptance gap; publication still runs
  the separate extracted-package registered-command checks.

- 03Nov native transfer migration: public copy/move delegates to Windows
  IFileOperation, including collision decisions, progress, cancellation and
  system undo data. No private copy staging or overwrite-content backup is
  retained. At de1be038, eleven native tests passed, including long paths,
  shortcut identity, public-owner overwrite and closing the real native
  collision window while retaining the destination. Fixtures disable Shell
  undo recording to preserve the user's session-wide undo history. Evidence:
  dev/artifacts/native-transfer-cancel-20261103. Subsequent removal of legacy
  browser dialog wiring and migration of old history fixtures passed twenty
  history cases (two explicit platform/policy skips). At 83d4f277, twelve native
  cases and all three watcherless file-view modes passed. Copy completion
  notifies only its destination; move also notifies source parents, avoiding
  unnecessary source enumeration. Evidence:
  dev/artifacts/native-transfer-integration-fixed-20261103.
  Linux selects the current desktop through the shared window facts owner and
  probes the selected Thunar or Nemo D-Bus interface; KDE uses the
  interactive KIO client when available. Unavailable or ambiguous capability
  fails explicitly. Desktop handoff and started KIO unknown outcomes do not
  assert a file operation completed. NativeFileOperationsTests covers shared
  fact equivalence, provider signatures and KIO outcome handling; these cases
  require execution against the frozen build. Real KDE, GNOME and Nemo UI and
  cancellation have not been accepted on this host; GNOME and MATE have no
  verified public native transfer endpoint and remain unsupported. Nautilus
  FileOperations2 is explicitly private and must not be called by applications.
- 03Nov window-outline adjustment: the latest requested night strength is 75%
  of the original opacity (between original and the previously tested 50%).
  Day window outline uses the light card color at 50% opacity; popup outlines retain their separate public owner.
  The custom outline follows the existing theme fade progress, matching the native
  system-border transition without introducing a separate animation or timer.
  The latest 75% source passed the affected Windows appearance regression;
  Linux appearance validation remains pending.

- 02Nov real-system-entry repair: SID_SFolderView is a legitimate service
  identity separate from its requested IShellView interface. IShellView child
  PIDLs always resolve against the registered folder; a desktop-relative name
  may otherwise succeed with the wrong parent. Every manual selection receipt
  is checked, not merely the last callback. The authorized real API preserved
  failures and subsequently passed with the exact target and no new Explorer
  window. The strengthened real-entry regression uses FileShellRegistration's
  production IPC/selection owner and verifies the actual selected model row.
  Its 0.34 execution passed at f0aa1100f7fea261b0e96068432282c86fab45b5ac9e181f858f7d68a1c2a5ca;
  passive create/show observation recorded no Explorer folder-window events.
  Evidence: dev/artifacts/shell-takeover-review/real-entry-product-bridge-20261102.
  Ordinary isolated tests do not execute this separately authorized API probe.
- Windows publication always invokes the extracted browser-entry acceptance,
  including native HWND/UIA evidence, registered folder/Win+E commands, existing
  process reuse and committed-journal reentry. The publisher contract tests
  reject omitting that Windows preflight; Linux retains its own entry checks.
- 01Nov acceptance update: affected Windows and Linux synchronization, browser,
  hit, popup and runtime-policy contracts passed. Runtime inputs were frozen at
  d8c94d548663f17f586563d0a68a4b96a60593debba31e930253dc2c1f23c3b8;
  later test-only observation/readiness repairs were checked at
  2a47d5f14178af0512e11782f6bc49cbe2e2324c210a3c3b17622eed3be54273.
  Native pointer focus transfer cannot retire a command before its first press;
  a command row publishes only after all commands are assembled. The approved
  hidden current-desktop registration/selection probe passed. The signed local
  0.33 review archive c7ba2779696e passed extracted launcher, registered Win+E and
  Directory command, committed-journal reentry, HWND reuse and UIA selection
  acceptance. Public 0.33 was not replaced; no new version was published.
  Third-party direct Explorer APIs and reuse of existing Explorer remain an
  unresolved takeover boundary. A real system selection call requires separately
  requested approval because failure may create/activate an Explorer window.
- Test fixtures wait for the requested presentation before using row counts;
  retained Computer and target directories can have identical counts. Reset
  observers have scoped lifetimes and cannot reference retired view/local data.
- System namespace admission (01Nov, combined acceptance pending): the native
  helper requires SFGAO_FILESYSTEM and SFGAO_FOLDER, with an explicit Computer
  root. Virtual system locations retain their system handler. Windows registration
  owns Directory/Drive and explicit Computer/Win+E commands, never the Folder
  superclass. Transactional startup migration restores obsolete owned values,
  preserves original backups and foreign changes, and recovers interrupted writes.
  RuntimePolicyTests covers classification and successful/failed/interrupted scope
  migration. No Control Panel or other system window is opened by these tests.
- External selection handoff compares parent directories with the native path
  case policy in both command-line admission and the existing-instance channel.
  Windows case variants must retain every selected item and reach the existing
  instance; Linux remains case-sensitive. ApplicationBehaviorTests::
  browserLaunchChannelAcceptsNativePathCase covers both boundaries without
  changing registry scope or intercepting an existing Explorer window. This
  does not claim coverage of third-party direct Explorer APIs.
- Shell selection receipts use native path identity when merging or removing
  selections, so Windows case variants cannot duplicate a selected row or
  prevent deselection. FileShellPipelineTests::shellSelectionUsesNativePathIdentity
  covers add, remove and replace; Linux retains case-sensitive identity.
- View retirement unpublishes the active pointer before deleting native children;
  pointer/row owners detach while the view is still valid. Native QWindow moves
  and releases share the same SelectionBand session as viewport events. The first
  gesture after an unguarded breadcrumb popup is a required full-QPA regression;
  bookmark-only dismissal guards remain explicit. Combined acceptance is pending.
- 01Nov combined follow-up (acceptance pending): star-name queries use one
  demand-created FileStarResults projection in all modes. Top-level starred
  descendants remain independent occurrences; expanded starred folders retain
  their ordinary children. Native identities, edits, drops and selection stay
  with LocalFiles; two parent probes run concurrently and retire with the query.
  The source matrix requires the three-mode projection/model-tester regression.
- Breadcrumb context commands use PathBar's existing target identity and emit
  its existing independent-window request; AppMenu exists only while requested.
  Volume labels have one formatter/cache owner in FileVolumes. The isolated
  directory receipt supplies current-drive metadata before publishing its rows;
  remembered volume hints share the existing encrypted location preference
  receipt; painting performs no cache-file read or native query. Pending
  navigation retains its presented breadcrumb; cold roots use the same canonical
  formatter instead of raw drive aliases. LocalFiles construction, root-row
  insertion, mode settling and bookmark presentation retain the topology-completion
  path but reuse established capacity; the first construction probes only missing
  values. Application reactivation, topology notification and explicit user refresh
  probe capacity. Concurrent requests retain one active probe plus one pending
  replay, including the replay's capacity demand, without periodic polling.
- FileRowActions command presses enter SelectionBand at the native threshold.
  The viewport takes the mouse grab before commands retire; continued moves and
  release retain that same session. Windows/Linux focused checks passed at
  6d51108bcdfee3f2505a2b558e5b9bcf66f2c67555ad07c07aff31b89467e942.
- Requested navigation/history/selection update immediately while the presented
  root is retained until its matching receipt. Cancelled same-path presentation
  generations cannot publish old rows. Focused Windows/Linux checks passed at
  the same hash; combined regressions after subsequent changes remain pending.
- Native Shell registration is opt-in for a live file browser and runs in its
  disposable STA host. IShellView and IShellFolderViewDual copy selection paths
  over framed IPC into the browser's queued ensure-visible selection owner.
  The current-desktop hidden probe remains separate from private-desktop tests.
  Registration of an existing directory is not proof that a third party's
  direct Explorer creation for an unregistered directory is intercepted.

- Shell namespace admission is now lexical in the shared FileLocations owner.
  Native binding runs only through FilePathRequest in the existing disposable
  Shell helper. Address editing, external children and IPC preserve that boundary;
  Computer aliases normalize directly without COM. The matrix source gate and
  adversarial injection reject native calls in the lexical parser. Windows/Linux
  RuntimePolicy passed at c790a32f811059203d221a42ec05f2658cfa804e28891af79f16432b9a8e72a0;
  the preceding product-identical browser/file-hit checks also passed (only the
  cancellation test's completion barrier was corrected afterward). This does not
  certify direct third-party Explorer API capture or actual installed startup.

- 01Nov accepted batches (Windows owned non-input desktop / Linux isolated X11):
  directory synchronization and asynchronous system artwork contracts passed
  at e180312d23631484b721718b786d9a8bcd05d94b26d88c83cb70843aad613b93.
  Temporary image crypto releases the user-data lock before bulk encryption;
  concurrent authenticated envelopes and user records passed at
  4e9052aea38e3ba22cf020bec4fb8971a751ed061daab02f5b24feb553c20139.
  Disk slot allocation now commits its encrypted index before unlocking; the
  new cache-only contract covers a second writer/process restart, invalidation,
  encryption and corrupt-index/orphan recovery. Cache, tile and official EXR
  contracts passed at 82d500168516142f9a2d159bf29c21167c8f28cd2eea3062a13d148e97f813cc.
  Browser/synchronization/EXR passed again at
  9f28c060422ad900ec0ee5b1b0e5040327bd9033be1cce43c01b0bc9c7dcc77c.
  A denied cold directory settles restoration with an explicit error and can
  recover by refresh (POSIX permission fixture; not Windows ACL evidence).
  A 10000-row HDR view decodes only its 40 visible entries; its disk-cache return
  adds no source decodes/helper starts after clearing the in-memory rasters.
  Windows recorded 93 GUI heartbeats across initial/return loading. Evidence
  directories under dev/artifacts end in -20261101. These are affected automated
  checks, not installed external-entry or universal Explorer takeover acceptance.

- Hovered file commands (31Oct): FileRowActions is one viewport owner for list
  and tree. It instantiates only visible row commands and active bindings.
  FileDelegate allocates the right-aligned open/extract/star cluster together;
  the original star right edge remains fixed for short and elided names. Four
  pixel command gaps share native ActionButtons. Extraction calls the existing
  ArchiveFilesPage operation. Windows/Linux focused behavior checks passed;
  broader affected owner checks and memory sampling are in progress.
- ItemAttention settles the browser structure commit before choosing the nearest
  output, preferring one already in view. Reverse receipt order after date sort
  cannot force a needless excursion to a distant output. Three-view regression
  passed on Windows/Linux. Its two 1000ms cycles retain ordinary selection paint.
- Editable AppMenu owns its input-anchor cursor during external pointer routing,
  restores the ordinary menu cursor and preserves press/drag/release selection
  outside the input. Focused Windows/Linux editor/cursor/toggle checks passed.
- WindowHierarchy exempts a child exceeding either parent dimension before its
  overlap ratio check. The explicit importer regenerated only hierarchy output
  and provenance. Geometry acceptance passed Windows/Linux; affected native
  stack-band regression remains part of the next check batch.


- Directory migration (31Oct, acceptance in progress): LocalFiles now derives
  from cache-only FileDirectoryModel. Directory snapshots and capacity execute
  in disposable helpers; QFileSystemModel flags/stat calls no longer run in
  view paint/input. Native watcher registration is worker-owned; its completion
  enqueues a reread to close the admission/watch gap. Failed refresh retains
  published rows; confirmed missing directories retire the current location.
  Retained rows seed the same model before first paint rather than swapping a
  snapshot into a second filesystem model. Schema/type-change, sparse removal,
  async admission and external-mutation regressions accompany build-gate
  adversarial checks. Windows targeted external mutation matrix passed;
  complete browser and affected Linux acceptance are still pending.


- ItemViewAccessibility owns lazy native accessible-cell mapping retirement for
  all file views and MenuList. Layout/move/insert/remove and tree expansion commits
  reset the native row-slot cache; selection identity remains in Qt. A single
  activation observer keeps weak view references; inactive views bind no model
  signals and deactivation destroys the bindings. Active hierarchy reorder and
  activation/model-replacement regressions cover a reproduced row-slot mismatch.
  Windows live hang evidence is local under dev/artifacts/hang-review-20261031;
  root-cause acceptance still requires bounded native UIA traversal evidence.

- Runtime log retention follows the imported count policy: dated diagnostic
  families retain three files, including older dates when fewer files exist.
  RuntimeLog separately prunes only product-owned completed dumps older than
  72 hours by both filename timestamp and modification time. Startup and the
  first log receipt on a new UTC date enqueue maintenance without an idle timer.
  TitleMenuTests covers preserved old internal logs, active/recent dumps,
  invalid timestamps and unrelated files. Cross-platform acceptance pending.
- AppMenu routes the native popup's grabbed pointer coordinates back to its
  external input anchor, retaining the press through selection moves/release.
  Toggle anchors remain dismissal commands. PopupLifetimeTests covers address
  editing and existing keyboard/composition behavior; acceptance pending.

- EXR thumbnails: official OpenEXR3.5.2/Imath3.2.3 replace TinyEXR in the
  existing helper/cache. Frozen dependencies build offline; upstream DWA v1/v2,
  HALF/tiled/HTJ2K, independent ZIP/HDR/layer and alpha fixtures use
  exr_thumbnail_contract. Downloaded real environment maps also exercise the
  actual FileTiles view, cache and hide reclamation on each accepted platform.
  Explicit color metadata wins; missing metadata is a declared preview
  assumption. sRGB thumbnails are not an OCIO Output Rec.709 certificate.
  Deep compositing remains outside the flat-image thumbnail contract.
- Large EXR preview requests reuse one helper for up to four sequential items;
  the decoder limit remains one. `largeNativeBatchReusesOneHelperWithoutParallelDecodes`
  covers the admission and helper ownership; mixed-window process peaks and
  cancellation remain separately measured acceptance requirements.
- Large non-scalable Qt raster codecs use the existing256px native thumbnail
  helper rather than removing the16MP in-process allocation guard. The supplied
  5504x9523 PNG has a Windows end-to-end thumbnail test; that supplied fixture
  is not silently claimed as Linux evidence. Minimum tile grid gaps contract
  through FileDelegate metrics, shared by paint, hit testing and drag geometry.

- Tile zoom extends to400% through FileDelegate public limits. Legacy fonts and artwork sizes are retained; minimum grid gaps are tightened;400% doubles the old maximum artwork while
  retaining its font/check size. Preferences, mode reuse, grid and hit geometry
  use the same bounds. Image buckets grow lazily to1024 physical pixels under
  the unchanged8MiB per-view cache and two global workers; visible demand
  bounds resolution. Native video thumbnail backend keeps its existing256 cap.
- Archive artwork keeps its folder silhouette and now uses broad horizontal
  dark teeth and a horizontal open pull, following the latest reference. One
  public painter supplies commands and file artwork; small-size/DPR pixel
  acceptance requires visible dark zipper detail in both themes.

- Media filters retain stable FileTypes IDs independent of menu item order.
  Video/audio/image use the shared MIME filename catalogue without reading file
  contents; archives reuse the existing artwork suffix inventory. All three
  views share FileViewFilter and persistence checks.
- Computer-group bookmark rows allocate no alias action or connection; ordinary
  alias editing is retained. Address bookmarks declare ungrouped default
  placement in FileBookmarks; only explicit group creation/targeting adds groups.
- Network follow-up31Oct: user confirmed0.33 fresh server view. Explorer refresh
  also reduced its stale four-row inventory to the same three public shares.
  No additional enumeration/filter relaxation is justified by that stale image.

- FileLocations resolves Shell parsing names through native PIDLs: Computer is
  the canonical empty browser root, filesystem aliases retain their native path,
  unsupported virtual namespaces are rejected. Launcher arguments, IPC, address
  entry and independent window titles/keys share this owner. Regression rows
  cover Start-screen Computer CLSID/slash aliases, shell:MyComputerFolder,
  Downloads, invalid namespace rejection, friendly titles and same-root reuse.
- Independent file browsers request820x640 default geometry from ChildWindowHost.
  Shared screen clamping and saved user geometry remain authoritative; other
  independent page defaults are unchanged. Real-entry acceptance checks first
  size, canonical title/key, reuse and destruction.

- Launcher recovery delegates the process barrier to transaction owners, only
  before uncommitted rollback. Committed install/switch cleanup cannot reject a
  live runtime. Unit recovery tests preserve the rollback barrier; extracted
  package entry repeats folder open and file selection with a committed journal
  and the original process still alive.
- NoticeTip uses ancestor geometry rather than exposed parent paint regions.
  SideNavigation activates its hidden layout so the semantic update slot is
  valid before first expansion; tests cover opaque page children and discovery
  on About followed by another page with the sidebar initially hidden.

- Address-menu crash: local fatal dumps and a deterministic descendant-retirement
  baseline identify recursive findChildren during QWidget destruction. AppMenu
  now binds its input list weakly, admits only editor events and retires its
  global filter before destruction. Adversarial source gates reject both
  unguarded dispatch and recursive target discovery.
- Long anchored records: native QWidgetAction hints exceeded the fixed outer
  menu width. Public content constraints now apply before native action layout,
  with first-paint/list-rectangle checks at multiple widths/scales and authored
  bounds restoration on detach/scale.

- Address bookmarks reuse the lazy ordinary bookmark list, group creation,
  rename, native drag sorting and new-window commands. The popup body follows
  the editor width/position with six visible rows, preserves text/IME ownership,
  and auto-opens once per editing entry. Ordinary aliases are hover commands;
  address records intentionally omit aliases. Both collections use the same
  expanding inline confirmation and native row allocation.
- ItemAttention reveals committed extraction results after the existing model
  receipt, then paints two slow cycles across Details/Tree/Tiles. Tests require
  animated offscreen centering/clamping, ordinary selection geometry including
  tree branches, 1000ms cycles, bounded output identities, no idle owner,
  two animation loops and destruction on completion/hide/replacement.
- The eighth interaction axis is layout. Shared geometry probes inspect actual
  sibling hit slots on each paint and reject overlaps/parent or menu-body escape;
  adversarial overlap fixtures and all catalogue categories run through it.

- Mandatory interaction_ownership_contract covers every public catalogue API
  and every custom UI event adapter, including inline adapters. All eight axes
  (input, activation, selection, drag, editing, popup, retirement and layout) require an
  explicit owner/backend or non-applicability, executable evidence and CTest
  registration. Counts reject new branches/entries in existing components as
  well as new private components. Adversarial tests remove each component and
  each capability axis, add private handlers and remove executable evidence.
  This architectural inventory does not substitute for executing those tests.
- PointerInput owns custom drag threshold/session generations and cancellation
  on hide, ungrab, deactivation and disable. ColorWheel and IconGallery now
  use that cancellation owner; ordinary menu rows use its generation-safe drag
  session. MenuList retains Qt's model-view drag backend and shares native drag
  return/hover retirement through FileDragSource. Late old-drag destruction is
  tested after a newer press, across both paired buttons, submenus and themes.
- Theme's existing adjustment wheel policy hands inactive combo, slider, dial
  and spin-box wheel input to the containing scroll viewport. SmoothScroll and
  the native viewport still own scrolling; clicked focus still owns adjustment.
  The shared control lifetime case checks child and window delivery, numeric
  editors, unchanged values on hover and adjustment after clicking.
- PathBar uses TextInput's trailing ActionButton and the existing bookmark menu,
  model, delegate, rename, confirmation and native list sorting. FileBookmarks
  owns an independent empty address collection under RuntimePaths. System
  bookmark presets do not populate that collection. Acceptance verifies its
  empty state, current address insertion, independent persistence, native model
  reorder/reopen, text fill and submitted navigation.

- FileOperations owns affected-directory receipts across filesystem mutations,
  including native model renames and archive commits. Every LocalFiles model
  synchronizes only affected loaded directories through its existing Qt gatherer.
  Automatic rereads carry no user-refresh toast; operation success waits for the
  initiating model's queued rereads. Watcherless tests in Details/Tree/Tiles cover
  independent observers, copy, rename, move, undo/redo, create/delete, missing
  current-directory fallback, retained selection and archive create/extract.
  Baseline copy success left the target at one old row in every mode; the repair
  passes that baseline without manual refresh or filesystem notifications.
  The normal executable additionally verifies three modes in an independent
  ChildWindowHost: target rows precede its success toast, the main window does
  not duplicate that toast, and closing retires the target layout. Legacy menu
  order migration is separately exercised through a real AppMenu divider slot.

- MenuList explicitly separates retained selection from transient pointer paint.
  Command lists and bookmarks opt into transient paint; checked data, keyboard
  navigation and inline-editor ownership remain independent. History keeps its
  retained selection policy. AppMenu and file export share the native drag
  allocation owner; whole paired-row previews are bounded and drop indicators
  reuse ScrollStyle. Matrix rows require selection and drag-feedback tests.
  Pressed-pointer paint follows the current row across held movement; command
  previews use transparent public ActionButton content and PixelPaint rows.
  Dividers have independent persistent identities: one insertion boundary
  drives feedback, commit and reopening on either side of each divider.
  Qt-collapsed and hidden divider geometries are excluded from both paint and
  drop admission. Context targets retain selection for their owning popup's
  lifetime; replacement and destruction cannot restore an old row's feedback.
  Editor release preserves pointer hover through native delayed rename, while
  actual pointer exit retires transient editors independently of logical selection.

- LocalFileSnapshot uses LocalFiles::pathIdentity for both capture deduplication
  and lookup. This covers roots, expansion, selection and scroll anchors while
  preserving Linux case sensitivity. The mixed-case retained-directory baseline
  failed with an empty retained root before the repair. ApplicationBehaviorTests
  now observes every tree viewport paint across native taskbar restore and the
  snapshot/live handoff, including a bookmark-normalized Windows path.
- Windows Open With lists and invokes SHAssocEnumHandlers/IAssocHandler in the
  existing bounded helper, intersects handlers across file types and requires
  SupportsSelection for multi-selection. Linux retains GIO intersection. No
  application executable is hardcoded. Default selection initializes once;
  explicit unchecking survives reopening.
- AppMenu owns row dragging and keeps paired commands as one existing widget
  action. FileShellCommands owns bounded persistent ordering and retains the
  positions of unchecked/inapplicable commands. Public pointer replay verifies
  no invocation, recreation or dismissal during a row move.
- The machine-readable native_contracts inventory in file_browser_matrix.json
  requires type applicability, real text-editor execution, default preferences,
  remembered order, row drag, native path identity, taskbar handoff, real-entry
  menu lifetime and extracted-package entry checks. The adversarial checker
  rejects missing owners, tests, registration rows and contract identifiers.
- Real-entry menu inspection passed Windows/Linux at source
  5822588ca487cee8e9fc1d487237f8d1fdc296d51318a7062411abfb133e86e7
  before the final separator-block consistency repair/version preparation.
  Twelve openings covered Details/Tree/Tiles and day/night; retired popup/button
  pointers expired each time. Final validation must use the prepared 0.32 input.
- Installed PID 14912 was independently confirmed unresponsive on 2026-10-30.
  Three local-only inherited-handle snapshots were captured without termination.
  GUI CPU advanced while disk I/O remained stable; two unwind samples contain
  QWindowsUiaMainProvider::Navigate querying tree accessibility state. This is
  diagnostic evidence, not a certified root fix. User authorized continuing the
  other repairs and release if this historical hang cannot be safely resolved.
- The separate inherited fail-fast timeout was reproduced in an owned process.
  Its dump shows RaiseFailFastException -> NtRaiseHardError, before an exit
  notification. The native diagnostic importer now preserves caller error-mode
  flags and adds SEM_NOGPFAULTERRORBOX. A controlled twelve-child regression
  starts without that flag and requires both preserved flags and native dumps;
  it does not increase the failure timeout or disable the Windows crash case.

| Shared contract | Regression |
| --- | --- |
| Refresh uses the actual toolbar button, reports visible success in every mode and accepts the platform's native path identity (Windows bookmark lower-case vs native upper-case drive) | FileBrowserTests::unchangedDirectoryRefreshStillCompletesAndReportsSuccess |
| A favorite opened in an independent window shows existing directory entries and retains them after refresh in details, tree and tiles, including native path case changes while provisional ancestors become real | FolderTabsTests::bookmarkIndependentWindowLoadsAndRefreshesVisibleRows exercises the actual bookmark context menu and verifies visible model rows, not just the directory receipt. FileViewFilter uses the shared local path identity for both retained ancestors and admission. |
| A restored local directory that disappears retains its address and can be reloaded when it becomes available | FolderTabsTests::missingRestoredDirectoryRemainsAndRefreshesAfterCreation checks failure, repeated restoration, recreation and successful refresh. Invalid non-absolute local state remains rejected. |
| An explicit refresh publishes one receipt after its actual read; recursive filter refresh reports the terminal scan, while unrelated stale directory failures do not impersonate the selected tab | ApplicationBehaviorTests::mainWindowExplicitRefreshFailureHasOneVisibleReceipt and backgroundDirectoryFailureDoesNotReportAgainstAnotherLocation plus FileBrowserTests::passiveDirectoryFailureIsSilentAndExplicitFailuresStillAggregate cover the boundary: retained-tab/startup verification is silent, the keyed one-second deadline belongs only to an explicit refresh/disclosure, and equal terminal failures return to the shared Toast boundary and aggregate. FileSearchTests::recursiveFilterRefreshReportsItsFinalReceipt and recursiveRefreshCompletesOnlyLiveConsumersOfLatestScan retain the search contract. Real disconnected-provider acceptance remains pending. |
| Failure feedback never probes a missing or disconnected path on the UI thread, and a network location with an access-denied receipt is not described as a disconnected network | FileSearchTests::readFailureMessagesUseTheReceiptWithoutProbingThePath and cachedMappedVolumeClassifiesFailuresWithoutAReceiptHint verify distinct access-denied, missing, network-unreachable and unknown receipts, cached mapped/network classification and prompt lexical UNC formatting. Actual mapped-drive and real-entry acceptance remain pending. |
| An unavailable directory or network child reaches one terminal read receipt until explicit refresh, so restoration, context-menu preparation and Toast aggregation cannot form a retry storm | LocalFiles retains the bounded FileDirectoryModel error instead of discarding a non-missing provisional network node. FolderTabsTests::missingRestoredDirectoryRemainsAndRefreshesAfterCreation verifies the failure count remains stable before recovery. |
| Expanding an unloaded tree branch never paints retained children before the complete sibling receipt | FileBrowser records the disclosure while FileTree synchronously keeps the native branch closed; FileViewFilter::directoryReady commits the full expansion. FileSynchronizationTests::unloadedTreeDisclosurePublishesCompleteChildrenAtomically rejects any expanded paint with an incomplete child set. Failure/view retirement cancel the bounded intent without timers or masks. |
| A failed tree disclosure can be retried by an explicit new expansion after the directory recovers | FolderTabsTests::failedTreeDisclosureRetriesOnNextExplicitExpansion; failed automatic probes do not become a retry loop. |
| Unavailable visited tabs retain complete cached rows, expanded branches and scroll anchor | FolderTabsTests::unavailableVisitedTabRestoresItsRetainedRows and independentWindowRetiresOnlyItsOwnTabSnapshots cover the shared encrypted store and independent-window cleanup. FieldRasterTests::offlineTreeTabKeepsExpandedBranchesAndAnchorInEveryFrame observes each submitted frame; inactiveTabsRestoreBeforeTheirFirstSubmittedRows checks cold restoration and asynchronous tab handoff. The bounded cache may reject large snapshots or a full store; cold/no-snapshot paths, actual network delay and process-memory acceptance remain open. |
| A cancelled Windows size/move interaction releases the shared pointer owner | WindowShellTest::cancelledNativeSizeMoveReleasesSharedPointerOwnership replays cancellation on an isolated desktop. It does not establish the cause of an unrelated production hang or certify native snap and resize gestures. |
| A snapped window resized at its bottom edge restores its shadow without reverting to its earlier normal dimensions | The shared presented-frame owner reconciles an unchanged native backing-store receipt after Qt completes the matching logical resize. The authorized isolated native gesture verified the hit target, 40-pixel resize, shadow restoration and dimensions after moving; native_window_shell, shadow_cache, workspace and single-window memory contracts passed on Windows and input-isolated Linux on 2026-11-18. |
| Offline update actions are available during an automatic check without overlapping update operations | UpdateUiTest::titleOfflineActionsRemainAvailableDuringAutomaticCheck and UpdateClientTest::offlineImportPreemptsAnAutomaticCheck cover availability, handoff and cancellation. Manual checks and active update operations retain their existing exclusion. |
| Remembered disconnected Windows drive roots expose the existing disconnect command without waiting for a slow Shell menu query; a shown menu keeps its initial rows | FileShellPipelineTests::disconnectedRememberedDriveProvidesImmediateDisconnect covers a process-isolated remembered mapping without a DOS device. FilesPage snapshots known commands before popup; an actual disconnected remote host still requires native end-to-end acceptance. |
| A selected folder exposes the deterministic Windows Explorer Open With command before arbitrary native context-menu extensions finish | FilesPage supplies folder classification from its already admitted model; FileShellCommands::knownContextRows builds the same descriptor and system artwork without probing the selected path. FileShellPipelineTests::folderExplorerArtworkIsCompleteAtEveryQueryPhase asserts the row and icon exist before root readiness and remain one stable identity through native completion. |
| Mapped and UNC directory reads do not spend provider round trips on display-only casing and volume labels | FileShellCommands marks network-lane directory snapshots as structural; FileDirectorySnapshot skips component recasing and GetVolumeInformation for that receipt. FileVolumes remains the owner of volume presentation. Local paths retain the previous presentation metadata path. |
| Rich document preview adapts unreadable explicit text colors and Ctrl-wheel scales explicit font sizes | DocumentPreviewTests::richDocumentPreviewRespectsThemeAndWheelZoom exercises DOCX and ODT through the shared preview, including theme reversal; stressSeparatesImportLayoutAndPaint covers dense formatted runs. |
| An executable without an embedded icon uses the Windows application stock icon while branded executables retain their own artwork | FieldRasterTests::executableWithoutIconUsesWindowsApplicationArtwork compares the actual shared cache output with the system stock resource; TileThumbnailsTests::executableResourceArtworkDoesNotRequireAnAssociationIcon retains the branded path. |
| A file-row left press in an inactive Windows file view does not activate the window before a drag; every below-threshold release activates it, while non-row and overlay input retains native behavior | FileDragSource owns one native filter and weak view registrations. Release outcome, not equality with the transient foreground handle captured at press, decides activation. `inactiveItemClickActivatesOnRelease` covers text and artwork in details/tree/tiles; `inactiveFileDragDefersNativeActivation` retains movement, cancellation, blank-space and overlay boundaries. Physical cross-application drag acceptance remains separate. |
| An inactive Windows file-row native drag remains non-activating and below the existing foreground from accepted press through the complete nested drag loop, including passive tips, and cannot leave source capture/foreground ownership behind | FileDragSource adds WS_EX_NOACTIVATE to the exact source top-level at WM_MOUSEACTIVATE, owns one gesture-scoped GUI-thread CBT activation guard, and rejects source Z-order promotion through the same native filter. runNativeDrag confirms the session before QDrag can ungrab, then unhooks, releases capture and restores style/foreground before any hover work. FolderTabsTests::inactiveFileDragDefersNativeActivation attempts both activation and Z-order promotion inside the nested route for all three views and checks passive tooltip show; physical cross-application acceptance remains required. |
| Windows upgrades migrate only CRoundedFrame.lnk links that still target the same installation's inner runtime executable; foreign same-name links remain conflicts | DesktopShortcutService rewrites the owned link atomically to the stable root launcher and current icon/AppUserModel identity. DesktopShortcutTests::windowsMigratesOwnedInnerRuntimeShortcut plus foreign-file and Shell icon tests cover the boundary. |
| Offline package import hashes each copied chunk once and publishes that same proof, avoiding a second full archive read before normal installation preparation | ArtifactDownload accepts the already-computed signed digest only for its just-written owned partial. UpdateClientTests::offlineBundleRoundTripsWithoutNetworkAndRejectsCorruption covers valid and corrupt bundles without network. |
| Repeated live tab switches retain the submitted expanded tree, and saved presentation data remains usable when the same local directory changes native path spelling | FieldRasterTests::liveTabSwitchNeverPaintsCollapsedSavedTree observes every tree viewport paint during actual tab switches and checks snapshot decoding with Windows drive-letter case changes. This does not by itself certify compositor frames on another machine. |
| Native directory admission precedes root/expansion/selection restoration through the active view's common proxy; snapshot handoff retains its native completion trigger | ApplicationBehaviorTests::browserLaunchChannelForwardsSelectionIntoTheExistingChildHost; FileBrowserTests::pageReentryDoesNotPaintAnIncompleteTree; retainedTreeResetPublishesTheRestoredHierarchy |
| Paired commands do not borrow the vertical icon column; single-column siblings still align when any has artwork | PopupLifetimeTests::pairedCommandsDoNotInheritTheVerticalIconColumn; iconlessCommandRowsDoNotReserveAnEmptyGlyphSlot |
| A contextual popup dismisses on a parent-row press without activating that underlying row; real cascades keep their existing routing | PopupLifetimeTests::contextualPopupDismissalDoesNotActivateTheUnderlyingRow; contextualPopupOwnsHoverWithoutRetiringItsParentOrItself |
| Optional menu content minimum follows UI scale without clipping longer commands | PopupLifetimeTests::menuContentWidthIsScalableAndStillAllowsLongCommands |
| Nested plain commands can opt into a brighter hover without changing ordinary buttons or theme state | PopupLifetimeTests::embeddedRowCommandsHaveAnOptInBrighterHover |
| Bookmark leaves reuse the new-window callback; drive actions remain painted, other actions exist only on pointer hover; trailing commands have four-unit spacing | FileHitTests::bookmarkLeafCommandsShareTheNewWindowCallbackAndReserveTheirOwnSlots |
| Tooltip height and rendering share the same text layout; short paths remain one line at all supported scales | FileHitTests::tooltipPathHeightComesFromTheSameLayoutThatPaintsItsText |
| Common plus artwork has 90-percent optical extent in both raster paths with unchanged button slots | AppearanceTests::plusArtworkUsesSharedOpticalPaddingWithoutChangingButtonSlots |
| Bookmark header uses scalable four-unit spacing; default command rows retain eight | AppearanceTests::commandRowDesignSpacingTracksScaleWithoutChangingDefaultRows |
| Optional shared icon-to-label hover motion uses native metrics, leaves ordinary buttons unchanged, collapses on hide and releases its animation; repeated mouse click/exit does not inherit window keyboard-focus paint state | AppearanceTests::hoverLabelRevealIsOptionalAnimatedAndStopsWhenHidden; hoverLabelMouseExitDoesNotInheritTheWindowsKeyboardFocusMode; FileHitTests::bookmarkHeaderAddsTheCurrentDirectoryWithoutChangingSelection |
| Quick access can be unloaded, remains hidden on menu recreation and restores deleted default groups/items without dropping user favorites | FileHitTests::bookmarkHeaderHidesAndRestoresTheCompleteQuickAccessGroup |
| Hidden sidebar update notice keeps its semantic vertical slot, follows the boundary on expansion and retains dismissal | UpdateAttentionTests::hiddenSidebarRetainsTheSemanticUpdateSlotAndTracksExpansion; noticeDismissBodyClickAndDownloadSession |
| Legacy quick access upgrades default system ordering once without overriding later manual moves | FileHitTests::legacyQuickAccessAdoptsNativeOrderWithoutOverwritingLaterDrags |
| Current scroll supersedes queued layout before both taskbar and tray suspension in all three modes | ApplicationBehaviorTests::newestScrollBeforeMinimizeSupersedesQueuedLayout; trayAndTaskbarRestoreSelectedMidScrollInEveryMode |
| Disabled navigation commands retain right-click settings without enabling left-click or widening the address-bar trigger | FileHitTests::disabledHistoryButtonsStillOpenNavigationSettings; toolbarBlankContextTogglesAndReleasesHistoryControls |
| Special user folders resolve asynchronously in the isolated helper; warmed native artwork remains immediate and defaults use current-platform paths including Desktop and Music | TileThumbnailsTests::quickAccessLocationsLoadInTheHelperAndKeepTheirWarmArtwork; RuntimePathsTests::quickAccessUsesTheCurrentPlatformsStandardLocations |
| Night chroma and mapped central halo strengthen without changing day fields, geometry or source sizes | AppearanceTests::nightBackgroundChromaIncreasesWithoutRaisingItsLightness; mappedCardHaloUsesOnlyAModestSaturationBoost; nightHaloIsBroadAndDayRemainsUnchanged |

Bookmark header: bookmarkHeaderAddsTheCurrentDirectoryWithoutChangingSelection
checks the shared header commands on one row, encrypted-store persistence of
the current directory without changing file selection, retained menu and a
disabled command for the virtual Computer root. Windows/Linux passed with the
native submenu/check contract and popup_lifetime_contract at
a6292b5ae1d22158f28f334ace251ecabb839ffa243522a267aedf70457cb32f.
MenuCommandDelegate uses the shared check padding for its icon/text gap; it does
not add software-specific icon offsets or alter submenu invocation policy.

External filesystem mutation: file_synchronization_contract validates two
independent public browsers with a separate guarded mutation process, all three
view modes, batch/stepped deletion, same-name recreation, complete current-root
removal and retirement/restoration. Windows and Linux each passed 18 data rows
at b2315cc1d4e96d072e354455b32122070c16032c892968dcd65281035aadd01b;
file_browser_contract, popup_lifetime_contract and widgets_contract also passed
on both platforms. This reproduces stale expansion metadata and missed final
directory invalidation, not the historical installed-process crash stack.

Shared command receipts: PopupLifetimeTests::sharedCommandExecReturnsTheOriginalAction
locks original QAction identity and exactly-once invocation for wrapped pointer
and keyboard commands. FileHitTests::bookmarkAliasCanSwitchRowsWithoutCommittingTheOldEditor
also exercises the embedded command rather than bypassing it through a native action.

Native drag wheel and outside chrome: fileDragWheelAndEdgeScrollShareAllViewModes
consumes a Windows wheel message through PeekMessage without Qt dispatch, then
checks all three view modes, repeated ticks, edge motion, stable root outline
geometry across frames, and hook retirement. Ordinary nested targets remain
covered by nestedFileDropOutlineUsesTheResolvedParentForBothMimeKinds.

Ordinary and archive drops both delegate the complete transfer, including collision
policy and confirmation, to NativeFileOperations. The static mutation gate rejects
an application-owned replacement policy. NativeFileOperationsTests covers collision
receipts and platform behavior; archivePromiseDropsIntoEveryBrowserModeWithoutEarlyDataRendering
covers promise materialization in all three modes and source-child retirement before
the native transfer. suppliedArchiveDropsIntoAnExistingDirectoryWithoutChangingTheArchive
remains an optional read-only user-archive fixture; no original is extracted over.

PopupSurface owns pointer observations: a topology-generated parent Enter must
not replace a newer child MouseMove unless it agrees with the platform cursor.
PopupLifetimeTests::delayedParentEnterCannotReplaceANewerChildPointerPosition
locks both retaining the child on an old Enter and retiring it on a real move
to another parent row. systemMenuPreservesNativeSubmenusAndParentOnlyChecks
covers the actual platform-extension menu after its asynchronous refresh.

## Native Browser Commands And Archive Admission

| Contract | Regression / Evidence |
| --- | --- |
| Browser header uses the public menu command, not a second creation button | FileHitTests::browserHeaderUsesTheSharedSystemMenuCommandInsteadOfCreate |
| Native command choices keep a virtual model and stable popup geometry | systemMenuUsesTheVirtualPublicRowsAndPersistsChecksWithoutRebuilding; sharedCommandMenuKeepsLargeInventoriesVirtualAndStable uses 10000 metadata rows |
| Cold global choices include registered file-type verbs without first selecting a file of that type; actual invocation re-queries applicability; numeric verbs retain distinct labels and existing saved selections migrate | registeredCatalogFindsScriptCommandsBeforeSelectingTheirFiles; Windows merged Classes and current associations, SystemFileAssociations and common roots; dynamic provider-only verbs remain contextual. Registry enumeration is confined to the existing disposable helper, capped at16384 children/key,8192 unique classes,2048 rows and768KiB serialized metadata; handles close per key, no icon extraction or persistent observer; existing cancellation/deadline and1MiB parent catalogue budget remain. |
| Common catalogue defaults exclude specialised per-format management verbs while preserving cold script execution choices; full catalogue is explicitly selectable, persisted, and uses stable virtual rows; previously selected specialised commands remain removable | FileShellPipelineTests::specialCommandsRemainAvailableWithoutClutteringCommonChoices; fullCatalogueFilterUsesStableRowsAndRemembersItsChoice. Classification uses generic registration roots, canonical general verbs and registered direct script invocation, never translated caption blacklists. |
| Early registry metadata cannot suppress later native command artwork; attribute enrichment is charged against the same catalogue quota and cannot erase an already populated icon list | FileShellPipelineTests::lateNativeArtworkEnrichesTheEarlyCatalogue; old red build/menu-metadata-enrichment-old-red-20261106.log, new-green file_shell_pipeline_contract. |
| Application associations publish before third-party IContextMenu discovery in the same helper; pending groups immediately admit hover and a truthful loading child, and only association readiness releases Open With admission | FileShellPipelineTests::openWithIsInteractiveBeforeTheWholeNativeMenuCompletes; failedContextRetriesAfterTheFileAppears. At most3 staged receipts (associations, optional registry catalogue, terminal native menu), generation-guarded cancellation and the unchanged8-second total deadline, no extra worker lane or timer. Final provider failure does not discard an already verified association stage; normal invocation revalidates the exact descriptor. |
| Translated native drag events cannot overwrite the physical pointer used by row hover, including both scrollbar axes and85/100/150 percent scale | PopupLifetimeTests::floatingScrollBarPreservesButtonClicksAndTakesOverDragging asserts the original physical global pointer after threshold transfer; PopupSurface ignores delegated events as pointer-authority input. No geometry or artwork change. |
| A1000-row virtual menu keeps its hover identity at the real pointer through floating-thumb handoff and release | PopupLifetimeTests::draggingFloatingBarKeepsRowHoverAtThePhysicalPointer; native delegated events translate only local coordinates, preserving the actual global position. |
| Linux directory-default registration failures retain evidence at read/compare/load/set/write boundaries without retries or changed registration behavior | First full-scope failure retained in build/menu-followup-quality-20261106.log; isolated current-source round trip passed in build/menu-followup-gio-characterization-20261106.log. This is diagnostic coverage, not a claim that the initial intermittent failure was repaired. Final full-scope receipts remain separately required. |
| Floating scrollbar overlap preserves control click on release; left-button movement beyond the platform threshold cancels a button click and transfers to native thumb dragging, without moving controls or changing scrollbar artwork | floatingScrollBarPreservesButtonClicksAndTakesOverDragging; bookmarkRemovalKeepsItsMenuThroughConfirmation; realBookmarkChildExitUsesWindowRoutingAndPreservesKeyboard. ScrollStyle shares target resolution with PopupSurface hover reconciliation; existing per-bar ScrollMotion holds two guarded pointers and two coordinate anchors plus a gesture flag (under80 extra bytes/bar), no new object, raster, worker or timer; hide/cancel/owner destruction retire the gesture. |
| Native icons and cascades retain one parent-only choice | RuntimePolicyTest::nativeCommandTreesKeepIconsAndOnlyOneRootChoice; FileHitTests::systemMenuPreservesNativeSubmenusAndParentOnlyChecks |
| Internal/external drag wheel, native edge scroll and cancellation cover all three views | fileDragWheelAndEdgeScrollShareAllViewModes; externalFileDragScrollsEveryViewWithoutCommitting |
| Fresh native lookup uses stable descriptors and excludes CRF built-ins | RuntimePolicyTest::shellCommandsUseStableDescriptorsAndExcludeExistingCommands; shellInventoryRunsThroughTheNormalExecutableWithoutOpeningAWindow |
| Optional native choices use ordinary settings and no-op writes stay unchanged | shellChoicesUseOrdinarySettingsAndNoOpRemovalDoesNotRewrite |
| Native network-location defaults do not require enabling third-party commands | nativeNetworkCommandsStayAvailableWithoutEnablingThirdPartyExtensions; Windows read-only native-shell-inventory probe found addnetworkplace, Git, Code, Visual Studio and WizTree |
| Terminal aliases do not interpolate user paths as command text | nativeAddressesAndTerminalArgumentsKeepUserPathsOutOfCommandText; an isolated Linux executable fixture tests discovery without assuming a terminal is installed |
| Opening an archive creates one shared child with inline loading/password/retry | FileArchiveTest::archiveOpensItsChildImmediatelyAndPromptsForPasswordInsideIt; archiveReadFailureRetriesInTheSameSharedChild |
| Browsable link records cannot redirect extraction outside the destination | linkMetadataCanBeBrowsedButNotExtracted; internalLinksUseNativeSupportAndOutsideOrCyclicLinksAreSkipped |

Windows/Linux selected contracts passed for source e9178377b4ada921084092abdd425fcf8c0a577fa06b0b1d430cecea2c144e1d
before this documentation update. Native LAN authentication/mapping remains
unverified because no share endpoint was supplied. Native-query probes never
execute third-party commands or change system network mappings.

## Browser Chrome And Configuration Owners

| Contract | Regression |
| --- | --- |
| Header/footer preserve tree branch background | FileHitTests::deepTreeHeaderUnderlayKeepsItsLeadingBranchBackgroundContinuous samples both original bands |
| Footer projected row clicks preserve scroll and editors | footerBackgroundClicksSelectProjectedRowsWithoutScrolling in details/tree/tiles |
| Projected rows never inherit whole-view hover or selection | projectedRowsNeverInheritTheWholeViewsHoverOrSelectionState |
| Native drive artwork centers visible ink; folders and archives retain CRF artwork | TileThumbnailsTests::nativeDriveArtworkHasNoUnusedVerticalCanvasBias; foldersAndArchivesNeverScheduleSystemArtwork |
| Fixed physical selection gaps under scrolling and fractional DPR | FieldRasterTest::rowGapsKeepOnePhysicalWidthAcrossScrollPhases at 1/1.25/1.5/1.75/2 DPR |
| Blank-area properties target current directory without selection | FileHitTests::backgroundPropertiesUsesCurrentDirectoryWithoutASelection |
| One ordinary settings file; legacy values migrate without data loss | RuntimePolicyTest::windowStateMigratesIntoTheSingleSettingsFile; RuntimePathsTest legacy migration |
| Bookmarks authenticated through public storage, not page code | RuntimePolicyTest plaintext migration, corruption/key-loss/record-swap rejection, portable key copy; pinned codec drift test |
| Browser records consolidate into five authenticated BIN owners while preserving per-tab snapshot files | RuntimePathsTests::browserRecordsConsolidateWithoutLosingLegacyValues and failedBrowserConsolidationPreservesEveryInput cover legacy inputs, the five-file layout, old-runtime handoff and corrupted source preservation; shellSettingsUseTheirAppropriateStorage covers ordinary switches and preview placement. privateRecordsUseSeparateModuleBinsWithoutRewritingOtherModules, legacyEncryptedStorageRoundTripsThroughAnOlderRuntime and failedLegacyMigrationRetainsAllInputsAndRejectsUnsafeNamespaces cover independent records and authenticated handoff. Windows/Linux frozen-source acceptance remains required. |
| Draft nested storage flattens without losing data; native codecs exchange the same records | nestedDraftStorageIsFlattenedWithoutLosingPrivateOrOrdinaryData; portableBinExchangeAcrossNativeBackends with supplied isolated exchange root |
| Opening a submenu does not retain a selected face on its parent row | PopupLifetimeTests::submenuLifetimeDoesNotPaintItsParentAsSelected repeats child-to-parent routing and neutral-face pixel checks |
| Silent native helpers do not request the Windows application-start cursor | RuntimePolicyTest::hiddenHelpersPreserveCallerFlagsWithoutStartupFeedback; runtime ownership gate forbids private launch modifiers |
| Popup receipts remain outside menu text and keep one success queue without stealing input | ControlLifetimeTest::popupReceiptsShareSuccessToneOutsideThePopupWithoutTakingItsGrab; paletteCopyUsesSuccessReceiptWithoutReapplyingTheTheme in owned clipboard phase |
| Mid-tone cyan and magenta command labels remain light, pale fills use dark text | midToneCyanAndMagentaUseReadableLightCommandText; existing disabled/appearance checks |

## Bounded Popup Sizing And Tip Roles

MenuList uses Qt's column size hint (metadata/delegate metrics, no extra row
widgets) rather than QListView's generic default width. History reserves only
measured names and real command/date slots. UpdateUiTest checks full version
labels at initial and live 85-200 percent scales. UpdateCard requests idempotent
controller-owned inventory prefetch; a genuinely cold request maps its menu only
after the initial inventory completes, without a blocking wait, timer or transient
loading row. Cached opens map immediately. Pending requests cancel on repeat or
host retirement; late data cannot reopen a dismissed menu. Version labels keep accessible
text without repeating it as a tooltip. Theme::tipShadowStrength is shared by
hover and notice tips only: night 1.05, day .35; spread, other popup/window shadows
and ownership stay unchanged. WidgetsTest checks compact continuous symmetric
shadows at native DPR 1/1.25/1.5/2 and the requested per-theme strength direction.

## Shared Embedded Menu Interaction

AppMenu::addActionPair uses shared ActionButtons for Copy/Paste and Cut/Delete.
The file menu and toolbar use the same Paste command and clipboard glyph as
the address menu's Paste and Go button.
PopupLifetimeTests::pairedCommandsKeepIndependentAdmissionAndKeyboardFocus locks
equal nonoverlapping tracks, independent disabled actions, left/right focus and
exactly one activation followed by popup dismissal. FileBrowserTests checks the
actual context menu in all three modes. menuSeparatorsHaveVisibleContrastInBothThemes
and submenuArrowsUseThePublicLineGlyph cover the shared separator and arrow owner.

AppMenu reconciles tracked visible child controls from each grabbed pointer event
through PopupSurface; no timers or per-menu mouse redispatch. Leaving clears the
same state. MenuList, bookmarks and history use Theme::menuRowHeight. History has
no extra outer content margins or arbitrary name-column minimum; footer uses
AppMenu::contentInset. Its existing single row editor uses Danger and the common
circular menu indicator also draws unchecked hover slots. Dialogs share one
night-only 105/255 scrim (day 55/255). ControlLifetimeTest locks grabbed command
and icon hover plus backdrop pixels; UpdateUiTest covers spacing, slots, pinning,
selection and live scaling on both themes. Baselines reproduced missing hover,
weak night scrim and excessive history height before production changes.

## Night Interaction Contrast

ThemeAppearance owns accent-tinted hover, pressed and selection fills for all
shared flat controls and menu rows. Night fills use 30/44/52 percent accent,
bounded by existing text contrast limits; day colors and material fields are
unchanged. AppearanceTest locks a visible card/hover delta and distinct pressed
and selected fills, including accent/brightness readability. No per-widget color
override, extra cache or paint-time calculation is introduced.

## Candidate Discovery Presentation

Candidate authorization remains transport/controller advisory data, not a second
user-facing update result. Invalid/missing codes and inactive candidate slots use
the ordinary signed public Current/Available status for manual and hourly checks.
UpdatePresentationTest covers every advisory value and manual/automatic result;
UpdateUiTest checks the real UpdateCard against the same public presentation.
UpdateClientTest retains signature/origin, cache isolation and public fallback
coverage. Network/signature failures must not become a successful Current result.
Windows baseline reproduced the unwanted status before production changes.

## Non-Activating Visible Acceptance

build_environment.run_background owns hidden Windows/WSL console creation and
the read-only Windows desktop viewer lifecycle. WSL capture remains a real owned
Xephyr/xfwm desktop inside a private parent; direct automated WSLg mapping fails
closed. Native Linux keeps its EWMH below-layer host; explicit interactive use is
separate. verify_background_preview.py samples native foreground and z-order,
requires a visible viewer, validates its rendered Linux fixture, and fails on any
owned preview activation or placement above the foreground window. It uses no
system input. test_desktop_preview.py locks creation-time NOACTIVATE/WS_DISABLED,
PNG bounds/colors and absence of foreground activation calls.

## 0.24 Popup And Browser Contracts

- nestedFileDropOutlineUsesTheResolvedParentForBothMimeKinds checks external and
  internal MIME against the same resolved folder row used for transfer admission.
- leafTreeRowsDoNotReserveADisclosureSlot checks aligned sibling artwork/name
  geometry at three zooms, with leaf selection moved into the absent disclosure
  slot and shared click admission matching the painted circle.
- pendingViewAlwaysPaintsItsSurfaceAcrossModes checks opaque viewport pixels and
  enabled paint delivery during asynchronous restore and page reconstruction.
  FileBrowser never disables updates across an asynchronous enumeration boundary.
- bookmarksPersistDeduplicateAndRecycleVisibleCommands checks settings reload,
  duplicate suppression, native file activation, deletion without filesystem
  mutation, 1000 metadata rows and one recycled command editor.
- nativePropertiesUsesSharedDialogAndRetiresOnClose checks all three views through
  their real properties command, shared overlay sizing and content destruction.
- historyMenuUsesRealInventoryAndOneRecycledEditor checks retained geometry and
  inventory, selection/pin state, bounded editors and no UpdateCard activity
  during history metadata writes at six scales in both themes.

The affected native Windows non-input desktop and isolated Linux contracts must
pass before public publication; source checks alone are not visible acceptance.

## Exposure Resize Commit

Window sizing proposals remain rejected. Already committed Windows contraction
intersects the previous shadow target with current GetWindowRect bounds before
painting. ExternalShadowController owns this in shadow_presentation.cpp;
FramelessWindow calls contractNativeShadowToCommittedBounds only for its own
committed WM_WINDOWPOSCHANGED size changes. Per-edge intersection supports mixed
axes and left/top resize without expanding an unpainted edge. Hidden, minimized,
maximized and fullscreen policies are retained. The imported backend, bitmap
center fill, DIB cache and fades are unchanged; the header API is importer tracked.
committedShrinkContractsBeforePaintButGrowthWaits failed before the fix at an
850x575 shadow target versus a committed 750x495 target. It now covers immediate
contraction, proposal rejection, deferred growth, mixed-axis/position intersection
and final paint convergence. Expansion still waits for painting.

Both QWidget UpdateRequest and real
Expose-driven paints commit through FramelessWindow::commitPresentedFrame. The
exposure path queues one bounded post-dispatch commit with captured painted
logical/native sizes, revalidating current geometry before shadow publication.
It neither repaints the window nor changes shadow PNG center filling. Ordinary
UpdateRequest commits make the queued duplicate a no-op.
widgetShadowCommitsExposurePaintWithoutAnUpdateRequest was red at a 675x450
native target retaining a 625x425 shadow. It now covers alternating grow/shrink
and move, preserving widgetShadowFollowsPaintedSizeNotSizingProposal.

### Non-Input Normal-Entry Continuity Replay

By default `probe_isolated_resize.py` runs under `isolated_windows_desktop.py`
and refuses the input desktop before launching the source executable. It uses no
cursor APIs, SendInput, foreground activation or desktop switching. It launches
one owned normal-entry `--no-state` process, records its executable SHA-256,
replays 480 alternating native sizes/moves and retains intermediate geometry
observations. `--continuous --size-move-session` additionally replays native
enter/exit sizing notifications without waiting for each size to converge.
These notifications are not a physical mouse drag or a DWM capture.

Intermediate geometry may lag while the content backing store is still painting;
never classify final convergence alone as continuous visual acceptance. Existing
frame diagnostics now include current, painted and committed native dimensions.
`analyze_resize_trace.py` fails if a current painted native frame remains
uncommitted, or if no native frame records exist. Logical/backing/shadow candidate
differences are retained separately because a newer native sizing proposal may
arrive before the corresponding Qt geometry notification. A local 480-transition
baseline yielded 416 native frame records and zero current-painted/uncommitted
records; this is diagnostic commit-order evidence, not compositor pixels.
The real-input/DXGI continuous-frame gate below remains OPEN. The non-input
Windows desktop cannot certify that gate. This does not mean mouse injection or
a separate VM is necessary to record DWM: the reference programmatic SetWindowPos route
can drive a visible source window without moving the user's pointer. Explicit
--desktop-recording reuses this probe and FrameCapture's DXGI backend with a
bounded owned white matte and no input injection. Default invocation still
refuses the input desktop. No foreground, cursor or keyboard injection APIs
are added. Recording is cropped to the owned matte; intermediate scanlines,
failure images and drop counts are retained. Night-body/white-matte thresholds
are specialized diagnostics, not generic-theme or full-pixel proof. Growth
deficits are recorded separately; oversized shadow edges remain failures.

The first visible recording reproduced the old oversized shadow rectangle
(dxgi-shadow-no-mouse-01/failure-1.bmp). Directional contraction removed that
large rectangle in a subsequent sample, but dxgi-shadow-no-mouse-02 still
recorded 26 oversized-edge frames, up to 10 physical pixels, plus dropped
desktop frames. This is NOT a passed continuous visual gate. Independent HWND
content/shadow submissions remain an architectural acceptance concern; native
rectangle equality must not be described as atomic DWM presentation.

## Page Reentry And Night Halo

Taskbar relaunch metadata: ApplicationIdentity publishes the icon resource,
quoted public-launcher command and display name before AppUserModel.ID. Window
and verified owned shortcuts share this idempotent owner. The missing command
is characterized by build/taskbar-relaunch-before.txt. The native contract
windowRelaunchMetadataUsesPublicLauncher covers three new HWND lifetimes and
hide/show; repeatedWindowIdentityDoesNotRewriteNativeIcons also repairs a non-null
system fallback without redundant restore writes. Extracted-entry icon evidence
reads the command/display pair as well as native glyph pixels. These checks do
not certify Explorer's visible pinned-taskbar cache after real tray exit.

Packaged exit barrier: UpdateController stops and joins owned workers on the
application's aboutToQuit boundary, before QCoreApplication teardown can prevent
queued network abort delivery. Destruction reuses the same idempotent barrier;
late completions cannot publish or restart work. applicationQuitStopsHeldNetworkBeforeApplicationTeardown
uses a held injected reply (no external request). Red baseline: build/update-quit-before.txt.
The packaged process stack and link map identified UpdateController destruction
waiting on the live transfer event loop, not a Shell-icon property write.

The final night-card profile keeps the same opaque neutral base
under every card and maps only the root-aligned halo contribution. It does not
lower the opacity of the entire card over the multi-color root. Retired night
gradient/transparency branches and their switches are removed; day rendering is
unchanged. FieldRasterTests locks underlay independence,
source reclamation and existing precision/dirty-partition bounds.
mappedCardHaloUsesOnlyAModestSaturationBoost independently checks every mapped
16-bit texel for blue, green and magenta: only halo HSL saturation gains 20 percent;
the mapped falloff is now 58 percent; root background, base, hue/lightness and opaque alpha remain unchanged.

The 0.28 follow-up uses shared Theme hover/pressed colors in night mode rather
than fixed neutral fills. File artwork keeps the default blue ink against its
paper fill regardless of arbitrary accent brightness. Star ink is centered and
bounded during offline export; no runtime font lookup or per-button image cache.
ControlLifetimeTests locks ink bounds and accent-independent document artwork;
AppearanceTests checks mapped texels, night interaction contrast and day isolation.
Night interaction contrast also covers maximum surface brightness and a white
accent: shared fills retain readable normal text and distinct pressed feedback.
The luminance bound runs only when the theme changes, not per widget paint.

Tray hiding now calls the same FramelessWindow::showMinimized entry as the
caption button: the existing NativeWidgetHostAgent sends SC_MINIMIZE on Windows,
and Qt owns the Linux fallback. Attached native-owned independent children keep
the existing Qt branch, matching the reference destination safeguard; the native
command test also locks that exception without minimizing the parent.
Tray publication precedes hiding. A published tray preserves window placement and retires the page after hiding. If publication fails, the caption and taskbar fallback use native minimization.
prepareSuspension retires the separate shadow before the native body visibility
changes and before the DWM submission barrier, and rejects queued shadow commits
until restoration. The next committed frame creates the same opening fade.
trayHidePreservesPlacementAndCaptionUsesNativeMinimize verifies the caption sends the native command and tray hiding does not. suspensionRemovesShadowBeforeTheBodyCanDisappear
checks the pre-hide boundary and rejects repaint-driven shadow resurrection.
Page retirement is one generation-checked queued commit after native event
dispatch, not synchronous destruction inside a state notification. Restoring
invalidates superseded work. Rapid tray/taskbar restoration keeps the active
view alive across late state notifications; stable hidden cycles still destroy
views/models and record memory. No duration timer or retained hidden UI cache.
ApplicationBehaviorTests checks visible-page retirement ordering and selected,
expanded mid-scroll restoration. ShadowCacheTests checks repeated hidden/minimized
shadow retirement alongside the existing resize/exposure/activation contracts.
The asynchronous exit barrier is part of the same presentation transaction:
it calls prepareSuspension before hiding the body, then keeps the process alive
only for worker shutdown. ApplicationBehaviorTests::asynchronousExitBarrierKeepsTheEventLoopAlive
observes the actual Hide boundary and fails unless the external Windows shadow
has already been unmapped or destroyed. A later closeEvent or hideEvent cleanup
does not satisfy this ordering contract, because DWM may have presented the body
and companion shadow separately by then.
FileBrowser restoration scopes suppress scroll signal writeback while rebuilding
selection, roots and layout; nested selection restoration preserves that scope.
Tile rename uses WrappedTextInput with a fixed name-column width and document
driven bounded height; Enter commits, Escape cancels and focus loss commits.
FileBrowserTests retains native/sample rename and unchanged-name contracts at all
zooms, and now asserts long text wraps vertically without crossing tile bounds.
FileHitTests / file_hit_contract covers empty and whitespace-only metadata in
every non-name column of real FileTable and FileTree at 80/100/160 zoom. Empty
text cannot inherit a drag hit from padding; cursor and band admission use the
same FileDelegate::contentHit. Nonempty text remains draggable, and pointer leave
retires the hand cursor. An admitted band stays an arrow when crossing text,
rather than visually becoming a file drag; a file drag keeps its grabbing state.
Disclosure hit/cursor/press reuse the same active rect,
including expanded empty folders; there is no second hasChildren eligibility gate.

| Behavior | Owner / Evidence |
| --- | --- |
| Recreated file views immediately paint completed retained rows; native revalidation commits to the same view | FileBrowser / LocalFileSnapshot; reentryHasRowsBeforeAnyFilesystemEventIsDispatched covers computer root, ordinary directory and all three modes, held filesystem signals, model consistency and weak metadata expiry |
| Shell activation does not await asynchronous enumeration | ApplicationWindowPolicy / TemplateWindow; restoredShellDoesNotWaitForDirectoryEnumeration; call duration is not presented frame latency |
| Expanded directory and computer-root rows preserve their first submitted backing-store indentation and viewport identity at normal/large zoom, through repeated page reentry, taskbar native restore and tray restore | FieldRasterTest::restoredTreeKeepsIndentationInEverySubmittedBackingStoreFrame; FileBrowserTests::retainedTreeResetPublishesTheRestoredHierarchy rejects a collapsed model-reset handoff; owned desktop backing-store evidence is not a DWM compositor-frame certificate |
| Restart on Components, Settings or About must not replace the saved browser directory and expanded tree with an unpresented bootstrap Computer view; inactive pages retain data, not browser widgets | ApplicationBehaviorTests::restartOnAnotherPagePreservesTheBrowserLocationAndTree; closePreferencesAndNavigationPersistUnderRootConfig; homeColumnsAndZoomPersistWithoutAResidentPage |
| Inline favorites outside click applies once without navigating; overflow arrows share the native readable gradient | FileHitTests::bookmarkOutsideClickAppliesRenameWithoutOpeningTheClickedEntry; PopupLifetimeTests::sharedMenuScrollerKeepsItsArrowBandReadable |
| State/preferences injected into one construction, live preferences retain the same view | FileBrowser / FilesPage; applyingPreferencesRetainsTheLiveView, itemsNavigationReusesLegacyLayoutAndReclaimsItsView |
| Main caption appends the configured version without changing native window/Shell identity | TemplateWindow / generated ApplicationInfo; mainTitleUsesTheConfiguredVersion |
| Broad night halo, inherited by shared surfaces without new textures | ThemeAppearance; nightHaloIsBroadAndDayRemainsUnchanged, field_raster_contract and night-halo-settings.png |
| Low-saturation theme-hue / ellipse, brighter readable center, more root inheritance through card middle | ThemeAppearance; nightHaloStaysBoundedAndReadableAcrossThemes, nightSurfaceBalanceUsesOneContinuousCurve; day unchanged |
| Day exact pixels, bounded RGBA64 memory and scalar/SIMD/dirty-region equality | Existing AppearanceTests / FieldRasterTests contracts, unchanged tolerances |

The previous first-paint gate missed the blank interval while view painting was
disabled. The new synchronous row-count check failed before the metadata owner
was introduced; a 150ms held-notification test now requires rows throughout that
interval, not merely after enumeration. Revalidation reuses the exact view object
and releases the temporary snapshot. Page retirement still destroys LocalFiles
and its watchers. Eight Windows hide/restore cycles retained 69 hidden/203 restored
objects, with zero after window destruction and Private Bytes returning from
approximately 30.6 MiB to 22.0 MiB (application-behavior-memory.json); these are
workload samples, not universal memory or physical compositor guarantees.
| Night cards use one uniform neutral foreground over the mapped halo; day/global chroma unchanged | ThemeAppearance/haloColor; nightForegroundKeepsOneUniformNeutralColor, nightSurfaceBalanceUsesOneContinuousCurve, nightSurfaceTailUsesItsActualRootPosition; 16-bit reference and unchanged final raster tolerances |

## Input Accessories And Icon Inventory

| Contract | Owner | Regression |
| --- | --- | --- |
| Password and general accessory edge/slot parity, including combined and RTL | TextInput | trailingActionInsetMatchesVerticalInset, five scales |
| Default light brightness displays -20 percent and preserves saved preferences | ThemeAppearance | dayDefaultPreservesExplicitPreferences |
| Fresh main width 989, bounded by screen, saved placement wins | TemplateWindow / FramelessWindow | freshMainWindowFitsAvailableScreenWithoutOverridingSavedGeometry |
| All public/resource icons, viewport painting, category retirement | Icons / IconGallery | componentLibraryUsesRealControlsAndReleasesEveryGroup, three cycles and theme/scale |
| Icon click/keyboard copies one name, semantic adjacency, compact inline spacing and shared adaptive layout | IconGallery / WrapLayout / Theme | iconGalleryCopiesNamesAndKeepsRelatedVariantsAdjacent: fit and wrapping, no fixed column count |
| Icon artwork leaves a full control gap inside the row height; label separation uses standard iconTextSpacing | IconGallery / Theme | shared control ownership gate, componentLibraryUsesRealControlsAndReleasesEveryGroup duplicate hover screenshots |

## Close, Startup And Page Memory

Reference audit: upstream GeneralSettingsPage close choices, SettingsPage close-mode
mapping, AppWindow prompt/cancel/remember flow, and desktop login-startup service.
CRoundedFrame adapts startup to its non-elevated identity, not the upstream highest-level
scheduled task, and does not read or modify upstream config or registrations.

| Behavior | Shared owner and executable contract |
| --- | --- |
| First settings card: close dropdown and startup checkbox, existing font scale retained | LayoutSettingsPage / OptionSelect / CheckBox; settingsFirstCardUsesSharedControlsAndSurvivesPageExit |
| Root config close preference and stable sidebar page restoration; invalid values fall back safely | ApplicationBehavior / RuntimePaths / SideNavigation; closePreferencesAndNavigationPersistUnderRootConfig |
| Native current-user startup creation, idempotency, readback, removal, foreign-item refusal | DesktopShortcutService; nativeAutoStartIsOwnedIdempotentAndPersistent |
| Ask, cancel, remember tray/exit, explicit exit and child close veto | ApplicationWindowPolicy / AppDialog / ChildWindowHost; askCancelTrayRestoreAndExplicitExitSharePolicy; promptExitPersistsAndChildVetoIsRespected |
| Missing tray remains reachable through taskbar | exitModeAndMissingTrayNeverLeaveAnUnreachableWindow |
| Hidden page/model release, restoration and bounded repeated cycles, memory snapshots | repeatedTrayCyclesReleaseNativeFilesAndRecordMemory |
| Failed config commit restores native startup state, not a false success checkbox | failedConfigCommitDoesNotLeaveAutoStartEnabled |
| Root local-home column and independent zoom persistence | homeColumnsAndZoomPersistWithoutAResidentPage |
| AppMenu constrains its painted body before native mapping; shadow can extend beyond the work area. The shared route covers context popups, synchronous commands, dropdowns and cascades. | trayMenuUsesLogicalScreenAnchorEvenThroughBasePopup checks popup and exec at screen edges plus tray anchor, scale and negative-screen geometry. |
| Tray menu opens right when space permits, including exact-fit boundary; left fallback remains bounded | trayMenuUsesLogicalScreenAnchorEvenThroughBasePopup |
| All caption buttons clear hover/press on hide, deactivate and window-state changes | captionTransientStateCannotSurviveWindowSuspension |
| Replayed native caption Enter cannot paint hover while the system cursor is at the taskbar/tray | captionPaintRejectsStaleNativeEnterPosition |
| Restoration commits caption cleanup after updates resume, including Show-time reentry | presentationCommitClearsCaptionReentryAfterUpdatesResume |
| Neutral caption is actually painted before the shell captures minimization or tray page destruction | neutralCaptionIsPaintedBeforeTrayPageRelease; neutralCaptionIsPaintedBeforeTaskbarMinimize |
| Expanded async directory and scroll restored before tray presentation | trayRestorePresentsLoadedExpandedRowsAtSavedScroll |
| Bounded tile scale changes artwork/font continuously during slider tracking and respects existing paint damage clip | tileZoomChangesArtworkNotOnlyGridAndRespectsPaintClip |
| No partial directory publication while Qt gathers child batches | asynchronousDirectoryNeverPublishesPartialChildBatches (red baseline: partial-enumeration-red.txt) |
| No delayed sort after directory publication | asynchronousDirectoryNeverPublishesPartialChildBatches (red baseline: late-sort-red.txt) |
| Different toast stacking, pending aggregation, bounded active surfaces and release | differentToastsStackQueueAndReclaimWithoutOverlap |
| Hidden computer-root restoration actively fetches saved expanded ancestors and retains scroll/column intent | computerRootRestoreFetchesExpandedAncestorsWithoutAVisibleView |
| Browser navigation name and separate legacy Items layout, shared current controls, per-instance 61dp header, no hidden browser chrome, page release and selection recovery | itemsNavigationReusesLegacyLayoutAndReclaimsItsView |
| Every disclosure press/release, including native double-click sequences, toggles exactly once and cannot start item dragging | everyDisclosurePressReleaseTogglesWithoutStartingDrag |
| Selected-name second click uses Qt SelectedClicked editing in details/tree/tiles; public TextInput commits through the model | selectedNameSecondClickRenamesInAllViews |
| Native filesystem name editing in all three views commits the actual file rename | nativeSelectedNameSecondClickCommitsFilesystemRename |
| Interrupted taskbar recovery and page retirement never strand disabled updates | interruptedTaskbarRecoveryCannotLeavePaintingSuspended; pageChangeDuringRecoveryCannotLeavePaintingSuspended; taskbarExpandedRecoveryRestoresUpdatesThroughoutWidgetTree |
| Windows exposure republishes native shadow without a move or timer | nativeExposureRepublishesShadowWithoutMovingWindow (red baseline: shadow-exposure-red.txt) |
| Actual recycle admission or policy refusal retains files; explicit permanent confirmation and cancel in all views | recycleBinWorkerAcceptsFilesAndDirectories; nativeDeleteRequiresConfirmationInEveryView |
| Native copy/cut clipboard receipts and compact menu in every view | NativeClipboardTests::nativeCopyCutAndCleanPathsRetainTheirMimeAndReceipts; FileBrowserTests::nativeContextMenusShareCommandPresentationInEveryView |
| Natural-width toast and symmetric trailing action inset | toastUsesSingleLineWhenNaturalTextFits; trailingActionInsetMatchesVerticalInset |
| Native shell SC_RESTORE submits its first frame and shadow with no subsequent mouse, click, move or grab | shellSystemCommandRestorePresentsWithoutAnyAdditionalInput (red baseline: shell-command-red.txt) |
| Delete/copy/move jobs have one persistent receipt; validation errors stay local; page retirement preserves completion | nativeOperationPublishesExactlyOneApplicationReceipt |
| Every child/page origin shares one window toast queue and cross-origin duplicate count | toastOriginsShareOneWindowQueue |

The tray screen anchor is sampled once per popup, never re-read during layout.
Its painted body is clamped to the available desktop; transparent shadow margins
may overlap the taskbar. Native taskbar restoration, not only policy.restore,
must preserve the saved scroll in the normal preference-enabled home.
probe_tray_transition.py is an explicitly authorized real-desktop recorder. Its
sampled screenshots are diagnostic evidence, not a no-dropped-frame guarantee.

application_behavior_contract is included in the shared window/runtime validation
scopes. Tests use real native windows and startup artifacts in private directories;
the tray publisher is injected, never the user's shell. Login/reboot and physical
tray delivery are not implied by those tests. application-behavior-memory.json
records process memory, object counts and observed restoration settling duration.

## Local File Browser

The machine-readable parity ledger maps 20 upstream interaction cases onto
45 mandatory local behavior rows, their unique implementation owners and live
FileBrowserTests cases. This is a local-filesystem adaptation, not a claim to
copy cloud authorization, sharing, remote previews, queues or provider receipts.
Its adaptation and input-acceptance boundaries are mandatory, not optional notes.

| Interaction family | Executable coverage |
| --- | --- |
| One band; whitespace vs content; release/cancel/edge scrolling | tiledBandHasOneOwnerAndEndsOnRelease; blanksAreBandsAndCancellationReclaimsThem; selectionModifiersExpansionAndEdgeScrollShareOwner |
| Row whitespace click vs drag; native Ctrl/Shift; one click signal | rowWhitespaceClickKeepsNativeModifiersWithoutStartingABand |
| No asynchronous status rows; bounded Type/date allocation; check before native disclosure | browserStateNeverInsertsAStatusRow; localColumnBudgetKeepsTypeCompactAndDateVisible; treeCheckPrecedesNativeDisclosureAndKeyboardStillExpands |
| Header-only sort in Details/Tree; sample/native row pixel parity | sortCommandOnlyOccupiesHeaderlessViews; detailsAdaptersUseIdenticalSelectedRowGaps |
| Internal/external MIME; breadcrumb move; copy/no-op/cycles; scrolling destinations | detailsSharesInternalDropAdmission; breadcrumbDropAndScopeAdmission; externalDropPreviewUpdatesAndReleases; dropScrollReprojectsAndNoDetachedShadowRemains |
| Stable context targets; real mutations; rename/copy conflicts | staleContextSnapshotCannotOperateOnReplacementRow; localDisksAndAsyncFileOperations; sameFolderCopyRenameAndDirectoryStates |
| One-row editable/wheel path, root/filter state; responsive tiles; column ratios | breadcrumbEditorAndWheelShareOneAddressRow; breadcrumbModelHandoffPreservesButtonsAndScroll; directoryFiltersNeverReplaceCurrentRoot; modeNavigationAndFilter; treeColumnsAndSortSurviveModeChanges; tilesRemainResponsiveWithoutPerItemWidgets |
| Native unchanged rename is a no-op; editor aligns with filename; whitespace double-click enters folders in all modes | unchangedNativeNamesAreSuccessfulNoOps; unchangedNameEditorsAlignWithTextAndCloseWithoutFailure; rowWhitespaceDoubleClickNavigatesInAllModes |
| Band selection is not a rename click; subsequent same-row clicks may differ in position/column; F2 still edits names | SelectionBand; bandSelectionNeedsASeparateSingleClickBeforeRename; disclosure, checkbox, double-click, selection and drag cases remain in file_browser_contract |
| Selected row followed by a double click never opens an editor on its first release; native slow-click editing still works in all three modes | FileHitTests::selectedFolderDoubleClickNeverOpensRename; FileBrowserTests::selectedNameSecondClickRenamesInAllViews; Qt SelectedClicked arbitration |
| Auxiliary mouse back/forward is one history step per click in every view | FileHitTests::auxiliaryMouseButtonsUseBrowserHistoryOnce; FileBrowser shared navigation owner |
| Favorites context Open in New Window uses the same browser command/factory as file rows; file targets open their containing directory | FileHitTests::bookmarkContextOpensANewWindowThroughTheSharedBrowser; independentDirectoryUsesTheSameFullBrowserPage |
| An independent context popup owns pointer hover above its parent menu; native cascades retain boundary crossing, keyboard takeover and exit cleanup | PopupLifetimeTests::contextualPopupOwnsHoverWithoutRetiringItsParentOrItself; nativeSubmenuUsesWindowRoutingWithoutLosingParentAction; submenuRemainsOpenAcrossItsMaterialGap |
| Legacy native shell-extension enumeration uses Explorer-compatible addresses only in its isolated child, with no UI image mitigation changes or destructive invocation | RuntimePolicyTests::shellExtensionCompatibilityIsScopedToTheHelper; registeredLegacyShellExtensionKeepsItsSubmenu uses an optional installed fixture |
| Tree left/outward indentation resolves the same bounded ancestor for hint, outline and actual internal/external drop; RTL and zoom preserved | FileHitTests::treeIndentationDropResolvesAncestorsForPreviewAndCommit; externalTreeOutdentUsesTheSameCommittedDirectory; FileDrop::resolveTarget |
| Tree inward row bands retain the deepest directory target even past the last column | FileHitTests::externalTreeOutdentUsesTheSameCommittedDirectory checks the inner outline and actual copy as well as outward resolution, at two zooms in LTR and RTL. FileDrop owns both preview and commit. |
| The indentation strip next to a child belongs to its nearest folder target; farther strips walk ancestors without skipping the first level | FileHitTests::externalTreeOutdentUsesTheSameCommittedDirectory tests preview and real copy from outside the displayed tree; the internal-move test verifies the same depth rules and rejects dropping into the existing parent. |
| Loaded tile images survive every continuous zoom frame without a placeholder; one best raster per identity and bounded workers/cache | TileThumbnailsTests::loadedImageRemainsAvailableDuringZoom; visibleTileKeepsItsImageAtEveryZoomFrame |
| Native archive drags advertise file URLs immediately, render selected content through one guarded worker transaction, and preserve leased sources through target jobs after source retirement | FileArchiveTests::archivePromiseDropsIntoEveryBrowserModeWithoutEarlyDataRendering; archiveRowsExportOnlyTheSelectionAndRetainTheirPayloadAfterClosing; promisedNativeUrlsRetainTheirTypedRepresentation; filePromiseStopsRenderingWhenItsOwnerRetires |
| Per-menu icon columns align mixed siblings, disappear only on wholly iconless levels, and do not inherit a parent's slot | PopupLifetimeTests::iconlessCommandRowsDoNotReserveAnEmptyGlyphSlot |
| Explicit native child presses recover their own branch after a drop raises a peer; unrelated peers and explicit topmost bands remain unchanged | WindowShellTests::detachedChildCanReclaimFrontAfterAnInProcessDropActivation; hierarchyPreservesExplicitTopmostBands |
| Trailing input actions remain icon-only after nonempty or changed action labels; archive forms share the same slot geometry | ControlLifetimeTest::trailingActionInsetMatchesVerticalInset; FileArchiveTests shared creation form |
| Navigation settings artwork shares exported ink bounds, centering and paired theme provenance, without a navigation-specific scale | AppearanceTest::settingsIconUsesSharedArtworkBounds; symbol_asset_integrity |
| Monochrome glyphs retain original alpha geometry and use the caller foreground, including settings and authored artwork | AppearanceTest::monochromeGlyphsUseTheCallersForeground; WidgetsContract::appsGridUsesBrightNightPngWithUnchangedDotGeometry |
| One history mutation can wait behind cleanup, refresh cannot replace it, and foreground work keeps priority without download-state replay | UpdateClientTest::historyMutationWaitsForCleanupWithoutPublishingDownloadState; cleanupDrainsForegroundBeforeDeferredHistoryAndCannotStartDuringUpdate; UpdateUiTest::historyMenuUsesRealInventoryAndOneRecycledEditor |
| Version history warm open and pin/unpin retain rows, editor, selection, scroll and popup geometry; failures retain the completed inventory | UpdateController / HistoryModel; historyMenuUsesRealInventoryAndOneRecycledEditor covers 12 theme/scale combinations, repeated warm opens, alternating pin state, lock failure/recovery, no model reset and stable editor identity |
| Native selection properties use shared dialog lifetime, bounded asynchronous scans and platform size-on-disk conventions | nativePropertiesUsesSharedDialogAndRetiresOnClose; propertiesCountSelectedRootsOnceAndUsePlatformAllocation; propertySingleFolderCountsContentsNotTheContainer; propertyLockedFileStillHasDirectoryMetadata; propertyErrorsAreBoundedAndShownOnlyOnce; propertyScanDoesNotFollowDirectoryLinks; propertyRequestsCoalesceToTheNewestSelection |
| Painted circular selection in Details/Tree/Tiles; no item widgets | circularSelectionUsesPaintedVisibleItemsInEveryMode |
| Whole-row hover, popup shadow, compact filter/footer, gallery variants | treeHoverIncludesDisclosureAndAllColumns; filterDraftAndCompactHomeUseOneRow; galleryIncludesIconTextAndContentSizedSegments |
| Themes/scales and page/view/model reclamation | realHomeThemesAndReclamation |
| Embedded filter, bounded toolbar/header geometry, real header clicks | searchAccessoryAndToolbarHaveBoundedGeometry; treeColumnsAndSortSurviveModeChanges |
| Empty presentation suffix, compact checks, cursors, zoomed list artwork | expandedEmptyNameIsPresentationOnlyAndIgnoresFilters; treeHoverIncludesDisclosureAndAllColumns; listArtworkAndHitSlotsShareZoom |

The local home has one browsing surface, without a duplicate page header or
command card. Navigation/path/search/filter/sort/create share one adaptive command
row. PathBar switches to text editing on blank-space click or Ctrl+L, without a
separate edit button; Enter navigates and Escape restores the committed path.
Breadcrumb density owns the tighter chevron gap; the common SmoothScroll owner
routes overflow wheel/touchpad deltas horizontally. The default wheel route for
all other scroll areas is unchanged. Circular row/tile checks are painted only
by FileDelegate, selected through SelectionBand, never per-entry child widgets.
The hierarchy projection clears the flat table's ItemNeverHasChildren flag for
folders before exposing them to the native tree.
File commands retain menus and shortcuts. Filter options are menu-owned drafts;
Apply and Clear share one row.
Closing without Apply commits nothing. SegmentedControl is content-sized at
the shared owner. Its mouse, keyboard and programmatic selection reuse the
sidebar SelectionSlide for a horizontal background movement, with unchanged
ActionButton input and immediate selection. Verify intermediate, interrupted
and hidden frames. SegmentedControl remains content-sized at
the shared owner, with a 24 dp segment, 5 dp text padding and equal 3 dp frame insets. Top-level passive
Surface previews paint their own contained popup shadow, never a misplaced
sibling in the main window. SelectionBand disables the icon view's native second
rectangle. Its edge-scroll clock exists only during an active gesture and stops
on release/cancel/hide, never as delayed cleanup. Swept offscreen identities
remain selected. Gesture-local admission caches invalidate on metadata changes;
drop revalidates before enqueuing work. Same-directory Ctrl-copy picks an unused
copy name; move is a no-op. Other existing destinations are never overwritten.

The default home uses LocalFiles (Qt QFileSystemModel), not sample file rows.
It discovers native drives/root, enumerates lazily, watches changes, and disables
shell icon extraction. FileModel remains the deterministic gallery/test adapter.
FileBrowser composes Details/Tree/Tiles, native identity selection, PathBar,
editable local address, back/forward/up, name/regex/type/inclusive-date filters,
independent 80..160 tree / 60..200 tile zoom, sorting and a persistent footer.
Filters inspect loaded hierarchy only; ancestors survive and unknown dates stay.
It does not scan a whole drive, import credentials or add cloud protocol features.

PathBar admits the same model MIME contract as item views: click navigates; hover
only marks the drop destination; drop moves or Ctrl-copies without navigation.
Self/descendant, foreign sample scope, stale identities, invalid targets and name
collisions fail. FileDelegate owns bounded six-row drag previews and shared input
editors. SelectionBand covers native tree/table and grid blank-area rectangles.
FileDrop projects external URL and internal MIME movement through one destination
resolver, passive work-area-clamped preview and shared target rectangle. Hover
updates never navigate; leave/cancel/drop/hide destroys preview and outline.
Normal-privilege native drag admission needs no elevated-process message bypass.
The external acceptance injects real drag-enter/move/drop events into each view,
verifies destination changes and performs actual temporary-file copying. It does
not certify cross-integrity OS drag delivery or move the system pointer.
FileOperations is the application-owned single-worker mutation queue (32-job cap):
copy, move and recycle-bin jobs survive page teardown, never silently overwrite,
stage cross-volume copies and retain originals if copying/source-stability fails.
File/folder artwork shares the current theme and the clean archive-folder shape;
no source-product folder assets or per-item child widgets are retained.

`dev/config/file_browser_matrix.json` is build-gated against modes, shared owners
and registered executable cases. Adversarial tests reject missing modes/features,
owners/tests and unregistered native tree/list/table owners. The existing
version-history list retains its exact previously registered private owner.
FileBrowserTests covers model notifications, transfer cycles, navigation, filters,
QPA selection/band, MIME breadcrumb move/copy, temporary native disk operations,
10,000-row virtualization and real-home day/night 85/100/150/200 reclamation.
Screenshots and process-memory/object samples are saved beside its test binary.
Legacy table/chrome tests explicitly request Samples; they do not certify the
default local filesystem path. Native mixed-monitor and OS-pointer drag delivery
remain separate from input-isolated QPA/MIME acceptance.

## Component Library

SelectableTextTests exercises the actual catalogue, About version and Toast labels
on both themes at 85/100/150/200 scale: mouse/keyboard context invocation, public
AppMenu identity, selection/enablement, copy/select-all, page-exit destruction and
Toast expiry suppression. The native implicit QLabel menu bypass is rejected by
the mandatory control gate, with setter/property/Designer/factory counterexamples.
Action activation uses the existing RuntimeSmokeInput QPA route (not QWidget-only
synthetic clicks); QAction signal spies verify delivery before asserting selection.
The owned-desktop route does not move the system pointer. Clipboard formats are
preserved around copy acceptance, and menus are captured in both themes.

`check_component_catalog.py` is a mandatory build gate over the public header
inventory and real catalogue constructions. `test_component_catalog.py` includes
missing-header/demo, hidden-class and false-infrastructure counterexamples.
TileThumbnails is registered as FileTiles' non-widget carrier owner; it adds no
gallery widget. `tile_thumbnails_contract` / `TileThumbnailsTests` covers asynchronous
local PNG/JPEG decoding, cache/admission limits, stale-result retirement, hidden
and offscreen requests, scaled inventory and worker-count telemetry. The initial
Windows isolated run (build/tile-thumbnails.txt) recorded 11 passed and 1 failed:
the one-view fixture addressed FileModel's default archive row, not its appended
image. Fixtures now remove default rows and assert exact inventory/path/visibility;
the updated test also saves actual rendered PNGs and OS lifecycle sample maxima.
Rebuild/replay of this correction, Linux and normal-host memory/frame acceptance
remain pending;
source registration or cache accounting alone does not establish runtime acceptance.
`UpdateAttentionTests` covers day/night, expanded/compact navigation and
85/100/150/200 scale, close-versus-body clicks, dismissal expiry/new version,
live scaling and screen edges, download/verify/pause/ready/maintenance transitions,
one moving clock with hide/reopen cleanup, rounded clipping, and a normal
TemplateWindow driven by an injected signed in-memory update transport (no network).
`UpdatePresentationTests` covers all 13 states with discovery/busy/manual combinations.
Normal-entry HostAcceptance checks every catalogue category and teardown;
owned native desktops do not certify physical mixed-monitor presentation.

SideNavigation order is Files, About, ComponentLibrary, Settings. Existing page
IDs are preserved. The real ComponentLibraryPage catalogue has eight local-state
groups, 12 button material/appearance combinations, icon/toggle/disabled buttons,
inputs, checkbox states, progress/sliders, menus/circular checks, toast/dialogs,
color wheel, native Markdown/release documents, surfaces/navigation and FileTable.
Lists/Tables has no update/settings shortcut commands. Settings/Updates is removed;
only its real version-history menu moves to Menus/Feedback. Six existing page
composites remain at their production entries through explicitly audited matrix
exclusions; arbitrary new exclusions fail the build.
Active category and page destruction are covered by
HostAcceptance::componentLibraryUsesRealControlsAndReleasesEveryGroup, including
normal-entry day/night previews and object/memory samples. Navigation spacing is
checked in both compact/expanded modes at four design scales. Physical mixed-DPI
monitor presentation remains separate from owned native-desktop acceptance.
Gallery regression covers top-aligned mixed-height rows and expanded documents,
unclipped live-scaled color wheels, visible separators, leading title-menu
commands, password visibility/edit preservation, transient category restoration,
range-aware nonoverlapping slider labels and work-area-aware submenu body gaps.

## Glass Button Variant

Current application choice: navigation and create/upload use the original Flat
material again. Glass and ClearGlass remain implemented and opt-in only. The
real-host contract checks these Flat defaults before exercising glass variants.
The switch passed all 14 material contracts on both platforms; current normal
entry day/night previews are in `build/flat-preview/main-*.png` and
`build/flat-preview-linux/main-*.png`.

| Contract | Regression | Status |
| --- | --- | --- |
| One opt-in owner for Glass and ClearGlass; reversible Flat pixels, metrics and semantics | originalVariantsRemainPixelIdenticalAfterGlass / shared control gate adversarial tests | Passed on Windows Qt 6.11.1 and Linux Qt 6.8.2; 32 shared-owner adversarial tests passed |
| Day/night, DPR 1/1.25/1.5/2, hover/press/selected/disabled, text contrast, no overflow | statesThemesDpiAndContrast / clearMaterialPreservesTheActualBackdrop / materialPreservesGeometryAndActionSemantics | Both platforms passed 960 theme/accent/material/state/DPR cases and 85/100/125/150/200 geometry/action checks |
| Accent-dominant face with subordinate iridescence; original home-field recipe retained | opticalColorsShareTheHomeSpectrumWithoutGrayWash / opticalLipHasThicknessAndThemesStayDistinct | Both platforms passed; hue shifts retain 70 percent of the normal accent and native day/night previews were inspected |
| Day face opacity 70 percent, night 50 percent; bright day leading end, lower-right day primary reflection | opticalColorsShareTheHomeSpectrumWithoutGrayWash / dayPrimaryReflectionMovesAwayFromTheBrightFaceStart | Both platforms passed exact center-alpha, composited-leading-brightness and light-location checks; night lighting direction retained |
| One shared directional light layer, continuous normal relaxation and cubic inward decay; no thick border band or hard inner contour | highlightsHaveAnInwardNonlinearTailAndSurviveCacheEviction / referenceSizedProof | Both platforms passed; rendered inward alpha profiles are smooth and cache eviction preserves pixels |
| ClearGlass has no face fill or background capture; actual parent content remains visible | clearMaterialPreservesTheActualBackdrop / actualControlsTrackHoverPressSelectionAndFocus | Both platforms passed alternate-background pixel checks, real widget enter/leave, press/release, popup-active, selection, disabled and keyboard activation/focus checks |
| Bounded global surface cache; no per-control cache/QObject/animation; live scaling/state changes | realHostLifecycleAndPreview / paintCostAndNoRetainedObjects | Both platforms passed; Windows 146 and Linux 147 host objects remain constant over 12 cycles per theme; memory/paint timings recorded, not a physical-monitor frame benchmark |

Shared owner/geometry baseline: `dev/artifacts/acceptance/result.json` passed
the selected Python, Windows owned-desktop and Linux input-isolated Xephyr checks.
Subsequent material-only opacity, accent-palette and day-lighting refinements
reran the complete GlassButtonTests on both platforms. Detailed current results:
`build/glass-button-results.txt` and Linux build-directory `glass-button-results.txt`
(14 passed each). The normal executable's day/night
entry previews are under `build/glass-preview/main-*.png` and
`build/glass-preview-linux/main-*.png`. ClearGlass previews exercise those same
TemplateWindow controls through the native test host. Physical mixed-monitor
presentation is not claimed. Only this status documentation changed afterward.

| Fractional-DPI Files-page bottom outline survives opaque viewport clipping | PixelPaint / tableBottomOutlineSurvivesOpaqueViewport | Both themes, eight consecutive window heights; affected paint validation required |

## Shared Input And Check Indicators

| Contract | Regression | Status |
| --- | --- | --- |
| Round menu indicator uses 18-pixel design diameter, physical circle bounds and text-ink alignment | optionPopupPaintsUnclippedSharedCircle / menuChecksReserveFullCircularIndicator | Windows 85/100/150/200 day/night silhouette, spacing and vertical alignment checks passed; final Linux gate required |
| Rebuilt/relocated controls cannot retain stale hover paint | staleHoverCannotSurviveLayoutRelocation / shared PopupSurface.pointerOver | Windows focused regression passed; shared button/selector/checkbox/navigation owner |
| Developer diagnostic preference switches real frame records on/off | developerDiagnosticsControlsRealFrameRecords | Windows native exposed-window records verified; preference retained |
| Day body role deepens to #0c0c0b; night role unchanged | lightTextRestoresDarkerSemanticRolesWithoutChangingNight | Shared Theme.text owner; final gate required |
| Selector and input ordinary outline shares command contrast | optionBorderUsesSharedCommandOutline / inputBorderUsesSharedCommandOutline | Windows characterization failed before fix; focused native tests pass |
| Full circular menu check, no native clipped tick | menuChecksReserveFullCircularIndicator / optionPopupPaintsUnclippedSharedCircle | Day/night at 85/100/150/200; native screenshots and pixel checks pass on Windows |
| Trailing checkbox whitespace does not toggle; label/space still work | checkboxTrailingWhitespaceDoesNotToggle | Windows baseline failed; fixed public hit region passes |
| 15 MB page settlement compacts unused allocations but does not trigger threshold release | pageSettlementAt15MbOnlyCompactsUnusedAllocations | Matches upstream trimMemoryAfterPageSettled; production policy unchanged; final gate required |

## Developer Card Layout

Windows system-shadow override: the developer checkbox is shown when the
automatic policy does not select system shadow, or native admission fell back
to an external shadow. The override is opt-in and sampled at process startup;
the current implementation requires restart and is not a hot-switch contract.
The forced mode accepts unavailable corner/border attributes only when DWM
composition and frame admission succeed. Unsupported native border color uses
the shared CornerClip border owner; its square edge follows the common theme.
Applying SWP_NOCOPYBITS during native system-shadow size changes passed message
tests but did not fix the user's Win10 source-entry resize; the candidate was
removed. The actual visible shadow,
live switching, and system-shadow resize background remain open acceptance.

| Contract | Regression | Status |
| --- | --- | --- |
| Forced system-shadow border fallback | WindowShellTests::developerOverrideUsesSystemShadowOnWindows | Fallback owner covered; real presented resize frames pending |
| System-shadow native client grows before Qt updates | WindowShellTests::systemShadowNativeResizePixelProbe | Before-event exposed bands use sampled content color and screen-anchored interior remains intact for both resize directions; real pointer/compositor frames pending |
| System-shadow growth follows actual adjacent content rather than the global theme color | WindowShellTests::systemShadowGrowthUsesAdjacentContentColor | Four native edges sample the existing client two physical pixels inside the outline. An explicitly different content surface demonstrates the old global-theme fill failure; failed native samples fall back to the theme. Real compositor presentation remains separate acceptance. |
| System-shadow growth and fallback contour submit opaque source pixels | WindowShellTests::systemShadowNativeFillPreservesOpaqueAlpha | A 32-bit memory DIB must retain alpha 255 and the requested RGB inside the filled rectangle while leaving outside pixels untouched. Window DC and compositor presentation remain separate acceptance. |
| Hidden tray restore vs shell restore | ApplicationBehaviorTests::askCancelTrayRestoreAndExplicitExitSharePolicy; shellSystemCommandRestorePresentsWithoutAnyAdditionalInput | Field log 3364 shows Qt normal while the HWND remains iconic. Observe both states before remapping. Existing-window activation from tabs, Shell and secondary launch uses the same policy. Eight tray cycles assert QWidget visibility and native non-iconic state after dispatch. |
| DWM border color visible across growing frame | Win11 26100 field recording 094250, baseline and marked | Right-edge bands changed from #535353 (24 px) to #ff00ff (25 px). Supply the sampled theme content color to DWM and paint the outline at the client perimeter. Field capture 20261126 confirms content-colored growth before marking. Field capture 204322 shows removing the inset clips the outline. Win11 field capture 205113 rejected DWMWA_COLOR_NONE: system shadow was reported missing and opposite edges exposed gaps during top-left resizing. The experiment was reverted. Retain the safe client inset; outer contour acceptance remains open. |
| DWM border color unavailable during system-shadow growth | WindowShellTests::systemShadowNativeResizePixelProbe; probe_system_shadow_entry.py --require-outer-border | The real main-window probe varying each edge by one physical pixel exposed double lines when the physical size changed without changing QWidget size. The existing masked outline is repainted synchronously only for that condition, with a reentry guard; other resizes use the normal Qt path. Controlled 96-step Windows probes at DPR 1.25, 1.5 and 2.0 cover both border position and adjacent content, plus theme-specific checks. Native pointer gestures, desktop presentation and the DWM-owned contour on a supporting host remain separate acceptance. |
| System-shadow content follows native resize in an active size/move session | WindowShellTests::systemShadowLeftResizeAlignmentProbe | Synchronous Qt geometry opt-in with reentrancy guard; mixed DPI, live gestures and compositor acceptance pending |
| Locked card retains default password hint and password/action row | developerUnlockSharesPasswordRow | Final frozen gate required |
| Lock aligns right in title row; effective status follows profile | developerUnlockLockCyclesReleaseRetiredControls | Geometry assertions added; final gate required |
| Adjacent cleanup/diagnostic options have no extra layout gap | developerUnlockLockCyclesReleaseRetiredControls | Final gate required |
| Outline commands use adaptive contrast without changing card outlines | outlinedCommandsHaveSharedAdaptiveContrast | Day/night brightness endpoints covered; final gate required |
| Direct Surface preserves sibling elevation and destroys retired controls | developerUnlockLockCyclesReleaseRetiredControls | Eight lock cycles and bounded owner counts retained |

## Independent Layout Host

ChildWindowHost replaces the settings-specific shell. Settings supplies its
existing LayoutSettingsPage factory; arbitrary QWidget layouts use the same host.
No page class is referenced by the host. Live keys activate without recreating
content or reapplying initial maximized state. Closed content is destroyed.
Initial showSavedState is immediately followed by
PerformancePolicy.afterFrame(window,"child-window-settled"). Reclamation waits
for exposed paint and queued backing-store completion; it must not block initial
display or treat an unmapped UpdateRequest as settlement. This requests the
existing barrier, not a new timer or another host-specific memory policy.
The status rows and timing samples below retain evidence from earlier source
snapshots. They are not a cumulative pass for subsequent visual, spacing or
developer-card changes; the latest frozen full gate remains the completion owner.

| Contract | Regression | Status |
| --- | --- | --- |
| No private page-window shell or host-to-page dependency | test_control_contract.py adversarial cases | 24 Windows Python cases passed |
| Alternate layout, distinct keys, factory once on activation | genericChildHostCreatesOnlyRequestedLayoutAndReleasesIt | Windows owned native desktop passed |
| Close and eight reopen cycles destroy content; owner closes children | genericChildHostCreatesOnlyRequestedLayoutAndReleasesIt | Windows owned native desktop passed |
| Existing settings layout shares theme state with main page | independentSettingsReusePageAndReleaseOnClose | Windows owned native desktop passed |
| Shell/content first update; stable first geometry, generic and settings at 100/200 | childContentAndShellShareFirstPaintWithoutSizeJump | Windows owned native desktop passed; Linux frozen gate required |
| Construction versus exposure versus activation timing | generic-child-host.txt qInfo fields | Settings 11.44 ms construct / 32.74 ms exposed; generic reactivation 0.89 ms, one local run, not compositor latency |

This port retains upstream behavior rules, not its QML loading machinery. It has no
QML engine, dynamic component compilation, hidden page warm cache or show-delay
timer. No claim of being faster than upstream is made without a matched workload.

WindowOpenBenchmark now records direct events, equal 640x480 content viewports,
factory construction and post-paint raster submission for native/custom chrome.
The earlier qWaitForWindowExposed return-time measurements include test polling
and must not be presented as precise first-frame latency. One Windows warm run
(rounds 1-5) had submission medians 15.96 ms native / 21.08 ms custom, with roughly
0.3 ms settings-factory work. These are local samples, not universal budgets.
The equivalent nested XFCE/X11 warm run had 48.47 ms native / 60.13 ms custom
submission medians; settings factories had medians 0.26 / 0.50 ms. The native
baseline is also delayed in this WSL/Xephyr environment, so these absolute values
must not be extrapolated to a physical Linux desktop. Preserve both baselines.
Unmapped UpdateRequest incorrectly signaled settlement in the failing baseline
unmapped-before.txt. Settlement now requires an exposed paint and callback unwind;
unmapped-after.txt passes. Geometry/shadow presentation and native state paths
are otherwise unchanged.

Linux control deletion diagnostics are in build/diagnostics. A plain QComboBox
reproduced the Qt 6.8 setter crash when its sender was immediately deleted inside
currentIndexChanged; deferred deletion completes both Qt change signals. The
regression retains exactly-once delivery/destruction checks and separately tests
immediate destruction at OptionSelect's own completed activated notification.

## Shared Features And Memory Policy

AppDialog owns inline input/message/confirmation modality, bounded scrolling,
focus restoration and exactly-once callbacks. AppToast owns selectable leveled
  feedback, one per host; hover/selection/context menus pause its single expiry
timer. OptionSelect owns option menus. Both new popup consumers use asynchronous
AppMenu ownership, never a stack menu in a nested exec loop. ControlLifetimeTests
covers popup-owner deletion, Toast replacement, repeated dialog replacement,
overflow at 85/100/150/200 scale and host-shortcut suppression.
Toast repetition additionally verifies complete short-message and counter
geometry before and after event delivery, both themes, five scales and the
single/double/triple-digit count boundaries. The counter is visible before
public AppToast measures its layout; no delayed positioning timer is used.

PerformancePolicy owns developer grants, profiles and deferred reclamation;
ResourceMonitor owns the one background worker and completion heartbeat even
for unchanged values. The upstream native backend and trim decision policy are imported
at development time with lifecycle_import.json hash provenance. Tiers are 30/50
MB; pressure hysteresis, 60-second cooldown, growth rearm, Windows WS-private
post-trim baseline, Linux private-resident/clean-map separation and PAGEOUT-only
safe mapping rules remain. The automatic-cleanup switch gates proactive allocator
compaction and hot-memory release for every lifecycle reason, including page,
resize, child-window, startup and pressure receipts. Disabling cancels queued
work and settlement requests. Ordinary widget destruction remains independent;
object/memory acceptance suppresses release so trimming cannot hide leaks.
RuntimePolicyTests exercises policy ordering, unchanged samples, busy/settled-frame
deferral, cancellation, legacy false migration, shutdown and platform metrics.
See [Developer Authorization And Memory Policy Parity](developer_policy_parity.md)
for the scoped upstream reference, grant semantics, exact thresholds and backend caveats;
that evidence record is not a full-platform acceptance certificate.

Linux idle growth now uses the same monitor heartbeat to request a policy check;
it does not unconditionally compact on every heartbeat. Private-clean PAGEOUT
attempts use the existing 60-second cooldown and growth rearm with a pressure
override. FeatureControlsTests::linuxIdleHeartbeatEvaluatesAndCleanReclaimHasCooldown
covers the heartbeat, separate clean/dirty accounting, cooldown across threshold
fluctuation and pressure;
Linux real-entry memory savings and frame-latency acceptance remain required.

DeveloperSettings now directly derives from Surface, constructed with
Kind::Settings, and uses contentLayout without an inner Surface or tight wrapper clipping the shared
sibling elevation. Surface rendering/shadow ownership is unchanged. The password
editor and unlock command occupy one horizontal row; nested layouts and their
commands are recursively disposed only on lock-state structure changes.
developerUnlockSharesPasswordRow covers 360/720 logical content widths at
85/100/150/200 scale, common row center, containment, no nested Surface and visible
shadow bounds. These are regression obligations for the latest row/shadow change;
earlier gate results do not certify this later source snapshot.

FeatureControlsTests additionally checks developer persistence, fresh centering
without moving saved placement, About collapsed/expanded natural height, shared
menu-anchor reconciliation, and real create-folder/delete command feedback.
The frozen Windows/Linux runner is the completion gate; individual focused runs
do not certify compositor latency, remote Win11 hardware or Wayland.

## User Config And Export Ownership

RuntimePaths is the only deployment/user-data owner. Release preferences use
root config/settings.ini, window placement uses config/window-state.ini, and
all runtime logs use config/runtime/logs. Read-only bundled defaults remain in
runtime/ui_runtime/config. Source builds resolve back to the source root;
packaged inner executables resolve the sibling native launcher, never CWD.
Log export publishes at that root with direct logs/<relative-name> members and
support-info.txt. Numbered source directories are rejected. Startup migrates
known AppData files and legacy preferences once, preserving local overrides
and conflicting log contents. Cross-volume moves verify hashes before removal;
unknown files remain untouched. No AppData fallback is allowed on write failure.
RuntimePathsTests covers root resolution, local files, migration, conflict
preservation and access failure. The production build gate and adversarial test
reject private storage/export owners. Main-host acceptance uses an isolated
temporary root so tests cannot move or edit the actual user's data.

## Initial Size And Popup Press Handoff

The subsequent Win11 trace at 03:18 UTC reports native maximization to
(-9,-9 1938x1218), while Qt reports (0,-13 1536x973) and body (7,7 1522x959)
at DPR 1.25. The command and OS maximized state succeed, but the automatic taskbar
reveal carve breaks whole-HWND raster agreement. A process-local SHAppBarMessage
override reproduces the same y=-13 and 1522-wide body without changing the host
taskbar. Visible taskbars pass; auto-hide on each of the four edges fails before
the repair. Maximized alpha hosts now retain the entire HWND client, avoiding
Qt's conventional-frame inference; fullscreen/non-alpha carve policy is unchanged.
The 20-case slot/button/system-command/caption-double-click matrix, each followed
by minimize/restore, plus four fullscreen/non-alpha edge cases pass locally.
The local reproduction exercises native API/client geometry. On 2026-10-20 the
user additionally confirmed maximization works on the reported remote Windows 11
24H2 host at 1920x1200/125%. This confirms that reported host, not every possible
physical monitor/compositor combination. The earlier dirty-region repair alone was not
sufficient. Automatic state snapshots now cover
normal launches without command-line flags, including native client origin/size
and Qt backing/body geometry. windowStateDiagnosticsNeedNoTraceFlag first failed
on missing records and passes after implementation. Snapshot work is event-driven;
move and paint loops retain their previous opt-in trace policy.

Windows 11 at 1920x1200/125% logs show repeated UpdateLayeredWindowIndirect
ERROR_INVALID_PARAMETER with dirty=(1920x1216 9,-7). Submitting that same region
through the actual Windows backing store reproduced the failure locally. The
pinned backend now intersects dirty bounds with the native surface and source
image, skipping empty intersections, while retaining null destination/native
position ownership. The failing native test now passes alongside placement,
maximize/restore and fractional-position contracts. This verifies the reported
API failure; the subsequent user-confirmed Win11 maximization result is recorded above.
--trace-window-state remains available without changing normal runtime behavior.
An additional QT_SCALE_FACTOR=1.25 on the already-125% test host produces 156.25%,
where the visible-work-area tolerance test fails; it is not the reported setup.

FramelessWindow.setInitialSize bounds preferred width to the smaller of 960
logical pixels and 70% of the current available width. Height keeps its existing
80% available-height cap. Both respect existing minimum sizes; UI font zoom must
not multiply the width cap. The former 80%-only width policy was still too wide.
TemplateWindow uses it only for its initial size; setStateKey still restores
explicit saved geometry unchanged, including widths above the fresh-start cap.
The user explicitly chose to preserve saved dimensions. The existing fresh-host
test fails before the narrower policy and passes after it while retaining its
1000-pixel saved-width assertion. No physical/logical scaling is mixed.
On Linux, AppMenu retires its grab without Qt replay before forwarding an outside
left press in the same host through QWidgetWindow's normal event entry. No
viewport-specific handler, synthetic second click, timer or explicit grab owner
is added. Caption moves, trigger suppression, shadow clicks, internal actions,
other-window clicks and Windows replay retain their existing routes. Owned
X11/XTest tests cover the first drag after plain and nested popups.

## Package Entry Layout

Release packaging enforces exactly one native launcher plus one runtime folder
at the extracted root. All Qt dependencies, plugins, config and notices live
inside runtime. Windows uses native CreateProcessW then exits; Linux execv
replaces the launcher. Paths resolve from the executable, not CWD. The packaging
unit test checks archive entries and successful staging cleanup on both hosts.
Real extracted-package startup remains mandatory, without SDK environment paths.

## Stronger Night Color Inheritance

The current night root endpoint chroma multiplier is 2.0 at preserved HSL
lightness. Both the neutral surface head and inherited samples retain 7/8 chroma
around the same channel-lightness anchor before the unchanged 3/255 lift.
The tail blend coefficient is now 235/255 in both day and night modes. The earlier
3/4 retention and 92%-day/80%-night tail split are historical, not parallel rules.
Asymmetric field geometry, smooth direction, bounded texture storage, physical
outlines and shadows are unchanged. No extra cache or paint pass is introduced.
AppearanceTests covers the shared color roles; mode isolation and actual widget
screenshots remain part of Windows/Linux acceptance. Earlier color measurements
below describe their recorded stages, not proof of the latest coefficients.

Theme.placeholderTextColor supplies opaque neutral PlaceholderText in Active,
Inactive and Disabled palette groups. RGB channels are equal and alpha is 255;
there is no editor-local accent color or reliance on native translucent defaults.

WrapLayout row alignment remains opt-in. AppDialog requests AlignRight for every
footer row, retaining action order, wrapping and mixed-height vertical centering.
Unopted toolbars and command groups keep their prior alignment. These current
contracts supersede older appearance records only in their stated scope.

## Day Default

ThemeAppearance.initialize defaults missing theme/mode to light; main no longer
forces an early dark fallback. Saved modes remain intact and WIDGETS_THEME keeps
its existing explicit override semantics. AppearanceTests covers a missing mode
after stale dark state, both saved modes and both valid overrides without writes
to saved mode during initialization. Platform selection is not duplicated.

## Continuous Surface Direction

Theme.surfaceBrush no longer switches direction abruptly at aspect ratio 2.0.
It preserves diagonal sampling through 1.5, smoothsteps the source coordinate
from (u,v) toward (u,u) through 2.0, then reuses the existing horizontal strip.
The near-singular limit is bounded before matrix inversion. One public brush
owner continues to align cards, Markdown, headers and cells. No images, caches,
timers, animation objects or second paint pass are added.
The pre-fix 1.99/2.01 readback differed by 8 RGB levels at the first failing day
sample. AppearanceTests locks that boundary and every two-pixel width change
across both transition endpoints at DPR 1/1.5/2 in both modes, asserting stable
field/strip keys. Existing endpoint/no-wrap/horizontal/owner-alignment tests remain.

## Header Grip Contrast

FileHeader uses Theme.headerResizeGripColor instead of the generic border for
short vertical section grips. The role follows surface/text colors in both
modes and all brightness endpoints; horizontal dividers and card/menu borders
are unchanged. AppearanceTests samples native header pixels in both modes at
-1/0/+1 brightness and requires a summed RGB distance of at least 90 from the
adjacent field. Fractional-DPI snapping is sampled within one physical pixel.
The pre-fix day-minimum distance was 29. Existing five-zoom grip geometry and
actual header-resize tests remain mandatory. No paint objects or caches are added.

## Fine-Grained Asymmetric Fields

ThemeAppearance retains the same two 48x48 fields and one 48x1 horizontal strip,
in opaque RGB32 with 16-bit immutable interpolation/blend weights. Unequal
elliptical lobes replace the symmetric three-way spatial weighting; endpoint
strength, per-mode brightness controls, surface inheritance, borders and shadows
are unchanged. Horizontal toolbars keep their shared one-dimensional policy.
Extra immutable payload is 9216 bytes; no window-sized image, growing color cache,
noise layer, preview timer or per-frame exponential is added.
AppearanceTests checks opaque bounded storage, smooth neighboring mixed-hue
samples in both modes, exact inherited lift with finer blend weights, shared
cache reuse and actual host continuity. Windows output readback rejected an
RGBX64 prototype: it doubled retained textures without improving sampled output.
BackgroundPaintBenchmark compares RGB32/RGBX64 texture brushes with the same
endpoint-clamped transform against full-resolution radial painting at DPR 1/1.5/2.
Costs are measured raster workloads, not presented-frame latency or upstream parity.
The readback comparison is retained in that benchmark, not hidden behind a
format-only test. Display/capture quantization may still reveal faint bands;
irregular color placement is a visual mitigation, not complete de-banding.

## Selection Rim And Popup Caption Handoff

AppearanceTests::adjacentSelectionsHaveNoRectangularOutline compares actual
adjacent selected rows against the aligned surface and rounded fill, including
right-edge/corner/gap pixels in both themes at 85/100/125/150 percent UI scales.
The Windows fractional desktop reproduced a native rectangular underlay leak;
opaque cell erasure and viewport-owned row width remove it without changing
selection/focus policy or adding resources.
TitleMenuTests::popupOutsideCaptionPressStartsTheFirstDrag characterizes the
formerly consumed first caption press for Update, Settings and Palette. It
asserts popup retirement and one existing native-move entry, using an injected
native handler rather than moving the user's desktop pointer. System buttons
and content are excluded. Existing trigger-toggle, hover-switch, threshold and
original-press tests remain mandatory. Physical Windows native-input replay is
still separate from this safe QPA contract.

## Night Surface Brightness Rollback

The shared night lift is 3/255 instead of the previous 6/255. Both neutral head
and inherited samples reduce equally, retaining chroma, blend weights, per-mode
preferences, root fields, outlines and shadow strengths. Existing whole-field
pixel checks and darkest-head bounds lock the new level. No resources are added.

## Live Palette Hex Characterization

paletteHexRefreshesDuringRealWheelAndSliderGestures dispatches QWindow pointer
events in both modes, starting from a focused incomplete keyboard hex draft.
Every wheel move checks the hex text/displayText and changed rendered pixels,
current input fill, transparent local corner and the correctly composited corner;
the value slider checks current accent/hex agreement before release and verifies
that persistence is deferred until release. Surface brightness deliberately does
not change the primary hex (matching upstream); it is a separate appearance setting.
AppMenu's inherited style leaves sharedRoundedInput panels transparent: TextInput
alone owns their live rounded fill/outline, without stale native rectangular fill.
The pre-fix pixel failure and fixed private-desktop probe are retained under
build/palette-background-baseline.txt and build/palette-background-final-probe.txt.

## Shared Card Outline And Geometry

Surface.paintBody owns fill, physical outline and Theme.surfaceRadius for both
ordinary Surface cards and Markdown/About. Theme.surfaceOutlineColor is white
in day mode, and the generic border lifted by 5% (#474747) at night; other border roles do
not change. Surface elevation uses the same card radius. AppearanceTests covers
all Surface variants and Markdown at 85/100/150/200%, both modes, plus actual
document corner pixels. Build gates reject action-radius/generic-border bypasses
in document cards and require the shared body entry.
Historical stage: night root endpoint chroma increased 1.5x at unchanged HSL lightness; inherited
card chroma compensates to preserve neutral surfaces and the existing lift.
The same bounded fields, bucket invalidation and horizontal strip are retained.

## Faint Day Elevation And Neutral Night Surfaces

Theme.surfaceBrush selects a horizontal shared 48x1 strip for aspect ratios >=2,
retaining the diagonal field through 1.5 and continuously redirecting samples
between those endpoints. The 192-byte strip is copied
from existing field diagonal samples only when its shared color key changes;
resize and painting never regenerate pixels or create per-card images.
AppearanceTests checks equal colors along vertical samples and stable texture
keys across resize; controls use complete owner bounds, not individual cells.

Surface.installElevation owns the non-native, input-transparent sibling for all
Surface variants and MarkdownView. It uses the shared PNG/slice painter with a
separate Surface profile, leaving popup/window strengths and geometry unchanged.
Only visible day cards retain the lightweight painter; no per-card texture or
blur cache is created. Hide, reparent, destroy and night transitions release it.
Theme owns the 15-DIP falloff and 0.10 strength, wider and fainter than the initial
8-DIP/0.12 draft. ShadowCacheTests caps alpha at 26/255 and requires zero at night.
AppearanceTests checks actual faint pixels, no native window, release and twenty
mode cycles. Real-host acceptance records private/USS and objects across six
three-page/mode cycles; visible painter counts must be 2/2/1 with no accumulation.
Historical stage: night surface head and inherited chroma retained 75% at
unchanged lightness, then kept the existing lift. Current 7/8 retention and the
shared 235/255 tail are specified above; this paragraph records the earlier stage.

## Table And Slider Interaction Regression

PixelPaint rejects separator axes outside the viewport/explicit clip before
fractional boundary snapping. Offscreen horizontal/vertical lines at five DPRs
and a partially visible last row must not leave a false line at the bottom.
The 2003-row test counts delegate paints at top/middle/bottom and bounds work
by visible rows times columns; widget count stays independent of row count.
Night surface head and inherited background samples both lift by 3/255 before
the existing shared blend; day/root field/outline/shadow remain unchanged.

The redundant process-memory hover toggle and its ResourceMonitor option were
removed. Old saved values are ignored; CPU/memory/GPU/percentage settings remain
unchanged. TitleStatus uses its normal status-text tooltip. AppearanceTests
asserts the removed checkbox is absent while retained sampling controls work.
MemoryPercent defaults to false for fresh settings; saved explicit choices are
preserved. Absolute title memory includes MB (including the unavailable marker).
Tests verify the fresh default and bidirectional MB/percent display switching.

FileHeader uses Qt's last-section stretching so manual column resizing cannot
leave an uncovered header/row tail. FileTable clears hover on viewport Leave,
including entry into the header, rather than waiting for the whole table to leave.
ScrollStyle owns left-button absolute slider positioning and disables page-click
stepping; ScaleSlider retains frozen screen-space drag geometry. Labeled UiScale
sliders reject hover, drag and caller-assigned tooltips; their ticks remain visible.
The shared slider regression locks this policy. Unlabeled Palette tooltip values
update through sliderChange even during signal-blocked palette initialization.
Wheel/value gestures replace incomplete hex drafts; interface brightness remains
independent of the primary hex value, matching upstream. ThemeAppearance derives day
row states from current surface brightness; shared button/navigation interaction
colors cache both accent and surface instead of assuming white.
Widgets tests cover direct clicks, blocked tooltip updates, viewport exit,
last-column coverage and existing live-scale/manual-distribution contracts.
Appearance tests cover draft replacement and dim-day state separation.

## Shared Surface Field

Baseline Git commit 3e0e3ac precedes this visual change. Root/dependency bundles
and the existing Qt local diff were verified before production edits.
ThemeAppearance derives one shared 48x48 surface field from the existing root
field, with a neutral upper-left region and a broad eased bottom-right blend.
Day inherits more background color than night. Surface and MarkdownView reuse
Theme.surfaceBrush and PixelPaint rounded outlines; ordinary table cells and
headers map Surface.backgroundBrush to the same owner coordinates. This clears
Qt's rectangular selection underlay without a solid fill, preserving rounded
selection/hover fills and column-to-column field continuity.
NavigationSplitter keeps its divider and native drag behavior, but paints the
same root-aligned background as its neighbors instead of an unrelated solid strip.
AppearanceTests characterizes the old failures, checks endpoint inheritance,
bounded/shared image reuse, native view coverage and handle pixel alignment.
Shared-control gates reject solid surface/Markdown/handle fallbacks and item
underlays. Final acceptance includes both modes and real host captures for home,
settings and About, plus the existing popup shadow/transition matrix.
Endpoint sampling tests reject texture wrap at the head/tail; shared-control
checks reject independent gradients and direct raw theme texture access.

## Atomic Menu Surface And Settings Alignment

Compact shadow regressions cover corner/edge slice continuity (85/100/150/200%
and DPR 1/1.25/1.5/1.75/2), monotone falloff, transparent outer corners and
day/night depth bounds. Popup depth uses Theme.popupShadowOpacity; main-window
depth and its existing default slicing path are unchanged. Presence and atomic
presentation alone do not certify visual shadow quality.

AppMenu now uses WindowShadowPaint in the same alpha backing store as its body,
not a separately mapped native shadow. The earlier UpdateRequest/exposure guards
below remain history, not the current menu presentation mechanism. Ordinary
window external shadows and their backend tests remain unchanged. Popup/exec
keep the requested body anchor while reserving a transparent shadow inset.
ShadowCacheTests checks co-resident translucent shadow pixels and absence of a
native helper; backend tests still exercise standalone native shadow targets.
TitleMenuTests verifies the active anchor's actual hover-fill pixels while the
popup owns mouse input. AppearanceTests checks mixed-height row centers and the
shared slider track/label geometry, plus night surface/background separation.
Historical stage: night surface chroma was reduced by one quarter without changing day/background
tint or surface HSL lightness. Mode preference tests cover independent persistent
colors/brightness, reload and subsequent mode switching, not only live previews.
Final Windows/Linux frozen acceptance and captured native images are required.

## Appearance And Resource Status

ThemeAppearance owns per-mode colors/brightness and entry-snapshot rollback.
Palette wheel/brightness/hex edits preview without saving or save toasts; normal
menu close commits once only when changed, while Cancel restores without writing.
paletteEditsCommitOnlyOnClose covers day/night, normal close, Escape, Cancel and
unchanged close. Selected Windows/Linux palette/preview contracts passed at
473bcd0032baa6726e7c85e09ddd7d842deeabd68b1f417d5bc31bcb32438c92;
build/palette-close-acceptance.json preserves that report. Ordinary settings
autosave remains separate and unchanged; only the palette's edit transaction
is excluded from per-gesture save notifications.
ColorPalettePopup reuses AppMenu, ActionButton, TextInput, ScaleSlider and the
pinned upstream wheel asset. CheckBox is the only binary settings control owner.
Palette presets use five fixed slots per mode, the existing settings owner and
shared circular ActionButton rendering. Missing preferences initialize day with
each mode's default primary plus #539844; explicitly
cleared lists remain empty. Adding never replaces or duplicates a color; selection
previews through the existing palette transaction, while explicit add/clear writes
only the current mode. Preview-only palettes retain edits locally.
Preset right-click commands use an AppMenu child registered through
setContentAnchor and the shared screen anchor at the right-click point, rather
than the normal outside-edge submenu placement; action callbacks are owned by the panel and the child retires
on hide. An explicit shared AppMenu child-command policy retains the editable
parent and its preview; blank presses inside a shared menu body do not dismiss
the form, while outside presses continue to close it. The control contract rejects private menu construction and palette
submenus that bypass this lifecycle. PalettePresetTests exercises right-click,
selection, blank presses, duplicate/full feedback and cleanup; popup_lifetime_contract
covers the shared cascade owner. The plus glyph uses shared ActionButton idle
opacity; five smaller swatches retain the previous total column height.
AppToast and FileDrop select the shared Surface notification elevation with day
strength 1.5 and night strength 1.35. Inline and floating cards use the same theme-specific
strength; no shadow bitmap, timer or additional widget is introduced. The palette
preset test verifies duplicate feedback and both theme strengths.
Floating Surface cards, including file-drag feedback and popup-adjacent toasts,
share the same Surface shadow asset, spread and vertical offset as inline cards;
their transparent margins reserve the full shadow without changing body width.
ShadowCacheTests verifies the actual drag preview in both themes.
Local non-folder rows in details and tree views use FileRowActions' existing
name-column command slot to toggle the single FileDocumentPreview. The arrow
tracks the displayed path and open state, and stays outside the preview's
obscured area; explicit row choices preserve the preview lock state.
DocumentPreviewTests::rowPreviewArrowUsesSharedPreview covers both views.
Archive previews use the same DocumentPreview text surface and hierarchy-line
formatter as folder previews, with the existing bounded, cancellable archive
listing backend. They do not create an interactive archive browser or extract
file contents. A password-protected archive reports the existing opening path.
The expand/preview arrow sits immediately before the reserved new-window slot.
For files and folders the new-window command is not created until the row has
remained hovered for 600 ms, then fades in through the shared ActionButton.
Changing rows or retiring the view cancels the pending timer and fade.
The reserved slot includes its final inter-button spacing, so presenting the
delayed button cannot shift any existing row command.

All new features and changes must review the existing component catalogue first;
reuse an existing owner when its capability applies. New public component APIs
outside the frozen component_owner_baseline.json inventory must record the
existing registered owners reviewed, the missing capability and the acceptance
matrix in component_catalog.json. check_component_catalog.py rejects missing
reviews and unknown owners; check_control_contract.py rejects known native
control and rendering-owner bypasses. These gates cannot infer semantic
equivalence, so the documented review also applies to edits of existing files.
Circle geometry is owned by PixelPaint (and icon artwork by Icons); all other
production UI files reject direct ellipse drawing. Circular ActionButton surfaces
must call that owner, and palette swatch edge coverage is checked across scales.
ResourceMonitor copies pinned upstream native current-process counters, with one
bounded asynchronous worker and a one-second timer only while a consumer is
visible. GPU remains unavailable (`--`), matching the reference backend.
AppearanceTests covers input coalescing, no preview persistence, RGB display
bucket deduplication, rollback, mode isolation, settings propagation and teardown.
The original native desktop failure reached a derived-object callback during
destruction; the focused post-fix debug/ASan case passed its assertions. A later
ASan startup hit recursive signal handling, so it is not a passing acceptance run.
BackgroundPaintBenchmark compares full-resolution mixed radial fields and
bilinear 48px fields across DPR 1/1.5/2, including changing colors. These are paint costs,
not presented-frame latency or proof of superiority over the upstream application.
Full source-frozen cross-platform and native palette replay remain required.
Palette boundary regressions cover native editable-text corner pixels, transparent
scroll viewports, circular cursor hit regions, theme-aware slider grooves and
nonuniform day/night fields at minimum/default/maximum brightness. Settings
typography shares the ordinary command tier and Surface owns framed group spacing.
Surface hue responsiveness is checked at minimum/-20%/default/maximum brightness
in both modes, including rendered toolbar pixels and unchanged hue-to-hue
lightness. Night defaults to -20% without replacing explicit preferences.
The darkest night gray anchor is reduced and background chroma no longer fades
at brightness endpoints. Optional capture records both native hosts and extrema.

## Title Commands And Frame Geometry

The settings title menu contains Preferences followed by Create Desktop Icon,
both routed through TitleMenuBar/AppMenu/QAction. Desktop shortcut creation has
one native runtime entry: Windows ShellLink/IPersistFile and Linux desktop-entry
files in QStandardPaths::DesktopLocation. The executable target is the current
native application, never a development Python launcher. Windows reuses a matching
link and rejects conflicting targets; Linux repairs this application's entries
and executable permissions, while preserving foreign files, directories and links.
Linux Exec quoting handles Unicode, whitespace, percent field codes and shell
characters; paths with line breaks are rejected. Percent-bearing Linux targets
use the system env executable as the initial
Exec token to accommodate GIO validation; env immediately replaces itself with
the native target, without a shell or resident helper. ApplicationBranding and
ApplicationIdentity share the accepted multi-resolution artwork across native
windows, EXE resources and desktop entries. The upstream desktop-repair backend is
imported with pinned provenance. RuntimePaths::launchTarget selects the adjacent
outer launcher for packaged runtime entries; source entries remain native source
executables. Source Wayland identities use a separate hidden desktop entry.
No font asset or runtime icon generator is needed. See update_pipeline.md for
per-platform evidence and the remaining physical-shell screenshot boundary.
Windows link guards use isSymbolicLink, not the legacy isSymLink predicate that
also classifies native .lnk shortcuts as links and would reject repeated creation.
The Windows build deploys only CMake's actual target runtime DLL dependencies
beside the application. Desktop links do not point to run.cmd, Python or an extra
bootstrap executable. desktop_launch_without_sdk_environment exercises the real
host with a system-only PATH and no QT_PLUGIN_PATH. This increases build-directory
disk usage by the required Qt DLLs, not the set of runtime modules already used
by the application. Release builds without acceptance omit the Qt Test dependency.

AppToast is the shared nonactivating command receipt owner. It composes Surface
and Theme metrics, with the existing per-window bounded stack and duplicate
counter. One shared ActionButton close command sits at the internal end, centered
for one line and top-right for wrapped/newline text, with equal top/right inset.
The actual selectable QLabel measures its unwrapped width before close/counter
reservation and native wrapping; geometry settles synchronously before show.
Manual close and expiry share dismissal, retire the surface/menu and admit queued
receipts. Floating popup-adjacent receipts retain nonactivation but accept close
input. Host hide/destruction retires all owned content. Regressions include
toastCloseUsesSingleLineCenterMultilineCornerAndQueueRetirement,
toastNativeMeasurementDoesNotOrphanChineseLastCharacter and existing duplicate,
selection/menu, queue, inline-shadow, popup and measured memory contracts.
Its single-shot timer is a notification display lifetime,
not a geometry/input recovery mechanism. DesktopShortcutTests covers native
creation, idempotence, conflict protection, Unicode/path parsing, permissions,
failure cleanup and feedback reclamation. Real-host Linux acceptance clicks the
settings menu twice in an owned temporary HOME; Windows COM tests write only to
temporary directories. Other compositor/desktop launch trust policies are not
implicitly certified by this matrix.

TitleMenuBar reuses ActionButton and AppMenu. Press alone does not open a menu;
release toggles it, hover switches between active groups, the shared popup anchor
consumes a second trigger press, and a drag cancels activation. Native dragging
enters FramelessWindow's host handoff and the existing Linux CSD/Qt backend,
without a new geometry mover. Closed menus are deleted, not retained per button.
TemplateWindow remains the only page-lifetime owner: release notes route to
AboutPage and preferences route to LayoutSettingsPage. TitleMenuTests exercises
release/toggle/switch/drag intent, menu reclamation, page routing and log export.

LogExport automatically publishes a date-named ZIP in the application data root,
then TemplateWindow requests native file selection through FileReveal. There is no save-file dialog or TXT-only
fallback. The native miniz 3.0.2 backend uses DEFLATE level 6, ZIP64, one transient
C++ worker, bounded input reads and at most 4096 file identities. Inputs retain
their relative directories and each opened file's initial size. Symlinks are
skipped, concurrent work is rejected, and cancellation/failure removes partial
output without overwriting previous exports. Support metadata includes OS/kernel,
architecture, Qt/QPA and display scale, without machine/user/hardware identifiers.
RuntimeLog captures Qt diagnostics through one bounded file owner: current and
previous files are each limited to 1 MiB. No runtime Python, JS engine, upload,
extra compression process or whole-log memory buffer is introduced. App-specific
proxy/browser collectors are not part of this generic template. Native archive
roundtrip, metadata, collision, interruption and cleanup contracts are covered
by TitleMenuTests; full platform acceptance remains required after source freeze.

NavigationSplitter keeps Qt's handle/grab/resize implementation. Zero-width
handles have an expanded input rectangle; its press offset is converted back to
the nominal divider boundary. Previously each native drag lost two pixels, until
an unchanged release position fell outside the next grab target. Native evidence
records repeated release/press without intervening motion, not just QPA clicks.

WindowShadowPaint preserves the reference asset's full corner slice (inset plus
radius plus two-pixel source bias) and edge-only strips. CornerClip clears square
child content but restores the same inline shadow underneath its rounded notches
with destination-over composition. Windows keeps its external-shadow path. No
second full-window image or independent asset cache is added. Linux body-corner
alpha must include translucent black shadow, whereas external-shadow hosts keep
transparent body corners; outer window corners remain transparent in both cases.
The old zero-alpha-only body-corner test missed these erased shadow notches.

Surface toolbar/table variants share Theme.surfaceRadius, including toolbar
shadow geometry. Default displayed 100 percent retains the previous toolbar
radius while reducing the table radius; zoom changes both through the same role.

## Shared Symbol PNG Pipeline

Icons::symbols is the single ID/codepoint registry. Development-only IconAssets
exports 192px transparent PNGs directly to icons/ui/{light,dark}; no Microsoft
font is distributed or required by the runtime. RasterIcons owns size/theme/color
variants in the bounded global QPixmapCache, with no per-button bitmap storage.
Icons::paint preserves procedural checks/chevrons/account and routes former font
symbols through that owner. Physical size includes the painter device transform.
symbol_asset_integrity rejects missing theme pairs, registry drift and hash drift;
symbolsUseSharedThemeAssetsAtEveryDpi checks nonempty alpha, requested sizes,
color and shared-cache identity. check_icon_assets.py verifies the flat files,
theme parity, duplicate hashes and manifest. The obsolete HTML catalog and its
generator are removed. sun is the single theme-sun asset; close-action names the
command cross separately from the caption close. Folder artwork remains available.
The checker and exporter are development tools, never production startup work.

Linux manual previews use isolated_linux_desktop.py --interactive explicitly.
Automated defaults remain bounded and input-isolated; manual previews do not
inject input or move the system cursor. Closing the preview app cleans up its
owned desktop tree. No claim of physical mixed-monitor acceptance is made.

The WSL mount-namespace boundary restores allowlisted Qt/chrome/theme/display
configuration only after setpriv drops privileges. sudo's environment reset must
not silently turn a requested custom frame into system decorations. The owned
X11 desktop declares its actual XFCE session before launching children.
linux_desktop_environment locks command transport and secret exclusion;
customChromeCannotSilentlyFallBackToSystemDecorations requires the real host's
frameless flag, alpha surface, visible custom title/buttons and rounded clipping.
These checks fail rather than skip if the selected shell branch is wrong.

X11 ShapeInput uses nativeSizePx of the QWidget geometry being committed, not
XGetWindowAttributes from an independent connection before Qt commits its resize.
The stale query previously left a 564x404 input region on a 1609x780 client.
x11InputRegionTracksTheWholeVisibleClient compares server geometry and actual
ShapeInput at multiple sizes. linux_input_probe.py --verify --interactive checks
the live app's region against its native size/extents and host devices without
injecting input. The real-host emptyListSpaceSupportsContextAndBandSelection
checks blank-list QPA dragging, selection-band lifetime and context-menu routing;
QPA dispatch alone is not proof of native server input routing.

Linux desktop policy includes GNOME/Xorg, Cinnamon/Muffin, MATE/Marco, XFCE/Xfwm4
and KDE/Plasma on X11, all four desktop identifier sources and the explicit
extra-token override. Native Wayland sessions retain the existing system-policy
default unless explicitly overridden. The token/override matrix is automated;
only XFCE is currently runtime-accepted here. Other compositor combinations need
their own real-session acceptance; do not equate policy parity with that evidence.

Menus publish external-shadow state after their backing-store UpdateRequest,
not during showEvent before their QWindow geometry is committed. The imported
shadow owner uses the internal x11_shadow_surface uploader for a server-owned
background pixmap: map/reparent/expose cannot discard the uploaded pixels.
There is one retained server surface per live shadow, released on replacement
or native-window destruction, and no new CPU image cache or repaint timer.
The developer importer records this scoped adaptation; --shadow-only avoids
regenerating unrelated imported platform sources. The source cap is unchanged.
linuxMenuShadowHasPixelsAndDoesNotInterceptInput checks real mapped shadow
pixels, empty ShapeInput and hide-time destruction. Linux desktop acceptance
now includes the shadow suite instead of skipping it behind Windows-only tests.

Popup shadows mirror the target's override-redirect role before mapping. A popup
shadow must not enter the WM's normal-window placement policy independently of
its menu. The native regression compares actual root coordinates with the shared
shadow owner's rectangle immediately and after WM processing, in both themes.

The QWindowKit Qt context accepts host content-frame margins for its existing
resize hit testing; the visible frame, not the transparent shadow margin, owns
the eight resize targets. x11VisibleFrameHasEightResizeTargets exercises these
targets with QWindow events without moving the system cursor. This is hit-test
evidence, not proof of a native window-manager resize gesture.

LinuxCsdState imports the reference native move/extents handoff through the
development-only import_linux_csd_state.py, with source/output hashes. It retains
the maximized-drag extents lock, desktop-specific native move routing and the
synthetic-release/unmap completion rules; focus/leave do not finish a WM move.
The reference still has residual maximize/restore jitter. Neither this migration
nor a language change establishes that it is fixed. Real native gesture and
presentation evidence remains required per actual desktop/compositor; GNOME,
Cinnamon, MATE and KDE sessions are not installed in the current WSL environment.

verify_linux_native_gestures.py is part of build_linux.py --desktop. It refuses
input unless the owned Xephyr process, display and disabled host devices match;
only that server's XTEST devices receive events. It launches the real executable,
performs twelve large alternating caption drags, eight native resize directions,
three double-click maximize/restore cycles and a maximized drag-to-restore.
Each drag releases the button, moves the private pointer and samples geometry
three times with pauses. Initial fixture placement alone uses a geometry setter;
no gesture outcome is produced by setting geometry. Root PNGs preserve maximal,
restored and drag-restored presentation. Closing the executable must restore the
gray test desktop to identical pixels. This does not certify continuous-frame
jitter, all minimize/restart combinations, mixed-DPI monitors or other actual WMs.

Linux native shadow readiness requires a visible, exposed target. The previous
backend could map a shadow for an unmapped menu. The regression
linuxShadowWaitsForVisibleExposedMenu failed before this guard, then checks that
normal popup/update presentation still creates the shadow and hide destroys it.
This is a shared native-owner guard, not an added delay or per-menu workaround;
Windows retains its existing native visibility policy. Composited first-frame
timing remains distinct from target-readiness evidence.

## Shared Tooltip And Adaptive Columns

The sample toolbar omits the move command button. Its QAction/glyph definition
and all icon assets remain available; neighboring commands and wrap layout are
unchanged. toolbarOmitsMoveWithoutDeletingItsDefinition locks the narrow scope.

Double-click autofit uses FileDelegate's painted 14-pixel font and shared text
insets, including the selected name weight and exact inline command geometry.
There is no separate 18-pixel measurement font or unscaled 190/50-pixel padding.
The actual header-double-click regression covers zoom 85/100/125/150/200,
with command space reserved regardless of current selection to avoid width churn.

AppToolTip owns one transient callout for widget, model/delegate, menu action and
slider hints. One public intent timer starts on actual target entry, always
650 ms for every hover hint. Pointer motion inside a target does not restart it;
switching widget/cell targets restarts the full delay and leaving cancels it.
Native ToolTip help events route to that same pending intent, never adding a
second delay or bypassing it. Explicit live slider readouts update immediately.
The public controller owns routing, directional placement, screen clamping, arrows and
reclamation. It ports the reference callout metrics: 8-pixel arrow/edge inset,
7-pixel anchor gap, 10-pixel text inset, 120-380 total body width before screen
clamping. Navigation prefers right; other controls prefer above. Opposite sides
are selected when space is insufficient. No QML/JS engine or per-button popup
cache is added. Live slider content reuses one window; leaving, clicking, scrolling,
source destruction/hiding, host motion/deactivation and scaling release it.
The arrow and body have one continuous closed perimeter, not two edge-touching
subpaths. Seam pixels at all four arrow bases must equal the opaque body fill.
Tip shadows use PopupSurface's continuous edge/radial gradients, centered with
8 design pixels of spread and 10 pixels of transparent padding. Day/night strength
remains 0.52/0.78; no asymmetric oversized layers, blur effect, full-window cache
or shadow timer is used. Passive popup setup
also owns native input transparency and no-activation flags.

Theme.outerOutlineColor is the only outer-border role for window, menu and hint:
day uses accent at 0.45 alpha, night uses opaque #666666. Interior dividers retain
their separate existing role. PixelPaint owns the one-physical-pixel outline.
The ownership gate rejects independent popup outline roles, disconnected callout
unions and missing shared hover delay; gate unit tests exercise these bypasses.
AppMenu marks its Theme palette as menu text: active/inactive enabled foreground
uses the existing strongText variant (#090909 day, #ffffff night), including
submenus and live theme changes. Disabled foreground and application prose roles
remain unchanged; no per-action colors are introduced.

PopupSurface is the only UI owner of transparent native popup initialization:
frameless and no-native-shadow flags precede translucent alpha configuration.
Menus and tooltips both enter it. The old Qt tooltip path lacked the required
Windows frameless flag; its missing-flag regression failed before the repair.
The control gate rejects direct QToolTip::showText, raw tooltip/popup creation,
and local translucent-background initialization. Gate unit tests exercise bypasses.

tooltipDirectionAlphaAndLifetimeMatrix covers four directions and flips, screen
corners, day/night, zoom 85/100/125/150/200, four fully transparent image corners,
opaque body pixels and destruction. Windows native popup tests repeat at OS
scale 1/1.25/1.5 and assert WS_EX_LAYERED on the actual HWND, not just a widget
attribute. HostAcceptance enters the real navigation hint and captures its alpha.
The matrix also asserts native input passthrough/no-activation, arrow-base seam
pixels, nonzero translucent shadow samples and visible day/night menu borders.
Entry, target switch and leave timing have event-driven regressions, including a
pre-repair failure proving that entry alone previously did not schedule a hint.
Stale native help after leave cannot resurrect a canceled hint. Target timing
tests inspect the real one-shot owner and visible result, not fragile wall-clock
assumptions under virtual-machine scheduling. Shadow pixel scans assert symmetry,
monotonic falloff, bounded per-pixel alpha changes and zero alpha beyond spread.

ShadowPaintBenchmark compares compact six-layer, shared gradient and nine-slice
bitmap painting on identical 160x36-design-pixel bodies at DPR 1/1.5/2, 2000 paints.
Local Windows software-raster measurements before final acceptance were roughly
184/225/359 microseconds for compact layers, 9/16/21 for gradients, and 45/73/113
for bitmap slicing. These are paint-only measurements, not presented frame times.
The 160x160 bitmap decodes to 102400 bytes; gradients need no extra bitmap source.
The benchmark records decode separately from file I/O and writes evidence to
dev/artifacts/acceptance/shadow-benchmark.txt with paired matte/alpha captures.
The gradient owner is selected for hints; the existing window/menu native shadow
backend and its asset/cache lifetime remain unchanged. There is no universal
claim that gradients outperform the other methods at every size or platform.
These are raster/native-window contracts, not a claim of DXGI/compositor capture;
physical mixed-monitor/compositor acceptance remains separate.

FileTable distributes default readable widths at 40/26/15/19 percent, reserves
column minimums when narrow, and preserves manual proportions on later resizes.
No dataset scan or per-row widgets are required. Date typography retains its
metric-based alignment with one design pixel of optical lowering; title and
disclosure alignment are unchanged. Widget tests cover these public owners.

CRoundedFrame is an independent frameless-window architecture template.
Shared implementation belongs to `ui_runtime/cpp/windowing`; pages must not
implement their own native window filters, shadows, or state recovery.

## Current Rename Acceptance

The project directory, CMake project, executable, application settings namespace,
Designer shell and host class use CRoundedFrame / TemplateWindow. File-oriented
controls remain replaceable sample content, not a cloud-service implementation.
Windows rebuilt from a fresh build directory after the rename; all six CTest
groups passed. Real theme, navigation, Ctrl+wheel, page-lifetime and scrollbar
checks passed. The native pointer resize script shrank the window successfully
but did not initiate its second, expanding drag in two runs. This interactive
resize case remains open; passing native geometry tests do not supersede it.

## Source Ownership

- QWindowKit: native caption input, hit testing, system menu, client calculation.
- FramelessWindow: QWidget content, shared title bar, state persistence and alpha corners.
- CornerClip: final input-transparent four-corner alpha pass; no full-window effect cache.
- NativeWidgetHostAgent: Windows native geometry synchronization with rectangular regions;
  old embedded-host GDI erase and client calculation are intentionally excluded.
- ExternalShadowController: imported reference shadow bitmap cache and fade lifecycle.
- WindowHierarchy: imported reference logical hierarchy and native stacking policy.
- Linux helpers: imported QWindow/X11 helpers; Qt headers precede Xlib macros.
- Importer: development-only explicit snapshots with source/output SHA-256 and
  adaptations recorded in `windowing/imported/manifest.json`.

## Repairs And Tests

Text selection has a distinct Theme.textSelectionColor: #b9d7f5 by day, the
existing selection color by night. Theme.palette(widget) owns text-widget and
viewport classification; ScrollStyle admits new controls through polish.
Rows and menus retain Theme.selection. Version dates retain their small font,
with a native baseline offset derived from the fonts' fixed capital/numeric
heights on the actual viewport, not current character outlines or a pre-show
layout. Disclosure shares that fixed visual center. Font leading and selection
rectangles do not define it. Alignment is independent of text content,
wrapping and DPI. Cold-entry tests load at a narrow width before first show
and verify the date before any toggle. Pixel tests
compare version/date centers in both themes at four scales. Window corner,
outline and native shadow geometry use Theme.windowCornerRadius=10 logical
pixels; maximized/fullscreen windows stay square. Existing fractional-alpha
tests additionally verify the actual CornerClip radius.

Command labels and table headers use Theme.commandTextWeight (Normal), while
page headings and selected filenames retain their separate emphasis roles.
ActionButton exposes the same font on its widget and painter; sizing uses that
font too. Four zoom levels lock weight, one-time pixel sizing and label fit.
This change does not alter text color, antialiasing or raster backend.

Page gutters are measured from the navigation's visible right boundary, not
only from the page viewport. NavigationSplitter uses Qt's overlapping zero-width
handle: the grab target remains interactive without consuming layout width.
The gutter matrix covers toolbar/table, Settings and About; compact/expanded
navigation and 85/100/125/150 percent scales. Existing real-host divider drag
contracts must still pass on Windows and Linux.

Release-note disclosure uses the public ActionButton, not inline document
images. The public Icons owner centers both chevron directions. Visible
header buttons alone are instantiated; a 500-section scroll test checks
reclamation. Keyboard activation, repeated toggling and selection isolation
are covered. The overlapping navigation handle paints the divider through
PixelPaint; `ApplicationBehaviorTests::navigationHandlePaintsTheVisibleDivider`
captures the real handle at 85/100/125/150 percent and prevents an invisible
hit target from replacing the visible line.
check_control_contract.py is mandatory in builds and CTest, rejecting raw page
buttons, unregistered button subclasses and image-based disclosure commands.

| Contract | Evidence | Boundary |
| --- | --- | --- |
| Maximize client equals monitor work area | Native shell test reads ClientToScreen/GetClientRect | Current Windows monitor only |
| Maximize/minimize/restore/fullscreen | Native title-button/state test | Physical multi-monitor pending |
| Smooth corners during native sizing | Fractional-alpha tests for all four corners and live resize; 100/125/150/175/200 percent scales | Physical mixed-DPI drag pending |
| Bounded native calculation during resize | Native event counter; fewer than 16 calculations per tested resize | No timer recovery |
| No GDI erase over QWidget content | Native backing-store pixel test | Visual pointer smoke also performed |
| Logical child overlap and destruction | Hierarchy test | Arbitrary-depth interactive stacking pending |
| Shadow cancellation, cache and destruction | Imported shadow suite | Detailed tests preserve upstream bodies |
| Shadow capacity recovery | New cache tests: defer shrinking during live resize, shrink idle capacity above twice demand | Small oscillations reuse the existing bitmap |
| Shadow source reuse | QRC assets share constBits across live states | No extra permanent asset cache; local-file loading unchanged |
| Shared button icon alignment | Painted-pixel centering test | Icon+label uses a centered combined group |
| Half-size window | Minimum-size and both-scrollbars test | Content layout not compressed or dropped |
| Menus, models, selection, editing, lifetime | Widgets suite; Windows pointer selection/delete smoke | No remote service is implemented |
| Theme lifetime | Widgets suite tests reentry, input transparency, completion and resize cancellation | 180 ms crossfade retains one temporary old frame, not a ripple canvas |
| Shared scrollbar interaction | Both-axis thumb dragging, keyboard range, hover animation and hide cleanup tests | Neutral palette fits the demo; no business scrollbar subclasses |
| Linux compatibility | Qt 6.8.2 compile; widget and geometry tests | Offscreen; not compositor certification |

SetWindowRgn dispatches synchronous geometry messages. Its cache must be
published before the call and rolled back on failure, not updated after return.
Otherwise nested messages resubmit the same region, amplifying paint disruption
and temporarily invalidating the client calculation. QWindowKit's native context
also restores the previous nested context instead of unconditionally clearing it.
These are event-ordering fixes, not delayed geometry patches. Alpha edges replace
the original binary rounded clip; retaining that clip would discard antialiasing.
Windows maximize/restore commands use the native window-placement path so Qt's
translucent frameless bookkeeping cannot overwrite the normal restore bounds.
The native bounds are checked before and after the maximize/minimize/restore cycle.

## Memory Evidence

`python dev/tools/measure_window_memory.py` compares the same binary, content,
physical client size (1688 x 800), and native DPI. It does not trim working sets.
One current Windows sample, in MiB:

| Mode | Private, steady | Private after repeated resize | Working set, steady |
| --- | ---: | ---: | ---: |
| System chrome | 14.68 | 12.89 | 39.45 |
| Custom chrome and shadow | 21.39 | 19.65 | 53.48 |

The after-resize column above is retained as historical output but is no longer
accepted as a same-size comparison. The tool restored the requested 1000 x 650
client rather than the larger client admitted by startup layout, so the lower
pixel-surface cost was a smaller-window result. The corrected tool records both
client sizes, restores the first actual client and emits private-region buckets.
A 2026-11-14 corrected custom-chrome sample at 1236 x 880 measured 21.36 MiB
before and 21.54 MiB after repeated resize, with the same client dimensions.
The forced system-chrome branch currently exits with 0xC0000005 and must be
repaired before a new system/custom delta is accepted.

This is not proof of a global minimum or a whole-application benchmark. A full-window
32-bit shadow backing bitmap alone scales with physical pixel area; decoded
pixels, not compressed PNG file size, determine that storage cost. New samples
can vary. Keep Private and working set separate and compare identical workloads.

After the theme/resource work, another same-size sample measured system/custom
Private at 16.20/21.18 MiB. Four successive completed theme changes measured
22.66, 22.65, 22.65, 22.65 MiB. This supports bounded behavior for that workload,
not an absolute zero-waste or minimum-memory claim. The existing root backing
store and per-window native shadow DIB remain the principal pixel-area costs.

Current alpha-corner/crossfade sample: steady Private 21.45 MiB before theme
switching and 21.59 MiB after four completed switches. Sampled transition peak
was 26.70 MiB because one old frame is retained for 180 ms. Working set after
switching was 61.43 MiB; it includes shared mappings and is not Private memory.
The matching framebuffer sample is 1688 x 800 physical pixels. This is not a
zero-cost transparency claim, and larger windows have larger transient frames.

## Resource Retention Policy

Cache by workload, not by file extension. Frequently reused immutable caption
artwork uses Qt's bounded shared pixmap cache, keyed by asset/variant and actual
decoded pixel size; buttons do not each retain their own bitmap. The imported
QRC source bytes are SHA-256 checked against reference. One-off crossfade frames are
not inserted into that cache and are cleared at completion or cancellation.
Shadow sources share pixels among live windows, while each native shadow owns
its own geometry-dependent DIB and bounded resize slack. Large idle DIBs shrink.

Caption artwork uses the shared reference metric formula, normalized so displayed 100%
corresponds to the built-in 1.10 design scale (19px canvas / 32px control / 40px title bar). Dotted focus painting was removed
from the shared caption/action buttons. Qt's keyboard-focus modality determines
whether a thin solid outline is shown; mouse clicks do not leave that outline.
Scrollbars reuse a single application style and native QScrollBar behavior,
but use this demo's neutral light/dark palette, not an unrelated accent-colored palette.

## Build Dependency Guard

The original MSVC include-prefix cache contained mojibake and Ninja recorded zero
header dependencies. That can produce stale-layout objects and heap corruption
after a header edit. The Windows build entry now probes the actual compiler's
localized include output, supplies its prefix to CMake, and cleans once if the
prefix changes. A verified TemplateWindow object now records 233 dependencies.
Subsequent builds remain incremental. Do not reuse zero-dependency objects as a
performance or runtime baseline, or silently remove this guard.

## Shared Chrome And Selection Follow-up

Caption artwork retains the complete reference PNG canvas (including intentional
transparent padding). Do not crop visible alpha and independently enlarge each
glyph. At the normalized baseline, the title bar uses 40px height, 32px controls,
19px icon canvases, 1px inter-control spacing, a 13px separator gap and a 6px right margin.
The separator is a subtle theme hairline, not QFrame's default foreground line.

Theme owns shadow opacity for both native Windows and inline Linux backends:
light 0.5, dark 1.0, using the shared theme metrics. The alpha corner eraser
extends beyond the body so a fractional-DPI final pixel is cleared completely.
All four extreme pixels and antialias coverage are tested, including odd sizes.

SelectionBand owns a lazily created, input-transparent rectangle for item views.
Qt retains normal row selection; empty-origin drags select intersected visible
rows through QItemSelectionModel, preserving Ctrl toggle and Shift addition.
The rectangle is deleted on release, Escape, focus loss or hiding, not cached.
Its widget now stays viewport-fixed while the painted rectangle moves. Dirty
regions contain only changed fill, moved edges and affected rounded corners.
largeBandUpdatesStripsWithoutLeavingStalePixels records viewport paint area and
update time, checks raster backing-store pixels against a full repaint, and
covers crossing the anchor, offscreen drag, resize, scroll and release. Existing
Ctrl/Shift, Escape, input transparency and one-physical-pixel outline checks remain.
At 1400x860 logical / DPR1.25, one Windows non-input desktop comparison reduced
night update work from 10.11 to 3.27 ms and painted area from 90.17% to 2.49%.
These are unchanged-row large-band moves, not presented latency or a CPU-percent
guarantee. No additional bitmap cache is retained; gesture start/end and actual
row-selection changes can still require larger repaints.

ScrollStyle uses overlapping native scrollbars, an empty background and no
arrows. Resting opacity is zero; entering the trigger animates opacity and
thickness, leaving fades it out. ScrollMotion owns one bounded animation per
live scrollbar; there is no idle timer. Native resizing still owns the extreme
outer edge, so mouse acceptance targets the inner part of the trigger strip.
The real desktop verifier records before/release caption geometry, band pixels,
hover/fade screenshots and theme reentry memory. Initial four-drag results were
insufficient: the later large-drag/button-hover scenario reproduced a native
one-pixel shift at fractional DPI. See the Qt platform-plugin contract below.

## Shared Component Matrix

| Owner | Implemented | Remaining boundary |
| --- | --- | --- |
| Theme / Notifier | One zoom entry, Ctrl-wheel, live slider, normalized baseline, dark startup | Physical mixed-DPI desktops |
| ActionButton | Normal/primary/outline, icon-only, keyboard focus, disabled states | Exhaustive variant acceptance |
| AppMenu | Standard Qt actions, submenus, keyboard, physical border/separators | Not a combo-box implementation |
| FileTable / FileDelegate | Virtualized file rows, selection, sorting, inline editing | Generic domain-independent list |
| Surface / Separator / PixelPaint | Panel surfaces and common physical hairlines | Additional design-system variants |
| ScaleSlider | Native keyboard/drag state, stable screen-space live zoom, tick painting | More domain configurations |
| ScrollStyle / ScrollMotion | Shared inset, trigger width, hidden idle, hover expansion | Physical desktop combinations |
| SideNavigation / TemplateWindow | Compact/expanded navigation, active-page lifetime, data restoration | More pages are not implemented |
| RasterIcons | Original PNGs, bounded shared size/DPR cache | Linux font-based action-icon parity |

Editable and non-editable combo boxes are not implemented. Do not claim a full
complete component coverage or silently replace these missing variants with QMenu.

The paint build gate scans structural controls/pages for local QPen/drawLine and
raw QFrame separators. Decorative icon/checkmark paths and soft shadows are
separate artwork owners. Pixel tests cover opaque fills as well as transparent
outlines, avoiding a falsely symmetric extra inward pixel.

Windows shadows now use the Widgets frame-presentation owner, not uncommitted
WM_SIZING candidate rectangles. Native move/state and hierarchy routes converge
on the same owner; no polling/recovery timer was added. Resize acceptance checks
candidate rejection, post-paint geometry, actual edge dragging and frame timing.
Optional WIDGETS_TRACE_FRAMES separates body paint, update/shadow work and resize
latency. This is measurement, not proof of maximum possible optimization.

| Performance route | Required comparison | Evidence boundary |
| --- | --- | --- |
| Windows native live sizing | FieldRasterTests::resizeScrollAndNavigationCost, day and night, fixed DPR, same source fixture and isolated desktop. Compare p95 and maximum native step cost alongside shadow submission order and exact field raster contracts. | SetWindowPos and sizing messages exercise native geometry and Qt submission. Physical pointer and compositor cadence require separate acceptance. |
| Sidebar collapse and expansion | Same motion probe, compare intervals between distinct painted viewport widths, and retain the monotonic sidebar-width contract. Preserve tile cell metrics, wrap thresholds, projected rows and exact raster output. | Total toggle time includes a fixed test wait and cannot serve as frame cadence. |

The focused 125% DPR baseline on 2026-11-07 recorded native sizing p95 of
40.4/58.1 ms and sidebar painted-width p95 of 43.8/34.6 ms (day/night).
The combined tile-size and fade-invalidation candidate failed the exact
tile-size contract. The native invalidation candidate passed the focused
shadow checks but did not improve sizing consistently across both themes.
Both candidates were reverted. Performance acceptance remains open.

The tile attribution probe now records native resize in both details and tiles,
plus tile layout, viewport background, delegate artwork lookup/drawing, and
text separately. At 125% DPR the uncached tile resize spent about 7 ms total
in item layout, 22–24 ms on the viewport background, and 682–693 ms drawing
artwork. The candidate reuses the existing 512 KiB RasterIcons LRU, keyed by
artwork kind, theme, physical size and exact subpixel origin. Artwork drawing
fell to 72–81 ms and tile resize p95 fell from 60–71 ms to 54–58 ms.
Sidebar painted-width p95 moved from 35–46 ms to 34–39 ms. The isolated
file/folder/archive comparison passed at DPR 1/1.25/1.5/1.75/2, but the exact
preparedTileBackgroundMatchesPerCellErasure check failed on Windows and Linux.
The raster cache was restored for controlled revalidation. The exact
prepared-background probe now renders in both orders and reports the count,
bounds and sample colors of any changed pixels. Both Windows and Linux passed
the full field contract on that snapshot. The earlier mismatch was not
reproduced and remains preserved as red evidence.
Retain the exact prepared-background check alongside the field, tile, shadow
and measured memory contracts.
Reusing the shaping data of each stack-local QTextLayout through its immediate
draw reduced the tile resize text phase from 215–219 ms to 156–160 ms without
a persistent cache. The focused Windows exact prepared-background check passed.
Live sizing and sidebar cadence acceptance remain open.

The shared precise field raster intersects single-rectangle dirty clips
directly and uses a region intersection only for fragmented clips. The
Windows and Linux full field contracts passed. At 125% DPR two Windows
runs measured night tile-resize p95 of 44–48 ms and night sidebar p95
of 28–29 ms. Day sidebar p95 was 38–39 ms. Keep dirty-partition equality
and fractional corner checks as hard gates.

The final field blit submits initialized dirty bounds with the original
device-space mapping. Both platform field contracts passed with the redundant
destination clip removed. CRF_TRACE_STARFIELD now separates root/surface and
sampling/quantization/submission during the motion probe. Night native details
resize measured 690/159/68 ms across these three stages over 60 steps. The
candidate that skipped the full-row scratch clip regressed the measured motion
and was reverted despite passing pixel checks.

Select Source once per scratch tile and switch to SourceOver only for actual
alpha blending. Windows and Linux field contracts passed. The instrumented
Windows run measured night details sampling at 628 ms over 60 resize steps
and sidebar sampling at 219 ms. The prior runs measured 690 and 208 ms,
respectively. This establishes exact raster parity, with mixed timing results.

The user retired per-frame dithering. Both themes now use the existing direct
brush route. Night retains the authored multicolor source and neutral card
foundation. The runtime no longer allocates precise tiles or composite fields.
Keep the pixel partition, fractional border, decoration and memory checks.
Windows/Linux field, shadow and memory contracts passed. The measured Windows
night tile resize and sidebar p95 were 40 and 31 ms at 125% DPR. The old
precision and threshold requirements above describe the retired implementation.

The shadow slice culling and premultiplied-source candidates passed the
Windows/Linux shadow, field and popup contracts, but neither produced a
consistent whole-window timing gain. Both were reverted. A Windows native
trace across 236 submissions measured p95 of 6.49 ms raster, 4.86 ms upload
and 1.02 ms positioning. These stage quantiles are separate observations,
not an additive frame budget. The same run measured 38–42 ms p95 in
post-dispatch work, so the remaining stall is not explained by restacking.

CRF_TRACE_LAYERED_SUBMIT times the main layer before the shadow receipt
callback. Native details resize at 125% DPR recorded 182 successful submissions
over 60 steps (64 full, 118 partial). Submission p95 was 3.6–4.1 ms.
Skipping submissions from undersized backing stores eliminated 59 partial
calls but did not improve end-to-end timing consistently, so that behavioral
candidate was reverted. The projected-row invalidation candidate also left
submission counts unchanged and was reverted.

The same-binary fade relay ablation isolated the post-paint projection redraw.
FileViewportFade now invalidates projected rows from their input changes,
including model, selection, scroll, geometry, artwork and attention. The
Windows trace fell from 182 to 123–124 details submissions and 121–124 to 61
tile submissions per 60 resize steps. User disclosure/scroll intent invalidates
a queued structure anchor from the previous intent. Both platforms passed the
field, file synchronization, projected hit and memory contracts.
The tile footer also stops scanning once no earlier sample can win the bottom
row. Its mixed label/zoom/scroll equivalence and the tile contracts passed
on both platforms. Timing remains open: the latest Windows tile resize p95 was
49/42 ms and sidebar p95 28/36 ms (day/night).

## Pending Physical Acceptance

## Shared Regression Gate

| Failure class | Public owner | Mandatory regression |
| Form menus use caller-specific outer padding | AppMenu::contentLayout(Form) | Filter/history and generic catalogue form share four-unit inner padding with a six-unit shell; Rows content retains its existing policy. History empty-state/footer align across day/night and85..200%, no caller footer inset; private plain-widget root layouts fail ownership checks |
| Changing the night default overwrites saved themes | ThemeAppearance::defaultPrimary | nightDefaultColorLeavesDayAndSavedOverridesUnchanged: fresh night#378AB2, fresh day#106EBE, saved night override preserved; same default supplies initialization and object construction |
| Menu contents add a second larger outer inset | AppMenu | embeddedRowsUseTheOrdinaryMenuOuterInset and listMenuHighlightReachesTheOrdinaryMenuInset preserve native/list alignment; horizontal outer padding and contentInset share six design units without changing color roles |
| Catalogue hides menu presentation differences | ComponentLibraryPage / catalogue guard | catalogueMenuPresentationsUseTheirRealOwnersAndRelease opens ordinary/paired/check-list examples, toggles actual check state and releases the popup; omission of any registered base variant fails test_component_catalog |
| Activating an independent descendant also raises ancestors | WindowHierarchy | activatingANestedBranchDoesNotRaiseItsAncestors: depths 1/2/4, attached/detached, repeated native restore promotion with an unrelated intervening window; retain topmost-band, OLE reactivation, shadow and close/destruction contracts |
| Apps grid stays dark in night mode | IconAssets / RasterIcons | appsGridUsesBrightNightPngWithUnchangedDotGeometry: nine dot centers/gaps, matching day/night masks, original day color, bright night color, DPR 1/1.25/1.5/2 cache reuse and paired asset manifest |
| Scroll thumbs inherit extreme neutral text colors | Theme / ScrollStyle | scrollThumbsFollowThemeWithoutNeutralExtremes: both modes, 4 hues, brightness endpoints, both orientations and all 4 interaction levels; preserve sharedScrollStyleKeepsNativeInteractionAndLifetime |
| Parent activation changes pin state | WindowHierarchy | hierarchyPreservesExplicitTopmostBands: 8 parent/child pin and overlap combinations, repeated activation/restore routing, actual native flags and ordering, explicit unpin |
| Repeated shell restore rewrites the established taskbar identity | ApplicationIdentity | repeatedWindowIdentityDoesNotRewriteNativeIcons / repeatedShellRestoreKeepsIdentityStable: native resource 101 linked into the test, four ordinary/maximized SC_MINIMIZE/SC_RESTORE cycles, zero redundant WM_SETICON messages, repair missing small icon and cleared Shell properties; unchanged property values skip SetValue and Commit. The two process-lifetime HICON values are owned loads rather than LR_SHARED custom-resource lookups, with the packaged branding ICO as fallback; extracted-package entry requires both WM_GETICON values and matching pixels. Win/Linux affected identity, shell and shadow contracts passed at 087c2cd689dd704504570870b874208eb4c3f81b5a4e39f1a144f8ab0d4739bb. This is not a continuous Explorer/DWM no-flicker certificate. |
| Child caption shows unwanted leading controls | TitleBar / ChildWindowHost | independentSettingsReusePageAndReleaseOnClose: visible left title, hidden palette/status, visible theme/pin/window commands, no palette subtree |
| Caption separator diverges from table header | Theme / Separator | captionAndHeaderUseOneDividerColor: actual separator pixels, shared short height and vertical center in both modes at 85/100/150/200%, day window outline uses the card color at 50% opacity |
| Independent window rises without its shadow | FramelessWindow native committed Z-order | activationRestacksSuspendedWidgetShadowWithoutRasterChanges: parent/child, activating/nonactivating raise, visible shadow directly behind target, unchanged geometry/DIB capacity and suspended sizing policy; retain painted-size proposal test |
| --- | --- | --- |
| Thin line disappears at a widget clip | PixelPaint::separator | Horizontal and vertical one-DIP containers at DPR 1/1.25/1.5/1.75/2; transformed paint contract |
| Duplicate or interrupted table separators | Surface / FileHeader / FileDelegate | No fixed shell header line; header and unselected rows include the selection column |
| Partial transparency during native resizing | FramelessWindow / native raster presentation | OPEN: real Desktop Duplication captures still show missing background. Mandatory dark/light continuous-frame gate; any bad or dropped frames reject acceptance. Low-frequency screenshots are supporting evidence only. |
| Native size and Qt content disagree | FramelessWindow state owner | Button, title double-click, actual system menu; native minimize/restore; fullscreen; caption drag restore; close/restart normal and maximized; Qt/native state and original placement |
| Native maximized resize handles crop content | FramelessWindow / native raster geometry | Whole-HWND alpha bitmap; visible body uses work-area insets; preserve native maximized placement for caption drag |
| Auto-hide taskbar breaks maximized alpha geometry | QWindowKit non-client owner | Visible/four auto-hide edges; slot/button/system/double-click; native client equals whole HWND; Qt size agreement; minimize/restore; fullscreen and opaque taskbar-policy preservation; importer drift gate |
| Hidden startup loses saved normal dimensions | FramelessWindow state owner | Commit hidden normal geometry through QWindow before native maximize; persisted state matrix checks dimensions after restart |
| Saved maximized startup has a taskbar entry but no QWidget content | FramelessWindow::applyWindowState | savedMaximizedStartupShowsWidgetAndPaintsContent fails before repair at QWidget visibility despite native exposure; complete QWidget visibility after native/Qt maximized geometry, preserve normal placement; repeated restart, real child paint and native state matrix |
| Fresh window is excessively wide or resets a saved width | FramelessWindow.setInitialSize / setStateKey | Fresh width <= min(960 logical px, 70% available), subject to minimum; height policy unchanged; saved 1000px geometry restored exactly; Windows/Linux native host and package entry |
| Header resize boundary is undiscoverable | FileHeader / Theme / PixelPaint | Short grip at interactive section boundaries, five zooms; native width resizing unchanged |
| Icon-only buttons or hit areas disagree | ActionButton / Icons / FileDelegate | Square controls at all supported zooms; normalized icon canvas; inline paint and input use the same rectangle |
| Popup closes and immediately reopens | AppMenu / ActionButton | No mouse replay on the trigger; three actual native open/close cycles; normal action/keyboard/submenu behavior |
| Selection tick becomes filled or changes shape | Icons | Original-image comparison and no-filled-path regression |
| Compact content becomes unreachable | WrapLayout | Toolbar and heading reflow; minimum-size host has no page-level horizontal overflow |
| Hidden popup retains native shadow | AppMenu / WindowServices | Native shadow input transparency and destruction on hide |
| Fast caption clicks lose their pressed state | QWindowKit native message adapter | Preserve down/up semantics for left/right/middle/X buttons; actual caption button and system menu tests |
| Minimized coordinates collapse maximized layout | FramelessWindow | Exclude iconic/minimized placement from visible work-area insets; native and application restore matrices |
| Native pixel resize misses a logical QWidget resize | FramelessWindow frame invalidation | Native pixel size checked before UpdateRequest; full invalidation only when size changes; regression suppresses logical notification and requests a partial repaint |
| Table shell disagrees with toolbar width or touches bottom | Theme / FilesPage | Shared page gutter, bounded selection width, equal outer edges and bottom gap at four zooms; Windows and Linux style minimums explicit |
| Removed header icon leaves a vacant slot | FileHeader | Compact label inset compared with font-rendered reference; no decorative file icon |
| Repeated header clicks do not alternate sorting | QTableView / QHeaderView | Qt owns sorting; four consecutive clicks alternate order while preserving selected source identities; restored sort enters sortByColumn |
| Row action release is mistaken for selection dragging | FileTable / ActionButton | One reusable pair of compact real buttons, not per-row widgets or release-only hit testing; click, slight movement, hover and selection identity regression |
| Toolbar content is low inside its painted outline | Surface / WrapLayout | Layout reserves the same shadow inset as the painter; equal top and bottom interior gaps |
| Windows launch leaves a console window | Application CMake target | Main PE subsystem must be Windows GUI; developer tests/tools retain console output; Linux build unaffected |

Native maximized HWNDs retain Windows' invisible resize-frame overhang. For
translucent raster widgets the alpha buffer covers the complete HWND; the body
is inset to the monitor work area. The gate checks visible body bounds and
whole-HWND buffer agreement, not an incorrect assumption that GetWindowRect
contains only visible content. Standard showMaximized/showNormal slots, caption
buttons and native system commands all enter the shared state owner.

`python dev/tools/validate_frame.py --suite full --linux` is the explicit broad acceptance entry.
It records a source fingerprint and scoped build/contract results and
rejects source changes while the gate runs. A failed phase stops acceptance;
old successful reports do not certify new inputs. The interaction verifier
accepts only SendInput mouse-down/move/release for resize acceptance; its old
system-sizing-command branch has been removed. Initial placement and final
restoration do not count as resize evidence. Rounded corners use opaque edge
locations; clicking through transparent corners cannot count as a resize.
Physical mixed-monitor and Linux compositor acceptance remain separate.
No production timer, idle polling,
working-set trimming or retained full-window screenshot is used by these fixes.

## Physical Acceptance Limits

Live-resize completion remains unproven. Before native-pixel invalidation, the recorder captured
the table viewport while the rest of the host is transparent. Alpha probes during
both final-edge painting and post-update backing-store inspection stayed opaque
at the sampled background points; that does not certify every pixel or isolate
the native fault. After invalidation, one recorded shrink run had 105 frames and
no bad background samples; remaining grow-edge flags and dropped compositor
frames prevent a complete no-flicker certification. Synchronous repaint and an additional full flush did not remove
the presented failures and were reverted. No visual workaround is accepted.

Source references for the ongoing presentation audit:
- https://github.com/qt/qtbase/blob/v6.11.1/src/plugins/platforms/windows/qwindowsbackingstore.cpp
- https://github.com/qt/qtbase/blob/v6.11.1/src/widgets/kernel/qwidgetrepaintmanager.cpp
- https://github.com/qt/qtbase/blob/v6.11.1/src/gui/painting/qbackingstore.cpp

The recorder reads narrow GPU probe regions, retaining full desktop snapshots
only for initial context and the first four failures. It rejects missing mouse
resize gestures and dropped compositor frames instead of certifying unobserved
intervals. These checks run in a separate developer helper, not the application.

`python dev/tools/build_linux.py --test --desktop` runs the offline SDK build,
offscreen regressions, then Widgets and shell contracts on the available Linux
display with custom chrome. It rejects missing desktop displays rather than
silently substituting offscreen rendering. WSLg/X11 acceptance is distinct from
physical Linux desktops and their compositors. GUI-driven Windows and Linux
checks must run sequentially so they cannot steal each other's pointer/focus.

Physical mixed-DPI monitors, taskbar variants, arbitrary-depth independent
windows, complete close/show animation parity, and real Linux X11/Wayland
compositor behavior remain pending. Do not describe source import or offscreen
success as complete platform parity.

Control spacing is owned by Theme: adjacent header and heading controls use
controlSpacing; ActionButton owns iconTextSpacing and buttonPadding. Verify
actual sibling bounds at 85/100/125/150 percent, not independent spacer values.
Toolbar commands use zero design minimums: ActionButton derives width from the
current label, glyph and shared padding, never a per-command width table.
toolbarCommandsUseContentWidthAtEveryScale locks actual toolbar button widths
at all four zooms; title-bar and primary-command minimums remain unchanged.
Navigation width is owned by QSplitter with non-collapsible children. The
collapsed rail remains fixed; expanded width is bounded and remembered in
design units across collapse/expand and scale changes. Regression coverage:
sharedSpacingMatchesAtEveryScale and navigationSplitterRemembersExpandedWidth.
These contracts do not replace native pointer and compositor acceptance.
The inline-action hover contract dispatches Qt QWindow test events explicitly;
it does not certify compositor pointer injection. A WSLg native-input probe
reported cursor (0,0) while the target button was at (716,293), with no hit
widget; the attempted XTest motion was not evidence of an actual pointer move.
Linux displayed contracts now pass (36 passed, one platform skip; shell eight
passed, eight platform skips). Real Linux pointer/compositor parity is pending.
The frozen-source acceptance runner aggregates independent failures instead of
aborting at the first capture gap, includes navigation drag and Linux displayed
contracts, and still returns failure for any failed check. Build failure prevents
Windows checks from using an obsolete binary. test_acceptance_runner.py guards
capture-failure aggregation; missing capture frames are never accepted as proof
of absence of flashes.
Recorded desktop evidence: verify_widgets.py --navigation-width --dark uses
SendInput and image marker displacement (193 -> 268 -> 268 physical pixels
for expand, drag and re-expand). Luminance matching tolerates fractional-DPI
ClearType coverage, not arbitrary marker mismatch. Windows six CTest suites
pass; Linux offscreen suites and X11 spacing/navigation contracts pass.
The light-start settings desktop workflow passes with 23.78 MiB stable private
memory and 24.96 MiB after repeated page switches; this is a scoped observation,
not full cross-platform lifecycle or compositor certification.

Caption release acceptance now defaults to 40 mixed short/natural cycles.
The natural profile moves the released pointer three times, observes through
2.5 seconds, and changes among five caption grab positions. It records native
bounds, cursor coordinates, left-button state, DPI and title-pixel stability.
Run isolated natural input with verify_widgets.py --drag-caption --caption-only
--drag-profile natural --drag-cycles 40 --caption-start-y 120. Initial placement
is setup only; every drag uses SendInput. Do not interpret a short settled run
as coverage of ordinary pointer movement and pauses.

One custom-chrome top-edge run captured top -3 changing to 0 after release;
the same Qt application with system chrome reproduced that correction. This
does not yet attribute it to the OS rather than the Qt platform layer. The
plain Win32 reference rejects missing drags and contains no Qt callback.
Screen-interior and screen-edge results must remain separate; do not discard
edge changes as expected until the native reference supplies evidence.
Natural-profile interior run: 40 cycles, five grab locations, three released
pointer moves per cycle and 2.5-second observation, with no native-bound or title
pixel mismatch. Artifact: caption-custom-natural40.jsonl. This does not close
the screen-edge correction or certify absence of transient unsampled frames.
The initial standalone native reference failed to gain foreground and execute a drag
(caption hit=2 but foreground != target). Its result is invalid for attributing
the correction to Windows. Missing real input is a failed check, not a pass.
After explicitly raising the owned reference HWND, all eight plain Win32 drags
executed. Cycle three reproduced top -3 -> 0 exactly, without Qt or template
callbacks (caption-plain-win32.json). This establishes a native Windows
top-boundary correction for that recorded case, not an interior-movement bug.
The acceptance runner includes this independent reference. Do not cancel the
system correction by restoring a saved position after release, or introduce
work-area clamping that would alter cross-monitor dragging without approval.

Presented-frame diagnostic now logs left/right mismatches separately, native
bounds before/after readback and acquisition/presentation timestamps. One run
had 24 right-only mismatches and no left/panel mismatches; saved frames showed
the eight-pixel right probe hitting the table border/fill. It now probes three
physical pixels inside the outer frame. Thresholds are unchanged and geometry
races/dropped frames still fail; this is a measurement repair, not a widget fix.

## Fractional-DPI Position And Header/Scroll Contracts

The screen-interior issue was reproduced independently from top-boundary
correction. Qt 6.11.1 converts integer logical frame coordinates back to native
coordinates during alpha flush. On the original plugin, x=302 becomes 303 after
repaint; large drags to (82,352) followed by button hover become (83,353).
The project-only Windows platform plugin preserves the native position during
content submission. See dev/tools/qt_windows_backend/README.md for the pinned
source, single-file patch, build provenance and upgrade procedure. This is not
a Win10-only claim: the same inspected backend path is not OS-version-gated,
but Win11 and physical mixed-monitor acceptance remain unverified.
The repaired plugin passed 40 real large-drag cycles between interior positions
(82,352), (752,82), (152,422) and (652,172), with button-hover repaints,
released-pointer motion and 2.5-second observation. All 40 retained exact native
positions and title pixels (caption-large-after-fix.jsonl). Pre-fix evidence is
caption-large-before-fix.jsonl. This closes the reproduced repaint-induced
position shift, not every possible mixed-monitor/native compositor issue.

FilesPage has one responsive header: brand, folder/sharing controls, creation
command, divider and account utilities. Components is removed; narrow layouts
wrap command groups through the shared WrapLayout rather than overlap controls.
headerCommandsShareOneResponsiveRow and the scale-spacing matrix cover it.

ScrollStyle installs one SmoothScroll owner per scroll area. Discrete wheel
input accumulates a bounded destination and animates the native scrollbar over
70 ms using OutCubic; it never assigns a page Y coordinate. Touchpad pixel
momentum, Ctrl-wheel zoom, scrollbar drag and keyboard input retain native
routing. Hide/destruction, range changes and external position changes stop
pending motion. The continuous/accumulation/cancellation regression failed
before implementation and passes after it. Shared memory/lifetime rules apply.

## Nonintrusive Acceptance Gate

Interactive desktop drivers are disabled by default through desktop_input_policy.
The aggregate runner's all scope refuses before launching any process; direct widget,
capture and native-caption entry points use the same policy. Explicit operator
authorization is required before enabling CROUNDEDFRAME_ALLOW_INTERACTIVE_INPUT.
Never enable this variable automatically or treat cursor save/restore as isolation.
The default-block regression verifies that no subprocess is launched.

Linux desktop tests now always enter isolated_linux_desktop.py. The helper
extracts the previously verified Xephyr input-device isolation and process-group
cleanup functions at development time; no other application is imported at runtime.
import_desktop_reference.py records the reference digest and supports --check.
The owned server publishes its display through a pipe. Only its two host-input
devices are disabled; XTest remains enabled. The parent display, foreign input
inventories and dead/foreign server owners are rejected before native changes.
An isolated mount namespace handles WSLg socket permissions without changing the
host mount. Tests receive disposable HOME/config/cache/runtime directories.
Timeouts terminate owned process groups; no process-name termination is used.

Historical broad route: validate_frame.py uses phase safe with --suite full: Windows builds and all existing
contracts on an owned non-input desktop. --linux additionally runs Linux
offscreen and isolated Xephyr contracts; --phase linux runs only that Linux route.
Scope all still requires explicit authorization and includes native Windows input.
Reports record scope and missing native coverage. Passing safe is not a native
dragging or desktop-presentation certificate. No SetWindowPos surrogate was added.

isolated_windows_desktop.py creates a uniquely named Windows desktop without
requesting switch-desktop access. It launches its attesting child with lpDesktop,
then runs the existing contracts there. The child must verify its current desktop
name and its difference from the input desktop before starting the tests.
The process starts suspended, joins a kill-on-close Job Object, and only then
resumes. Timeout/error/success all release the owned process tree and handles.
The input desktop name is checked before and after the run. There is no global
mouse injection or cursor restoration in this driver. Four real API regressions
cover desktop attestation, failure propagation, five repeated runs with no native
handle growth, and descendant cleanup on timeout. A source guard rejects global
input injection and desktop-switching APIs in the native contract sources.

The original nine CTest groups pass on this owned Windows desktop. These are native-window
contracts, including state/position/shadow checks, not physical-input evidence.
The independent interactive-session route remains pending for SendInput/DXGI.
Do not switch the user's desktop or enable global input automatically.

## Real Host Mouse-Free QPA Input

The ordinary application acceptance route reuses the audited RuntimeSmokeInput
QPA owner. import_smoke_input.py records its source digest, checks exact wheel
modifier adaptations, and supports --check; runtime never imports another app.
HostAcceptance constructs that owner with native=false. Click, hover, splitter
gestures and wheel events enter Qt's window-system delivery rather than assigning
button/selection/page state or changing the OS cursor. Wheel modifiers are passed
through the same owner; a failing Ctrl-wheel case characterized the missing
modifier in the reference helper before the explicit adaptation.

BUILD_TESTING enables --acceptance in the real CRoundedFrame executable, using
its existing main, style, TemplateWindow and production model/view owners. It
exercises repeated navigation/page destruction, slider/reset, alternating header
sorts, hover, splitter width persistence, Ctrl-wheel zoom and continuous wheel
scrolling with bounded model fixtures. Fixtures exist only in the acceptance
process and are removed through model notifications; no page Y is assigned.
The real_host_qpa CTest joins the existing tests on Windows. Linux invokes that
same executable inside the existing isolated Xephyr owner. Formal builds with
BUILD_TESTING=OFF do not compile the acceptance branch or link QtTest/its helper.

This is Qt input/real-host evidence, not operating-system caption dragging or
DXGI presented-frame evidence. Those old global-input helpers remain disabled
by default. Do not require another OS for ordinary application acceptance and
do not relabel QPA gestures as physical mouse input.

## About, Page Layout And Source Ownership

Navigation visual order is Files / About / Settings; stable page IDs remain
0 / 2 / 1. There is no expand button. The shared NavigationSplitter handle is
available even at compact width; it temporarily unlocks width constraints for
the gesture, switches compact/expanded labels at the shared threshold, and
commits width through SideNavigation on release. Existing state restoration
does not run in the middle of a drag. Both QPA and widget regressions cover
opening, resizing, compacting and reopening the sidebar without cursor warps.

Theme page insets and PageTitle are shared by all three pages. Settings puts
label, percentage and reset in one row above the slider. MarkdownView owns the
rounded PixelPaint surface, selectable native document and ephemeral AppMenu
context menu (text-only Copy/Select All and an applicable HTTP(S) Copy Link,
public menu visuals/shadow/cleanup; no encryption commands or decorative icons).

AboutPage locates UTF-8 ui_runtime/config/ChangeLog.md through RuntimePaths,
not the shell working directory. Packaged colocated files precede source-tree
fallbacks. No release notes are generated or rewritten. Missing files have an
empty state. Re-entering re-reads the file. ReleaseNotesView follows ## version
boundaries, starts sections collapsed, separates date typography, and builds
only expanded Markdown bodies into a single document; ordinary Markdown without
version sections remains supported. ChangelogFormatter ports the reference
release-note formatting rules into native C++; Qt renders the resulting HTML.
The original JavaScript is a development-only golden oracle, never a runtime
resource or dependency. Thirty-two fixture/scale combinations lock output parity.
The view's release-note layout aligns ordinary paragraphs, headings, code and
tables with first-level list text (28 logical units); the reference profile
remains available for the golden oracle. Table widths account for this inset
on resize. Version labels use 22 design pixels, dates 15 and Brand PageTitle 26.
Disclosure/date alignment uses fixed numeric/capital font metrics on the
viewport, not per-string glyph bounds, selection rectangles or paragraph tops.
About's fit-mode minimumSizeHint is capped by natural content sizeHint, removing
the inherited QTextBrowser height floor for short collapsed documents without
fixed heights. Non-fit Markdown keeps its native minimum. ReleaseNotesView
balances outer header envelopes with the same font metrics and disclosure
rectangles; it uses actual document flow end for the bottom, because Windows Qt
can exclude fixed-line-height leading from blockBoundingRect. Header inter-row
flow spacing and date baseline offsets are preserved. Wrapped trailing headings
use the final text line; expanded trailing bodies retain normal document padding.
Inset changes resolve layout before the existing viewport-button synchronization,
even if total height is unchanged; no timer, event pump or synthetic resize.

ReleaseSpacingTests covers 1/2/3 collapsed versions, expanded tail and recollapse,
forced narrow wrapping, selection, natural minimum sizing and virtualized button
destruction while scrolling, at 85/100/150/200. The first Linux-only result did
not establish Windows parity: the native Windows baseline failed 20 cases due
to the incorrect block-end assumption and its matching test assumption. Both
now measure flow geometry without relaxing the exact outer-envelope assertions.
Focused post-fix results are 23 passed, 0 failed/skipped on Windows Qt 6.11.1
using an owned native non-input desktop, and on Linux Qt 6.8.2 offscreen.
Local evidence: build/diagnostics/release-spacing-windows-native.txt and
build/diagnostics/release-spacing-tests.txt. These do not certify presented frames,
physical input, the latest developer row/shadow changes or a new native Linux full
gate. The earlier historical gate cannot stand in for that final frozen run.

Rendered glyph checks cover both directions at
85/100/125/150 percent. Daytime restores the original semantic color hierarchy
with RGB channels halved (rounded): text #302f2e, strong #090909, brand #191918,
other headings #121212, disabled #51504f and links #08375f. Text remains opaque;
night colors and the accent/background colors are unchanged. UiText owns Chinese command/model
labels; the QtBase Chinese catalog is embedded, without new runtime modules.
External images/raw HTML are disabled. Explicit HTTP(S) link clicks alone may
open a browser. No web engine, QML runtime or resident document cache is added.

Tests cover UTF-8/BOM/invalid input, path precedence, nested lists/tables/code,
section toggling, menu ownership, theme/zoom, navigation order and full document
destruction. Real-host acceptance records five entry/exit cycles, QObject counts,
Private/WS-P on Windows, USS on Linux, and input-plus-paint timings (not presented
frame times). Fixture screenshots never require editing an actual ChangeLog.

The 1500-line responsibility-audit and 2000-line handwritten hard limits run
before both platform builds and in CTest. Four gate regressions cover thresholds,
incomplete audits, hard-cap rejection and pinned import drift. The existing
1647-line imported shadow backend has a frozen cap and manifest hash; business
files cannot reuse that exemption. The source audit enforces objective budgets,
not semantic correctness: responsibility changes still require code review.
# Title Commands And Export Parity

- Title command hit regions use the full title-bar height; the shared TitleBar
  button density centers its independently scaled visual background at 85, 100,
  125, 150 and 200 percent. Day command/navigation interaction colors derive
  from the accent role; night roles and table/text selection remain unchanged.
- Automatic archives use CRoundedFrame-logs-yyyyMMdd.zip, then -2, -3, and so on.
  Publication never replaces an existing archive; explicit destinations still
  reject collisions. Streaming compression and cancellation cleanup remain owned
  by LogExport.
- FileReveal owns native selection: existing Explorer view, shell selection,
  Explorer fallback on Windows; FileManager1.ShowItems on Linux. Unsupported
  selection falls back to the containing directory, never opens the archive.
  Host tests inject the selection operation to avoid changing the user's desktop.
  Publication uses native no-replace operations (MoveFileEx without replacement,
  Linux renameat2 NOREPLACE with a hard-link fallback), after releasing the
  temporary file engine. Concurrent exporter tests verify distinct outputs.
- Menus disable Qt menu fade and roll effects through AppMenu. Their native
  windows opt out of the imported Windows shadow opening fade; normal-window
  shadow behavior is unchanged. No opacity ramp or delayed geometry timer is used.
- TitleMenuBar passes the original global press point to the native handoff.
  Windows normal windows account for pending cursor displacement before entering
  system movement; maximized/fullscreen restore is left to the native backend.
  Linux retains its existing CSD/EWMH owner. The title caption and title-menu
  button text use the shared darker caption text role in day mode.
- Drag intent is strictly greater than five unscaled logical pixels, using
  Euclidean distance. Boundary tests cover (3,4) and (4,4) at multiple UI scales.
  Enabled menu text uses the opaque day menu text role; disabled text is unchanged.
  Outside presses, deactivation and Escape retire the native shadow before the
  menu handler; aboutToHide also retires it before observers are notified.
  Fractional event coordinates remain fractional through threshold evaluation;
  snapped Windows windows retain native restore handling without prepositioning.
  The isolated Linux native replay samples twenty popup open/close cycles and
  rejects sampled frames containing shadow without their menu content.

## Impact-Selected Validation

The former final noise-overlay pass remains removed. Theme.paintField is the
single end-to-end night RGBA64 interpolation/composition/final quantization owner
for root windows, cards/toolbars, navigation, table headers/cells and Markdown.
Day stays on the prior exact path. FieldRasterTests compares actual final RGB32
readback with a full-frame RGBA64 reference at three brightness levels and DPR
1/1.5/2; dirty-partition tests also cover 1.25, rounded corners and all three
directional regimes. Flat-field and memory tests reject speckles and unbounded
buffers. surfacesKeepDayExactAndNightWithinQuantizationTolerance retains day
equality and night palette tolerance. Shared sources/work/composites/table add at
most 332160 bytes, independent of window size/card count; no full-resolution cache.
The paired paint benchmark reports the extra CPU cost, not presentation latency.
This is an 8-bit output improvement, not a universal band-free display guarantee.
sourceDepthAblationKeepsCompositionIdentical also holds sampling/composition/final
quantization fixed and swaps only 8-bit-rounded versus retained 16-bit sources.
At default night brightness, 1750x360 DPR1 Windows block-mean card error is
0.227476 versus 0.0220646 output levels (root: 0.216209 versus 0.0232589).
Thus source rounding contributes independently of the previously premature
destination conversion. This test is not a runtime latency measurement.
Gradient endpoints/curves, root alignment and shadows are retained.
The CPU repair keeps native Qt sampling, replaces 512x16 work with 128x16 tiles,
uses bounded two-entry 128x128 high-precision composite fields, batches final
quantization on SSE2, and respects the painter system clip. Sampler scanlines
retain fixed X origins to preserve exact dirty-partition equality. Source fields,
alpha curves, final threshold rules and output DPI are unchanged. Oversized-field
tests compare visible pixels with independent high-precision composition.
FileTable's opaque viewport covers cells through the existing delegate and empty
areas through Surface.paintBackground, avoiding repeated parent/card underlays.
Unknown/transparent delegates retain complete background coverage instead of
assuming every delegate paints an opaque cell. A transparent-delegate regression
locks the fallback; the default delegate retains the optimized path.
Hover requests only old/new row regions; selection no longer requests a redundant
full viewport repaint. Empty models and scroll positions have root-field checks.
interactiveHostCost uses real TemplateWindow/FileTable/ColorWheel gestures, checks
preview delivery, and reports stage time, process CPU and private/private-resident
memory. Test-only input budgets are optional; production has no new frame limiter.
The subsequent e17cf01 backup comparison keeps those buffer sizes and adds opaque
header coverage plus scanline-level threshold preparation/SSE2 channel shuffling.
headerErasesUnusedSectionsAndTracksRootField covers hidden sections, the empty
tail, hue preview and horizontal scroll. Day clipped native sampling allows one
output level; night dirty partitions remain exact. The bottom outline regression
remains mandatory when changing opaque child coverage. Five alternating Windows
non-input desktop runs (wheel-ab-baseline/optimized-1..5.txt) measured median
wheel update/paint work of 34.738 ms versus 32.281 ms, not presented frame latency.
Private-resident medians were 25.043 versus 24.820 MB; no new cache was added.
Baseline/optimized default-night root/card PNG hashes match exactly. Larger tiles
and a long-lived work painter did not give stable gains and were discarded.
Windows baseline in field-cpu-before.txt is approximately 38.2 ms/band update and
60.9 ms/wheel update; the profiled repair is approximately 9.0 and 28.7 ms. These
are input/update/paint work, not physical presentation latency or universal CPU
budgets. The 33ms input-budget reports field-paced-before/after show band CPU
21.7% -> 5.0%, wheel 22.8% -> 16.6% on this host. Actual cadence differs when the
old renderer cannot meet the input budget; unlimited throughput can still fill
one core. Memory is bounded rather than exchanged for whole-window images.
Night field endpoint update: all brightness settings use one full-range smoothstep
curve, without head/middle/tail cutoffs. The extra neutral head has been removed;
its first pixel equals Theme::surface. Background inheritance follows smoothstep
to 32%, retaining 68% card color at the endpoint. Color mixing stops at 55% of
the prior progression, extending the middle tone into the far end. The midpoint
opacity is locked above 230/255; no extra segment, texture or blur is introduced.
The root background is sampled at the card's actual position.
The prior card-normalized bottom-right sampling is superseded: it cannot match
the root behind a card near the top of the window. Surface::paintBackground owns
root-aligned opaque erasure plus local field composition for table cells/headers;
Surface::paintBody supplies the same underlay for cards and Markdown. Only background tint
strength below -65% ramps upward to preserve dark-end RGB color differences.
Day field output, outlines and aspect-direction interpolation are unchanged.
Night cards now reuse the same 0.10-opacity, 15-DIP SurfaceElevation as day cards;
theme switches retain the same non-native sibling, while hide/reparent/destruction
still release it. No per-card texture or new bitmap cache is introduced.
Regression selection: nightEndpointsStayColoredNeutralAtHeadAndCloseAtTail,
nightSurfaceTailUsesItsActualRootPosition (moved/resized cards, four brightnesses),
nightSurfaceBalanceUsesOneContinuousCurve (premultiplied neighbor bounds and
1750px rendered seam scans), the existing four-byte field-budget,
direction-continuity and surface endpoint tests, and
surfaceElevationIsSharedAcrossModesNonNativeAndReleased. Real-host page-cycle
expectations now require equal day/night shadow counts, not hidden night shadows.

Night body text uses the shared Theme::text role #e8e8e8 (previously #dedede).
Day body text, strong text, disabled-text tokens and source PNG colors retain
their existing values. bodyTextUsesModeSpecificBrightnessWithoutChangingOtherRoles
covers mode isolation, caption/body palette roles and unchanged semantic colors;
appsGridUsesBrightNightPngWithUnchangedDotGeometry keeps the authored icon color
independent of the body token. Fresh night brightness is -30 percent; saved
values and day -75 percent remain covered by the explicit-preference tests.

The current entry requires explicit selectors or an explicit full suite. This
supersedes historical commands above that omit --suite. Test selection applies
to every change, not just icons or a hardcoded category of controls. Public-owner
impact audit determines the callers, branches and regression rows to include.
Repeat --ctest, --qt, --check and --python-test for arbitrary affected contracts;
--suite presets are shortcuts only. --plan is side-effect free. No automatic Git
filename heuristic or acceptance-cache claim is made.

| Constraint | Regression evidence |
| --- | --- |
| Missing scope never starts full regression | test_no_selection_cannot_start_full_regression |
| Plan does not build, launch or hash inputs | test_plan_has_no_build_or_report_side_effects |
| Python-only work never builds or opens desktops | test_generic_python_scope_never_builds_or_launches_linux |
| Arbitrary Qt functions cross the platform boundary unchanged | test_generic_qt_scope_is_forwarded_to_linux_without_native_gestures |
| Linux selected route never falls through to native gestures | test_linux_generic_scope_does_not_enter_full_desktop_pipeline |
| Every selected CTest rejects an empty match | test_each_ctest_name_is_checked_independently |
| Selection cannot mutate presets or introduce path traversal | test_selection_is_repeatable_and_rejects_unsafe_or_ambiguous_inputs |
| Selected success cannot certify changed inputs | test_source_drift_rejects_selected_success |
| Packaging does not trigger full UI regression | ReleaseLayoutTests.test_release_outputs_and_successful_staging_cleanup |

For release, reuse unchanged-input behavior evidence only after comparing scope,
inputs and platform/toolchain. Always validate the new artifact's runtime-only
layout, dependencies, size and extracted launcher on shipped platforms. Packaging
does not automatically require full regression. Broad or unknown impact still
requires an explicitly selected integration audit; narrow scope is not permission
to omit affected shared callers or historical regressions.

## Application Update Migration

Canonical ChangeLog release admission (0.22): release_notes.py owns first-section
parsing, formal-version display aliases, 64 KiB body admission, Asia/Shanghai date
preparation, atomic compare-before-replace and exact bundled-document matching.
package_release and publish_update share it. Independent notes cannot bypass an
absent/mismatched authored release. publish_update --build composes the existing
package and extracted-entry owners before upload; source changes abort the job.
Normal launch/package, promotion, supplement and cleanup do not rewrite dates.
test_release_notes.py covers no-version/no-body/size/alias/fenced examples,
BOM/CRLF/idempotency, author-edit conflicts, notes override, package mismatch,
pre-network/pre-credential refusal, build ordering and non-mutating dry runs.
UpdateUiTests::bundledHistoryContainsConfiguredVersionAndAuthoredHistory
checks the normal About renderer against the configured version and every authored
history section, including explicitly reset release baselines.
Native build trees receive the canonical ChangeLog through configure_file, including
out-of-tree Linux caches; source changes retrigger configure instead of relying on
an installed app finding the developer checkout. Packaged logs remain signature-bound.

Current-route retry and release presentation audit (0.21):
- Artifact transport errors after accepted 200/206 headers remain transport
  failures, not signature failures. Up to ten retries recreate a bounded session,
  reread the configured route and resume the identity-bound partial. The artifact
  inactivity timeout is four seconds. A timeout ends only that attempt: bounded
  retries retain the verified partial and use the current configured route. No
  alternate port or direct route is added.
- A normal public artifact GET/Range performs one R2 get operation. R2 returns
  object metadata with the body, so a serial head-before-get is forbidden on the
  updater hot path. HEAD and conditional requests retain their metadata and ETag
  gates. Worker tests lock the one-read path; installed-cache acceptance locks
  four-second retry and resume through the configured proxy.
- Cancellation, TLS/authentication, invalid Range/encoding and signed hash failures
  remain terminal. Manager/reply destruction is asserted on every retry branch.
- UpdateClientTests locks timeout/resume, bounded exhaustion, route reread and
  TLS rejection. installedPartialResumesThroughConfiguredProxy is explicitly gated,
  copies the installation cache, checks hashes before/after and never applies.
- LatestVersion ReleaseNotesView is shared by the preview; About retains all
  history. Preview refreshes only when note text changes, not on each progress tick.
- New external/inner/root archive names preserve product case; exact legacy
  lowercase names remain readable with identical signature/path constraints.
- Generic offline cleanup has one exclusion owner for Windows and native Linux
  caches; fixture tests cover UI-cache retention, changed/occupied candidates,
  recycle/permanent routes, links, WSL delegation and source-export retention.
  The real workspace is previewed only; no user cleanup is part of acceptance.

Acceptance evidence for this batch: affected Windows/Linux contracts passed at
source 2365b6af9bc98f9586da8f74c4100ea73911eaa4c5e0dc6f580316d080868633
(dev/artifacts/acceptance/result.json). The installed-cache copy actually resumed
from 13241976 bytes, retried twice at 14983168 and 15663104, and verified all
15841694 bytes through the configured SOCKS5 port 1080; original cache hashes
were unchanged (build/installed-partial-resume.txt). This downloaded/verified only,
never installed or published. The 0.21 retail archive passed signed inventory,
double-layer extraction and native entry/exit checks in
build/release/reports/local-0.21-entry/entry.json. Explorer presentation is separate.
Cleanup: Windows 71 passed/2 skipped, Linux 65 passed/8 skipped; Windows owned
Tk GUI passed. Follow-up: Debian 12 python3-tk and its five dependencies were
downloaded through the existing Windows HTTP 1081 proxy, checked against APT
index SHA-256/size and installed offline in WSL (no direct network fallback).
Linux input-isolated native Tk GUI now passes both recycle/permanent selection
paths with the exact scanned receipt, scan-to-clean enablement and window sizing.
The complete cleanup run reports 67 passed/7 Windows-only skipped, with both GUI
cases explicitly executed: build/verification/cleanup-linux-gui.xml.
Windows was rerun with the same two GUI modes: 73 passed/1 platform-only skipped
(build/verification/cleanup-windows-gui.xml), without switching the input desktop.
Missing tkinter now fails an explicitly enabled GUI stage instead of skipping it.
The read-only workspace preview identified approximately 2.9 GiB, with protected
UI cache roots absent from candidates. No real cleanup was executed.

ProxySettings emits a route-change event only after a real successful save.
UpdateController forwards it to its active transfer; unchanged routes and finished
replies are not restarted. ArtifactDownload.resumeResponse retains the same file
and lock, flushes accepted bytes, and resets only the response state. Subsequent
requests resume with Range; complete bodies proceed directly to signed hashing.
Cancellation wins over route changes, invalid/direct routes fail closed, and ten
route restarts are the bounded upstream policy. Selected route, download and existing
client/download/UI contracts passed together on Windows/Linux at
91aca836ed6580b9974b4b02c3e984cd1090c11a285f7f4243ece9c81c5f7675,
retained in build/update-route-publication-acceptance.json. Subsequent publisher
proof changes do not modify these native owners.

See [update_pipeline.md](update_pipeline.md) for the complete staged ownership and
failure matrix. The application now uses the shared controller and update card;
production discovery uses the configured product URL and public key. The native
launcher and independent product publisher are wired, but the complete migration
ledger still contains pending behaviors. Do not infer end-to-end
acceptance from protocol tests. upstream reference file hashes, including dirty source inputs, are
pinned by update_import.json; no upstream credentials are copied.

| Public owner | Selected regression |
| --- | --- |
| UpdateVersions and signed manifest/asset selection | update_protocol_contract |
| Native RSA/SHA256 provenance | update_protocol_contract, update_import_contract |
| ArtifactDownload identity-bound partial/cache and lock lifetime | update_download_contract |
| Proxy-only transport and disposable client sessions | update_client_contract |
| Single state action, inline status and conditional right preview | update_presentation_contract, update_ui_contract |
| Signed native file/package contract | update_package_contract; native Win/Linux extraction and malformed/path/flag contracts |
| Native extraction, transaction and process handoff | update_package_contract, update_transaction_contract, update_handoff_contract; actual Linux cumulative/direct/full online replacement and rollback round trip passed; Windows physical-input path remains unverified |
| Retail 7z, private stdin password and standard one-level wrapper | retail_archive_contract; real Windows/Linux fixture extraction, wrong-password/retry/cancel/tool-integrity and signed native target checks; actual Linux encrypted major update, changed password, wrong/cancel/correct retry passed |
| Shared password dialog preserves raw spaces and asynchronous retries | update_ui_contract::passwordDialogPreservesSpacesAndRetriesWithoutClosing; final paired Windows/Linux UI scope reports current resource-state results; actual Linux changed-password/wrong/cancel/correct retry passed |
| Colored surfaces have exactly one aligned outline, no white under-outline | FieldRasterTests::tonedSurfacesHaveOneAlignedOutline; day/night, success/warning/error, DPR 1/1.25/1.5/2 |
| Developer internal-update code uses the shared update owner | FeatureControlsTests::developerInternalCodePersistsAndClearsThroughSharedOwner; update_client_contract covers request headers and cross-origin secrecy |
| Candidate manifest selection and GET/HEAD/Range protection | dev/update_channel/worker.test.mjs; strict TypeScript check; isolated product gateway deployed; public/candidate slots share one per-platform CAS state with read-only legacy migration |
| Candidate code lifetime across versions and publisher machines | test_candidate_access.py: default publication preserves the authenticated shared code across versions, rebuilds and fresh publisher stores; only explicit rotation changes it. CAS, lost-response recovery and signed release identity checks remain required. Unit coverage is not proof of installed-client discovery; both platform candidate channels must also be checked with the previously issued code before promotion. |
| Update maintenance policy and public installation bypass | worker maintenance regression; test_update_maintenance.py; product-wide upstream policy and current-public-full marker deployed/live verified in maintenance-acceptance.json; native Win/Linux quiet automatic retry, manual notice and partial retention passed in maintenance-client-acceptance.json |
| Download completion, pre-restart choice and pending restoration | update_ui_contract, update_client_contract; old archive survives failed replacement download; background restore verifies signature/hash without duplicate prompt |
| Real gateway download, signed metadata and native extraction | Win/Linux UpdateClientTests::actualGatewayDownloadAndSignedExtraction; existing upstream proxy only; not an online retail replacement claim |
| Compact cumulative publication, reset and direct predecessor | test_update_baseline.py, test_update_publication_history.py, test_update_package_builder.py; update_handoff_contract installs from both origin and intermediate; same signed snapshot/CAS owns metadata |
| Prior immutable ZIP metadata avoids full downloads | test_update_remote_metadata.py; pinned ETag/Range/length/representation, four-block cache, bounded read budget; metadata inspection never creates whole-object hash proof |
| Platform-first flat archive naming and raw metadata | test_update_storage.py, test_update_storage_migration.py, test_update_upload.py, test_update_publication_history.py; Python/Worker naming parity, key-bound resumable receipts, full/exact/cumulative roles, raw signed baseline and canonical immutable manifest; both-platform 0.2 initial reset/full supplement/cleanup readbacks passed; 12 final objects and actual fixed-link retail downloads verified |
| Paired signed history identity | version_history_contract, update_import_contract; compaction and affected-file preservation share HistoryAdapter::isIdentityFile; legacy omitted signatures require identical authenticated active metadata; actual next major installation recovered and rollback round trip passed |
| Explicit versioned user JSON replacement | release_data_contract; authenticated packager defaults; actual Linux once-only replacement, later user edit, restart and rollback round trip passed; no test reset policy remains in the final source |

## Popup And Tile Presentation Lifetimes

| Shared owner | Regression and acceptance boundary |
| --- | --- |
| AppMenu / MenuList | popup_lifetime_contract checks pointer exit, editor children, submenus and keyboard selection; clickingAnOpenSubmenuParentDoesNotRecreateThePopup retains open children without hide/show; commandMenuTextUsesOneIconColumnAndEighteenDefaultRows keeps screen bounds; native Windows and isolated Linux must both pass |
| Repeated selection band | repeatedBandPressDoesNotRetainThePreviousHover covers stationary second presses in table/tree/tiles through the shared SelectionBand and delegate hover owner |
| Item drag versus box selection | SelectionBand uses the same hit policy for the hover cursor and press, and FileDragSource retires the selection gesture before entering the native drag loop. The selection-band regression also checks handoff and no band recreation for details/tree/tiles. Native desktop gestures are separate evidence. |
| AppDialog / FilePropertiesPage | popup_lifetime_contract checks custom content present and sized on first show, no transient loading row; file_browser_contract checks large-font wrapping and retirement |
| PathBar | breadcrumbEditorAndWheelShareOneAddressRow checks no hover tooltip, preserving inline editing, wheel scrolling and keyboard activation |
| FileDelegate rename geometry | tileRenameEditorIncludesInputPaddingAtEveryZoom and unchangedNameEditorsAlignWithTextAndCloseWithoutFailure cover input padding, name origin and no-op close |
| FileTiles / TileThumbnails | tile_thumbnails_contract checks visible-only bounded asynchronous decode, JPEG, rejection, retirement and repeated 10,000-entry cycles; WorkspaceMemoryTests::realHomeImageTilesReleaseCachesAcrossPageCycles checks the normal host with native local files and OS memory samples |
| Native image codec packaging | test_release_packaging.py requires the release JPEG codec, excludes debug/unneeded codecs and checks Linux archive placement; native extracted entry remains required |

## Settings Commit And Wheel Admission

The application input owner gates adjustment wheels for QComboBox, QSlider,
QDial and QAbstractSpinBox, including embedded editors. A real left click,
current focus in that control and an event position inside its bounds are all
required. Programmatic/tab focus alone cannot arm wheel adjustment. Focus loss,
hide or an outside click disarms it; menus temporarily retain their anchor's
activation. Scrollbars and the existing Ctrl-wheel zoom shortcut are unchanged.
The targeted Windows/Linux control lifetime and real-host checks passed at
05deb25d11fb58a121f59c6f617bc64d73c04538e8e7f59e144368542f94dc4b.

ProxySettings is the runtime route/persistence owner; the Settings Surface uses
OptionSelect, TextInput and the Qt-based NumberInput in one adaptive row above
DeveloperSettings. Fresh values are SOCKS5 / 127.0.0.1 / 1080. Invalid persisted
routes fail closed, never fall back to system/direct routing. Tooling/publication
keeps its independently authorized upstream route. The update transport already reads
this owner for new requests; no other runtime network owner currently exists.

SettingsCommit owns user-edit debounce (upstream's 360 ms), editing/gesture completion,
change-only save feedback and pending-edit flush on page hide. Initialization and
unchanged commits do not emit success. Existing runtime setters remain the
owners of their values; the common observer synchronizes their settings before
reporting success. Proxy saves validate the entire tuple before writing it.
Commit/row/route checks passed Windows/Linux at e555cd0557a80597cd5097db64ac113bb8869c237827714f3cb6670e23adafde.
TextInput, OptionSelect and NumberInput now use Theme.actionHeight; the number
editor fills its entire input rectangle rather than inheriting a native inset.
The six-scale geometry/font matrix and affected shared-control, settings-host
and update-UI contracts passed Windows/Linux at
9f96df0198fee8ccee11bbef1e0c9154b652b228ef2fc54afaa2274335a34998.
These checks do not certify the unfinished updater migration or retail deployment.

Resource completion and toast boundary coverage: the common development owner
now covers validation, Windows/Linux builds and packaging exits. Its regression
matrix includes foreign/concurrent tasks, PID reuse, mismatched roots, nested
owners, failed exits, native lease contention and bounded Linux artifact advice.
AppToast covers moving partly offscreen hosts on all four work-area edges,
in addition to its existing selectable text/menu/replacement/destruction checks.
These are scoped native-desktop contracts, not physical multi-monitor evidence.

# Archive And Pending Command Contracts

| Invariant | Executable coverage |
| --- | --- |
| Copy paths is plain native text, multi-selection newline, no cut/URI MIME in all views | NativeClipboardTests::nativeCopyCutAndCleanPathsRetainTheirMimeAndReceipts |
| Circle controls demonstrate real shape, pointer, keyboard and disabled behavior | circularCheckVariantsAreDemonstratedAndInteractive |
| Blank-space text drag retains native anchor across editable/read-only multiline controls | textDragReachesDocumentBoundariesAcrossBlankSpace |
| Busy menu work preserves paint/focus/hover but blocks repeated command admission | menuPendingAdmissionPreservesPaintFocusAndPointerFeedback; historyMenuUsesRealInventoryAndOneRecycledEditor |
| 7z/zip create/list/test/extract, passwords, overwrite and early cancel retain originals | file_archive_contract: createBrowseTestExtract |
| Traversal, absolute names, duplicate entries and file/parent conflicts cannot mutate targets | unsafeEntriesAreRejectedBeforeAnyTargetMutation |
| One app-owned archive result, no duplicate generic receipt | applicationOwnerPublishesOneResultAndRejectsEmptyWork |
| Native shared archive browser, folder navigation, creation form and reclamation | archiveMenuUsesSharedViewerDialogsAndReclaimsThem |
| Updater uses shared process/parser without weakening signed package admission | retail_archive_contract; update_client_contract |
| MSVC localized output cannot silently drop native header dependencies | test_msvc_dependencies.py: real Ninja header-only mutation; application and Qt backend share one compiler launcher |
| Widget visual contracts cannot bypass production scrollbar and wheel initialization | check_widget_test_entry.py; test_widget_test_entry.py; archiveScrollAreasUseTheProductionStyle |
| Built-in and native extension commands share ActionButton rows, icons and submenu ownership | singleAndNativeCommandsUseThePairedButtonOwner; glyphIconsClearTheirUnusedPixels |
| Disabled commands cannot expose submenus; sibling commands retire prior popup state | disabledCommandCannotOpenItsSubmenu; commandSubmenuSwitchRetiresItsSiblingAndPlainCommandClosesIt |
| All command menus share row gaps and omit an icon column when no icons exist | commandHighlightsHaveAVisibleSharedRowGap; iconlessCommandMenusDoNotReserveAnEmptyIconColumn |
| Persistent row editors resolve model hints without requiring selection or rename | rowEditorHintsResolveWithoutRenameOrSelection |
| Only Name groups folders/types; other columns sort their actual values, including archive metadata | nameColumnGroupsTypesButOtherColumnsUseOnlyTheirValues; mixedKindsUseTheRequestedColumnWithoutAFolderPrefix |
| Header column choices preserve explicit visibility, with Type hidden only for unconfigured browsers | browserHeadersOfferPersistentColumnVisibility |
| Unrelated metadata and projection resets cannot discard visible thumbnail rasters | unrelatedMetadataAndProjectionResetKeepLoadedArtwork; visibleTileKeepsItsImageAtEveryZoomFrame |
| Missing bookmark inspection runs outside the UI process and replacement preserves identity/alias/order | nativeEntryProbeIsAsynchronousAndReportsMissingPaths; bookmarkReplacementKeepsItsIdentityGroupOrderAndAlias |
| Same authenticated value cannot regenerate ciphertext or rewrite settings | authenticatedDataRemainsPortableWithItsOwnKey |
| Saved ordinary native submenu roots await current-selection admission; Open With preserves its explicit loading route | chosenNativeGroupWaitsForCurrentContextAdmission |


- 06Nov native association repair: SystemFileIcons extracts PE resources as data
  in the existing disposable helper for local, mapped and UNC paths. Explicit
  plain-text names retain template artwork; MIME text/plain no longer excludes
  registered script types. Shell type-icon lookup does not require opening or
  executing an instance. Persistent artwork schema v2 invalidates old fallbacks.
  Coverage: structuredTextKeepsItsNativeAssociationArtwork (PS1/REG/SH/CMD/BAT/
  VBS/JS/WSF/MSI/LNK), executableResourceArtworkDoesNotRequireAnAssociationIcon.
  FileShellCommands default activation retains the system default verb and sets
  the item's parent as working directory; no forced script interpreter, registry
  import or execution-policy bypass. Regression:
  defaultActivationPreservesTheScriptsWorkingDirectory. Windows/Linux affected
  acceptance and mapped-drive real-path evidence must be recorded separately.
  Resource review: same two helper slots, existing deadline/cancellation and
  4 MiB charged LRU; one returned HICON replaces the former lookup and is destroyed
  immediately after raster conversion. No additional retained cache or process.

- 01Nov persistent system artwork: SystemFileIcons lazily hydrates its bounded
  independent encrypted temp/icons store before LocalFiles publishes visible
  receipts. FileImageCacheStore owns both raster formats with separate quotas
  (pictures 128 MiB, icons 4 MiB), indices and short slot names. A second process
  obtains computer artwork before any native query; quota eviction cannot remove
  picture entries. Cache/tile contracts passed Windows and isolated Linux at
  0e716b3632257da5fd3311fc9d45466d792a22af110747d7f605d285c7ebf3c7.
  First-ever uncached types still resolve asynchronously; actual association
  changes may replace previously cached artwork. This is not universal capture.
- 01Nov installed hang PID33420 captured without termination: GUI native UIA
  tree visual-rectangle queries use the older QFileSystemModel/proxy path.
  Current common accessibility owner passes native selection/sibling traversal
  after renaming and sorting (44 siblings, 24 selected, cycle=0); the rename
  Return regression also passes. Evidence: dev/artifacts/rename-hang-20261101
  and dev/artifacts/icon-restart-20261101. Installed process remains unchanged.


## 2026-11-02 directory mutation and metadata ownership

The watcher registration lane is process-shared across independent
DirectoryMonitor instances. Each monitor still owns its requested paths,
generation, subscription tokens and receipts; sharing only removes redundant
per-window QThread stacks. The lane starts on first demand, stops after the last
worker is destroyed and restarts safely when demand overlaps shutdown. Windows
and Linux both verify independent change delivery and final-thread retirement.
The owned eight-window EXR/HDR replay at source fingerprint
`3c01d5279a645e3af98e018eae5cf9b69f965530a97f5cafb953002c0a80cb68`
reduced the second live-window main checkpoint from 62.22 MiB to 56-57 MiB.
After disabling the opt-in widget-class allocation diagnostic, the first
continuous main/helper private-resident replay peaked at 62,664,704 bytes
(59.76 MiB). A second replay with the corrected completion barrier peaked at
63,250,432 bytes (60.32 MiB), so the <=60 MiB target is not yet stable and must
not be claimed from the first run. Evidence is under
`dev/artifacts/memory-postrelease-20261109/current-windows-8-shared-watch-clean-observer`
and `current-windows-8-shared-watch-final-barrier`. The host completion label
requires every live thumbnail owner and the global decode admission count to
reach zero; visible pixels alone are not a completion barrier. The remaining
transient includes one helper and the unchanged 192 ms native shadow fade;
changing that visual effect requires explicit approval.

DirectoryMonitor::prepareMutation owns asynchronous subscription suspension for
source/destination subtrees. FileOperations serializes preparation and execution
through runMutation/pumpMutations, including rename, transfer, deletion, history
replay/cleanup, creation and archive commit. Relevant worker acknowledgements
close descendant native handles before mutation; the GUI never waits. Leases
filter new registrations until completion and restore current requested paths.
Unrelated directory subscriptions remain active. A source directory DELETE probe
alone cannot distinguish an open descendant from ACL denial on Windows: a
share-delete child directory handle can still make MoveFileEx return error5.
The controlled native fixture reproduces this, and the nested/multiple-monitor
rename/move/undo/delete regression covers the shared repair. Foreign processes
are not terminated or modified. Diagnostic codes and occupant metadata remain
in logs; user notifications use concise localized causes.

DirectoryEvents owns one native subscription per requested directory, including
child name, size and last-write changes. Windows uses native change notifications;
Linux uses one inotify descriptor and directory watches with alias-aware identity.
There are no per-file watchers, row signal bindings, polling timers or UI-thread
filesystem calls. External content-write regressions cover all three view modes,
modified time and byte size, retained row identity/selection and no model reset.
check_file_mutation_contract.py is a mandatory build gate with adversarial tests
for bypassed mutation dispatch, missing metadata flags and blocking/timer retries.

The native UIA stress repeats 48 topology/selection/traversal cycles against both
synthetic and actual LocalFiles trees. Traversal must visit exactly the visible
accessible children, with no duplicate runtime identities. Post-warm-up private
memory growth is bounded to16MiB; process sampling is OS-derived. A small embedded
viewport must not be confused with missing accessible rows. Current expanded
acceptance is pending; consult dev/artifacts/acceptance/result.json.

## Post-0.34 restoration and mutation review

The preceding owner batch passed Windows/Linux at source
437d9687b3ee93434acc0219985c2fe11f3d92ba2faf6fe3e816a8c53f9effa3;
its immutable receipts are under dev/artifacts/incremental-035-accepted.
The later rapid-toggle and raster-budget changes below have separate pending
acceptance and must not borrow that source receipt.

| Public owner / invariant | Executable acceptance, pending until receipt |
| --- | --- |
| LocalFiles retires the request and model pending state together; delayed cancelled replies cannot claim a new expansion | FileSynchronizationTests::cancelledBranchAdmissionCanBeExpandedAgainWithoutAcceptingOldReplies (24 rounds); rapidHoveredFolderClicksKeepTheButtonAndChildrenUsable (48 actual button clicks); mandatory cancellation-owner adversarial gate |
| PixelPaint material rasters and RasterIcons glyphs have independent charged LRU budgets of 2MiB and 512KiB; regenerated output is pixel-identical and image-preview budgets remain separate | glass_button_contract eviction/paint checks; appearance_contract and icons scope; workspace_memory_contract byte counters and ordinary/warmed-image comparison |
| FileBrowser restoration applies only to a pending transaction; a live user collapse overrides retained expansion while native rows revalidate | FileBrowserTests::retainedTreeUserCollapseSupersedesBackgroundRestoration; retainedTreeResetPublishesTheRestoredHierarchy; pageReentryDoesNotPaintAnIncompleteTree |
| SmoothScroll distinguishes user wheel/key/scrollbar intent from range clamping and programmatic scrolling; browser records intent through this owner | FileSynchronizationTests::sharedScrollIntentExcludesProgrammaticLayoutChanges |
| FileLocations owns lexical mutation rebasing; LocalFiles preserves descendant subscriptions and browser viewport anchors across ancestor rename | FileSynchronizationTests::renameRetainsViewportAndExpandedDescendants, all three modes |
| Independent-window rename into a visible retained tree | FileOperations and LocalFiles still publish shared receipts. WindowFolderTabs and LocalFileSnapshot retain persistent indexes for a topology-preserving receipt. FolderTabRecoveryTests::independentRenameKeepsMainTree checks the renamed selection, an expanded branch, and no reset through reconciliation. |
| Copy, move, rename, undo, redo, create, delete and archive directory receipts update stable rows without a model reset | FileSynchronizationTests::ownedOperationsReachEveryIndependentWindowWithoutAWatcher; archiveOperationReceiptsReachWatcherlessViews; externalContentWritesRefreshSizeAndModifiedTimeWithoutReset, all three modes; mandatory check_file_mutation_contract.py rejects model-reset/rename-refresh regressions |
| Cold and forwarded external folder intents use the same independent-window owner without changing main navigation | ApplicationBehaviorTests::externalFolderEntryOpensAnIndependentWindowWithoutChangingTheMainBrowser; browserLaunchChannelForwardsSelectionIntoTheExistingChildHost; production native Shell routing remains a separate open gate |
| Update arrival before/after first show and visible/hidden sidebar retain the notification | UpdateAttentionTests::startupUpdateNoticeWithHiddenSidebar; passing this scenario alone does not resolve an unobserved installed-version route |
| Persistent notices follow the owning application stack | NoticeTip uses a non-activating owned tool window and retires the bubble while the application is inactive. Reactivation rechecks the existing notice request and dismissal state. UpdateAttentionTests::genericNoticeExpiryAndScreenEdges checks ownership, focus flags, and continued dismissal/position behavior. |
| Native launcher parent exit, authorization, replacement AND completion/relaunch cannot depend on releasing a caption drag | launcher_ui_contract; update_handoff_contract requires committed files, restarted runtime and retired worker before the test cancels its owned move loop; installation-only proof is insufficient |
| An authorized update parent has hidden its body but its independent native shadow or the Windows input-indicator overlay survives process teardown | The exact PID, creation identity and executable stay pinned; only the owned shadow and known non-activating system overlay are non-interactive, while any real visible application window still prevents termination | `ProcessBarrierTest::nativeShadowCannotDeadlockAuthorizedReplacement`, `ProcessBarrierTest::nativeShadowWithoutAuthorizationCannotBeRetired`, `ProcessBarrierTest::interactiveWindowStillVetoesRetirement`; real Win11 log at 08:10:44 retained as the pre-repair failure |
| Native launcher progress must retain the dragged position through completion | The Windows layer submit carries no destination position. Completion accepts the active native move instead of cancelling it. LauncherUiTests checks visible progress repaint at a displaced position. update_handoff_contract moves the owned HWND in its native modal loop, checks for visible rollback and requires relaunch before test cleanup. The pinned reference has no product-specific cancel message. |
| Native move must recover a hidden committed shadow without publishing resize growth | Shadow position commits consult actual HWND visibility as well as cached presentation state. ShadowCacheTests::nativeMoveSettlementReconcilesNormalShadowWithoutAnotherMove forces cached and native visibility to diverge, then verifies a move remaps the layer. The separate painted-size and contraction assertions remain unchanged. |
| The active tab and card share a complete physical top-edge pixel | TitleTabBar aligns the connection to the card edge's widget raster rounding and fills only that physical row. FolderTabsTests::activeTabConnectionCoversTheWholePhysicalCardEdge checks fractional phases at 100–200% device scales. |
| A floating menu scrollbar owns the gesture through release | The catalogue closes its preview when dragging starts and refuses to open another while the thumb is held. MenuList retains its ordinary row hover and action routing. ScrollStyle reconciles expansion from actual pointer geometry on release. FileShellPipelineTests::realCatalogueScrollAcrossPreviewRowsRemainsResponsive checks capture, no preview during drag, and collapse after leaving the bar. |
| Catalogue preview cannot recurse into popup layout during scrollbar input | The catalogue coalesces preview requests in one queued transaction, rechecks hover and thumb ownership, and serializes close/show. The real catalogue drag regression drains the queue during a held thumb, across child rows and repeated reentry. |
| Native resize must not retarget caption hover or shift the tab strip to a different scroll anchor | NativeWidgetHostAgent and LinuxCsdState publish the geometry interaction to TitleBar and the shared PopupSurface pointer owner. Other windows remain independent. End-of-gesture hover is reconciled from the platform cursor; tab tooltips and the reveal handle rearm on fresh pointer motion. FolderTabsTests exercises top-left native resizing on Windows, stable tab order, hidden caption commands and shared hover ownership. |
| A file drag held over an inactive folder tab for 500 ms activates it | FileDragDwell provides one inactive-by-default, single-shot deadline per TitleTabBar. Leaving, dropping, hiding or changing tab identities cancels it. External file URLs and internal file MIME enter the same dwell route. FileDragSource retains at most one hidden origin view for the duration of its native drag when switching rebuilds the view. FileDrop and the destination model own admission, copy and move. FolderTabsTests::fileDragDwellSwitchesTabsAndCancelsOnLeave covers the hover transaction. |
| Windows path display preserves filesystem spelling | The existing directory read worker returns the spelling from Windows without resolving away a mapped drive or junction. FileBrowser applies same-identity spelling to the current address and history, and publishes it to folder tabs. Case-folded lookup keys remain separate. |
| Visible interactive overlays cannot hover covered controls | PopupSurface tracks live native/embedded/floating blockers and gates file delegates, row commands, selection and footer projection. Passive tooltips retain their input contract. Retire blocking immediately on hide; restore hover only on a surviving host after the hide dispatch. ControlLifetimeTest::embeddedAndFloatingSurfacesDoNotHoverTheirUnderlay plus popup, destruction and memory contracts cover the shared owner. |
| Native resize release cannot retain stale hover or block the first genuine hover | ControlLifetimeTest::nativeResizeHoverWaitsForPhysicalClientMotion checks visible and pending tooltip retirement, stale enter, forwarded and held motion, blank-edge movement, a client move delivered to the old receiver, and exit from the new target. WindowShellTest::nativeSizingReleaseReconcilesQtWindowHover covers native size/move messages followed by Qt window input. `native_resize_hover_real_entry_contract` runs HostAcceptance::realHostNativeResizeRestoresNavigationHover against real navigation buttons and checks tooltip lifecycle. A verified enter at the physically moved cursor can also release the handoff; actual native pointer resize and that physical-enter path remain separate acceptance. |
| Memory sampling reuses one bounded worker and native scratch; no hot-memory trim or synthetic zero on failed query | RuntimePolicyTests::periodicSamplesReuseOneBoundedWorker; workspace_memory_contract records page/view/child churn and warmed image reentry without discarding decoded previews |

Windows/Linux rows are pending for these inputs until their specific receipts
are accepted. Cross-process mutation coordination, native Shell activation and
selection, the installed notification route and the ordinary-memory target
remain open release gates. Do not publish a passing subset as closure.

## Shared popup input and scrollbar follow-up

Accepted source 1965ee4dba2368e99dc0f335f3780b23e1962bf575fd933169babd2c47a5cd63:
Windows and input-isolated Linux each passed all 112 popup lifecycle cases and
the shared native scrollbar interaction case. Receipts are preserved under
dev/artifacts/popup-input-035-accepted. This is affected-owner acceptance, not
an assertion that the remaining release gates above are complete.

AppMenu forwards external editor input only from its own active popup native
window or widgets. An ignored editor right press propagated by Qt cannot be
forwarded back into that editor. TextInput asks AppMenu to retire a matching
external-editor popup before opening its text context menu, so two unrelated
popups cannot compete for the native grab. That earlier receipt used an explicit
context event and did not prove native right-click synthesis. Source
006dd1f90b0f47276c05755e84e4927df898362aee37ebfb5d5b2e8c18e23451
passed all 112 popup cases on Windows and Linux with genuine QPA mouse
press/release and no manufactured context event, across eight sessions.
Receipts: dev/artifacts/network-routing-035/{windows,linux}.

Address and filter accessories share ordinary outside-press dismissal through
AppMenu's toggle anchor. Dismissal never replays into a new popup or leaves
address editing. Six repeated opening/dismissal cycles require no pointer move
and assert actual button down feedback on opening. ScrollMotion installs
PreventContextMenu on every shared horizontal/vertical scrollbar; its existing
drag, range, keyboard and retirement contract remains active on both platforms.

Controller-driven restored hidden-sidebar startup and inactive-page ancestor
rename retention are additional pending cases; no receipt is claimed yet.


## Desktop default action and nonblocking diagnostics follow-up

- Source f5653e1be0c8136f17f5701ab0b7a0557236838b0f1d388a6d452396d1a59958
  passed Windows native isolated association tests. Default Directory action had
  resolved to Explorer while explicit open resolved to CRF. Directory/Drive own
  default=open and opennewwindow; Folder superclass remains untouched. The old
  enabled14-entry journal migrates at startup to20 entries without retoggling,
  is idempotent, and disabling restores the original default. Evidence:
  dev/artifacts/desktop-default-upgrade-035. This is native association-engine
  acceptance, not a fresh launched desktop-folder or external selection receipt.
- Source c503eaa22434d8d2006361f1a45824ca0de416bd745a5b3f7621f3e1c97a046e
  passed affected Windows/Linux RuntimeLog checks: blocked consumer leaves GUI
  delivery responsive,256KiB backlog is bounded with drop accounting; normal
  shutdown, concurrent process append, native crash evidence and retention pass.
  Evidence: dev/artifacts/async-log-035-accepted. Explicit fatal/shutdown drains
  remain synchronous durability boundaries; ordinary logging performs no disk
  operation under the admission mutex. This does not prove all filesystem owners
  or all installed hang reports resolved.
- Source cee88464a7330f15fce7deb3edf0ab9d34d3ac8987f1b91bfdb277417e599e64
  passed affected Windows/Linux export checks: requesting page destruction does
  not join worker disk I/O; cancelled value-owned tasks retire their thread and
  remove temporary output. Ordinary/concurrent exports and bounded log admission
  also pass. Evidence: dev/artifacts/log-export-retirement-035-accepted.

Cross-process watcher cooperation, transfer native progress/conflicts/cancel,
durable history-storage cleanup, production independent native entry/selection
and final memory target remain open. No next version has been published.


Transfer progress pending acceptance: the public FileOperations transaction
retains staging and full overwrite undo. FileTransfer copies bounded128KiB
chunks with cooperative cancellation, preserving source bytes on failure.
Windows composes the OS IProgressDialog; unsupported native initialization and
Linux use AppDialog/TaskProgress through demand-created per-job bindings.
At most one progress notification is queued per job. Stage names do not enter
progress UI. Existing conflict confirmation remains until native replacement
decisions can retain the same overwrite-undo contract. This is not yet complete
native IFileOperation conflict delegation or accepted performance parity.

Transfer baseline55ee8be94d8bc3eecc21d4ecf5b8584e2ed86430aabd7893f8b29588df830d5d
passed affected Windows/Linux history, control lifetimes, demand progress bar
and three-mode watcherless cross-window synchronization. Receipts:
dev/artifacts/transfer-progress-035-baseline. Subsequent pending refinement:
Windows retains native CopyFileExW metadata/cancellation/optimized transfer;
Linux retains a single128KiB buffer. Native dialog/COM and fallback bindings
start only when staging is needed, not for instant same-volume moves.
FileLocations owns extended-length conversion for both copy and rename.

Transfer native refinement df55be6710f59bb7bcdce8cb81dfb4ad90dc712589e01e551a807f86da890853
passed affected Windows/Linux checks, including real .lnk and filesystem links,
extended paths, cancellation and unchanged watcherless identities. Receipts:
dev/artifacts/transfer-native-035-accepted. Pending: cumulative batch-byte
progress, cancellation as a normal terminal state, and native progress-window close
protocol on an owned isolated desktop. Fallback progress presentation follows
the requesting window rather than a retired page; dismissal is terminal and
cannot recreate a cancelled dialog from queued progress. Counting retains one
size per selected root, not an inventory or cache of every file.

Transfer aggregate/cancel follow-up: Windows source
e3ddbbbe7500ab81d2970efcaf2a88686ad2ebd514925abd68e626aef893707a passed
20 history cases (1 existing recycle-policy skip), shared control lifetimes,
demand shared progress bar and three-mode cross-window synchronization.
Native IProgressDialog accepted an actual owned WM_CLOSE and returned
HasUserCancelled; internal Win32 IDCANCEL child IDs are not assumed. This
proves the native close route, not a physical Cancel-button click. Linux's
preceding batch passed the same product code; subsequent changes touched only
the Windows-specific fixture and evidence prose. Evidence/audit:
dev/artifacts/transfer-batch-035-accepted. The mandatory mutation gate now
rejects per-chunk unbounded GUI queues, shortcut/link misclassification and
native long-path conversion bypass;10 adversarial Python tests passed.
Native IFileOperation conflict delegation, cross-process watcher cooperation,
durable history storage, production external selection and final memory target
remain open. No next version published.

## Immediate Native-Discovery Menus And Shared Halo Follow-up

Local context-menu exposure is independent of Shell discovery readiness. Details,
tree and tiles share the same captured popup context; pending native commands
remain disabled until their owner publishes an applicable receipt. Missing
commands hide, newly discovered defaults join the live popup, and selected native
groups populate without reopening it. AppMenu synchronizes QAction visibility
with its shared command row. Dismissal destroys receipt bindings; no delayed popup
admission, timer, polling or per-file observer is introduced. Tree sibling creation
uses the cached model parent, never QFileInfo root classification in menu setup.
The system-command chooser also exposes its available model immediately.

Night central halo saturation scales are now1.50 for the root and1.45 for cards;
card center weight rises from72 to82 percent. Halo shape, day output, contrast and
lightness bounds and fixed48x48 fields retain their existing owners and budgets.
PopupLifetimeTests covers pending menu exposure in all six view/target combinations
and shared command visibility. AppearanceTests, FieldRasterTests and the real
entry menu lifecycle/halo snapshot supply affected-owner checks. Acceptance is
pending until the matching Windows and Linux receipts complete.

Accepted follow-up: frozen source
d1c9d25083a15b93d6370d226bd1c52f79c2ef597e33d7ce9baac26aa1777ee4 passed affected Windows
and input-isolated Linux appearance, field raster, all114 popup lifetime cases,
shared browser menu presentation and chosen-native-group regressions. The real
application entry separately passed12 menu cycles on each platform with normal
QPointer retirement and per-view bounded QObject counts; memory samples include
Windows Private Bytes/WS-P/total/peak working set and Linux smaps private pages.
The pending-query fixture blocks the existing bounded native command pool until
popup Show, then validates asynchronous applicability; it never disconnects or
alters the user's mapped drives. Production adds only a diagnostic pool name,
no wait or timer. Evidence and immutable product/test audit:
dev/artifacts/disconnected-menu-halo. Installed processes were not replaced.

## Shared Windows Root Directory Observer - pending acceptance

DirectoryEvents delegates Windows notifications to one demand-owned process broker.
Each volume/share root has one64KiB overlapped native source; views retain only
scoped identity subscriptions. Descendant directory handles are absent, allowing
ordinary external ancestor rename without cooperative process messages. The broker
rearms before filtering, matches immediate children and affected ancestor renames,
and coalesces at most one queued GUI receipt per subscription. No unrelated event
names survive a completed bounded batch. Linux retains its existing inotify owner.
Last unsubscription cancels native I/O and retires the broker on the owning worker,
not the GUI. Root enumeration, recursive snapshots and polling timers are absent.
Acceptance must include the previously red cross-process ancestor-rename test,
metadata freshness, shared-source retirement and unrelated-write CPU/overflow
evidence. rootSourcesShareAndIgnoreUnrelatedTraffic supplies bounded-source and
queue evidence; this source is not accepted until the affected checks complete.

Active directory reload retirement also terminates the serialized reload slot,
removes its obsolete queued request and releases synchronization presentations.
Cancellation publishes no manual-refresh failure. Rename rekeys queued reload
identities and preserves aggregated user request counts; the same directory-key
normalization owns admission, reload and completion. The new deterministic branch
reload cancellation regression complements native UIA filesystem churn.

Variable-size shadow workspace: Windows first-pass shadow_cache and imported
tst_external_shadow_fade pass, including mixed-aspect four-window ownership,
committed-opacity pixel replay, padded stride, canary and monotonic fade checks.
The four-window fixture retains one 3,986,656-byte DIB, not one DIB per window.
Expanded lease/CPU, normal-entry memory and isolated Linux acceptance remain
pending; this first-pass result does not certify physical-input/DWM presentation.


### 2026-11-03 tile resize cost and cache retirement follow-up

- Shared exact label-height reuse removes repeated QTextLayout construction from
  unchanged row measurements. Width-only resizing retains the same artwork/text
  width. Per-visible-root scalar storage is bounded at200000 bytes, with no text,
  font, raster or per-row QObject cache; hide disconnects and releases it.
- Windows2048-row/120-step same-state component characterization: baseline
  4857..5148ms and152552..152672 display-name reads; exact scalar reuse
  3393..3968ms and10320..10392 reads. Private commit in this component fixture
  settles at about16.66MiB rather than increasing each round. This is not the
  user's complete normal-window20-to29MB reproduction or a whole-app memory gate.
- Same-directory viewport reflow no longer cancels/restarts active native preview
  helpers for each resize pixel. Superseded queued requests are removed; original
  concurrency/cache budgets remain. Directory replacement, hide and retirement
  still cancel. Exact content identity protects late results.
- Immediate icon shutdown/restart originally exposed lost queued writes after
  QApplication retirement. Worker admission now uses QThread::isMainThread,
  preserving the ban on GUI disk I/O without rejecting owned shutdown workers.
  The24-entry immediate-exit/restart fixture passes. Its earlier QColor RGB/HSL
  comparison error and subsequent real missing-entry failure are preserved apart.
- Image properties reserve the dimensions row before first show and update only
  its value; uniform multi-selection metadata uses bounded64-path header packets.
  Windows unchanged panel geometry and65-EXR packet-boundary selection pass.
- Evidence: dev/artifacts/resize-layout-baseline-20261103. Full Windows tile
  contract and authored selection/hover/scroll/paint-anchor dependencies pass.
  Linux and normal-entry total-process memory acceptance remain separate/open.

- Windows native transfers resolve connected mapped source and destination letters
  in the existing worker before binding Shell items. UI and refresh identities
  retain their original paths. NativeFileOperationsTests::mappedTransferCopiesAndMovesFromLocalStorage
  verifies bytes and source retention/removal on a real mapping in a non-elevated
  isolated desktop. FileHitTests::systemLocationsDoNotCountAsPersonalBookmarks
  verifies that a system volume turns the personal bookmark star on only after
  an explicit add and can be removed without removing the system location.

- Bookmark expansion checks a native Windows press/release on the arrow
  and a subsequent viewport paint without further pointer movement in
  FileHitTests::bookmarkGroupSingleClicksToggleWithoutStartingRename.

- Known native context commands are admitted before the popup is shown. A mapped
  root exposes one Disconnect command before and after discovery. The shared
  popup reconciles widget rows to their native action rectangles after late
  insertions. RuntimePolicyTests::nativeNetworkCommandsStayAvailableWithoutEnablingThirdPartyExtensions
  and TitleMenuTests::lateCommandRowsKeepTheirNativeActionGeometry cover these routes.
- A confirmed permanent delete skips the Shell confirmation while preserving
  genuine error handling. Root receipts distinguish completed deletion from
  provisional aggregate errors. Successful transfer outputs use the same
  post-synchronization attention animation as extraction.
- Windows transfer completion is keyed by the requested source roots. Recursive
  child callbacks cannot stand in for a failed root. Confirmed recycle and
  permanent requests suppress redundant Shell confirmation after the app
  describes the deletion outcome. Access errors remain owned by the Shell.
- The shared popup re-enables discovered submenu commands from their action
  state. The single-file Open With group includes the native application
  chooser even when no recommended handler is found.
- This PC opens from the bookmark group through the shared independent browser
  command. Breadcrumb copying uses the existing clipboard path formatter.
  Address-bookmark paste submits a single clipboard path through address navigation;
  its copy command uses the shared success toast after copying the editor text.

- Linux scroll-then-move replay uses the actual XFCE FileManager provider.
  The default isolated WSL image had a D-Bus registration but no Thunar
  executable. With Debian Thunar 4.18.4-1 started on an owned session bus
  in the input-isolated desktop, the destination file and retained scroll
  anchor passed in all three views. See
  `dev/artifacts/linux-thunar-move-replay-20261104.log`.

## Decoder Memory Regression Evidence

- The normal image codec contract compares transparent and wide-gamut PNG
  thumbnails pixel for pixel through the application helper. On the isolated
  4096 by 2048 transparent PNG fixture, eliminating the second full raster
  reduced decoder peak private commit from 70,328,320 to 36,716,544 bytes with
  the same output hash.
- The OpenEXR contract compares native HALF output against FLOAT reference pixels
  and verifies that selected HALF planes require half the scratch capacity.
  Eight parallel decodes of the same 8K fixture preserved all eight output
  hashes. Helper peak private commit was 90,472,448 before and 90,972,160
  bytes after. Plane capacity and process peak are separate measures.
- EXR input no longer maps the whole source file. One decode-owned1MiB read
  window serves small random reads and retires at return; larger compressed
  blocks read directly from the same file. Pixel output and cache identity are
  unchanged, while touched source pages cannot remain as helper residency.
- The attributed mixed-workload runner records one simultaneous process-tree
  sample for each peak. The measured peak moved from ordinary PNG helpers at
  196.43 MiB to EXR batch helpers at 173.55 MiB. These runs include other
  intervening changes and helper attribution overhead. Use separate normal
  runs for timing acceptance and keep main private residency separate from
  process-tree private commit.

- File windows opened from another independent window use the root child host.
  Closing one browser cannot close its sibling. Browser geometry restoration
  uses the shared 820x640 preferred size, bounded by the screen, as its floor.
  FeatureControlsTests::genericChildHostCreatesOnlyRequestedLayoutAndReleasesIt
  exercises a nested opener and sibling retirement.
- Night appearance uses a 1.5 card halo radius and a tighter card-only edge
  fade with reduced center strength. Night multicolor decoration is disabled,
  and the background foundation and halo use lower accent saturation. Day variation
  and the independent central background halo remain covered by AppearanceTests.

- Night background and card central halos are disabled. The existing flat
  night foundations and day palette remain. AppearanceTests checks uniform
  background and card fields across accent colors.

- Night background decoration uses compact color spots with zero contribution
  outside their footprint. The underlying night foundation remains exposed,
  including at the center. The card and background central halos stay disabled.

- Night color spots use distinct accent-derived hues with a reduced hue spread
  and a gradual edge fade. AppearanceTests::renderedNightDecorationsUseDistinctLocalHues
  checks rendered hue separation and exposed base color.

### Items page starfield cover

| Entry | Owner and lifecycle | Validation |
| --- | --- | --- |
| Items navigation | TemplateWindow mounts one input-transparent StarfieldWidget across the restored host. Before its translucent first frame, one opaque themed page-background owner replaces and destroys the previous viewport page so no retained backing-store pixels can show through. The form centers on the whole host and pointer avoidance uses the input-to-command bounds from the source demo. The night scene fades the host background to black in Theme field paint. Resize reseeds the source area-based star count. Pointer sampling keeps parallax active over host widgets and preserves held-button interaction. Daylight particle colors interpolate independently. The source demo CPU stroke kernel uses AVX2 when available and scalar elsewhere, using a validated backing-store clip or a bounded transparent fallback. Login is local demo only. Warp reveals the destination through the shared page effect, easing from 86% to full size over 0.5 seconds while fading in using one effect-source pixmap, with recapture on geometry, palette or DPR change. Exit retires the form, page background, raster, and animation. | application_behavior_contract: starfieldLoginRetiresOnPageExitAndWarpCompletion verifies day/night first-frame opacity, old-page destruction, warp geometry and retirement |

### Offline package workflows

Installation-exit resource review: FileManagerChannel owns one additional
user-scoped local control server per GUI process, created only for installed
interactive entries. It admits at most eight peers shared with its existing
browser channel and reads at most 32 command bytes per control peer. The native
updater derives its endpoint from installation root, PID and process birth,
requests normal policy-owned exit, then waits on verified process identities
against one 30-second deadline. It never force-terminates another runtime. No
polling timer, hidden UI or image cache is introduced. QObject/application exit
retires server/peers; native enumeration retains at most 256 process identities
only for the quiescence operation. Failed/finished jobs remain lock-owned and
must not retain payloads solely because an unrelated live runtime is visible.

Offline history export reuses the existing archive lane and size-scan worker.
The request retains at most16 explicit additional paths; opt-in history appends
to the staged archive in a second serialized invocation before header validation
and atomic publication. No original-file mirror or per-file inventory is retained.
User data and history default unchecked and are independently selected and sized;
jobs/transactions/downloads remain excluded. Cancellation retires the staged archive
across both phases. The explicit history phase may temporarily overlap the old
and replacement compressed archive during the tool's append operation.

| Installation workflow | Required receipt/UI outcome | Checks |
| --- | --- | --- |
| Update with multiple same-root runtimes, including tray close policy | Policy-owned normal exit, verified runtime release, no effect on another installation | ApplicationBehaviorTests::installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes; updateExitBypassesTrayMinimization; process_barrier_contract |
| Native update failure | Chinese failure text and Close action; neutral operation caption never claims ongoing work after terminal failure | LauncherUiTests::nativeFailureMessagesAreChineseAndDescribeFailure; launcher_ui_contract |
| Completed and live preparation storage | Only latest result retained; terminal payload/worker removed under installation lock; live nonterminal preparations retained | update_transaction_contract; ApplicationBehaviorTests::installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes |
| Import chooser and drag | Browse button is visible, unclipped and opens a chooser; both routes invoke the same import callback | FileArchiveTests::importBrowseButtonActuallyChoosesAFile; fileImportAcceptsOneLocalPackageAndRejectsOtherDrops |
| Offline history scope | Four data/history combinations preserve opt-in scope and omit jobs | FileArchiveTests::offlineHistoryAndUserDataAreIndependentOptIns |

Offline import state review: UpdateController retains at most one implicit-shared
origin snapshot while its existing preparation worker or password retry is active.
No archive bytes, worker lane or widget tree is added. Success retires the origin;
failure or cancellation restores the prior verified state. Unverified input must
never suppress update attention or stop the automatic clock. Password dismissal
uses the existing dialog cancellation callback and retires the pending attempt.
Both signed-envelope and portable imports use the same receipt restoration owner.
Local admission is preparation, never a download-session suppression event.
After either import format fails, a previously verified download retains its
normal restart route: online discovery, replacement-choice dialog, the actual
priority-download button, verified replacement and retirement of the old archive.
UpdateUiTests::failedImportThenRestartOffersAndDownloadsTheNewOnlinePackage
exercises that sequence through the real update card and shared dialog.

Offline task lifecycle review: FileOperations retains the existing bounded archive
worker and cancellation token. ArchiveFilesPage Operation owns one job receipt,
last percentage and path/settings metadata per active job; no worker or raster is
added. A running offline export is shared by product identity across callers.
Closing a progress view retires only its widgets/signals; explicit Cancel retires
the task and opens a new settings form after the cancellation receipt. Completion
retires the operation and presents one toast even when the view is detached.
Only the last output path and compression value persist via RuntimePaths settings;
passwords are cleared, never persisted. Import drag input retains one local path
and reuses AppDialog, TextInput and ActionButton; dismissal releases its tree.

| Surface | Owner and invariant | Validation |
| --- | --- | --- |
| Update title menu, final separated group | Installed program export uses the shared archive form and FileOperations queue. Source runs can select an unpacked distribution. Portable import verifies the signed program inventory and uses the existing native replacement job. Included config is excluded from program replacement. User data is opt-in. Size scans count bytes without retaining a file inventory and stop on form retirement. 7z progress, cancellation, verification before publication, and file reveal share existing owners. | title_menu_contract; file_archive_contract |
| Signed offline update | UpdateController validates one signed envelope, the complete program inventory and every payload digest before preparing a pending update. A self-contained CRFOFF1 bundle persists that authenticated local authority across restart and never makes continued presence in the online discovery channel an installation gate; the legacy separate-manifest form retains online replacement choice. The verified package launcher owns the handoff so the package can repair a defective installed updater. The local repair entry has no manifest URL or proxy route; an external parent is accepted only when its SHA-256 equals the runtime in the verified signed full payload, and authorization binds its exact path, birth identity and manifest. The existing target-root exit owner closes all main and independent windows before replacement. Protocol self-test, exact process identity and headless-only retirement remain mandatory. Failure preserves verified downloads and available-release attention; cancellation restores the origin. Both formats keep the automatic clock and hidden/compact navigation tip coherent. | update_client_contract::offlineBundleRoundTripsWithoutNetworkAndRejectsCorruption; update_attention_contract; retail_archive_contract; update_retail_handoff_contract, including a deliberately stale installed updater; isolated offline-repair full-package replacement/restart acceptance |
| Offline package on a Windows network path | Signed import reads the selected archive once and verifies its digest before readiness, including cache hits. Portable import stages a mapped-drive or UNC archive in the existing install job with a bounded 256 KiB transfer buffer. 7-Zip listing and extraction use that local copy. The job removes the copy before handoff and retires it on failure or cancellation. | update_client_contract; update_retail_handoff_contract; actual network-share timing remains a separate host check |


### Native elevation receipts and shared size presentation

| Owner | Contract | Evidence |
| --- | --- | --- |
| NativeFileOperations | Item completion recognizes the Shell already-done status and atomic-move completion without child callbacks, verified by the returned item and source disappearance. Interactive operations request native elevation directly. Fallback requires a previously absent target, matching plain type and write time, plus file length for regular files; existing targets and reparse points cannot use that fallback. Source disappearance alone does not prove a move. Snapshots are bounded by the existing 10000-root request limit and retired with the operation. | NativeFileOperationsTests::elevationFallbackRequiresACompletedNewRegularFileMove; native_file_operations_contract |
| FileModel | All callers use locale-aware adaptive byte units, including offline export and archive properties. | FeatureControlsTests::sharedFileSizesUseAdaptiveUnits |
| Public update publication | Equal display versions may publish a new signed release identity through the same immutable-object and channel ETag transaction. Downgrades and stale writers remain rejected. Packaged clients compare both version and installed release identity. | Worker same-version replacement and stale ETag test; UpdateClientTests::sameVersionPackagedIdentitySurvivesCheckDownloadAndRestartRefresh |
| Update cache restoration and notices | Startup cache verification has an explicit transient purpose, distinct from actual archive download/verification. It cannot latch the navigation download-session suppression. Hidden and compact visible navigation share the same policy, including valid and rejected caches and restoration before/after host creation. No new allocations, timers or visual style changes. | UpdateAttentionTests::cachedStartupDoesNotSuppressLaterUpdateNotices; UpdatePresentationTests::cachedVerificationIsNotADownloadSession; pre-fix eight failed rows in build/cached-tip-before-test.txt |
| Programmatic scroll admission | SmoothScroll captures the live start before reconfiguring retained animation time/keys. Configuration cannot emit an obsolete value into the scrollbar. Same 320 ms easing/appearance; no new retained resources. Wheel, drag and programmatic entry share this configuration invariant. | ControlLifetimeTests::programmaticScrollDoesNotReplayOldAnimationEndpoints; old source reproduced 5203 instead of 60 in build/reveal-scroll-before-test.txt |
| Native deletion root receipts | Shell item identities own canonical root keys. Duplicate aliases and descendants of an already requested plain directory are queued once. Reparse directories never authorize descendant pruning. A successful non-aborted Shell operation may reconcile missing root callbacks only after definite source absence; inaccessible, remaining and failed roots stay failures. Temporary sorting/root metadata is bounded by the existing 10000-source limit and retires with the STA operation. | NativeFileOperationsTests::deletionCountsCanonicalRootsAndCoveredDescendants; failedDeletionDoesNotClaimThatRemainingRootsWereRemoved; installed log recorded S_OK / S_OK but 1 of 2 callbacks |


### Menu layout publication transaction (0.12)

Radiance review: FileTypes owns native-codec classification and FileNativeImage
owns dispatch for metadata and thumbnails. Radiance uses header-only dimensions,
one 64 KiB read buffer, one RGBE scanline and a <=256-side output, capped at640 KiB
of pixel/read payload per lane. It never creates a full source or float raster.
Modern/legacy RLE and all axis orders/signs use the same reader. Valid primaries
and EXR share the unchanged HDR display/Bradford owner; invalid zero primaries
fall back to assumed linear Rec709. Existing batches, cancellation, visible-only
admission and persistent cache are reused. Only Radiance's cache-key generation
changes. Runtime memory evidence must include the helper base, not just decoder
payload. Mixed-folder readiness may no longer skip .hdr files as successful HDR.

Windows native chooser review: Qt's pinned Windows backend explicitly rejects
nonmodal file dialogs, so the public AppDialog lease dispatches to the existing
disposable Shell-host process and its native IFileDialog. No hidden proxy or
substitute Qt file UI is used on Windows. One kill-on-parent-close Job and one
asynchronous QProcess belong to each active picker; stdout is bounded at4 MiB,
stderr is discarded, and no filesystem worker lane waits for the user. Caller
death kills only its owned helper. Linux and explicit nonnative Qt requests use
the same palette-preserving input lease with the existing Qt picker. Native acceptance must
observe the real helper dialog, sibling HWND enabled state and cancellation.

Native selection review: AppDialog::selectPaths owns one active input lease per
requesting window. Windows uses a disposable native Shell helper; Linux and
explicit nonnative requests use a nonmodal QFileDialog. No QWidget disabled
palette is introduced. Completion retires input filtering synchronously before
callback delivery; cancellation or caller destruction retires the picker.
Selected-path storage follows explicit selection demand. No chooser cache,
timer or hidden retained tree is created.
The native host sends a bounded framed result after dialog and COM teardown;
FileShellCommands delivers it immediately and retires the disposable process,
so delayed process shutdown cannot retain the owning window's input lease.
All file, multi-file, save, directory and archive/import/bookmark entry points
use this same owner. Static application-modal getters and per-page constructors
are adversarial-gate errors. Acceptance must test unrelated independent windows
remain operable with the real native helper, plus cancellation/caller retirement.

Transfer receipt review: native Shell copy/move/delete admit canonical root paths
in ancestor-first order. Plain directory descendants are covered, while reparse
points never cover lexical descendants. The existing root index is reused, and
move proofs are captured only for accepted roots. Elevation reconciliation of a
new directory requires source absence, a previously absent target, matching plain
type and preserved write time; file length is additionally checked for files.
Existing collisions cannot use strict metadata fallback. A missing source and
final native success alone do not prove a replacement; the item receipt must
identify the created destination. Cancellation and moved ancestor aliases cannot
use the strict fallback. No recursive pre-copy inventory or content read is
introduced. Log 20261106 shows one accepted receipt plus a stale elevation failure
for two requests; caller-family tests must cover files, folders and selections
containing both ancestors and descendants, not just regular files.

Native completion resource review: presentedOperation owns its existing worker
and progress lifetime. On Windows completion posts one WM_CANCELMODE to the
owned progress HWND before its existing wake notification, so native modal
caption dispatch unwinds without waiting for user release. Regular progress
notifications never cancel dragging. No timer, thread, handle, buffer or retained
state is added. Linux keeps its existing event-pipe wake. The same owner covers
update, version switching and transaction recovery. The owned move probe must
observe runtime relaunch and worker exit before posting any cleanup cancellation.

Preview admission review: TileThumbnails and FileThumbnailCache use the same
entryCostKiB owner for pixels, path and entry overhead. The shared decoded-memory
limit is 16 MiB and clears when the final TileThumbnails owner retires; the independent
encrypted image disk LRU is 128 MiB. The full-capacity regression checks the exact admitted
count and retention of the first visible image, then releases that demand and
admits the final image. No per-view pixel copy or larger cache is introduced.
Evidence: TileThumbnailsTests::visibleBudgetDoesNotThrashWhenCapacityIsExceeded and
lastThumbnailOwnerRetiresTheSharedMemoryLru.

Persistent quality review: FileImageCacheStore checks same-source quality inside
its existing cross-process write transaction. A late smaller reply cannot replace
an authenticated larger preview. Changed source stamps still replace old data;
corrupt envelopes remain repairable. The existing bounded encoded-record reader
is reused without decoding another raster; its temporary compressed bytes retire
inside that serialized transaction. Memory/disk limits and visuals are unchanged.
Evidence: FileThumbnailCacheTests::lateSmallPreviewCannotReplaceAnAlreadyPersistedLargerPreview
and three cold-memory reentries of the real Radiance folder.

Linux native transfer acceptance requires the installed org.xfce.FileManager
provider. Automated desktops give each command a private D-Bus session in the
same mount namespace as its fixtures; they never reuse the user's session bus.
The owned session process group retires after the command, including activated
services. Evidence: test_linux_desktop_environment.py and the three-mode real
FileSynchronizationTests::wheelThenMoveDropPreservesTheScrolledViewport entry.
Radiance folder evidence reports mounted-provider elapsed time separately from
Windows local-storage latency; a responsive GUI is not proof of fast storage.
Old 0.12 fails this stronger contract after successful installation: see
build/launcher-completion-old-red.txt. Shipping branding is included in the fixture
to avoid a Shell executable-icon fallback pinning the executable under replacement.

Offline export options use the existing zero-spacing vertical checkbox-group
pattern; one dialog-owned layout replaces two form rows. There are no extra
widgets, signals or jobs. Geometry acceptance bounds the actual gap, and the
existing four export combinations continue to validate independent opt-in scope.

AppMenu owns embedded command geometry and visibility through QWidgetAction.
Command metadata, submenu anchors, glyphs and signal lifetimes are configured
before admission. Nested content and reorder operations commit one final layout;
native action changes also enter this public owner. No paint suspension, timer,
buffer, cache or worker is added. Only one nesting counter is retained per menu. QAction-scoped mirror
connections retire with their embedded entry; visibility mirrors require live
action membership, so delayed metadata cannot resurrect a detached row. The
existing native action layout owns placement and the menu owns visibility.

Checks: title_menu_contract (including immediate live admission, removal,
reordering, icon/submenu changes at 100/125/150 percent in both themes),
PopupLifetimeTests::nativeMenuOpensBeforeExtensionDiscoveryInEveryView
(multi-selection across all views), popup_lifetime_contract,
single_window_memory_contract and workspace_memory_contract.
Steady-state geometry characterizations passed before this change; they do not
constitute a reproduction of the user's transient screenshot. The additional
transaction protects intermediate publication as well as final geometry.

## Independent folder window merge

| Public owner and invariant | Executable coverage |
| --- | --- |
| WindowFolderTabs transfers one clicked descriptor, or all descriptors in order from blank-title commands, to the owning main session. Current directory, view/filter/history/selection/scroll metadata follow the descriptor. Destination count/byte admission and durable persistence precede source removal. A failed admission retains both sessions. Closing the last/all source tabs retires the ChildWindowHost window. | FolderTabsTests::singlePageIndependentWindowMergesWithoutATabStrip verifies the actual AppMenu caption popup while the only page has no visible tab strip and the main window is hidden with its browser retired. Merge restores that page through the existing prepared-show owner before showing the main window. FolderTabsTests::independentTabsMergeIndividuallyAndAsOneWindow covers individual locked-tab context commands, actual Windows caption right-release routed into AppMenu, caption merge command, multi-tab all transfer, exact order/count, view state, invalid index and window retirement. |
| FramelessWindow owns one weak generic extension QAction and a demand-only AppMenu on both platforms. Native caption right-release and keyboard system-menu entry share this popup. The window agent disables its default system-menu dispatch for this extension. The caption popup contains exactly one merge action, without a separator or standard window commands; the actual-caption test asserts the exact action count. AppMenu owns caption and individual-tab popups and retires them on close. | folder_tabs_contract, title_menu_contract, popup_lifetime_contract, shared_control_lifetimes; single_window_memory_contract and workspace_memory_contract. |

## Native arrangement and delayed title gestures

| Public owner and invariant | Executable coverage |
| --- | --- |
| ExternalShadowController queries IsWindowArranged on supported Windows instead of inferring native snap from a tall window near screen edges. The HWND and QWindow entries agree; the legacy geometry fallback is retained only where the API is unavailable. Actual native arrangement remains excluded, independently of maximized/fullscreen state. | ShadowCacheTests::normalTallWindowNearWorkAreaEdgesKeepsItsShadow failed on old geometry admission and passed with the native query. Read-only installed-process capture found a visible normal HWND, IsWindowArranged=false, and its hidden companion shadow. Existing synthetic work-area placement is explicitly normal, rather than falsely certifying a shell snap. Real shell snap with physical input remains separate acceptance. Painted-size, early contraction, pure move, retirement and memory contracts remain required. |
| Tab bodies, Tab buttons, title command menus and reveal handles share Theme::titleDragThresholdExceeded, retain fractional input until admission, and forward the original press to the existing FramelessWindow::beginTitleCommandMove compensation/native-move owner. | FolderTabsTests::tabDragUsesTheTitleCommandThresholdAndOriginalPressAnchor catches the old Manhattan-threshold divergence at (3,4). TitleMenuTests retains five-logical-pixel and fractional-coordinate contracts. Maximum-restore cursor alignment requires native gesture evidence beyond signal tests. |

| Native caption and delayed Tab/command drags preserve the original visible-title vertical anchor through native maximize-to-normal restore | FramelessWindow owns one scalar anchor; WM_MOVING modifies Y only, preserving native X and dimensions. Release/end/cancel/hide retire it. TitleMenuTests::maximizedNativeAndDeferredMovesKeepTheVisibleTitlePressHeight was red before the common anchor owner and green after, with three press heights and one physical-pixel rounding tolerance. check_interaction_contract.py rejects new components calling startSystemMove or posting native caption movement directly, and rejects private title threshold calculations. Adversarial tests inject each bypass. Real installed-user drag traces remain separate from synthetic protocol coverage. |

User confirmed the newly compiled source window's native restore dragging works after the common anchor fix on 2026-11-08. This is user-entry acceptance, separate from synthetic owned-desktop contracts. Installed pre-fix HWND read-only traces are retained under dev/artifacts/title-drag. The source popup is constrained to exactly one merge action. Windows/Linux final affected acceptance and extracted-package entry receipts must still pass before publishing this source.

## Fractional scale, pending viewport and root composition

| Public owner and invariant | Executable coverage |
| --- | --- |
| PixelPaint owns physical widget-boundary rounding using the child's backing-store phase. TitleTabBar uses that same edge for its open bottom; the demand-only card connection still covers exactly the first physical row. No changed hover radius, extra card intrusion or special-case scale. | FolderTabsTests::activeTabMeetsTheCardAtEveryUiScale covers every integer UI scale 85 through 200 in day and night. The old path failed at 95 percent with DPR 1.25. Run the same actual-widget composite at multiple device DPRs; activeTabConnectionCoversTheWholePhysicalCardEdge retains independent connection raster checks. Existing overflow, close-button, puzzle geometry and lifetimes remain required. |
| FileBrowser retains one expanding viewport layout slot before asynchronous cold/tree restoration admits its view. The live view takes the stretch; retirement restores it even when an active drag delays view deletion. No hidden placeholder view, directory cache or polling. | FieldRasterTests::coldRestorationKeepsTheFooterAtTheBottomBeforeAViewExists checks cold expanded directories before and after admission. file_browser_contract, field_raster_contract, single_window_memory_contract and workspace_memory_contract cover restoration and churn. Actual slow network directory timing is separate from deterministic pending admission. |
| TaskProgress paints the determinate percentage beside its unchanged eight-unit rail; unknown totals have an ellipsis, never a fabricated zero. The update card keeps bytes, speed and ETA without duplicating that percentage. Static capacity rails retain their existing available/total capacity caption. | UpdateUiTests::progressTrackUsesSharedHeightAndRoundedFillAtEveryScale checks day/night rail pixels, visible text, unknown totals and saturated large counts. FeatureControlsTests::dialogProgressUsesTheSharedBarOnlyOnDemand covers the archive dialog's actual shared owner and cancellation retirement. update_presentation_contract and update_ui_contract retain ordinary update flows. |
| CornerClip is the common Windows/Linux final compositor for every root overlay, not only stars. Its mask includes the complete inline-shadow exterior, clears the backing perimeter even at fractional DPR, and restores the original inline shadow. Radius zero with an inset follows the same rule. | FieldRasterTests::rootOverlaysCannotPaintIntoTheInlineShadowExterior compares exact exterior pixels against the same scene without overlays, for solid paint and actual stars, square/rounded bodies, mixed sizes and motion. Native shadow, popup/lifetimes and both measured memory contracts remain required. Linux has inline shadow space; Windows may use the external companion. Neither platform's pass substitutes for the other. |
| Starfield keeps its existing adaptive demand clamp(round(width*height/190),1000,11000), resize reseeding and 140 ms page-exit fade. Finished page transitions must retire scene/form/background-shade state and repaint old pixels. | FieldRasterTests::starfieldPageExitRetiresTheSceneAndItsBackingPixels compares the naturally settled backing store against a complete repaint on two destination pages; application_behavior_contract preserves initial, warp, interrupted and page-exit lifetimes. This does not label the intentional fade as stale pixels or extend it to hide a failure. |

Affected Windows/Linux checks and extracted-package entry must pass on frozen current inputs before this follow-up replaces public 0.12. Owned non-input desktop windows, actual user gestures and preview captures remain separate evidence classes.

The installed-browser entry fixture owns the runtime PID it starts. Its common success/failure cleanup posts the normal UI-thread quit message and waits on that exact process handle before the retail extraction directory is released. This removes the former race where all Shell/IPC/UIA assertions passed but temporary cleanup encountered a still-mapped executable; it adds no product timer, polling loop or forced termination.

Caption-menu construction remains above the standalone window library: FramelessWindow keeps a generic Qt popup factory and weak action/popup; WindowFolderTabs supplies AppMenu construction. The window library must link without frame_ui. The native_window_shell build caught the prior direct AppMenu constructor dependency; folder_tabs_contract now automatically includes this standalone-shell contract so future caption additions cannot silently bypass that boundary.

Continuous scale submission is a separate invariant from settled screenshots.
Theme::setScalePercent owns one synchronous presentation transaction: retain
weak references only to visible roots whose updates were enabled, apply the
existing font/metric subscribers, activate layouts parent-first, then resume
those roots. No timer, event pumping or deferred corrective frame. The old
frame mixed a 36-unit tab with a card top at 40 and had no connection.
FieldRasterTests::wheelScaleKeepsTheTabConnectionInEveryBackingFrame enters
through real Ctrl-wheel dispatch in both themes and samples the real backing
store after final corner composition. scaleTransactionPreservesDisabledRootsAndDestroyedWindows
checks pre-disabled roots, nested repaint and weak retirement. The control gate
permits suspension only inside this bounded scale function or the existing
application presentation owner; adversarial tests still reject asynchronous
view suspension, scope expansion, lost resume and event pumping. Logical hover
and inverse-corner geometry stays unchanged: only the active fill reaches the
common physical edge.

Native mapping also needs fresh admission at the existing presentation owner.
On Windows WM_SHOWWINDOW requests the existing coalesced presentation callback.
If the HWND is visible but Qt is still unexposed, native invalidation supplies
the missing WM_PAINT; QPA observes exposure and the normal full-submit receipt.
Unexposure clears the prior size receipt, allowing a same-size new commit to
reenable its shadow. WindowShellTest::nativeExposureRepublishesShadowWithoutMovingWindow
retains the real SW_HIDE/SW_SHOWNOACTIVATE route, now checking exposure and a
fresh receipt before shadow visibility. Do not enable the shadow from mapping
alone. hostBackgroundDoesNotDependOnChildCoverage constrains the visible root
to client-minus-chrome margins instead of a child's maximum-size geometry.


## Follow-up admission and stable text invariants (2026-11-08)

- TitleTabBar centers a label using its complete immutable text, never the
  currently elided substring. Closing-glyph hover only changes the horizontal
  budget. FolderTabsTests::elisionNeverChangesTheHoveredLabelBaseline checks
  prefix ink bounds at seven scales and thirteen truncation boundaries.
- BrowserHints owns StarSearch completion, persisted only by textEdited with
  the existing single-star query. FileBrowser owns an informational NoticeTip
  anchored to browserSearch, admitted only in a local view containing a starred
  mapped descendant. No directory scanning, copied star lists or worker.
  ApplicationBehaviorTests::starSearchHintRequiresAnEligibleViewAndActualUserInput
  covers empty/eligible views, programmatic restoration, navigation, actual
  input, persistent completion and page reentry.
- Back/forward navigation uses the common prepared-view admission, retaining
  history anchor identity and offset. FieldRasterTest::historyNavigationAdmitsExpandedTreeAndAnchorBeforeItsFirstPaint
  preserves the live view identity and checks expansion and the anchor on actual viewport paints through repeated
  back/forward transitions, rather than a final forced screenshot.
  Rapid successive navigation snapshots each published intent with state(),
  while the independent origin remains solely for failed-navigation rollback.
  FieldRasterTest::rapidNavigationRetainsEveryHistoryIntentAndTheLatestSelection
  checks A/B/C admission, both history directions, final selection and view reuse.
- Rectangular gradient erasure uses the common field sampler at all dirty-span
  origins. preparedTileBackgroundMatchesPerCellErasure initializes appearance
  explicitly and compares both paint orders and fractional DPRs. Preserve the
  source brush colors and independent full-field and rounded day body references,
  with no new pixel cache. Horizontal span increments match Qt truncation while
  retaining the original first physical pixel and per-row mapping; do not round
  both axes onto a different lattice.
- Offline failures clear stale online failure flags; cancellation restores its
  original state, and accepted local work is published before About navigation.
  UpdateClientTest::localImportAfterNetworkFailureKeepsTheLocalOutcome covers
  ready, same-release, invalid portable and cancellation without network calls.
- Context-menu latency evidence includes request-to-preparation, popup request
  and first paint, not only the helper root query. Queued normal selection sync
  must not replace an accepted context while preparation is pending. Offline
  diagnostics separately name foreground queue, installed identity, history,
  source validation and staging. The other-machine five-second menu delay and
  encrypted-import long wait remain pending attribution; partial timing is not
  completion evidence. No publication until affected final gates pass.

## Native drag source versus active-view subscriptions

Update exit stall row: FileOperations starts cancellation at aboutToQuit before
the native owner window retires, including Shell-owned progress/dialog surfaces.
After the ordinary graceful interval, ProcessBarrier may terminate only a
headless process whose PID birth and executable still identify the exact runtime
under the installation being replaced. Visible windows, unrelated installations
and identity changes remain failures. ApplicationBehaviorTests::installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes
covers two ordinary runtimes, one deliberately stalled headless teardown and an
unrelated installation; update handoff, native file operations and extracted
package relaunch remain required.

FileBrowser retires its per-view model subscription scope synchronously before
the existing native drag lease hides and retains an old source widget. A retained
drag source must not continue to run directoryReady, model-reset or structural
callbacks against the replacement active view. Weak originating-view identity
also rejects reentrant callbacks after replacement. No delay or native drag
cancellation is used. FolderTabsTests::folderTabDragPreservesOriginAndUsesDestinationDrop
now covers details, tree and tiles, including directoryReady delivered at source
retirement; the old code crashes in QAbstractScrollArea::viewport, matching the
2026-11-08 installed-process minidump. Require destination drop, source retention,
view retirement, both memory contracts and real browser entry on both platforms.

FileShellCommands admits a validated prepared root into its existing bounded
context cache before full association/catalogue completion. A/B/A supersession
must reuse that exact context immediately without claiming terminal readiness or
admitting commands from B. aPreparedRootSurvivesSupersessionBeforeAssociationsFinish
retains old-red/new-green coverage. This addresses repeated query waits, not a
claim that every cold third-party shell extension is now fast.


### Discovery and pending-package installation identity

UpdateController stores each signed discovery observation with the installed version and release identity in the existing atomic channel cache. Startup restoration and transport-error fallback share the same identity admission; an observation from an earlier installation cannot advertise a same-version older build after offline replacement. Legacy unbound same-version discovery requires a fresh signed response. Pending packages from a replaced source installation retire through ArtifactDownload; exact-installed and ambiguous legacy identity rules remain unchanged. Signature verification remains mandatory and cached availability never claims a successful network check.

Legacy discovery without an acquisition identity is never restored, including a
higher display version. A fresh signed response is saved with the current
installed version and release ID, so a failed first network check cannot restore
the prior installation's NoticeTip. `legacyHigherVersionDiscoveryNeedsFreshEvidence`
is the legacy cache gate.

Evidence: UpdateClientTest::discoveryCannotCrossAnInstallationReplacement (same-version and higher-version observations), legacySameVersionDiscoveryNeedsFreshEvidence, pendingDownloadCannotOutliveItsSourceInstallation, cachedDiscoveryRestoresBeforeButDoesNotReplaceTheSessionNetworkCheck, and existing verified pending restoration/cancellation contracts. Real user installation cache evidence identified a pre-installation channel observation with a different release hash; no user cache was manually deleted.

### 2026-11-09 thumbnail budgets and cache maintenance

FileThumbnailCache owns one 16 MiB decoded LRU shared by all live tile views. It
evicts least-recently-used entries at the bound and clears only when the final
TileThumbnails owner retires. FileImageCacheStore keeps independent encrypted
disk domains: 128 MiB for thumbnails and 4 MiB for icons. The title settings
cache-maintenance dialog measures and clears those domains on the existing worker
pool; it never recursively removes `config/temp`. Offline user-data sizing and
export exclude all of `config/temp`. Evidence: cacheMaintenanceMeasuresAndClearsEachDomainIndependently,
lastThumbnailOwnerRetiresTheSharedMemoryLru and offlineHistoryAndUserDataAreIndependentOptIns.

Large image preview admission is based on decoded demand rather than encoded file
length. The disposable helper reads only a bounded raster tier (maximum 16 MiPixels),
returns source dimensions and byte size, and replaces the prior tier after zoom
demand without retaining a pyramid. The GUI thread only changes transforms and
submits coalesced demand. A 2 GiB sparse encoded-image regression proves that file
length alone neither blocks the expand gesture nor rejects a valid small raster.

Preview-local Ctrl+wheel ownership is inherited through the target widget ancestry,
so text zoom changes only the existing QTextDocument font/layout and image zoom
changes only its transform. Theme scale, floating command geometry and spacing are
unchanged. The preview Surface is an overlay child of the existing outer card rather
than a child clipped to FileBrowser's inset content area. Bottom docking uses the full
card width; right docking uses the card right edge while both retain the browser view
top and footer upper bound. No shadow-offset geometry is synthesized. The pooled Tab close
button opts into ActionButton's emphasized-hover semantic so day and night both have
a visible interaction without changing other command buttons. Evidence:
placeholderAndLoadingUseBodyFontAndPreviewWheelZoom,
imageViewAnchorsZoomPansAndUsesSharedCopyMenu,
imagePreviewUsesBoundedWorkerAndSiblingSelection and dayTabCloseHasAVisibleHoverState.


### Tree disclosure versus asynchronous reveal

A date-sorted reveal racing with native tree disclosure could move a partially visible folder by one or more rows (Windows retained failure: build/disclosure-full-red.txt, expected293/actual188). FileBrowser now promotes the disclosed row into its existing structural anchor, cancels the older reveal intent, restores that anchor on every structure commit, and retains it only until the matching directory success/failure receipt. Loaded expansion/collapse retires through the existing layout queue. New viewport intent, navigation, restoration and view retirement invalidate the transaction. No timer or second anchor snapshot.

FileSynchronizationTests::dateSortedRevealYieldsImmediatelyToTreeDisclosure covers cold/loaded expansion, collapse and a captured stale reveal; history, browser, Tab drag and both measured memory contracts remain required. A passing rerun of the old implementation was retained as timing-race evidence, not accepted as a fix. PSH and CRF compare the same public owner independently.


### Tooltip pointer-fixture fidelity

Native popup DPI checks exposed two obsolete synthetic Enter fixtures: the shared pointer owner correctly refused an Enter that contradicted its newest mouse record. WidgetsContract now establishes the pointer through its existing QWindow event helper before tooltip admission; the entry-only case still dispatches Enter and asserts the public global pointer position. Original delay, appearance and lifetime assertions remain unchanged, and no product pointer guard is relaxed. Native popup DPI CTests are Windows-only; Linux executes widgets_contract. Retained initial failures: build/popup-native-diagnostic.txt; replacing Enter with only Move was insufficient for an untracked QWidget and was not accepted as closure.

The pointer fixture also registers its source through PopupSurface::trackHover before dispatch: standalone native subsets otherwise depended on an unrelated earlier button constructing the lazy public pointer owner. The new coordinate assertion exposed the missing dependency as actual(0,0) versus the source global center. This is fixture setup through the public owner; production hover eligibility and stale-enter guards remain unchanged.

Legacy pending-package follow-up: a verified same-version archive without source identity cannot prove it is newer than an independently installed build. Startup leaves it unadvertised and preserves its file; a fresh signed check can re-establish availability. UpdateClientTest::unboundSameVersionPendingNeedsFreshEvidenceWithoutDeletingTheArchive was red (Ready instead of Idle) before this admission guard, with evidence build/update-legacy-binding-red.txt. Existing known-source retirement and ambiguous missing-installed-identity contracts remain unchanged.


### Selected-document preview (in development; not release accepted)

Acceptance fixture alignment: an unresolved leaf stays non-executable, while a
pending group can navigate its loading submenu as declared by the existing
native snapshot. First-frame tests must compare that snapshot's actual admission
and pending state; global final-ready alone does not describe group readiness.
Retain no-label-reveal, one group identity, no duplicate command and settled-state
assertions. Failed menu inspection must close its owned modal menu through scope
retirement, never strand the fixture until timeout. Night shadow raster bounds
must use the explicitly requested0.24 opacity (day0.10), including stronger night
pixels, rather than silently resetting the requested visual change to satisfy
the previous equal-opacity assertion. Retained first-frozen failures are under
dev/artifacts/preview-followup-first-frozen-20261109.
Footer projection is intentional input forwarding, not general click-through:
FooterOwner asks pointer admission for its real footer, never the transparent
Backdrop used only for painting. Its existing bareAt check and native hit tree
must reject covering sibling controls. The footer regression tests selection
without scrolling and rejects hover/click under an unregistered covering widget
in all three browser modes. Other public pointer callers were audited; none
asks admission for another passive decoration.
When the last owned pointer target or its ancestor hides, the existing footer
observer rechecks the native hit tree immediately. Removing a cover restores
projected hover even without another mouse movement; no new observer or timer.

Thin-surface shadow row: WindowShadowPaint must keep its eight target slices
disjoint at every actual width/height, including animation endpoints; normal
geometry retains the asset mapping. compactShadowsNeverCompositeOverlappingSlices
checks the asset alpha ceiling across scales; build/shadow-thin-red.txt retains
the old 85-percent, one-pixel-body overlap. Fully collapsed previews must retire
their Surface/elevation and restore the underlying browser pixels. A timer or
preview-only shadow suppression does not satisfy this row.
User-requested collapse fade is a separate visual behavior: the same existing
geometry animation drives Surface's public elevation opacity from current extent
to zero; expansion restores it to one. No second animator/timer. The public
SurfaceElevation/SurfaceShadow hold two qreal multipliers, with existing target
retirement unchanged. foldingShadowFadesWithTheExistingGeometryAnimation checks
monotonic intermediate values, both docks and synchronous final retirement.

Text OpenWith row: FileTypes::textContent is shared with the document decoder;
the disposable Shell helper probes at most4096 bytes only for unknown filename
MIME. Actual filename MIME, dotfiles and extensionless text share registered
plain-text editors, IDs/icons/invocation, without a second extension list or GUI
file read. nativeAssociationsFollowTheSelectedTypeMatrix extends the real native
handler intersection to git/unknown/extensionless text. Known binary types and
folders retain their applicability. Existing handler identity merging prevents
duplicate editor entries. Run runtime_policy_contract and document preview
classification on Windows/Linux before publication.

Image adoption/lifetime row: ordinary images reuse the existing disposable
bounded worker decoder; ImageView paints the same retained raster through a
cursor-anchored transform, with public drag cancellation, AppMenu copy and
FileShellCommands default-open. Same-directory model order owns sibling
navigation. Floating lock and bottom close remain present for images; both belong to the non-scrolling Surface and are anchored to viewport coordinates. Private
command actions belong to the movable button, never its old viewport. Require
imagePreviewUsesBoundedWorkerAndSiblingSelection (forced paint, 16 image/text
cycles, both docks, lock/unlock, close), imageViewAnchorsZoomPansAndUsesSharedCopyMenu,
normal main/child entry, mixed-image process-memory churn and existing decoder
contracts on Windows/Linux. The user crash dump and ownership red are retained;
focused success is not release or physical-input acceptance.

Follow-up constraints: FileBrowser::viewChanged publishes completed replacement
once; the existing preview restores geometry and stacking after Tab/history/mode
replacement. Embedded MarkdownView removes its independent card/header/shadow;
one shared Surface remains, with floating top-right lock in both docks and a
bottom-only X immediately to its left. X uses close-action at the existing Tab
75 percent glyph scale and invokes the same fold owner. Both right-dock commands
remain at the browser's right edge. Shared elevation follows ZOrderChange and
retires an empty target's shadow, with the same shared profile in both docks.
User-requested night opacity is 0.24; day remains 0.10. Pixel-toggle comparisons
must prove visible shadow paint for both docks and themes, not just allocation.
Visible panel width/height have no positive minimum; zero-edge release folds and
reopening restores the preceding size. Cancellation restores size; tiny positive
extent remains open. Native editor minimum-size clipping avoids zero-width reflow.
PopupSurface's common pointer admission must reject sibling branches covered by
Qt's actual current hit tree, without requiring new overlay registration.
Regressions: tabViewReplacementKeepsExpandedPreviewAboveEveryMode,
oneSurfaceKeepsSharedShadowFloatingLockAndRightEdgeCommands,
edgeResizeUsesSharedCollapseAndRecoversAfterCancel,
previewOccludesRowHoverInEveryMode and
ordinarySiblingOverlaysRespectNativeStackingWithoutRegistration. Retain failing
Tab stacking/shadow, positive minimum and sibling occlusion captures; run affected
Windows/Linux normal-entry, popup/input, raster, lifecycle and measured memory
gates on frozen inputs before claiming acceptance. No physical-input claim.
Directory selection reuses DocumentPreview's existing two worker lanes, streaming
depth-first names/indentation rather than file bodies or a GUI tree model. The
same 10,000-scalar output cap, one prefix/final pair, generation cancellation and
lock/fold retirement apply. No entry-list/sort cache; at most 128 active directory
iterators, all retired on return/cancel/limit. Links display without following.
directoryPreviewStreamsBoundedHierarchyAndCancels and
directorySelectionFollowsLockAndRetiresOnFold cover nested/hidden/Unicode/wide,
no body reads, prefix cancellation and repeated folder/document selection; normal
main/child entry also exercises folders. Platform links/deep stress remain part
of affected acceptance, not claims inferred from a Windows-only fixture.

Color-only markup follow-up: Writer uses a canonical native color attribute for
a sole explicit color property; mixed styles retain sanitized CSS. One existing
span-state discriminator selects the closing tag for prefix/final delivery, with
no new cache, worker or document. denseColorMarkupPreservesPixelsAndFormatting
checks exact character formats, layout dimensions and viewport pixels against
CSS, alternates benchmark order and enforces a300064-unit stress-fixture ceiling.
Retained old-red: build/document-color-budget-red.txt. Mixed DOCX/ODT transitions
and Unicode/escaped text across85..200 scales have independent checks. Resource,
normal-entry and measured single/mixed-window contracts remain required on both
platforms; see dev/docs/document_preview_performance.md for scoped measurements.

QName CPU follow-up: DocumentXmlStream converts only the local UTF8 name instead
of decoding and discarding every namespace prefix. No cache, worker, traversal
limit or formatting behavior changes. namespaceExpansionPreservesTextWithoutRetainingUri
compares canonical and32772-byte namespaces across three imports with identical
text/output; inherited color, malformed/DTD, long-text and lifecycle gates remain
mandatory. Authored measurements and rejected higher-work layout experiments are
recorded in dev/docs/document_preview_performance.md. Background Qt document
preparation was evaluated but is not present in the production implementation.

Stress follow-up: DocumentPreviewTests::stressSeparatesImportLayoutAndPaint
separates parser, visible editor construction, forced document layout and paint
for long text, Markdown, 10,000 alternating color runs, 10,000 paragraphs, wide
tables and empty table rows. The paragraph fixture was rejected before the
Writer stopped emitting empty style spans (build/document-stress-baseline.txt).
No limit was raised and paragraph formatting is unchanged. Concurrent burst
coverage submits 4,800 replacements across 24 consumers, admits only each final
generation and requires complete retirement. Real-host churn repeats 60 times
with same-state process memory samples every ten retirements. This evidence
does not certify full Office fidelity or an all-features performance maximum.

FileDocumentPreview is the single FileBrowser overlay owner for main and independent local-file windows. Bottom/right placement, shared ActionButton commands, boundary drag, unlocked selection following and path locking share one lifecycle. Collapsed or hidden consumers retain no editor/document or queued read. DocumentPreview owns two expiring worker lanes, generation cancellation and bounded prefix decoding. WrapLayout provides an opt-in centered reservation without changing other footer controls.

DocumentPreviewTests covers extension-independent text, Markdown, Unicode boundaries, GB18030, inherited DOCX/ODT colors and emphasis, long XML text, equivalent repeated runs, malformed/DTD rejection, first-prefix delivery, cancellation, placement/resize/DPI, lock and main/child churn. Retained red: build/document-preview-stream.txt (whole XML text node delayed first prefix); build/document-runs-red.txt (legal formatted runs rejected by token quota). SAX delivery and byte/depth limits repair the public parser. document_preview_real_entry_contract, file browser, field raster, shared lifetime and both measured memory contracts are mandatory dependencies, with affected Windows and Linux acceptance still required.

Inherited paragraph formatting: denseColorMarkupPreservesPixelsAndFormatting and
paragraphInheritancePreservesBackgroundAndOverrides cover Word defaults,
DOCX/ODT paragraph changes, explicit background/decoration and exact native CSS
formats/pixels. build/document-inheritance-red.txt retains the original default-
font budget rejection; no byte quota was raised. realHostsPreviewChurnAndRetirement
alternates Markdown/DOCX over 60 cycles and mixed-size concurrent windows, with
final-content waits and retired object/job/memory samples. Both platform gates
and normal entry remain required; fixture success alone is not full acceptance.

Transparent background: the shared Office parser preserves transparent color
instead of discarding alpha and emitting black. The parameterized ODT/DOCX
transparentOfficeBackgroundDoesNotBecomeBlack checks transparent and genuinely
black runs. Windows and Linux focused tests, normal-entry and memory contracts
passed on frozen source 18e88c05a4dc3fd1b1a647ed759ad0068b6fb2cff05ec442594fa45a4dba3b3e;
the reported original document and current later changes still need acceptance.

Retained original failure: inherited-font mixed-format Windows churn timed out in
right collapse; Linux passed. The retained first inheritance report is failed,
not release evidence. Per-phase real-host diagnostics and
narrowViewportCollapseMeasuresLayoutSeparately isolate narrow viewport reflow;
the latter compares stable child clipping and restores identical pixels.

Stable reveal repair: the existing FileDocumentPreview native layout is driven
at the expanded destination while its existing animated Surface clips content;
automatic native layout resumes at the expanded endpoint. No extra editor,
widget, image, timer or worker. revealKeepsViewportStableAndInterruptedCollapseRetires
covers both placements, fractional scale, viewport/pixel restoration, rapid
reversal, hide/reentry and resize-interrupted collapse retirement. Normal entry
also exercises child right collapse interrupted by resize, followed by reentry.
Existing 60-cycle mixed-format main/child, DPI/footer, parser, raster, lifecycle
and measured single/workspace memory gates remain mandatory on both platforms;
there is no raised timeout or weakened memory admission.

Capability boundary: current Office support is bounded DOCX/ODT flow text with explicit formatting and basic tables; full Word pagination, theme-font/color resolution, numbering and binary DOC are not accepted. Binary DOC requires an approved lightweight parser and remains pending. No release/upload or parity claim is authorized by this row.

Preview screenshot follow-up: Linux inline-shadow windows exposed a shared Toast anchor outside the visible window body. AppToast now subtracts the public FramelessWindow::shadowInset before applying its normal margins and stacking; Windows, ordinary widgets and maximized/fullscreen windows retain their existing zero-inset path. ControlLifetimeTest::toastPlacementExcludesInlineWindowShadow covers scales and resize. Retained native Linux red: build/document-toast-linux-red.txt. This repairs the common owner for all notifications, without a preview-specific offset or another clipping layer.

Shell menu cold-entry repair: FileShellCommands replaces obsolete queued context
work per owner and admits the newest selection without waiting for a cancelled
helper to retire. Global command catalogue discovery has an independent,
lower-priority demand on the same three worker lanes and publishes registered
metadata before context prototypes. Context cache records cannot roll catalogue
state backward. FileShellPipelineTests covers blocked obsolete retirement, a
1000-selection burst, early cold catalogue publication and cross-owner cache
reentry. Slow helper diagnostics retain request identity and phase timing;
routine selection changes do not emit one log line each. Item menu, panoramic
configuration, cancellation, retry, normal entry and measured main/helper
memory remain required on both platforms.

Visible path spelling repair: FileLocations normalizes a Windows drive designator
to uppercase before browser state is published. Identity remains case-folded,
and directory enumeration still supplies actual component spelling. This removes
the restore/wake first frame that displayed c:/ before a loaded receipt changed
it to C:/. FolderTabsTests constrains localAddress and browserLocation before
directory loading, plus existing history, wake, Tab and path-bar contracts.

Tab close geometry repair: TitleTabBar anchors its pooled close action to the
same right inset for short and long labels. Label padding and preferred Tab width
remain unchanged, and hover still changes only available text width. The active
Tab measures from its body edge; an inactive Tab measures from its inset hover
surface. FolderTabsTests covers short Chinese/ASCII labels, stable geometry,
uncovered label pixels and baseline invariance across 85..200 percent scales.

Native artwork alpha repair: NativeBitmapImage is the sole bounded conversion
owner for Shell HBITMAP artwork used by file instances, menus and helper
thumbnails. Synthetic PARGB coverage preserves transparent pixels and opaque
black ink; actual DLL and shortcut tests reject a gained black canvas. The icon
cache format stamp advances so old opaque entries retire normally. Existing
4 MiB cache, two artwork workers, menu limits and helper raster limits are
unchanged; Windows actual artwork, both-platform fallbacks and measured memory
remain required.

Day foundation contrast repair: the default day background foundation is darker
while the authored multicolor field, card material and brightness control remain
in place. FieldRasterTests requires the field to retain spatial color variation
and keeps the card/background luminance step within a clean bounded range.
Appearance, field raster, ordinary pages/popups and actual entry captures remain
required across day brightness values and UI scales; night values are unchanged.

Preview control follow-up: MarkdownView applies its existing 14 px document font
to the widget as well, so the empty/loading placeholder cannot inherit the 18 px
application font. FileDocumentPreview keeps its pooled close ActionButton visible
to the left of the lock in bottom and right placements. Its one Surface uses the
shared elevation owner with a 2.2 night-only strength scalar; day remains 1.0 and
collapse still fades the same shadow by visible extent. DocumentPreviewTests
cover font identity, button order/visibility, both placements, themes, 85..200
percent scales, collapse, hide/reentry and shared shadow lifetime. Normal entry
and measured single/workspace memory remain required on both platforms. The
preview opts into MarkdownView Ctrl-wheel text zoom (-5..12 steps); ordinary
wheel remains scrolling. Qt's native text zoom recalculates rich-text font sizes,
and UI scale removes/reapplies independent steps to avoid compounding. PointerInput
marks both the bound scroll area and its viewport as the one local Ctrl-wheel owner,
so Theme yields either real Qt delivery path while retaining global interface scaling
everywhere else. The two bounded
values and PointerInput filter retire with the preview content. New main and
independent-window controllers default to the right placement; the existing
placement command still switches either live controller to the bottom. Only the
main window persists that choice through RuntimePaths after Show has resolved
window ownership; independent windows never consume the main-window preference.
FileDocumentPreview may reparent its two placement commands to the outer Surface
after FilesPage completes construction; both commands are guarded pointers and
retire synchronously with that one controller. The mixed main/child churn regression
requires the child Surface, controller and reparented command to retire together.
ImageView paints source dimensions and encoded size as a transparent 11 px overlay
with an 8 design-unit inset and a one-pixel text shadow; it adds no metadata card,
background raster or retained text widget. The pixel regression compares the corner
against an empty ImageView so background ownership cannot masquerade as an overlay.

Desktop follow-up: ProcessStatsBackend reports a GPU value only when a valid
GPU Engine instance belongs to this process. Other processes' valid samples do
not turn missing local evidence into 0%; an actually matched idle instance may
still be 0%. GpuCounterTests covers readiness and retirement. PointerInput uses
angle delta when both wheel channels are present and accumulated pixel delta
for pixel-only devices; DocumentPreviewTests covers both paths and native
QWindow delivery without changing interface scale or control geometry. The
directory model applies the authoritative spelling in its native receipt to
the cached node and descendants, so browser state, Tab titles and address bar
share one case-preserving source. FolderTabsTests covers root and child path
correction. These edits add no cache, worker, timer or persistent resource;
affected browser, Tab, preview, title and memory contracts remain required.
Directory refresh completion is queued behind the shared projection admission
signal, so a success receipt can only reach the browser after the completed
rows are visible to its views. FileSynchronizationTests covers a changed
directory and rejects the former model-ready/view-empty ordering.
Cold tree follow-up: LocalFiles carries the terminal receipt past provisional
row retirement; FileBrowser uses it in both saved-branch admission paths.
Confirmed local deletion can retire expansion intent; ambiguous failures end
only this restoration's wait. Surviving branches and the saved viewport still
commit together. Toolbar refresh success waits for that commit, scoped to the
current presentation. FolderTabRecoveryTests::coldTreeDoesNotPaintPartialReceipts
covers delayed successful admission, the deleted parent/child case, and a late
receipt after switching presentations. Replay against installed user data is separate.
The targeted toolbar, tree first-frame and history-anchor checks passed on
Windows private desktop and input-isolated Linux (Windows-only shortcut artwork
cases skipped on Linux). Both platforms passed the single-window and workspace
memory contracts. The broader Windows runs are not green: they include failures
in tab recovery, tab interaction and file synchronization, and the aggregate
build is blocked by the WindowShellTests icon linkage.
The pre-fix Linux baseline also reproduces branch cancellation, directory
removal and page-reentry failures seen in the broader Windows runs. The
snapshot anchor case passes on Linux before and after the fix; the Windows
snapshot anchor failure still needs a same-platform baseline comparison.
Running the new toolbar probe against the pre-fix Linux code reproduced
repeated reads of the missing descendant and a visible success toast while
the tree was still waiting. The same probe passes after the fix.
Restored browser and persisted Tab state canonicalize their full path graph
before first publication, and directory completion emits the authoritative
cached spelling. This keeps drive-letter and component casing stable across
window creation, activation, history and Tab switches; FolderTabsTests covers
the pre-load state and completion signal.

Consecutive binary choices in shared dialogs use AppDialog::optionGroup: zero
contents margins and zero extra inter-row spacing, while each public CheckBox retains
its own control height. Cache maintenance and offline export share this owner instead
of defining page-specific checkbox gaps.

Windows shadow activation follow-up: geometry and raster synchronization remain
suspended until a Widgets backing-store frame commits, but Z-order synchronization
is now independent. WM_ACTIVATE/WM_NCACTIVATE and target WM_WINDOWPOSCHANGED with
a real Z-order change restack the already committed helper immediately below its
target without repainting, resizing or changing cached ownership. ShadowCacheTests
places an independent top-level peer between a suspended shadow and its target,
then promotes the target and requires exact target/shadow adjacency with unchanged
bitmap capacity and committed bounds. Main/child, pinned, move/resize,
minimize/restore and cross-process foreground activation remain required Windows
acceptance rows; Linux shadow policy is unchanged.

Filesystem read-failure follow-up: FileDirectoryModel remains the single commit
boundary for list, tree disclosure, refresh, navigation, history, Tab and restore
directory receipts. A successful empty receipt is the only state presented as an
empty folder. Any failed receipt preserves the last committed children and emits
the existing directoryReadFailed signal; FileBrowser routes that signal once into
the bounded per-window AppToast stack. Manual refresh owns only success feedback,
so the same failure cannot produce a second Toast. FileLocations classifies UNC,
mapped-drive, missing and other failures lexically without reopening a disconnected
provider on the GUI thread. DocumentPreview adds one receipt boolean identifying
source unavailability in its existing bounded result. It commits only successful
replacement content: failure before first content shows the classified message,
while failure after a successful preview preserves the current text/image and
shows the same Toast. No cache, worker, timer, retry or hidden model is added.
FileBrowserTests and DocumentPreviewTests cover shared failure presentation,
repeat aggregation, missing-source classification and retained preview content;
affected synchronization, browser, preview, Toast and memory contracts remain
required on Windows and Linux.

Eight-window memory acceptance follow-up: workspace_memory_contract now keeps
one main window plus seven mixed-size ChildWindowHost browsers live. Each child
enters the normal EXR Tiles path, moves to a distinct viewport and waits for its
visible previews before the peak checkpoint. The existing external 20 ms sampler
measures simultaneous main/helper private residency and commit while the host
records cache, backing, widgets, watchers and jobs. Child closure, last-owner
retirement and natural idle remain explicit checkpoints. A diagnostic 2..16
window override must report its count and cannot replace the required eight;
single_window_memory_contract remains independent.

Tile zoom follow-up (2026-11-10): reflow previously reset active demand before
the next viewport paint, shrinking the shared LRU to its idle floor and evicting
visible images. It also charged a smaller requested side while retaining the
larger raster. The thumbnail owner now charges the actual raster bytes and keeps
each view's previous demand through reflow; the first paint admits the complete
visible set before retiring that transition. Current and transition charges use
the larger value per view and sum across windows under the existing 16 MiB cap.
TileThumbnailsTests::zoomSliderKeepsMultipleDecodedTilesVisibleAtEveryFrame
checks the slider path and rendered pixels with more decoded data than the idle
budget; reflowKeepsOtherWindowsVisibleDemandWithinTheSharedBudget covers two
owners. The initial Linux red frame showed fallback icons among decoded images;
the user's source-entry report still requires retest on the final build.

Multi-tab memory/performance follow-up (2026-11-10): the normal application
workload now retains image, EXR and tree tabs, performs 36 real activations,
waits for visible previews and closes back to one tab before the existing
eight-window phase. It records activation, restoration and preview-ready time
separately plus widget, watcher, cache, job and process-memory checkpoints.
Windows retained evidence under dev/artifacts/memory-multitab-20261110 shows
metadata-only inactive tabs (about 95-96 widgets and two watch paths), but also
keeps unresolved limits explicit: pre-parallel full-ready p95 was 321 ms for
images and 256 ms for EXR; bounded cached decode reduced the latest single-run
figures to 190 ms and 177 ms while activation p95 stayed 10 ms and 6 ms. The
final eight-window process-tree sampling passed the application workload but
peaked at 60.30 MiB private resident (63,234,048 bytes), with
tabs-retired checkpoints of 46.72 and 36.14 MiB and a 31.65 MiB natural-idle
checkpoint. Its 36 switches kept activation at 4-20 ms; full preview-ready
remained 61-221 ms for image/EXR tabs while tree tabs were 11-20 ms. Therefore
metadata-only inactive tabs and responsive activation are accepted, but the
strict 60 MiB workspace peak and 50 ms full-ready targets remain red.

Linux cold `/mnt/c` evidence identified the last missing item as a large
streaming Radiance HDR, rather than EXR. The scheduler now permits two large
Radiance decoders while large EXR remains single-item/single-decoder. A single
Linux eight-window run completed at 62,205,952 bytes (59.32 MiB) aggregate
Private_Dirty; this is one sample, not repeatable cross-platform acceptance.
Linux USS separately includes private clean file-backed pages and was higher.
The fixed five-second helper deadline is now an input-bounded 5-15 second
contract, and a view-owned bounded negative result prevents pixel-LRU pressure
from creating retry loops. Radiance cache reentry has intermittently performed
one extra source decode and remains under investigation.

Thumbnail memory-budget follow-up: FileThumbnailCache owns one process-wide
640 KiB passively retained decoded-preview LRU, enough for two 256px previews;
one already-decoded reusable entry may raise the passive limit only to its exact
charge and never beyond the prior 2176 KiB ceiling
or several 128px previews including charged metadata. Larger inactive rasters
are recovered from the existing encrypted disk cache. Unverified cold-process
presentation temporarily retains a 9 MiB first-paint budget for 32 256px
rasters plus charged keys and validation metadata.
Current visible demand plus one process-wide2MiB next-row handoff reserve
expands that same LRU through the historical 8 MiB budget only to the existing
16 MiB TileThumbnails visible-set/decode bound; viewport
replacement and owner retirement synchronously return it toward2 MiB. This
removes previews left solely by retired child windows while the encrypted disk
cache preserves source-decode-free reentry.
Verified and retained disk preloads both register their exact selected key and
pixel charge against the FileBrowser owner. Concurrent preparation leases share
the16 MiB process cap and retire only after the same preparation generation's
first actual viewport paint returns, or synchronously at browser destruction;
visible TileThumbnails demand then owns the capacity. The full-cache first-paint
and EXR anchored-row restart contracts
guard this handoff.
Eviction tests assert the cache owner's dynamic bound independently from admission.
The 128 MiB disk cache and exact preview pixels, validation, cancellation and
last-workspace retirement behavior are unchanged.

Presentation-lease follow-up (2026-11-14): the 9 MiB first-paint floor is now
owned by explicit per-browser key leases, not a process-global sticky boolean.
Successful and failed directory verification both downgrade retained pixels to
`NeedsVerification`; owner completion/destruction restores the passive 640 KiB
floor or the exact charge of one reusable entry capped by the prior 2176 KiB ceiling
floor when no other window owns the same key. Directory retirement also removes
lease keys whose pixels were already evicted by QCache, so LRU pressure cannot
leave an invisible tab holding the presentation floor. Concurrent-window leases
remain isolated. `retainedPresentationFloorFollowsLiveOwners` and
`directoryVerificationRetiresOnlyItsPresentationLease` cover owner isolation,
LRU eviction and final-floor restoration; the complete
`tile_thumbnails_contract` passes on Windows. Single-window and workspace
process-memory contracts remain required on the final stable shared input.

Different source keys retain independent proof and invalidation, while an
entry-time SHA-256 digest plus exact dimensions/format/DPR/color-space/pixel
comparison lets still-live equal entries share QImage storage. The non-owning
index is bounded to 64 digest-to-identity rows and cannot retain an evicted
raster. The user stress corpus intentionally has 128 hard-linked paths over
four contents, so process memory evidence must distinguish logical LRU charges
from physically shared pixels.

Current measured memory evidence (2026-11-10): earlier Windows eight-window runs
peaked at56.82MiB and58.65MiB private resident; the final multi-tab-inclusive
run peaked at60.30MiB and therefore does not meet the repeated <=60MiB target.
The current normal single-window run settled at26.70MiB, so <20MiB is not
accepted. On Linux, replacing the EXR whole-file mapping with the
decode-owned1MiB read window reduced the native helper from about80.65MiB USS
to about3.3MiB and completed the ext4 workload, but the eight-window process
tree still peaked at87.85MiB USS. The peak was the main process alone after
the seven exposed child windows had created their native backing surfaces.
Allocator controls were rejected: arena-max2 reached86.13MiB, a128KiB mmap
threshold reached83.32MiB, and a16KiB threshold regressed to87.70MiB. These
experiments changed no product setting. The Linux <=60MiB eight-exposed-window
target remains red; changing window visibility, surface retention or geometry
would change visible behavior and requires explicit authorization.

Cold tab and system artwork follow-up (2026-11-11): the earlier inactive-tab
paint probe skipped zero-row viewport paints, so it could not detect an empty
frame. It now records zero-row paints and compares path identities using the
platform's identity rules; list, tree and tiles must preserve the saved anchor
through every submitted frame. WindowFolderTabs stores bounded encoded first
screens through the existing startup snapshot and RuntimePaths owners. Cached
system artwork shares a stable per-item identity across metadata versions,
keeps the prior image during revalidation, and preloads within the same 4 MiB
budget without reducing the saved source dimensions. Per-item version-change,
cached first paint, actual shortcut artwork, cold tab and resource checks must
all pass on their applicable platforms; these changes require current-tree
acceptance and real user-entry evidence before release.

Additional entry coverage (2026-11-11): independent ChildWindowHost windows
remain host-owned for closing and reuse, while their native stacking relationship
is independent; generic FramelessWindow parent/child hierarchy contracts remain
separate. FeatureControlsTests::independentChildDoesNotJoinOwnerActivationGroup
checks the native owner and intervening-window order. The address-book popup's
copy and paste commands share its existing ActionButton and WrapLayout owners;
PopupLifetimeTests::addressFavoritesReuseTheBookmarkMenuAndKeepTheirOwnCollection
checks placement and clipboard content. MarkdownView claims text copy/select-all
shortcut overrides while focused; DocumentPreviewTests::focusedPreviewCopyDoesNotInvokeFileCopy
checks both preview text copy and file-list copy. Platform and real-entry
acceptance remain required for these changes.

Directory synchronization isolation (2026-11-11): a held directory admission
previously serialized all refreshes and delayed an unrelated successful local
deletion. The shared LocalFiles scheduler now admits bounded local and network
refreshes separately, reserves foreground capacity in each lane, and ties file
operation reconciliation to its affected directories. Native operation feedback
is published immediately from the operation receipt; directory reconciliation
keeps its own foreground priority and converges asynchronously, so an unavailable
path can delay neither a successful Toast nor an unrelated view.
FileSynchronizationTests::slowBranchCannotBlockAnotherDirectoryOrItsFileOperation
and ::unreachableNetworkAdmissionCannotBlockLocalDeletion cover held branches,
multiple blocked requests, scoped versus global synchronization, and real
temporary-file deletion; retiring, renaming, refresh coalescing, mixed-window
memory and native file-operation contracts remain required. The supplied log's
slow `list` records refer to native context-menu queries, not proof of a slow
directory enumeration; their separate helper cleanup remains a diagnostic item.

The shared watcher separates local and network registration and Windows native
brokers while keeping a single process-wide native-root limit. The mutation
owner reserves one local and two network workers, includes input paths in lane
and conflict selection, and serializes overlapping scopes in admission order.
FileSynchronizationTests::stalledNetworkWatcherCannotBlockLocalChangesOrMutationAdmission
and ::stalledNetworkMutationsCannotBlockLocalOrReorderConflicts cover both
isolation and order. Reloads of the same directory cannot replace an active
receipt; a confirmed vanished child schedules reconciliation of its loaded
parent so an older parent enumeration cannot preserve stale rows. The existing
deletingExpandedDirectoryRetiresItsWatchWithoutReadFailure and
externalChangesRetireEveryVisibleRowAndItsMetadata cases cover that race.
Both platforms, process memory and real unavailable-network entry remain
separate acceptance requirements for this batch.

Unavailable-path isolation (2026-11-20): no drive letter, UNC spelling or
network-only predicate owns the error semantics. Missing local directories and
terminal mapped/remote provider failures enter the same unavailable transition:
the watcher is suspended, the cached frame remains authoritative and retries
require a new explicit generation. Foreground and speculative reads of the same
path use distinct coalescing identities, so promotion never subscribes to an
older blocked speculative worker. A retained tab verifies only its root first;
saved expanded descendants are admitted after root success and are not fanned
out on failure. File operation feedback and reconciliation are separate public
receipts. Tests must cover local removal, mapped/UNC failure, a held speculative
request followed by foreground activation, and normal file mutation while an
unrelated root is unavailable. Concrete path literals and timer retries are
forbidden acceptance substitutes.

Folder-tab identity is unique by `LocalFiles::pathIdentity` for one or many
tabs, including asynchronous recovery imports and duplicates within one recovery
record. A reused tree replaces its expansion state only inside the prepared-view
commit with expansion animation disabled; the outgoing tab may never paint a
collapsed intermediate frame. The single-tab duplicate-open and live-tree
per-frame regressions remain mandatory with folder-tab cache and memory contracts.

The shared folder-tab menu owns lock, independent-window detachment, closing other
tabs and the persisted middle-button versus cross-button close choice. It is
reached from either a tab or caption in both main and independent windows;
the independent-window merge action remains available. The tab bar no longer
allocates a lock button. Middle close requires press and release on the same
unchanged tab; the default middle mode hides the pooled cross button. The
FolderTabsTests common menu, merge, geometry, drag, lifetime and visual cases,
native caption routing, startup and both measured memory contracts remain
required on affected platforms.

Tab hover uses the shared title-bar pointer stream while retaining its own
enter/leave state; stale positions and subsequent relayout cannot resurrect a
hover after exit. FolderTabsTests::tabHoverCannotReappearAfterLeavingTheWindow
covers exit, stale pointer reconciliation, relayout and re-entry, together with
the existing native-interaction and popup-occlusion tests.

Preview host hide no longer synchronously destroys the overlay sibling during
the enclosing QWidget hide traversal. Its sole hidden surface is retired by Qt
after dispatch, with immediate reentry waiting for that retirement. The
DocumentPreviewTests::hidingAHostRetiresTheSiblingPreviewAfterHideDispatch
case verifies the old synchronous behavior fails, destruction completes and
the preview reopens. The earlier access violation had unsymbolized application
frames, so this fixes a proven unsafe lifetime path but does not by itself
prove it caused that historical crash.

The same sibling-retirement rule belongs to the shared SurfaceElevation and
file footer backdrop owners: parent hide defers deletion during child traversal,
while direct child hide with a visible parent still retires immediately. Each
owner admits at most one active or deferred sibling. FeatureControlsTests covers
parent hide and immediate reentry for both, and the existing appearance and
footer projection contracts retain direct-hide and raster coverage.

Thumbnail preparation now carries the authenticated disk index's quality and
source stamp to the shared memory-cache owner. It skips a disk read only when
the same source version is already in memory at equal or better quality; a
newer version, a better disk raster or an unverified source retains the old
read/validation path. The existing quality upgrade and cache budgets remain.
HostAcceptance retains its original readyMs and also reports the earliest
observed ready time sampled by its existing 10 ms heartbeat; the latter is an
upper-bound observation, not a replacement for the historical 50 ms-polling
metric or a claim that full-resolution upgrades have completed.

For a visible browser restoring a retained tab, its existing local/network
directory worker can start before the first retained frame. LocalFiles defers
the one root receipt until that frame has been submitted; navigation replacement
and hiding release it through the same generation-guarded owner. Cold hidden
startup is unchanged. FolderTabsTests::directoryReceiptCanWaitForTheRetainedFirstFrame
and FieldRasterTests::inactiveTabsRestoreBeforeTheirFirstSubmittedRows constrain
admission, first-frame rows and artwork, and the existing directory, lifecycle,
startup-speed and measured memory contracts remain mandatory.

Superseded by the user's 2026-11-15 geometry request: no corner field cover or
caption mask. TitleTabBar's common layout origin follows the bound Surface's
left rounded-corner tangent. Weak ancestor geometry observers update drawing,
hit testing and the ordinary one-row seam during sidebar expansion, collapse
and manual resizing, without waiting for hover. The screenshot is illustrative;
the inset derives from the existing Surface corner radius, not copied pixels.
FolderTabsTests::firstTabMeetsExpandedSidebarCard checks repeated compact and
120/180/240/300-design-pixel widths, both themes and scales, stable geometry
before hover, and untouched card/sidebar content below the one-row seam.
When the strip scrolls, its common visible and interactive left boundary is the
greater of the card tangent and the first tab's corner-radius clearance; the overflow connection regression
checks the protected region and tooltip hit testing across device scales.

JPEG thumbnail decoding can reuse the existing bounded mapped raster for Qt's
one-eighth RGB32 intermediate when it covers the requested output. Other JPEG
formats, larger requested outputs and failed mappings retain the ordinary Qt
reader. ImageDecodeTests::jpegScaledRasterKeepsQtPixelsAndRetires covers
even and odd sizes, EXIF orientation, output pixels, metadata and mapped-buffer retirement;
thumbnail, cache and measured single/workspace memory contracts remain required.

Shared directory and volume requests release each subscriber's owner-destruction
connection after completion or abandonment. FileShellPipelineTests covers
repeated completion with cancelled subscribers and replacement after the last
owner retires; file synchronization and memory contracts remain required.
FileShellPipelineTests::cancelledSharedDirectoryReadCannotCaptureItsReplacement
also covers a cancelled subscriber whose owner stays alive when a new request for
the same path arrives; no stale worker may capture the replacement.
FileSynchronizationTests::renameBetweenReloadAdmissionAndCompletionRetiresTheMovedRequest
forces a parent rename between the directory-loaded signal and the queued refresh
completion. The active generation follows the rebased path, retires, and permits
the next refresh; the existing rename-and-watch matrix remains required.

EXR demand discovery follow-up (2026-11-12): sparse chunk metadata reads use
exact reads on a window miss, retaining the same decode-owned 1 MiB window and
all existing cancellation and output ownership. Real 4K and 8K sample read traces
and identical output hashes are retained in dev/artifacts; EXR format, tile and
process-memory contracts remain required on both platforms.

| Folder-tab route | Shared owner and regression evidence |
|---|---|
| Bookmark, address and file-item middle-click activate a new folder tab only after directory and artwork admission | FileBrowser prepares the row-free target State through LocalFiles and the existing icon/thumbnail owners; WindowFolderTabs consumes one synchronous commit receipt. FieldRasterTests::bookmarkMiddleClickDoesNotSubmitAnEmptyBrowserFrame covers every submitted target/browser frame in details, tree and tiles modes. FolderTabsTests::bookmarkAndAddressMiddleClicksUseTheSameTabAdmission, middleFolderOpenUsesOneBrowserInEveryView and repeatedNewTabRequestsShareOnePreparedAdmission cover all entry routes, one browser instance and duplicate in-flight requests. |
| A repeated middle click on a folder remains a valid press when Qt sends a double-click event | FolderTabsTests::middleDoubleClickPressStillOpensFolderInEveryView covers details, tree and tiles; release must still hit the same surviving folder. |
| Single middle clicks retain reentrant preparation demand and never reorder a previously selected bookmark | FolderTabsTests::nestedTabPreparationKeepsItsDemandUntilCompletion; bookmarkAndAddressMiddleClicksUseTheSameTabAdmission exercises a middle-button move with another row selected. |
| Bookmark path copy uses the shared path formatter and success toast | PopupLifetimeTests::bookmarkContextCopiesPathAndShowsToast |
## Independent file-mutation admission (2026-11-13)

FileOperations preserves strict ordering for overlapping write/write and
write/read source/destination scopes, while read/read work and unrelated local
and network mutations may use the existing
three-worker process budget concurrently, with at most two jobs in either lane.
An interactive native delete can therefore no longer hold unrelated archive,
copy, move or creation work at zero progress. No resident worker or new thread
is added; the existing demand workers still expire after one second. Static
mutation-admission gates, native file operations, archive operations and
filesystem synchronization are required before publication.
FileOperationHistoryTests::unrelatedMutationsRunTogetherWhileOverlappingWritesWait
proves both sides of the matrix without timing a real disk. The prepared and
direct paths both count started work against the same budget;
FileOperationHistoryTests::preparedMutationsRespectRunningLaneAndConflictOrder
checks a delayed preparation against two direct operations and a conflicting
queued operation. Cross-platform execution remains required.

## Windows inactive input, shell identity and shadow lifecycle (2026-11-13)

Inactive file-item presses are owned by one FileDragSource activation session.
WM_MOUSEACTIVATE defers activation until an ordinary click releases; a native
drag keeps the previous foreground window through movement, capture release and
passive tooltip display. The session must never mutate the application HWND to
WS_EX_NOACTIVATE. FolderTabsTests::inactiveFileDragDefersNativeActivation covers
details, tree and tile views, click release, drag release and passive tooltip
reentry.

ApplicationIdentity owns one large and one small HICON per live HWND. Surface
retirement clears the native icon slots and destroys only that HWND's handles;
another live or subsequent window never observes a destroyed shared handle.
Identity-owned shortcuts with no arguments migrate to a relocated launcher only
when the old target no longer exists; live installed/portable copies and foreign
target conflicts remain untouched. DesktopShortcutTests covers
stable reapplication, explicit retirement/recreation and relocated launchers.

The native shadow helper is excluded from the taskbar through the shared Windows
platform owner. Minimize follows the system client-animation setting and uses
the established window transition duration; disabled animation and maximize
retain immediate retirement. tst_external_shadow_fade covers the duration and
ApplicationBehaviorTests covers taskbar/tray restoration. Linux shadow policy is
unchanged and Windows visual desktop acceptance remains separate.

File selection accepts a complete framed helper request before pipe EOF, and
continues to accept legacy EOF requests. FileShellPipelineTests covers a held-open
writer; this does not by itself establish the cause of a historical stall.
FolderTabsTests exercises direct and gap-first cross-window drag entry with copy
and move, while actual Windows OLE gesture acceptance remains separate.
DocumentPreview admits names already classified by the shared FileTypes rules
without waiting for a separate MIME request; unknown types still use the shared
classifier and known images retain their image path. DocumentPreviewTests covers
pending classification, cancellation across consumers and representative text,
source and Office files. This does not prove isolation from filesystem calls
that remain blocked inside the existing preview workers.
The Linux desktop acceptance also runs verify_linux_native_tab_drag.py on its
owned input-isolated Xephyr. It starts a real drag from a file row, verifies
that releasing over the source tab leaves the file in place, then enters that
same tab and releases over a destination tab, checking the actual moved file.
The fixture records the hit directory and event trace; a drag that never enters
the tab bar cannot satisfy the test. This does not establish Windows OLE input.

The frameless owner retains the native shadow through suspension so the shared
controller can run the system-enabled minimize fade. Exit retires the shadow at
the same visibility boundary as its window, without an independent trailing fade.
WindowShellTests and ApplicationBehaviorTests exercise these ownership paths on
an isolated Windows desktop; compositor animation synchronization remains a
separate Windows visual acceptance requirement.

The ordinary one-row connection remains below intersecting content children.
The former tall first-corner bridge and its card-edge caption clip are removed;
sidebar width changes move the shared strip origin instead of covering pixels.
# 2026-11-13 search, Shell menu, and GPU closure

Creation catalogue process-lifetime isolation (2026-11-14): FileOperations uses
the existing disposable FileShellCommands helper to discover native creation
types, retaining the same bounded descriptors but not the MIME provider in the
GUI process. FileShellPipelineTests::creationCatalogHelperPreservesNativeTypesAndCancellation
compares every native descriptor field and cancellation. Same-size fresh-process
ablation at 1236 x 880, without screenshot allocation, measured private commit:
fileops 17.79 -> 14.17 MiB; local browser 21.03 -> 17.75 MiB; TemplateWindow
21.53 -> 18.57 MiB. Evidence: dev/artifacts/memory-035/components-isolated.
The Windows shell-pipeline, single-window and workspace contracts passed for
source 99f54c4808bec89c5429e4a6db84a13fac9834416d915bbd9b139643ae4c7924.
These existing contracts do not certify the requested 15/25/16 MiB targets:
single-window churn still sampled 33.23 MiB peak and 32.61 MiB at one-second
idle. Longer natural idle, aggregate discovery-helper peaks and Linux runtime
acceptance remain outstanding. No visual behavior or cache-trimming policy changed.

Windows memory attribution and retirement follow-up (2026-11-14): CRF's
title-bar RAM value is the kernel private working set, while the memory contracts
also retain private commit and live/committed heap evidence. They are separate
acceptance values; working-set eviction is not allocator retirement. On the
current 64-bit normal entry at the default custom-frame size, a 32-second sample
reported 16.86 MiB private working set and 20.94 MiB private commit. The largest
private allocations were approximately 4.35 MiB and 4.17 MiB for the main raster
backing and external layered shadow, followed by 2.09 MiB and 1.80 MiB heap
regions. At 1050x650 the same entry reported 15.58 MiB private working set.

The current one-cycle workspace run reported 13.50 MiB private working set at
the cold Files entry, 26.04 MiB after all view/page/category transitions, and
22.38 MiB after the 32-second worker expiry interval. This fixture activates
Qt accessibility and has no mapped external shadow, so it is incremental
workspace evidence rather than the title-bar total. A same-binary real-entry
comparison reported 14.07 MiB with system chrome and 17.77 MiB with the custom
frame and independent layered shadow. The 15 MiB real-entry, 25 MiB page peak
and 15-16 MiB natural post-navigation idle targets therefore remain open.
Component-library text/document/list
categories and their font engines are the largest first-cycle growth; clearing
Qt's global font/pixmap caches is diagnostic only and is not an accepted fix.

Known media admission follow-up keeps filename classification in `FileTypes`.
Established image/video names such as PNG, JPEG and MP4 now bypass Qt's global
MIME database in both filters and `TileThumbnails`; unknown provider extensions
retain the MIME fallback. A same-size 32-PNG `FileTiles` ablation reduced active
private working set from 18.79 to 15.77 MiB and post-window retirement from
10.24 to 6.98 MiB, with identical thumbnail pixels and the existing 2.03 MiB
pixel-cache charge. The integrated browser retirement point improved by a
smaller 0.67 MiB because other file services can initialize MIME state earlier.
`FileSynchronizationTests::mediaTypeFiltersShareTheClassifierAcrossModes` and
`TileThumbnailsTests::rejectsNetworkAndNonImages` cover the shared classifier.

`Theme::latinFont` is the single constrained font owner for authored Latin-only
text. `PageTitle::Brand` uses it for the product/sample names, while regular and
localized titles retain the complete fallback chain. The Windows pixel test
compares normal/demibold Latin output exactly before accepting this route. In
the complete one-cycle fixture it reduced the page checkpoint from 26.20 to
26.02 MiB and the 32-second natural idle from 22.09 to 21.80 MiB. The requested
25 MiB peak and 15-16 MiB natural idle targets remain open; no global font-cache
clear, working-set trim, reduced thumbnail budget or visual change is accepted.

NativeLifecycle retains the page-settlement HeapOptimizeResources request but
no longer synchronously HeapCompact-walks every process heap while shared
workers are live; the old diagnostic could block for the full five-minute test
timeout. SystemFileIcons now owns its two-thread pool and has one explicit,
idempotent application-resource retirement entry used by both the real main and
the shared widget-test entry before QApplication destruction. It unregisters
the native filter, cancels, flushes and joins work before QObject teardown.
Short and 32-second complete WorkspaceMemoryTests processes now both exit zero;
the previous post-PASS QObject::thread access violation no longer reproduces.
The native menu cache retains QImage rather than process-lifetime QIcon platform
resources. Remaining work must
reduce live page/font ownership or change the authored shadow surface topology,
not hide memory through a forced global cache or working-set clear.

Scoped file-artwork follow-up (2026-11-15): RasterIcons now applies the same
last-transient-owner retirement used by IconGallery glyphs to file, folder and
archive artwork painted by FileDelegate. Regular controls can still claim an
identical key for reuse. The list/table component group returned with 75 KiB of
glyph/file rasters instead of 284 KiB. In the complete one-cycle fixture, the
all-page checkpoint moved from 25.59 to 25.03 MiB private working set and the
32-second natural idle from 22.70 to 21.47 MiB. The real source executable at a
1000x650 client measured 15.50 MiB with system chrome and 16.45 MiB with the
custom frame and native shadow in the current single sample. These are separate
evidence classes; the 15/25/16 MiB targets remain open. Direct CJK-family
selection was rejected after 122 scale/DPR raster comparisons differed from the
established fallback pixels. Global font-cache clearing remains diagnostic only.

Real-entry transition attribution (2026-11-15): the acceptance-only live entry
keeps the normal window policy, external native shadow and runtime services
while isolating user configuration. A 5 ms sampler measured the same
25.59-25.86 MiB private-working-set maximum process-wide and while the
3,911,680-byte PageReveal mapping was live, so the all-page peak is the actual
starfield/new-page/reveal overlap rather than a hidden page tree. The fully
transparent login panel now retires before the final starfield frame;
`ApplicationBehaviorTests::starfieldLoginRetiresOnPageExitAndWarpCompletion`
requires that boundary. Repeated process samples did not show a stable peak
reduction, so the 25 MiB target remains open. Allocation evidence after 32
seconds found no retired page tree and 13 native threads, while the transient
Chinese 33px title left roughly 1.8 MiB of Qt font-engine cost. Global font
cache clearing remains rejected; isolating that exact raster requires separate
pixel-equivalence approval.

The same transition trace reported zero bytes for StarfieldWidget's bounded
fallback warp raster, confirming that the normal Windows path draws stars
directly into the existing backing store. A real Items page capture covered
every physical pixel, so transparent cropping has no byte benefit. RGB888 was
also rejected: direct Qt rendering did not reproduce the ARGB32 reference
pixels exactly. The transition therefore retains its authored 8-bit channel
output until a genuinely pixel-identical storage path is proven.

Component and file-view memory follow-up (2026-11-15):
`ComponentLibraryPage::contentReplaced` publishes the existing page-settlement
boundary after each same-page category replacement. `TemplateWindow` accepts it
only while that page is current, so retired categories receive the same ordinary
heap optimization as whole-page replacement without a timer, cache clear or
working-set trim. The real source-entry category run reached a 25.52 MiB
continuous private-working-set peak and 16.92 MiB after 32 seconds. A later
Tree workload measured 20.12 MiB immediately, and two additional live folder
tabs changed that to 20.14 MiB without increasing the 257 live window objects;
after 32 seconds it measured 16.81 MiB. Tabs therefore retain state rather than
hidden widget trees in this workload. The 15/25/16 MiB targets remain open.

Two visual-equivalence experiments were rejected and removed. Directly drawing
the reveal source removed its 3,911,680-byte retained mapping but differed from
the established captured-pixel composition. Rasterizing the 33px login title on
a short-lived worker removed those GUI font engines, but repeated source-entry
runs increased 32-second private working set to 17.71-17.72 MiB. A direct
`QRawFont` glyph run also differed from fallback text pixels at the first
scale/DPR case. The established reveal and title rendering remain unchanged;
global font-cache clearing and working-set trimming remain invalid substitutes.

Production-entry attribution (2026-11-15) now uses `--acceptance-live`, which
keeps RuntimeLog, the local single-instance channel, ApplicationWindowPolicy,
UpdateController and PerformancePolicy while isolating user state and desktop
registration. In that path one run measured 18.68 MiB cold, 20.68 MiB in Tree
with three tabs, 18.75 MiB after 32 seconds and about 25.82 MiB continuously;
an allocation-evidence run measured 18.75/20.51/17.11 MiB at the same stages.
The extra two tabs changed the Tree checkpoint by only about 0.1 MiB and kept
the same 258 window objects. Lightweight WorkspaceMemoryTests remain useful
for component attribution but are not source-entry acceptance evidence.

Further rejected experiments were removed. Qt 6.11 exposes
`QFontCache::decreaseCache` only as a private ABI symbol; normal Windows
linkage cannot call it, and copying or symbol-patching Qt internals is not an
acceptable font-cache owner. Replacing the RuntimeLog health `std::thread`
with a 256 KiB QThread failed the stall-capture contract; 512 KiB passed but
did not reduce source-entry memory. Coalescing startup module log records also
preserved diagnostics but produced no stable memory reduction. Trace evidence
confirmed every normal day/night warp frame used the direct backing-store
path, so no fallback starfield raster overlaps the 3,911,680-byte PageReveal
mapping. That single pixel-exact transition image remains the measured peak
owner; deleting or changing it is still rejected until an exact composition
path passes the full scale/DPR/theme matrix.

The PageReveal owner now captures the opaque destination through bounded
64-device-row ARGB strips into one RGB888 mapped image. Day and night replay at
0.86, 0.93 and 1.0 scale with 0.35, 0.7 and 1.0 opacity matched the former
ARGB32 composition pixel-for-pixel. The focused real `--acceptance-live` entry
then measured a 2,932,736-byte reveal mapping and 24.95 MiB peak private working
set, down from 26.27 MiB with the 3,911,680-byte ARGB32 mapping. Tree and three
tabs measured 20.77/20.95 MiB; 32-second natural idle remained 18.21 MiB, so the
transition peak contract is met while cold/idle source-entry reduction remains
separate work.

Source-entry page attribution follow-up (2026-11-15) keeps the production
services, external shadow, Tree view and three live folder tabs in every run.
Cold entry measured 18.59 MiB while the first 5.23 MiB shadow upload raster was
live, then 13.48 MiB after 32 seconds with that transient raster retired. The
same Tree/three-tab tail measured 13.67 MiB after Files only, 14.41 MiB after
Layout, 14.55 MiB after About, 14.58 MiB after the initial component category,
and 13.24 MiB after the initial Items login. No individual page or the retained
tabs exceeded the 15 MiB stable-entry target. Visiting all page owners in one
process without component-category churn or the starfield warp measured
17.06 MiB after 32 seconds: about 7.59 MiB of live heap blocks and 3.62 MiB of
estimated font-engine cost, versus 4.76/3.25 MiB at cold entry. The remaining
idle gap is therefore cumulative cross-page allocator/cache state, not a hidden
page tree or tab body. A Windows HeapSnapshot attempt was rejected by the host
with access denied before recording began; WPR and per-process snapshot config
were confirmed inactive afterward. The full category/warp workload and its
15-16 MiB natural-idle target remain open.

The accepted reveal follow-up removes `QGraphicsOpacityEffect` from the
destination page and uses one non-interactive sibling `PageRevealOverlay`.
The real page is hidden only while the overlay paints the same captured frame;
completion or navigation destroys the overlay and its mapped RGB888 image.
The 64-row ARGB capture strip now copies channels directly into that mapping,
so there is no second RGB conversion raster and no effect-owned full-page
source pixmap. Geometry, lifecycle and all 18 day/night scale/opacity pixel
compositions pass the focused application behavior contract. Two real source
entry runs, each including all component categories, the Items warp, Tree and
three tabs, measured 24.80 and 24.93 MiB continuous private-working-set peaks,
down from the repeated 25.31-25.32 MiB predecessor. The 2,932,736-byte reveal
mapping retired to zero. Natural 32-second tails were 17.79 and 18.45 MiB, so
the 25 MiB peak target is met but the separate 15-16 MiB post-navigation target
remains open. Matching allocation snapshots report 13.50 MiB cold idle with
4.85 MiB live heap and 3.25 MiB estimated font engines, versus the earlier
full-navigation idle snapshot's 7.11/4.44 MiB. No retired page tree or hidden
tab body accounts for that cumulative heap/font-cache tail; global font-cache
clearing and working-set trimming remain invalid substitutes.

| Contract | Acceptance |
| --- | --- |
| Collapsed local directories participate in a current-location name search without changing disclosure state | `FileBrowserTests::treeSearchDiscoversCollapsedDescendantsWithoutDisclosure`; existing LocalFiles worker and memory contracts |
| A chosen native submenu root is available on the first popup frame while its slow children remain generation-checked and demand-loaded | file context pending-presentation and Shell pipeline contracts; no post-popup row insertion |
| A supported Windows GPU provider reports a process with no engine instance as idle rather than unavailable | `GpuCounterTests::nativeProviderSeparatesWarmupReadinessAndRetirement`; query retirement and scratch bounds unchanged |
| Offline import hashing/extraction remains responsive and preserves update ownership | `UpdateClientTest::offlineBundleRoundTripsWithoutNetworkAndRejectsCorruption`; low-priority existing worker, unchanged integrity and cancellation |
| Passive Tip/drag preview display cannot activate or promote its source after an inactive gesture | `FolderTabsTests::inactiveFileDragDefersNativeActivation`; native no-activate style, no transient owner, subsequent foreign activation |
| A stale inactive file drag cannot suppress the next ordinary control activation | `FolderTabsTests::inactiveFileDragDefersNativeActivation`; the shared gesture owner retires before every new client left press, with no per-button activation workaround |
| Collapsing a tree parent remains collapsed after manual refresh even when descendants were previously expanded | `FolderTabsTests::collapsedParentStaysCollapsedAcrossRefresh`; normalized parent-and-descendant expansion intent is removed before watcher/refresh replay |
| Existing details, tree and tile tabs submit available retained content at the saved non-top anchor on the first frame | `FieldRasterTest::liveTabKeepsEveryViewAtANonTopAnchor`, `interruptedTabRestorationCannotReplaceTheSavedAnchor`, and opt-in copied installed-state `copiedInstalledTabStateKeepsEverySavedAnchor`; if both the first screen is absent and its disk snapshot is locked, the unavailable target may be empty while an asynchronous cache read runs, without blocking tab identity. |
| Prepared same-mode tabs reuse the one live view; unrelated preparations cannot defer its anchor, and reselecting the current tab cancels stale activation | `FieldRasterTest::liveTreeTabKeepsScrolledAnchorInEveryFrame`: six tabs, twenty interrupted switching rounds, nested expanded branches, forced directory-cache retirement, identical live view and expansion set, nonempty committed root and every painted anchor; cold native reads are reported separately from cached switching |
| Recursive tree filtering discovers never-expanded directories for both names and constraints, without changing saved expansion state | `FileSearchTests::collapsedTreeFilteringDiscoversUnloadedDescendants`: cold nested name/type/date matches appear as flat identities; `denseFilteringRemainsResponsiveAndRetiresOnReplacement` covers 2048 entries, query replacement, GUI response and retirement. Windows and input-isolated Linux checks passed on 2026-11-15. Sparse scan of 10000 entries retained 20 native rows for 10 matches; Windows elapsed 324 ms, private-memory peak increase 5.57 MiB. Shared completed-query reuse, identical refresh, clean directory-opening, first parent history and dropped persisted filters passed. Inline clear uses close-action and adjacent standard-size buttons; 85/100/125/150/200 percent and RTL/LTR clear/trailing checks passed on both platforms. Native user-input and compositor presentation remain separate |
| Native shell root rows appear without recursively initializing slow third-party groups; a hovered group resolves through the same stable submenu | `FileShellPipelineTests::contextPopupWaitsForNativeSnapshotAndNeverChangesVisibleRows`, `openWithIsInteractiveBeforeTheWholeNativeMenuCompletes`, and `nativeMenuPreparationPhaseCosts`; one-layer root catalogue, generation-checked hover admission, no visible-row insertion |
| Forced system chrome can construct and restore folder tabs without entering an uninitialized custom-chrome agent | `WindowShellTest::systemChromeNeverCallsAnUninitializedCustomAgent` plus real `CRoundedFrame.exe --no-state` survival; FramelessWindow is the sole QWindowKit setup/admission owner |
| Clicking an inactive file row defers activation until a below-threshold release even when capture reroutes that release; drag and passive Tip remain behind, while buttons, blank viewports and overlays keep normal Windows press activation | `FolderTabsTests::inactiveFileDragDefersNativeActivation` in details/tree/tiles; FileDragSource is the single native/Qt gesture owner |
| Items login controls retire when their fade is fully transparent, before the final starfield/page crossfade completes | `ApplicationBehaviorTests::starfieldLoginRetiresOnPageExitAndWarpCompletion`; the PageReveal mapping remains separately owned until warp completion |
| Initial recursive filtering publishes found matches while the scan is still running; published rows do not reset at completion, and identical refresh preserves identities | `FileSearchTests::initialMatchesStreamBeforeCompletionWithoutResettingPublishedRows` checks 600 same-directory matches across at least three bounded insertions, zero resets, early publication, persistent identity and unchanged refresh. `actualDirectoryImagesThroughFilterMenu` exercises the public filter menu with explicit `FRAME_TEST_SEARCH_ROOT`, verifies flat image-only rows, per-insertion footer count, wheel/selection/keyboard progress and first paint before completion. Windows C:/project receipt in build/filter-latest.txt: first paint34ms, maximum input delivery1ms, maximum32ms probe gap61ms; timing is this machine's isolated-window evidence, not physical compositor or exhaustive filesystem coverage. Search contracts passed on both platforms; final combined acceptance remains separate. |
| The status label follows the current view's model, including incremental filter results, shared refresh and model replacement | FileBrowser owns current-model subscriptions and retires them with the view. `actualDirectoryImagesThroughFilterMenu` checks each inserted count and final count; `completedQueriesAreSharedAcrossWindowsAndReturnWithoutRecounting` checks both windows after refresh. No footer polling or duplicate counter. |
| Explicit filter clear drops unused completed-result retention while tab switches retain live work | FileStarResults releases only the cleared query's idle-cache entry. WindowFolderTabs retires the active descriptor's duplicate query lease after restore; inactive/shared consumers remain intact. `clearingAReturnedTabReleasesItsCompletedQuery` checks return-then-clear destruction. Opt-in `actualMainWindowImageFilterReleasesDemand` exercises three C:/project image cycles through TemplateWindow, measures process memory/icon/thumbnail/watch demand and checks model retirement plus bounded post-clear growth. No global working-set/font/cache trim is acceptance evidence. |
| Release preparation completes before a proxy is required | `publish_update.py --build --apply --prepare-only` packages and verifies extracted entry without constructing GatewaySession. It saves an upload-ready command; resuming rechecks signed packages and entry provenance before the existing proxy admission. `PublisherTests::test_prepare_only_never_constructs_transport_or_remote_secrets` and the package/entry checkpoint test cover this ordering. No early request to start a proxy during repair, build or local acceptance. |


## Pending tab preparation retirement - 2026-11-16

Installed Dec 4 follow-up: two local directories also showed an outgoing root
under a pending tab. FileBrowser commits a valid retained projection without
artwork admission and suppresses interim address, bookmark and root refresh.
WindowFolderTabs only accepts presentation readiness after the structural gate
clears. Verify interruption, bookmark/address identity and retained first paint.
File context commands use the same AppMenu/ActionButton and PointerInput owners
for single and paired rows. Reorder admission uses vertical travel; failure to
create a drag does not consume the click. FileBrowser resolves captured command
identities again in the committed view rather than retaining model indexes that
expire on snapshot reset. Test the Delete button with a small held move and
correlate activation/dispatch in the exported log. Video alone cannot distinguish
drag admission, release routing and stale-target rejection retrospectively.

Mapped-drive tree flicker follow-up: the catalogue and production FileBrowser
share FileTree, FileViewFilter and LocalFileSnapshot. The previous fast path
committed the tab identity with no complete retained frame and let each saved
branch become visible separately. Cache misses now keep the target tree empty
until its saved branch receipts settle; the tab selection itself remains
immediate. A valid late snapshot can replace the empty frame. Retained names,
sizes and dates come from the same row receipt. Cover a held descendant receipt
before paint, metadata plus row replacement, offline fallback and interrupted
switches. The installed log shows a root mismatch but lacks frame-level
correlation for the three supplied screenshots; real mapped-drive verification
remains separate from controlled receipt tests.

FileBrowser's existing directory preparation pump holds a weak reference to
itself. Active directory callbacks retain the pump until completion or
cancellation; closing the browser retires the captured completion state.
FolderTabsTests::closingBrowserRetiresPendingTabPreparation reproduces the
previous cycle and checks destruction; repeatedNewTabRequestsShareOnePreparedAdmission
checks normal shared admission. Selected Windows and input-isolated Linux
checks and single/window workspace contracts passed at source digest
7bf5494173a2510367474f3da9bdccc5cf0d2abf3b4396d3c999488b7d4fa86c.
This is not a real production churn/idle memory measurement.


## Shared type artwork batch - 2026-11-16

SystemFileIcons coalesces type-associated artwork within a batch at the largest
admitted side and shares the single-item zero-stamp policy; item/application
artwork remains path- and stamp-specific. The cached type and shortcut batch
cases and selected Windows/Linux single/workspace contracts passed at source
digest 0b9b9cce29a68b0fad37c59e6e4e213c256f4c25b85697e7a2db64c483d2e793.
Full first-frame and controlled real-workload memory acceptance remain open.


## Streaming preview and motion progression - 2026-11-16

The preview helper protocol is unchanged; the parent validates its header and
streams bounded pipe chunks into its existing mapped raster. Native zoom and
pan use initial focus-first admission followed by latest expanded viewport
demands, while preserving bounded completed regions and two worker lanes.
Focused fragmented/truncated/excess reply, continuous motion, HDR region and
selected Windows/Linux image and memory contracts passed at frozen source
e2f41418d35ac9838ffb09ce70c9f32f0ad3fa5d0af6d9ffd91930fba5e6aff4.
Ordinary PNG/JPEG and native HDR/EXR now share the same visible-region request,
one-running/one-latest scheduling and bounded ImageView retention. A completed
overlapping crop is displayed even when a newer viewport is queued; it is no
longer discarded solely because pointer motion advanced the request generation.
System-thumbnail fallback retains the real source dimensions, preventing a large
PNG from being permanently treated as a 256-pixel source. Focused PNG, JPEG,
HDR motion and retirement checks pass. Real 8K interactive latency and production
process-tree memory remain open.


## Allocator settlement switch separation - 2026-11-16

An installed configuration was found with `performance/autoTrimMemory=false`.
The previous PerformancePolicy implementation incorrectly used that setting as
an early return for ordinary page and child-window heap settlement as well as
for optional working-set release. The public owner now always preserves the
existing exposed-paint settlement barrier and allocator-only
`HeapOptimizeResources` request. Background sampling, pressure response and
resize `EmptyWorkingSet` remain disabled when the setting is false.

Focused policy/control/cache regressions passed. One current single-window
page-only attribution with the setting false measured 14.35 MiB first Files,
22.03 MiB after Settings/About/Component Library/Items/Files, and 20.10 MiB
after 32 seconds. The preceding comparable run was about 20.32 MiB idle, so
this is a correctness repair but not the remaining large memory solution.
Allocation evidence still shows six 0.4-1.0 MiB live blocks and retained font
engines after page objects retire. The exact original 13 MiB run remains
unreproduced. A WPR heap snapshot against the already-running installed PID was
rejected by Windows with `0xd0000061`; no recording or target configuration was
left active. Installed 32 MiB idle and full preview/view churn remain open.

The first DPI explanation was rejected before implementation. Native client
coordinates confirm 990 x 704 logical is about 1236 x 880 physical at 125
percent in both entries, and their embedded manifests carry the same DPI
settings. A current production-entry custom window measured 16.26 MiB private
resident versus 14.35 MiB first Files in WorkspaceMemoryTests. Treat the roughly
1.9 MiB difference as omitted production owners, not a smaller test backing
surface. The two roughly 4.35/4.19 MiB private allocations remain real
area-level costs shared by the actual-sized window.

The owner-counter follow-up records thumbnail-source, page-reveal and
image-preview mapped bytes in both WorkspaceMemoryTests and real-entry host
evidence. In a one-cycle all-page run these mappings were zero at page and idle
checkpoints; 32-second private resident was 19.74 MiB versus 13.78 MiB cold,
with active heap 9.29 versus 5.03 MiB and estimated fonts 3.93 versus 2.34 MiB.
The shared page owner synchronously destroys every outgoing page, so the open
tail remains process-level heap/font state rather than a hidden page tree.
Native HDR zoom/fold now asserts that mapped preview bytes return exactly to
the pre-preview value. Read-only region sampling found large extra allocations
in the old installed process, but its internal owner snapshot had zero mapped
preview/reveal/shadow counters; address size alone is not resource ownership.

Historical-baseline correction: the raw 13.50 MiB cold samples came from the
989 x 704 `HostAcceptance --acceptance-test` client, not the 1236 x 880 retail
entry used by the current source measurement. Current same-machine production
entry is about 16.8 MiB at 1236 x 880 and about 14.8 MiB after shrinking near
1050 x 650. Future comparisons must record entry, client pixels, integrations
and source fingerprint together. Page-idle diagnostic ablation measured
19.98 MiB before cache changes, 20.09 MiB after QPixmapCache clear and 17.64
MiB after QFontCache clear; heap allocated changed 9.29 -> 9.37 -> 6.40 MiB.
This identifies the page tail's largest removable owner as Qt font engines,
not a pixmap cache or hidden page. Product code must not globally clear that
process-wide cache; stock Qt 6.11 retains a 4 MiB minimum font-cache cost.
| Installed memory tail and native preview/starfield ownership (2026-11-16) | The user-owned 2026-11-15 installed PID measured 27.97 MiB private resident with 9.54/5.85 MiB heap-high-water groups and 4.25/4.00 MiB main/layered-shadow surfaces; it predates current allocator settlement and is not current-source evidence. Current full source-page churn measured 26.60 MiB settled and 21.28 MiB after a diagnostic 32-second natural idle; allocated heap fell 14.83 -> 11.02 MiB while heap commit stayed 19.94 MiB, so the 15-16 MiB idle target remains open. Native HDR/EXR pan demand now coalesces to one active and one latest full visible crop instead of focus-crop plus duplicate reread. The root-sized star overlay remains transparent except for stars; the existing viewport background owns the opaque black scene so previous browser pixels cannot show without hiding title/navigation chrome. | `nativeZoomDisplaysVisibleRegionAndRetiresIt`; `file_image_preview_contract`; `image_decode_contract`; `exr_thumbnail_contract`; `starfieldLoginRetiresOnPageExitAndWarpCompletion` in day/night; `starfieldPageExitRetiresTheSceneAndItsBackingPixels`; read-only evidence `dev/docs/evidence/memory_20261116_installed_current_regions.json` and `memory_20261116_real_entry_idle_after_heap_settlement.json`. No production global font-cache or working-set clear. |
| Large-image failed-demand recovery (2026-11-16) | The shared preview session emits an explicit empty completion for the latest failed or cancelled region. The matching ImageView withdraws only that unfulfilled requested coverage, retains all completed detail regions, and permits the next real pan or zoom demand to proceed. Helper failure follows the same completion path. No retry timer, extra decoder lane, raster or cache is added. | `latestDecodeFailureCompletesItsDemand`; `rapidSessionDemandPublishesRunningAndLatestRegions`; `nativeRegionFocusKeepsCompletedDetailUntilReplacement`; PNG/JPEG/native visible-region tests. Current cross-format and real-entry acceptance remain open. |
| Tab file drop and deleted directory recovery (2026-11-17) | Tab drop uses the shared file transfer and preview owners. File operation receipts invalidate affected retained parent snapshots. Retained directory verification starts at the root and only visits its children after root success. | `droppingFilesDirectlyOnATab`; `deletingFolderInvalidatesParentTabSnapshot`; cross-platform and real-entry acceptance remain separately required. |
| Main-window exit and pending tab snapshots (2026-11-18) | The shared application policy hides the window and waits on one cancellable exit barrier before committing exit. The folder-tab owner completes its existing pending captures while the GUI event loop is alive. Showing the window again cancels the pending exit; child windows retain their existing close lifecycle. | `asynchronousExitBarrierKeepsTheEventLoopAlive`; `showingWindowCancelsItsPendingExitBarrier`; retained tab exit/reentry, Windows and input-isolated Linux, and measured memory remain required. |
| Tab snapshot and cache lifecycle (2026-11-17) | FolderTabCache owns atomic encrypted per-tab records and a bounded worker queue. Snapshot leases retain only currently captured or prepared roots and their expanded directories, and retire on cancellation or owner destruction. Rejected replacements preserve the last complete record. | `folder_tab_cache_contract` (`FolderTabCacheTests`) covers snapshot completeness and ordering, parent receipts against active roots and leases, queue saturation, owner retirement, retained main tabs and independent-session cleanup; both platform and process-memory acceptance remain required. |
| Snapshot admission before first cache | A temporarily unavailable capture admission must not invent a cache token and treat the nonexistent file as a failed save. An invalidated first capture retires its absent token while retaining tab metadata; actual authentication and I/O failures remain reported. | `FolderTabRecoveryTests::missingSnapshotAfterCaptureAdmissionFailureAllowsExit`, `snapshotWriteFailureRetainsAuthenticatedFallback`, `invalidatedFirstSnapshotDoesNotBlockExit` and `corruptSnapshotOnExitReportsOneFailure`; broader platform and real-entry acceptance pending. |
| Unavailable tab viewport on recovery | Keep the saved identity while restoring the recovered tree; a real viewport gesture supersedes it. Directory revalidation must not replace it with the first visible ancestor. | `FolderTabRecoveryTests::unavailableTabWithoutSnapshotKeepsItsOwnView`; Windows and input-isolated Linux acceptance pending. |
| Authorized Windows native gesture configuration isolation | The gesture harness probes the acceptance executable before launch, uses its dedicated temporary RuntimePaths root, and retires the owned test directory on exit or termination. It does not launch the normal source executable against the user's configuration. | `test_native_gesture_isolation.py` checks stale-entry refusal and includes an opt-in real-entry smoke for source/installed configuration digests and temporary-root retirement. Native input replay remains separately authorized. |
| Tree initialization font demand | The shared file delegate uses normal zoom before the tree has published its zoom property, avoiding an unnecessary one-pixel font engine while preserving the normal row metrics. | `WorkspaceMemoryTests::treeSizeHintUsesNormalZoomBeforeInitialization`; platform and measured memory acceptance pending. |
| Media classification for complete names | Tile preparation and adjacent-image navigation classify each complete filename; a result for one final suffix cannot stand in for a different multi-suffix filename. | `FileImagePreviewTests::adjacentImageUsesFullFileNameForMimeClassification`; platform-dependent MIME rules can skip this case, and platform acceptance remains pending. |
| Single-tab snapshot rebinding | Recreating a retired browser keeps the existing snapshot identity for the same directory; a different directory cancels and retires the obsolete capture. | `ApplicationBehaviorTests::rapidTrayRebindingKeepsTheSnapshotIdentity`, `rebindingAnotherDirectoryRetiresThePreviousSnapshotIdentity`, and repeated tray memory checks; platform and measured memory acceptance pending. |
| Orphan tab session locks | Background pruning inspects standalone session locks even when no snapshot file remains, and retains locks owned by running sessions. | `FolderTabCacheTests::cleanupRetiresAbandonedSessionLocksWithoutSnapshots`, `networkTabStorageRetiresAbandonedSessions`, and concurrent-session checks; platform acceptance pending. |
| Retained tab activation at snapshot capacity | A retained tab waits for an existing snapshot lease to retire instead of silently rejecting a switch when all four leases are occupied. The wait ends with the existing activation lifetime. | `FolderTabCacheTests::retainedTabWaitsForSnapshotLeaseCapacity`, `FieldRasterTests::liveTreeTabKeepsScrolledAnchorInEveryFrame`, offline and cancellation checks; platform acceptance pending. |
| First snapshot invalidated during capture | A first capture invalidated by a concurrent model update can restart under its existing lease after synchronization; it does not replace a previously authenticated snapshot with partial data. | `FolderTabCacheTests::invalidatedCaptureRestartsWithoutAnotherLease`, `FolderTabRecoveryTests::mainTabSnapshotSurvivesRestartWhenDirectoryIsUnavailable` and failed-save checks; platform acceptance pending. |
| Compact complete small-directory first screen | The existing tab first-screen slot can store all direct rows for a directory of at most 32 entries when compression keeps it no larger than the previous screen. Legacy uncompressed records remain readable, and bounded decoding is shared with location migration. | `FolderTabCacheTests::smallFirstScreenCompletesWithinPreviousStorageBudget`, `RuntimePathsTest::tabLocationDecodesLegacyAndCompressedFirstScreens`, tab restoration/first-frame contracts and measured real-directory switching; platform acceptance pending. |

| External Shift move diagnostics (2026-11-17) | The existing FileOperations receipt logs the admitted destination, bounded source and output paths and final native outcome. Exported logs can contain user names in paths. | `FolderTabsTests::externalShiftMoveShowsTheMovedFile` exercises a synthetic external Shift drop against real temporary files in details, tree and tiles. Real Explorer drag, installed-version reproduction and the reported missing files remain unverified; a passing synthetic event does not establish their cause. |

The subsequent real-source report showed a move completion with no published
output, and both the logged source and expected destination were absent. The
Windows receipt owner no longer treats aggregate success and a missing source as
proof of a move, and a Shell item receipt without a created item requires the
existing matching-target proof. This avoids an unsupported success claim; it
does not establish why the source disappeared. A Shell-selected collision name
without a created-item receipt cannot be proved by the fallback and reports an
incomplete operation. Real Explorer drag and source preservation remain open.

Windows file drop completion now reports TargetMoveAction through the shared
FileDrop owner, including direct folder-tab drops. Qt's pinned Windows backend
reports this as target-owned movement to the source; the existing native worker
remains the only owner of the filesystem operation. The modifier and preview
continue to use the requested CopyAction or MoveAction. Native Explorer drag,
failure/cancellation and real entry remain required acceptance.

Deletion diagnostics now correlate admission, bounded source paths, native item
start/end and final Shell status with the existing operation ID. Progress callback
counts distinguish a complete lack of callbacks from callback activity, but do
not prove why a native progress window stalled. Completed items remain deleted
when a later cancellation occurs; partial outcomes are not rollback. Large-file
and real native progress/cancel acceptance remain open.
On an owned Windows desktop, `ownedNativeDeletionProgressCanBeClosed` creates
5000 temporary files, observes the system OperationStatusWindow and posts its
close message. The native engine reported cancellation, zero completed roots
and a remaining directory. This is a close-message probe, not the user's
physical Cancel click or reproduction of the 148-second stall.

Mapped-drive command discovery normalizes the early native Disconnect row to the
same stable identity as the immediate and final rows. The existing Shell command
receipt carries Win32 status, provider status and system message through the
shared completion path; mapping-dialog cancellation does not publish a topology
change. The invocation remains non-forced, so occupied mappings can be rejected
by Windows without silently closing open files. `mappedRootKeepsOneExecutableDisconnectThroughoutDiscovery`
checks the read-only mapped-root menu on an explicitly supplied drive. A separate
owned temporary mapping was disconnected through the public command; its retained
receipt is `build/network-command-tests.txt`. Busy-provider handling remains
separate acceptance. The installed 2026-11-17 log recorded only `unavailable`,
so its original native error is unknown.

## Live shadow workspace admission (2026-11-17)

NativeShadowBitmap now checks reuse against the actual requested raster and
adds the existing resize reserve only when a replacement is needed. The new
`growingResizeUsesReservedCapacityBeforeReplacingBitmap` check covers growth
within and beyond the reservation and reversal; existing native shadow raster
and lifetime checks remain required. In one isolated Windows diagnostic, DIB
handle changes fell from 40 to 2 across 81 sizing steps; the sampled largest DIB
fell from 9,080,400 to 8,616,200 bytes and retired on exit. The two p95 samples
were 45.56 and 54.33 ms and do not establish a timing result. The shared source
changed during this run, so Windows frozen-source checks, Linux checks, real
window sizing, whole-process peak/idle memory and cadence remain open. See
`memory_optimization_journal.md` for measurement provenance and limits.

FileAccessibilityTests::renameSelectsOnlyTheFileBaseInEveryView exercises the shared
rename editor in details, tree and tiles, including multi-dot names, extensionless
files, dotfiles and dotted directories. It commits an actual renamed temporary file.
Windows isolated test passed; Linux and full current-tree acceptance remain pending.

## Direct navigation and pending tab activation

FileBrowser publishes accepted direct navigation intent before asynchronous
presentation preparation. WindowFolderTabs retires an older activation on that
intent, including same-directory navigation that emits no directory change;
invalid requests do not supersede it. The existing activation generation and
context remain the sole cancellation owners. No timer, worker, cache or raster
is added. `FolderTabsTests::directNavigationSupersedesPendingTabActivation`
covers the race, same-directory intent, later tab activation and invalid input.
Windows/Linux and real-entry acceptance are pending on the current source.

## Media filter and rename transactions

Live directory nodes and snapshot instances stage media classifications in
compact per-row fields. FileBrowser commits a complete filter transaction only
after bounded batches, model revision and provider generation agree. Incoming
directory receipts are classified before filtered publication; old offline
snapshot rows can appear while their requested media filter is prepared. The
shared FileOperations scheduler reserves conflicting rename paths during
classification without occupying a mutation worker. The existing rename signal
and filesystem-success result remain authoritative if preparation fails or the
provider changes. Some unknown paths still use the existing Qt correctness
fallback, so this is not yet proof that GUI-process MIME memory has been removed.

`WorkspaceMemoryTests::mediaStagingHandlesMoreThanOneBatchAndRejectsStaleRows`,
`snapshotMediaStagingLeavesTheSharedRowsUnmodified`,
`directoryReceiptPublishesOnlyCompleteMediaFlags`,
`largeDirectoryMediaFilterCommitsAfterAllBatches`,
`pendingSnapshotMediaFilterSurvivesRetirement`,
`activeMediaFilterClassifiesDirectoryReceiptBeforePublishing`,
`renameMediaPreflightPreservesMutationOrderingAndDoesNotOccupyWorkers`,
`mediaRenameCarriesVerifiedClassification`,
`failedRenameMediaPreparationStillPublishesFilesystemSuccess`, and
`mediaProviderChangeAfterDiskRenameStillPublishesSuccess` are authored checks.
Windows, input-isolated Linux, concurrent mutation/watcher and real-entry memory
acceptance are pending for the current source.

Adjacent image navigation must validate the asynchronous classification reply before moving its values. `FileImagePreviewTests::adjacentImageUsesFullFileNameForMimeClassification` passed on Windows and input-isolated Linux after this correction; the larger image-preview suite still requires the Linux TIFF plugin and a complete rerun.

| Cross-volume native directory move completion | Windows Shell may change a moved directory write time while preserving its creation time. The shared move receipt accepts the previously absent plain target only when the source is missing, creation time matches and the final Shell and item statuses both report success; cancellation and aliases still reject the fallback. | `NativeFileOperationsTests::elevationFallbackAcceptsOnlyMatchingNewPlainDirectoryMoves` and `crossVolumeDirectoryMoveReportsTheActualResult`; native interactive cancellation, move-stall and whole-process memory remain open. |

Native Shell cancellation statuses must pass through the common copy/move/delete progress callback instead of being acknowledged as success. User cancellation is retained independently of earlier item failures; engine-only cancellation still reports an error unless the system reports an abort. `NativeFileOperationsTests::nativeCancelStatusesStopFurtherCallbacks` covers the status distinction; owned cross-volume progress-window probes cover real cancellation and partial source/target preservation. The installed 66-percent hang is not yet reproduced by those probes.

Native directory receipts can precede descendant completion. Cancelled or failed jobs retire directory and uncertain/reparse root receipts and their output paths; completed regular-file receipts remain independently reportable. This prevents an early copy-folder receipt from overriding cancellation. The existing root limit remains 10000 and output retention remains capped at 64. `NativeFileOperationsTests::ownedNativeCrossVolumeMoveProgressCanBeClosed` exercises the 66-percent case for both copy and move; this does not prove the installed hang is resolved.
A transient elevation failure does not by itself validate a directory receipt: only a fully successful engine plus a verified moved or removed root can reconcile that status. Copy directory receipts cannot use this exception. `nativeCancelStatusesStopFurtherCallbacks` exercises the explicit cancellation and elevation status policy.
Remote directory scheduling: FileShellCommands and LocalFiles separate foreground
tab roots, explicit refresh/disclosure and operation reconciliation from speculative
saved-tree restoration. WindowFolderTabs may publish an authenticated snapshot only
when the root, saved scroll identity and every persisted expanded branch belong to
complete row groups in that same snapshot. Failure preserves cached rows,
reports through the active browser Toast, and cannot delay unrelated tab identity,
directory mutation publication or operation feedback. Evidence: folder tab recovery,
folder tabs, file synchronization and file shell pipeline contracts on current source.
The scheduler reserves logical admission as well as physical workers: speculative
reads stop at 16, foreground reads stop at 24, and the 48-request ceiling therefore
cannot be consumed before interactive refresh/disclosure or reconciliation enters
its own bounded lane. The tab header publishes when FileBrowser commits the target
view. Cached presentation does not wait for native verification, but its first
published tree frame must already contain every saved expanded branch and its known
children. Authenticated chunk snapshots and first-screen metadata have separate
validity rules. Only first-screen metadata carries the direct-row completeness bit.
Selected-tab cache reads run ahead of unrelated background snapshot writes,
removals and cleanup while preserving same-token transaction order.
Manual refresh and tree disclosure do not create progress toasts. Refresh results
and disclosure failures use the existing completion boundary.
Directory rows are the completion boundary for tabs, refresh, disclosure and
file-operation reconciliation. Icon and thumbnail hydration is decoration and
must never delay or republish that receipt. Viewport decoration has its own
in-flight state and cannot reopen `presentationPending` after a prepared tab's
structural commit. A logical priority upgrade moves the
request to its owned physical lane. A post-mutation reconciliation for the same
path supersedes any snapshot that started before the mutation, preserves its
navigation/disclosure waiters and restarts on the reconciliation lane; it cannot
wait for stale same-key work. A running reconciliation records at most one dirty
follow-up instead of being cancelled repeatedly by a mutation stream. Disconnected
mapped-drive helpers remain isolated and bounded without consuming or restarting
unrelated paths. Transient provider and connection statuses retain cached rows
and disclosures; only native missing/non-directory statuses invalidate structure.
`postMutationReadSupersedesAnOlderReadOfTheSameDirectory` is the deterministic
same-path gate.
`preparedTabPublishesBeforeViewportDecoration` keeps that structural/decoration
boundary executable when the process-wide icon cache is deliberately cold.
Direct navigation to an existing tab identity cancels an older preparation and
transfers both header and view ownership to that descriptor; it never overwrites
another descriptor with the same normalized path.
`saturatedSpeculationReservesInteractiveRefreshAdmission` and
`unavailableTabWithoutSnapshotKeepsItsOwnView` are the executable regression gates.
File operation success/failure feedback is published before changed-directory fanout,
so an unavailable directory cannot queue in front of the operation Toast.
Only the visible browser may publish a directory deadline or failure. Equal localized
messages in one window share one visible surface and repeat counter even when their
operation keys differ; each key still owns independent cancellation and replacement,
so one completed directory decrements the group without retiring another pending
directory. `keyedToastOperationsWithEqualTextAggregateAndRetainIndependentLifetimes`
covers that boundary. `liveTabSwitchNeverPaintsCollapsedSavedTree` and
`offlineTreeTabKeepsExpandedBranchesAndAnchorInEveryFrame` reject any target paint
whose saved expanded row has no child row or visible first child.

## Windows shadow capability admission (2026-11-21)

The shared FramelessWindow separates title-bar ownership from external-shadow
admission. Windows version, DWM composition, remote-session state, basic display
and opt-in virtual-adapter matching form a diagnostic candidate,
not proof that a system shadow is visible. Automatic policy selects system shadow
for a candidate, then tries per-window DWM admission and falls back to the external
owner on admission failure. Bounded capability, DWM HRESULT, native style and
post-show corner/bounds receipts distinguish API success from unverified pixels.
WindowShellTest::systemShadowCapabilityMatrix covers the selection, and native
shadow, shell lifecycle and single/workspace memory contracts remain required.
The Windows 10 forced fallback was checked on the isolated desktop. Windows 11
system-shadow pixels and real native gesture acceptance remain unverified.

## Daily runtime logs and system-shadow outline (2026-11-21)

RuntimeLog writes runtime-YYYY-MM-DD.log using the imported local-date and
three-file family retention owner, with native append and the existing bounded
asynchronous queue. Legacy runtime.log and runtime.log.previous stay untouched
and remain exportable. The export captures bounded current shadow-policy and
per-window DWM facts in support-info.txt; these facts do not certify pixels.
System shadows use a DWM border color composited from the existing theme outline
and the first real content pixel inside that outline. The DWM color owns the newest
outer contour while the native shell fill uses the content sample immediately
inside it, so live growth cannot leave the outline at the delayed Qt content edge.
The system API accepts one opaque border color, so varying edges are an approximation.
Theme transitions update the native fill and border together.
Verify day/night compositing, daily
retention, legacy preservation, concurrent append, native fault reports, ZIP
export, shadow lifetimes and Windows/Linux memory contracts. Windows 11 actual
system-shadow and outline presentation remains a separate native acceptance.

## Tab history identity and update exit barrier (2026-11-21)

Back and Forward belong to the active tab's own history. A history target may be
the same normalized directory as another open tab, but directory publication never
transfers the active tab identity. All address, bookmark, list, tree and other
new-tab entrances use this shared rule. `navigationHistoryNeverTransfersToAnotherTabIdentity`
replays both directions with two colliding tab locations.

The update worker's readiness authorization permits a signed job to wait, but it
does not prove that tab snapshots and the manifest have committed. The main process
writes a job- and manifest-bound `exit-ready` receipt only after its shared exit
barrier completes. The worker may retire an identity-pinned hidden parent only with
both receipts and reports separate progress while saving UI state and closing
background components. It never treats the old five-second boundary as permission
to interrupt tab persistence. `restartExitBarrierIsBoundToThePreparedJob` and the
real owned-parent handoff cover the durable protocol and replacement path.
<!-- Tab activation contract: directory reads and disk hydration must not own
     tab publication. Capture capacity reserves one synchronous presentation
     lease. FileBrowserTests::uncachedExpandedTreeDoesNotGateTabPreparation
     checks the cache-miss preparation path; full first-frame acceptance is separate. -->

### Native submenu admission and bounded speculation

A visible menu may start at most one speculative native submenu request; its isolated pool has one active slot and admits no queue. Foreground submenu work keeps its own pool. A result belongs to the exact menu selection and is discarded when that menu closes, because Shell extensions may be dynamic. Incremental command stages merge children by identity without replacing existing rows or bypassing pending submenu resolution. Shortcut location is admitted from a single selected shortcut only when the corresponding saved command is enabled; arbitrary extension commands remain subject to native context admission.

Each pending submenu owns one cancellable intent and a generation. Opening it while its speculative request is still running cancels that request and admits the actual request to the foreground pool; a late speculative receipt cannot commit. A speculative empty result leaves the intent available for foreground admission. Native artwork takes the actual item bitmap first and its unchecked bitmap as a fallback, without inferring icons from command text. Owner-drawn callback artwork still requires separate native-provider verification.

Regression: FileShellPipelineTests::submenuSpeculationHasOneSlotAndDoesNotBlockForeground and FileShellPipelineTests::shortcutLocationAppearsInOpenColdMenuAndOpensTarget, alongside savedLeafDoesNotFlashBeforeCurrentSelectionAdmission and scriptRunnerNeverLeaksIntoFolderOrMixedContextAtEitherAdmissionPhase.

Association discovery uses a separate bounded foreground lane and the same selection generation as native root discovery. A blocked root must not hold back admitted open-with handlers, and a later root receipt must preserve already published handlers. All-folder selections use their known Explorer item without launching the association lane. Regression: FileShellPipelineTests::associationsArriveWhileNativeRootIsBlocked.
Linux allocator completion contract: `linuxAllocatorWorkerDoesNotHoldGuiOrDestroyedOwner`
and `linuxIdleAllocatorWorkerHonorsDisable` cover a blocked native operation,
single-flight admission, GUI heartbeat, receiver destruction and disabled auto
cleanup. Validate actual post-completion sampling, pending-work replacement,
shutdown and repeated Linux process-tree memory and event-loop latency on the
real entry. An executing libc call cannot be cancelled; no late receiver may
survive owner retirement. Clean PAGEOUT remains a separate unchanged path.

### Tree cache retirement and presentation ownership

Evicting unreferenced directory model rows is not a filesystem deletion: its
scoped retirement transaction preserves the browser's expansion intent so a
complete admitted snapshot can restore expanded descendants before target
painting. Real deletion and an explicit user collapse continue to clear intent.
A transient proxy/source-model mismatch during rebinding must neither map a
foreign index nor install an empty root. Untrusted fast directory receipts must
not downgrade previously trusted spelling. None of these boundaries may wait
for a slow or disconnected directory before tab preparation; explicit tree
disclosure failure is reported once, while speculative work remains silent.

Windows focused acceptance passed for tree first frames, path spelling, offline
failure, user collapse and real deletion. Coverage includes
`FieldRasterTests::sameTabNavigationAdmitsExpandedTreeBeforeEveryTargetFrame`,
`FieldRasterTests::tabNavigationPreservesPathSpellingOnEveryFrame`,
`FileBrowserTests::directoryReceiptCannotDowngradeKnownPathSpelling`,
`FileBrowserTests::failedTreeDisclosureReportsOnce`,
`FileBrowserTests::retainedTreeUserCollapseSupersedesBackgroundRestoration`,
`FileBrowserTests::uncachedExpandedTreeDoesNotGateTabPreparation`, and
`FileSynchronizationTests::deletingExpandedDirectoryRetiresItsWatchWithoutReadFailure`.
Linux tree acceptance for this source state is pending: its current run stopped
at a preceding menu test and did not execute these tree cases.

## PSH common glyph integration

The shared icon owner now includes save, import, export, terminal, server, play, stop and deployment glyphs; `transferGlyphsKeepTheirLowerTrayAndTerminalDoesNotUseFallback` checks transfer direction and terminal artwork. Windows and input-isolated Linux acceptance and measured resource contracts are pending on the current tree.

## PSH shared record controls integration

ActionButton adds secondary labels, masked secondary text and owned trailing commands while retaining CRF BorderOnly and emphasized hover behavior. FileTable adds generic record columns, bounded visible-row commands and an optional floating add action; WrapLayout retains CRF alignment and adds label-preserving command layout. FeatureControlsTest includes PSH row retirement and masked text checks. Current-source Windows, input-isolated Linux, real-entry and measured memory acceptance are pending.

## PSH public component integration (2026-11-25)

See `psh_component_merge_20261125.md` for the owner-level merge, historical source fingerprints, deferred text selection and outstanding acceptance failures. Current-source cross-platform, owned entry and memory checks must be rerun after the final merge.

| Held text drag remains responsive outside vertical bounds and retains lazy label selection | FeatureControlsTest::textDragTracksHorizontalMovementOutsideVerticalBounds; nativeTextDragTracksOutsideOnIsolatedDesktop; Windows native input pending |
| The first and later drags outside either vertical boundary follow horizontal pointer position at the nearest document line; deferred label selection starts on the first move | ControlLifetimeTest::firstDragOutsideFollowsHorizontalPosition and existing textDragReachesDocumentBoundariesAcrossBlankSpace |

### MIME provider event ownership and replacement

Directory subscriptions may optionally filter direct child names for one
consumer; ordinary directory views retain broad change notifications. A MIME
provider ancestor subscribes only to the component leading to the provider;
the MIME root and packages directory remain broad, including non-cache
provider files. An unrecognized mapping, bounded-filter rejection,
native overflow or subscription loss must never suppress invalidation. A
provider generation replacement retains live classification requests and
reclassifies against the replacement generation; owner cancellation suppresses
the callback and genuine helper errors remain failures. Regression selectors:
`FileOperationHistoryTests::directoryInterestFiltersUnrelatedChildrenAndKeepsRealChanges`,
`FileOperationHistoryTests::providerInterestsKeepRealInputsAndIgnoreUnrelatedAncestors`,
`FileOperationHistoryTests::classificationRequestsSurviveProviderReplacementAndRespectCancellation`,
and `WorkspaceMemoryTests::activeMediaFilterClassifiesDirectoryReceiptBeforePublishing`.
Windows and Linux execution and whole-process memory acceptance are pending.

- The Shell catalogue preserves distinct registry source keys and observed dynamic flags when rows share a command ID. This is bounded discovery metadata only: it neither establishes applicability nor authorizes invocation. `FileShellPipelineTests::distinctShellOwnersSurviveCatalogueMerge` covers collision-preserving merge; native packaged sources, legacy source binding and first-frame execution acceptance remain pending.

- Static Shell registry sources retain source-qualified identities inside a single logical choice. Windows verb identity is case-insensitive; group paths remain distinct. For a matching single file/folder scope, first-frame admission requires the completed catalogue and agreement among applicable sources; execution revalidates the exact class and command digest in the helper. Ambiguous or dynamic sources use the native query. `staticShellSourceInvocationValidatesOwnerAndCommand` exercises colliding sources and the Windows page right-click path; `sourceSelectionIsScopedAndInvalidatesDuringRefresh` covers scope, grouped display and changed command. Dynamic and packaged source pre-admission, cold-start prevalidation and physical desktop acceptance remain open.

- Shell association changes require a process-shared message-only Windows observer: SystemFileIcons handles WM_SETTINGCHANGE, while FileShellWindowAdapter tracks per-window directory registration, neither subscribes to SHCNE_ASSOCCHANGED. The observer introduces one native window and Shell registration, no visible UI or worker; it invalidates static-source authority and schedules the existing catalogue refresh. Application shutdown retires all native resources; ownerless association changes still invalidate the retained catalogue. Real notification, failure fallback and memory acceptance pending.

- A nonempty missing directory must never use an invalid model index as a request for the Computer root; all views must preserve the target identity during admission. Browsing the application's own runtime log directory must not cause a read-log-write watcher feedback loop, while real external changes still refresh it. `FolderTabRecoveryTests::browsingRuntimeLogDirectoryDoesNotTriggerReadFeedback` exercises a real log writer and directory watcher. `computerRootHistoryRestoresExpansion`, `unavailableTabWithoutSnapshotKeepsItsOwnView`, `directoryTransitionsNeverPublishAnEmptyOrComputerFrame`, and the startup tree first-frame checks cover complementary ownership boundaries. The supplied update/restart case with an unsaved tab snapshot and missing expanded descendants remains a separate reproduction and acceptance requirement; selected checks passed on both platforms in a run invalidated by concurrent source changes.

- DirectoryMonitor re-arms a lost native subscription once through the existing worker lane, coalesces simultaneous losses, and renews that budget only after a later real change or removal and re-addition. Synthetic loss notifications must not create an immediate re-arm loop. `FileOperationHistoryTests::failedNativeRootCanReadmitAnUnchangedDirectoryList` covers repeated Windows native loss and subsequent real changes; `ignoredDirectoryCanReadmitAnUnchangedDirectoryList` covers Linux removal and re-admission. A provider that silently omits host changes cannot be proven reliable by successful registration; VirtualBox shared-folder host-to-guest input remains a separate real-provider acceptance requirement.

- If native directory notification explicitly reports unsupported, the shared DirectoryFallback owner samples only the visible browser's current and expanded directories, with at most two samples in the existing speculative lane and a two-second pause between completed rounds. Changed signatures feed the same LocalFiles reconciliation as native events; unchanged samples do not publish model rows. Tab switch, hide and destruction retire obsolete demand. `FileOperationHistoryTests::unsupportedDirectoryFallbackOnlyPublishesChangedPaths` covers changed and unchanged samples and cancellation; `externalMappedAliasUpdatesVisibleDirectory` and `unsupportedSharedTabStopsAndResumesOnActivation` exercise an explicitly supplied real mapped-share fixture and an external writer. VMware mapped-share Windows acceptance is in progress; VirtualBox host-to-guest and silently omitted notifications remain unverified.

DWM owns the visible border during interactive resize. WM_NCCALCSIZE preserves the intersection of the old and new client interiors at identical screen coordinates using WVR_VALIDRECTS. Both the composition fill and GDI path preserve that overlap, including when the top-left edge moves while the opposite edges stay fixed. WindowShellTests::compositionFillCoversOnlyGrowth exercises the fill target.
