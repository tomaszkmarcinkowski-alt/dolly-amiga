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

## Native qualification

MC68000 executable `17fc592450428c568306bae30db5e1f0db53e6b3561d9aa66f88ef87323a9493`
rebuilt three selected files from a DOS/4 fixture into a DOS/3 HDF in
WinUAE on both AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30).
The two independently created 1,310,720-byte outputs matched exactly
(SHA-256 `7b4d5dab536d17477f13f859029c124f6a69e216ccdaa9322245a575258dd5a9`).
Cold read-only mounts on both systems listed exactly two numbered folders
and three files (an unselected alternative was absent). The six guest
readbacks matched their eight-byte source payloads independently.
The original HDFs had unchanged full-image hashes, including the 3.1
geometry padding. Host-generated DOS/1, DOS/3 and DOS/7 images also passed
the ownership inspector.

### DOS/7 follow-up, WinUAE / AmigaOS 3.2

In the same native build, a fresh DOS/7 image was saved from an offline
Quick Format fixture. Cancelling ASL returned to the file selection
with Review still enabled; re-entering Review and saving succeeded
without reselecting the entry. The source matched the untouched fixture
(SHA-256 `e37e305a0f830ebea61da1acb1ceca7fc912782ed10f0f900746ee886366240b`).
The 1,310,720-byte output was cold-mounted read-only and contained
one 9,999-byte file in `Nested`, with its full 74-byte filename.
AmigaDOS copied the file to the independent output volume. Its SHA-256
`f9f70c54674b2029e73897386243c33a8f06d74c215a29c3e3c662e24910b1f5`
matched a separate reconstruction of the pre-format reference's
twenty file data sectors. The final HDF stayed unchanged after readback
(SHA-256 `0dfc3aa22d9c1b89e3fd4f35ae23ad55f7fca4439ae20b1c0a1f35338a1d0da8`).
No physical disk or AmigaOS 2.x was involved.
