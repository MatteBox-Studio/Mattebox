# Memory And Performance Contract

AppMenu holds one optional body anchor for the visible popup session and
clears it on hide. Work-area placement uses the painted body before native
mapping; the existing shadow remains decorative. FileDrop reuses its existing
target resolver and outline, with no additional buffer, timer or worker.

File-drag handoff retires the existing SelectionBand before native execution;
no second gesture owner or timer is added. A visible retained tab can publish
topology-preserving rename and reconciliation receipts as row changes using
its already-budgeted row payload. The previous payload lives only through
notification; structural replacements keep the existing reset path.

Surface disclosure uses the existing section widget and one demand-only
180 ms height animation per moving card. Reversal replaces that animation;
completion, hide and section destruction retire it. SmoothScroll remains the
viewport owner. Segment dividers paint directly into the existing backing store.

Inactive adjustment wheel input uses the existing application input filter
and scroll viewport. Delivery uses one stack event per attempted ancestor and
retains no event, target, timer or additional filter.

Cold tree restoration retains terminal child identities only for the current
restoration, drawn from the saved expansion set. Commit or replacement retires
them. Manual refresh holds one success flag and navigation revision until the
current view commits. The existing directory receipts, projection and Toast
owners are reused; no timer, worker, retained frame or polling path is added.

Surface owns a per-instance night gradient opt-out as one boolean property.
FileBrowser's outer Surface uses the opaque Theme::surface fill minus two RGB levels when
disabled; descendant background erasure and tab connection share that owner.
No raster, cache, timer or worker is added; verify both window hosts, themes,
scroll, tab seam and measured single/workspace memory.

ResourceMonitor retains the last valid display values in one shared map of
seven fixed metric keys. Hiding a consumer stops its sampling demand without
discarding its display values; explicit counter disable retires those values.
Raw samples and completions remain authoritative for PerformancePolicy.
No per-window sample copy, retry timer, worker or new sampling lane is added.

Shell command icons share the existing 2 MiB decoded artwork cache. The
menu icon engine holds a shared image reference per live icon and draws into
the common destination; no size-specific retained raster cache or worker.
Theme-provided names use one demand-rendered sample of at most 64 logical
pixels per side before trimming. Menu retirement releases the icon references.
Menu glyph fitting reuses the existing 512 KiB RasterIcons cache, with a
menu-fit key and transient decoding of the existing compiled icon assets.
Zero-opacity Surface elevations retire instead of submitting a shadow widget;
AppDialog keeps its existing backing store and broad shadow. No new worker,
timer or retained raster owner.

Surface hover highlights reuse FieldRaster's 128x16 work tiles and fixed
device-pixel threshold table for alpha quantization after the perspective
transform. No card-sized glow raster, new cache or timer. Native menu icons
reuse the bounded command inventory; visible root updates change artwork only.
Original 7-Zip is a user-invoked detached installed GUI; CRF retains no worker,
handle, list file or password for the handoff.

7z volume creation reuses one destination-local staging directory and archive lane;
at most 9999 numbered paths are committed, with no payload buffering and existing
64-path result publication. Staging retires on completion, failure or cancellation.
Remote directory verification reuses the existing visible-scope fingerprint owner,
two speculative samples and its existing cadence; no additional timer or lane.
Unchanged fingerprints do not reload. Verify fallback/publish lifecycle and memory.

Transfer results associate at most 32 callbacks with existing FileOperations
jobs per browser; completion (including no outputs) takes the callback. A tab
host keeps at most the latest completed deferred destination and 64 existing
output paths until presentation/close/replacement. External selection keeps one
guarded paint receipt of at most 64 paths, each capped at 32768 code units.
Projection refresh uses the existing capture budget and live model fallback;
no additional worker, disk cache, polling timer or raster is introduced.

File result attention shares one pending projection publication callback per
active view, with at most 64 existing result identities; replacement, navigation,
view/projection destruction or publication retires it. No polling, extra worker,
or raster. Panorama's early registry frame reuses the existing capped catalogue
inventory and helper, and the Soft shadow tail modifies the existing stops only.

The retained page-entry frame reuses its existing row payload, wrapped by the
same LocalFileSnapshot model as a tab. Directory reads carry one mutation revision
captured at physical admission. Result attention keeps the existing one bounded
request across a same-view projection reset and resolves it against committed rows.
No additional polling, worker, timer, or persistent row cache is introduced.

Gradient-enabled night cards reuse the 51eb743 field sampler: 128x16 RGBA64
and ARGB32 tiles (24576 bytes), two 128x128 RGBA64 composites (262144 bytes)
keyed by source keys and geometry, and a fixed 8192-byte threshold table.
Scratch is shared on the painting thread, replaced on key change and retired on
day paint or thread exit. Root, day and ownerless paths remain direct brushes.

Night card gradient preview uses the existing 48x48 RGBA64 surface raster with
neutral card alpha fading diagonally from 100% to 40% over the existing background
field. No new raster, cache, timer or worker is added. User visual review is
required before publication; verify title-tab seams, themes, DPI and process memory.

FileViewportFade composites each page or file edge background before applying
the shared fade opacity. Each paint temporarily owns one physical-size ARGB32
image bounded at 16 MiB, released on return; oversized/allocation failure skips
the fade. No image is retained and no worker or timer is added. Multiple visible
bands paint serially on the GUI thread. Verify actual composited pixels, scale,
theme, scroll, page replacement, peak memory and idle retirement on both platforms.

Opt-in Surface perspective owns one effect and one idle animation per enabled
card. Qt's source pixmap is admitted only up to 16 MiB physical RGBA pixels per
card; backend overhead and real process peaks require measurement. Pointer movement
is event-driven. Hide resets motion; disable and destruction retire the effect and
animation. Existing sibling elevation remains stationary. Verify basic text input,
scroll, mixed windows, cancellation and measured cold/work/idle/exit memory on both OSes.

Tree disclosure snapshot contents omit position-dependent Surface background
when the painter device is Qt's existing pixmap rather than the real viewport.
The existing viewport background remains stationary behind native animation;
no new image, timer, worker, cache or extra animation is introduced. Validate
snapshot device identity, native intermediate frames and measured process memory.

Font-cache ordering: QFontCache remains the thread-local owner of
engine data and engines, with unchanged Qt budgets, keys, timer and eviction
policy. Its existing decreaseCache transaction retires only cache-exclusive
engine data before measuring engine references, so stale references cannot
inflate the current usage floor. Live QFont/engine references remain protected;
no new timer, worker, raster or global cache clear is introduced. Windows uses
the project QtGui; Linux continues using its existing Qt. Selected active-font,
multi-window and measured process-memory contracts passed. Physical DPI,
native printing and full contention latency remain separate acceptance.

FileTree paints the existing Surface field into Qt's native disclosure snapshot
region before ordinary drawTree. It creates no additional pixmap, worker, timer
or cache; Qt's existing before/after pixmaps remain the sole animation storage.
The additional background pass is bounded by Qt's requested animation region.
Verify intermediate pixel identity and actual work/idle memory on both platforms.

FileViewportFade owns one passive page-edge observer per shared QScrollArea host.
Each overflowing edge demand-creates one mouse-transparent band of at most
viewport width x the shared header height, painted into the existing backing store using
PixelPaint::edgeFade and the root Theme field. At an endpoint or without overflow
the corresponding band is deleted; with no overflow both bands have zero idle
widget/raster demand. No retained image, timer, worker or native handle is added.
Verify resize, scrolling, hidden pages, nested views, input, mixed-window and
measured process memory, including cold, churn, work/cancel and exit/reentry.

Source-only ThemeAppearance::nightCardGradient selects the established uniform
night card (false) or a bounded three-RGB-level neutral diagonal gradient (true).
It reuses the existing 48x48 RGBA64 surface/card images and horizontal strip;
no new image, cache, worker, timer or halo is introduced. Both settings require
separate rebuilds and frozen Windows/Linux field, title-tab connection and measured
single/workspace memory acceptance; physical compositor parity remains separate.

Folder-tab detach diagnostics use one process-wide atomic sequence and one
stack elapsed clock per admitted call, copied only into its existing completion
callback. Logs are bounded scalar states and durations, never paths or row data;
no timer, worker, cache, native handle or extra queue is introduced. The real
context-menu to exported ZIP test must verify correlation and failure/cancel
outcomes; measured cold/churn/concurrent and cancellation memory remains required.

Avatar crop reuses ImageView with one at most 1024x1024 decoded raster and one
256x256 apply output plus PNG encoding scratch; the shared DocumentPreview
scheduler owns decode cancellation. AppDialog owns temporary content, released on
apply/cancel/destruction. No extra cache, timer, native handle or worker is added.

Night decorative coverage uses one process-shared immutable 48x48x3 uint16 table
(13824 bytes) for bounded exponential lobes; exponentials run once, not per paint
or palette update. Peak authored blend changes from 85 to 90 percent and lobe
axes grow 40 percent from the original .32/.255 to .448/.357. Existing raster dimensions and day path are unchanged.
Verify night hue/brightness bounds, day pixel identity and measured memory.

SmoothScroll owns optional dynamic-page bottom compensation through one spacer
in the current QScrollArea content and scalar height/position state. Explicit
layout mutations preserve the scroll position; upward scrolling releases only
the consumed compensation. Content replacement invalidates the weak owner and
spacer reference. No timer, raster, worker or saved hidden widget is introduced.
Validate repeated collapse at maximum scroll, upward release, content replacement,
resize and measured single/workspace memory before accepting this behavior.

FileTable CardList uses a non-opaque viewport so its parent Surface supplies the
background and outline. FileDelegate clips cell ink inside the rounded stroke;
there is no widget region mask, retained image, worker or timer. Standard tables
retain opaque viewport painting. Verify the outer corner pixels with and without
a selected last row, scroll/resize, DPR and single/workspace process memory.

The Windows project DirectWrite lazy-kerning implementation keeps Qt's existing
font engine and cache as owners. One flag per engine records whether its existing
legacy pair table was loaded; before demand table storage is zero, after demand
Qt's existing font-dependent allocation and engine lifetime apply. The existing
recursive font-database mutex serializes access. No extra worker, timer or
global cache clear is introduced. Selected automated mixed-window and memory
contracts and concurrent first demand passed; complete font-cache eviction,
contention latency, native print and physical presentation remain separate.

SurfaceElevation may own one additional mouse-transparent edge fragment when a
visible shadow intersects the navigation boundary. It is bounded to the shadow
spread times the visible card height, clipped by the page viewport; no retained
image, worker, timer or native window is added. Ancestor move/resize/show/hide,
scroll and reparent invalidate it; hide or destruction retires it. Concurrent
pages have one fragment per intersecting live Surface; measure backing-store and
widget overhead rather than treating the geometry bound as process memory.

Interactive Surface reuses its existing elevation owner and one sibling shadow;
hover multiplies the theme-specific base strength by 1.8 in both themes.
Leave, disabling the opt-in, hide and destruction restore or retire the existing
shadow. No timer, animation, new raster or worker is added. Verify clipping,
mixed-size windows, cancellation and measured cold/work/idle process memory.

Dynamic page layout acceptance: additions, removals and disclosures must preserve
the geometry of unrelated earlier content in the real resizable scroll host, at
both fitting and overflowing viewport sizes. Tests exercise repeated transitions
and compare actual geometry, not just size hints or standalone widgets. Extend
this acceptance to each new dynamic page; static ownership gates cannot prove it.

StatusBadge retains one bounded caller-supplied caption and enum per live badge;
its pill and dot paint directly to the existing backing store. FileDelegate's
opt-in status role paints one dot per visible row without widgets or rasters.
StatusBadge shares its translucent fill and font metrics across both states.
Console card layout opts into two existing-layout metrics owned by Surface;
its headerless list uses the existing FileTable model, FileDelegate status
dot and visible row commands. No new per-row widget or resource owner is added.
Console group widths reuse the overview's shadow inset; status cells use one
shared implicit QFont value in the existing model roles. Scale refresh replaces
those values in place; no new worker, raster, cache, timer or widget is added.
Compact labels may opt into Theme's unhinted font request. Qt remains
the sole glyph raster/cache owner; the request can select a distinct native font
engine under existing Qt eviction. No app-side raster or cache is retained.
FileTable reserves existing ActionButton maximum confirmation widths in its
visible row command column and retains the layout's horizontal alignment. It
reuses the existing visible-row scan and header fitting, without retained buffers,
new timers or workers; narrow viewports may require horizontal scrolling.
the avatar and badge size changes add no widget or raster. The day card tint
reduces head saturation at the existing HSL lightness and reuses the same
shared field and weight table, with no change to paint or allocation bounds.
The avatar status circle uses the same direct painter at a 10-unit fill diameter;
its ring, lifetime and resource demand are unchanged.
Night avatar face and outline use two paint-local Theme gradient brushes in
the existing pixel-aligned circle. List hover mixes the existing hover and
surface colors without changing menu or button hover. Panorama application
glyphs use the same menu fit and bounded RasterIcons cache as AppMenu.
Flat Primary buttons and selected sidebar buttons resolve idle, hover and press
through the same color-only resolver.
SideNavigation and SegmentedControl share SelectionSlide, with at most one
demand-only 180 ms animation and two rectangles per visible control. It slides one
flat selection background, retargets from the current frame and retires on
completion or hide. No page snapshot, new widget, worker or timer is retained.
ActionButton admits one existing ActivitySweep consumer only for a visible valid
avatar status. The process-shared 1500 ms clock also paints the reusable pulse;
the 1.85-times outer ring is painted in the existing glow host backing store.
No additional clock, raster, widget, worker or cache is added. Hide, invalid
status, reparent or destruction retire the consumer; clipped/minimized windows
do not demand clock ticks. Validate concurrent consumers and measured memory.
Night avatar glow shares the existing RGBA64 highlight work tiles and device
quantization; it retains no avatar glow raster and adds no animation or timer.
The console page paints the shared ActionButton glow into the existing backing
store behind the compact 68-unit button, using a 42-unit vertical reach and a
1.17 horizontal stretch independent of layout and hit geometry.
Avatar/profile geometry, visibility and theme changes
invalidate paint through existing events. The centered disc and initial stay in
the button; no extra widget, backing store, glyph image or glow raster is retained.
StarfieldWidget invalidates the host background only when its shade changes;
steady animation keeps its existing overlay repaint and cadence. No new timer,
cache or worker is needed to suppress the duplicate host invalidation.
TemplateWindow prepares the outer layout first and explicitly walks the page
subtree once at its final viewport size. Starfield reuses per-frame dimensions
and easing factors in its existing simulation, with the same particle budget,
animation cadence and paint paths. Neither adds retained data or a timer.
File-page retirement bounds synchronous row capture by the existing decoded
snapshot budget before formatting oversized directories, and checks the same
cost while building rows. An over-budget capture publishes no partial tree;
the existing streamed tab snapshot remains eligible. No additional cache,
worker, or retained widget is introduced.
No worker, timer or cache is added; badge and role data retire with their owners.
Verify theme, DPI, model churn, mixed windows and actual process memory.

ConsolePage owns its fixed page controls and requests image work through the
existing DocumentPreview scheduler; page hide cancels work and destruction retires
widgets. The shared ResourceMonitor owns system CPU/memory sampling on its
existing one-worker lane and timer only while a visible console demands it;
CPU requires two successful samples. FileVolumes owns disk capacity. Avatar
input is limited to 16 MiB, its helper result to 256 pixels per side, and its
encrypted PNG record to 512 KiB before base64. One atomic encrypted record is
replaced or emptied, not a set of avatar cache files. Failed replacement preserves
the previous record. Actual helper peak, decode scratch, process memory and
latency require measured acceptance on both platforms.

Console entry uses a single system-volume request on the existing capacity lane
with a shared 30-second admission interval and no periodic timer. It reads the
existing capacity cache passively; a successful This PC system-drive sample
also satisfies this admission interval. Passive browser reentry reuses topology
for 30 seconds; explicit refresh and topology change retain their existing path.
This PC retains its all-volume path. Durable
tab capture permits at most one automatic restart per invalidated capture chain;
subsequent requests from real view/content changes may start a fresh capture.
Tree copy retains at most one same-parent path in the originating FilesPage,
cleared by selection, navigation, view or clipboard changes. Existing paste and
copy collision handling own the operation; no extra worker or timer is added.
Preview imports replace content on the existing TextOnlyDocument rather than
preserving the previous QTextBrowser insertion format. The existing zoom stays
on the panel; no extra document, cache or worker is allocated.

FileViewportFade owns two stationary mouse-transparent sibling masks per live
view. Each uses PixelPaint's shared card-background alpha curve, with geometry
derived only from the actual viewport and existing header/footer heights. Native
scroll-copy cannot translate these siblings. Within one header height of the
scroll origin, the top mask paints only the clipped part of the first row via
the existing delegate, branches and native disclosure frame; model, selection,
hover and animation invalidate that bounded band. Elsewhere rows are never
projected. The parent view retires both masks and the owner. Header/footer
layout remains unchanged. The existing SelectionBand handles bare-footer row
clicks; the fade owner tracks only the current pointer and one covering widget,
and disconnects them with the view. Footer controls retain their input. No timer, worker or retained raster is added;
the existing root backing store composites the two bounded bands. Verify native
scroll/animation frames, foreign-background rejection, resize/DPR, input and
measured single/workspace peaks before claiming visual acceptance.

Theme owns one public `nightSurfaceLift` used by both the authored night card
field and active tab face. Its value is 6 instead of 9, darkening both while
preserving hue, alpha, fields, outlines, geometry and all day
colors. It adds no raster, cache, worker or timer. Verify exact active-tab/card
edge agreement, night field bounds, day pixel identity and all UI scales.
`Theme::nightPreviewSurfaceLift=8` is consumed only by Surface's public preview
semantic, while ordinary cards and active tabs remain at 6; it adds no private
preview paint route or resource.

Exact Shell context plus group identity owns a bounded 512 KiB submenu snapshot
cache. Reopened popups and foreground opening reuse a completed or active
speculative result instead of repeating QueryContextMenu; provider results remain
selection-scoped. Each pending branch in the displayed root is submitted to the
existing single-worker prefetch lane. Up to 28 submenu jobs may be admitted by
prefetch and 32 total; four slots remain available to foreground admission.
Closing a popup cancels owned work, with admission released when its runnable
retires. Root discovery uses its existing separate lane. Registered catalogue commands may carry one bounded native icon
read during existing helper discovery. RuntimeLog's owned directory is excluded
from LocalFiles directory subscriptions, preventing log writes from triggering
their own tree reloads. FileTree restores its 60 ms native animation owner on
actual pointer disclosure and after delayed child admission. No new worker or
timer is added. Verify cache isolation/invalidation, icon failures, log deletion,
network/local disclosure and measured work/idle memory.

Archive BrowserPage reuses FileDocumentPreview and DocumentPreview's existing
two-worker scheduler. One selected non-directory, non-link member may be read
from the verified bundled archive backend directly into at most 8 MiB of worker
memory; no plaintext temporary file or disk cache is created. The member bytes
and copied archive password are overwritten on completion, failure or cancel.
Selection replacement, preview collapse, page destruction and application exit
reuse DocumentPreview cancellation. The decoded result retains the existing
preview image/text limits. Validate text/image members, encrypted archives,
oversize/link/directory rejection, rapid selection, close/cancel, no plaintext
temp artifacts and measured single/workspace work and idle peaks on both OSes.

FileImageCacheStore owns requested-size icon receipts for both single and batch
reads. Single reads now apply the same existing post-decode icon limiter before
returning; image-preview receipts and persisted originals remain unchanged.
The source decode may coexist briefly with one requested-size output; no new
cache, worker or timer is added. Validate alpha/aspect pixels at 64/128/256,
authenticated and legacy reads, cancellation, first frames and process memory.

SystemFileIcons passively preloads persistent artwork at at most 64 physical
pixels; explicit presentation preparation retains its demanded 128/256 pixel
disk decode before readiness. The shared 4 MiB cache, keys, source validation,
workers and cancellation remain unchanged. No timer or second cache is added.
Verify large persisted artwork promotion, first restored frames, multiple sizes,
and measured cold/idle/work memory and latency on both platforms.

Explicit LogExport owns one demand-only resource snapshot in support-info.txt.
It samples existing cache and mapped-raster counters, visible image backing
stores and, on Windows, up to 128 process heaps via HeapSummary. Collection
creates no worker, timer or retained cache beyond the existing export; its small
JSON and fixed heap-handle array retire after export admission. Heap failures and
incomplete samples are explicit; nominal cache and heap costs are not resident
bytes, and GPU/other allocations remain unattributed. Validate the actual ZIP,
privacy, export cancellation, GUI latency and measured process memory on both OSes.

Requested Shell submenu reads skip unrelated association discovery and synthetic
root commands; failures cannot become an unrelated successful chooser. Existing
helper, speculative and foreground ownership is unchanged, with no new worker,
queue, timer or retained children. Third-party initialization is still unbounded
by this optimization. Verify ordinary menus, requested groups, cancellation,
failure and measured process-tree peaks on both platforms.
Static catalogue sources may provide only pre-root provisional admission. A
completed current native root vetoes any source that it did not admit; this
prevents generic registry capability from leaking specialised commands into an
inapplicable selection. Existing source identity, context generation and helper
routes are reused, with no cache, worker or timer. Verify generic/specialised
scope transitions, late root receipts, cancellation and native invocation.
An open file-context popup owns an immutable root snapshot. Late context stages
warm shared state only for a future popup; only the already-present pending
submenu may replace its own loading child. No post-popup root insertion, layout
change or provider-timing-dependent applicability is allowed. This reuses the
existing AppMenu/popup session and submenu owner with no new queue, worker,
timer or retained row copy. Verify file/folder/mixed/background roots, delayed
receipts, repeated opening, child completion and actual memory churn.

Saved Shell submenu pending rows reuse their existing selected descriptor or
shared catalogue artwork, and an already visible AppMenu command can receive
fresh native artwork without replacing its row. The existing encoded artwork,
2 MiB native-menu icon cache, bounded context inventory and popup ownership
remain unchanged; no helper, worker, timer or additional retained cache is
introduced. Test cold pending roots, late native artwork, applicability,
popup retirement and measured cold, mixed-window and cancellation memory.

SystemFileIcons is the shared publication owner for individual and batch native
artwork receipts. Empty or failed artwork never replaces an existing raster;
an existing matching-content raster may remain provisionally visible and be
admitted for the current revision. A changed item stamp cannot inherit that
admission, while a successful current receipt replaces it. The existing 4 MiB
LRU, worker lanes and cancellation remain unchanged; no additional retained
raster, helper, timer or cache is introduced. Validate empty and stale receipts,
different stamps, successful replacement, refresh across views and measured
single-window/workspace work, cancellation and idle process memory on both OSes.

An invalid retained directory projection falls back through FileBrowser's
existing LocalFiles owner. One boolean coalesces model-reset recovery, and at
most one recovery callback is queued at a time. It may retain a directory
string (at most 32768 characters) and an existing
deferred receipt until delivery or browser destruction. The filter blocks the
whole unrelated hierarchy while the root is unavailable. No timer, new worker,
window or persistent cache is added. Validate all view modes, delayed and failed
receipts, normal retained startup and measured single/workspace memory.
The existing FileViewFilter stores one additional boolean and temporarily
disables recursive traversal while the target root is unavailable, restoring
the view's previous recursion policy when it becomes available.

The existing FileBrowser dirty-paint tracker reports a populated root that differs
from the current nonempty directory once per view. Only an anomalous view adds a
boolean dynamic property and bounded Qt metadata; view destruction retires it.
The report uses the existing runtime log, without a timer, worker, cached frame or
additional connection. Verify reporting, ordinary startup, and measured
single-window and workspace memory on both platforms.

The first-use preview notice reuses BrowserHints' shared startup readiness and
the existing NoticeTip popup anchored to FileDocumentPreview's toggle. One
persisted completion key is shared across windows; each unfinished preview owns
at most one NoticeTip with its existing idle expiry timer and one demand-only
bubble. Programmatic opening hides the bubble but does not complete the hint;
only opening through the toggle completes it. Hide, completion and destruction
retire the bubble; the toggle owns the notice and its connections. No extra
worker, timer lane, raster cache or retained preview is introduced. Validate
delayed readiness, placement, cross-window completion, hide/reentry and measured
cold, single-window and mixed-window work/idle/exit memory on both platforms.

FileTree owns Qt's native disclosure animation, setting the existing Qt private
animation to 60 ms through its one shared view owner. The build uses Qt's matching
WidgetsPrivate target; this is version-coupled to the installed Qt SDK. The Qt
view owns its before/after pixmaps, each at most twice the remaining viewport
height times viewport physical width at four bytes per pixel, plus Qt pixmap
overhead; idle demand is zero. FileViewportFade reads the same active pixmaps
and position for both header and footer, without copies or an independent motion.
Restoration and unloaded-branch rejection remain synchronous. Interruption,
model replacement and view destruction retire Qt-owned work; no timer or worker
is added. Verify loaded/unloaded expansion, reversal, failed receipts, every-frame
edge and tab restoration, mixed viewport sizes and measured work/cancel/idle
process-tree memory on Windows and Linux.

AppDialog paints one additional 120-design-unit broad soft shadow in its existing
overlay backing store, clipped by the owning window. WindowShadowPaint owns the
shared edge and radial gradient route used by PopupSurface hints and the Soft
variant; their parameters are independent. No new retained raster, widget, worker
or timer is added; the normal Surface shadow remains.
Panel hide, close and handoff suppress the broad layer. Verify light/dark pixels,
fractional scaling, window clipping, retained-popup composition, handoff and
measured concurrent-window peak/idle memory; the existing backing-store paint area
increases and nominal source size is not measured process memory.
The reusable Soft shadow profile starts at the actual body edge and fades to zero
with the existing monotonic edge/radial gradient; it changes neither existing
Popup nor Surface geometry and retains no destination image.
The requested 60 ms tree animation is not yet implemented: the Windows Qt 6.11
native animation object reports its default 250 ms and ignores the style hint.
The native snapshot is independent of the header/footer projected rows; frame
equivalence and actual process memory remain open, including both edge bands.
AppMenu uses the existing Soft gradient in its own alpha backing store with a
28-design-unit inset; AppDialog's broad shadow is shifted down by 12 design units.
The Soft profile also paints the rounded body at its inner gradient opacity, so
an offset or translucent consumer cannot expose a hollow strip; its owner paints
the actual surface above this shadow. Gradient edge/corner bands do not overlap
the interior fill. The hint gradient route remains hollow and unchanged. The
menu applies half of its previous day depth and 40 percent of its previous night
depth; the dialog retains its own depth.
No retained raster, native handle or animation is introduced by these changes.
Verify anchors, cascade boundaries, shadow dismissal, both themes, window edges,
mixed window sizes and measured process memory on Windows and Linux.

ProxySettings owns at most 32 ordered persisted routes and the explicit direct
switch; ProxySettingsCard owns only its visible row widgets and one existing
SettingsCommit timer, retiring them on page destruction. Route lists are read on
demand and never cached. The existing update worker tries routes sequentially,
preserves its bounded retry and cancellation rules, and resumes an existing sink
before switching. Configuration changes abort stale work; no fallback to direct
is permitted unless explicitly selected. Validate migration, route failure,
switching during transfer, direct mode, cancellation, row churn and measured
single-window/workspace peaks and idle memory on Windows and Linux.
The proxy row uses the existing ActionButton confirmation animation, allocated
only while the user arms or dismisses deletion and retired afterward. CheckBox
uses its indicator width for empty captions without extra state. Verify confirmed
and cancelled deletion, reflow, scale, keyboard, page retirement and memory.
Each visible proxy row owns one layout slot; confirmed removal immediately retires
its settings identity and controls, and its empty slot uses one 180 ms Qt animation
to shrink through the existing layout. Up to 31 simultaneous retirements are
bounded by the 32-row admission limit; no raster, worker, cache or timer is added.
Each slot and animation is destroyed on completion or page destruction. Verify
rapid multiple removals, hide/reentry, resizing, scale, ordering, process peaks
and idle retirement on both platforms.

Icon-cache reads use an authenticated snapshot without the writer lock only
when the encrypted index binds the sealed record with its SHA-256. A bounded
batch reads its shared index once and rechecks it once, not once per image.
The worker checks the same index and sealed digest again after decode; older
records without that binding still use the locked route. New writes retain the
existing index schema and store one digest in its encrypted metadata, so older
readers remain compatible. A transient read retains one index at most 256 KiB,
two sealed records at most 1 MiB each and one existing-size icon raster per
worker; the decoded preload list remains within its existing budget. No timer,
thread, helper or persistent decoded cache is added. Verify replacement races,
legacy entries, association invalidation, first-frame pixels and both platforms.

