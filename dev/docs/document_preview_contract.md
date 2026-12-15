# Selected-document preview (implementation contract)

Floating-command lifetime: the preview's private command factory parents each
QAction to its ActionButton, not the replaceable text viewport. The
floating lock/close retain their command lifetime as one unit; the
old content retires only its content-specific commands. Borrowed application
actions elsewhere retain their public owner. No additional allocation, cache,
timer or delayed retirement is introduced. The 2026-11-09 user crash dump
CRoundedFrame-crash-20261109_090811_29812.dmp records QObject::property during
button paint after image adoption. Retained ownership red:
build/image-command-red.txt; focused green: build/image-command-green.txt.
The regression must force button/window painting, actual lock/unlock and close
after repeated image/text replacement in both docks and real main/child entry.
Floating position: lock/close belong to the stable Surface, outside QTextBrowser's
scrolling viewport subtree. Their anchor uses the current viewport rectangle
mapped into the Surface. Scrolling therefore cannot translate the commands;
no scroll callback, compensating translation, extra wrapper or timer is needed.
Retained red build/preview-scroll-red.txt records the lock moving from y=504 to
y=-29314 after scroll. floatingCommandsDoNotScrollWithDocument covers scroll
end/start/midpoint in both docks, forced paint, lock and fold activation.

Image preview review: DocumentPreview's existing two worker lanes call the
existing FileShellCommands/FileImagePreview disposable decoder. Ordinary raster
receipts retain at most 1024x1024x4 bytes, native HDR/EXR fallback at most 256x256x4;
existing helper input/pixel/allocation limits and cancellation remain unchanged.
At most two existing helper calls overlap (128MiB allocation admission each),
with at most one 4MiB final raster per visible consumer and receipt implicit
sharing, not another full source image in the GUI. No image receipt is cached by
this feature. Source-size metadata/decoding remains worker-only. Invalid decode
returns the shared text error. Scheduler generations retire stale image values.
ImageView is the reusable GUI display owner: one implicitly shared QImage, fit/
zoom/origin scalars and existing PointerInput drag session; QPainter transforms
the same raster, without zoom-sized buffers, QPixmap duplication or timers.
FileDocumentPreview holds either MarkdownView or ImageView, never both after
adoption. Floating lock/close buttons stay on the non-scrolling preview Surface.
Selection/lock/collapse/hide/exit use the same controller and cancellation path.
Image context menus use AppMenu and retire on close/content destruction. Copy
transfers image data plus the original file URL to QClipboard; clipboard-owned
data is intentional user output, not hidden preview retention. Report success
through AppToast only after clipboard image admission. Validate anchor zoom,
pan/cancel, copy/selection replacement, decode failure, image/document/folder
churn, no background reads when folded, main/child entry, helper versus main
memory peaks and both measured memory contracts on Windows/Linux.
Image sibling navigation adds at most two existing ActionButton/QAction pairs
owned by the visible ImageView and no retained path list. FileBrowser resolves
adjacent same-parent images from its already loaded, ordered visible model;
no directory rescan, image predecode, new watcher, queue or timer. The preview
checks availability on adoption/replacement, and resolves again on click to
avoid using removed entries. Manual navigation is explicit intent even while
selection-following is locked. Model selection uses the existing public route.
The external-open command uses FileShellCommands::openDefault and its existing
consumer cancellation; no second launcher or synchronous system call.

Directory preview review: the existing DocumentPreview worker lanes own a
streamed depth-first directory enumeration, not the GUI or file-view model.
No file bodies are opened. Each visited entry immediately contributes its name
and tree indentation to the same 10,000-scalar result budget; one initial prefix
and one final receipt retain existing cancellation/generation admission. No
entry list, sorting cache, recursive model or new worker. At most 128 active
QDirIterator objects/native directory handles and path metadata per job, retired
on cancellation, truncation or return. Indentation/output charging normally
stops deep traversal earlier; the depth guard marks the output incomplete.
Hidden entries are included, links are displayed but never followed, avoiding
cycles and unintended traversal. Iteration checks cancellation before each
advance; an in-flight OS filesystem call is not forcibly interrupted. Empty,
nested, hidden, Unicode, wide/deep, symlink and cancelled trees must be checked.
Same output cap/toast, lock, fold retirement and process-memory gates apply.

