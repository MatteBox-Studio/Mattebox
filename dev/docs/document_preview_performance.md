# Document preview stress measurements

Image follow-up focused Windows evidence: build/preview-last-focused.txt passes
60 text/Office cycles followed by24 image/Office replacement/fold cycles and
simultaneous mixed-size main/child image adoption. No global trim is enabled.
build/document-preview-memory.json at that checkpoint records30.39MiB private
cold collapsed,32.05MiB first image expanded,31.61MiB after image churn and
31.42MiB after mixed-window retirement. All three image-retired checkpoints
return to101 widgets with zero active/pending preview requests; allocator private
commit temporarily reaches45.08MiB. These are measured main-process samples,
not a4MiB whole-process promise or helper peak measurement. Existing decoder
and formal single/workspace memory contracts remain required on both platforms.

Edge/overlay follow-up: zero-edge release and grab cancellation are tested in
both docks against the dense 10,000-character Office fixture, retaining the
500ms GUI dispatch bound and restoring the preceding expanded size. Visible
extent is unrestricted; only the content below its native minimumSizeHint is
clipped rather than repeatedly reflowed. Tab/view replacement retains one
editor and shared shadow; embedded rendering removes the inner card/header.
Pointer admission consults the existing Qt hit tree without additional pointer
registries, subscriptions or polling. Full affected frozen-input acceptance,
normal application entry and both measured memory contracts remain mandatory.

Scope: selected-document preview and its shared parser/lifecycle owners. These
measurements do not establish an all-application performance maximum or complete
Office fidelity. Version remains0.12; publication is not part of this work.

## Retained improvements

- Empty formatting spans are omitted. A legal10,000 one-character-paragraph
  document previously exceeded the512Ki intermediate-markup budget; it now uses
  380,000 UTF16 units without raising that budget or changing paragraph styling.
  Failure receipt: build/document-stress-baseline.txt.
- SAX QName conversion locates the namespace separator in UTF8 before converting
  the local name. The old route decoded a qualified name and then allocated its
  local-name substring for every start/end element and attribute. The new route
  needs only the local-name QString, with no additional cache or worker.

Owned Windows non-input desktop, Qt6.11.1/MSVC x64, three imports of each same
2,000-character DOCX fixture, time excludes fixture creation and text rendering:

| Namespace | Old import microseconds | New import microseconds | Median reduction |
| --- | --- | --- | --- |
| Canonical60-byte URI | 9298,3743,3352 | 7999,2337,2369 | 36.7% |
| Adversarial32772-byte URI | 64414,52607,48331 | 16703,11008,10882 | 79.1% |

The first read includes process/library warm-up; this is not a cold-disk claim.
Both fixtures retain identical2,000-character output and2,037 output units.
Do not extrapolate this parser-stage reduction to complete application latency.

## Stress coverage

Color-only run follow-up: Writer emits the native canonical color attribute
instead of a CSS declaration when color is the only explicit property. Mixed
styles keep CSS. One boolean in the existing span state selects the matching
closing tag for initial-prefix and final receipts; there is no cache, additional
worker or document copy. The10,000 alternating-color ASCII fixture now serializes
to280,037 UTF16 units instead of370,037 (24.3% fewer logical units; this is not a
24.3% process-memory claim). Its enforced300,064-unit ceiling rejects the old
implementation: build/document-color-budget-red.txt.

Owned Windows non-input desktop, Qt6.11.1/MSVC x64, scale100%, logical700x300
editors, direct CSS reference versus candidate, alternating construction order:

| Trial | CSS reference microseconds | Compact color microseconds |
| --- | --- | --- |
| 0 | 124629 | 103467 |
| 1 | 124106 | 106604 |
| 2 | 124027 | 103497 |

The measured median GUI construction reduction is16.6% for this fixture; import
time is separate. Exact character formats, document dimensions and viewport
pixels match. Chinese, emoji, Arabic and escaped text also match the native CSS
route at85/100/105/107/125/150/200 scales. DOCX/ODT tests cover color-only to mixed
styles to plain text and paragraph transitions. These are lab measurements, not
a claim about every document or the complete application.

