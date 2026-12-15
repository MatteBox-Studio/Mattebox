# Icon Rendering Measurement

Run the development-only IconPaintBenchmark executable with an output directory.
It uses the existing Icons painter, exports identical 192px PNG sources, then
compares direct painting with shared QPixmapCache lookup plus bitmap painting.
The production Icons entry now uses RasterIcons for the exported font symbols;
the benchmark retains a development-only original font painter as its baseline.

Windows Qt 6.11.1, raster QImage target, 22 logical pixels, DPR 1/1.5/2,
seven batches with a median result. Direct painting is warmed up, including Qt's
existing internal font caches. PNG decoding/scaling and OS-cache-warm file reads
are measured separately, not charged to each cached paint.

Initial measured ranges for share, duplicate, folder and check:

| Stage | Time |
| --- | --- |
| Existing direct paint | 4.5-8.5 microseconds/icon |
| Shared-cache lookup and PNG paint | 0.28-0.81 microseconds/icon |
| PNG decode and size conversion | 0.16-0.35 milliseconds/icon |
| OS-cache-warm file read | 0.019-0.031 milliseconds/icon |

After integration, the full Icons entry (lookup, transform, shared cache and paint)
measures about 1.6-2.0 microseconds for the three font symbols, versus 4.4-7.2
microseconds for the original painter in that run. The smaller cache-draw number
above is not the full production entry cost. Simple procedural checks are not
converted by this change.

At these sizes, decoded 32-bit pixels occupy 1936/4356/7744 bytes per
size/color variant. These are pixel payloads, not total process memory: allocator,
cache and native pixmap overhead are excluded. Compressed file sizes are not
decoded-memory sizes. A shared cache must remain bounded; do not retain a separate
copy on every button or load/decode a PNG on every paint.

This CPU microbenchmark does not measure presented frames, whole-process memory,
cold physical disk, theme recoloring or all zoom levels. It supports evaluating
cached PNGs for repeated font icons, not a universal bitmap performance claim.
Very simple procedural shapes need separate decisions. PNG shape/antialiasing
and fractional-DPI appearance still require visual acceptance before migration.

Linux lacks the source MDL2 font. The benchmark deliberately returns code 2
instead of silently comparing fallback boxes; no Linux font-vs-PNG timing is
claimed. Use --bitmap-only with the exported directory there to measure PNG
drawing without bundling that font. In that report direct_ns=-1 means unavailable,
not zero cost; the two-platform absolute timings must not be treated as a
controlled platform performance comparison.

Evidence: dev/artifacts/acceptance/icon-comparison/icon-benchmark.txt.
The exporter also writes white-matte previews and rejects empty alpha output.