Pointer-ownership review: PopupSurface::acceptsPointer additionally uses Qt's
current same-window childAt hit tree, accepting the hit widget and its ancestors
but rejecting covered sibling branches. Native transparent widgets remain
transparent through Qt's own hit testing. This requires no overlay registration,
retained hit list, extra event filter, timer, widget, cache or worker. Existing
popup/native gesture ownership remains in the same public owner. File view
SelectionBand and row actions already consume it; test ordinary unregistered
siblings, raise/hide/transparency and every preview view mode in both docks.
The preview close glyph uses the existing Tab close's 75 percent scale, retaining
the standard compact button hit target; no new glyph or raster owner.

View replacement and single-surface review: FileBrowser publishes its completed
view replacement through one public signal, after showing the replacement view.
FileDocumentPreview uses one lifetime-bound connection to settle geometry and
restore overlay/command stacking for Tab/history/mode replacement; no per-Tab
editor or view list, queued retry, timer or retained view pointer. MarkdownView
has an explicit immutable Embedded surface mode: one scalar flag, no independent
background/border/elevation owner; its default Card mode remains unchanged.
The preview's existing shared Surface alone paints the card and owns the existing
card shadow. At user request its common night opacity is 0.24 (day remains 0.10),
without another layer or resource. Its layout has zero content inset, one editor
and no header widget.
The existing lock button is parented to the non-scrolling preview Surface and floats inside
its top right in both docks; right-dock commands stay at
the right browser edge for expanded/collapsed states. This removes a header and
an inner shadow subscription/widget, introducing no raster/cache/worker. Existing
hide/collapse/exit retirement remains shared; validate all three view modes,
actual Tab replacement, text hit ownership, both themes, scale, overlay lock and
command geometry, shared default Markdown rendering and measured memory.
The bottom dock adds one existing-component ActionButton/QAction pair immediately
left of the lock, invoking the same setExpanded(false) owner as the fold command.
It is hidden on right dock and destroyed with expanded content, not retained
after collapse/hide. Its bounded command/elevation demand is at most one extra
button while expanded; no document, parser, worker, raster or timer is added.
Shared elevation follows its target's ZOrderChange using the existing
synchronize/stackUnder owner. It adds no observer, state or shadow; target raise
must move the same shadow above replaced sibling views and below the target.
An empty target retires that same shadow instead of painting a zero-width halo.

Edge-resize review: the visible panel has no positive minimum extent. Its
existing resize-start scalar restores the preceding size on cancellation and
after zero-edge release; that release calls the same setExpanded(false) owner.
Tiny nonzero release stays expanded. Reversing a held drag out of zero remains
possible. Below the native editor minimumSizeHint, reuse its current content
extent and clip the visible panel, rather than reflowing text through zero width.
There is no separate minimum for the panel and no new saved geometry/buffer.
Native automatic layout resumes when editor and panel extents match; ordinary
readable-size dragging retains native live reflow. Retirement cancels the gesture
before deleting its boundary callbacks; hide/exit cannot retain a zero reopen
extent. Measure zero/small/reversed drags, release, grab cancellation, hide/reentry,
dense text responsiveness and shared shadow retirement on both platforms.

Stable reveal geometry review: FileDocumentPreview reuses its existing surface,
native QVBoxLayout, MarkdownView and 160ms animation. The layout is driven
once with the expanded destination rectangle; animated surface geometry clips
that content instead of submitting every narrow width to QTextDocument. No new
widget, image, document, cache, timer, worker or retained rectangle is introduced.
Demand and overlap remain one editor/document and one animation per visible
consumer. Real boundary dragging, window resize, scale changes and relocation
recompute the expanded content geometry through this same owner. Cancellation,
supersession, hide and interrupted collapse must retire existing resources; a
collapsed consumer cannot retain its editor when resize interrupts animation.
Require stable viewport size during reveal, exact settled layout/pixels, bounded
collapse dispatch, rapid reentry, hide/resize interruption, real main/child churn,
normal application entry and measured single/workspace memory on both platforms.
The native layout is enabled again at the expanded endpoint or an immediate
geometry update, retaining normal shared Surface metric/font invalidation.

Public ownership: FileDocumentPreview is the shared FileBrowser overlay and
DocumentPreview is the format/worker owner. Both primary and ChildWindowHost
file layouts enter through the same FileBrowser. No page-specific shell.

Collapsed/hidden demand: three small command objects and scalar placement/lock
state only; no editor/document, open file, parser, retained text or queued read.
Expanded demand: one MarkdownView with at most 10,000 Unicode scalar values;
one current path and generation. Supersession cancels the previous generation.
Lock freezes the selected path, not the lifetime of a hidden document.