On Linux, PerformancePolicy owns at most one asynchronous allocator compact.
Its detached pthread reserves 256 KiB of stack and owns one close-on-exec
eventfd duplicate and one transient job; the GUI owner has one eventfd, one
QSocketNotifier, and bounded before/after counters. Procfs sampling uses one
256-byte line buffer after the allocator call returns. Completion retires the
descriptors and worker; owner destruction never joins it, and an in-flight libc
call is not cancellable. Automatic idle admission uses the existing monitor and
cooldown, requiring at least 2 MiB releasable and pressure or recent clean
reclaim. Disabling automatic cleanup suppresses further automatic work. Clean
PAGEOUT remains on its existing separate path. Verify worker blocking, single
flight, completion sampling, disable, owner destruction, shutdown, recovery,
process-tree memory and GUI allocation latency. Background allocator locks can
still delay concurrent allocations; isolated timing does not establish a bound.

FileReveal uses one process-wide lane of four workers with at most eight queued
or running helper operations across all owners. Each active worker owns at most
one disposable helper; helper startup and waiting run off the GUI thread. Two
blocked workers leave two slots for unrelated operations. Saturation returns an
explicit busy failure rather than silently dropping an accepted request. Each
helper response is limited to 64 KiB and stderr to 1 MiB, with the existing
120-second helper safety timeout. Owner destruction cancels its request and
suppresses late receipts; a queued cancellation retains its admission slot until
the worker retires it. Idle workers expire after one second. No new timer,
window, or path cache is retained. Process creation and operating-system cleanup
do not provide a proven strict shutdown latency. Verify unavailable paths,
multiple owners, bounded admission, unrelated local receipt and shutdown on both
platforms; actual Explorer activation and selection require native acceptance.

LocalFileSnapshot captures already-known volume capacity for ancestor nodes
without starting a capacity query when the visible root is an ordinary folder.
Only a This PC snapshot may request missing capacity: the volume rows are then
actually presented. FileVolumes remains the shared owner and retains its
existing bounded cache and isolated probes; no extra cache or worker is added.
Verify ordinary tab capture, Computer-root capacity and first-frame restoration
on Windows and Linux before comparing process-tree peak memory.

An active tab can refresh its existing first-screen value after a dirty view
paints. Each WindowFolderTabs owner has at most one queued refresh, tied to its
current browser, view and activation generation. It uses the existing 512-row,
256 KiB uncompressed capture limit and existing 32 KiB per-tab / 256 KiB total
encoded budgets; it retains no additional preview or timer. A SHA-256 signature
binds new previews to the saved directory, expansion, mode, sort, filter, zoom
and scroll state. A failed capture cannot retain a mismatching signed preview.
Legacy unsigned previews remain readable until a capture detects a state change.
Each capture still builds temporary metadata and compressed bytes on the GUI
thread; rapid scrolling and large trees require latency and process-tree memory
acceptance, and bounded storage cannot guarantee every tab has a first frame.
An expanded tree cache miss retains one flag in FileBrowser: the existing proxy
exposes no target rows until the saved branch receipts settle. The tab identity
does not wait for network reads. A valid late snapshot can still supply the
whole frame. Retained metadata follows row replacement; the old per-row live
metadata sets and subscriptions are removed. No new worker, timer or cache.
Retained projection admission and tab identity use the existing structural
commit, independently of icon readiness. File menu activation reuses its
captured identities instead of retaining a second set of persistent indexes.
Correlated diagnostics retain a scalar request and first-paint flag per popup;
no timer, worker, image or secondary cache is added.
During the existing sidebar-width animation the browser retains its dirty flag
without capturing each transient viewport size. The splitter's state signal
requests one final paint after the animation stops; a tab switch still captures
its outgoing view immediately. Reversal, view retirement and ordinary window
resizes retain their existing routes. No new timer, worker or retained preview
is introduced; verify actual capture counts and first-frame contents in both
platforms before attributing latency improvements to this change.
Directory nodes mark partial first-screen baselines in their existing flag
group; off-screen rows found during their first complete live receipt are not
treated as new. Known-row metadata changes and removals remain actionable.
Complete disk snapshots and subsequent complete live receipts establish full
baselines. The marker retires with its node and adds no directory cache or timer.

Tree expansion intent belongs to the browser state, not to transient model
rows. FileDirectoryModel marks only its existing cache-retirement transaction;
its row removal and collapse notifications must not erase expansion intent.
Real deletion and explicit user collapse still erase the corresponding intent.
During source-model rebinding, a source index is mapped only when it belongs to
the proxy's current source; a temporary mismatch must not install an empty
root. This uses one scoped boolean and existing state, with no new worker,
timer, retained directory cache or network wait. A fast untrusted directory
receipt must not replace previously trusted path spelling.

SystemFileIcons shares pending artwork only when icon identity, physical size,
content stamp and cache-only policy match. At most 128 identities are tracked,
with 16 completion callbacks per identity; overflow uses the existing separate
worker path. Joined consumers release their captured callbacks on owner
destruction, and revision invalidation and shutdown retire all matching state.
This does not add a worker, timer, helper or retained image. Different requests
continue independently so slow paths cannot hold unrelated keys. Verify exact
sharing, mismatches, owner destruction and failure on both platforms, plus
actual process-tree peaks and first-frame/icon correctness on the real entry.

The Linux shell helper owns Thunar custom-action discovery. It reads the first
XDG configuration file with a one MiB input limit and at most 256 actions;
its action records and XML parser retire with that existing helper. Selection
matching and invocation run in the same isolated helper as GIO commands. It
re-reads the file on invocation, expands supported file fields using GLib shell
quoting, and never passes a selected path as unquoted command text. This covers
configuration-defined UCA actions only, not arbitrary thunarx binary plugins.
Verify user/system configuration precedence, selected type and name matching,
safe argument boundaries and cancellation on Linux.

PerformancePolicy reuses ResourceMonitor's existing heartbeat to evaluate idle
Linux memory even when no window or page settlement occurs. It allocates no new
timer or worker; busy work still defers reclamation. The Linux dirty-resident
threshold and separately eligible private-clean PAGEOUT mappings retain their
existing semantics. A single timestamp bounds repeated clean-map attempts by the
existing 60-second cooldown and post-reclaim growth rearm, except for a new system-pressure episode; PAGEOUT
success is not evidence that resident memory decreased. Validate the heartbeat,
pressure override, disabled switch and actual process memory on Linux.

FramelessWindow owns the independent Windows external-shadow admission boolean.
Windows capability admission selects the system-shadow route for qualifying
systems; successful capability and DWM calls do not prove visible system shadow.
The explicit shadow overrides and bounded native result logs support diagnosis;
per-window DWM admission failure falls back to the existing external shadow.
The process retains at most 1024 UTF-16 display-description characters in its
immutable diagnostic facts. Capability discovery enumerates display descriptions
and queries DWM composition without creating a D3D device: creating a hardware
device solely for admission can keep hybrid-GPU driver allocations resident after
the COM objects are released. DWM admission uses the existing window handle; failed admission destroys
the candidate before the existing translucent external-shadow route is created.
No worker, timer or additional persistent native handle is introduced. The shared
external-shadow controller owns and retires its existing bitmap and window.
System-shadow visual and native gesture acceptance remains separate from the
capability matrix. Verify window-shell, shadow-cache and single/workspace memory
contracts on both platforms and actual system-shadow presentation on Windows 11.
If a system-shadow window cannot set a native border, it owns one existing
CornerClip widget and its perimeter mask until window destruction; it creates no
new full-window raster, timer, worker or native surface. Its square contour reads
the native client rectangle once per outline paint, using stack storage, to align
the existing painter with physical window bounds at fractional scale. A native resize flag
candidate did not correct the observed live resize and is not retained.
While a system-shadow native client grows ahead of QWidget, the window owns two
cached QColor values for content and outline, four sampled edge colors, four last-observed
edge colors, ten bounded-lifetime counters and one previous client rectangle. Counters
are reset at native size/move entry and summarized once on exit; no per-frame log is written.
The native client DC is released in the same message. Before a size change, one pixel two physical
pixels inside each expanding edge is sampled from the actual client content; failed samples fall
back to the theme color. A stack-allocated one-pixel opaque DIB fills newly exposed client
bands with the corresponding edge color based on physical screen-coordinate overlap, excluding the outer pixel. If native border color is
unavailable, the same DC also replaces displaced fallback outline pixels with content color and draws the
cached transition-synchronized outline on the new physical edge. The same opaque DIB
is used for those fills; if the transfer fails, the previous stock-brush operation
is retained as a compatibility fallback. The pixel and bitmap description live on
the stack; no retained raster or native handle is added. No Qt paint message is
consumed. Retired windows release the state with their existing owner. These
native pixels and ordinary Qt repaint remain separately verified from compositor
presentation and actual pointer-resize acceptance.
For the same fallback, a native size change that rounds to the existing Qt widget size
repaints only the already masked outline synchronously, guarded against reentry; Qt's
ordinary resize owns all other sizes. This adds one boolean per window, no timer or
retained image. Native gesture timing and presented compositor frames remain separate
acceptance from the controlled resize probe.
During an active native size/move session, a system-shadow Widgets window opts
into the project's Qt backend synchronous geometry delivery on size change.
One thread-local boolean rejects reentrancy and otherwise uses Qt's normal queue;
no timer, extra thread, image or persistent native handle is added. Geometry,
state changes, pointer gestures, mixed DPI, responsiveness and process memory
remain required independent acceptance; probe success does not certify them.
System-shadow mode samples the first real content pixel inside the authored outline.
The sampled color is supplied to the native host and the temporary growth fill;
system-shadow resize presentation acceptance remains open. The shared
translucent outline is composited over the sample and passed to DWM for the
newest outermost contour. It reads the existing image without a screenshot; format conversion
can temporarily allocate up to 9216 pixel bytes, with no retained raster;
one per-window theme signal connection updates the native border when colors
change and retires with the window. A single system border color approximates
the spatially varying field and is not claimed to match every edge pixel.

The file-selection host accepts one bounded newline-framed request without
waiting for pipe EOF, while retaining EOF compatibility for existing clients.
The existing disposable helper, pipe, and one-megabyte request limit own this
operation; no additional worker, timer, or retained buffer is introduced.

The tab strip admits an initial file-drag entry in its gap only when at least
one tab can accept the offered operation. Subsequent movement and drop use
the actual target tab and existing file-operation owner; no new drag cache or
worker is retained.

The authorized Windows native gesture harness holds one read-only native handle
that denies executable replacement between a non-GUI capability probe and child
startup; it closes that handle immediately afterward. Its interactive entry owns one
process-lifetime QTemporaryDir via RuntimePaths and bypasses real-user migration,
single-instance forwarding, desktop registration and update checks. The harness
owns one temporary parent under build/verification and removes it after the owned
process exits, including timeout cleanup. Show-menu mode retains its visible
process and relies on the process-lifetime temporary root. No timer, worker or
cache is added to normal application execution. Verify the fail-closed probe,
normal retirement and unchanged source/installed configuration hashes.

FileBrowser retains one boolean while restoring a previously unavailable tab's
viewport. It preserves the saved identity through directory admission and
releases it on user viewport intent or the next restoration; no extra rows,
worker or timer are retained. Verify recovered anchors and user scroll on both
platforms alongside the existing frame and workspace memory contracts.

The folder-tab cache reader admits the previously persisted authenticated CRF1
envelope as an upgrade input. The existing single cache worker bounds the legacy
envelope to 257 KiB and decompressed JSON to 4 MiB, then applies the same snapshot
row validator. Reading retains no additional idle state. A successful later capture
atomically replaces the old file with the current chunk format; failed writes and
authentication retain the original. Verify offline restoration, token binding,
corruption and cancellation on both platforms.

FileManagerChannel also carries a bounded activation request for the existing
main window. One service thread owns its local socket server, with at most eight
peers and eight pending requests. It starts before window initialization, dispatches
accepted requests to the GUI through a weak receiver, and stops and joins on exit.
It retains no window, timer or filesystem cache. Concurrent launches must admit only one listener and forward to it.
Validate ordinary activation, forwarded paths, startup races and process exit.

FileStarResults owns explicit recursive-filter refresh completion, alongside its
existing search generation. At most 32 weak-owner callbacks wait for the latest
generation; superseded scans retain no additional worker, timer or result copy.
Destroyed owners are skipped; completion, a later request or model retirement
releases their callbacks. Failed reads retain their original receipt for the shared Toast.
Verify repeated refresh, failure, replacement and cancellation alongside the
existing recursive-search and workspace memory contracts.

FileBrowser's existing tab-preparation transaction also retains its one current
target identity (at most 32768 UTF-16 code units, implicitly shared with the
tab state). Superseding, completing or cancelling that transaction clears the
identity. It classifies directory failure feedback and introduces no worker,
polling, timer, cache or filesystem access. Verify old and current targets,
explicit disclosure and window exit along with the existing tab resource checks.

FileDirectorySnapshot adds one network-classification boolean to its existing
failure receipt, determined by the isolated reader without opening a share for
classification. FileLocations formats feedback from that receipt and lexical
UNC paths only; formatting does not probe the filesystem or a mapped drive on
the UI thread. LocalFiles may supply the already-cached network-drive kind from
its volume root when an interrupted helper supplies no classification. No
retained cache, worker, timer or native handle is added.
Verify missing, permission, mapped/network and unknown receipts, including a
disconnected-path responsiveness check and real native/remote acceptance.

FileOperations uses the existing bounded runtime log owner for transfer receipts.
Each admitted copy or move logs its destination and source count, followed by at
most 32 source paths. Completion logs the outcome and at most 32 output paths.
The runtime logger retains its bounded queue and shared daily-file retention; no transfer
history, cache, timer or worker is added. Exported diagnostics may contain names
in filesystem paths. Larger selections and paths exceeding the logger's record
limit are explicitly outside complete path-level diagnostic coverage. The same
logger records deletion admission and result and at most 32 native start and
completion callbacks, plus the file attributes already read by the worker. Four
counters and one operation identifier live only inside the existing native job.
Progress callbacks log at most five increasing quarter milestones without
introducing polling.

FileDelegate owns rename selection for both inline editor variants. It selects
the file name up to the last non-leading, non-trailing dot; folders and names
without such an extension select the whole name. It creates no retained state,
worker, timer or cache. Verify selection and actual rename in every view, plus
unchanged-name, input method and editor lifetime behavior.

FileShellCommands retains one structured native command receipt only until the
existing completion callback. The Shell helper uses the existing two-invocation
limit and bounded response frame; it adds no worker, cache, timer or native
handle. Windows network and Shell errors carry their native status and a bounded
system message. Root menu discovery and final invocation share the same mapped
drive command identity. A failed non-forced disconnect never forces open files
closed; verify busy, missing, normal and cancelled outcomes without disturbing
user mappings.

FileDrop owns the completion action shared by file views, breadcrumbs and folder
tabs. On Windows a move admitted to the existing transfer worker returns Qt's
TargetMoveAction, so the native source does not independently remove the file.
Copy and non-Windows actions retain their existing semantics. No timer, worker,
buffer or retained state is added. Verify native external and internal moves,
copy, cancellation, failure and source/destination bytes on the real entry.

Permanent investigation history and corrections live in
[memory_optimization_journal.md](memory_optimization_journal.md). Keep findings,
measurement provenance and rejected routes there; disposable artifacts are not
the sole owner of project knowledge. A missing raw capture means evidence must
be revalidated, not that a recorded result becomes a current acceptance pass.

## Workflow Parity Acceptance

Reference parity is verified by public entry and state transition, not by matching
feature names. Each affected workflow row must name its reference/public owner,
success, failure, cancellation, retry and reentry outcomes, the resulting UI/task
state, and executable checks on current inputs. Explicitly mark unverified or
product-specific boundaries. Reference provenance and intentional differences
remain authored evidence; a green subset never certifies the entire matrix.
When one transition fails, audit its shared caller family before publication.
Progress text must describe the actual operation/route; an unverified local input
cannot publish a downloaded state or suppress unrelated update attention.

## Resource Review Before Implementation

FileDirectoryModel owns the pending and committed four-bit media classifications
alongside each existing live directory node. Staging never changes the visible
value; a source generation invalidates staged work when rows or names change.
Commit and cancellation touch only the existing node collection. No names,
worker, timer or persistent cache are added by this storage. This is the storage
primitive only: integration must separately bound batches, preserve old filter
results, handle old snapshots and verify provider generation before publication.
LocalFileSnapshot keeps its committed and pending bytes in instance-owned arrays,
at most one byte per snapshot row each; immutable shared snapshot data and the
persisted record remain unchanged. Both arrays retire with the model instance.
Media filter preparation owns one batch of at most 4096 names, 65536 UTF-16
code units and 4096 persistent indexes per browser; supersession destroys that
batch. A directory receipt needing media classification reuses its existing
implicitly shared receipt, holds one byte per row and at most the same bounded
name batch plus 4096 integer positions. Existing LocalFiles admission limits each
model to 32 requests; service saturation waits for its capacity signal instead of
rejecting valid directories. Prepared receipt flags travel with that receipt and
retire after admission. Provider generation or model revision changes reject the
staged transaction; successful publication switches the existing model values.
The directory reconciliation hash has one additional compact media field per
entry while a classified receipt is being admitted. Test actual allocator cost,
large directories, cancellation, provider changes and mixed-window peaks.

FileOperations owns rename media preparation under its existing 32-operation
admission bound. Only a live media-filter consumer requests classification;
each such rename retains one short-name request and one provider generation.
The existing mutation scheduler reserves conflicting paths while preparation
waits, without occupying one of its three worker slots; unrelated paths remain
eligible. Success publishes the flags with the rename before directory refresh
and completion through the existing two-argument signal and a reentrant scoped
receipt; the receipt holds no paths after delivery. Failure or provider change preserves filesystem operation and
notifications and supplies an unknown result to the existing correctness
fallback. The request retires after preparation or operation-owner destruction;
it introduces no worker or timer. Verify helper failure, stale provider,
multiple windows, conflicting and independent paths, shutdown, source/model
rekeying, old snapshots and measured process-tree peaks on both platforms.

FileDelegate uses the normal 100 percent zoom when tree layout is requested
before FileTree has installed its zoom property. This avoids creating a transient
one-pixel font engine; it adds no cache, worker, timer or retained allocation.
Verify the initial and explicit 100 percent size hints, font-engine demand and
both window memory contracts.

WindowFolderTabs owns the snapshot identity across retirement and recreation of
a single browser. Rebinding the same directory preserves the existing identity
and presentation; a different directory cancels the obsolete capture and retires
its identity. This adds no worker, timer, or cache and prevents repeated captures
from retaining duplicate old models. Verify rapid tray cycles, directory changes,
capture failure and cancellation, exit, and measured work and idle memory.

FolderTabCache's existing background prune also visits standalone session lock
files, including sessions whose last snapshot has already been removed. It
uses QLockFile ownership checks, leaves active and unrecognised locks alone,
and never follows a lock symlink. This adds no timer, worker or retained cache;
verify abandoned and active locks, persistent snapshots, concurrent sessions and
exit on both platforms.

WindowFolderTabs stores its existing first-screen metadata in the same bounded
tab slot, optionally compressed. For a directory of at most 32 direct rows,
the existing slot may include the remaining direct rows only if the compressed
candidate is no larger than the previous uncompressed screen. Encoding and
decoding use bounded 256 KiB input/output plus temporary compression state;
declared decompressed size is checked before allocation. Legacy JSON remains
readable. No second retained snapshot, timer or worker is added. Verify malformed
input, mixed legacy records, current viewport and anchor, offline restoration,
large directories, tab latency and actual work/idle memory on both platforms.

LocalFiles reuses its existing deferred retention snapshot while directory
requests have live waiters. Once callbacks or cancellation retire a request,
the latest retained set is reapplied through the shared pruning owner; current
and expanded directories, pending requests and snapshot leases remain protected.
No new timer, worker or retained directory payload is added. Verify delayed
old/current receipts, multiple waiters, expansion, snapshot leases and offline
restoration, plus both process-memory contracts.

When all four existing snapshot leases are in use, a retained tab preparation
waits for the shared LocalFiles lease-release signal rather than treating this
temporary capacity limit as a permanent rejected activation. The waiter belongs
to the existing cancellable tab preparation; no polling timer, worker, or
additional lease is introduced. Verify saturation, cancellation, rapid tab
switching, offline restoration and both window memory contracts.

If a first snapshot is invalidated by a concurrent model change and no prior
authenticated snapshot exists, its existing capture lease is retained while
the model synchronizes and the same producer is restarted at most twice. A
successful authenticated fallback remains authoritative; exhausted retries
follow the existing missing-record handling. No second capture lease, timer or
retained row copy is added. Verify mutation, bounded retries, cancellation,
close/exit and preservation of prior authenticated snapshots.

RuntimePaths owns the encrypted browser record consolidation. Menu selections
share one authenticated record keyed by their logical names; the active tab
entry owns its own location and view state. The prior location is retained only
until the first matching tab entry exists or a mismatched legacy value can be
reconciled. A migration holds the existing user-data
write lock, validates every source, bounds input to 4 MiB, and retires sources
only after the destination has been authenticated and atomically written. No
background worker, timer, native handle or persistent in-memory cache is added.
Temporary decoded records retire when the transaction returns. Validate legacy
inputs, write interruption, corruption, cross-process lock contention and
previous-runtime handoff in addition to normal tab and menu persistence.
TabManifestStore adds one shared worker with one executing and one latest
pending manifest per main-window owner; each manifest has the existing 1 MiB
serialized bound, and at most 64 completion waiters. GUI reads use the owner's
current value. A root lease prevents a transaction from being redirected by a
concurrent RuntimePaths initialization; root switching fails immediately while
the lease is held. Exit must flush asynchronously before retiring the owner.
Verify cold entry, concurrent owners, cancellation, lock contention, work peak
and reentry with measured process memory and input latency.

NativeShadowBitmap owns the existing single shared Windows live-resize DIB.
Reuse is admitted by the current raster dimensions; the existing bounded growth
allowance is added only when a new DIB is required. The allocation bound, native
upload, visual pixels, nested lease safety and idle retirement remain unchanged.
Verify repeated growth and reversal, exact shadow pixels, DIB allocations,
private resident/commit without forced release, sizing cadence and retirement.

FileBmpStream is the proposed bounded visible-region reader for uncompressed
24-bit and 32-bit BI_RGB BITMAPINFOHEADER images. The reserved fourth byte in
32-bit BI_RGB is not an alpha channel. FileImagePreview remains the request owner. It
reads only the requested span of one source row at a time and owns one demanded
output raster, without a cache, timer, worker or native handle. Source change,
cancellation and helper exit retire the file and buffers. The route rejects
other headers, compression, alpha and embedded color profiles instead of
silently changing their interpretation. Verify bottom-up and top-down rows,
padding, crop pixels, malformed input, cancellation, both platforms and actual
process-tree peak and idle memory before acceptance.

UpdateController owns at most one deferred offline request while an automatic
metadata check is being cancelled. Its two path strings are each bounded to
32768 UTF-16 characters; no new worker, timer or independent update state is
introduced. Cancellation, controller destruction and completion retire the
request; manual checks and other update operations retain their existing gate.

The offline repair entry owns one process-lifetime `QTemporaryDir` and one
existing `UpdateController`. It performs no discovery request and has no proxy
route: the signed local bundle is its only release authority. The temporary
workspace retires when that entry process exits. Handoff uses the existing
single update worker; authorization binds the signed manifest, exact parent
birth identity and exact parent executable. An external repair parent is
admitted only when its SHA-256 equals the runtime inside the already verified
signed full payload. The existing target-root exit channel closes all main and
independent windows belonging to that installation before replacement. This
adds no timer, recurring worker, cache, network owner or retained raster.

Remote directory scheduling has separate foreground and speculative worker
owners. A tab root, explicit refresh, user disclosure and file-operation
reconciliation use the foreground owner; saved tree restoration uses the
two-thread speculative owner. A speculative request promoted by user intent is
cancelled and restarted on the foreground owner. Tab activation waits only for
its root, and an authenticated root snapshot remains admissible when some saved
expanded branches are absent. Each request still owns one helper session and the
existing bounded receipt. Cancellation or completion retires it. Verify multiple
stalled shares, cached reentry, disclosure, refresh, unrelated local and mapped
drive mutation feedback, and exit. The interaction ownership gate rejects an
unclassified directory read or removal of either scheduling owner.

Folder-tab metadata cache is under development and has not passed acceptance.
Each in-flight tab activation owns at most one cancellation context. Retained
row preparation holds a bounded LocalFiles snapshot lease until admission,
cancellation or owner destruction. An active directory or leased target stays
as a hidden navigation anchor if a concurrent parent receipt no longer lists
it; its cached children remain available for the retained view. Once neither
the active root nor a lease needs the anchor, a later parent receipt retires it.
No polling or additional worker is introduced by this admission path.
ApplicationWindowPolicy owns one optional exit barrier and one pending exit
completion. Closing hides the main window immediately, keeps its existing event
loop alive while the current tab's bounded capture finishes, then commits the
same normal exit. Repeated close requests do not create more barriers. Failure
or cancellation completes the barrier and preserves the last valid snapshot;
independent child windows retain their existing close-and-retire ownership.
The title tab bar reuses FileDrop's passive transfer preview. It allocates one
preview owner only on the first file drag, creates at most one temporary panel,
and retires that panel on leave, drop, hide or owner destruction. Pointer moves
perform lexical admission only; they never enumerate the destination directory.
FolderTabCache is the disk transaction owner for main and independent windows, using a separate authenticated file
per tab under RuntimePaths and a per-file cross-process lock. A streamed snapshot has no directory row or
total file-size limit; authenticated and compressed blocks are at most 256 KiB of uncompressed metadata each.
Conflict recovery records are owned by RuntimePaths under the same tabs directory.
Disk work is scheduled off the GUI thread; each record contains at most 1 MiB of
manifest JSON and is authenticated before use. Admission is serialized by one
cross-process lock and capped at 256 records; failed or over-capacity admission
keeps the source window and all existing records. Enumeration is capped and reads
one manifest at a time. A record and its snapshot references retire only after an
idempotent import has durably committed, or an explicitly safe cleanup confirms
that no live or recovered state references them. Cancellation never deletes a
previously committed record. Peak acceptance must include encryption buffers,
snapshot copy, crash/reentry and simultaneous windows; nominal quotas alone are
not evidence of measured memory.
An application-scoped session lease identifies live records; startup and the
first write prune records whose lease is no longer held and which are not
referenced by the encrypted main-window tab manifest. Main-window tabs survive
normal exit; explicit tab close and independent-window close retire their files.
One short-lived worker
per application serializes cache operations and expires after one second.
The caller serializes disk work away from the GUI thread, bounds queued bytes,
rejects stale generations and removes tokens on tab close. At shutdown, queued
writes for manifest-owned tabs finish before the scheduler retires. The decoded
snapshot is demand-sized and may coexist with outgoing and target model nodes
while the target is prepared; it retires on commit or cancellation. Complete expanded
directories are required for admission;
partial snapshots cannot replace a complete one. Validate offline
first frames, expanded identity and scroll, multi-window cancellation, stale
cleanup, actual work/idle process memory and Windows/Linux acceptance.
Write-queue admission is checked before superseding any queued snapshot. A
rejected replacement or failed atomic write keeps the last authenticated file;
the existing queue and worker budgets do not change. This does not guarantee
that the rejected newer state was saved.
LocalFiles retains up to four capture or preparation leases for root identities
and their loaded expanded directories. Leases protect their root and ancestors
from racing parent receipts, not unrelated deleted rows. Each owner retires its
lease on completion, cancellation or destruction; last retirement re-evaluates
the current active directory and current expansions before normal cache pruning.
The existing LocalFiles request and reload records carry one failure-retention
flag for the duration of verification, so an older in-flight automatic read
cannot remove an already admitted retained branch when the network is absent.
Each metadata record is length-validated against the upstream directory-receipt
bound; GUI capture visits at most 128 entries per requested block. Encryption,
compression and disk I/O run on the existing cache worker with one block in
transit. Compression scratch, the demand-sized decoded model and GUI capture
latency are part of measured acceptance rather than inferred memory savings.
For a retained tab, SystemFileIcons prepares from memory and disk only;
missing native shortcut artwork may load asynchronously after the first frame.
The existing thumbnail retained-presentation policy likewise uses cached pixels.

