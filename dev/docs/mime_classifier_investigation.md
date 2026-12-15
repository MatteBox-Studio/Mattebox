# MIME classification: isolated candidate, not accepted

The existing media decision is shared by thumbnail presentation, filtering,
document preview, properties and statistics. It is based on the result of
`QMimeDatabase::mimeTypesForFileName`, not just the final extension. Qt's local
`qmimeglobpattern_p.h` documents that only highest-weight matches survive. A
media-only pattern list would therefore be incorrect when a non-media glob wins;
multi-suffix patterns, case rules and provider overrides also matter. Local
Qt providers can change, especially on Linux. A hard-coded suffix table is not
an equivalent implementation.

The Windows tree-to-tiles diagnostic at `build/tile-mime-20261118-b` found
that prewarming the real Qt MIME provider raised active heap by approximately
2.4 MiB, and that the unprewarmed run incurred the increase on first tiles.
This is an isolated diagnostic with a stable synthetic directory, not an
installed-entry acceptance or proof that every workload has the same saving.

`dev/tools/mime_classifier_probe` is a separate, disposable development-only
process. It classifies complete names with the same Qt lookup and returns the
three relevant media flags, with an input ceiling of 4096 names and 1 MiB.
`measure_mime_classifier_probe.py` records the binary/input hashes, wall time,
internal classification time and sampled helper private resident peak. The
probe has no production integration; its measurements exclude the browser and
its first-frame delay. This candidate remains unverified until built and run.

A production route would require one public, application-scoped classification
owner, not per-view caches or one thread-local helper for each thumbnail worker.
The owner would need bounded batch bytes and names, a single in-flight lane,
directory/generation and MIME-provider change invalidation, cancellation on
owner retirement, and a bounded result lease shared by candidate selection,
thumbnail admission and image/video/audio filters. Existing helper shutdown
must release the MIME provider and all request buffers; concurrent browser
windows need shared work without stale receipts being reused.

Directory admission and the existing cached-presentation barrier are potential
preparation points. A complete migration also needs live filesystem updates,
recursive search, properties and preview, and restoration of pre-existing
offline snapshots which contain no classification. A missing result cannot be
guessed without changing which items appear; waiting for a helper can change
first-frame latency. No implementation has yet proved that all those entry
paths have results before their current first frame. Do not silently fall back
to main-process MIME, a fixed suffix whitelist, or an unbounded queue.

Acceptance needs exact comparison with the current Qt lookup over weighted and
case-sensitive patterns, old and new offline snapshots, provider changes,
cancellation, mixed concurrent windows and every affected filter. Measure cold
and cached first-frame latency, classification CPU, full process-tree peaks and
natural idle, as well as single-window and workspace memory on Windows and
Linux. Any change to visible first-frame behavior requires user approval under
the project instructions. An isolated helper peak must not be presented as a
net whole-application saving.