The shared scheduler has two expiring workers, at most one running request and
one replacement per visible consumer. Replacement overwrites pending metadata;
it cannot enqueue every intermediate selection. Closing/collapsing/hiding drops
pending work and cancels running work. Native blocked file I/O must never block
GUI teardown. Workers own input handles until their bounded read returns.

Plain text is read in 8 KiB blocks and stops at 10,001 Unicode scalars. A large
file is never read merely to count its remaining characters. BOM-aware Unicode
and explicit legacy decoding are validated; binary inputs fail closed.
ZIP/XML document imports reuse pinned miniz, never extract to disk or resolve
external entities/links. XML is streamed and text stops at the same limit.
Archive allocations have a 2 MiB hard budget, XML/style traversal is bounded;
format runs and document layout are bounded by the admitted character prefix.
The truncation notification is once per admitted generation, not per repaint.

The overlay clips to browser content. Bottom/right placement shares one geometry
transition and one Qt pointer-driven boundary; no polling timer, second viewport,
or screenshot raster. Transition objects retire at completion. Resizing does not
change the existing file-view layout, selection, scroll anchor or drag interface.

Acceptance must include plain/Markdown/Office colors and styles, malformed and
binary inputs, long single-line files, Unicode scalar boundary, cold/cancel/
replacement, lock/unlock, both placements, resize/DPI, main/child entry, repeated
churn and measured single/mixed-window memory on Windows and Linux. Complex
Office pagination is a separately declared capability, never implied by text
extraction success. Implementation and acceptance are not complete yet.

Implementation detail: Expat SAX delivers the document body in 8 KiB chunks,
including a single huge text node, with XML depth limited to128. Input traversal
is limited to8 MiB body /1 MiB styles; <=1024 styles and32 style/container depth.
Equivalent adjacent runs share markup. A token-count quota is deliberately not
used: ordinary documents can wrap every character in a separately styled run.
At most one viewport-prefix and one terminal receipt per admitted generation
can overlap. UTF8 first read is2 KiB; legacy GB18030 uses a bounded40,004-byte
fallback rather than promising progressive decoding on that route.

Current capabilities: text/Markdown and DOCX/ODT flow text, explicit colors,
emphasis, paragraph properties and basic tables. Unsupported capabilities are
binary DOC, exact Office pagination/floating objects, theme color/font mapping
and list numbering. These are not silently represented as supported.

Stress review: the Office Writer reuses its current style metadata and emits no
span for an empty style. This removes redundant intermediate markup without a
new cache, allocation owner, higher quota or visual change. Validate 10,000
single-character paragraphs and alternating-color runs separately from import,
document construction, forced layout and viewport paint, including retirement.

QName conversion review: DocumentXmlStream discards the UTF8 namespace prefix
before converting a SAX element/attribute name to QString. It retains the same
local-name semantics without decoding and allocating a second, discarded full
namespace string for every token. No new state, cache, lane or increased limit.
Canonical and long namespace imports must produce identical text and formatting.

Color-only run review: Writer may use Qt's native color attribute instead of a
CSS declaration for a run whose sole explicit property is color. It adds one
boolean tag discriminator to the existing live-span state, no cache or additional
buffer. Mixed styles retain their current CSS route. Prefix and terminal snapshots
must close the actual live tag. Existing 10,000-scalar and512Ki markup limits,
cancellation and retirement are unchanged. Compare exact character formats,
document dimensions and viewport pixels against the original CSS route, with
three alternating-order construction measurements and measured process memory.
The canonical 10,000 alternating-color ASCII fixture must serialize within
300,064 UTF16 units (30 per character plus64 framing). This fixture-specific
regression budget does not replace the general512Ki limit for escaped text and
mixed styles. Color values are canonical #RRGGBB tokens before attribute emission.

Paragraph inheritance review: Writer holds one implicitly shared current-block
Properties snapshot beside its existing full-run snapshot, both cleared at block
end. It omits only matching inherited color/font properties; backgrounds and
decorations retain explicit run semantics. No per-run map clone, stylesheet cache,
new buffer, worker or timer. The snapshot shares the reader's bounded property
map and never grows with paragraph/run count. Block/container end, new paragraph,
cancellation and worker return retire it. Exact native CSS formats/pixels must
match with normal Word default family/size/style/weight as well as no defaults;
the10,000-character case must not fail the existing512Ki markup admission.
