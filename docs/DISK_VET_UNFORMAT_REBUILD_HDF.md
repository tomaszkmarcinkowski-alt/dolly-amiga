# Selective OFS/FFS Unformat: new HDF

From an offline DOS/0–7 RDB partition, use Disk Vet → Unformat OFS/FFS →
Actions → Review files. Pick the desired versions. Review shows the
proposed count and offers Save new HDF. Choose a new name on another
identifiable device or in RAM:. No existing file is replaced.

The output is a **fresh** mountable RDB image, not a sector-for-sector clone.
Its FFS variant retains compatible name semantics: DOS/1 for DOS/0–1,
DOS/3 for DOS/2–5, and DOS/7 for DOS/6–7 (requires an LNFS-capable handler).
It contains only the chosen file payloads, required directory levels and
their numbered aliases. A file's alternative number is a list label,
not part of its destination name. Original protection bits, timestamps,
comments, IDs, empty historical directories, caches and boot code are
not reconstructed. Current limits: 128 selected files, 256 total entries,
8 MiB of payload, and the historical traversal's supported file layouts.

The engine independently re-audits the offline source and rechecks every
selected header, complete data chain, and historical parent stamp. Output
writes are verified against readback. A changed source, cancellation,
failed audit or incomplete set discards the provisional image. The
finished image is published locally only after a complete clean Disk Vet
audit and destination/source checks. This verifies consistency, **not**
that the recovered bytes are the contents from before the quick format.
The OFS/FFS plugin's Undelete extension must be revision 3.

No selective in-place write is enabled. The separate Reference actions
retain the pre-existing trusted-reference exact-restore/undo path.
A selective in-place mode needs a same-geometry plan that keeps every
originally live/untouched sector in scope, durable interruption recovery,
and re-audit of both the staged and written outcomes. The fresh HDF
formatter must not be used as a native sector patch.