For large-image motion, FileDocumentPreview uses one common visible-region
request for ordinary images and native HDR/EXR. Later pan/zoom demand replaces
the queued request. A running overlapping crop may finish, and its completed
pixels are presented immediately while the latest crop remains queued; source
replacement, close and overview still cancel and retire the work. ImageView
owns at most the current region and one previous region up to 4 MiB. PNG uses
bounded scanline storage, ordinary readers use their crop capability, and
HDR/EXR retain their codec-specific bounded backends. No new helper lane,
timer, unbounded cache or full source raster is introduced. Verify continuous
motion makes viewport progress, real source dimensions survive thumbnail
fallback, source changes, cancellation, region retention, visible quality,
two-lane limits and process peak/idle. The preview session must complete the
latest region demand even when decoding returns no pixels or its helper exits.
ImageView then withdraws only that matching unfulfilled coverage, preserving
completed regions; the next real pan or zoom may request it again. A failed
demand must never remain recorded as fulfilled, and failure recovery must not
use an automatic retry timer.


The existing FileImagePreview transport owns one parent-side streaming receiver
per active helper request. It validates the existing 20-byte header before
allocating one mapped image, then copies bounded 16 KiB pipe chunks directly to
that raster. Truncated, excess, invalid or cancelled replies retire the raster;
normal completion transfers ownership to the existing preview consumer. The
existing helper, two-lane scheduler, size limits, color and pixel format remain
unchanged; no new worker, timer or persistent cache is introduced. The helper's
own encoded reply is unchanged. Verify segmented and malformed frames, alpha,
source dimensions, helper cancellation, EXR/HDR regions and actual process
tree work/cancel/idle memory on both supported platforms.

The preview helper may return its normalized image and a 20-byte protocol header
separately to its existing sender. The sender writes the same header and pixel
rows under the existing output lock, so no second full-size encoded reply is
retained beside the decoded image. One-shot and persistent helpers retain the
same binary protocol, bounds, cancellation and retirement. Validate alpha,
segmented replies, both helper entry paths and actual process-tree work peaks.


SystemFileIcons owns artwork batch admission. Type-associated artwork shares
one key and ignores file modification time, matching the existing request path;
within a batch it is decoded once at the largest admitted physical size.
Item/application artwork retains its path and modification stamp. The existing
64-item and 4 MiB work budget, revision invalidation, cancellation and cache
retirement remain in force. No extra worker, timer, helper or raster is added.
Verify mixed sizes, type reuse, item stamp changes, cache reload, invalidation,
first-frame behavior and actual process memory.


Tab preparation uses the existing FileBrowser and pending directory callbacks as
its owners. The recursive pump has a weak self-reference; active callbacks own
it only until completion or cancellation. Its existing eight-directory bound,
path sharing and queued retirement remain unchanged; browser destruction must
retire captured callback state without a timer, worker or extra raster. Verify
cancel/close, duplicate preparation, normal restore and process memory contracts.


Prepared thumbnail presentation has one budget owner even when another QObject
owns worker callbacks. FileThumbnailCache owns a monotonically generated lease
identity and one byte count per existing prepared owner. The worker passes that
identity when retaining or admitting presentation pixels; the cache checks it
under its existing mutex, so a late receipt cannot resurrect a retired lease or
attach to a later owner at the same address. Invalidated presentation results
remain unverified and obey the passive cache limit. No new cache, worker, timer
or raster is introduced. One destruction connection per active prepared owner
retires its lease, and explicit release disconnects that connection. Verify overlapping owners, cancellation, address reuse,
visible first frame, memory retirement and production process peaks/idle.

Visible native detail preserves the current completed region while a new focus
tile and expanded viewport decode. ImageView additionally retains at most one
previous completed region, only when its pixels are at most4MiB. The first
active region prefetches25 percent on each side; later motion shifts a comparable
pixel budget toward the measured travel direction (80 percent ahead,10 percent
behind/cross-axis), clipped to the source and existing16Mi-pixel ceiling. Selection and
view destruction retire all regions; zooming back to overview releases them.
The existing cancellable per-consumer helper remains the sole decode lane.
Measure actual work/cancel/idle memory and drag latency; no global cache clear.
During repeated pans the existing scheduler may finish one running region job
while keeping only the latest replacement for that consumer. A generation check
prevents an obsolete focus receipt from scheduling its old full region; closing,
source change and overview still cancel both running and queued work. The global
two-lane bound and one-running/one-pending bound per consumer are unchanged.

Visible large-image detail uses the existing ImageView as owner: one overview
plus one current mapped detail image and one bounded previous completed region.
The existing FileDocumentPreview consumer requests the visible rectangle through
one common ordinary/native path, replacing its existing cancellable helper job.
Selection, viewport or demand changes cancel stale jobs; source replacement and
view destruction retire both images. Output is bounded by visible physical pixel
demand and the existing16Mi-pixel ceiling. No new worker, timer or cache.
EXR/HDR mapping and alpha stay unchanged. PNG preserves alpha through its bounded
row decoder; ordinary formats use validated reader crop support. Unsupported
regional decoders fail closed instead of expanding a large full source raster.
Real process work/cancel/idle memory and visual zoom/pan are required evidence.

For TIFF and WebP plugins without regional decode, FileImagePreview may decode a
source of at most 1 Mi pixels within a 16 MiB helper allocation ceiling, crop the
requested region and retire the source before scaling. The existing disposable
helper owns the temporary raster and cancellation; larger sources still fail
closed. Validate crop pixels, bounds, cancellation, exit and process-tree peaks.

Native preview helper requests may carry one validated source rectangle. The
existing helper owns one output raster and binary reply under the existing16Mi
pixel ceiling; there is no additional cache, process, worker or retained raster.
The caller's existing cancellation terminates the helper and retires its storage.
Regions are bounded by source dimensions. The helper keeps real source dimensions
even when the initial raster falls back to a system thumbnail, so adaptive detail
cannot mistake a 256-pixel thumbnail for the source limit. Verify IPC pixels,
PNG/JPEG/native regions, invalid rectangles, cancellation and real process memory.

Native HDR preview demand is owned by FileImagePreview in the existing disposable
shell helper, sharing DocumentPreview cancellation and ImageView physical demand.
Thumbnail admission stays at256; preview output alone may follow demand up to
the existing16Mi-pixel/64MiB raster ceiling. Radiance retains one source row and
64KiB input; EXR retains existing128MiB codec and32MiB plane caps, plus bounded
output-coordinate/chunk-demand metadata (up to16Mi integers, with container
capacity overhead measured separately). No new worker, cache or native surface.
Output, codec scratch and coordinate metadata retire with return/cancellation;
main-process pixels retire on selection/close. Retain alpha and current HDR
display mapping. This ceiling is not the desired routine process-memory budget:
measure normal viewport, detail upgrade, replacement/cancel and idle separately.

FileDocumentPreview owns initial image demand, bounded by the smaller physical
viewport extent (256..16384 pixels), rather than an unconditional1024 pixels.
ImageView owns subsequent physical display demand on image admission, resize,
DPR change and wheel zoom. The existing per-consumer DocumentPreview request
and cancellation path replaces detail; no new cache, worker, timer or raster
owner is introduced. Source dimensions and the16M-pixel decoder limit remain
authoritative. Fit mode remains fit when detail replaces an image. Closing,
selection replacement and owner destruction retire requests and mapped pixels.
Verify square and non-square images, viewport growth, DPR, zoom/fit continuity,
navigation/cancellation and measured production preview work/idle memory.

TitleTabBar owns the visible strip origin and its existing one-row surface seam.
The origin follows the bound Surface's physical left corner tangent, including
ancestor moves during sidebar resize. At most 32 weak ancestor observers per
strip (under 1 KiB of pointer storage) retire on target replacement/unbind or
owner destruction. Geometry demand is inline; there is no extra carrier, mask,
timer, raster or cache. The old corner-covering field and caption clip retire.
Verify expansion/collapse and manual widths without pointer movement, both
themes/scales, overflow and auxiliary-caption reveal, and measured window churn.

TitleBar owns one demand-created single-shot 200 ms hover deadline for the
caption reveal handle. Leaving, window deactivation, native interaction and
tab-strip retirement cancel it; keyboard and active popup holds remain immediate.
The timer retires with the title bar; no polling, worker or cache is added.

FileBrowser's existing per-path tab preparation lease survives reentrant
completion when a callback starts another preparation for the same path. The
existing user count governs retirement after the callback; no new cache, timer,
worker or retained view is added. Verify cold and warm single middle-clicks in
file views and bookmark menus, reentrant artwork preparation, cancellation,
window closure and measured single/workspace memory. MenuList and FileDelegate
admit file or bookmark dragging only with a left-button gesture; middle-button
movement never starts a drag or changes bookmark order.

Read-only native metadata requests share FileShellCommands' framed helper
session owner with artwork. Each existing local/network worker lane may own one
helper, with the same 4 MiB frame bound, cancellation and request deadline.
Directory snapshots keep their existing coalescing key and failure receipt.
No extra pool, timer or UI-side filesystem traversal is introduced. Lane expiry,
protocol failure, cancellation and timeout retire the process and unread frame.
Verify helper PID reuse, blocked-request cancellation, normal directory refresh,
actual C:/project image filtering, and measured work/idle/exit memory.
Recursive queries use one cancellable isolated request for enumeration and
matching, owned by FileStarResults. Nonmatches retire inside the helper; only
matched directory batches and bounded watched identities cross the process
boundary. Existing 4096-directory/16384-match and 4 MiB transport budgets remain;
initial results stream in frames of at most256 rows. One acknowledged GUI frame
per request bounds queued metadata; cancellation releases acknowledgement waits.
Initial admission inserts rows into the shared live query without resetting it;
refresh retains committed rows and stages replacement atomically. There is no
per-directory process launch or request; only matched frames await GUI admission.
Live tab state carries a shared lease to its query, including an unfinished scan.
The sharing key and per-query matching budget remain unchanged; this is active
tab demand, not another cache or hidden widget. Clean-directory state drops the
lease; tab/window destruction releases it, and durable session encoding omits it.
Verify leaving and returning to an unfinished query preserves its source and
already-published identities without launching a replacement scan.
Explicit filter clearing releases that query's idle-cache entry. Live consumers
and inactive tabs retain their existing shared leases; the active tab descriptor
does not duplicate the browser's lease after restore. This reduces idle demand,
adds no cache, timer or worker, and never clears global font/working-set caches.
Verify completed/unfinished clear, shared consumers, active-tab return then clear,
and repeated actual C:/project image filtering through the normal window.
LocalFiles retains its public metadata/operation owner with an explicit read
policy. Matched-result sources use ReceiptsOnly: no constructor enumeration,
native fetch, volume refresh, location probe or mutation-triggered directory
reload can populate them with nonmatches. Only the shared query admits matching
receipts. The default Native policy and ordinary browser refresh remain intact.
This removes redundant models/requests; it introduces no cache or worker.
Verify a broad root containing thousands of nonmatches retains only matched rows.
SmoothScroll owns ongoing wheel motion during structural model updates. Range
growth retains an in-range endpoint; anchor correction translates the existing
animation endpoints at the same animation time. This uses two stack snapshots
and a scoped owner flag, with no new timer, animation, cache or worker. Ordinary
external scroll assignments, tab restoration and out-of-range targets retain
their established cancellation semantics. Verify range growth, translated
anchors, real wheel progress during filtering and every-frame tab anchors.

Shared recursive query admission is owned by FileStarResults. A normalized scope
and immutable predicate revision share one live query across consumers. The
existing FileShellCommands read-only session supplies one isolated recursive
stream; matching runs in that helper before corresponding Qt directory
nodes are admitted. Nonmatching metadata retires inside the helper. Only matched
rows and their ancestors enter a staging LocalFiles model, at most256 rows per
GUI dispatch; refresh completion commits replacement results and source together.
There is at most one unacknowledged frame per query,4096 directory identities
and16384 matching identities; no private pool, timer, raster or hidden view.
Directory links are displayed if matched but never recursively followed.

Active consumers retain their query. An idle LRU retains at most4MiB of
conservatively charged matched metadata, query nodes and watched identities.
Oversize queries are active-demand-only. Native change invalidates an idle
query instead of starting invisible work; active change prepares a replacement
while preserving the committed model. Equal matching receipts emit no reset.
Query replacement and destruction cancel reads/matching, stale generations
cannot commit, and idle eviction releases the last source and native monitor.
Measure work peaks, sparse-match scans, clear/churn and exit/reentry; quotas
are not measured process-memory evidence. Tabs reuse completed queries without
recounting. Opening a directory in a new window/tab uses FileBrowser's common
newTabState and clears source filters; detaching a page preserves its state.
Persisted sessions never encode or restore query/type/date/star conditions.
TextInput owns one optional clear ActionButton immediately before its existing
trailing action; the menu, inline clear and reveal routes share clearFilters.
Verify names/types/dates, flat results, scrolling, query reuse/invalidation,
first parent/back/forward navigation, clear UI, restart and both memory owners.

Prepared folder-tab restoration belongs to FileBrowser's existing navigation
view transaction. A fully admitted tab of the same mode reuses the one live
view, replacing expansion, zoom, sorting, columns, selection and anchor before
publication. Different modes and unprepared/retained presentations keep normal
construction. No extra view, timer, cache, worker or native handle is retained;
the existing metadata and shared directory/artwork budgets remain authoritative.
Preparation for another tab cannot block restoration of the committed view.
Reselecting the current tab cancels older pending activation generations.
Exercise six-tab interrupted churn, cold directory retirement, every painted
anchor, nonempty roots and all three modes alongside memory/lifecycle checks.

Rich document preview owns theme adaptation and explicit-font zoom inside its
existing MarkdownView document. Formatting is limited by DocumentPreview's
10,000-character prefix and processed in batches of at most 256 text runs;
original style values remain in the document's formats and retire with it.
No worker, timer, retained raster or second document is introduced. Verify
theme reversal, explicit backgrounds, streamed replacement, zoom, dense runs,
selection and both platform memory contracts.

Executable artwork without an embedded icon uses the existing SystemFileIcons
worker, cache key, size buckets and retirement; its Windows fallback is the
system application stock icon. Remembered disconnected-drive classification
reads only the local mapping registry and reuses the existing shell query owner.

Windows inactive-row file-drag activation is owned by FileDragSource: one
application/native filter tracks weak references to live file views and at most
one pending pointer gesture per process. Only a locally hit file row defers
activation; the application-wide same-window release route survives capture
rerouting and activates an unchanged, below-threshold gesture, while a drag,
hide, replacement press or native cancellation retires it without activation.
Buttons, blank viewports, preview children and overlays retain normal Windows
press activation. While a gesture is live, one
GUI-thread CBT hook rejects activation of the source window or its owned passive
windows and the filter rejects source Z-order promotion. There is no timer,
worker or retained view. Verify intermediate foreground/Z-order state, ordinary
row releases plus ordinary controls, threshold/cancellation, cross-window drags, window
hierarchy and churn.


The first active tab's expanded-sidebar corner uses the existing connection
geometry as its clip boundary. The paint-only clip is stack scoped, adds no
cache, worker or retained raster, and is absent for other tabs and geometry.
Verify both themes, UI scales, ordinary tab connections and window memory.

The shared FileShellCommands path-request owner keeps one destruction
connection per live subscriber, bounded by 64 per coalesced request. It removes
all subscriber connections before delivering a completed receipt, and also on
abandonment or replacement. A request whose subscribers have all retired is
removed from the shared index without letting its late completion remove a newer
request. This adds one connection handle to each existing subscriber, no worker,
timer or cache. Exercise repeated completion, cancellation, owner destruction,
reentry and the measured single/workspace workloads on both platforms.

Explicit log export snapshots at most 128 Qt/native shadow surface records,
visiting at most 4096 objects and 64 hierarchy levels before using its existing
archive worker. The snapshot contains geometry, visibility and window-handle
relationships only; it excludes titles and paths. It owns no native handles,
workers or persistent observers and retires with the export request.

Folder sharing inspection and changes belong to the existing FileShellCommands
path-worker admission and disposable helper; the properties dialog owns at
most one pending operation and one bounded share descriptor. Windows enumerates
local shares in bounded pages and preserves unrelated access entries. A single
explicit commit may request OS elevation; closing the properties page cancels
inspection and releases its state. No polling, permanent worker, global share
cache, background system configuration change or additional window shell.
Verify access denied, elevation cancellation, concurrent edits, multiple names,
unsupported providers, lifecycle and both platform boundaries before release.

FileImagePreview's disposable image helper may stream a non-interlaced,
8-bit RGBA PNG when both dimensions shrink by the same integral factor at
most 256 and the input has no color profile, gamma or orientation transform.
The helper owns one source row of at most 1 MiB, one premultiplied factor-row
band of at most 2 MiB and the final bounded output. If the band would exceed
2 MiB, a power-of-two factor instead uses at most 64 KiB of per-output-pixel
integer accumulators; no full-source raster or retained cache is added.
Streamable sources may contain up to 256 million pixels; the existing 16 million
pixel limit still guards any fallback requiring a full raster. Other encodings,
transforms, malformed input and non-integral ratios return to the existing
decoder or native-thumbnail route. Cancellation and retirement follow the existing
helper process. Validate pixel identity against Qt, alpha, malformed input,
metadata fallbacks, workload peaks and both desktop platforms.

Shortcut property inspection and editing use FileShellCommands' existing
bounded path-worker lanes and disposable native helper. FilePropertiesPage
owns one live request and at most one bounded shortcut descriptor; replacing
the selection or destroying the dialog cancels its receipt. Windows ShellLink
loading preserves unedited metadata. A SHA-256 proof of at most 1 MiB of link
data prevents overwriting an externally changed link. Commit uses an atomic
same-directory replacement and reports failures; no global cache, polling or
extra persistent thread is introduced. The shared AppDialog footer owns its
commands and async commit lifecycle. Verify UTF-16 paths, arguments, missing
targets, stale/conflicting edits, cancellation, Shell execution, both desktop
platforms and single/workspace resource retirement.

SystemFileIcons' existing 4 MiB charged cache must complete its asynchronous
persistent hydration before FileBrowser commits a retained or initially empty
local view in any mode. The cache and its existing two workers own the work; each pending
browser contributes only its existing weak, cancellable completion callback.
No timer or second raster cache is added. An uncached type
or per-file icon on the selected first screen is requested through the same
two existing native worker slots and revalidated for its actual physical-size
bucket before publishing that screen. Each active preparation retains at most
64 path/stamp/size records (up to 4 MiB in the extreme
32K-character path case) and no raster; obsolete directories stop admitting
new requests. A metadata adapter refers to the existing receipt and uses the
shared filter/comparator with bounded heaps, rather than copying all rows or
performing a second full sort. Check cached and uncached first populated frames
after cold restart in details, tree and tiles, with and without retained rows,
alongside directory revalidation, cancellation, mixed windows and measured memory.
Artwork cache transactions recover a dead-process lock before treating the index
as absent. A real miss uses a framed helper session owned by the existing artwork
worker lane: adjacent batches reuse that process, and the process retires when
the lane reaches its existing one-second idle expiry. At most two such sessions
exist, each request and reply is bounded to 4 MiB, and a cancelled or malformed
transaction kills its session before another request. No timer or new worker is
added. Verify stale-lock restart, two-batch PID reuse, cancellation, helper crash,
real Programs-folder cold/warm first frames and cache byte reporting.

Selection size is owned by FileBrowser's existing status update. It reads
the selected view rows' existing BytesRole and uses FileModel::formatSize, the
same formatter as the size column. The temporary row list scales with the
existing selection and is released after each update; no filesystem scan,
worker, timer or retained size cache is introduced. Folder or unknown sizes do
not produce a misleading total. Verify selection, model updates, mode changes,
and ordinary window memory on both platforms.

FileBrowser owns separate existing-format header state for the computer root
and ordinary folders, independently for list and tree. Two bounded header
byte arrays per browser and two settings values add no widgets, observers,
timers or workers. Navigation captures the old context before changing roots;
restore, cancellation and tab state reuse the existing header owner. Existing
folder settings remain valid; an unset computer setting starts from defaults.
Validate both modes, navigation, failed navigation and preference reentry.

Visible tile reflow retains its previous charged demand in its thumbnail owner
before resetting admissions. The larger of current and transitioning demand is
counted once per view, summed across windows, and remains under the existing
16 MiB process cap. The new viewport releases its transition after admitting all
visible items and painting; hide, directory
replacement and view destruction release it immediately. This preserves the
existing preview pixels across zoom without another raster or worker. Verify
multi-image zoom, cancellation, mixed windows and measured memory on both OSes.

Image preview keyboard navigation: the image content owns two Qt shortcuts
sharing the existing previous/next command path. They exist only for the live
image view, add no image cache, worker or timer, and retire with that view.
Their widget-and-children focus scope leaves file-list and text editing keys to
their existing owners. Image mouse focus allows keyboard navigation without
changing the displayed image or selection semantics.

File-operation latency evidence: FileOperations records one elapsed-clock value
per admitted native job, and LocalFiles records one per deferred completion;
the existing 32-job admission bounds both. Values retire with their jobs and
add no worker or timer. Operations taking at least 500 ms log queue and native
durations, while synchronization waits of at least 500 ms log separately using
the same operation ID. No source path is logged. The system remains the owner
of native progress and collision UI.

Cached first-frame decode review (2026-11-10): FileImageCacheStore keeps the
same encrypted 128 MiB disk quota and FileThumbnailCache keeps the same
process-wide memory budgets. A cached presentation reads and authenticates
each selected record while holding the store/index lock, then releases that
lock before decrypting and PNG-decoding through at most four lanes of the
existing thumbnail worker pool. The selected output is still charged to the
initiating browser's existing 9 MiB presentation lease; parallel lanes add no
retained pixels, cache, timer, pool or helper. The completion receipt owns one
bounded shared counter and retires after all lanes finish or the QObject owner
dies. Exact pixels, replacement/write exclusion, owner cancellation, repeated
image/EXR/tree tab activation and both measured memory contracts are required.

Shared path replacement review (2026-11-10): FileShellCommands remains the
owner of coalesced directory reads. Subscriber destruction cancels only its
exact request instance. When every subscriber has retired and its worker is
cancelled, an immediate same-key request creates a new generation instead of
joining the dead request. A late old completion may deliver only to its own
live subscribers and cannot remove the replacement from the shared map. This
adds no queue, worker, timer or payload and prevents navigation state from
remaining permanently in flight across browser destruction/reentry.
When a same-key request arrives and every prior subscriber has cancelled, the
shared owner cancels and unindexes that worker before admitting the replacement,
even if the cancelled subscribers' QObject owners are still alive. The old
subscriber connections retire immediately and the old completion cannot affect
the replacement; the existing subscriber and worker budgets are unchanged.
LocalFiles assigns one scalar generation to each active directory refresh. Its
queued admission completion follows that identity across path rebasing and cannot
complete a later request with the same path. The existing four local and four
network active lanes bound these generations; no timer, worker or cache is added.

Mapped PNG source-raster review (2026-11-10): TileThumbnails remains the sole
owner of temporary local source pixels. Only a PNG decoder that cannot scale in
its handler and whose checked source storage is 256 KiB through 8 MiB may receive
one caller-owned anonymous mapping. The existing two-thread local raster lane
bounds simultaneous mappings to 16 MiB plus native page rounding. This adds no
cache, decoder, queue, timer or worker. QImageReader retains its existing format,
auto-transform, metadata, scaling and final compact-preview paths. Allocation
overflow, QImageReader allocationLimit, unsupported format and mapping failure
fall back to the ordinary reader path. Read failure, cancellation, replacement
and final shared QImage alias retirement release the exact mapping; idle mapped
source bytes must be zero. Verify supplied-buffer reuse, exact pixels/metadata,
copy-on-write aliases, failure/cancellation, both memory contracts and measured
main/helper peaks and latency on Windows and Linux before accepting the path.

For RGB32 JPEG thumbnails where Qt's one-eighth decoder output is still at
least as large as the requested preview, the same two-lane owner may supply a
mapped intermediate of that exact size. Its existing 256 KiB to 8 MiB limit,
allocation guard, retirement and ordinary Qt fallback apply unchanged. This
does not add a decoder or change scaling, metadata or the final cache image.
Compare odd and even source sizes, preview sizes, pixels and metadata, plus
source-buffer retirement and the measured single/workspace workloads.

Local raster execution review (2026-11-09): TileThumbnails remains the public
scheduler and cancellation owner. Its existing native/helper I/O pool and
36-credit admission are unchanged. Local Qt raster decode, conversion and PNG
persistence use one shared two-thread execution lane, not one allocator arena
per admitted I/O credit. The lane owns no cache or extra raster; its maximum
non-helper source charge is two times the existing 8 MiB full-raster threshold,
plus existing codec/output scratch measured in normal-entry process peaks.
Queued value requests remain charged to the existing 36-credit admission and
cancel token; supersession/retirement suppress queued decode and publication.
Threads expire naturally after the existing one-second idle interval. No trim,
arena tuning or periodic cleanup is introduced. Compare exact output pixels,
cancelled queued work, presentation progress, first-preview/completion latency,
aggregate process peak and same-state natural-idle memory on both platforms.

Thumbnail workspace retirement review (2026-11-09): TileThumbnails remains the
single decoded-preview cache owner. Each live FileBrowser registers one QObject
identity and one destruction connection, with no pixels or hidden tile view.
Browser identity shares one process LRU across Details/Tree/Tiles. Its passive
retained floor is 640 KiB, enough for two 256px previews or several 128px;
when the LRU already contains a single reusable entry no larger than the prior
2176 KiB ceiling, the passive limit follows that one entry instead of forcing a
source re-decode
previews including charged metadata. Larger inactive rasters are recovered from
the existing encrypted disk cache on demand. Unverified disk presentation temporarily
retains a 9 MiB first-paint budget for 32 256px rasters plus charged keys and
validation metadata; current visible demand plus one process-wide2MiB
handoff row then expands the same LRU through the historical8MiB budget and
up to16MiB replacement. The handoff row covers one maximum-width row between viewport
geometry publication and its delegate request; it is not multiplied per window.
Active decode cancellation remains view-owned. Last browser and
last standalone thumbnail consumer retirement clear that same LRU. Browser
destruction removes its identity synchronously, without a timer. Verify exact
cached-image reuse on repeated mode switches, standalone/multiple browser
retirement, in-flight cancellation and measured single/workspace memory.
Cached-presentation selection charges its exact keys and requested pixel sides
to the initiating FileBrowser until that preparation generation completes and
the same generation's first real viewport paint returns.
Concurrent browser preparations add their charges under the same16 MiB cap;
the queued post-paint receipt or browser destruction releases the lease. This
prevents a reduced passive floor from evicting a first frame before visible
TileThumbnails demand takes ownership, without retaining a hidden view or timer.
Each admitted entry also stores a 32-byte pixel digest. Different source
identities keep independent validation metadata, but entries already alive in
the same LRU share QImage storage when dimensions, format, DPR, color space and
every pixel are equal. A bounded 64-digest index owns identities only, never
pixels; stale identities are discarded on lookup and final cache retirement
clears the index. This removes duplicate decoded rasters from hard-linked or
otherwise identical stress inputs without changing requested quality or LRU
accounting.

Native shadow activation-stack review (2026-11-09): committed geometry/pixel
suspension does not suspend Z-order ownership. The existing Windows shadow HWND
may perform one allocation-free SetWindowPos restack after target activation or
a target Z-order change. It retains the same owner band, cached bitmap, geometry,
opacity and lifetime; no raster, handle, cache, timer, worker or deferred callback
is added. Independent foreground peers must not split the target/shadow pair.

Shell-query supersession review (2026-11-09): FileShellCommands remains the
public context/cancellation owner. An optional backend exercises its production
scheduling without a test-only UI route. Retire obsolete context admission
independently of obsolete helper teardown. Use the existing three command worker
lanes, with at most one replaceable pending closure per live owner and three
running closures process-wide; each closure retains the existing bounded request
and reply only. No new thread pool, timer, raster or unbounded request history.
Catalogue discovery must have a selection-independent lifetime and cannot wait
behind current-context submenu/association work. Keep its existing 1 MiB/2048
metadata budget and verify cold discovery, cancellation, rapid replacement,
failure/retry, owner destruction and actual main/helper process peaks.