DocumentPreviewTests separates import, visible document construction, forced
layout and viewport paint for20MB text, dense Markdown,10,000 alternating-color
runs,10,000 paragraphs,2,000 wide table cells and10,000 empty table rows.
Concurrent replacement submits4,800 requests across24 consumers, requires exactly
the final generation per consumer, <=2 active workers and complete retirement.
Actual TemplateWindow/ChildWindowHost coverage includes60 main-window open/
placement/collapse cycles, memory samples every ten retirements and mixed-size
concurrent windows. Both measured memory contracts run with hot trimming off.
Same-state object counts, private commit, private residency and RSS are distinct;
a lower settled sample is not evidence that cold allocations were optimized.

## Rejected experiments

Inherited-font follow-up: the ordinary Word default family/size/style/weight
previously expanded the 10,000 separately colored runs to about 1,090,109 UTF-16
units, rejecting the document at the existing markup budget. Writer now retains
one shared paragraph property snapshot and emits only differing inherited font
and color properties. Output is 280,109 units without increasing admission or
adding a cache. Background and decoration remain explicit. Exact native CSS
character formats, layout and pixels match for DOCX/ODT paragraph transitions.
Three alternating-order local Windows samples measured median GUI construction
166,105us versus 104,277us; this fixture timing is not a process-memory saving.
The 60-cycle real-host test now alternates Markdown and inherited-font DOCX in
both placements, waits for final content and includes concurrent mixed formats.
Old-red evidence: build/document-inheritance-red.txt. Current cross-platform
acceptance is recorded separately from these focused measurements.

Acceptance follow-up remains open: the first frozen inheritance batch passed
all Linux selected gates (34 preview cases) and Windows non-preview dependencies,
but the expanded Windows preview suite timed out during mixed-format churn.
Do not label this batch passed. Retained report and log:
dev/artifacts/document-preview-color-20261109/inheritance-first-failed-result.json
and inheritance-first-windows.txt. An owned Windows diagnostic then measured
cycle3 content141ms, placement364ms cumulative, retirement12329ms cumulative.
An isolated child-clipping comparison reproduces narrow-width layout at
29,407,909us versus26,489us with a stable text viewport, matching original and
restored viewport pixels. These are laboratory timings, not application-wide
latency. narrowViewportCollapseMeasuresLayoutSeparately keeps both measurements;
the production reveal/reflow behavior was unchanged at that checkpoint.

Stable reveal follow-up: after user continuation, the existing native layout is
temporarily frozen at the expanded destination while the same160ms animation
clips its surface. It resumes automatic layout at the expanded endpoint. There
is no additional document or raster. Immediate resize interrupting collapse now
retires content instead of cancelling its only retirement callback and retaining
an invisible editor. Focused Windows main/child mixed-format60-cycle churn passes:
the earlier cycle3 collapsed in11865ms after placement, versus208ms (including
the160ms effect) with stable content. Full current-input Windows/Linux affected
acceptance remains separate from that focused comparison.

Disabling Qt layout during import did not improve dense Office construction:
the initial owned-window experiment was approximately124ms ordinary versus131ms
batched. It was not retained.

A two-worker parentless QTextDocument preparation experiment passed Windows/Linux
thread-affinity, cancellation, pixel equivalence and affected lifecycle gates.
It reduced one dense fixture's GUI adoption to approximately72ms versus127ms
for direct import, but still triggered GUI relayout after worker layout, increasing
total computation and prepared-document overlap. It was not retained. The
production path has no preparation factory, new document-transfer ownership,
additional documents, cache or worker introduced by this experiment.

Retained scratch evidence: build/document-stress-layout-experiment.json,
build/document-preparation-rejected.patch,
build/document-preparation-experiment-result.json and
build/document-preparation-windows.json. Final current-input acceptance remains
separate from these experiments and must include Windows and Linux affected
contracts, normal entry and measured single/mixed-window memory.
