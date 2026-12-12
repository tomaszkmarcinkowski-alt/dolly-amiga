# HFS for ShapeShifter: resize, repair and conversion

This is the scope after the Alpha 11 release. See the [existing transport and
APM implementation](SHAPESHIFTER_HFS_RESEARCH.md). Reuse its bounded RAW
views: FileDisk, a flat DeviceDisk extent inside an Amiga RDB partition, and
an explicitly selected Macintosh data extent inside an Apple partition map
(APM). A bare RDB partition need not contain an APM. Do not equate the RDB
partition size, virtual disk size, APM data span and HFS allocation area.

## Classic HFS: resize on copy

1. Build a read-only audit from the primary and alternate MDBs, allocation
   bitmap, Catalog and Extents Overflow B-trees. Verify both file forks,
   metadata extents, bad-block reservations, block ownership and volume bounds.
   Distinguish invalid layout from valid media that need extent relocation.
2. First support a clean, offline HFS Standard volume with 512-byte sectors
   and unchanged allocation-block size and allocation start. Shrink only if
   the complete audited ownership map fits; grow only if the existing
   bitmap area and 16-bit block count accommodate the expanded volume.
   Recalculate allocation counts, bitmap and alternate MDB location. If
   relocation or a new allocation geometry would be needed, say why and
   refuse the first implementation. Padding a DeviceDisk without changing
   HFS does not enlarge the filesystem.
3. Build and verify a staged image/overlay before writing a partition. Use
   the existing overwrite, extent and mount checks. Never change the outer
   RDB. For nested APM, stage and audit changes to the chosen entry only,
   including its logical data range; reject overlap with other entries.
   Direct write to a physical target must not become a substitute for staging
   or verification. ShapeShifter must be stopped or the guest disk detached:
   AmigaDOS Inhibit does not control its raw I/O.

## Disk Vet: HFS Standard repair

Use the same audit for read-only diagnostics. First write fixes only for
fields independently derivable from a consistent allocation and ownership
map, such as a stale free-block count, or recovery of an invalid MDB from
an independently corroborated alternate MDB. A signature, newer date, or
matching candidate pair is not sufficient by itself. Conflicting valid
headers, overlapping extents, ambiguous owners and damaged B-tree
structure remain diagnostics only until qualified separately. Initially
repair a new image and verify it independently before considering guarded
in-place repair.

## HFS Plus to HFS Standard

This requires a **new HFS Standard filesystem**, not a change to the volume
signature or removal of the HFS wrapper. Read a clean, offline source and
make a staged HFS volume from the file tree. Before offering conversion,
preflight both forks and their sizes, Finder info, encoding and
HFS name collisions, link and attribute representation, and target
allocation geometry. Use strict filename conversion (31-byte HFS maximum;
no silent substitutions or truncation). Reject unsupported attributes,
links or unrepresentable files by default instead of silently dropping them.
Preserve and verify both file forks and Finder metadata. Startup capability
is separate: verify boot blocks and the blessed System Folder in the guest
before labeling a converted copy bootable. Wrapped HFS Plus requires bounded
inner volume detection; HFSX and journal replay are separate scope.

On copy to a physical ShapeShifter partition, distinguish a compatibility
recommendation from an executable conversion. Suggest HFS Standard when
the guest requires it (e.g. a stock 68k Mac OS 8.1 startup disk); do not
force conversion of a supported HFS Plus data volume. Offer a conversion
action only after preflight passes and the converter is qualified. Show
any incompatibility before overwrite review; never convert implicitly.

## Qualification

Use native Mac-formatted fixtures and an independent checker, then verify
file and resource forks, Finder metadata and optional boot in ShapeShifter.
Cover both directions across FileDisk and a disposable DeviceDisk/RDB
extent, exact-size copies, growth and shrink limits, nested APM offsets,
damaged metadata, names colliding after conversion, and refusal without
writes. Compare source, outer RDB and neighboring extents byte-for-byte.
Host and AmigaOS build results are not guest or hardware qualification.

References: [ShapeShifter manual and source](https://shapeshifter.cebix.net/),
[Inside Macintosh: Files](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf),
[Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html),
[Apple TN1189](https://developer.apple.com/library/archive/technotes/tn/tn1189.html).