Native bitmap alpha review (2026-11-09): NativeBitmapImage owns one validated
conversion for Shell item, menu and thumbnail HBITMAP values. The caller keeps
handle lifetime; conversion allocates one bounded destination image, preserves
32-bit PARGB and admits alpha-less legacy bitmaps as opaque RGB. It adds no
cache, worker, timer or handle. SystemFileIcons keeps its existing 4 MiB/two
worker limits and advances only its persistent format stamp so old opaque
canvases retire by normal cache replacement.

Document preview elevation review (2026-11-09): the existing SurfaceElevation
owner adds one bounded night-strength scalar to the preview's single Surface.
It reuses the same shadow widget, raster, theme notification, collapse opacity
and hide/destruction retirement. Day stays at 1.0; night uses 2.2 times the
existing animated opacity. No extra shadow, cache, worker, timer or image. The
existing MarkdownView widget and document share the same 14 px font, and the
pooled close ActionButton remains one instance across both placements. Preview
wheel zoom retains one PointerInput child/filter, one bounded callback, one step
integer and one fractional remainder; QTextEdit's native font-size recalculation
owns layout. UI scale removes and restores the independent zoom steps, while
content retirement destroys all of that state with the document.
Main-window placement adds one encrypted RuntimePaths boolean loaded only after
Show resolves window ownership. Independent windows retain the right-side
default; collapse state and preview content are never persisted or preloaded.

Toast dismiss review (2026-11-09): the existing per-window ToastStack remains
the sole owner, with at most three visible toasts. Each live Toast adds one
ActionButton/QAction pair and one non-owning pointer, no cache, worker or timer.
The small close glyph uses the existing close-action renderer; the existing
expiry timer and manual close enter one dismiss function, retire selection/menu
and surface, and admit the next queued message through existing destruction.
Host hide/destroy retains existing retirement. No hidden close-button pool.
Reserve close width before text wrapping; short text centers the command,
wrapped/newline text top-aligns with equal top/right internal margin. Repeats
stay before close. Floating popup-adjacent toasts must retain nonactivation
while accepting their close input, not remain pointer-transparent. Verify
single/multiline, repeated/queued messages, themes/scales, selection/context
menu, popup focus, host teardown and measured single/workspace memory.

Resource efficiency is an implementation prerequisite, not a cleanup phase after
features look correct. Before adding/changing an effect, page, cache, model,
observer, worker or native backend, record at its public owner:

- What is allocated (including temporary/scratch copies and helper processes),
  why it is needed, and which existing resource can be reused. Identical source
  assets must share pixels; differing dimensions need a workspace/lifetime design,
  not an assumption that matching window sizes will be common.
- Active and idle budgets in bytes/entries or an explicit demand formula with
  dimensions/DPR/concurrency. Include allocation overlap during replacement and
  cancellation. A reusable pool needs a measured reuse benefit and a retention
  policy, not just a generous ceiling. No arbitrary cap may be raised to pass.
- The sharing key, invalidation generations and exact release events: completion,
  cancellation, supersession, page/window exit and last consumer. Hidden widgets
  or a lower working-set sample do not prove release. Use metadata-only APIs for
  metadata; do not create a large image/font/native resource merely to query it.
- Executable lifecycle evidence and impacted caller paths before implementation.
  Add a characterization case when no relevant evidence exists. Validate the
  final behavior, pixels and cost together; no silent visual/latency regression.

The authored dev/config/resource_contracts.json inventory and
dev/tools/check_resource_contract.py reject changed allocation/capacity sites or
new cache/raster/worker owners without the corresponding review. Builds must not
regenerate that inventory. Its scanners cover explicit allocation primitives;
they do not prove all C++ allocations safe or replace review of other containers,
callbacks, native libraries and source-dependent demand. Registration, an existing
test name, a configured quota or a font-engine cost estimate is not runtime proof.
Do not report an unresolved resource as optimized simply because it is registered.

For allocation/lifetime changes, separately exercise cold entry, continuous
single-main-window operations, concurrent mixed-size windows, exit/reentry,
work peaks/cancellation and cache reuse/invalidation. Reuse unchanged audited
inputs where valid; pure color/text changes do not require unrelated operations.
single_window_memory_contract cannot be replaced by multi-window measurements.
Both memory contracts are serial, with hot trimming disabled, and preserve a
report for actual same-state object/resource deltas. Run the affected public
feature operations through the normal application executable as well.

The workspace memory workload uses eight simultaneously live normal-entry
windows by default: one main window and seven independent ChildWindowHost
windows at mixed sizes. Every child enters the EXR Tiles path, selects a distinct
viewport position and waits for its visible previews before the peak checkpoint.
The external 20 ms sampler records the owned main/helper process tree; the host
records shared cache, backing, widget, watcher and active-job demand. Closing all
children must retire their content and the final natural-idle checkpoint remains
separate. `FRAME_MEMORY_WINDOW_COUNT` may select 2..16 only for an explicitly
reported diagnostic; the required workspace target is eight and single-window
acceptance remains a different contract.

Before opening the seven independent windows, the same normal-entry workload
keeps image, EXR and tree folder tabs in one main window, activates each tab six
times per cycle, waits for real visible previews, records activation/settlement/
ready latency separately, then closes back to the original tab. Inactive tabs
must remain metadata-only: widget and watcher counts cannot scale with tab
count, thumbnail jobs must retire, and the subsequent eight-window checkpoint
measures allocator/cache residue from the tab churn rather than hiding it in a
separate process.

Record baseline, settled state, observed peak and post-retirement state with
physical size/DPI/theme/data/toolchain. Separate main process from helpers,
private commit from private residency and native pixel capacity from both.
Attribute retained growth before changing code: object leakage, bounded caches,
temporary overlap and freed-but-resident allocator pages are different findings.
Do not call unknown growth a cache or a leak. Diagnostic cache ablation belongs
only in an explicitly tagged owned test process and is never a normal low-memory
result. Never clear global caches, empty working sets or disable previews/effects
to manufacture acceptance. A single-window improvement does not prove multi-window
acceptance, and the reverse is equally invalid. State unresolved gates honestly;
never claim a universal minimum or an unmeasured all-features memory maximum.

Publication transport hashes every new remote artifact before pointer commit.
The existing pinned range owner also supplies full-object verification: at most
eight 256 KiB ranges are in flight, consumed in byte order for the full SHA256.
Each range requires the same ETag, identity encoding, exact Content-Range and
length. Truncated/disconnected ranges retry at most three times; malformed
representations and final digest mismatch fail closed. Accepted multipart PUTs
with lost/reset/timed-out receipts first recover their server receipt. UI/native
update downloads retain their existing resumable C++ sink. This tooling change
does not replace application payloads or weaken extracted-entry acceptance.

## Shared Geometry And Input Acceptance

A layout owner change includes its pointer selection, hit testing, scrolling,
rename and visible-work consumers. Fixed grid dimensions are optional Qt state,
never a valid universal iteration stride. FileTiles owns minimum cell geometry
and visible identity enumeration; SelectionBand consumes that bounded enumeration
rather than scanning every viewport pixel or every directory entry.

Selecting tile_thumbnails_contract also selects the authored cross-mode selection
and edge-scroll regressions through the shared validation dependency graph. Both
--plan and Windows/Linux execution expand the same graph; explicit duplicate
selectors remain single entries. Tool-only checks do not acquire UI builds.
The 2026-11-03 large-viewport marquee regression uses 10,000 model rows, bounds
model reads by visible demand and records elapsed dispatch time. It complements
pixel and lifecycle checks, rather than substituting for them.

## Public Interaction Ownership

Native Shell view services are resolved by their documented service identity.
IShellView child PIDLs bind to the registered directory before filesystem-name
conversion, in the disposable native host. The real system-entry probe observes
the production FileShellRegistration bridge and actual selected rows; it cannot
be replaced by a test-specific callback bridge or by a successful HRESULT alone.
Windows release construction requires extracted browser/selection entry checks
before remote publication. Real current-desktop API probes retain their separate
authorization boundary and immutable failure evidence.

EXR thumbnails run in the existing disposable file-shell helper. Official
OpenEXR3.5.2 and Imath3.2.3 are pinned by tree and per-file hashes; runtime
never downloads codecs. One decode-owned1MiB QFile read window supplies small
random reads; larger compressed blocks read directly. No whole source is mapped
or retained, and the window retires when the decode returns.
During demand discovery, uncached metadata reads of at most 64 bytes read only
the requested bytes instead of prefetching a whole window for each chunk header.
Decode resumes the same bounded window; there is no additional cache or worker.
Only thumbnail-demanded level-zero chunks decode. Context allocation admission
is128MiB; packed/unpacked and selected planar buffers are limited to32MiB.
Output stays within256x256 and enters the existing shared8MiB cache.
The user-approved preview scheduler normally admits4..36 global jobs, bounded
by available physical/commit memory and CPU headroom. Native HDR/EXR helpers
use at most four simultaneous decoders. EXR sources above 8 MiB use one decoder
and one item per helper; streaming Radiance sources above 8 MiB use at most two
decoders and two items. Neither queues a second wave behind the streaming
receipt window. The helper deadline is an input budget: a 5 second base plus
1 second per started 8 MiB of the largest source, capped at 15 seconds. Small
sources keep the 5 second limit, and a completed negative result stays with its
live view instead of re-entering the helper under pixel-LRU pressure; severe pressure pauses
new work at0. Its demand-only resource subscription retires when demand clears.
No EXR worker, observer or raster is created while idle. RGB/RGBA/layered RGB,
Y/YC, HALF/FLOAT/UINT, scanline/tiled, PIZ, DWAA/DWAB and HTJ2K have executable
fixtures. Deep compositing is not claimed. Color interop metadata takes
precedence over legacy chromaticities. Unidentified color is explicitly marked
as a linear Rec.709 preview assumption. HDR highlight mapping and sRGB output
are not claimed as an OCIO/ACES Output Rec.709 view. Display-window framing,
pixel aspect and premultiplied-alpha handling belong to the same backend.

The 2026-11-10 native ext4 eight-window workload measured the bounded EXR
helper at about3.3MiB USS after the read-window change, versus about80.65MiB
with whole-file mapping. The completed process tree still peaked at87.85MiB
USS in the main process after seven exposed child windows created their native
surfaces. This is failed Linux <=60MiB evidence, not cross-platform acceptance.
External glibc arena and mmap-threshold experiments did not reach the target
and are not product configuration.

The mandatory capability graph is dev/config/interaction_contracts.json. It
complements the component catalogue and primitive/style gates: every public API
and custom event adapter needs explicit ownership and executable evidence.
Builds never regenerate the graph. Qt item-view drag remains a delegated native
backend; custom fixed-row hit geometry uses PointerInput's generation-owned
session. Both backends share FileDragSource's guarded native-return handoff.
An old native object's deferred destruction cannot retire a newer press.
Direct custom controls use one QObject-owned cancellation observer each; it is
destroyed with its control and introduces no timer, cache or per-item observer.
Address bookmarks reuse the existing bounded bookmark store and MenuList;
collections share implementation, not state or hidden widget trees. Each popup
is destroyed on close. No second address list/delegate or reorder loop exists.
The address editor opens its anchored popup once per editing entry; six record
rows use native scrolling. Its optional accessory and empty list observers are
absent until needed. Ordinary bookmark aliases use the existing inline editor;
address records retain their actual path names. Native row layouts allocate
open/alias/remove commands together, including each confirmation animation frame.
The mandatory layout axis and shared adversarial geometry probe reject escaped
or overlapping hit slots; catalogue variants remain executable coverage.
Editable popup input binds its list weakly at stable content setup and admits
only keyboard/composition event kinds. Global destruction/layout delivery never
recursively discovers that target; a native QWidget child list may be partially
retired during those events. The build gate rejects restoring that scan or
removing event admission, and a deferred multilevel-destruction test reproduces
the original native crash. Destruction removes the global observer first.
Matched-width popup content is bounded before Qt computes QWidgetAction rects;
outer window width alone cannot constrain a long item's independent size hint.
Original width bounds are restored before scaling or detaching the anchor.

ItemAttention is a temporary public owner shared by all three file delegates.
Only committed archive output roots enter the bounded 64-item receipt. The local
model's existing synchronization pump admits at most 32 weak presentation
callbacks; no polling or prebound animation exists. SmoothScroll animates an
offscreen target into the center, clamped to its actual range, before two linear
1000ms cycles (500ms up to ordinary selection fill, 500ms down). Tree branches
and cells both call the same ItemAttention/PixelPaint menuRow painter, including
the ordinary selection inset and rounded ends. Finish, hide, model reset and view
destruction retire the observer and animation. Navigation invalidates its root
identity immediately; no selection is replaced and no per-row widgets are added.

## Owned Filesystem Mutation Visibility

AppMenu dismissal guards are explicit weak source-widget bindings. Only the
contextual list opts in to consuming a dismissal press; ordinary outside presses
retire the popup grab and enter the host's native QWidgetWindow route on both
platforms. A new popup session resets no-replay state. Keyboard focus retirement
does not cancel a held SelectionBand pointer session; hide, actual deactivation,
escape and native ungrab retain cancellation ownership.
Focus transfer into a row command cannot retire that command before its press.
The visible view observes its native window's pointer route and detaches it on
hide. Row composition publishes once all commands exist; native release belongs
to the band only after threshold admission, otherwise Qt keeps click ownership.

FileVolumes is the sole display-name formatter and memory owner for drive labels.
Visible location entry reuses LocalFiles' queued directory read, including
Computer. Ordinary entry requests topology without a new capacity wave; explicit
refresh keeps capacity demand. The address menu uses the existing bounded reveal
lane and scoped Explorer bypass. No new polling, worker or retained row payload.
Snapshot index admission stores one scalar range offset per model. Creation
selection uses the existing 32-job result routing and current viewport intent;
archive dialog retirement disconnects its existing lifetime binding.
The current drive's isolated directory receipt includes its native label before
rows publish. Up to32 bounded label hints reuse the existing encrypted location
preferences; model painting never reads that file. Actual native metadata wins
over hints. The first LocalFiles construction probes capacity only when the
shared owner has no established value; later constructions, view-mode settling
and bookmark presentation retain the directory-topology completion path while
reusing it. Application reactivation, a native topology notification and an
explicit user refresh probe capacity.
Concurrent requests collapse to one active probe plus one pending replay while
preserving whether that replay needs capacity. Root-row insertion retains its
topology-completion replay while reusing capacity. No new timer, per-row observer
or label-cache directory exists.

FileOperations broadcasts deduplicated affected directory identities before job
completion. Native copy/move completion (or explicit asynchronous desktop-service
handoff), trash, permanent deletion, creation, undo/redo and archive commits or
incomplete rollback share this broker. Copy/move bytes, collisions, progress UI
and undo data belong to the native service; no application overwrite backup or
copy staging policy is admitted. A handoff receipt does not assert completed I/O.
LinuxDesktopEnvironment owns the window and file-operation desktop facts; it
does not create a watcher or a persistent process. Linux native transfer probes
only the selected session provider: the D-Bus capability probe has bounded
start and completion waits, while the accepted interactive transfer belongs to
the desktop and is allowed to outlive that probe. An unknown desktop may select
only one currently active provider. KDE starts an interactive KIO client only
when installed. Missing capability is an error; once the client has started,
the KIO exit code cannot distinguish cancellation, failure and skipped items,
so its terminal receipt remains unknown and must not emit a success or failure
toast. Each temporary probe/process is scoped to its worker operation.
Worker-side renames enter the same broker. LocalFiles publishes isolated
FileDirectorySnapshot receipts through cache-only FileDirectoryModel. Model
flags, paths, folder hints and rendering perform no physical filesystem calls.
DirectoryMonitor owns native watcher registration on the process-shared watcher
lane. Independent monitors retain separate native subscriptions, generations
and change receipts, while one demand-started QThread serializes registration
work for all live windows. The last worker retires the lane without a timer; a
consumer arriving during shutdown restarts it after the prior run finishes.
It
rechecks after registration to cover changes between enumeration and watching.
Memory workload diagnostics retain only aggregate widget count by default;
per-class widget hashes are explicit opt-in evidence because retaining them at
every checkpoint changes the process being measured. An eight-window completion
checkpoint requires all live TileThumbnails owners and global decode admission
to be idle after every visible preview is present.
Closing a view never joins native registration. Refresh requests coalesce by
identity and retain rows while an asynchronous reread is in flight.
Capacity probes run in separate disposable helpers and cannot occupy directory
or command workers. Empty receipts and failures are distinct. No three-second
path verdict exists: a slow request may complete while every window remains
interactive. Request cancellation and process shutdown cancel helper work.
Initial admission remains valid during rereads; refresh freshness has its own
active/queued state. Proxies keep published rows and native selection/scroll
anchors instead of temporarily filtering every existing row out.
Automatic receipts have zero user-refresh requests and produce no refresh toast.
Admitted operation feedback waits for model receipts; at most 32 local jobs,
including pending presentation completions, are retained. Manual refresh requests
retain their aggregate receipt count. Models and queued callbacks retire with
their windows. Watcherless three-mode acceptance verifies multiple independent
windows, preserved selection and rows already visible at the success signal.
FileOperations retains one weak feedback owner per pending UI job. Its live
LocalFiles adapter publishes completion in the initiating window after rereads;
the persistent host only supplies the existing fallback when that owner retired.
Creation and history shortcuts use the same adapter, not separate toast routes.


## Retained Filesystem Identity And Command Ordering

The native diagnostic owner adds only the process-local fatal-error-box flag,
preserving caller error modes. Fatal evidence remains with the bounded native
observer; a system hard-error dialog cannot keep that process alive before exit.
This changes no ordinary window palette, layout, timer or live-process policy.

LocalFileSnapshot uses the native model's pathIdentity for its metadata hash.
Captured display paths retain their original spelling; Windows aliases share
one node and Linux case-distinct entries remain distinct. Root/expansion/scroll
restoration does not enumerate a second tree or allocate a frame cache.

AppMenu row ordering is opt-in and reuses existing QWidgetActions, including
paired ActionButtons. A threshold-crossing left gesture cancels activation and
uses the shared heap-owned native drag factory with a bounded whole-row pixmap
and the MenuList drop-indicator painter, then commits one row move on drop.
Ordinary menus and right-button input retain
their existing routes. Hiding clears the gesture and menu destruction retires
its callback. FileShellCommands persists at most 4096 stable row identities and
replaces only offered slots; disabled preferences retain their historical slots.
Live moves and reopened menus share independent stable divider identities.
Versioned order records migrate legacy divider positions to their offered
boundaries while retaining user command order and absent-command slots. New
identities inherit the next offered anchor instead of blindly appending.
Preview and commit consume the same insertion boundary, including both sides
of each divider. Transparent command previews reuse ActionButton content and
PixelPaint menu rows; no captured rectangular widget background is exported.
Transient selection paint requires the pressed pointer to remain on that row;
logical selection and check state are never used as stale pointer feedback.
Cancellation remains terminal even if native grab return re-arms Qt's private
button-down state. Only a new activation can admit it again. Native drag execute,
retirement and final pointer re-admission share FileDragSource. Escape/modifier
events cannot invent keyboard selection ownership; navigation, activation and
type-ahead enter the MenuList keyboard owner explicitly.
MenuList context-target selection owns only a persistent index and guarded popup,
not another editor. Popup hide/destruction retires that target with a generation
guard. Releasing an editor does not reset the independent pointer owner, avoiding
rename handoff flicker. Native-collapsed divider slots allocate no paint/drop
geometry and separators are clipped to the existing menu panel.
Real-entry acceptance records admission and reorder CPU elapsed times separately
from memory samples; neither is presented-frame latency. Windows samples include
Private Bytes, private working set, total working set and peak total working set;
Linux samples use smaps_rollup private pages. Popup/button destruction and bounded
object inventories remain required independently of allocator-retained memory.

Association discovery/invocation remains inside the native shell helper, with
64 handlers per extension and no GUI-process COM extension lifetime. Multi-file
commands require both common registration and native selection support. Native
icons keep existing byte/cache budgets; no per-handler process or new watcher.

## Presentation Checkpoints And Native Location Icons

RasterIcons gives plus one common 90-percent optical extent inside an unchanged
canvas, for both tinted symbols and native raster access. Normalization occurs
once per cache miss; asset hashes, button metrics and hit areas are unchanged.
WrapLayout.setDesignItemSpacing stores scalable design units alongside its
existing physical-pixel setter. Only the bookmark header opts into four units;
ordinary command rows retain eight. It needs no page-local scale signal handler.

ActionButton.setLabelRevealOnHover is an opt-in presentation variant. Its public
owner lazily owns one bounded QVariantAnimation; ordinary buttons allocate none.
The same intrinsic metrics drive clipped/faded text and animated width. Commands
layouts may compact other buttons before wrapping, but do not override explicit
hover revelation. Hide/deactivation reset and stop the animation; disabling the
variant destroys it. No page-owned timer, animation or width calculation is used.
The catalogue exposes hover-label-reveal beside the existing button variants.
Only opted-in buttons enable mouse tracking; disabling the variant restores the
previous tracking setting. Animation endpoints are configured under a signal
blocker so reversing a finished animation cannot publish an obsolete-time width.
An opted-in Commands row reserves its revealed-label minimum together with other
commands' compact minima. This keeps trailing commands on the same row instead
of changing menu height during hover. Ordinary rows and Gallery minima are
unchanged. Each animation step activates its parent layout before the next paint,
so adjacent controls never retain their pre-expansion geometry for a frame.
Revelation retains keyboard focus only when this button received a keyboard
focus reason, never from the window-wide keyboard-focus paint flag. Mouse press
clears that intent; release and grab retirement reconcile after native button
event processing. This prevents a clicked command remaining expanded on exit.

FramelessWindow emits presentationAboutToSuspend before entering the native
minimize transition. The page-state owner checkpoints the visible browser's
current identity/offset before native visibility prevents capture. A pending
structure anchor receives the same current viewport, not an obsolete scroll.
Snapshot capture and widget retirement remain after the native transition;
this adds no directory enumeration, frame cache, wait or timer before minimize.

SystemFileIcons recognizes platform-standard Desktop, Documents, Downloads,
Music, Pictures, Movies and Home paths through QStandardPaths, not menu labels.
Windows obtains their artwork from Known Folder PIDLs; Linux uses native icon
theme names. The shared bounded icon cache keeps the initial image while a
larger version is requested. Ordinary folders and archives retain application
fallback artwork. Default quick access includes the six user-content locations;
missing platform paths are omitted and existing user removals remain respected.
The quick-access order upgrade is versioned in the existing bookmark record:
only system children are reordered into the default inventory's existing slots.
Names, user entries and later explicit drags are preserved after that upgrade.
The quick-access header command persists its visibility in the same encrypted
bookmark record. Disabled quick access emits no group/child rows; restoration
reconciles deleted default entries through RuntimePaths' native location inventory
and reattaches those system entries without clearing user-created favorites.
The header reflects the already-loaded model instead of rereading the store.

NoticeTip's optional boundary anchor retains the primary target's vertical slot
while following the owning boundary's right edge. If the boundary is hidden,
the same tip uses its visible parent's left edge, not a title-bar command.
SideNavigation uses that shared strategy for update notices, matching the
reference host. Eligibility, click behavior, one-hour dismissal and version key
remain with the original notice owner through hide/show and width animation.

## Menu Presentation Catalogue

AppMenu's vertical command column aligns icon-bearing and iconless siblings at
one level. Paired commands are independent horizontal buttons: an iconless half
does not inherit that column's empty glyph slot. Minimum content width is an
explicit scalable AppMenu input; the browser opts into 188 design units, without
adding fake button artwork or constraining longer commands. A contextual popup
over another menu consumes its dismissal press instead of replaying into the
underlying row. Actual cascade parents retain their existing pointer routes.

Bookmark row actions share ActionButton. Drive children retain their new-window
artwork; other filesystem entries create that action only for the pointer row.
Retirement disables and disconnects the action immediately and destroys its
button after the current event returns. Delegate painting retains no offscreen
buttons. The two trailing commands use four scalable units, independently of
the label/icon gap. ActionButton's on-interactive-row context strengthens only
its hovered flat fill; ordinary button and theme interaction colors are unchanged.

HoverTip uses the same QTextLayout for measurement and painting, including the
font, scale and actual wrap width. It does not estimate height using a different
word-wrap path, avoiding phantom second lines on short filesystem paths.

Command menus and list menus are usage categories, not separate theme palettes.
AppMenu owns their common horizontal content inset (six design units), including
native action padding and embedded history controls. The ordinary vertical outer
padding remains unchanged. Row hover, selection, press colors, icon/text spacing
and file-view geometry are not changed by the inset contract.
The catalogue exposes ordinary commands, paired commands and a standalone checked
MenuList, plus the actual favorites-tree and version-history compositions. Each
base presentation has a registered variant guard; using a specialized composition
does not count as demonstrating the standalone list presentation.
AppMenu.contentLayout owns the Rows and Form content policies. Rows adds no
second inset; Form adds one common four-unit inner inset and uses the same
six-unit shell inset on all sides. Filter and history use Form, not a
history-specific layout. Status labels and footer commands share that layout;
the footer must not add a second inset of its own. Other menus retain Rows.
The ownership gate rejects newly embedded plain QWidget forms which create their
own root layout instead. Existing specialized scroll/color content is not a new
default form recipe. New special policies require an explicit audited exception,
not a caller-owned alternative margin. Menu rows use the menu spacing semantic
of PixelPaint.menuRow; file rows retain their physical inter-row gap.

## Default Folder Handling And Inline Composition

An explicit Windows folder-verb launch starts the existing bounded selection
stand-in before forwarding. Only the runtime that claims the per-installation
channel reconciles the registration journal. Forwarding adds no worker or
retained state and no longer writes the shared journal on the selection path.

The cold Shell bootstrap owns up to two hidden native HWNDs and two COM view
identities (one for each distinct parsing PIDL), and revokes both live and
pending registrations before delivering the settled selection once. The existing
200 ms settlement (sampled at 50 ms) and 3 s expiry use the existing timers.
The native package launcher retains a single readiness event and its child
process handle only on the folder-verb path, for up to eight seconds outside
the installation lock. No new worker or cache.

The Explorer observer reuses tab counts from a complete current discovery
scan before first hide. Each of the existing eight candidate records owns one
count and one scan revision; no inventory of unrelated windows is retained.
An incomplete scan or a new Shell registration invalidates that evidence.
Unverified handoff falls back to tab enumeration, and native close always
rechecks using a fresh enumeration. No new observer, timer or worker is added.

Each active visibility lease owns at most one out-of-context SHOW/HIDE subscription
for the exact admitted native thread (up to eight, none idle). The installing
GUI thread only re-posts hide for the matching visible HWND/property token.
No worker, timer or process inspection is added to the event callback. Remove
the subscription before releasing or restoring the window, including host loss.
Lease preparation overlaps the first folder probe on the observing STA. The
candidate retains at most one bounded prospective path, reusing it only on the
same Shell revision and within 16 ms of the probe's completion. No selection
is read into this slot. Hide still requires the primary's recovery lease. Each
subscription retains first native HIDE, first/last visible SHOW and GUI admission/paint tick
values; the callback writes no logs and adds no timer or worker.

Unexpected observer exit retires all in-flight GUI requests and native leases
before recovery. At most three replacement starts per minute per primary owner;
one queued callback is generation-bound to that exit. Explicit disable/exit
invalidates it. Registrations are rechecked before restart. No periodic recovery
worker or additional retained directory state is introduced.

Whole-transaction audit follow-up (2026-11-29): visibility leases now bind a
unique native window property token, not merely a reusable HWND/PID/thread tuple.
Restoration invalidates the GUI request before late success can publish. A
successful Quit whose HWND is still alive retains its bounded safety lease until
native destruction or timeout; the final close checks deadline/token after COM
reads. Candidate scanning and advancement reject/defer COM reentrancy. GUI
receipts compare exact actual selection-model rows, not pending intent. No new
worker, raster, cache or periodic timer is added. Native property tokens retire
with restoration/window destruction. Validate stale receipt, changed incarnation,
Quit-without-destruction, malformed IPC, shutdown and whole-process memory.

