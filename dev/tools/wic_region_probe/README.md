# WIC region diagnostic

This standalone Windows-only probe tests the system's installed WIC decoder.
It is development evidence only and is not linked into the application.
It opens frame zero with `WICDecodeMetadataCacheOnDemand`, converts through WIC
to premultiplied BGRA, and copies the requested source rectangle one row at a
time. The caller supplies a fresh output path and must retire its files.

Configure this directory into a new folder under root `build/`, then use
`measure.py --exe <probe> --input <image> --rect X Y W H --output-dir <new-dir>`.
An optional `--reference` is tightly packed premultiplied BGRA for the same
rectangle. The script records binary and source hashes, wall time and a 5 ms
sampled private-resident peak. Preserve failure evidence. Compare multiple
realistically sized inputs, including malformed/truncated files and EXIF-oriented
images, before considering any implementation.

WIC decoder availability depends on the installed system. A region API alone
does not establish bounded internal scratch, and a sample peak is a lower bound.
The prototype does not handle auto-orientation, color-profile conversion,
animation composition or cancellation while WIC is executing. It therefore
must not be interpreted as a replacement decoder or cross-platform acceptance.