Explorer observation extension review (2026-11-28): FileManagerIntegration owns
one optional disposable Windows STA host, one pipe reader and Shell subscription.
Disabled demand is zero; enabled demand allows eight candidates, 256 selected
paths and one MiB per IPC frame, without rasters or filesystem caches. Bounded
10 ms active readiness sampling, two-second Shell recovery and 30-second
direct-launch recheck live only in that host. Readiness expires at three seconds,
selection settlement at 300 ms only while selection is empty, and GUI
acknowledgment at 2500 ms. A provisional local-file navigation URL may admit
early concealment; the real Shell view must confirm its identity before handoff.
The parent integration owns up to eight HWND/PID/thread visibility leases and
one demand-only six-second safety deadline per lease. It hides only after lease
admission and restores on host failure, cancellation, disable or timeout. The
host also restores on mismatch, failed Quit and normal exit. No raster/cache or
worker is added. These supersede the earlier always-visible policy; hidden
window recovery after simultaneous parent/helper crashes remains unproven.
The optional Win+E hook filters plain Win+E only and performs no COM/disk work.
It runs on one additional native-message QThread only while direct launch is
active, so a stalled Shell call cannot stall the hook callback; exit removes the
hook and joins that lane. The existing selection adapter owns at most two
registration cookies for equivalent parsing identities and forwards at most 256
items/256 KiB per native batch, retiring both cookies together.
Explicit Explorer bypasses are acknowledged before launch, single-use, capped at
32 paths with ten-second expiry. Disable/exit retire all native resources and
requests. No page timer or new UI shell is permitted. Process-tree cold, churn,
concurrent, cancel and reentry measurements remain required, not inferred from
quotas. Native input replay requires separate authorization.

FileManagerIntegration owns the opt-in native folder registration, its durable
prior-value record and ownership-checked restoration. Windows uses per-user
Directory/Drive verbs, explicit Computer and Explorer Win+E CLSIDs, and the
two Folder open/explore command overrides. The Folder default verb stays intact.
Virtual namespace targets use explicit system Explorer dispatch before GUI
presentation. The optional direct-launch hook belongs only
to the observation host above, never the desktop/taskbar. Linux uses GIO's
inode/directory handler and the existing desktop
entry owner. Ordinary application-menu startup retains session restoration;
external paths use FileBrowser.openAddress, including its existing network worker.
The external browser reuses ChildWindowHost and the shared FilesPage layout.
Rollback preserves values replaced by another application. Acceptance writes only
an isolated Windows registry subtree or a child process's isolated XDG directories.

PopupSurface owns one bounded input-method focus bridge per active popup editor.
It follows the actual native focus window, preserves the previous focus proxy,
and retires with the editor. TextInput and WrappedTextInput forward composition
state to that owner. Candidate gestures received through a popup grab cannot
submit the inline editor; neither Enter nor Escape ends an active composition.
Editor context menus are asynchronous owned AppMenus, never stack menus inside
their editor's nested event loop. Cascading-menu cleanup only retires actual
action-linked descendants, not independent editor menus.

NavigationSplitter persists sidebar visibility, compact state and logical width
through RuntimePaths.settings. Width round trips use Theme.scaleFactor, not the
displayed percentage alone. Animation endpoint setup is signal-blocked so the
previous transition's final time cannot publish an intermediate wrong width.
Restoration refreshes the native splitter handle before presentation.

NavigationSplitter owns one finite QVariantAnimation for sidebar width, shared
by the title command and SideNavigation's collapsed state. A transition relaxes
only the sidebar width constraints, then restores the normal constraints when
it finishes. A direct width drag stops that motion before taking ownership;
scale changes settle it through the existing splitter layout entry. Pages may
not implement separate sidebar clocks or animate their own copy of the width.
titleToggleSharesTheSidebarTransitionOwner covers expansion, collapse and rapid
retargeting; the existing native splitter-drag contract remains mandatory.

## External Filesystem Transactions

Application exit is a cancellation boundary for FileOperations. The existing
owner marks queued, archive and native work cancelled at aboutToQuit while the
main native window still exists, and asks its owned Shell surfaces to unwind.
The updater keeps a five-second graceful cancellation interval. If an exact same-installation
runtime has removed its exit endpoint and all visible top-level windows but
remains stuck in teardown, the identity-pinned updater may retire that process
after that interval; a still-visible runtime retains the original full wait. PID birth and executable path are revalidated at the
termination boundary. No unrelated or still-visible runtime is terminated.

LocalFiles owns native change notifications, the bounded parent-directory watch
for the current location, and invalidation of loaded-directory identities.
Removing a directory retires its descendant metadata before Qt removes nodes.
FileBrowser prunes expansion identities and commits one retained scroll anchor
only after the paired model notification stack unwinds. Nested notifications
must balance even when restoration or sorting suppresses anchor capture.
Never lay out a view synchronously from rowsRemoved/layoutChanged, disable its
updates while waiting for filesystem enumeration, or poll deleted paths.
Snapshots must not interpret an invalid non-root path as the computer root.
FileSynchronizationTests runs two public browsers against a separate guarded
temporary-data mutator in all three modes, batch/stepped removal, same-name
recreation and removal of the current directory. A coalesced delete/recreate
may retain selection of the same surviving path, but never a missing identity.

## Native Drag And Transfer Conflicts

SmoothScroll owns drag-wheel and edge motion for all file views. On Windows,
OLE can consume WM_MOUSEWHEEL without dispatching it through Qt. The active
drop-target lifetime therefore owns one GUI-thread WH_GETMESSAGE observer;
it forwards a removed wheel record into the existing scroll owner exactly once
and retires on leave/drop/hide/destruction. It neither polls input nor installs
a global hook. Other platforms retain their ordinary Qt event route. FileDrop
resolves chrome outside the viewport to the current directory, independently
of projected footer rows and changing scroll positions.

LocalFiles admits valid same-name destinations; FileOperations performs bounded
worker preflight and pauses the job before mutation. FileBrowser hosts the one
public confirmation, with a bounded name summary. Rejection/destruction releases
the pending job and any archive-export lease. Approval merges real directories;
file replacement stages the source and retains a uniquely named rollback copy
until commit. Same-directory moves, cycles and following target directory links
remain prohibited. Files already transferred before a later I/O failure can
remain at the destination, as with an ordinary multi-file filesystem operation.
This is not an all-or-nothing transaction across the entire selected tree.

NativeClipboardTests validates real clipboard MIME/receipts without claiming
window presentation. FileBrowserTests independently requires exposed windows
for menu geometry and interaction. A private Windows window station may isolate
clipboard ownership, but requires separately authorized creation privileges;
it is not a reason to relax exposure assertions in visual tests.

Normal runtime logging uses native single-record append, not cached QFile
offsets shared by unrelated processes. Runtime files use the shared local-date
path and retain the latest three daily files; individual daily files have no
size cap, matching the imported daily policy. Legacy runtime.log and its previous file
remain untouched and exportable. Daily pruning and writing do not call
Qt filesystem operations under the message mutex. Linked/junction log roots
keep daily naming but do not prune existing files. Export and four-process
record-integrity tests are separate from deliberate native-fault recording;
none of them alone proves an unrelated historical crash has been reproduced.

## Visual Acceptance Entry

ScrollStyle::install is the idempotent application-style owner used by main and
every frame_ui-linked widget test. WidgetTestEnvironment composes the existing
QtTest entry rather than constructing private view styles. Pure native window
backends and CPU bitmap benchmarks retain their separate acceptance domains.
The build gate discovers widget test targets from CMake and rejects unregistered
raw QtTest/manual entries. Visual evidence must assert shared scrollbar style,
one SmoothScroll owner and one ScrollMotion per bar before capture; a FileTable
alone is not evidence that the application bootstrap was run.

## User Archives

FilesPage captures one selection for Copy Path and the 7-Zip submenu in every
browser mode. Copy Path replaces clipboard MIME with newline-separated clean
native paths; file Copy/Cut retain their existing URI/MIME contract and receipts.
FileOperations owns archive jobs in the same bounded single-worker queue as
filesystem jobs. Archive commands have a separate completion signal, never a
second generic filesystem toast. Page destruction cancels its archive operation.
The shared ArchiveProcess owns the pinned CLI process, hidden Windows creation,
UTF-8 technical-record parsing, private stdin passwords, bounded output and child
reaping. Signed updater validation remains separate and unchanged. User archive
operations stage output, require explicit overwrite, reject traversal and
retain originals on cancellation. No external GUI archive-manager dependency is
introduced. The archive browser reuses virtual FileTree, public dialogs and
ChildWindowHost; only metadata survives a process call, not a widget per entry.
Compression progress reuses the existing archive worker and percent channel.
Each admitted job owns one pause flag and, while its child is live, at most one
Windows process handle. At most two detailed updates per second carry bounded
current-file text and scalar metrics. Clicking the scrim moves presentation to
one ChildWindowHost layout per job; it does not duplicate the worker or retain a
hidden progress card. No separate sampling timer, source inventory or raster.
Archive progress and update details share a single-line label whose assigned
width is independent of the current text. Live values only invalidate paint;
the label retains one text value, no text raster or timer. Archive progress
keeps a stable window caption and shows the growing percentage in TaskProgress.
ChildWindowHost mounts an optional fixed footer beside the existing scroll
content in one container; both retire with the child. No additional backing
surface or timer is required.
Link metadata remains browsable. Extraction resolves only closed relative
internal link graphs through native filesystem APIs; missing, escaping, cyclic
or unsupported links are skipped with one completion report. Ordinary files
continue and the source archive is never rewritten. Opening creates the shared
child directly; loading, password and retry use its viewport without a preceding
modal overlay or a transient row above the table.

FileDragSource is the single delayed native-file rendering owner. An archive
starts the ordinary native drag immediately; a target's synchronous MIME data
request admits selected extraction to FileOperations, while the guarded rendering
transaction continues UI dispatch. No page pumps events or decodes archives.
Retirement cancels the wait; late results own no view. One export cache per live
archive and the MIME/job lease keep temporary sources alive through clipboard or
asynchronous in-process transfer completion, not through hidden page widgets.

## Native File Commands

FileShellCommands owns ordinary command choices and bounded helper jobs. The
normal executable's --file-shell-host entry constructs only QCoreApplication,
before runtime configuration or any application window. Windows inventory and
invocation use IContextMenu with freshly resolved stable verb descriptors, never
persisted native ordinals. Linux exposes public GIO application associations,
not private file-manager plugins. Native inventory is limited to 2048 entries,
eight contexts and a 1 MiB serialized cache budget; three workers bound helper
work and at most two user commands may execute concurrently. Retired owners
cancel their query; no per-entry widgets are retained.

Only Windows list/invoke helper children use Explorer-compatible non-high-entropy
addresses through a native process-creation mitigation attribute. Ordinary ASLR,
DEP, the main executable and thumbnail/network helpers retain their existing
security policy. This supports legacy shell extensions without loading them into
the UI process, rewriting their binaries or adding application-specific commands.

MenuList::setCommandModel is the shared virtual text/check-row presentation.
Native commands retain their ancestor metadata and borrowed system bitmap
artwork; only a top-level choice is persisted. Enabling it includes its native
descendants without independent child checkboxes. MenuList paints visible
icons through the bounded 2 MiB native-menu cache; AppMenu owns content-row
submenu anchoring and the pointer corridor as well as ordinary QAction cascades.
The mixed workload records that cache's existing charged bytes alongside the
other shared caches; the observation adds no entries or lifetime extension.
Pages provide model metadata and callbacks only. Changes to check state do not
reset the model or recreate popup controls. ShellNew and existing built-in file
commands are excluded. Native default network-location commands remain separate
from optional third-party choices. Windows uses the native network-location verb
and WNetConnectionDialog1 for mapping; it stores no network credentials itself.

FileLocations owns address normalization and terminal argument construction.
Only named terminal aliases are accepted, not arbitrary shell command strings.
UNC paths enter cmd through a quoted environment value with delayed expansion
disabled. Network resolution runs in the bounded helper; Linux uses public GIO
mounting/authentication and requires the desktop's native filesystem export for
Qt filesystem browsing. Missing desktop services report failure rather than
claiming a private plugin or replacement SMB implementation. Without a supplied
share endpoint, parsing/interface tests do not certify an authenticated LAN
connection or a network-drive mapping.

FileDrop owns admission and routing for details/tree/tiles, including the
adjoining browser chrome. Supported MIME enters a drag session even when the
initial row is not an admissible destination. Native QAbstractItemView drag state
remains the admission authority. SmoothScroll uses its existing per-axis
animation for both drag wheels and continuous edge velocity; native incremental
auto-scroll is disabled only for that gesture and restored on retirement.
Animation retargets configure endpoints without emitting stale intermediate
values. Leaving or cancelling releases motion immediately, and re-entering
chrome starts the same session contract.
Scrollbar changes reproject the preview against the current visible hierarchy.
Ordinary folders and archives always use CRF artwork; native drive/computer and
file association artwork trims transparent canvas once in the bounded native
cache. Image thumbnails do not undergo this icon-only normalization.

Windows compiler include records are normalized to Ninja's UTF-8 dependency
protocol by one compiler launcher shared by the application and Qt backend.
Source /utf-8 alone does not control localized diagnostic bytes. A real native
fixture changes only an included header and proves that Ninja recompiles its
object. The clean-cache allowlist retains the launcher-generation marker; a
launcher generation change invalidates old untrusted dependency records once.

## Browser Popup Data And Layout

Inline menu edits have one MenuList submission gate. The first outside left
click commits the field and consumes that click's press/release, never also
opening the row underneath it. Enter/confirm share that commit; Escape cancels.
Only the active field and its callback are retained, and editor retirement clears
both. Favorites keep adaptive content measurement with four shared spacing units
of horizontal comfort. Native and embedded menu overflow bands use the same
stronger edge curve, with an opaque outer edge and readable center arrow.

Browser restoration retains the top visible row identity and its intra-row
offset in addition to scrollbar coordinates. Snapshot/native handoff restores
that anchor after layout, so newly enumerated preceding siblings cannot shift
the visible hierarchy by one row. This does not wait for filesystem I/O before
showing a window and does not retain invisible widgets or full-frame rasters.
Projection model resets restore root, expansion and layout synchronously after
the native view reset slot. They never publish a collapsed hierarchy and repair
it on a queued repaint. Page reentry uses the same presentation preparation as
taskbar and tray restoration; view construction applies columns and expansion
before showing the view. Restoration signals do not rewrite expansion intent.

RuntimePaths owns one settings.ini for ordinary preferences and window state.
Startup merges old window-state.ini without replacing newer keys and retires it
only after an atomic settings sync; invalid/unwritable sources are retained.
Bookmark records use RuntimePaths::userData, not a page-owned codec. The pinned
upstream AES-256-GCM codec uses native CNG on Windows and OpenSSL on Linux.
Owner-only secure/user-data-key.bin accompanies separate browser/bookmarks.bin
and browser/session.bin below config/secure. Other private modules use their own
named directories below secure. Native menu choices are ordinary settings.ini preferences,
not another private data domain. Future private modules use bounded validated
namespaces, not pre-created directories or a catch-all vault. Copying the entire
configuration preserves portable data and its key.
This prevents plaintext inspection/tampering, not access by someone who already
possesses both key and data. Missing/corrupt keys never cause automatic rekeying.
Legacy INI ciphertext and user-data.key migrate only after every record is
authenticated and every BIN write is verified. Invalid inputs remain intact.
Unchanged values do not rewrite ciphertext. The shared update/history handoff
exports legacy authenticated records before starting an older runtime; shutdown
edits mirror that temporary projection. New startup imports and retires it.

TextInput trailing actions use ActionButton's explicit icon-only presentation;
QAction text remains the accessible command name through later action changes.
The shared 28dp slot cannot inherit label-driven minimum width in archive forms
or any other host. Settings artwork uses the same offline source registry and
normalized ink canvas as other exported glyphs; navigation has no private scale.

BackgroundProcess is the shared silent-helper launch policy for native shell
queries, archive jobs and update/history protocol probes. Windows hides the
helper and explicitly suppresses application-start cursor feedback while
preserving caller flags. Public terminal/application launches remain unchanged.
Popup command receipts use the same AppToast queue and Success tone as ordinary
commands, placed outside the popup body. Existing owner space is reused first;
only a lack of outside space requires a non-activating passive surface.
Ordinary in-window receipts retain selectable content and existing positioning.
Filled command text prefers white while its normal-face contrast is at least
3.5:1, then switches to black for lighter fills. Normal/hover/pressed lettering
uses the same enabled base accent instead of changing with hover darkening.
Disabled content retains the
4.5:1 candidate guard. This is based on final color luminance, not HSV percentage.

SelectionBand owns slow-click admission for all three file views, but Qt's native
SelectedClicked edit trigger owns the pending edit and double-click cancellation.
The view adapters only expose the protected native edit entry; no extra rename
timer or editor lifetime is maintained. F2, selection bands and checkbox/disclosure
gestures retain their separate admission. FileBrowser routes auxiliary mouse
buttons once on release through the existing back/forward history owner.
FileDrop::resolveTarget is shared by preview, admission and commit: tree indentation
gaps resolve an ancestor by the scaled indentation distance, mirror RTL, and clamp
to the visible browser root. No directory enumeration runs during pointer moves.

AppMenu reconciles pointer-only row editors and native action hover against
actual menu/submenu bounds. Repeated presses on an already-open plain submenu anchor retain that popup;
checkable anchors still receive every click. Virtual menus default to 18 visible
rows, bounded by available screen height. SelectionBand owns one persistent
pointer index through blank-area gestures, including stationary repeated presses
and releases; it preserves the actual current hover rather than hiding all hover.
Plain-text file types use the shared fallback without scheduling system artwork.
Leaving for a row's child editor is not leaving the
row; selected/keyboard-owned editors are not pointer hover. Delegates query the
shared pointer row independently of editor presence, preserving one selected
command editor through layout changes without retaining hover color. Custom AppDialog content is
attached before its first layout/show, and asynchronous properties statistics
never insert a transient footer row. PathBar suppresses path hover tips without
removing accessible names or changing other command tooltips.

AppMenu owns paired command rows with two existing ActionButtons, equal flexible
tracks and shared spacing. Copy/Paste and Cut/Delete retain separate action
admission, enabled state, keyboard focus and normal popup-chain dismissal.
All native menu separators use Theme::dividerColor through PixelPaint, including
submenus; no page owns a separator palette or duplicate command painter.

FileViewportFade projects only nearby native visualRect/indexAbove/indexBelow
metadata through the existing item delegate into the ORIGINAL header/footer
background bands. PixelPaint shares the edge gradient with menu scrollers.
No overlay covers the file viewport, no viewport margin/range is changed, and no
full-frame raster is retained. Footer backdrop is input-transparent and released
on hide. Header/footer text and controls keep their existing position and hit
testing. Blank background menus omit archive/rename/bookmark commands and Copy
Path captures the current directory, independent of retained item selection.
Tree branch/checkbox background projection uses FileTree's existing drawBranches
owner at both edges. Chrome remains inside original bands; the browser page alone
requests a 34dp header. Footer background clicks reuse the native selection engine
without rename/autoscroll; controls retain exclusive hit testing. MenuRow allocates
one fixed physical-pixel gap before drawing, avoiding fractional-DPI scroll-phase
differences from independently inward-rounded row edges.

FileOperations warms a bounded native ShellNew/XDG-template inventory off-thread,
then creates folders, empty text or copies genuine document templates in its
existing single-worker queue. Creation never overwrites a collision or accepts
path separators; arbitrary ShellNew Command handlers are not executed. Tree
context creation captures the operating row's parent; drive-root siblings have
no writable virtual parent. File type availability is refreshed by normal Refresh.

AppDialog is the sole child-window handoff-scrim motion owner. ChildWindowHost
retires only the source dialog in AppDialog::finish's scoped completion, through
a 140ms QVariantAnimation. Accepted child-opening callbacks opt in through
setChildWindowHandoff; asynchronous completions call finish. Ordinary callbacks
still close the overlay BEFORE operating the window; unrelated child opens do
not retire another form. Retiring
backdrops are input-transparent, lose active-dialog identity immediately and
release on animation completion or owner destruction; a newer dialog retires
any previous transition. Activity feedback still belongs only to ActivitySweep.
Same-host embedded AppDialog replacement keeps the old scrim visible until
the new overlay is shown in the same dispatch, then retires the old widget.
There is no queued backdrop, added animation, raster, or persistent scrim.
Chrome fades use the complete original band height. The header bottom horizontal
rule is currently not painted; column resize grips and menu separators remain.

Computer-root capacity roles are cached QStorageInfo mounted-volume counters,
queried on one asynchronous worker, never directory totals or paint-time I/O.
Refresh/enter-root/application activation coalesce while a query is pending.
LocalFileSnapshot retains these plain counters for first-frame restoration.
FileDelegate paints TaskProgress's shared rail/fill only in the root details/tree
size column; available space at or below ten percent uses the danger role.
Tiles and normal folders retain their existing size presentation. No per-row
progress widgets, background polling timer or platform branch exists in the page.

Tile rename uses the shared WrappedTextInput's font and document padding. Its
width stays inside the tile name block and its height follows wrapped document
lines, capped by the viewport; one editing widget is destroyed when editing ends.
FileTiles owns TileThumbnails: only painted
visible local images request work, at most two shared decode jobs run, and the
shared result cache is bounded to 16 MiB across live views. Each content identity keeps only its
best decoded raster. Continuous zoom paints that raster while the same two-slot
worker pool upgrades it through bounded 64/128/256px decode tiers; a display-size
change cannot replace an available thumbnail with a placeholder. Metadata changes
still invalidate identity. The last thumbnail owner destruction clears decoded memory while the
independent 128 MiB disk LRU remains reusable;
late results cannot repopulate retired generations. Image metadata/DPR/size keys
invalidate old results; oversized codecs fall back to existing icons. Runtime
packaging includes the SDK JPEG decoder and available admitted image codecs,
with native decode and extracted-package checks required on both platforms.

Automated acceptance never activates or raises a preview on the user's desktop. Windows native
contracts remain on the owned non-input desktop. WSL/build/package entry children
use build_environment.run_background with a hidden, non-overridable console policy.
Under WSL, automatic Xephyr runs inside a private Xvfb parent. A bounded 4 FPS
capture stream feeds a separate read-only Windows preview: NOACTIVATE and disabled
input are applied before mapping, with bottom stacking and no activation request.
Only two frame files and the current image are retained. Native Linux uses an
owned below-layer X11 host. The native window manager, input attestation and XTest
semantics remain unchanged. Close retires capture, viewer and both display servers.
Explicit --interactive manual previews retain normal interaction.

Asynchronous view/model restoration must keep QWidget paint delivery enabled.
The control gate rejects setUpdatesEnabled and the native UpdatesDisabled widget
attributes outside ApplicationWindowPolicy's bounded presentation transaction.
FileBrowser pending state controls restoration, not whether a visible viewport
may erase/paint. Retained metadata remains the first-frame source across modes.

FileBookmarks owns root config/settings.ini fileBrowser/bookmarks metadata only.
FileBookmarksMenu and VersionHistoryMenu reuse MenuList: at most one visible row
has a persistent command editor; scrolling retires it and popup close destroys
the whole menu. Opening favorites does not scan paths or create filesystem
watchers. History mutations retain completed rows and have a History worker role,
never publishing download state or replaying download/restart completion signals.
Startup completion preloads the lightweight history inventory off the UI thread;
a cold pending menu reserves one row without a transient loading-text label.

Properties uses AppDialog::content, not an independent native child window. The
existing asynchronous FileStatistics owns traversal, and dialog content layout
requests recompute the shared content-height policy without timers. Closing the
dialog retires the form and cancels its statistics owner. Completed read errors
remain bounded diagnostic tooltips, not an extra footer that clips the form.

## Application Behavior

UpdateController owns foreground/background admission. A bounded single accepted
foreground command may wait behind history or cleanup, without creating a
competing installation worker. One shared drain prioritizes that command,
then requested history and cleanup work. UI busy admission, cancellation,
shutdown and reentrant observers use the same owner; no polling timer is used.
History mutations accepted while cleanup holds the shared lock use that same
bounded history queue; refresh coalesces without replacing a queued mutation.
They publish only history state and cannot replay download completion.

ApplicationBehavior is the app-owned close preference and login-startup state
owner. Close policy lives at application/closeAction (ask/exit/tray), successful
native startup changes at application/autoStart, and SideNavigation's stable
page keys at navigation/lastPage. All are stored through RuntimePaths in root
config/settings.ini, never page files or registry/AppData preference copies.
RuntimePaths also resolves the OS login-startup directory; registration itself
must live there, not in the private settings directory. Native state, not a
stored checkbox, determines whether startup is actually enabled.

DesktopShortcutService reuses native ShellLink generation for the current-user
Windows Startup folder (no elevated task or admin requirement), and escaped XDG
desktop entries on Linux. Product marker and exact launcher ownership are checked
before update/removal; foreign entries and symlinks are not replaced. Launcher
selection uses RuntimePaths::launchTarget, including portable root launchers.
ApplicationBehavior runs at most one short-lived worker, persists only successful
changes, and rolls native state back if config commit fails. Page exit destroys
only controls, not an admitted OS operation; workers release after completion.

ApplicationWindowPolicy is opt-in for the normal main entry. Child windows retain
their close semantics. Ask supports exit, tray and cancel; chosen actions persist.
The normal entry disables Qt automatic last-window quit; only an admitted policy
Exit requests application shutdown. Temporary tray/popup visibility cannot end
the process. Acceptance/screenshot entry points retain their own termination.
Explicit tray Exit bypasses the close preference, and child close vetoes are
respected. A missing tray minimizes to the taskbar rather than hiding the window.
Tray hide/minimize releases TemplateWindow's active page through the same page
state capture/recreation owner, preserving lightweight file identities, mode,
selection, scroll and category state, not invisible models/watchers/widgets.
Retirement commits after native state-event dispatch and validates the current
presentation generation. An immediate restore cancels obsolete retirement;
stable hidden/minimized pages are destroyed at the next owned dispatch, not
kept resident. Do not synchronously delete a page inside the native widget walk.
Native tray publication is injectable so isolated tests never register icons in
the user's shell. Real OS login and physical tray-pointer delivery remain separate
acceptance boundaries; native startup files are tested in temporary directories.

AppMenu owns a logical screen-point anchor captured once at aboutToShow and applied in showEvent, including when
Qt tray dispatch calls the QMenu base popup directly. Painted bodies, not their
transparent shadow bounds, align with the pointer. The body opens to the right
when it fits; otherwise it opens left and is clamped to the work area.
Screen bounds are chosen at
that point; no native-pixel coordinate is manually scaled a second time. Desktop
provided platform menus retain their native positioning and D-Bus menu export.
QSystemTrayIcon uses the Qt Windows notification-area backend and Linux SNI/XEmbed
backends; this is an adaptation, not a copy of the upstream custom Win32 backend.
Linux requires a desktop tray host (GNOME may need an extension); a missing host
retains the taskbar fallback. Real Wayland/GNOME/KDE shell-pointer acceptance is
not implied by isolated X11 tests. QtDBus is present in the existing Linux runtime.

TitleBar clears transient hover and pressed state for all caption buttons on
window hide, deactivation and state changes. Caption painting uses the common
PopupSurface pointer guard; checked pin/theme state is not cleared. Native
caption delivery need not produce a Qt Leave or button release before hiding.
The presentation commit repeats this same reset after re-enabling updates, so
invalidation suppressed during reconstruction cannot leave old caption pixels.
FramelessWindow prepares suspension before native minimization or tray page
release: reset caption feedback, synchronously repaint it and (on composed
Windows desktops) drain the submitted DWM frame. This updates the shell's saved
surface before hiding; restoring and clearing state afterwards is too late.
The same entry covers the Qt minimize slot and native SC_MINIMIZE. Preparation
is idempotent until the next presentation; no timer or hidden view cache is used.

The normal local home opts FileBrowser into root fileBrowser/treeZoom, tileZoom,
treeHeader and detailsHeader preferences. Samples and component demos do not
write them. Public FileTable column serialization is reused; slider/header release
and page destruction commit changed values, never each pointer-move frame.
Restoration primes the real viewport layout without waiting to activate the shell.
FileBrowser::retirementState retains plain metadata for the current root, expanded
directories and their ancestors. It retains no QObject, watcher, icon texture or
hidden widget. LocalFileSnapshot exposes these completed rows immediately when
recreating any of the three views. Fresh LocalFiles enumeration revalidates them
asynchronously; the existing view commits native rows with saved selection,
columns and scroll in one synchronous transaction. The temporary metadata is
released at that handoff. Cold navigation still waits for completed native data;
computer-root readiness requires actual root rows, not just an empty path string.
Page reentry, taskbar and tray share this owner. No delay timer or heavy
hidden-page cache is used. TileMetrics owns bounded artwork, fonts, padded paint
and grid dimensions; native item sizeHint and marquee geometry use those metrics.

PathBar retains identity-bound buttons across snapshot/native model handoff.
FileDrop rebinds its model and invalidates admission caches without retaining the
retired model. Path layout and initial tail visibility settle synchronously with
the browser presentation transaction; no queued post-presentation scroll is used.
Unchanged paths preserve manual horizontal scroll, including model revalidation.

FileDelegate owns filename hit/editor geometry and normal-weight selected row
fonts. Unchanged editor text does not submit a rename, including snapshot edit
roles and drive labels. SelectionBand forwards the original double-click event
type for row whitespace without changing disclosure, checkbox or drag ownership.
AppMenu uses Theme's shared vertical item padding for all public menus.
SelectionBand alone owns native edit-trigger policy and slow-click admission.
Selection by band, checkbox, keyboard or restored state is not a preceding click.
An unmodified completed click arms one selected row; a later click after the
system double-click interval admits rename on that same row, regardless of pixel
position or column. Drag, modifiers, disclosure/check controls, focus loss,
selection changes and keyboard input cancel the gesture. F2 targets the name
column. No delayed timer or per-view rename state is used.

Asynchronous Presentation Invariant: completed content must remain available
during revalidation. Busy notifications and unchanged identities must not insert
temporary status rows into populated layouts, clear/reset models, recreate stable
row controls, or discard scroll/selection. A cold unknown result is distinct from
a validated empty result. This is a required contract for new or changed lists,
menus and popups, not a page-specific optimization or a delayed-show workaround.

UpdateController retains the last completed plain HistorySnapshot, including an
explicit loaded/empty distinction, across reads, pin changes and failed refreshes.
Version-history menus retire on close; no hidden menu/editor tree is cached.
HistoryModel changes pinned metadata through dataChanged when row identities are
unchanged. The active row editor, selection and geometry survive pin/unpin;
command callbacks resolve current metadata rather than stale captured pin state.
Cold unknown inventory reserves one list row and uses the existing footer button's
activity feedback, never an inserted loading text row. Warm reads preserve the
completed inventory without that placeholder. Populated errors use the existing shared
history-error toast, while empty/cold errors retain the inline error presentation.
Public ReleaseNotesView owns scaled spacing between release headers.

Native Properties uses AppDialog::content and FileStatistics, not another window
shell. It shares the existing message-dialog surface, content height and footer;
the aligned form retains a bounded, elided selection-name row (full preview in
its tooltip). No independent child state or native shadow is created.
Statistics traverse metadata off the GUI thread on a bounded two-worker
pool, with one current job and one latest pending selection per owner. Progress
delivery coalesces; closing cancels without blocking. Traversal streams directory
iterators, excludes duplicate selected descendants and does not follow directory
links. A single selected folder reports its contents, excluding the container;
multi-selection includes selected folders. Windows uses metadata without opening
ordinary files and follows Explorer's size-on-disk convention (EOF rounded to the
volume cluster, compressed/sparse physical bytes); Linux retains lstat/st_blocks.
Failures retain at most eight diagnostic paths in value tooltips, not a footer
or repeated suffixes; backend error counts remain available. Volume metadata is
queried once per selected traversal root, not for each file.

FileViewFilter publishes native directory children only after directoryLoaded;
Qt's intermediate gatherer batches remain solely in LocalFiles. This applies
equally to tree expansion and native revalidation without adding delay timers.
The single current-state metadata snapshot is not a history cache or resident
filesystem model. Existing loaded directories retain live watcher updates.
Scroll and selection intent cannot be overwritten by empty pending views or by
minimized-window scrollbar clamping. Shell preparation is synchronous and must
not wait for asynchronous directory enumeration. Its reentry generation still
guards suspension. Pending file content keeps painting its shared background;
directory callbacks cannot own a disabled-widget barrier. Only the synchronous
window presentation transaction may temporarily suspend paint delivery.
Saved state and preferences enter the initial FileBrowser construction, creating
only one active view. Later preference application updates that same view through
the common column/zoom owner. Navigation to an already loaded root commits any
pending content transaction without awaiting an unrelated old directory read.
Restore timing records five direct readiness-signal timestamps, separately from
shell calls; polling observation and native presented-frame latency are not those
metrics. File watchers/models still retire with their page.
Native Windows
exposure requests a normal backing-store frame through FramelessWindow, so its
post-flush shadow commit also covers exposure without UpdateRequest or movement.
The shared frame request coalesces into one queued commit after native mapping,
then uses UpdateNow to flush retained dirty regions. A plain update is not a
commit: Qt may consider the region already dirty after minimizing. Ordinary
resize exposures do not request another full presentation frame.

FileOperations owns recycle policy admission and explicit permanent deletion.
Windows NoRecycleFiles is read, never modified. That policy selects an explicit
non-recoverable confirmation in FilesPage; cancellation leaves the filesystem
unchanged. Recycling failures never silently fall back to permanent removal.
Clipboard copy/cut actions share one MIME/receipt path; local context menus omit
copy-to, move-to and details without removing sample Items actions. Native job
completion is reported only by the persistent TemplateWindow receiver, not by
both the application and browser. LocalFiles reports non-admitted synchronous
rejections separately, including rename/drop validation and queue refusal.
All AppToast callers resolve to their top-level window before queue lookup, so
child-page and window callers share duplicate counting and stack geometry.
Toast text uses its natural line width up to a shared 560dp/work-area limit,
then wraps. Duplicate counters retain their separate stable slot and stacking.
TextInput trailing actions use the same edge inset horizontally and vertically.

## File Browsing

The Browser and legacy Items page reuse FilesPage actions and the common file
view/delegate. Items opts into FileBrowser table presentation: navigation, search
and footer controls are not instantiated. Its 61dp header is configured through
FileTable's per-instance metric owner, never a global header-height override.
TemplateWindow retains only lightweight sample data and state when Items is not
active; the view is destroyed and reconstructed by the existing page lifecycle.
The stable navigation key is items; existing page keys and numeric IDs remain.
SelectionBand owns disclosure gestures separately from selection, dragging and
Qt's double-click interpretation. Both press event types share one release
toggle; no cooldown or repeat timer can discard rapid clicks. Item views reuse
Qt SelectedClicked editing alongside EditKeyPressed rather than a new rename
timer. The shared delegate supplies TextInput and model-owned rename commits.

FileDelegate has one details-row painter for native and sample adapters: shared
rounded row gaps, themed checks, fonts and Icons::file artwork. CellLayout is also
the content-hit geometry owner; whitespace cannot become draggable because a
second formula estimates text width differently. Selection-only columns and
sample sharing/inline commands remain semantic adapter differences, not private
row painters. FileHeader owns the bounded preferred-width/ratio vectors and
FileTable owns fitting and atomic header restoration. Native last-section stretch
and automatic view resizing cannot overwrite user column preferences.
FileBrowser has no layout-inserting empty/loading/status banner; counts remain in
its footer. Sort commands are header alternatives only in headerless tile mode.
The tree circle precedes the native disclosure hit slot, retaining Qt keyboard
expansion. User refresh commands are distinct from silent state restoration;
LocalFiles reloads through Qt's gatherer and reports completion for the current
directory, coalescing concurrent requests without an additional polling timer.

AppToast aggregates identical content and severity per host into one surface.
The optional count label is created only on repetition and destroyed with its
owner. Repetition preserves selectable message text and menu state and restarts
the existing expiry policy, respecting hover/selection/menu pauses. Different
messages or severity retain independent owners in a common bottom-up stack.
At most three lightweight surfaces are active per host; up to 32 pending records
retain only message, severity and repeat count. Overflow drops the oldest pending
record rather than allocating unbounded controls. Pending duplicates aggregate
before admission. Host hide clears the queue and reclaims active surfaces; expiry
admits the next pending record. Layout reflows on lifecycle/geometry events, not
a polling timer, and retains selected text and open menus on unrelated messages.
Dynamic counter visibility must be committed before measuring the surface;
Qt's queued child show must never shrink the message after positioning. Native
geometry checks cover the first duplicate and 9/10 and 99/100 digit transitions
in both themes at 85/100/125/150/200 scale, not just stored label strings.

Surface::ensureContentLayout owns 8dp table and 12dp settings content margins.
Its layoutScaleManaged marker prevents the design-metrics binder from scaling
already-resolved margins twice while still visiting child layout owners.
Command hosts are fixed
to their height-for-width result, never expanded vertically into unused rows.
Browser top/content/footer gaps use half the common control spacing (4dp),
independently of the surface's outer content inset.
FileHeader uses action height plus one shared control gap. TextInput owns trailing
ActionButton placement, mirrored text reservation and scale updates; the browser
filter and catalogue reuse it. Local details artwork shares the sample list's
36dp icon slot rather than compact tree artwork. List zoom scales painted icons,
sharing marks and inline action glyphs/hit slots together. Tree indicators remain
compact, and expanded loaded empty folders acquire a presentation-only suffix.
FileDrop places a single-line status around the bounded drag-artwork footprint;
it never repeats the dragged filenames. SelectionBand owns hit-derived cursors.
PathBar reserves a 24dp edit-space outside its scrolling breadcrumb viewport,
including at overflow. Breadcrumb sizing and painting use the same 4dp glyph gap;
label ink is centered on the icon rather than the font's descent-inclusive line.

FileBrowser is the only home file-view coordinator. FileTree, FileTiles and
FileTable reuse FileDelegate, Surface, Theme, SelectionBand and native Qt item
selection. Only the active view exists; tile painting has no per-entry widgets.
LocalFiles owns lazy native enumeration; FileHierarchy is the identity projection
for lightweight sample/adapted metadata. Menus, inputs, PathBar, SegmentedControl
and slider purposes enter the component catalogue and mandatory ownership gate.
Inactive pages destroy filesystem watchers, view models, menus and renderers;
TemplateWindow retains only bounded history, identities, expansion, query, zoom
and scroll state. FileOperations owns admitted jobs beyond page lifetime, runs one
worker with a bounded queue, and releases copy buffers/metadata after completion.
No copy, move, recursive scan, recycle-bin operation or shell icon extraction
belongs in an item painter or UI event callback. Directory enumeration must use
the native asynchronous filesystem model, not a page's timer or private scanner.
History is capped at 100 locations. Drag artwork renders at most six rows; icon
artwork is vector painting in the existing icon owner, not captured backgrounds.
The file-browser feature matrix is a mandatory build dependency, alongside the
component catalogue and control gate; runtime native acceptance remains required.

FileDelegate owns content hit geometry: text/icons are draggable, remaining row
or tile whitespace enters SelectionBand. There is no second native icon band.
Row whitespace resolves into a click when released below the drag threshold:
the owner forwards one admitted native Qt click sequence, retaining Qt's range,
toggle and clicked-signal semantics without duplicating them. Valid row selection
is not cleared while a possible click is pending; real blank space still clears.
Tile text clipping is scoped to text drawing, never the subsequent painted check.
Only an active marquee gesture owns its edge-scroll clock and swept identity
geometry; release, Escape, focus loss or hide immediately releases these objects.
FileDrop keeps one gesture-local admission result for the same MIME/target/action,
invalidates it on model changes and rechecks on drop. Scrolling reprojects its
destination and rectangle without pointer movement. Passive floating Surfaces
paint their shadow in their own coordinates, not as a child of the source window.
FileViewFilter retains one collator rather than creating one per comparison.

## Component Library

The ninth category uses IconGallery with the same WrapLayout Gallery owner as
other catalogue groups. Entries retain lightweight layout records only; one
canvas paints public Icons artwork and embedded raster assets inside the exposed
paint region. Icons::names enumerates assets and authored vector variants; no
per-icon widgets or page-private painters are created. Retirement destroys the
canvas and layout records. Column count follows available width, never a preset.
TextInput places password and general trailing actions through one inset/slot
owner, including combined accessories and RTL. Missing day brightness defaults
to -.85; persisted values still win. Fresh main width is 989 logical pixels, bounded
by available screen space; saved placement remains authoritative.
Icon inventory orders related variants by semantic family, retaining newly added
resource names after the known groups. Pointer clicks and keyboard Return/Space
copy the exact public name through one receipt path. Artwork and names share one
compact row using the public action height minus the control spacing for
artwork, and the standard iconTextSpacing between artwork and names, with shared
galleryItemWidth/gallerySpacing and the catalogue WrapLayout's actual wrapping.

Every public control header is registered in `dev/config/component_catalog.json`.
The mandatory control_contract build dependency runs check_component_catalog.py:
new headers/classes, stale rows, missing live constructions/categories and visible
widgets disguised as infrastructure fail the build. Non-widget owners name their
demonstrated carrier and rationale. Adversarial tests exercise these failures.
TileThumbnails is a non-widget QObject carried by FileTiles, not another gallery
surface. FileDelegate retains artwork geometry, text, selection and editor ownership.
Visible tiles alone admit local raster reads; all owners share two worker slots.
All live views share at most 16 MiB of result-cache capacity and each owns at most 1024 visible-set keys;
capacity-exhausted images retain ordinary file artwork rather than decode/evict loops.
Keys include path, size, modification time and bounded physical image size (256px).
Hide clears results and invalidates in-flight deliveries without blocking the GUI.
Video uses the same cache through the bounded native helper: Windows Shell
thumbnail factory or the Linux desktop's public thumbnail service/cache. One
video job leaves the second shared slot available for images. Native timestamps
accept integer and fractional seconds; an existing raster is retained during
metadata-only projection changes and zoom upgrades.
Reads reject URL/UNC paths, encoded files above 64 MiB and declared rasters above
256 megapixels; codecs without scaled decoding also reject above 16 megapixels.
These are defensive admission limits, not a claim about whole-process peak memory.
TileThumbnailsTests records submitted/completed jobs, decode time, cache charges
and repeated visible/hidden cycles, and samples the shared ProcessStatsBackend
before entry, after rendering, with visible results, after hide/drain and after
owner destruction. Its test-only background sampler also requests OS samples
every 5 ms throughout all eight cycles and writes lifecycle-memory.json with
the maximum observed Private Bytes/WS-P or USS, raw samples, actual largest sample
gap and explicit MiB units. Observed maxima are not exact continuous high-water
marks and are never inferred from cache charges. Visible readiness requires all
visible thumbnails, not just the first worker result. DPR-aware QWidget renders
are saved as PNGs beside the test executable under tile-thumbnail-evidence, or
under FRAME_THUMBNAIL_EVIDENCE_DIR when set by the isolated validation runner.
Real-host Private Bytes/WS-P or USS, operation
peaks and presented-frame timings remain required and are not replaced by this test.
Eight categories include real activity buttons, closable/clickable NoticeTip,
navigation splitters and the real version-history menu under Menus/Feedback.
The user-requested removal of Settings/Updates excludes exactly six existing
page-level composites from gallery display, not from production. Their matrix
rows must retain the approved real host/construction; future components cannot
reuse that exclusion. Normal palette and settings behavior is unchanged.

ComponentLibraryPage follows About in SideNavigation, without renumbering the
existing pages. TemplateWindow remains the page lifetime owner. The catalogue
uses real shared controls, with Chinese labels and stable API/variant names.
OptionSelect groups the catalogue; only the active group's widget tree exists.
Switching categories destroys its models, documents, controls and popups. Demo
inputs/sliders/color choices are local and do not write application settings.
The Lists/Tables category contains only the public list/table demo; it has no business
page links or duplicate update/configuration controllers. Flat remains the application's
default; Glass/ClearGlass are explicit catalogue samples, not global changes.
WrapLayout and Theme own wrapping, spacing, typography and live scale changes.
The catalogue uses 12-design-pixel inter-item gaps; the shared WrapLayout default
remains eight for existing command rows. Password masks center their visible
glyph ink using the actual font/style metrics; revealing text restores the
ordinary text margins. Native pixel tests cover both themes and five scales.
HostAcceptance covers navigation, material inventory, all groups, menu lifetime,
local interaction, theme/scale, screenshots and repeated page reclamation.
WrapLayout requires an explicit Purpose at construction (no default overload).
Gallery purpose owns top alignment and 12-design-pixel spacing; Commands keeps
eight-pixel spacing and vertical centering, including right-aligned dialog footers.
The compiler rejects new callers that omit purpose. Sample widths respect child minimum widths,
including ColorWheel's scale-managed square bounds. Separator has an intrinsic
orientation-aware size. TitleMenuBar aligns commands to the leading edge.
TemplateWindow stores only the transient selected category, alongside its scroll
state; returning recreates that category without retaining invisible widgets.

TextInput owns the embedded ActionButton password visibility command and trailing
text reservation (leading in RTL). Explicit password modes opt in; ordinary text
and number editors share a fixed optical cap-height baseline without text-dependent
jumps. NumberInput embeds TextInput rather than a separate alignment implementation.
Toggle changes echo mode only, preserves
selection/cursor/text and remasks on hide; no settings commit is emitted.
Eye assets use the existing offline symbol exporter and paired PNG registry.
ScaleSlider derives tick labels from its range, preserves the standard UI-scale
values for 85..200 and omits colliding labels at narrow widths. AppMenu places
submenu painted bodies four design pixels apart, overlapping transparent shadow
bounds and preserving edge-aware direction selection within the work area.

## Glass Button Material

The reusable "Glass" (通透玻璃) variant is selected through
ActionButton::setMaterial or SideNavigation::setMaterial using
PixelPaint::ButtonMaterial::Glass. Appearance still owns command semantics;
Flat remains the default. ClearGlass selects the same optical material without
a face fill: its center has zero alpha, so the actual parent surface and content
remain visible, without background capture or an imitation background image.
PixelPaint::glassButton is the only material painter for both variants.
Its single contained surface has a flat theme-toned face and one shared optical
light layer. Signed-distance normals provide directional specular cores; cubic
attenuation extends their soft reflection inward without a constant-opacity rim,
shaded border band, hard inner contour, convex center or second shell. Both
Glass and ClearGlass use exactly this light computation and composition; only
the underlying face alpha differs. Theme::accentSpectrum owns the shared
home/material hue family. The home field retains its original low-strength
recipe. Filled faces retain the normal button's accent hue as their dominant
color; side hues use only 30 percent of the spectrum's shift, with a near-white
day start and restrained colored tones by night, not a separate rainbow palette.
Only the highlights are brilliant; the whole face must not become a neon block.
Filled-face opacity is 50 percent at night and 70 percent by day (disabled
faces retain 60 percent of that value); reflection opacity is independent.
The day face starts near white, like shared cards; its composited leading end
must remain brighter than the page background, then fade into pale blue/violet.
Day primary reflection is at the lower right with a weaker upper-left secondary
light, so it does not disappear into that bright face start. Both glass variants
use this shared theme direction; night retains its upper-left primary light.
ClearGlass retains its light-only composition when filled-face colors change.
Hover, press, selection,
popup-active, disabled and keyboard-focus states retain shared interaction owners.
The application navigation and create command use Flat. Glass and ClearGlass
remain available for explicit opt-in, including in material acceptance previews.
Generated surfaces use Qt's existing bounded global QPixmapCache without raising
its budget. Keys include physical geometry, palette and interaction lighting;
cache eviction never changes appearance. No backdrop capture, per-control
image/cache, effect, timer or animation is added. Flat retains its original painter.
Repainting is event-driven and retains existing metrics, hit regions and icons.
GlassButtonTests covers contrast, contained edges, 960 theme/accent/DPR/state
combinations, zero-alpha backdrop preservation, inward reflection decay,
cache-eviction pixel identity, real control events, reversible Flat pixels,
action semantics, live host scaling/object lifetime and paint-only timings.

Scoped acceptance also scopes compilation. The shared CMake target resolver uses
the generated codemodel and CTest command metadata, including native probes in
script arguments. Cold CTest discovery omits unbuilt commands; only then a
bounded-source CMake definition trace recovers the registered commands. There is
no feature-to-target whitelist, unknown-test fallback or automatic all-target
build. Explicit full/default build entry behavior remains unchanged. An include
dependency-prefix change still requires the existing clean rebuild policy.

## Scope And Provenance

SelectableLabel owns QLabel selection and the asynchronous AppMenu copy/select-all
menu, including mouse/keyboard invocation, clipboard actions, hide/destruction
cleanup and selection-aware enablement. Catalogue descriptions, version labels
and Toast reuse it; Toast observes menu lifetime without duplicating commands.
Plain QLabel remains valid for nonselectable text. The build gate rejects direct
setTextInteractionFlags, dynamic/Designer equivalents and native standard-menu
factories outside the registered selectable/rich-text owners, including non-UI
production directories. This closes Qt's implicit-menu path, not just new QMenu.

UpdatePresentation is the sole state projection for attention, action activity,
navigation activity and notice eligibility. SideNavigation consumes it from the
same controller as AboutPage/UpdateCard. The About navigation entry turns red for
attention; Downloading/Verifying use ActivitySweep. UpdateCard sweeps while the
controller is busy (including manual checks), not the progress track. Neither
title menu commands nor TaskProgress acquire a separate update animation.
TaskProgress uses one paint-local linear gradient for normal and warning fills;
it adds no retained artwork, timer, worker or frame of its own.
NoticeTip uses AppToolTip geometry/outline and PopupSurface shadows. Its right
close command uses Caption density (smaller glyph, 24-design-pixel hit target),
with equal four-pixel gaps after the visible text ink and after the click target.
Invisible punctuation side bearings do not inflate spacing. Native text retains
its full advance rectangle; the close click target is never reduced to its glyph.
The close command suppresses the same version for one hour; a different version is
not suppressed. Clicking its body opens About without starting a check/download.
About hides the notice, as does downloaded state. Once downloading starts, the
navigation session suppresses further notices, including pause/failure/recheck.
The callout stays within the screen work area, follows anchor/scale changes and
destroys its hidden bubble. Its single-shot dismissal expiry is a real UI policy,
not a geometry/repaint repair timer.
ActivitySweep is the only activity-motion owner. Visible consumers share one
1500-ms Qt animation clock and the PixelPaint button-material painter. The
rounded path clips the translucent base and moving white highlight; label/icon
painting remains above it. Hidden, clipped or minimized consumers do not repaint;
zero visible consumers stop the clock. Stopping activity destroys the consumer,
retaining no per-button image, captured backdrop or timer. Private activity
animations outside registered motion owners are build-gate errors.

Embedded popup content is admitted only through AppMenu::addContentWidget.
AppMenu owns action-layout invalidation, inherited typography, live design-unit
constraints, screen bounds and anchor repositioning. Callers must not construct
QWidgetAction, force adjustSize, or cache popup geometry independently. Embedded
scroll views keep bounded visible editors and reflow through Qt layout requests.
PixelPaint owns menu-row selection and font-ink-aligned circular checks; both
native menu styling and embedded history delegates use those same primitives.
Footer edges align with the selectable row's outer edges, not its text insets.
Empty list states retain a scaled content gap before the footer. Live zoom tests
must change scale while the popup is already open, not merely reopen at a scale.

The mandatory control_contract build dependency audits every production C++
directory, including runtime and main entry code. Native controls, aliases,
unregistered painters/delegates, private styles, typography, wheel ownership,
widget actions and UI timers require the registered shared owner. Adversarial
tests cover renamed files and non-UI directories; suppressing one filename is
not an acceptable ownership exemption.

Finish an integration batch before compiling or exercising its acceptance scope.
Audit all affected owners and branches, add the required pre-change regression
baseline, complete the implementation, then freeze the inputs and run one combined
Windows/Linux plan. Do not rebuild or replay the whole pipeline after each edit.
After a failure, repair and repeat only its affected scope; unchanged evidence
remains reusable when its audited inputs are identical. Tool/gateway-only changes
must not rebuild native UI targets. Packaging is not an automatic full-suite gate.
Keep unresolved migration rows explicit rather than treating a passing batch as
end-to-end certification.

Labeled UiScale sliders never expose hover or live-drag tooltips; their tick labels
remain visible. ScaleSlider rejects caller tooltip overrides for this purpose.
Unlabeled Palette tooltip formatting belongs to ScaleSlider::sliderChange, including
blocked signals. ScrollStyle owns absolute left-click policy for sliders; no page-step or
per-page event handler is permitted. Table hover lifetime follows its viewport.
Last-section stretching uses Qt layout, not resize timers or per-row widgets.
Day interaction caches include the surface color as well as the accent.

Mandatory for new and modified pages, windows, controls, menus, models, delegates,
animations, images and native window services in CRoundedFrame. These rules
govern ownership, resource lifecycle, caching, rendering and reproducible
measurement for this C++ Qt Widgets template. Requirements are not a claim
that every corresponding acceptance test has already passed.

Use `window_migration_matrix.md` for current implementation evidence and pending
platform acceptance. Historical measurements are not current performance budgets.

## Ownership And Lifecycle

The apps grid belongs to the shared theme-paired PNG symbol registry. Codepoint
zero identifies authored offline artwork whose PNG colors are preserved by the
existing RasterIcons loader/cache. Nine-dot geometry exists only in IconAssets,
not runtime Icons.paint; day stays #455765 and night uses #dedede. The exporter
can update one ID without regenerating unrelated assets. No font or generator
is required at runtime. Symbol manifest/hash checks cover both theme variants
and normalized source hashes of the exporter and symbol registry.

Windows hierarchy overlap constraints and relative stacking operate only within
the activated subtree: activation must not raise logical ancestors or sibling
branches across unrelated windows, at any nesting depth. Lifecycle parentage is
not an instruction to activate the whole application group. Descendant overlap,
explicit pin state, shadow synchronization and OLE reactivation remain governed
by the existing hierarchy owner. The imported adaptation and its manifest are
generated together; do not edit the generated backend alone.
Windows hierarchy overlap constraints and relative stacking operate only within
the same WS_EX_TOPMOST band. Explicit HWND_TOPMOST/HWND_NOTOPMOST commands win;
activation or taskbar restore must not change either window's pin state. Shadow
helpers mirror their own target's band, never promote a normal parent by accident.
ChildWindowHost hides leading auxiliary caption content through TitleBar before
first show, but preserves the visible left title. It does not instantiate an
unused TitleStatus or palette popup. Native window titles also remain available
to the taskbar and accessibility.
Caption separators and table-header grips use Theme.dividerColor and
Theme.headerResizeGripHeight without private opacity or line-height overrides.
The caption line stays vertically centered. Day window outlines reuse the shared outer-outline RGB at
half its alpha; popup/check outlines and all night outlines retain their roles.
ScrollStyle uses Theme.scrollThumbColor, never raw text/strongText for a thumb.
The role blends text/accent into the current surface, with separate normal,
hovered, pressed and disabled levels. Geometry, transient expansion, alpha ramp,
native scrolling and the existing SmoothScroll lifetime owner remain unchanged;
this adds no raster cache, animation or per-scrollbar object.

OptionSelect and TextInput use buttonOutlineColor for the ordinary outline;
focus keeps the accent outline. Developer code/profile fields share the longest
option's intrinsic width and resynchronize on scale changes. OptionSelect's
intrinsic width uses its painted text insets plus the shared control spacing,
not a separate excess allowance. OptionSelect forwards item ToolTipRole into
shared AppMenu actions and enables menu hints only when supplied; there is no
page-owned tooltip popup. AppMenu check indicators reserve a 24-pixel
design slot for an 18-pixel circle, with an inset guard and the action row
as its clip, not the narrower native-tick clip. The circle uses square physical
pixel bounds and aligns with the menu text ink baseline. They use the same
PixelPaint.checkIndicator circular variant as
file selection. PixelPaint.checkGlyph owns the shared tick artwork; native menu
check semantics, disabled state, keyboard activation and action geometry remain.
CheckBox hits only its indicator/text content width, never trailing layout space.
Visual hover for ActionButton, OptionSelect, CheckBox and SideNavigation uses
PopupSurface.pointerOver: the Qt hover flag and last Qt pointer event must both
match visible geometry. Relocation cannot briefly paint a stale hover; popup
active state remains independent. One application-owned event filter tracks
coordinates without per-control filter objects, timers or pointer warps.
After native window sizing or moving, this owner retains one guarded window
pointer and release position until an unforwarded client motion without pressed
buttons, a new press, or an enter matching a physically moved cursor. Empty
shadow-area movement cannot complete this handoff. It clears stale hover while waiting, then reconciles the existing
tracked controls once against the event's global position. Destroying the window
automatically invalidates the pointer; no polling or additional timer is used.
The same native handoff dismisses an existing or pending shared tooltip without
creating the tooltip controller solely to hide it. Tooltip motion is admitted
only for the actual pointer position and the shared occlusion policy.
Developer diagnostics must control actual widgets-frame/widgets-content records,
not just a persisted checkbox value. Frame records enter the ordinary RuntimeLog.
Day body text is #0c0c0b through Theme.text, including controls sharing that
role; night body text, strong/title hierarchy and disabled semantics are unchanged.
Night surface outlines alone lift the generic border by 5% to #474747;
day white edges, generic separators, fills and shadow strengths are unchanged.
Fresh day brightness defaults to -75%, night to -30%; saved values take precedence.
Committed Windows Z-order changes synchronize the cached native shadow even
while speculative sizing synchronization is suspended. Native client size and
the last presented QWidget size must still match the painted-frame barrier.
Activation cannot require a repaint to restore the shadow behind its window.

DeveloperSettings is a direct Settings Surface, not a tight wrapper around one:
the shared sibling elevation must remain visible outside the card bounds. Locked
state retains only the default-password hint and a password/action row. Unlocked
state places Lock at the right of the title row, profile and effective status in
one row, and both checkboxes in a compact zero-extra-gap column. The card uses
natural maximum height rather than stretching internal gaps. Commands use the
shared adaptive buttonOutlineColor; card outline and shadow roles are unchanged.

ChildWindowHost is the single independent-window composition owner. Callers
provide a stable key, title, preferred size and QWidget layout factory; the host
must not include page classes or branch on page identity. Settings is one caller,
not a window subclass. A visible key is activated without rebuilding or replaying
saved startup state. Closed windows and their content trees are destroyed; no
hidden page cache, delayed-show timer, nested event loop or runtime code generation
is permitted. Factories construct only the requested content. Keep controller
state outside disposable views. Generic-layout, same-key reuse, different-key
isolation, repeated close/destruction and owner-close tests are mandatory.
Measure factory/window construction separately from first exposure and activation;
neither exposure nor C++ implementation alone proves compositor latency or
superiority to upstream QML. Optimize measured work, not by retaining hidden trees.
Content construction, style polishing and initial layout happen before the one
showSavedState call. Never expose an empty shell or attach content after show.
The preferred/saved geometry must be final before the first paint; no automatic
post-show adjustSize, content-size polling, event pumping or timer retries.
Factories must not perform blocking network/disk scans or expand every model
row into widgets. Keep initial composition bounded; use existing controller
snapshots and virtualized views for real data. FirstFrameProbe verifies the
content and shell participate in the same initial backing-store update and the
window does not resize afterward. This is a raster contract, not proof that an
arbitrary operating-system compositor presents atomically.
Reclamation settlement requires an actual exposed paint, followed by queued
completion after paint/backing-store dispatch unwinds. UpdateRequest alone is
not proof of a painted frame: an unmapped window may receive it before exposure.
Never perform memory reclamation on that early request and delay first display.
unmappedUpdateIsNotASettledFrame locks this ordering without a delay timer.
ChildWindowHost requests PerformancePolicy.afterFrame(window,
"child-window-settled") immediately after the initial showSavedState. This is
the shared exposed-paint/backing-store completion barrier, not a show delay or
permission to reclaim during construction. Reusing an open child does not
replay startup placement or reconstruct content.

WindowOpenBenchmark compares native/custom chrome with the same settings layout
and an asserted 640x480 content viewport. It timestamps real content Paint and
Expose events plus post-paint completion, not qWaitForWindowExposed's polling
return. Report factory time, open-call return and raster submission separately.
Round zero includes one-time initialization and is not a fair cold-mode comparison
because modes alternate in one process. Warm rounds are comparable; retain raw
rows and memory/object counts. The tool does not measure compositor scanout.

Independent-window tradeoffs are explicit:

| Approach | Cost / decision |
| --- | --- |
| Show shell, attach content later | Rejected: visible empty frame and geometry changes |
| Permanently prebuild every page/window | Rejected: startup work and unbounded hidden widget retention |
| Bounded synchronous view construction, then one show | Current default: measure construction and first paint; no extra bitmap |
| Worker-side preparation | For non-UI data only, through existing controllers; never create QWidget off the GUI thread |
| Reuse an already open window | Accepted: avoids reconstruction without retaining closed trees |

Qt's documented ensurePolished prepares widget/child fonts and palettes before
size-dependent work; QLayout.activate is conditional layout recomputation, not
an event-loop barrier. Normal show events precede display. These mechanisms
support preparation-before-show, not claims of a universal zero-latency show:
https://doc.qt.io/qt-6.8/qwidget.html#ensurePolished
https://doc.qt.io/qt-6.8/qlayout.html#activate
https://doc.qt.io/qt-6.8/qwidget.html#showEvent

FramelessWindow.setInitialSize owns fresh-window bounds: width is at most 960
logical pixels and 70% of available screen width, height retains its 80% cap,
and minimum sizes take precedence. This is a fresh-start preference, not a
maximum-size restriction. Saved normal geometry, position and maximized state
must still restore unchanged; never silently shrink a saved user width.

QWindowKit's non-client calculation must not carve taskbar auto-hide gaps out of
maximized alpha-raster HWNDs. Those hosts own a whole-HWND bitmap and reserve the
off-screen resize overhang through FramelessWindow's existing work-area insets.
Even a two-pixel non-client carve makes Qt infer conventional frame margins and
breaks that size agreement. Fullscreen and non-alpha taskbar policy is unchanged.
Use the explicit Windows-context importer and its pinned output manifest; retain
all prior queued native-button and nested-message context adaptations. Process-
local appbar-query overrides are test-only and never change desktop settings.

FramelessWindow records compact automatic window-state snapshots on show, state
requests/results, OS state notifications and screen/DPR changes. Normal launches
must include Qt geometry, backing-store size, body bounds and available screen;
Windows also includes native frame/client origin and size, work area, DPI,
placement and styles. This reuses RuntimeLog and its three-file daily retention.
Never query an unallocated backing-store paint device, render a diagnostic image,
poll state, or enable per-move/per-paint tracing for this automatic path.
Detailed --trace-window-state remains opt-in and is not required for state logs.

RuntimePaths owns the deployment root and config/settings.ini, window-state.ini
and runtime/logs beneath root config. Bundled read-only defaults stay in runtime.
Startup migrates known legacy logs, state and preferences once, retaining local
values and verifying cross-volume copies before retiring old files. Unknown
files are never swept. Completed migration does not revisit AppData/registry.
An unwritable root reports failure, never silently redirects to AppData. Tests
inject temporary roots; release settings always use the explicit local INI.
Export publishes beside the launcher and archives logs/<relative-name> directly;
duplicate names fail safely instead of introducing source-N directories. The
existing streaming, cancellation, privacy and native reveal owners are unchanged.

ThemeAppearance.initialize is the only startup mode-selection owner. Missing
theme/mode defaults to light independently of prior in-memory state. Persisted
choices and explicit WIDGETS_THEME overrides keep their priority; initialization
does not rewrite preferences. main must not preselect a fallback mode.

Theme.headerResizeGripColor mixes the neutral text role into the current surface
at one quarter strength. FileHeader uses it only for its vertical resize grips;
generic borders, horizontal dividers, grip length and physical width stay intact.
The role follows both theme modes and surface brightness without caches or timers.

FileDelegate erases the rectangular native item underlay without antialiasing,
then antialiases only the rounded interaction fill. Row width follows the actual
viewport, not the outer view. Fractional device pixels must not retain a square
selection rim. No new cache, widget or focus-policy change is involved.
AppMenu retires its full popup chain without mouse replay before forwarding an
outside caption press to FramelessWindow's existing native move entry. Caption
eligibility uses the existing chrome/hit-test owner; command/system buttons and
content remain excluded. No synthetic second click or deferred move is allowed.

Surface.paintBody is the common card fill/outline/radius entry for Surface and
MarkdownView. Theme.surfaceOutlineColor returns white by day and the existing
border role lifted by 5% at night. The outline remains one physical pixel; generic borders,
menu outlines, input fields and row/header dividers are unaffected. Document
cards and their elevation use Theme.surfaceRadius, never the action radius.
Night background endpoint HSL chroma is multiplied by 2.0 at preserved lightness
before the existing weighted field. Day endpoints are unchanged. Inherited night
surface samples and the neutral head both retain 7/8 of their chroma around
the same channel-lightness anchor. The 3/255 lift is unchanged. The shared field
middle blend coefficient is 235/255 in both modes. Night uses one full-range
smoothstep curve, not separately gated head/middle/tail segments. There is no
additional neutral head: its first pixel equals Theme::surface. The same curve
uses its smoothstep progress to gradually expose up to 32% of the root background,
retaining 68% card color at the endpoint at every brightness. The color blend
itself stops at 55% progress, carrying the middle color into the far end instead
of allowing a broad background-colored plateau. The middle retains over 90%
overlay opacity; curve derivatives remain continuous without cutoffs.
Surface paints the root-aligned
background underneath, not a card-normalized copy of the root's bottom-right.
Headers and delegates use Surface::paintBackground for the same opaque erasure
and source-over composition, preventing alpha accumulation during row repaint.
Below -65% night brightness,
a smoothstep raises background tint strength from .036 to .075 at -100%.
Day endpoints, outlines and shared field geometry are unchanged. Immutable
endpoint weights add 380 bytes, with no additional images. Large 1750px raster
scans reject abrupt adjacent-channel jumps; this does not certify a particular
display's 8-bit quantization or promise zero visible banding on every monitor.
The former post-composition noise overlay remains removed. Theme.paintField now
keeps night interpolation and source-over composition in RGBA64 until one final
stochastic 16-to-8-bit quantization. This is not another translucent noise pass.
Day stays pixel-exact on its existing path. Rounded coverage is composed before
quantization; outlines remain owned by PixelPaint. Root-anchored fixed tiles keep
partial repaints independent of the dirty region. Integer fields must stay flat.
FieldRasterTests checks final readback bias, arbitrary dirty partitions, rounded
and rectangular paths, directional transitions, DPR 1/1.25/1.5/2 and bounded memory.
surfacesKeepDayExactAndNightWithinQuantizationTolerance also checks day equality
and the retained night palette against the former rendering path.

Surface owns shared day/night card elevation for toolbars, tables, settings and Markdown.
It reuses WindowShadowPaint::Profile::Surface and the existing single shared PNG
at 0.10 opacity and 15-DIP falloff; no live blur or per-card bitmap/backing store is allowed.
Each visible card has one mouse-transparent non-native sibling in its parent's
backing store. Hide, reparent and destruction synchronously release it. Theme
switches reuse the sibling instead of creating another shadow.
Geometry follows target events, not timers. Surface layout/body bounds do not move.
The old toolbar-only layered shadow is removed; night cards have no elevation.
Both night head and inherited field chroma retain 7/8 around the same channel
lightness before the 3/255 lift. Day chroma roles are unchanged; both modes use
the current 235/255 middle coefficient before night-only endpoint shaping.

Source ownership is also a build/CTest gate: check_source_ownership.py scans
handwritten runtime/tool/test C++/Python/QML/JS sources. More than 1500 lines
requires a current source-hash responsibility audit, owner, split plan and
regression evidence. More than 2000 lines is rejected even with an audit.
Imported single-purpose backends are explicit, hash-verified exceptions with
frozen line caps; third-party dependencies stay outside handwritten scopes.
Do not compress code to evade counting, duplicate owners, or split by line count.

| Responsibility | Owner |
| --- | --- |
| Navigation IDs and button variants | SideNavigation |
| Active page lifetime and restored page state | TemplateWindow |
| About composition and release-note source selection | AboutPage |
| Runtime configuration file location | RuntimePaths |
| Selectable read-only Markdown and document lifetime | MarkdownView |
| Version-heading sections and lazy expanded bodies | ReleaseNotesView |
| Commands, including visible document disclosure buttons | ActionButton |
| Release-to-open title menu groups, hover switching and drag intent | TitleMenuBar |
| Title command native-move handoff | FramelessWindow |
| Background log export and bounded streaming | LogExport |
| Native file selection and containing-directory fallback | FileReveal |
| Native desktop shortcut creation, ownership and conflict checks | Desktop shortcut service |
| Selectable leveled feedback, bounded nonoverlapping stack and paused expiry/destruction | AppToast / Surface |
| Inline modal input/message/confirmation, focus and bounded overflow | AppDialog |
| Shared option popup, activation and owner-safe teardown | OptionSelect / AppMenu |
| Independent layout factories and child-window lifecycle | ChildWindowHost / FramelessWindow |
| Developer gates, profiles and deferred native memory policy | PerformancePolicy / NativeLifecycle |
| Inline window shadow asset and corner-preserving slicing | WindowShadowPaint |
| Native release-note formatting and reference output parity | ChangelogFormatter |
| Navigation handle gesture and native splitter geometry | NavigationSplitter |
| Navigation collapse/width state | SideNavigation |
| Page title metrics and all page edge insets | PageTitle / Theme.pageMargins |
| Theme/DPI and scrolling behavior | Existing Theme / ScrollStyle / SmoothScroll |
| Passive hints, arrow geometry, anchor routing and lifetime | AppToolTip |
| Transparent native popup initialization before handle creation | PopupSurface |
| Window/menu/hint outside border color and hint delay/shadow metrics | Theme |
| Per-mode primary/surface preferences, coalesced previews and rollback | ThemeAppearance |
| Title palette composition and temporary popup lifetime | ColorPalettePopup / AppMenu |
| Shared hex editing, binary settings and cached wheel image | TextInput / CheckBox / ColorWheel |
| Single asynchronous native process sampler and consumer subscriptions | ResourceMonitor / ProcessStatsBackend |
| Visible title statistics and subscription teardown | TitleStatus |

Palette edits are previews, not settings-save gestures. ColorPalettePopup commits changed appearance only
when its menu closes normally; wheel/slider release and hex-editor focus loss
remain previews, with no save toast. Cancel discards queued preview, restores the
entry values and performs no settings write. An unchanged close writes nothing.
Ordinary settings pages retain their shared SettingsCommit autosave behavior.
The palette transaction contract is paletteEditsCommitOnlyOnClose for both modes.
Appearance previews are asynchronous latest-value updates within the event queue,
not release-only updates. RGB is bucketed at actual 8-bit display precision and
surface brightness at 0.001. Commit flushes pending input before persistence;
cancel discards pending input before restoring the entry snapshot. No per-color
full-window bitmap cache, preview timer, Python or JavaScript runtime is allowed.
Day background hue tint is deliberately subtle. Cards/toolbars share one
hue-responsive surface role with a near-white day ceiling. Their hue/chroma
changes preserve HSL lightness at each brightness setting instead of painting
an opaque gray overlay. Night defaults to -0.3 only when no preference exists;
explicit saved values remain intact. Night surfaces lift only the neutral head
by 3/255; inherited background samples have no extra lift, without
changing the root field, outline or shadow. The darkest head is now 16/255;
outside the requested halo the night surface retains its previous depth. Within
the halo the background may exceed the card's neutral head by at most 20/255 HSL
lightness; text contrast remains at least 4.5:1 across hues/brightness endpoints.
Night surface head and inherited samples retain 7/8 chroma at the same channel
lightness before the lift. Day chroma stays unchanged; the night root also includes
the broad chroma halo below.
Mode-isolation tests persist distinct light/dark colors and brightness values,
reload the settings and switch modes before asserting both restored snapshots.
The shared field owner retains two 48x48 four-byte images (9216 bytes each): the
root background and a surface derived from those same background pixels.
All night surface texels use the same neutral head RGB at 102/255 alpha over
the opaque mapped halo field below. There is no card-local color/opacity gradient
or alternate night profile. nightForegroundKeepsOneUniformNeutralColor checks
every texel across brightness settings. Text opacity and day fields are unchanged.

Tile filenames use the shared fractional font factory, with logical pixels
12..15 across zoom 60..200. Point-size conversion uses Qt font resolution and
unhinted outlines; integer UI font callers remain unchanged. Layout, selection
and painting consume the same metrics, with no per-item widgets or timers.

Night material calibration shifts cyan-blue accents smoothly toward cool blue
(up to 20 degrees), without changing the interaction accent, day fields or
optical button spectrum. Neutral card head lift is 9 levels; night HSL saturation
is accent HSV saturation times .20 + .22 * negative brightness. The halo uses
a .46 saturation ceiling / .50 accent multiplier. Geometry, blend weights,
precision and source/cache budgets remain unchanged.

Night rendering selects an opaque neutral
head-plus-halo field as the card's underlay, instead of the original multi-color
root. Thus 60 percent controls mapped halo contribution, NOT whole-background
transparency: neutral sides no longer inherit arbitrary root colors. The source
uses the same root-relative halo position, falloff and color producer. Its peak
halo strength is 58 percent, versus the root's 35 percent; after the
60 percent mapping mix the card's effective central halo is about 34.8 percent.
Neutral sides stay opaque. The
card-only halo color uses 1.20 times the root halo's HSL saturation, retaining its
hue/lightness and readability guard. Root colors, strength and geometry do not
use this multiplier. This adds no images, caches, objects or per-frame work.
One shared
48x48 RGBA64 field adds exactly 18432 bytes, independent of window/card count;
it is released in day mode. Existing two composite caches and fixed scratch
budgets are unchanged. The field-raster owner handles normal, clipped, oversized
and legacy fallback painting; pages do not select private pipelines.
neutralCardBaseIgnoresUnrelatedMulticolorUnderlay verifies opaque mapped
pixels, surviving halo variation, unchanged card pixels when unrelated root
pixels change, shared source identity through resize and bounded source size.

The night-only top ambient glow is produced inside the existing 48x48 field.
It follows the reference ellipse (60% by 34%, centered at
50%, -10%, fading to zero at 72% of its radius). ThemeAppearance blends
the active accent at up to 10.5% in the existing RGBA64 root field and card
underlay. The 48x48 immutable coverage table costs 4608 bytes process-wide;
no new texture, paint pass, timer or per-window allocation is introduced.
The existing root mapping includes the title bar.

The original broad chroma halo runs bottom-left to top-right (/), with capped low saturation derived
directly from the active theme hue. Original multi-color root weights and
the nightBackgroundChroma multiplier is 2.25, increasing the previous 2.0 chroma by 12.5 percent
without lifting lightness or changing day fields. Only night background hue
offsets are scaled to .75 of the original span; day and optical button materials
retain the default full-span accentSpectrum. Saturation and lightness are not
reduced by this hue-spacing policy. reducedBackgroundHueSpreadPreservesDefaultMaterials
locks default offsets, reduced offsets, primary color, saturation/value and hue wrap.
The halo center is (50%,50%), with falloff coefficients 1.4/7 and / direction.
Halo peak blend strength is .35 (about 65 percent transparent at the center,
fading further outward), revealing more of the original
multi-color field and reducing its prominence without
changing its hue, saturation setting, brightness ceiling or elliptical footprint.
4.5 KiB immutable 16-bit falloff is computed once, never per card or per frame.
Night paint textures quantize the canonical RGBA64 sources at theme update, avoiding independent
rounding paths. Existing surface composition inherits the same root halo. Day
pixels, source sizes, bounded scratch/cache counts and dirty-partition invariance
remain unchanged; no blur, animation, window-sized image or extra texture exists.
The brighter night source permits at most 2/255 adjacent 48x48 texel slope, with
direct brush interpolation at paint time. Day retains
its 1/255 source slope; final native raster/dirty-partition tolerances are unchanged.
One shared 48x1 RGB32 strip (192 bytes) samples the surface diagonal for cards
whose width is at least twice their height. They transition left-to-right;
aspect ratios up to 1.5 keep the diagonal field. Between 1.5 and 2.0 a smoothstep
continuously redirects the existing texture's vertical sampling coordinate from
v toward u. The near-horizontal limit uses the existing diagonal strip, avoiding
a singular transform. Resize only changes one brush transform: no crossfade
bitmaps, extra paint pass, animation objects, timers or persistent resize state.
Both surface textures share the same invalidation key and no per-card cache.
Immutable 16-bit spatial weights use 13824 bytes plus 4608 bytes for the diagonal
blend. Non-symmetric elliptical lobes are calculated once; hue previews only
combine existing weights/endpoints. The finer weights remove the separate 8-bit
spatial/blend rounding stage; final textures match the native RGB32 raster path.
Day and night paint through the same direct QPainter brush owner. Theme
updates resolve the small night source textures once. Ordinary painting
does not allocate RGBA64 tiles or composites, or run a physical-pixel
quantizer or dither. Night cards retain their neutral solid foundation and
the root retains the authored multicolor decoration. The starfield may
retain one tinted 48x48 texture. Preserve dirty-partition equality,
fractional edge coverage, and the independent shadow submission order.

Card outer bounds use PixelPaint's WidgetClip mode, the same nearest-physical-pixel rounding as Qt's
rectangular widget/opaque-child clips. Do not inward-floor the bottom edge:
at fractional DPI that can move its one-pixel outline into the excluded child
region. Internal artwork retains the default contained bounds. The real
Files-page regression varies window height in both themes.
SelectionBand keeps one transient, mouse-transparent viewport-fixed layer during
a gesture. Updating its painted rectangle invalidates the old/new fill symmetric
difference, changed straight edges and moved rounded-corner coverage, not the
unchanged interior. Physical-pixel guards cover antialiasing at fractional DPI.
Viewport resize/scroll keeps the layer anchored; the selection rectangle remains
in viewport coordinates. Release, cancellation, focus loss and hiding still
destroy the layer. No retained image, per-row object or timer is introduced.
Creation/removal and real selection changes may still repaint larger regions.
FieldRasterTests reads the existing raster backing store before a forced full
repaint, checking stale-pixel equivalence without grab() masking partial updates.
Night equivalence is exact; the legacy day sampler retains its one-level bound.
FileTable owns opaque viewport coverage: delegates retain opaque rectangular
cell erasure before rounded interactions, and paintEvent covers only the remaining
empty area through Surface.paintBackground. Nonstandard delegates fall back to
complete background coverage; header content bounds, including horizontal offset,
define which areas the standard delegates cover. This lets Qt exclude the viewport
from parent/root background painting without losing empty-list coverage. Hover
invalidates old/new rows only; selection uses Qt's changed-selection regions.
Scroll copies cannot move a root-anchored field: the view refreshes the viewport
after the standard scroll operation. Cover empty/model-reset states, selected
edges, fractional DPI, scroll anchoring and live palette changes in regressions.
FileHeader also owns an opaque viewport: sections erase their own backgrounds,
and its paintEvent erases only unused sections/tail space after native painting.
Horizontal scrolling invalidates that header field as well as the table field;
copied pixels must not move either root-aligned gradient. No new image is retained.
The final converter obtains its threshold row once per scanline and swaps R/B
before packing SSE2 channels. Scalar rounding, alpha clamping and the explicit
opaque-alpha override remain identical; Qt sampling can leave tiny alpha residuals.
Only changed endpoint/base-color/mode keys invalidate the shared source pixels;
resize changes sampling transforms and reuses fixed work storage. The legacy
two fields/strip remain available for day and unsupported-transform fallbacks;
night additionally owns the precise counterparts described above.
Surfaces retain the existing neutral top-left role, then smoothly approach the
background toward bottom-right with the same 235/255 tail coefficient in both
modes before night endpoint shaping described above. The earlier
92%-day/80%-night split is superseded, not a second policy.
Surface, MarkdownView and transparent table/header/delegate content share this
owner; no per-card bitmap, radial recalculation or opaque row underlay is allowed.
The existing PixelPaint physical outline remains unchanged. Navigation handles
use the root-aligned backgroundBrush, preserving the divider without a solid strip.
These are bounded paint resources, not caches of hidden page trees or a growing
per-hue image collection. The root background is aligned to the window; pages
and handles must not restart it at each child origin. Surface brushes normalize
to their owner bounds. Surface.backgroundBrush maps that same owner brush into
header/cell coordinates, clearing Qt's selection underlay before rounded highlights
without restarting the field. Native auto-fill remains disabled for blank areas.
Surface brush coordinates clamp bilinear sampling to the endpoint pixel centers;
the far edge must not wrap back to the neutral head. Independent gradient recipes
and direct raw texture access in pages/controls are build-gate violations.
TemplateWindow resets page auto-fill after QScrollArea::setWidget for every
active page; constructor-only opt-outs are insufficient because Qt re-enables it.
TitleStatus must disconnect monitor callbacks before releasing its subscription:
releasing the last consumer can synchronously emit sampleChanged during teardown.
Native process counters are pinned development imports, not runtime generators.

Settings groups use Surface::Kind::Settings and its shared content layout; do
not nest framed groups. Settings labels/check boxes use settingsFontPixels,
which shares the ordinary command font tier. Slider grooves use sliderTrackColor,
not the divider role. Palette scroll viewports must remain transparent to their
AppMenu owner. TextInput uses sharedRoundedInput to suppress the native rectangular
base fill before painting the shared rounded surface. ColorWheel cursor and input
must share containsDisc; rectangular host margins are not a crosshair hit target.
AppearanceTests checks these native pixel, pointer and brightness endpoint paths.

Theme.placeholderTextColor owns the opaque neutral PlaceholderText role for
Active, Inactive and Disabled palette groups. It mixes text/surface luminance
into equal RGB channels; native disabled/placeholder alpha defaults must not
reintroduce accent tint or translucency. Do not patch individual editors.

DeveloperSettings is a Surface constructed with Kind::Settings and uses contentLayout;
there is no inner Surface in a tightly fitted wrapper that clips its sibling
elevation. The common Surface painter/elevation lifecycle remains the owner.
The password editor and unlock ActionButton share one horizontal row, with the
editor taking the remaining width. Lock-state transitions recursively dispose
nested row contents and their commands; ordinary value synchronization preserves
existing controls and focus. Width/zoom and shadow-bound regressions are required.
Authorization, import provenance and memory-policy boundaries are specified in
[Developer Authorization And Memory Policy Parity](developer_policy_parity.md).

About uses MarkdownView fit mode without fixed heights. Its minimumSizeHint
height is capped by the natural content sizeHint; ordinary non-fit Markdown
retains QTextBrowser's native minimum. ReleaseNotesView balances first/last
header envelopes using the existing font-cap metrics and disclosure geometry.
The last envelope is compared with the actual document flow end, not merely
blockBoundingRect: native Qt font backends can exclude fixed-line-height leading
from that block rectangle. Wrapped headings use the final line at the lower
edge; expanded trailing bodies retain ordinary document padding. Resolve text
layout before the existing overlay-button synchronization, even when total
document height is unchanged. Preserve date baseline offsets, inter-header
flow spacing, selection, expand/collapse and viewport-bounded button lifetime;
no timer, synthetic resize, event pumping or fixed-height recovery is permitted.

- Keep data, stable identities, task state and unsaved edits in one model or
  controller. Views must not own duplicate business caches or poll for parity.
- Document images are not buttons. Disclosure commands use ActionButton, with
  the same square geometry, centered glyph, hover, focus and keyboard handling.
  ReleaseNotesView creates only visible header buttons and destroys those that
  scroll out of view. check_control_contract.py rejects raw page buttons,
  unregistered button subclasses and image-based release-note disclosure.
- Instantiate only the active heavy page. Destroy inactive widget subtrees and
  restore their presentation from the same model when re-entering. Hiding,
  setting opacity to zero or moving offscreen does not release resources.
- Qt parent ownership is the default. Bound signal connections and callbacks to
  their recipient's lifetime; use QPointer where asynchronous access can outlive
  the widget. Destruction must not stop independent work or discard edits.
- Use QAbstractItemModel and item delegates for large lists. Do not allocate
  a QWidget, editor, image or rich document for every stored row. Editors and
  expensive presentation objects exist only for active interaction or a bounded
  visible region. Retain lightweight data, not hidden control trees.
- Closing a popup releases its temporary resources and native shadow state.
  AppMenu paints its shadow and body into one translucent backing store using
  WindowShadowPaint's Soft gradient. No independently mapped menu shadow is
  allowed. The Popup profile retains the asset's compact falloff for existing
  consumers; the default Window profile preserves existing CSD pixels.
  Popup corner/edge slices must share the same source-to-destination transform.
  Theme.popupShadowOpacity owns menu depth independently of main-window shadows.
  ShadowCacheTests checks eight slice seams at four UI scales and five DPRs,
  plus bounded outside-body alpha and monotone falloff in both themes.
  Ordering two windows cannot guarantee atomic presentation.
  The reserved shadow inset is outside bodyRect; shared popup/exec anchoring,
  item geometry and outside-click handling must account for it. AppMenu owns
  ActionButton popup-active state, including reset on hide and submenu isolation.
  WrapLayout vertically centers mixed-height items within each wrapped row.
  Row alignment is opt-in through the layout alignment: AppDialog uses
  AlignRight for each wrapped footer row, preserving action order and vertical
  centering. Default command/toolbar rows retain their existing alignment.
  Labeled ScaleSlider reserves the label band in ScrollStyle geometry, shared by
  painting and native hit tests; palette sliders do not reserve that band.
  Transparent popup owners must call PopupSurface::prepare before native handle
  creation. Do not substitute rounded painting for native alpha: acceptance must
  assert zero alpha outside the shape and the native transparency prerequisites.
  Every new popup family must extend the alpha/placement/lifetime matrix and the
  shared-control ownership gate. A screenshot showing text alone is insufficient.
  Hover timing is one 650 ms target-entry intent owner, not stacked native and
  custom delays. Callout arrows and bodies share a continuous perimeter; test
  base seams and translucent shadow pixels as well as transparent corners.
  Outer borders use Theme.outerOutlineColor, not interior divider/control colors.
  Passive hint shadows use the shared continuous-gradient painter selected by a
  same-size/DPR paint benchmark, not uncapped stacked layers or a new bitmap cache.
  Shadow spread, centering, continuity and alpha outside the bounds are contracts.
  Submenus close child-first. Preserve QAction enabled/checked state, shortcuts,
  keyboard navigation, hover, wheel scrolling and exactly-once dispatch.
- Lazy creation, reclamation and state recovery belong to shared hosts/controls,
  not copied per-page timers or independently maintained lifecycle schemes.

## Caches And Rendering

- Add a cache only after measuring repeated work it removes. Specify its owner,
  key, size bound, invalidation and release policy. Compare retained memory with
  the CPU/frame-time benefit; caching is not automatically an optimization.
- Reuse the shared RasterIcons path and bounded QPixmapCache. Do not retain
  identical decoded images per button/page or add another permanent asset cache.
  Gallery and file-view rasters are transient claims: the last transient owner
  evicts its exact keys unless a regular control also claimed them. This applies
  equally to UI glyphs and file/folder/archive artwork.
- Theme crossfades may retain one temporary old frame for their bounded lifetime;
  completion, cancellation, resize and destruction must release it. Do not retain
  full-window snapshots or effects just to hide layout/painting problems.
- Account for native alpha backing stores and external shadow bitmaps. Release
  obsolete capacity through the shared owner while preserving live-resize reuse;
  do not constantly reallocate or sacrifice the visible shadow to lower a number.
- Reuse PixelPaint and shared Theme metrics. Physical-pixel alignment must use
  the full device transform, including fractional translation and DPI. Do not
  introduce local half-pixel recipes or independent per-page scaling formulas.
- Preserve text quality, hit areas, selection, focus, scrolling, corners and
  shadow appearance. No whole-row rasterization that degrades text or stale UI.
- Fix event order and redundant invalidation at their source. Do not mask geometry
  races with timers, repeated processEvents, delayed resize or polling recovery.
- Never trim the whole process working set or clear global caches when closing
  one menu/page. A lower task-manager sample is not proof of correct ownership.

## Measurement And Acceptance

Use the real application executable and real user path with representative data.
Test-only reconstructed windows and static source checks are supporting evidence,
not substitutes. Compare the same binary configuration, data, physical window
size, DPI, theme and zoom; displayed 100 percent currently includes the 1.10
design baseline. Record environment overrides explicitly.

For each affected lifecycle, record:

1. Before entry: relevant live objects and memory baseline.
2. Stable display: objects, memory and frame/paint timings.
3. Real operation: peak memory and timing during scrolling, resizing, selection,
   editing, zoom, theme changes or nested popup use, as applicable.
4. After exit and normal deferred deletion: object destruction evidence and
   memory, followed by repeated entry/exit cycles to detect linear growth.

Windows measurements must distinguish Private Bytes, private working set (WS-P),
total working set, peak and steady values. Linux uses USS, with sampling method
documented. Total working set is not WS-P. Report missing metrics as missing.
Native helper windows, bitmap capacity and child processes must be counted where
relevant. Timings must name the measured stage; paint time alone is not presented
frame time or input latency.

Use destruction signals, QPointer expiry, bounded QObject/model counts and native
resource lifetime checks to prove release. Allocator retention may keep memory
above baseline; explain it with evidence. EmptyWorkingSet, cache trimming, GC or
allocator trimming cannot replace destruction evidence or establish leak repair.

Run focused characterization tests before changing shared behavior, then affected
regressions after each repair. Select affected owners, their callers, conditional
branches and historical regression rows for every kind of change. Record why a
scope covers the impact; presets are conveniences, never a closed feature list.
Use repeatable --ctest NAME, --qt Executable::function, --check dev/tools/check.py
and --python-test test_name.py selectors with validate_frame.py. --plan prints
the union without building, desktop creation or report writes. Missing selection
is an error; full regression requires explicit --suite full. Native gesture tests
belong to native input/state impact, not every shared paint or asset edit.
Verify the affected checks on the final frozen input. Verify Windows and Linux shared code;
offscreen Linux acceptance does not certify compositor, physical DPI or GPU
behavior. Keep unsupported/unverified cases explicit in the migration matrix.

## Local Verification Entry Points

- `dev/tools/build_windows.cmd`: incremental build and paint ownership gate.
- `dev/tools/check_paint_contract.py`: shared physical-paint ownership checks.
- CTest in `build`: widget, native-window, shadow and geometry contracts.
- `python dev/tools/verify_widgets.py --settings --resize-window`: real Windows
  interaction, screenshots, resize and page-switch evidence. Its current memory
  samples do not by themselves satisfy every metric required above.
- `python dev/tools/measure_window_memory.py`: Windows same-host system/custom
  chrome comparison; opens and closes its own instances. It records Private and
  total working set, not WS-P. Do not mix historical window sizes.
- `python dev/tools/build_linux.py --test`: Linux SDK build and tests through
  WSL on Windows or the script's supported native path.
- `python dev/tools/validate_frame.py --ctest appearance_contract --linux --plan`:
  inspect an example affected-owner scope; omit --plan to run it. Repeat exact
  CTest names or Qt function selectors for additional affected contracts.
- `python dev/tools/validate_frame.py --suite full --linux`: explicitly requested
  broad frozen-source acceptance combining build, contracts and host interaction on the owned
  non-input Windows desktop / input-isolated Linux desktop. Physical OS dragging
  and DXGI are a separate evidence class and are not certified by this scope.

Store measurements and screenshots under `dev/artifacts`, not application assets.

### Release Validation Is Not Full Regression

Release packaging is not itself a reason to rerun all UI suites. For code changes,
run affected checks; for toolchain, Qt/plugin or native-backend changes expand to
the affected compatibility/window paths. Unknown or broad impact warrants an
explicit integration audit. Do not infer safety from a tiny diff alone.
For an unchanged validated input, re-archiving does not invalidate behavior
evidence. Reuse requires matching input hashes, platform/toolchain and scope;
never reuse stale evidence merely because a report says passed. The current
runner does not automatically certify cache reuse or infer impact from Git.
Delivery archive names retain the configured product's case (CRoundedFrame);
shared retail export applies this to Windows and Linux. Immutable remote object
keys retain their existing storage contract. New retail inner archives and roots
retain product case too; readers accept the exact legacy lowercase names for
already-published packages without relaxing root or signed-inventory checks.
Every newly produced package still needs layout/dependency/size checks and a
clean extracted-entry launch smoke via verify_package_entry.py on each shipped
platform. These artifact checks cannot be replaced by source-tree UI tests.
package_release.py retains BUILD_TESTING=OFF and does not invoke full validation.
No new test executable or Python tooling is added to the runtime package.
For completion report the changed shared owner, covered paths, exact evidence and
remaining acceptance gaps. No universal minimum-memory or maximum-performance
claim without a measured workload and reproducible comparison.

### Build And Test Resource Completion

`dev/tools/pipeline_resources.py` owns standalone validation, native builds and
packaging completion, including exceptions and nonzero exits. Nested entries
inherit one invocation token; WSL uses a separate native owner. Native artifact
leases serialize cooperating entry points before shared build-cache advice.
Only matching invocation token, repository root, executable and process birth
identity authorize termination. Manual Linux previews explicitly leave this
ownership. Existing isolated-desktop job/process teardown remains in place.
Receipts are UUID-named under `build/verification/resources`, recording before/
after system memory, confirmed exits and unresolved processes. Unresolved owned
processes fail otherwise-successful completion. Linux advises only bounded,
newly changed regular artifacts while holding the native lease; symlinks, old
files and hardlinks are excluded. Advice bytes are NOT reclaimed-memory bytes.
Windows records memory and releases owned processes/handles; it does not flush
global caches or force another process's working set. No WSL shutdown, global
drop_caches, artifact deletion or claimed automatic release of all WSL memory.

AppToast remains a non-native Surface child with selectable text, bounded stacking,
paused menu expiry and owner teardown. Its layout intersects ancestor bounds
and screen work area, follows ancestor movement and screen geometry changes,
and caps wrapped content to that visible area. A wholly offscreen host hides
the surface until it returns; positioning never restarts its expiry timer.

### Shared card terminology

Card central halo (the simulated background tint showing through a card) means
ThemeAppearance::updatePreciseFields / cardUnderlay, consumed by FieldRaster
and all shared Surface painters. It is not a page-specific effect. Changes to
this request must start at this owner and update the mapped-texel, day-isolation,
readability and bounded-raster checks together. Current peak is58 percent,
with the existing60 percent mapping mix and1.20 saturation multiplier.

Hidden filesystem files and directories are visible by default on all platforms.
LocalFiles::entryVisible owns this policy for native rows, all three views and
retained snapshots. Attributes remain metadata; provisional/unlisted model nodes
remain excluded. Server namespaces still distinguish directory shares from IPC
endpoints and administrative dollar-suffixed shares. No per-view hidden toggle
or additional filesystem probe is introduced.


## 2026-11-02 directory mutation and metadata ownership

DirectoryMonitor::prepareMutation owns asynchronous subscription suspension for
destination subtrees. FileOperations admits rename, transfer, deletion, history
replay/cleanup, creation and archive commit through one read/write conflict matrix:
write/write and write/read ancestor overlaps retain submission order, while
read/read and unrelated destinations may use the existing bounded workers
concurrently. A shared parent directory is not itself a conflict. Relevant worker acknowledgements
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

RuntimeLog admission is independent of filesystem latency. One demand-created
serial pool task drains at most 256KiB of queued UTF-8 records; overload is
reported as a dropped-record count instead of growing memory or blocking GUI.
The first record of each local day reuses NativeDiagnosticFiles::dailyPath on
that worker; the active day and latest two dated runtime files are retained.
Export adds the cached process capability facts and, within the existing
128-window traversal, current window shadow flags and read-only DWM attributes.
The snapshot is temporary, records that shadow pixels were not verified, and
does not add a worker, timer, persistent window state or screen capture.
Native append, rotation and pruning run outside the admission mutex. Only fatal
logging and explicit shutdown drain synchronously for durability. Window event
logging records actual windows rather than every activated descendant.
TitleMenuTests covers blocked-consumer GUI delivery, bounded overload, ordinary
shutdown durability and four concurrent process append streams. Acceptance pending.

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

Native layered shadows lease one controller-owned variable-size CPU workspace.
Idle window states retain only the shared source and last successful raster
recipe; raw DIB aliases are valid only during a lease. A selected or pinned DIB
cannot be overwritten by nested submission. Failed submission does not advance
the committed recipe. Constant-alpha updates replay that recipe, while movement
and restacking retain the no-raster SetWindowPos path. PNG center pixels remain
unchanged. Lease return and existing fade/size/move/hide completion retire the
CPU workspace when no native shadow has an active resize/fade; active phases
reuse it. Native window images and Qt backing stores remain separately accounted.
The final native shadow retirement also releases the workspace. GDI pixel
allocation and upload have one owner, NativeShadowBitmap, enforced by the shared
control gate. Mixed-size pixel storage, exact replay, nested-lease isolation,
alpha replay cost and actual workspace memory require separate evidence.

ResourceMonitor continues to own one sampling worker and timer. Consumer
visibility changes invalidate an in-flight sample, while unchanged timer periods
are not restarted; neither path adds a worker or a recurring timer.


Shared structural presentation reuses WindowServices' one application observer.
Only LayoutRequest resolves its owning FramelessWindow; there is no tree scan
or control list. At most one existing presentation callback per window batches
requests after layout dispatch. An empty or intermediate update cannot consume
that pending request. No extra per-window revision, image/cache/helper/timer is
added; QObject destruction cancels the callback. Affected cost/lifecycle checks
remain required. Resolved opaque card fields contain their full foundation and
halo; drawing a second translucent foundation is forbidden. That route needs
only the existing24KiB stripe scratch, without a baked composite allocation.


## Bounded encrypted startup screen review

FileStartupSnapshot reuses RuntimePaths fileBrowser/location encryption and the
existing LocalFileRows / LocalFiles identity owner. Capture visits only actual
viewport identities and ancestors, with512-row and256KiB encoded limits; no full
directory traversal or raster is retained. Transient QVariant/raw-role maps and
row vectors overlap during decode/admission, bounded by those row/string limits.
Raw startup metadata is present only in partial persisted snapshots; normal
full-retirement rows do not acquire per-row metadata maps. Temporary snapshots
release after seeding the live model. FileVolumes reuses its existing maps for
at most32 persisted capacity hints, overwritten/retired by native topology data.
The one-shot TemplateWindow request retires after ready, suspension,
supersession or window destruction. Content replacement rechecks the current
page after its normal event transaction. Startup and taskbar/tray restore share
this cached-preparation barrier, before mapping and before frame publication.
Policy callbacks use QObject lifetime and restore-generation guards. There is
no timer or wait for a native/network directory.
The first-frame, malformed/oversized record, three-mode identity revalidation,
normal process cold restart and post-retirement memory checks remain required;
static gates are not resource or visible-frame acceptance.


## Filesystem failure presentation review

Directory failures reuse FileDirectoryModel's existing receipt and error storage;
FileBrowser adds no retry, timer, worker or directory probe. Network classification
is lexical before any existence check, so a disconnected provider cannot block the
GUI again while producing feedback. AppToast retains its existing three-visible,
32-pending and duplicate aggregation limits. A successful empty receipt may replace
rows; a failure retains the committed model. DocumentPreview adds one boolean to
its bounded result and retains the current text/image until a replacement succeeds.
Collapse/hide retains the existing complete resource retirement. Acceptance must
separate empty success from read failure, exercise list/tree/navigation/refresh and
preview replacement, and repeat single/workspace memory evidence on both platforms.

## Shared dirty submission review

WindowServices has one existing application observer for all Qt widget windows.
Input/IME/shortcut/drop, layout and UpdateRequest deliveries coalesce by actual
top-level QWidget, rather than by control identity. At most one state entry, one
destruction subscription and one queued callback exist per live participating
window. The active/idle demand is N live windows times a two-bool hash entry and
one Qt connection; no per-control observers, raster, worker, timer or hidden
widget tree is introduced. Destruction erases the entry and cancels its QObject
context callback. Dispatch state is reacquired after sending the normal Qt
UpdateRequest, so nested destruction/rehash cannot retain an invalid iterator.
Qt synchronizes existing dirty regions; clean input must not repaint content.
The common stationary-input regression covers ordinary and frameless windows,
programmatic updates, mouse release, keyboard and header sorting. Paint cost,
coalescing, clean-input and retirement acceptance must accompany the repair.

New folder tabs use FileBrowser's existing directory and cached-presentation
admission before WindowFolderTabs activates the descriptor. The currently
visible tab remains interactive while LocalFiles reads the target and the shared
icon/thumbnail owners prepare its first viewport. A one-shot directory-and-state
receipt then commits the target view synchronously in the activation call, so no
empty target frame or stale source view is submitted. Repeated requests for one
identity share the LocalFiles admission and reference the same row-free State;
completion, failure, owner destruction, or receipt consumption retires it. The
existing 32-request LocalFiles cap and icon/thumbnail byte budgets remain; there
is no second view, hidden model, new worker, timer, raster cache, or increased
pixel allowance. Acceptance covers bookmark, address and item-middle-click
routes, all three view modes, duplicate requests, cancellation, first submitted
rows and artwork, and both measured process-memory contracts.

The authenticated user-data owner keeps automatic lock expiry disabled, but a
failed acquisition now asks QLockFile to remove only a lock Qt can prove stale or
malformed before one immediate retry. A live process lock remains authoritative.
This adds no timer, polling, worker, retained allocation or unlocked write path;
the existing process mutex and file lock still serialize migration, update
handoff and record writes. RuntimePolicyTests covers a zero-byte lock left by a
terminated runtime and a concurrently held live lock.
# Current-location recursive search and native-menu admission

Name filtering in the tree is independent of disclosure state. `FileBrowser`
owns one cancellable current-location discovery demand and reuses the existing
`LocalFiles` directory lanes; it does not expand rows, add watchers, enumerate
the filesystem on the GUI thread, or retain nodes after the query clears. The
active demand is capped at 4096 directories.

A file context popup must not wait for `IContextMenu::QueryContextMenu` or a
third-party submenu initializer. Saved submenu roots are stable first-frame
metadata; their children remain pending and are resolved by the existing
generation-checked submenu admission only when requested. The native helper
enumerates one root layer for the initial catalogue and initializes exactly the
hovered group on demand; nested groups remain pending until their own hover.
Popup row topology therefore does not jump after display. This reuses the
existing helper process and its three-worker ceiling; it adds no resident
worker, timer, cache, menu row, or retained native interface.

Folder-tab restoration always admits the bounded saved first-screen snapshot
before a live directory receipt. The snapshot is presentation data, not a
filesystem authority: live verification still replaces it, while the saved
identity and pixel offset remain authoritative throughout every intermediate
layout/paint batch. Rejecting an older partial tree snapshot and presenting an
empty view is forbidden. The existing per-tab 32 KiB and aggregate 256 KiB
limits, cancellation, verification, and retirement remain unchanged.

Tree collapse owns the complete normalized expansion subtree. Collapsing a
parent removes the parent and every descendant expansion intent before watcher
and refresh admission, so a stale child cannot implicitly reopen its parent.
The operation adds no scan, watcher, snapshot, or retained node beyond the
existing bounded expanded-state set.

The Windows inactive-drag CBT activation veto is one gesture-scoped resource.
Any later client left press first retires a stale session before deciding
whether the new press is drag-eligible. Ordinary navigation, disclosure,
sidebar, refresh, up and bookmark controls therefore retain the normal shared
window activation path without per-control exceptions or another hook.

Windows GPU Engine `NO_INSTANCE` and initial `INVALID_DATA` mean the current
process has no measurable engine demand. The live PDH query remains owned for
later samples and publishes idle `0%`; provider/open/collect failures remain
explicitly unavailable.

Offline import hashing and installation preparation reuse the one update
worker at low priority. Busy publication still precedes launch; integrity,
cancellation and restart authorization remain unchanged. Passive popups are
owned by `PopupSurface`; on Windows they are native `WS_EX_NOACTIVATE` tool
windows without a transient content owner, so showing a Tip cannot promote its
source after an inactive drag.

Native file selection publishes its bounded 4 MiB framed receipt as soon as
the dialog and COM apartment retire. FileShellCommands owns one additional
shared delivery flag per active picker, retired with the existing QProcess;
it terminates that disposable host after receipt, without waiting for process
teardown to release AppDialog's input lease. No worker, timer or cache is added.
Caller destruction and malformed or absent receipts retain failure cleanup.
Verify cancellation, selected paths, exactly-once delivery, host destruction,
independent windows and measured chooser lifecycle memory.

The Items login panel retires when its authored fade reaches zero opacity,
before the final starfield/page crossfade completes. Its input controls and
font references therefore cannot remain merely because the still-visible
starfield owns the rest of the transition. This changes no visible frame and
adds no timer, worker, raster or cache; page exit and window destruction retain
the same cancellation path. The lifecycle regression requires the panel to be
gone while the starfield overlay is still live.

## Allocator settlement and automatic release

Allocator settlement and automatic hot-memory release are separate contracts.
The `performance/autoTrimMemory` developer setting controls background process
sampling, pressure response and resize/threshold working-set release. It must
not disable `NativeLifecycle::compactAllocator()` after an ordinary page,
component-category, startup or child-window settlement. Ordinary compaction
still waits for the shared exposed-paint/backing-store barrier and for active
input to finish; it adds no timer and never calls `EmptyWorkingSet`. Turning
automatic release off cancels only automatic/pressure/resize work and preserves
an already admitted ordinary settlement. Tests assert both halves so a user
setting cannot strand released page heaps again.

## Shared record commands and secondary action labels

FileTable owns row-command widgets only for visible rows, scoped to their persistent model indexes; a queued update is coalesced per table and is cancelled by QObject destruction. Hide, row removal, source replacement and table destruction retire those widgets. The optional floating add command belongs to its viewport and retires with its action or table. Demand is proportional to visible rows and their authored controls, not total model rows; no worker, raster cache or timer is added. ActionButton owns its optional trailing controls and secondary text; the secret form retains one implicitly shared value while masked and releases it when replaced. ActivitySweep retires on hide and recreates on show only when activity is requested. Verify cold entry, viewport churn, mixed windows, cancellation, hide, source replacement and exit with process memory on both platforms.

## Entry slide and local file drop

EntrySlide owns one demand-only transition per panel. Each admitted previous or next screenshot is capped at 16 MiB; the Qt opacity effect may need one additional equally bounded frame. Completion, hide and destruction release the images and effect, and caller-owned graphics effects are never replaced. Oversize or overlapping requests skip motion. TextInput file drops use the existing isolated FilePathRequest lanes, with one running inspection and one newest pending batch per adapter. Each batch is capped at 32 paths of 32768 UTF-16 units; cancellation waits for the worker retirement receipt before admitting the next batch. Hide, disable, read-only and destruction cancel demand. Neither feature adds a worker or polling timer. Validate cold entry, single-window churn, mixed windows, cancellation peaks and exit/reentry using measured process memory on both platforms.

TextDragSelection owns one event filter per single-line input and reuses the existing owner for multiline and label controls. A label hit document exists only while selecting, and a rich select-all document is stack scoped. Hiding, focus loss, release or destruction retires gesture state; there is no timer, worker or raster. The input coordinate adjustment leaves Qt responsible for horizontal selection and scrolling. Validate real outside motion and reversal, lazy label selection, single-window and mixed-window memory.

MIME provider monitoring narrows existing directory subscriptions to direct
children that can change the provider inputs: an ancestor watches the next
component towards the MIME root. The MIME root and packages directory watch
all children, including non-cache provider files. Unknown mappings, oversized filters, native overflow and subscription loss retain the
original broad notification behavior. The existing local/network watcher
lanes are reused; no timer, helper or watcher thread is added. Per monitor the
interest map is capped at 256 directories, 256 names per directory and 512 Ki
UTF-16 units total; native adapters fail open to a broad watch if an individual
interest exceeds 256 names or 32768 units. Worker-side registration copies and
the optional remote monitor are additional bounded ownership, retired with
the monitor. Provider replacement retains each admitted classification
request and retries it under the new generation; the existing at most 16
requests and 4 MiB pending plus one at most 1 MiB active request remain the
bound, including when the active request is requeued. Owner destruction still
cancels without a callback and a genuine helper failure returns once. Verify
file/create/rename/delete, overflow and watcher loss on both supported native
backends, cancellation and provider invalidation with active queued requests,
GUI responsiveness and process-tree peak/retirement.

Shell command catalogue source metadata is owned by the existing FileShellCommands shared inventory and the disposable catalogue helper. It shares their existing 2048-row and 768 KiB helper / 1 MiB resident JSON bounds; duplicate command IDs retain distinct case-folded registry source keys and observed dynamic flags. This metadata is discovery evidence only, never authority for applicability or execution. The catalogue generation and existing cancellation retire obsolete work; no additional worker, timer or cache is introduced. Validate duplicate IDs from different sources, bounded merging, user preference preservation, cancellation, native invocation identity and measured cold/idle/peak process memory before claiming the first-frame contract.
# Failed-test retry

When a selected CTest or Qt fixture fails, the validation runner records its
failed Qt functions in `dev/artifacts/acceptance/qt-retry-windows.json` or
`qt-retry-linux.json`. Use `python dev/tools/validate_frame.py --phase linux
--rerun-failed` (or `--phase safe` for Windows) to rebuild and rerun those
functions. A crash, missing or stale result, or failed setup falls back to the
indivisible failed contract. This is a diagnostic retry, not a replacement for
the original acceptance: unexecuted checks and the original frozen-source
receipt remain outstanding. Run affected checks after further changes and use
the full requested acceptance only as the final gate when required.


The Shell catalogue carries static registry source identities and command digests inside its existing bounded helper and resident inventory. Up to 256 selected descriptors live in the existing RuntimePaths user-data owner. One logical choice retains its distinct sources; Windows verb case is normalized while groups remain distinct. A last-successful catalogue generation permits a source only for its matching single-item scope when matching commands agree; the existing helper revalidates class, conditions and digest before invocation. An open chooser refreshes artwork from the existing bounded catalogue without changing its row snapshot, using temporary per-refresh maps bounded by the existing 2048-row limit. There is no new worker, timer or persistent cache. The previous completed generation remains usable while a refresh is in flight. Dynamic Shell extensions, packaged commands and cold-start prevalidation remain open; do not infer their safety from static metadata. Verify source collisions, scope, first-frame pointer entry and real invocation, refresh, cancellation, user-data retirement, process-tree cold/active/idle memory on Windows and Linux.

DirectoryFallback is demand-owned by a visible LocalFiles browser only for the current directory and expanded paths whose native notification registration explicitly returned an unsupported status. Each owner has one single-shot timer, at most two cancellable fingerprint requests, one 32-byte fingerprint per admitted path and at most the already bounded watched path set. The requests share the existing two-worker speculative network lane, with at most 16 queued or active samples process-wide and a five-second isolated helper deadline; active fallback demand changes that lane idle expiry from one to four seconds to reuse the helper across two-second rounds, and the last owner restores the one-second setting; each hashes and sorts at most 100000 row digests within the existing directory receipt bound. A new round starts two seconds after the preceding round completes; many or slow directories extend that latency. A changed or first fingerprint schedules the existing shared directory reconciliation; unchanged samples do not publish rows. Tab change, hide, path removal and destruction cancel outstanding samples and retire the timer and fingerprints. Verify actual external writes, native-supported exclusion, tree scope, tab and window visibility, cancellation, mixed windows, and measured cold/active/idle/work-peak process memory. VirtualBox and providers that silently omit notifications after successful registration require separate real-provider evidence.

The shared Shell context inventory keeps its existing eight-entry and 1 MiB limits, plus at most eight 64-character keys in a process-local LRU list. Hits and insertions update the list; byte-cap evictions are reconciled with the cache. No timer, worker or additional context row is created. Validate deterministic eviction, cancellation and measured cold/idle/churn memory.

FileShellCommands owns at most one process-shared Windows message-only Shell association observer after the first real commands owner, for the existing global catalogue lifetime. The observer owns one registered window class, one message-only HWND and one SHChangeNotify registration; it has no widget, timer, thread or raster. SHCNE_ASSOCCHANGED immediately invalidates completed source authority and reuses the existing bounded catalogue worker and cancellation slot; unavailable registration disables static early admission. Application shutdown deregisters and destroys the window/class. An ownerless notification invalidates the catalogue until the next owner requests a refresh. Existing SystemFileIcons WM_SETTINGCHANGE handling does not subscribe to Shell association notifications, and the existing FileShellWindowAdapter owns directory registration in a separate disposable host, so neither provides this broadcast owner. Validate real association notifications, registration failure fallback, cancellation, multiple owners, process entry/exit and measured cold/idle/peak memory on both platforms.

Traditional Shell provider operations reuse the existing isolated helper and worker ownership: one request owns at most one COM provider, its native menu, selection object and optional background site. Discovery returns at most 256 descriptors and marks itself incomplete for truncation or unknown packaged providers. The caller must check registration and exact source identity; ambiguous or changed commands fail closed. No resident worker, timer or cache is added. Verify real provider collisions and invocation, background site, cancellation, process retirement and cold/peak/idle memory.
