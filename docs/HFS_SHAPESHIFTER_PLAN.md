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
structure remain diagnostics only until qualified separately. Prefer guarded in-place repair when the exact write set and exclusive
access are established. Offer a repaired image when in-place repair
is unavailable or the user explicitly selects it.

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

## Implemented: preliminary metadata audit (read-only)

`dolly-image audit-hfs INPUT.raw [START SECTORS]` checks a flat HFS Standard
volume or the exact guest span in a larger image. The sector range is
relative to the beginning of the input file, in 512-byte units. Use the
actual ShapeShifter extent, not the size of a possibly padded RDB partition.
In named syntax, use `AUDITHFS FROM=INPUT.raw START=n SECTORS=n` or omit
both range arguments for a flat volume.

It validates the two MDBs' geometry, tests their agreement, counts bitmap
usage and checks the initial Catalog and Extents Overflow allocations
against one another and the bitmap. Alternate MDB free counters are
not authoritative; compare the bitmap only with the primary. A bad primary
is reported without trusting the alternate to drive the audit. HFS Plus
(including wrapped copies) and HFSX are not treated as HFS Standard.

This audit never checks tree contents or claims that allocation bits
identify the owners. It does not expose a resize, repair or write action.

Qualification: 77/77 host tests and 3/3 desktop-only tests; the audit
library cross-compiled for MC68000. An independently formatted 8 MiB
hfsutils 3.2.6 volume with a directory and an imported file passed the
audit. The image digest did not change, the reported free bytes agreed
with hfsutils, and hfsutils read the file back unchanged. Neither the
AmigaOS GUI nor a Macintosh guest was used in this qualification.

## Implemented: read-only B-tree topology audit

`dolly-image audit-hfs-trees INPUT.raw [START SECTORS]` additionally checks
the reachable structure of the Extents Overflow and Catalog B-trees.
It reads 512-byte nodes through the three inline extents, checks the header,
index children, depth, record offsets, duplicate visits, leaf links in
both directions and the declared leaf record count. An empty tree uses
the zero-depth header representation. Named form: `AUDITHFSTREES FROM=...`.

The structural pass checks references and bounds, not record contents or
ownership. If a node needed by the walk lies beyond the inline extents, or
if the tree exceeds 65,536 nodes, it reports an incomplete check. It
does not verify sorted keys or the node allocation map, and nothing in
this audit authorizes a repair or resize. See the [Apple node and header
specification](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=60).

The desktop test covers a fragmented Catalog with an index and linked
leaves at a nonzero volume offset. It also checks rejection of malformed
offsets, loops, duplicate children, impossible counts, and unreadable
layout beyond inline extents. An hfsutils image with 800 new directories
passed the check with 1,605 Catalog leaf records; changing the first
leaf's backlink was detected without altering the input.

## Implemented: read-only ownership check for inline file forks

`dolly-image audit-hfs-owners INPUT.raw [START SECTORS]` additionally
cross-checks the inline data and resource extents of Catalog file records
against the two metadata files and the volume bitmap. It checks bounds,
logical and physical lengths, file count and double claims. It also
distinguishes allocated blocks without a verified owner from claimed
blocks marked free, even if the two kinds of disagreement cancel out in
the free-space counter. Named form: `AUDITHFSOWNERS FROM=...`.

The scope is a cleanly unmounted HFS Standard volume with an empty
Extents Overflow tree. If overflow extents or bad-block records need
interpretation, the report is incomplete, not evidence that the disk is
corrupt. Checks of Catalog relationships, unique IDs, key ordering and
tree allocation maps are still outstanding. No resize or repair is exposed.
File record layout: [Apple File Manager, Catalog File Data Records](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=68).

Synthetic tests cover a fragmented data fork, a resource fork, collisions
against another fork and metadata, free/used disagreements, malformed
lengths, out-of-bounds blocks, file count and unsupported overflow records.
A separate hfsutils-formatted 8 MiB volume with two files, one containing
both forks, matched all allocation claims. The audit did not change its
SHA-256; hfsutils independently exported and verified both fork payloads.

## Implemented: user-file Extents Overflow ownership

The ownership check now also follows additional data and resource fork
extents. The audit joins them by the file ID, fork type and exact next
logical allocation-block number. It refuses to certify chains with gaps,
duplicate keys, double allocation, out-of-bounds blocks, or unused
records. It checks lengths and reconciles claims with the volume bitmap
as before. This uses a bounded table of at most 1,024 overflow records.
Special-file entries (including bad-block reservations), trees that
themselves need overflow extents to be traversed, and larger tables are
reported as incomplete, never as proof that unused tail sectors are safe.
This supersedes the earlier requirement for an empty Extents Overflow tree.

A synthetic case verifies multiple extra records for a data fork and a
separate resource fork. Independently, a 1,440 KiB volume created and
fragmented using hfsutils contained two real overflow records; Dolly
matched both and all bitmap claims. The image digest stayed unchanged and
hfsutils independently read the fragmented payload back byte-for-byte.

## Implemented: read-only resize preview at fixed allocation geometry

`dolly-image plan-hfs-resize INPUT.raw TARGET_SECTORS [START SOURCE_SECTORS]`
reports the proposed allocation block count, projected free blocks,
and the guest-relative sector of the alternate MDB. The named syntax is
`PLANHFSRESIZE FROM=... TARGETSECTORS=n [START=n SOURCESECTORS=n]`.
The input is one HFS Standard guest volume, not an entire APM disk.
Containment on a physical DeviceDisk remains a separate check.

The preview first requires the bounded ownership audit to finish with no
issues. The geometry calculation preserves the bitmap start, allocation
start and allocation-block size. The highest verified allocation plus two
trailing logical sectors sets the minimum; the bitmap area before the
allocation start and the 16-bit count limit growth. A partial allocation
block at the tail can remain padding. A same-size or smaller output never
turns existing padding into new allocation blocks. A padded source larger
than the format's normal maximum can be copied at its existing size but
is not eligible for further growth. The desktop command also applies the
existing ShapeShifter single-volume limit of less than 2 GiB.

This is a geometry preview, not confirmation that Macintosh OS will
mount a resized volume. It never writes a target. Tests include the
exact minimum and one sector too small, the bitmap limit and one sector
too large, the transport limit, a padded source, a volume inside a bounded
span, and a damaged allocation bitmap with an unchanged free count.
An independent 1,440 KiB volume with a fragmented file accepted a growth
preview to 3,600 sectors and refused a reduction by one sector; its
SHA-256 was unchanged.

## Implemented: fixed-layout resize to a new FileDisk

`dolly-image resize-hfs INPUT.raw NEW_FILE.hfv TARGET_SECTORS
[START SOURCE_SECTORS]` writes a new flat HFS Standard image. Named
syntax: `RESIZEHFS FROM=... TO=... TARGETSECTORS=n [START=n SOURCESECTORS=n]`.
The input must be an offline, immutable guest volume, or its exact
512-byte-aligned range in a containing image. The operation never changes
the input, outer partition map, or an existing destination.

The projected image preserves the boot sectors and all retained allocation
block positions, adjusts the bitmap and MDB counts, checks the allocation
cursor, and places the alternate MDB at the new end. Newly added space
reads as zero, including any old alternate MDB now inside the allocation
area. A same-size operation produces an exact copy. Dolly audits the
projection, writes a temporary image next to the destination, compares
its complete readback, and audits the stored image before publishing
without replacement. On POSIX, publication requires a filesystem that
supports hard links; on Windows, it uses a non-replacing move. If the
destination cannot be published without replacement, Dolly refuses.

In independent hfsutils checks, a reduced 8,000-sector volume preserved
both forks of a test file and an expanded 3,600-sector volume preserved
a file with two Extents Overflow records. hfsutils opened both images
and independently returned matching payloads. Both source SHA-256 values
were unchanged. This covers host images only, not Mac OS in ShapeShifter
or a physical partition write. Relocation, changing allocation geometry,
and in-place repair are not implemented here.

## Implemented: portable FileDisk / DeviceDisk transfer adapter

The adapter accepts one flat FileDisk and one exact DeviceDisk extent.
It enforces sector alignment, the sub-2 GiB guest-volume limit and the
first-4 GiB DeviceDisk boundary, then supplies an audited exact-length
read-only source to Dolly's verified transfer engine. It rejects an APM
disk and HFS Plus instead of confusing those layouts with a flat HFS
Standard volume. This does not bypass the native caller's responsibilities
for detecting the RDB partition, Inhibit, non-overlap, confirmation, and
revalidation. In particular, ShapeShifter must be stopped or the guest
disk must be detached; the native DOS handler cannot fence ShapeShifter's
own raw trackdisk I/O.

The host round trip resolves a partition in a checksummed synthetic RDB,
grows a FileDisk into that bounded extent through the existing transfer
and write-verification engines, then shrinks it back into a FileDisk.
Both forks survive; byte comparison proves that the initial FileDisk,
RDB and all sectors outside the selected partition were preserved. The
adapter also cross-compiles for MC68000. It is not yet a GUI action.

Next integration: keep raw and Build disk paths unchanged; offer the HFS
resize path explicitly, require full verification, revalidate the original
source and original destination immediately before committing writes,
and do not save a raw DLRP checkpoint for a transformed source. Start with
FileDisk to an eligible RDB DeviceDisk; implement DeviceDisk to FileDisk
through staged Create Image separately. Qualify on disposable emulated
images before treating the native feature as ready.

## Historical native QA candidate: FileDisk to DeviceDisk

At this checkpoint the MC68000 QA build enabled this path with
`-DDOLLY_QA_SHAPESHIFTER_RESIZE=ON`. Qualified native builds now include
the HFS paths by default. See the [current ShapeShifter workflow](SHAPESHIFTER_HFS_RESEARCH.md)
and [test matrix](TEST_MATRIX.md#apm-and-classic-hfs-follow-up-2026-12-15); the
following describes the earlier pilot, not the current whole-disk import.
In Restore Image, selecting a flat HFS Standard FileDisk and a validated
512-byte RDB partition of a different size offers **Resize to fit**
directly in **Warning Review**, alongside **Build disk** and **Restore
raw** when the original volume fits. Only **Build disk** opens a template
picker. Dolly adds the selected layout and the final overwrite checks
to the same review. No automatic resizing, APM rewrite or HFS Plus
conversion occurs.

On WinUAE AmigaOS 3.2, keeping HFS+ retained its warning row and offered
the layout in the same window. The reviewed row could still be read but
could not reissue the choice. Choosing **Restore raw** advanced to the
destination review; choosing **Build disk** opened the template picker.
Cancelling at each step preserved both test images byte for byte.
A separate WinUAE AmigaOS 3.2 run on `a88060b` confirmed the full
**Resize to fit** path with a 2,048-sector synthetic HFS Standard FileDisk
and a 1,600-sector RDB target at LBA 512–2111. Since the flat source
did not fit, the review offered only resizing. The same warning window
carried the size acknowledgement and delayed **Proceed** step.
The source SHA-256 stayed unchanged. The entire result matched
the original hardfile with only the target range replaced by the
desktop `resize-hfs` projection, confirming that the RDB and the
neighboring partition were unchanged. This tested writes to an
emulated disk, not physical hardware or Macintosh bootability.

The QA path reopens the existing FileDisk with an exclusive DOS lock and
checks the original size and anchors. It builds the audited bounded
projection, uses the normal file-versus-target overlap and Inhibit checks,
and requires explicit delayed overwrite approval. The projected source
and the RDB selection are rechecked before I/O, and the complete projected
source is read before the first write. Per-batch readback is mandatory.
The raw DLRP resume option is disabled for this transformed source.
ShapeShifter still needs to be stopped or detached before proceeding.

Both MC68000 configurations compile. The host round trip and a failing
payload-read preflight leave unrelated extents (or the entire target on
preflight failure) byte-exact. Native requester and filesystem-lock
behavior still needs runtime qualification on isolated emulated disks;
the reverse native export path is not yet connected.

### WinUAE AmigaOS 3.2 forward qualification

QA revision `02346c6` completed Restore Image → Flat volume → Resize to
fit, shrinking an 8 MiB FileDisk to a 4 MiB non-automount RDB partition.
The isolated 68000 configuration had 8 MiB Fast RAM and DOS 47.30.
The completed HDF SHA-256 was
`2117e810705b98dcdeb12f77fb7a3634c54eb9dc37283a3f78c48947ee017001`,
exactly matching the host-generated reference. The input FileDisk,
RDB and all sectors outside the target partition were unchanged.
An earlier 150-second harness timeout during preflight had not written
any sectors; the completed trial used an adequate timeout. The
subsequent label-only correction and the ordinary build both compile
for MC68000. Host 78/78. This is not a physical or Classic Mac OS boot
test. The GUI path remains a QA build option.

The disposable fixture can be recreated with
`tests/prepare_hfs_shapeshifter_qa.py`; a 1,024-sector target is useful
for quicker smoke and regression tests, subject to the supplied
FileDisk's allocation bounds. Next: native DeviceDisk → FileDisk using
the same read-only projection and the staged Create Image publisher.
Check the original RDB extent independently of output size, and omit
ordinary DLRP checkpoints for the transformed output.

## Native QA candidate: DeviceDisk to FileDisk

Create Image offers **Keep size**, **Resize...**, or **Cancel** for a flat
HFS Standard RDB partition within the existing ShapeShifter size limits.
Resize takes a target size in 512-byte sectors. Apple Partition Map
export and the Keep size path are unchanged. Resize cannot relocate
allocated blocks and still requires the guest disk to be detached.
Dolly checks the original partition (including overlap with other RDB
entries) independently of the output size. The byte-addressed HFS
projection only reads from the inhibited original partition, including
when the planner needs less than a physical sector from the bitmap.

The destination is a private RAW stage on a separate filesystem.
Each batch is flushed and read back; before publishing, Dolly reopens
the exact-size stage read-only, audits its HFS allocation ownership
and rechecks the RDB selection. No existing destination is replaced.
Cancel or a failed check discards the stage; a transformed export does
not offer a raw DLRP checkpoint. QA and ordinary MC68000 builds compile.
Host: 78/78; separate image-only build: 3/3. Native export remains gated
by the QA switch until runtime qualification.

### WinUAE AmigaOS 3.2 reverse qualification

QA revision `b532eb4` (MC68000 executable SHA-256
`0f48d464db7f95b0a6036f735db68b8fd44e87dc24849423ffc413e275b5e921`)
booted under WinUAE with DOS 47.30 and 8 MiB Fast RAM. Create Image →
Resize exported the 4 MiB HFS Standard partition from the forward test
as a 1,024-sector (512 KiB) FileDisk. SHA-256:
`5ad23a7ca66ca587ebe82d33d45902dc8bfffa44c1245141063079640c774c86`.
The file exactly matched the host `resize-hfs` output. The original
8 MiB RDB HDF hash was unchanged; no temporary stage remained. A second
isolated trial requested 128 sectors: Dolly refused before staging,
left neither temporary nor final output, and again did not change the
source HDF. These tests did not boot Mac OS or touch physical media.
Both native directions are now emulator-qualified for this fixture;
the QA build gate stays in place. Next: narrowly scoped Disk Vet
repair on a separate staged image, with independent verification.

## Disk Vet: isolated primary MDB signature repair

On a complete flat HFS Standard image below 2 GiB, **Repair copy** can
restore the primary MDB's two-byte `BD` signature from the alternate
MDB. The other 160 defined bytes normally match exactly. A sole
difference in the Classic System Folder selection is allowed only if both
nonzero selections resolve to distinct directory records in the same
verified catalog. In that case the output preserves the primary choice
and leaves the older alternate untouched. Dolly rechecks the
projected volume's geometry, Catalog, Extents Overflow and allocation
bitmap, including ownership for both forks, before offering the repair.
Competing metadata, additional damage, dirty volumes, HFS Plus/HFSX and
partition maps are not repaired by this path. This is not a rebuild of a
missing MDB. Boot blocks, MDB sector tails and all file content are left
unchanged. The repair writes and verifies a new FileDisk only.

The host command is `repair-hfs-mdb INPUT.hfv NEW_FILE.hfv`; the original
`repair-hfs-free-count` command still handles counters only. Host suite
82/82, image-only suite 7/7, both MC68000 configurations built. WinUAE
AmigaOS 3.2 (DOS 47.30, 8 MiB Fast RAM) verified the native QA GUI on a
1 MiB disposable image: cancel saved nothing, **Write copy** produced
the byte-identical clean reference
(`2e155046921494df9a1d8dff9527c68ef5ca4b8ff89cc10f9592200f7f8d69a4`),
and the source remained unchanged. A second fixture with one additional
disagreement between the MDBs offered no repair and remained unchanged.
No physical-device tests were performed.

## Disk Vet: recovery of a completely erased primary MDB

**Repair copy** can also recover all 162 defined primary MDB bytes from the
alternate when those bytes are entirely zero on a flat HFS Standard
FileDisk below 2 GiB. It does not replace a partly surviving MDB with
competing metadata. The preview must pass the complete supported
allocation audit. It also checks the alternate's volume name against both
root catalog records, root counts and valence, directory and file counts,
the next catalog ID against existing IDs, and that Classic blessing, if
present, resolves to a directory. These checks do not prove the old value
of fields not recorded elsewhere, such as backup dates. The source,
boot blocks, and bytes outside the defined MDB remain unchanged.

Host suite 82/82, image-only suite 7/7, both MC68000 builds passed.
An 8 MiB disk formatted with hfsutils demonstrated why the additional
checks matter: its naturally stale alternate was refused after the
primary was erased. A test copy with synchronized MDBs restored to
the byte-identical reference, and an independent hfsutils mount and
file export recovered the original payload. In WinUAE AmigaOS 3.2,
**Repair copy** produced the same reference SHA-256
`d978d9d278a421897612734293df5356407a880f54e10f581f0d078c4b513f09`.
Cancel produced no output; a backup with a wrong volume name was refused
and left untouched. No physical I/O or Macintosh guest boot was tested
for this repair.

The alternate MDB can retain an earlier Classic System Folder choice.
A host test on an hfsutils image with two directories changed the
selected folder from CNID 16 to 17 in the primary while the alternate
and all sectors except the primary MDB stayed unchanged. Erasing the
primary and repairing the copy restored CNID 16. Catalog and allocation
checks can establish that this directory exists, not that it was the
last-selected startup folder. The CLI and Disk Vet confirmation now
make that limit explicit; neither guesses a new blessing. This test
does not establish which folder a guest boots. A companion hfsutils test
with only the primary signature erased preserved CNID 17 and restored a
byte-identical copy of the newer image; the alternate retained CNID 16.
Regression tests reject a selection pointing to a missing folder or
a file, a cleared selection, and conflicts elsewhere in the MDB.
Host 82/82, image tool 7/7 and both MC68000 builds passed for this
extension. The two directories in the host fixture were not bootable systems.

A separate native end-to-end test used the previously cold-booted 128 MiB
English Mac OS 8.1 volume. On a disposable image the primary retained
its System Folder (CNID 18) but lost the two signature bytes. The
alternate was set to an existing non-system directory (CNID 678).
Disk Vet **Repair copy** under WinUAE / AmigaOS 3.2 saved a new FileDisk
whose SHA-256 matched the expected signature-only patch exactly:
`d01058dab18c5f845366f606765e5b3d9f9fbbd02c737e100abecab8e942d648`.
The source hash was unchanged. A byte-exact boot copy of the output
cold-booted to Finder in ShapeShifter 3.12 as its sole FileDisk, with
no CD, floppy or physical device. That test qualifies signature-only repair, not a volume with two
bootable installations.

The companion cold-boot test used a fresh copy of the same volume, with
all 162 primary MDB bytes erased and the intact alternate still pointing
to CNID 18. Disk Vet **Repair copy** under AmigaOS 3.2 produced exactly
the pre-damage FileDisk (SHA-256
`cb8d99d11d861cac934bc5f6234e67da29ee1c6a9b67a65b9611b2df4a71ba66`);
the damaged input remained unchanged. ShapeShifter 3.12 cold-booted a
byte-exact copy to Mac OS 8.1 Finder from that sole FileDisk, with no
fallback media. This qualifies full primary erasure when the alternate
still has the working blessing; it does not infer a lost newer choice.

## Disk Vet: alternate HFS MDB repair

The existing verified-copy flow can rebuild completely erased alternate
MDB fields from the healthy primary, or restore only the signature of
an otherwise corroborated alternate. The primary, boot blocks, and
bytes outside the defined MDB remain byte-identical. An existing older
System Folder selection in the alternate survives a signature-only
repair when both selections are corroborated by the same catalog.

An erased backup is rebuilt only when the verified HFS allocation area
ends at the expected alternate sector. A padded image does not prove
that location. A partial overwrite, inconsistent primary, dirty volume,
ambiguous catalog, or allocation disagreement still causes refusal.
The desktop `repair-hfs-mdb` command and the experimental native Disk
Vet HFS **Repair copy** use the same read-only projection.
`repair-hfs-free-count` remains counter-only.

### Native FileDisk repair in place

For a flat HFS Standard FileDisk in the experimental native Disk Vet,
the repair method chooser starts on **Repair in place** for writable
images. **Repair to image** remains an explicit choice and is the only
method offered for write-protected input. If exclusive access cannot
be obtained, Disk Vet may offer the copy path, but never chooses it
automatically or switches to it after attempting a write.

Dolly acquires an exclusive lock on the original, reruns the same
plugin checks, and confines writes to the approved primary/alternate
MDB fields. If a handler cannot upgrade its lock, the program
reopens exclusively and verifies the parent, file identity, length,
and both MDB snapshots. Each edit is flushed and read back; a failed
post-write check triggers a verified rollback attempt. The FileDisk
must be detached from ShapeShifter before repair. This is not a
DeviceDisk or whole-disk repair path.

WinUAE on disposable FileDisks confirmed byte-exact reconstruction
of an erased alternate MDB in place and the correction of both
free-block counters without a new file. Cancellation produced no
write; explicit copy and protection fallback left the originals
byte-for-byte unchanged.

## Information: Change System Folder

**Information** shows a read-only **Volume Details** ListView and a
**System Folders** ListView beneath it, split approximately 50/50.
Both use the standard Dolly scroll arrows. The lower list shows catalog
paths and each readable System's Mac OS version in parentheses. The
current folder is shown in bold (GadTools V39+) and preselected when
present. On older GadTools the row has a (Current) prefix. The recessed
panel shows operation status. The layout sizes its rows and controls to
the selected UI font and retains the selection when resized.

The same view opens a flat FileDisk, the selected ShapeShifter RDB
partition (DeviceDisk), or a volume on an Apple Partition Map disk or
image. For more than one Apple_HFS volume Dolly asks which one to
inspect. The RDB, APM and neighboring partitions are not write targets.
Stop ShapeShifter before changing disks it may use. A matching DOS
handler, if present, must pass Inhibit before a device write.

**Bless** is disabled on the current choice and for systems newer than
Mac OS 8.1. It asks for confirmation, then rechecks the selected source,
folder and primary header. No copy is created. Cancel does not write.
The HFS Standard edit is still only four bytes in the primary MDB.
On clean non-journaled HFS Plus/HFSX, including embedded HFS Plus, the
operation sets the three Classic Finder fields and increments
`writeCount` in the primary volume header, per
[Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html).
It does not change the alternate header, the HFS wrapper, OS X
blessing fields, or boot blocks. It neither makes HFS Plus/HFSX bootable
on 68k nor converts the filesystem. The file adapter verifies its
bounded edit; the device adapter verifies the one written sector and
attempts rollback on failure. HFS parsing and write planning reside in
`hfs.plugin`; Dolly supplies the GUI and generic file/device I/O.

Desktop equivalents are `list-hfs-system-folders INPUT.hfv` and
`bless-hfs-system-folder INPUT.hfv CNID`, also for a disk image with
one verified Apple_HFS volume. The host fixtures verify both choices,
the exact bytes modified, refusal on ambiguous maps and dirty or
journaled volumes. They test metadata selection, not cold boot.

WinUAE on AmigaOS 3.2 at 640×256 (Topaz 8) showed both lists with
16×8 scroll arrows. On a disposable FileDisk, cancelling left all
bytes intact; blessing the second folder changed only the primary
MDB blessing field and created no file. A separate WinUAE run on
disposable images verified a DeviceDisk in an RDB partition and a selected
HFSX volume on a two-volume APM disk. Whole-image comparisons confirmed
that only the expected primary header bytes changed and neighboring volumes
and the partition tables were untouched.

## Disk Vet: isolated HFS free-block counter repair

The repair corrects an isolated stale `drFreeBks` in the primary MDB,
the alternate MDB, or both, on a clean flat HFS Standard image. Both MDBs must agree outside that field in
their defined metadata, and the Catalog, Extents Overflow and allocation
bitmap must independently account for both forks and all used blocks.
Competing MDBs, dirty volumes,
shared, free-but-claimed or unclaimed allocations, and invalid or
incomplete tree checks are not repaired. Nothing is rebuilt or freed.

The repair view preserves every source byte except the two MDB counter
fields and refuses if either MDB changes while being read. The host
command `repair-hfs-free-count INPUT.hfv NEW_FILE.hfv` stages a new
file, checks its complete byte readback and audits it before publishing
without replacement. The QA MC68000 GUI offers **Repair copy** after
Disk Vet finds this exact issue. It uses ASL and a separate confirmation,
verifies each write, then reopens and audits the stage before publishing.
There is no in-place action, physical target, APM-embedded repair or HFS
Plus repair. Both MC68000 builds compile; host 78/78; image-only 3/3.

Independent host verification used a 4 MiB HFS volume with a data and
resource fork. The repaired image matched the original clean image byte
for byte. hfsutils mounted the repaired copy read-only and its MacBinary
export of the dual-fork file matched the clean reference. In isolated
WinUAE on AmigaOS 3.2 (DOS 47.30, 8 MiB Fast RAM), Cancel published nothing.
Writing a repaired 512 KiB FileDisk gave SHA-256
`5ad23a7ca66ca587ebe82d33d45902dc8bfffa44c1245141063079640c774c86`,
identical to the clean reference. The damaged source SHA-256 remained
`b6bf5ab604106684541c124f1a5cbe18840b7c3367e26bce3ef1ff73e96f435e`.
The QA executable was
`2cd06b4cf989851df3d0311dafe4bdfdf99a328c5f85348b6824a1c2fcb1f9cc`.
This does not qualify Mac OS boot or physical writes.

## Mac OS Extended compatibility advice before writing an RDB partition

When Restore Image or plain Copy to a validated RDB partition detects
HFS Plus, wrapped HFS Plus, or HFSX, Dolly recommends preparing a new
HFS Standard image if the guest needs Standard. Detection also covers
HFS-family data spans inside a validated Apple Partition Map. Cancel
stops before the overwrite path; Continue as-is does not convert,
remove a wrapper, or change any filesystem. The original size and
overwrite gates still apply. The selected Macintosh layout and its
Extended classification are checked again after confirmation.

This is advice, not a converter. A future conversion must construct a
new HFS Standard image and prove representability before copying any
file. [Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html)
documents the classic 31-character names versus Extended's Unicode
names of up to 255 characters, and the separate fork and metadata
structures. A lossless converter therefore needs verified name encoding
and collision detection, both forks and Finder metadata; it must refuse
features without a lossless equivalent and cannot promise a bootable
result without a guest boot test. Host classification tests and both
MC68000 builds pass. The new advisory itself has not run in WinUAE.

## HFS Plus → HFS Standard conversion research

**Use a new volume, not an in-place conversion or a raw clone.** HFS Plus
and Standard have different catalog/extent records, allocation geometry
and name comparison. The classic wrapper for an embedded Plus volume is
not the volume's Standard equivalent. It may contain its own bootstrap
System/Finder and a different blessing; use only the selected inner
volume as the source of the Classic System Folder. See
[Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html)
and [Inside Macintosh: File Manager](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf).

No complete off-the-shelf reverse converter was identified that meets
these preservation and verification requirements. As host references,
MacBinary export/import transports both forks, file type and creator,
but is not a representation of a full volume. The original hfsutils
author documents [explicit HFS Standard blessing](https://lists.mars.org/hyperkitty/list/hfs-user%40lists.mars.org/1998/9/);
neither that command nor a MacBinary file implements the conversion.

### Proposed Dolly path

ShapeShifter guest scope: Classic Mac OS up to and including 8.1.

1. **Preflight without writing.** Resolve one bounded volume; audit the
   Catalog, Extents Overflow, allocation and attributes and require a
   consistent, clean source. Re-encode names for the target script
   (initially MacRoman), test per-directory collisions using actual
   Classic HFS ordering/collation, and enforce 31 bytes per file/directory
   name (volume name has its own 27-byte limit). Check both forks and
   actual target allocation/metadata capacity. Name encoding must be
   lossless; no silent truncation or replacement. Refuse nonrepresentable
   metadata in strict mode (e.g. HFS+ xattrs, ACLs, hard links and symlinks)
   and report exact paths/reasons. Distinguish unsupported input from a
   damaged volume. Begin with ordinary files/directories on a clean,
   non-journaled flat HFS Plus image; do not silently broaden to HFSX.
2. **Build a new staged FileDisk.** Walk the directory tree, copy both
   forks byte-for-byte, and write mapped metadata (Classic timestamps,
   Finder info including type/creator/flags, lock state and folder
   metadata). Preserve catalog IDs where safe or keep an explicit
   source-to-destination ID map. Do not copy ID-bearing metadata blindly.
   Define an explicit policy for Finder aliases, desktop databases, and
   any records with opaque volume/CNID references; a preserved byte count
   alone does not establish semantic preservation. Do not import old
   dirty/journal bits or allocation records.
3. **Preserve Classic blessing.** Resolve explicit HFS Plus
   finderInfo[3] to a concrete source directory. Use original Mac OS 8.1
   images to validate what an independently corroborated fallback would
   require; the header gate does not substitute finderInfo[0]. Require
   compatible System and Finder payloads for a bootable-mode claim, not
   a match on the name “System Folder”. Do not import a wrapper's
   placeholder. OS X blessing is out of scope. Set the destination folder's CNID in drFndrInfo[0] in
   both Standard MDBs; map other pointers only where their Classic
   semantics are understood. Build suitable Classic startup blocks
   separately if needed for the guest; don't transplant HFS+ boot code.
4. **Verify before publishing.** Reopen the result and independently
   check structure, allocated ranges, tree/path equivalence, complete
   forks and metadata, plus blessing resolved to the correct directory
   from both MDBs. Qualify boot by cold-starting the intended Classic Mac
   OS guest in ShapeShifter. Only then add a separate, explicit restore
   onto the chosen partition using the existing bounded write path.
   Formatting or writing directly to the original source is not needed.

### Host proof of concept (not integrated)

An Apple-derived formatter created a clean 16 MiB HFS+ image. A small
fixture inserted a blessed folder (CNID 80) and a file with 140-byte
data and 145-byte resource forks. The source passed independent
read-only fsck. A scoped fixture extractor read the actual HFS+ catalog
entry and fork extents and exported MacBinary; hfsutils imported it
into a new 8 MiB HFS Standard image. An extra directory intentionally
forced the target folder to use a different CNID (17). The ordinary
hfsutils blessing set the primary MDB only on this sample, so the
experiment explicitly set the alternate MDB blessing as well. The
classic writer emitted nonzero reserved catalog fields on this sample;
the disposable target needed an independent fsck normalization pass.
Afterward both MDBs still pointed to CNID 17 and a read-only fsck and
Dolly's two-fork allocation audit passed. The source hash stayed
unchanged. Export from the final image matched the filename, file
type/creator, Finder flags, creation/modification times and both fork
byte streams. This is a feasibility demonstration, not endorsement
of the tool chain as a production writer.

Not covered: real System/Finder files or guest boot, complete Finder
metadata, name collisions, complex trees/extent overflow, journal
replay, all HFS+ features, native Amiga conversion or physical media.
Dolly currently has no conversion action.

### First Dolly preflight gate: HFS+ headers (read-only)

Host `dolly-image inspect-hfs-plus INPUT.raw [START SECTORS]` (AmigaDOS-style
alias `INSPECTHFSPLUS FROM/A,START/N,SECTORS/N`) checks a selected flat or verified Classic-wrapped
HFS+ v4 range and reports only the explicit Classic System Folder candidate.
It rejects dirty or journaled volumes, ambiguous wrappers, HFSX, range/geometry
mismatches, conflicting copies of layout or Classic blessing, reserved
blessing IDs, and impossible inline metadata fork descriptors. The header IDs are candidates only; the catalog gate below resolves the
explicit Classic ID to a directory, without certifying bootability. There is no native GUI change, HFS+ write or automatic conversion.

The 16 MiB HFS+ spike image passed this gate and reported Classic ID 80.
Its SHA-256 was unchanged. Tests cover a bounded embedded range, truncated
input, ignored OS X and generic boot pointers, a missing Classic blessing
and failure cases, with source bytes checked after every call. Host 78/78,
standalone image tool 3/3, and MC68000 audit library compiled. No guest
runtime test was run for this gate.

### ShapeShifter compatibility before Copy and Restore Image

Before the destination write review for a 512-byte Amiga RDB partition,
inspect recognized Macintosh sources for a Classic System version.
Follow the blessed directory to a unique catalog entry of type `zsys`,
then read version resource `vers` ID 1 from its resource fork. Neither
the image format nor the System Folder name establishes a version.
Report no blessed folder separately from an unverified version in
`dolly-image inspect-mac-system INPUT.raw [START SECTORS]`. Parsing is
bounded and read-only; it supports flat Standard, unjournaled Plus and
Plus inside a Classic wrapper or validated APM map. It does not infer a
version where the folder, catalog or resource fork cannot be verified,
does not support metadata or resource forks requiring extent overflow,
and does not detect OS X installations. On an APM source, a verified
newer version on any scanned partition triggers the warning.

Before proceeding, show all applicable Macintosh compatibility warnings
in a single Dolly **Review warnings** window. The ListView on the left
chooses the details on the right, with one **Continue** or **Cancel** for
the group, even when there is only one item. A verified version newer
than 8.1 adds a `MacOS <version> found` row and
explains that system will not boot in [ShapeShifter](https://shapeshifter.cebix.net/).
An Extended source adds the `HFS+/X Found` row. The conversion choice will be
available only after a converter exists for that source. Changing HFS+
to Standard does not make an OS newer than 8.1 bootable.

When conversion is implemented and verified for the selected source,
replace the HFS+/X warning details with this approved wording:

> Mac OS Extended (HFS+ or HFSX) was found in the source. This filesystem is not bootable on 68k Macintosh. Dolly can clone it to HFS Standard volume. You can also cancel or continue anyway.

Do not display the conversion wording if conversion is unavailable.

Continue does not bypass the ordinary overwrite review. Recheck a known
version and detect newly identified incompatible versions after
confirmation. This is not a guarantee of bootability for a version
within range.

Host regressions cover 7.5.3, the 8.1 boundary, 8.1.1, 8.5, 9.2.2,
conflicting blessing, missing version resource, invalid offset, catalog
loops, wrapped Plus and APM. Independent formatter fixtures with a
synthetic System resource reported 8.5 on both formats and remained
byte-identical. Host suite 79/79, image-only 4/4, normal and QA MC68000
builds compiled. On AmigaOS 3.2 in WinUAE (dos.library 47.30, 8 MiB
Fast), the earlier separate warnings passed Cancel with unchanged
source and destination hashes, and Continue on the version warning
opened the ordinary FileDisk options. The grouped candidate displayed
the Review warnings ListView both for HFS Plus carrying a synthetic
8.5 System resource and for the one-warning Standard fixture. The
show was stopped at the one-warning view on request. The final row
wording is compiled; it was not reloaded into the open demo. No
Mac OS guest was started.

### Second preflight gate: catalog, fork descriptors and Classic folder

Host `dolly-image inspect-hfs-plus-catalog INPUT.raw [START SECTORS]`
first applies the strict HFS+ headers check. It then reads the
bounded catalog leaf chain, pairs items with their catalog threads and
checks unique CNIDs, ancestry, directory child counts and sibling name
collisions in the initial ASCII subset. It checks inline extent
descriptors and reports data and resource-fork sizes separately. The
explicit Classic blessing must resolve to a directory in that catalog,
not just a number within range. The folder name is reported against its
source CNID; no target CNID has been allocated yet.

The first subset accepts at most 1,024 catalog items, with 27-byte
ASCII volume names and 31-byte ASCII file and directory names. It
rejects hard links, non-ASCII names, special file modes and forks that
need overflow extents. It does not certify the B-tree's index/key order,
allocation ownership, file data, attribute preservation, or boot.
No writer or Amiga GUI conversion action is enabled.

A clean independently formatted HFS+ test image reported the two forks
(140 and 145 bytes) and resolved its blessed System Folder as CNID 80.
The source SHA-256 stayed unchanged. Tests also cover a missing or
misdirected blessing, unmatched threads, invalid parent/child counts,
case collisions, the 31-byte limit, unsupported names and forks,
invalid leaf links, and exact embedded bounds. Host 80/80, image-only
5/5, and both MC68000 builds compiled. The new catalog command is a
host tool; WinUAE was not used for this milestone.

### Third preflight gate: allocation ownership and unsupported attributes

Host `dolly-image audit-hfs-plus-ownership INPUT.raw [START SECTORS]`
extends the read-only catalog preflight. It compares all claimed blocks
against the HFS+ bitmap, including the volume-header regions, inline
system forks and both forks of ordinary files. It refuses overlaps,
claimed-but-free blocks, allocated blocks without a supported owner and
inconsistent free-block counts. It checks that Extents Overflow and
Attributes are absent where optional or have an empty B-tree; a
preallocated but empty Attributes file is allowed. A startup file
with content, unsupported catalog flags (including xattrs and ACLs),
or overflow/bad-block records are explicit blockers. The first
ownership bitmap is capped at 512 KiB.

This follows the [Apple volume format](https://developer.apple.com/library/archive/technotes/tn/tn1150.html)
and [catalog flags](https://github.com/apple-oss-distributions/hfs/blob/main/core/hfs_format.h).
Allocation accounting is not a full fsck, a destination capacity plan
or proof that all remaining Finder metadata can be translated. The
next stage still needs a Standard layout and a verified output writer;
no conversion choice is enabled from this audit alone.

Independent Apple-formatter fixtures passed read-only fsck and Dolly's
audit without changing their SHA-256: a populated 4096-byte-block
volume (101 allocated, 3995 free), and an empty 512-byte-block volume
(781 allocated, 31987 free). Negative tests include cross-fork and
cross-file claims, bitmap mismatches, bad counts, nonempty attributes,
ACL flags, bad overflow headers, and a populated startup file. Both
MC68000 builds compile; this is a host preflight, not a WinUAE run.

### Review confirmed omissions before conversion

Keep the strict ownership audit unchanged. The separate read-only
`dolly-image review-hfs-plus-omissions INPUT.raw [START SECTORS]`
can prepare omission rows instead of immediately rejecting every marked
attribute. It checks the Attributes leaf records, their catalog owners
and catalog flags, and completes the allocation audit before returning
any rows. Each row has the full Mac-style source path, CNID, exact
attribute name and stored byte length. The first supported cases are
inline Finder tags, inline Finder comments (not yet mapped to a Classic
desktop database), and ACL metadata. An ACL row must explain that the
converted copy will not enforce those access rules. The source is not
altered.

The conversion UI must show all rows together in **Review warnings**
(even if there is only one), then offer **Omit listed items** or
**Cancel**. Do not select or record consent on opening the list. Consent
is for the exact enumerated items on this source only: revalidate the
source and the list before staging output. It does not acknowledge the
destination overwrite review. No silent omissions; log what was
approved and actually omitted. Do not use the omission action for
overlapping extents, damaged metadata, dangling attribute owners, or a
list that cannot be shown completely. Unknown attributes, compression
metadata, separate Finder information/resource-fork attributes and
extent-stored attributes are not accepted by this first reviewer.
These may need preservation or transformation before being offered.

Tests cover grouped tags/comment/ACL, one or no items, unknown or
payload-related attributes, duplicates, malformed owners and flag
disagreement, and refusal without partial review on a bitmap conflict.
Host 80/80, image tool 5/5, and both MC68000 builds compiled. The UI
conversion action is still disabled; this step only prepares the list.

### Target geometry for the first HFS Standard writer

`dolly-image plan-hfs-standard INPUT.raw [TARGET_SECTORS]` requires the
strict, lossless HFS+ source audit. It does not interpret a loss review
as consent and does not create an output file. The planner charges
rounded allocation for each data and each resource fork separately.
It reserves 512-byte Catalog nodes for both entries and threads,
internal index nodes, an empty Extents Overflow B-tree, the volume
bitmap, boot/MDB sectors and the alternate MDB near the end. The
first layout uses contiguous fork allocations and conservative Catalog
fan-out (up to three records per leaf and ten children per index
node). This fits the longest Classic keys and records from
[Apple's on-disk definitions](https://github.com/apple-oss-distributions/hfs/blob/main/core/hfs_format.h).

The target selects the smallest suitable block size from 512 B through
64 KiB, within the 65,535 allocation-block limit and ShapeShifter's
less-than-2-GiB file limit. The preview distinguishes its structural
minimum from the first writer's conservative 800 KiB FileDisk floor;
the latter is a policy, not a claimed HFS-format minimum. The sample
16 MiB HFS+ image containing both forks produced a 1,600-sector plan:
7 allocated blocks, 1,587 free, a one-sector bitmap and alternate MDB
at sector 1,598. Its source hash did not change. No image or boot
blocks have been generated by this planner.

Tests cover per-fork rounding, minimum-size refusal, bitmap growth
with unavoidable one-sector slack, crossing the 16-bit block boundary,
the upper FileDisk limit, and the maximum current catalog size.
Host 81/81 and standalone image tool 6/6. The writer will need to
implement the planned B-tree layout and independently verify the
result, including Classic Finder metadata and blessing.

### Host-only strict FileDisk writer

`dolly-image convert-hfs-standard FROM NEW_FILE [TARGET_SECTORS]`
creates a new flat HFS Standard FileDisk; the default is the planner's
minimum. It does not open a device, edit the source, replace the
destination, or use omission-review results as consent. Keep the
source offline or otherwise unchanged while converting. The image is
staged beside the destination, verified byte for byte, and reopened for
a Classic Catalog/tree/allocation audit before publication.

This first subset covers clean flat or verified Classic-wrapped HFS+ v4 (not HFSX), verified
ordinary Catalog items with Roman letters, digits, spaces, hyphens,
periods and underscores, and verified
inline source extents. It writes both data and resource forks, Classic
Finder fields, lock flags, catalog IDs, hierarchy, and creation,
modification and backup date fields. The verified Classic blessed
folder ID is mapped into the HFS MDB; OS X blessing and UUIDs are not
used. For the qualified Mac OS 8.1 case, boot blocks can be copied
from the source System resource, not from disk sectors or a bundled
template. HFS+ access/attribute
dates, BSD permissions, alias payloads and unsupported or unreviewed
extended attributes are refused rather than silently discarded.
Classic usability and booting inside a Macintosh guest are separate
tests still to do. Dolly's GUI, physical partition writes and the
approved-omission conversion action are not enabled by this step.

On the host, Apple fsck_hfs 540.1 accepted the converted 16 MiB HFS+
fixture at both 1,600 and 66,000 sectors (512- and 1,024-byte allocation
blocks). Independent hfsutils export of the selected file recovered
the exact 140-byte data fork, 145-byte resource fork, Finder fields and
test dates. Both MDBs recorded Classic System Folder CNID 80. The
HFS+ source hash was unchanged. These are host observations only. A separate
five-file fixture exercised hyphens, periods and underscores across
multiple HFS catalog leaves. Its raw sibling-key order matched a
volume made independently with hfsutils, and hfsutils opened all five
files by lowercase name and returned byte-identical data forks.

### Native module boundary

All Macintosh filesystem engines now build into one candidate
`hfs.plugin`: HFS/HFS+ inspection, Classic system detection, audit,
counter repair, resize views, conversion preview and strict conversion.
See the [operation module contract](OPERATION_PLUGIN_API.md#macintosh-filesystems-one-hfs-module-development).
The existing native HFS operations now use the module for Classic
version checks, Disk Vet audit and separate-copy repair, and resize
in both directions. The operation retains a loaded module until its
read-only view is closed, including on cancellation. Host regression
tests cover that dispatcher lifecycle; native builds do not constitute
WinUAE or physical-hardware verification. The host writer and the
already published Alpha 11 are not changed by this integration.

### Experimental Restore Image conversion

The existing single Warning Review gains a **Convert to HFS** action
only when the strict module can project and audit an HFS Standard
volume of exactly the selected ShapeShifter RDB partition's length.
This is available only in the native HFS QA build. **Continue** retains
the existing raw-restore choices, subject to their own size limits;
**Cancel** does not write. HFSX is not converted. For Classic-wrapped HFS+
the projection reads only the verified embedded volume; outer startup-shim
bytes are never imported. The outer MDB copies, extent and allocation mask
must agree, and the existing inner catalog and fork checks apply.
For Central European names the exact invisible root Finder file
`OpenFolderListDF\r` (type `FOLD`, creator `MACS`, resource fork only) is
preserved; other control characters remain refused. This is not general
HFS wrapper repair or a license to include Apple code.
Optional attributes can be omitted only with explicit approval.
Choosing **Convert** appends the affected items to the open warning list
and selects the first new row. No data or metadata is silently omitted.

After the user chooses conversion, Dolly opens the original FileDisk
exclusively, checks size and anchors, then plans and audits the output
again. The same Warning Review appends the destination warnings and
requires a separate overwrite approval before writing.
The existing destination Inhibit, geometry, RDB and range checks still
apply. Dolly reads the whole projection before writing, verifies the
written batches, then audits the destination HFS while still locked.
It writes only the selected partition, never the RDB. There is no
resume file or generated Macintosh boot code. Mac OS >8.1 warnings
still refer to the unchanged source; conversion cannot make that
system bootable in ShapeShifter.

The host exercises conversion through the real operation dispatcher
and compares its output byte for byte with the image tool at 1,600 and
66,000 sectors. The same test checks refusal of a fixture with extended
attributes. Native compilation does not verify the actual requester,
destination I/O or Macintosh guest boot. Next qualification: supported
and unsupported fixtures in WinUAE, Cancel versus Continue versus
Convert, a mismatched plugin, and image/RDB/neighbor checks.

### Explicit omission review (experimental)

The appended warning rows list every eligible omission with its
owner path, catalog ID, name and byte size. Eligible attributes are
inline Finder tags, Finder comments and ACLs with verified owners.
ACL rows explain that the ACL will not protect the destination.
The review also lists nonzero attribute-modification and last-access
dates on files or folders: [Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html)
marks them as reserved or not maintained by Classic Mac OS. Creation,
content-modification and backup dates are retained under the existing
conversion rules. Owner ID, group ID and ordinary BSD read/write/execute
bits on verified ordinary files and folders can also be omitted after
review: Mac OS 8.1 ignores them, and the Classic lock is preserved.
The source retains those permissions; HFS Standard does not enforce
them. Special mode bits, BSD flags, special files and nonzero special
fields are not eligible for omission.
Choose **Omit listed items** or **Cancel**. This decision does not
approve an overwrite and does not change the source.

The plugin discards its temporary preview before returning the list.
The exclusive-source pass checks the exact reviewed set, owner paths,
names, lengths and SHA-256 digests twice before exposing a view.
Changes or incomplete approval stop the conversion. Compressed data
attributes such as `com.apple.decmpfs`, aliases, unresolved hard links,
payload or Finder-information attributes, and unknown attributes still
block conversion and are never offered for omission. The desktop
command remains strict. Host verification compares approved output to
a strict reference with both data and resource forks, and confirms
that missing/altered approval and compressed payloads are refused.
The native GUI flow remains to be exercised in WinUAE.

### Legacy Classic System Folder blessing

HFS Plus normally records the Classic System Folder in
`finderInfo[3]`. When both copies of this field are zero, Dolly can
recover an older Classic blessing from matching `finderInfo[0]`
values in both headers. The referenced catalog folder must contain a
unique Classic System file with a valid version resource, and neither
header may mark that same folder as the OS X startup directory. The
conversion writes the corroborated CNID into both HFS Standard MDBs.
A failed check leaves the output unblessed; a folder name or generic
startup pointer is not sufficient. The host checks a synthetic Mac OS
8.1 System resource after conversion, not a guest boot.

### Non-ASCII names and Classic encodings (not enabled for writing)

HFS+ name conversion must choose the target Classic encoding explicitly.
[Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html)
describes the source catalog encoding as a hint, not an instruction for
the destination. Apple's
[Central European](https://www.unicode.org/Public/MAPPINGS/VENDORS/APPLE/CENTEURO.TXT)
and [Roman](https://www.unicode.org/Public/MAPPINGS/VENDORS/APPLE/ROMAN.TXT)
tables show why byte copying is unsafe: `0xB8` represents `ł` in
Central European and the n-ary product symbol in Roman. Of the 18
upper/lowercase Polish letters with diacritics, only Ó/ó are in Roman;
Central European covers all 18. Check the encoding against Mac OS 8.1
specifically rather than accepting later mapping revisions unconditionally.

Preflight now distinguishes a required Classic encoding, malformed
UTF-16, forbidden characters, and the 27/31-byte limits on names that
are already single-byte ASCII. It refuses to modify the destination
for those cases. A 32-unit decomposed name can encode into 31 bytes;
the non-ASCII path must check the actual encoded length and
case-insensitive collisions, not the source character count.
Before enabling writes, independently verify/catalog-test the name
ordering and round trip under the intended guest and locale, including
searching leaf and index keys by both cases. Unsupported Unicode is not
silently transliterated, truncated or omitted.

#### Mac OS 8.1 filename test inputs

Generate ten MacBinary II imports (nine Polish case pairs and one ASCII
control) with distinct data payloads and an expected-byte manifest:

```sh
python3 tests/prepare_hfs_classic_name_qa.py prepare ./qa-polish
python3 tests/prepare_hfs_classic_name_qa.py host-check ./qa-polish /path/to/hfsutils/bin
```

The independent hfsutils control imported all ten files under the
original filename bytes and read each payload correctly. Its
alternate-case lookup found the ASCII control only (1/10). It is not
a qualified comparator for Mac OS Central European filename lookup;
that result says nothing about the behavior of Mac OS 8.1.

Use a disposable HFS Standard FileDisk in a Mac OS 8.1 guest with the
intended system locale/language support. Decode the MacBinary files
with a Classic importer that preserves the header name. Verify the
actual on-disk name bytes against the manifest before measuring.
Import the controls into the root of the disposable volume and unmount
it before comparing the resulting FileDisk:

```sh
python3 tests/prepare_hfs_classic_name_qa.py image-check ./qa-polish ./guest-result.hfv
```

This verifier reads the raw HFS catalog leaves and verifies the
original filename bytes and data-fork hashes, reports their physical
catalog order, and lists any case variants stored alongside originals.
It does not use a host case comparator to locate the records. It is
restricted to small, flat Classic test FileDisks with inline extents.
The host control passed across three leaves; wrong data and names,
HFS Plus wrappers and a catalog-leaf cycle were refused without writes.
The Python-only `hfs_classic_name_filedisk_qa` CTest repeats these
assertions on a synthetic fixture; it does not require hfsutils or
count as an emulator test.

In the guest, look up original and alternate-case names using the
File Manager (not Finder's visual sort), verify the matching payload,
and record whether creating a case-only variant is rejected or creates
a separate entry. Use the raw key order and guest lookup results
together before choosing a comparator for Dolly. Do not test on a
physical volume. The guest part remains open.

### Repeatable WinUAE conversion fixtures

Generate a synthetic suite with the host build's `dolly-image`:

```sh
python3 tests/prepare_hfs_shapeshifter_qa.py conversion ./build/dolly-image ./qa-hfs
```

With the QA build and matching `hfs.plugin`, use one fresh copy of
`empty.hdf` per trial. Mount the FileDisk directory read-only in the
emulator, if supported by the test setup. Only select the offline
`HFSTEST` partition (LBA 512–2111); `NEIGHBOR` is a sentinel.
Use separate copies of the correct, missing and stale plugin setups.

| FileDisk / action | Expected post-run verification mode |
| --- | --- |
| strict.hfv / Convert to HFS, then approve overwrite | `converted` |
| review.hfv / Convert, all three omission rows appear in the same list, Omit listed items, then approve overwrite | `converted` |
| review.hfv / Cancel in the omission review | `unchanged` |
| dates.hfv / Convert to HFS, Extra timestamps row, Omit listed items, then approve overwrite | `converted` (same Classic dates as strict.hfv) |
| permissions.hfv / Convert to HFS, BSD permissions row, Omit listed items, then approve overwrite | `converted` (same Classic lock as strict.hfv) |
| review.hfv / Omit listed items, then Cancel overwrite in the same window | `unchanged` |
| review.hfv / Keep HFS+, then approve overwrite | `raw:review.hfv` |
| payload.hfv / no Convert action; refusal identifies compressed data; Cancel | `unchanged` |
| strict.hfv / missing or outdated plugin; refuse before overwrite | `unchanged` |

After each WinUAE session is closed, run
`python3 tests/prepare_hfs_shapeshifter_qa.py verify ./qa-hfs RUN.hdf MODE`.
The verifier compares the exact destination bytes, all source hashes,
and all sectors outside the target, including the RDB and the neighbor.
The conversion oracle comes from the strict host writer on the companion
fixture that has the same forks and Classic metadata but no attributes.
This suite verifies sector contents; it neither checks warning controls
automatically nor establishes guest bootability.

### Polish Mac OS 8.1 filename lookup: guest probe

The installed Polish Mac OS 8.1 (base components only) cold-booted from a
disposable FileDisk in WinUAE/ShapeShifter 3.12 without the installation CD.
Finder also mounted the second, independent `DollyNameQA` FileDisk. These
are startup and mount observations only, not a filename-lookup result.

`tests/build_hfs_classic_name_probe.py build MANIFEST M68K_TOOL_PREFIX OUTPUT`
builds a Classic 68000 application in MacBinary II. Import it in MacBinary
mode onto a fresh copy of the `DollyNameQA` fixture. It opens each exact name
and its alternate-case spelling using the guest File Manager and compares all
31 bytes against the expected sample. It creates a new 44-byte
`Name probe results` file on that fixture only; it refuses to overwrite an
existing result. Decode it with `build_hfs_classic_name_probe.py decode FILE`.
A result from hfsutils or the host-side packing checks is not a guest result.
The initial fixture order was produced by hfsutils; if a native exact lookup
fails, a separately native-created control volume is needed to distinguish
encoding from catalog ordering.

Native observation (WinUAE, 68040, ShapeShifter 3.12, Polish Mac OS 8.1):
the guest probe launched from `DollyNameQA` and wrote a complete `DNQ1`
result to the fixture. Exact-case names opened and matched the expected
31-byte payload in all 10 cases. Only ASCII `QA-A` / `qa-a` worked with
alternate casing; all nine Central European pairs returned `fnfErr` (-43).
The original guest system image retained its original SHA-256. This trial
uses a host-authored HFS Standard catalog, so it does not establish how the
localized File Manager compares names on a guest-authored catalog. Do not
enable non-ASCII conversion output from this evidence alone.

Native control: `build_hfs_classic_name_probe.py build ... --native-create`
starts with only the application on a disposable HFS Standard FileDisk.
Mac OS itself creates all capital spellings, before any lookup. After
both lookup spellings have been tested, it attempts to create each
lowercase spelling without overwriting an existing file. The result is
`DNQ2` (84 bytes).

Under the same Polish Mac OS 8.1 and ShapeShifter 3.12 configuration,
10/10 capital spellings were created and matched their data, 1/10
alternate-case lookups succeeded (ASCII), and all nine Polish
alternate spellings were accepted as separate new entries. ASCII
lowercase creation returned `dupFNErr` (-48). Thus the first result is
not explained by hfsutils catalog order. This validates the tested
pairs only, not a complete Classic HFS comparator and not a
Dolly-generated conversion. Keep the non-ASCII conversion gate closed
until the destination encoding and catalog ordering have emulator
qualification.

Raw order check: an independent HFS Standard image created with hfsutils
3.2.6 contained the same 19 spellings as the guest-authored control (ten
original names and nine accepted lowercase variants). Reading both raw
catalog leaf chains, without an external name comparator, found exactly
the same byte-key order for all 19 names (171 pairwise orderings). The
`compare-order SUITE REFERENCE CANDIDATE` helper rejects unequal name
sets and reports the first ordering difference. This check compares only
the sampled names under a common prefix; it does not qualify ordering
against all supported ASCII characters, prefix/suffix edge cases, or
the Unicode-to-Classic encoder.

Mixed order qualification: `prepare_hfs_classic_name_qa.py prepare DIR
--mixed-order` adds all 40 currently supported ASCII ranks (A–Z, 0–9,
space, hyphen, period, underscore) beside the nine Polish pairs. The
varying character sits inside a name, before an ASCII suffix, so space
is not a trailing-name edge case. The native-create probe now sizes
its result from the manifest, and the decoder accepts `--manifest`.
In the Polish Mac OS 8.1 guest, all 49 exact lookups matched their
payloads, all 40 alternate ASCII lookups matched (and their creation
was rejected as a duplicate), and all nine Polish lowercase lookups
missed before lowercase creation succeeded. The raw leaf order of
all 58 stored keys (1,653 pairwise comparisons over 19 native catalog
leaves) matched an independent hfsutils image using the same bytes.
This establishes a rank order for the tested byte repertoire, not
arbitrary legacy encodings, name lengths/normalization, or a
Dolly-written conversion.

Experimental writer: host QA command `dolly-image
qa-convert-hfs-standard-macce INPUT NEW_FILE [TARGET_SECTORS]` stages a
new FileDisk using the measured Polish Mac OS 8.1 order. It supports
exactly the existing ASCII set plus the 18 Polish letter spellings in
Macintosh Central European, including their canonical decompositions.
It counts encoded bytes, rejects other characters without transliteration
or truncation and refuses Classic ASCII case collisions. This entry
point is explicit, strict and not used by the normal CLI command or
the native GUI. The target Mac must interpret names as Macintosh
Central European. Source text-encoding hints are not a destination
setting. A Dolly-generated image still needs a guest File Manager
checkout before exposing this mode as a supported option.

Dolly-produced FileDisk qualification: `tests/prepare_hfs_macce_conversion_qa.py
OUT DOLLY_IMAGE M68K_TOOL_PREFIX` creates a synthetic HFS+ leaf-chain fixture
with 49 data files and the 68k application, converts to a fresh 2,048-sector
HFS Standard image, and audits allocation and exact bytes. The source copy
is unchanged. Nothing is imported into the destination after conversion.
In WinUAE / ShapeShifter 3.12, Polish Mac OS 8.1 mounted that secondary
FileDisk and ran the converted application's resource fork. It verified
all 49 exact data forks, all 40 ASCII alternate-case lookups succeeded,
and all nine Polish alternate-case lookups returned the expected -43.
This is not a boot test of a converted System Folder, and the explicit
QA entry point is not yet a GUI feature.

Explicit desktop selection: `dolly-image convert-hfs-standard SOURCE
NEW_FILE [TARGET_SECTORS] MACCE` selects the qualified Polish subset
and reports the required destination encoding. Without `MACCE`, the
usual ASCII-only conversion is unchanged. The AmigaDOS-style form is
`CONVERTHFSSTANDARD FROM=... TO=... MACCE`. The current QA alias is
retained for reproducibility. The new selector regenerated the exact
same FileDisk bytes as the image already read in Polish Mac OS 8.1.
When adding it to the native Warning Review, offer it only after
successful read-only preflight, and keep the conversion choice,
any omission consent, and target overwrite separately reviewable.
No implicit selection from HFS+ metadata or the Amiga's locale.

Native QA integration: if the ASCII conversion (including its existing
independent omission-review path) is unavailable, the QA Restore Image
flow can audit a strict Macintosh Central European projection using the
revision 9 HFS plugin. Only after a successful read-only check does the
left-list Warning Review show **Name encoding** and offer
**Convert (Mac CE)**. Continuing without conversion and cancelling stay
available. Selecting conversion reopens the same projection after the
source is locked; the ordinary overwrite review still comes separately.
Mac CE and metadata omissions cannot be combined in this revision.
The host dispatcher result matches the CLI image byte for byte.
On WinUAE AmigaOS 3.2, selecting Mac CE in Warning Review reached a
separate overwrite confirmation. Cancelling there left the whole image
unchanged. Approving wrote and read back 2,048 sectors of the disposable
HFSTEST partition. The complete result matched the reference image with
the CLI output spliced in; the source, RDB and surrounding sectors were
unchanged.

### Classic startup: FileDisk control

Tested cold boot in ShapeShifter 3.12 (68040 in WinUAE) using a disposable
copy of a known-working Polish Mac OS 8.1 HFS Standard FileDisk as its
only disk, with no CD. The unmodified image reached Finder. Zeroing
bytes [0, 1024) left the volume's blessing and every byte after the boot
area unchanged, but two launches did not reach Finder; the repeat showed
the diskette prompt. The original boot area had the `LK` signature and
the names `System` and `Finder`. Restoring only those 1,024 original bytes
made the full image hash match the unmodified control again, and the
restored copy cold-booted to Finder. No original media were written.

This isolates the boot area from the blessing: retaining the Classic
System Folder ID alone is insufficient in this configuration. It does
not qualify arbitrary boot code, HFS+ wrapper boot code, or a Dolly
conversion of a complete OS 8.1 installation. Next, independently
qualify where suitable boot blocks come from and cold-boot a converted
system, with its source and converted image distinct. The conversion
currently creates no boot code and remains a data conversion until
that test passes.

Format references: [Inside Macintosh: Files, File Manager](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf)
and [Apple TN1150, HFS Plus Volume Format](https://developer.apple.com/library/archive/technotes/tn/tn1150.html).

### Boot blocks from the same System file

Read-only comparison of local Polish and English Mac OS 8.1 controls:
each blessed folder contains one System file (Finder type `zsys`) whose
resource fork contains a `boot` resource with ID 1, exactly 1,024 bytes
and starting with `LK`. The English resource exactly matches that
volume's boot blocks. The Polish resource matches all but eight bytes,
all outside the declared length of the Pascal string for the Clipboard
filename. The filename itself is identical. Resources 2, 3, and 22460
are not interchangeable with ID 1.

Starting from the negative Polish HFS Standard control, replacing only
its zeroed boot area with the unmodified Polish `boot` resource ID 1
made the only attached FileDisk cold-boot to Finder in ShapeShifter 3.12
(WinUAE, 68040, no CD). No OS image or Apple boot bytes were transferred
outside the local QA environment. The candidate for conversion is
therefore the matching resource carried by the source System file, not
a shipped template or a donor installation. Still unqualified: bounded
extraction during HFS+ conversion, validation against the projected
Classic names, and a cold boot of a fully converted source. No
generation or bootability promise was added to Dolly in this step.

A verified Classic wrapper from Polish Mac OS 8.1 may carry the legacy
startup CNID only in the primary embedded FinderInfo[0] field. In that
case Dolly accepts the hint only after ownership verification and finding
a unique readable typed System/Finder pair in that directory, including the
qualified 8.1 boot resource. Conflicting nonzero hints and OS X startup
fields do not qualify. The source's outer startup shim remains unused.

The HFS Standard writer now uses that candidate for HFS+ conversion.
It needs exactly one typed Mac OS 8.1 System file and a typed Finder
with representable matching names in the projected blessed folder.
The fork reader locates unique bounded resources and requires a
1,024-byte `boot` ID 1 with the expected Classic boot header, branch
into the block, and System/Finder filenames. It copies only those
source bytes, unchanged, into the new view. An unqualified resource
leaves both sectors zero without blocking data conversion; raw source
boot sectors (including any wrapper code) are not reused. The desktop
command reports whether it emitted the blocks, not whether the image
starts. Host regressions use invented boot bytes only. A complete
HFS+ source containing Mac OS 8.1 still needs end-to-end cold boot.

### Cold boot of a Dolly-converted Mac OS 8.1 startup set

On a disposable 16 MiB HFS+ v4 volume, built a blessed catalog around
the real Polish Mac OS 8.1 System and Finder forks from the local QA
installation, with empty source boot sectors. In AmigaOS 3.2 / WinUAE,
Dolly's Restore Image converted it to the emulated HFSTEST partition
and read back all 32,768 sectors. A separate read verified all four
forks, the Classic blessing and the 1,024-byte System boot resource.
Cold boot got as far as the Finder loader, which reported missing
AppearanceLib. The reduced fixture intentionally lacked Extensions.

Repeated with the original Polish Appearance Extension in its localized
Extensions folder. The source name, including the Polish letter, was
preserved by the explicit Mac CE conversion. Verified both forks of
each of the three files byte for byte, the blessing (CNID 80), and all
1,024 boot bytes against the original System resource. The read-only
HFS+ source, RDB and remaining disk sectors were unchanged. After
extracting exactly the converted partition, without patching it, the
result cold-booted to Polish Finder in ShapeShifter 3.12 (68040 via
WinUAE), as the only FileDisk and with no CD. The desktop volume was
Dolly Boot QA. All Apple executable bytes stayed on the local machine.

This qualifies the startup path of a minimal real Mac OS 8.1 startup
set, not conversion of an entire populated installation. A read-only
inventory of the original Polish installation found 29 names outside
the initial ASCII repertoire and 3 alias files. The full catalog still
needs classification under Mac CE and safe alias handling before
claiming complete installation migration.

### Full English 8.1 baseline and remaining gates

Read-only HFS Standard census of the full English Mac OS 8.1
installation: 1,173 live catalog items including the root (1,011 files,
162 folders including the root). The source hash remained unchanged.
The 1,024-item conversion limit was therefore a separate blocker even
before name or alias checks. The new bounded limit is 1,536 items and
needs at most 1,142 Classic catalog nodes under the current layout,
within the 2,048-bit inline node map. Synthetic conversions with 1,173
and 1,536 items succeeded; 1,537 is refused before output creation.
This is a count/layout test, not migration of the English installation.

106 names are outside Dolly's initial ASCII set, 67 in the System
Folder. Ordinary punctuation includes slash, which is not the Classic
Mac path separator and must remain a literal filename byte. The
additional MacRoman characters observed were Ç's lowercase form,
ñ, degree, registered mark, trademark, florin and em dash. Twelve
names include a literal CR (three in the System Folder); these include
the Finder's `Icon\r` names, which must not be sanitized on disk.
The separate `prepare --roman-english-81` QA corpus samples the 19 extra
characters alongside the 40 existing ranks and two trailing-CR names.
hfsutils stored all 61 exact names and data forks over 20 leaves. Its
raw catalog is a host reference, not a verdict on English Finder
collation or case-equivalence. Native 8.1 lookup/order comes next.

All 16 aliases had a local-looking Classic v2 resource: recorded volume
name and creation date matched, and their target catalog IDs were
present; seven aliases lived under System Folder. Matching IDs do not
prove Alias Manager resolution. Test the aliases against the converted
volume in the guest, keeping volume identity, target IDs and data
intact. Do not silently drop aliases or use the match as authorization
to rewrite an unverified alias. No application, alias, or OS file left
the user's machine for this census.

Native English Mac OS 8.1 verification: the guest created all 61 names
on an otherwise empty HFS Standard secondary FileDisk and read the
expected payload through exact and alternate-case names (61/61 each).
It refused all 61 alternate-case creations as duplicates (-48).
This included both trailing-CR keys and the literal slash and question
mark. Stored leaf order agreed with hfsutils for all 61 keys across
23 native and 20 reference leaves, i.e. 1,830 pair orderings. The
single-byte representatives, in measured order, were:

```text
0D 20 21 22 24 26 27 28 29 2B 2C 2D 2E 2F 30 31 32 33 34 35 36 37 38 39 3F 41 42 43 82 44 45 46 47 48 49 4A 4B 4C 4D 4E 84 4F 50 51 52 53 54 55 56 57 58 59 5A 5F A1 A8 AA C4 D1
```

ASCII lowercase and the tested lowercase ç/ñ fold to their respective
uppercase ranks. Comparing with the resulting weights on the complete
English installation covered all 1,173 live catalog names, with no
missing characters and no discrepancies in 1,014 consecutive sibling
key comparisons across 494 leaves. That qualifies the measured name
set for a separate, explicit MacRoman conversion profile, not a general
MacRoman table, and does not change alias handling or the Mac CE mode.

Dolly now exposes that exact English repertoire as `MACROMAN` for
`dolly-image convert-hfs-standard FROM NEW_FILE [TARGET_SECTORS]`
or `CONVERTHFSSTANDARD FROM=... TO=... MACROMAN`. It preserves literal
slash and CR; other control bytes and colon remain refused. It
recognizes composed and decomposed ç/ñ and their uppercase forms,
checks 27/31-byte limits after encoding, and rejects case-equivalent
siblings. Mac CE stays independent and the two switches are mutually
exclusive. The QA Restore Image flow uses HFS module revision 10
and offers Convert (MacRoman) only after successful projection and
audit; selecting encoding still does not approve target overwrite.
This mode does not accept omission approval or enable alias copying.

The desktop writer's test projection used a synthetic HFS+ source
including the probe's resource fork, plus all 61 names and payloads.
The HFS Standard output matched the independently measured native
leaf order and passed ownership audit; source hash was unchanged.
English Mac OS 8.1 in ShapeShifter mounted the output as a secondary
FileDisk and launched the converted probe. Exact and alternate-case
File Manager reads matched the expected payload 61/61 each (122/122).
The 68000 builds and host module dispatch passed, but the new Amiga
GUI button itself has not yet been driven in WinUAE. A complete
English installation conversion still needs safe alias handling.

### Script selection in the native Warning Review

Uses one Convert action beside the Script: Roman / CE cycle. Both projections
are checked (including allocation); when only one passes, it is selected
and the cycle is disabled. When both pass, the cycle stays editable. HFS
module revision 11 adds an advisory operation using the corroborated Classic
System version region and the matching HFS+ headers' encoding bitmap.
A conflict yields no recommendation and Roman remains the neutral default.
The approved-omissions path still requires its own separate opt-in.
HFS+/X Found is listed first and always explains the 68k boot limit.
When conversion is available, the row says Dolly can convert to HFS
Standard. Otherwise it gives the reason and points to Keep HFS+.
If neither script qualifies, the same row
shows both reasons, or a single shared reason; the cycle and Convert are
disabled. If both scripts reject the file or folder names, the row uses one short
message instead: "Cannot convert to HFS Standard. The filenames use
characters outside of Roman and CE scripts."
Keep HFS+ continues without conversion and still follows the existing raw
FileDisk/disk choices and overwrite review. Reviews without Mac OS Extended
keep the Continue label.

WinUAE 3.2 QA: both scripts selected CE from the HFS+ hint, could switch
to Roman, and the separate write review stated Macintosh Roman. Roman-only
and CE-only inputs locked the cycle; an unrepresentable filename disabled
Convert and a click did not advance. On the final build both refusal
reasons were visible in the initially displayed pane. With raw Continue,
Restore raw reached the separate write review. No trial approved a write;
the test destination hash remained unchanged. Host 82/82, image tool 7/7,
and both 68000 builds passed.

### Classic Finder alias validation for HFS Standard conversion

The full English Mac OS 8.1 control (inspected read-only) contains 16 Classic
version-2 aliases. All agree with the catalog on volume identity, target
CNID, target kind, date, and absolute path. One records a stale relative path: ConvertAICK in the Trash, pointing to
the original in Client Access. On a disposable native HFS Standard clone,
only the four relative-level bytes were set to -1. In WinUAE / ShapeShifter
3.12, English Mac OS 8.1 started without CD and Finder Show Original
selected ConvertAICK in Client Access. This is native behavior on the
clone, not a cold boot of a fully converted HFS+ installation. The source's
resource data was not redistributed.

The conversion writer preserves a qualified same-volume alias fork
byte-for-byte unless it must clear the stale relative hint. It checks the fixed-disk Classic signature, volume name and
date, target and parent IDs, target kind and creation date, file type and
creator, exact projected Classic names, and the folder-name, CNID-path,
and absolute-path entries. If plausible relative levels point to different
ancestors, the projected output sets both levels to -1, but only after all
other locators agree. No bytes in the original are written. Wrong identity,
invalid levels, alias chains, external targets, unknown tags and malformed
resources still refuse conversion. Support for aliases whose records identify
an HFS+ volume is not claimed. A ShapeShifter Alias Manager test on actual
Dolly-converted output is still pending.

Reference material: [Apple Alias Manager](https://developer.apple.com/documentation/coreservices/carbon_core/alias_manager)
and the [mac_alias parser's record layout](https://mac-alias.readthedocs.io/en/stable/alias_fmt/).
The Finder field byte order and path form here were checked against the
Classic guest fixture.

### Full English Mac OS 8.1 conversion and cold boot

The local QA generator (`tests/prepare_hfs_full_install_qa.py`) reads a
private clean Classic FileDisk and writes a synthetic flat HFS+ input with
the same names, CNIDs, file and resource forks, Classic Finder fields,
dates, and blessing. The HFS+ catalog is built for Dolly's independently
validated leaf-chain reader; this is not a third-party HFS+ interoperability
test, and neither image nor any Apple resources belong in the repository.

On AmigaOS 3.2 in WinUAE, the disposable native test program
(`tests/hfs_full_native_qa.c`) used Dolly's MacRoman conversion writer and
ownership audit. The 96,407,552-byte source remained unchanged; all 1,011
files and all 162 folders including root were represented. The output
was 183,045 sectors, with blessing CNID 18, ownership scanned, no issues.
Independent host readback checked all 1,173 items, both forks, and the
first two boot sectors against the full Classic control; the only fork
difference was the four relative-path bytes in one verified Finder alias.
The program needs an explicit `Stack 262144` in the AmigaDOS QA shell; a
first run with the shell's smaller stack hit a Guru before output creation.

A byte-identical copy of that output cold-booted English Mac OS 8.1 to
Finder in ShapeShifter 3.12 with no CD and no secondary FileDisk. Finder
Show Original from the Trash alias selected ConvertAICK in Client Access.
This exercised the native conversion core, not the full Restore Image
GUI write path or a physical partition. The minimum-size target left
2 KiB free after startup; use a larger output for a practical migration.

### Restore Image to a 128 MiB disposable emulated partition

The native WinUAE QA build with the HFS plug-in restored the full English
8.1 fixture through the ordinary Restore Image GUI: source
`full-source-plus.hfv`, target `scsi.device` unit 0, RDB partition
`HFSTEST`, LBA 512–262655. Roman was selected and CE was unavailable.
Convert was followed by the ten-second overwrite confirmation. The
current UI appends that confirmation to the open warning list.
The summary reported 262,144/262,144 sectors and 134,217,728 read-back
verified bytes (6:13 elapsed, 2:44 active). Independent host readback
preserved all 1,173 items and both forks apart from the one already
qualified alias hint. The source, RDB, surrounding ranges and adjacent
`NEIGHBOR` partition were byte-for-byte unchanged. The output partition
SHA-256 was `cb8d99d11d861cac934bc5f6234e67da29ee1c6a9b67a65b9611b2df4a71ba66`.

A verbatim FileDisk extracted from the tested partition cold-booted
English Mac OS 8.1 in ShapeShifter 3.12 without CD; Finder showed 38.6 MiB
free and Show Original selected ConvertAICK in Client Access. This does
not qualify direct ShapeShifter DeviceDisk boot or physical writes.

Follow-up wording regression: a fresh 2,048-sector synthetic target in
WinUAE showed “Dolly will write the converted HFS Standard volume” in
Restore compatibility. After the write and read-back verification the
summary showed “HFS projection bytes validated: 1048576.” Host tests
also check that raw copy and HFS resize retain separate descriptions and
that the labels do not change the restore compatibility decision.

### Direct DeviceDisk cold boot

ShapeShifter 3.12 cold-booted the same English Mac OS 8.1 volume
directly from the HFS partition written by Dolly Restore Image, on a
disposable byte-identical copy of the complete emulated RDB disk.
DeviceDisk 1 was the sole boot medium: `scsi.device`, unit 0, first
sector 512, 262,144 sectors, MaxTransfer `0x1fe00`. Both FileDisks were
empty, SCSI passthrough was disabled and no CD or floppy was attached.
No Apple partition map or Apple_Driver was added for this path.
Finder reached the desktop; Show Original from the Trash alias selected
ConvertAICK in Client Access, with 38.6 MiB free. The untouched retained
restore result still matched the post-restore partition digest above.
This is direct DeviceDisk coverage in WinUAE, not a physical disk test.

### Backup-only HFS free-count repair in Disk Vet

WinUAE / AmigaOS 3.2 qualified a synthetic 1 MiB FileDisk with primary
`drFreeBks=1918`, alternate `drFreeBks=88`, and a verified bitmap count
of 1918. Disk Vet offered Repair copy; cancelling the save requester
created no file. On approval, the new FileDisk was byte-identical to the
clean reference (SHA-256
`2e155046921494df9a1d8dff9527c68ef5ca4b8ff89cc10f9592200f7f8d69a4`).
Only the alternate counter differed from the damaged input. A second
fixture with the same bad alternate counter and another MDB discrepancy
was refused, with Repair copy unavailable. Both source files were
read-only and their hashes remained unchanged.

### Disk Vet on a selected ShapeShifter RDB partition

The native HFS QA build presents the selected RDB extent as a bounded
volume for HFS Standard audit. The plug-in checks the MDBs, allocation
bitmap, B-trees and ownership. The HFS DosType is a detection hint,
not proof of valid HFS Standard metadata. This path does not auto-select
a volume from a whole disk or an APM.

For a selected conventional 512-byte RDB partition tagged `HFS\0`,
Disk Vet offers **Repair in place** first and **Repair to image** as an
explicit alternative. A corroborated MDB repair is required. Keep
ShapeShifter stopped before repairing a DeviceDisk. Dolly rechecks the
RDB and partition bounds, inhibits the exact AmigaDOS volume only if
it is mounted, and compares the original and projected MDB sectors against the audit
before writing. It writes the alternate first if both need correction,
reads each write back, and re-audits allocation ownership. If it cannot
verify the result it attempts to restore the original MDB sectors, but
only if the same extent is still isolated. The optional FileDisk copy
contains only the selected partition and leaves its source unchanged.

In the WinUAE AmigaOS 3.2 QA run, both counters in a disposable 64-sector
partition were corrected from 8 to 49. The whole 8 MiB disk after repair
matched a known-good reference: exactly two bytes changed, one in each
MDB. The RDB, neighbouring partition and data were unchanged. The
explicit copy matched the known-good 32 KiB extent and the complete
source disk remained unchanged. Cancel returned to Disk Vet without
applying the repair. Both MC68000 builds and 82 host tests passed.
A repeat in WinUAE with the new mount guard confirmed that the unmounted
partition still repairs in place and the whole disk matches the reference.
The host AmigaDOS mock covers no registration, an inactive registration
(no Inhibit packet in either case), delayed disappearance, refused
Inhibit without writes, and a volume reappearing before a write. Host
fault injection covers both MDB writes, flush/readback failures, failed
final audit, and rollback that cannot be completed. The verified rollback
cases restore the entire test disk byte for byte. The mounted-volume and
fault cases are not emulator or physical-hardware qualification.

### Disk Vet on a Macintosh disk image with Apple Partition Map

The experimental native Disk Vet validates the map before publishing
any candidates. Only Apple_HFS entries are candidate volumes, including
entries whose filesystem header is missing or damaged; Driver Descriptor,
map, driver and free-space entries are not selectable. More than one
candidate opens the existing Disk Vet ListView picker, with no row
selected initially. Rows show the name, HFS type and size of the
partition's logical data area. For Classic HFS the name comes from
the volume header if readable; otherwise, and for HFS+/HFSX, it falls
back to the APM entry name. A single candidate goes directly to the
audit. HFS+/HFSX are identified, not audited.

The selected data area is a separate, bounded read-only source. The
existing HFS Standard plugin audits it, including MDB damage it can
corroborate. The audit never writes. A separate verified repair may
be offered afterward. This does not change the APM rules used by clone,
conversion or Information.

WinUAE AmigaOS 3.2 QA: a three-volume synthetic image showed all three
choices with names, types and 32 KiB sizes. Cancel returned to Disk Vet
without an audit. The clean Classic volume passed, the volume with a
nonzero logical-data offset and a missing primary MDB was reported
as damaged, and the HFS+ volume reported the diagnostic limit. The
whole image's SHA-256 remained unchanged. Host validation rejected
overlapping entries and logical data outside its partition, kept
damaged candidates in a valid map, and verified the Classic name
overrides the APM label. All 82 host tests and both MC68000 builds passed.

### Repairing a selected HFS volume in an APM disk image

For a corroborated MDB repair, Disk Vet defaults to **Repair in place**
when the image can be opened exclusively and fits signed 32-bit file
offsets. **Repair to image** writes only the selected logical volume to
a new flat FileDisk without the partition map. Neither option rewrites
an APM or changes its boot driver.

Disk Vet rechecks the full APM for overlap, binds the chosen entry to
the same logical offset and length, checks DDR driver extents, and
compares both original and projected MDB sectors with the audit.
Exclusive in-place repair changes only explicitly allowed MDB fields
and verifies the repaired volume through the same file handle. HFS+
and HFSX are not repair targets. This path is for image files;
the corresponding raw-device path is described below.

WinUAE AmigaOS 3.2 QA: repaired entry 3 of a three-volume image with a
nonzero logical-data offset. Only 26 bytes changed, all in sector 75
(the primary MDB of the selected volume). The whole repaired image
matched the reference. The flat FileDisk from **Repair to image**
matched the reference volume and left its source unchanged. The
method dialog could be cancelled before any writes. Host tests
also check refusal for a changed selection, HFS+, and a DDR driver
overlapping the target. All 82 host tests and both MC68000 builds
passed.

### Disk Vet on a selected physical APM device

Disk Vet also accepts a whole 512-byte-sector device as the source for
the Apple partition picker and read-only HFS Standard audit. The
offline device reader is preferred. In the normal guarded path Dolly
inspects the APM before inhibiting anything, then isolates only the
chosen data extent. An unmounted partition needs no Inhibit. Both
paths revalidate the APM selection around the audit. A verified MDB
repair may be offered as a separate step.

WinUAE AmigaOS 3.2 QA: an 8 MiB disk with three Apple_HFS entries was
attached as `scsi.device`, unit 1, and selected via Physical device.
The picker did not pick a row automatically; Cancel returned without an
audit. Entry 2 passed its ownership audit. Entry 3 reported its erased
primary MDB, with the alternate and 49 free blocks independently
corroborated. The complete disk SHA-256 remained unchanged. This test
does not qualify real hardware or an actively mounted APM volume.
Both MC68000 builds and all 82 host tests passed.

The APM picker uses a fixed-width list font and pads both the volume
name and filesystem type so their separators align independently of
the labels. The name column is at least 27 characters (the Classic HFS
MDB name limit) and expands for a longer APM label, up to 32. The
window measures the rows before opening, with Topaz 8 as the list-font
fallback when the configured fixed-width font is too wide.


### Repairing the selected HFS volume on an APM device

For corroborated MDB damage, Disk Vet defaults to **Repair in place**
and offers **Repair to image** as a separate choice. The raw write
target is narrowed from the whole disk to the APM entry's logical
data extent before the first write. The same opened device session
rechecks that extent, driver bounds, overlapping entries and both
MDB snapshots. Raw repair does not write to hybrid maps (suspected
MBR or any RDB result other than a clean not-found); keep ShapeShifter
stopped. An AmigaDOS volume must go offline first if it was mounted.
Each sector write is flushed, read back and followed by a filesystem
audit; rollback is attempted only while the same extent is safe.

WinUAE AmigaOS 3.2 QA: repaired the erased primary MDB in entry 3
of the 8 MiB disk exposed as scsi.device unit 1. The whole-disk
comparison found exactly 26 changed bytes, all in sector 75 of the
selected volume. The whole image matched the reference. The separate
32 KiB FileDisk also matched its reference, and its creation did not
change the source. Both MC68000 builds and all 82 host tests passed.
Real hardware and the hybrid-refusal path were not exercised in WinUAE.

Disk Vet now reports the conservative hybrid-map restriction during
the audit for APM images and devices. The method chooser offers only
**Repair to image** if a hybrid map cannot be ruled out. The in-place
path independently rechecks the restriction after reopening; the
read-only copy path keeps the verified APM volume bounds. A future
refinement can permit in-place repairs when all alternate maps have
been parsed and their protected sectors are proven disjoint.

WinUAE QA with a synthetic APM/MBR hybrid: no in-place choice when
opening either the disk or a separate image file. The disk repair
copy matched the expected 32 KiB volume; both complete source hashes
remained unchanged. This test covered a hybrid MBR, not a hybrid RDB.
Both MC68000 builds and all 82 host tests passed.

The hybrid guard now accepts a simple primary MBR if all entries are
valid, within the device, mutually disjoint, and outside the selected
APM volume. GPT, extended MBR, uncertain RDB or overlapping entries
still allow only a repaired copy. Dolly repeats the check on reopening
and before any rollback to the original. WinUAE verified the positive
path on an emulated 8 MiB disk with a disjoint MBR: only the expected
26 bytes changed. A second image with an overlapping MBR entry offered
only a copy and remained unchanged. Host tests cover touching ranges,
one-sector overlap, invalid flags, malformed descriptors, and GPT/EBR
refusal. All 82 host tests and both MC68000 builds passed.

### Create Image: one Warning Review for Macintosh export

Create Image keeps the same Warning Review after a flat HFS Standard
Keep size / Resize choice or an APM entire-disk / individual-volume
choice. The optional size field is a child requester, not another
Warning Review. The selected choice stays visible before any pending
destination warnings and the final Create image action; no staging
file is opened before that action.

WinUAE AmigaOS 3.2, disposable disk: Keep size followed by Cancel
left the destination empty. Resize from 1,600 to 1,500 sectors created
a 768,000-byte FileDisk matching the host resize reference (SHA-256
`03de3022f32c68ca85a6bb4522dc1c92544104c7e4ae9e219087398bd392c4c8`).
The entire source disk hash was unchanged after shutdown. Host 82/82;
ordinary and QA MC68000 builds passed.

The ordinary MC68000 build at `3bfbe44` was subsequently tested in
WinUAE on an RDB partition containing a synthetic APM disk with three
Macintosh volumes. Both Entire disk and the individually selected
entry continued to Create image in the same Warning Review. Cancel
after selecting Entire disk left neither output nor a staging directory.
The entire 256-sector APM disk matched its source extent (including
its map and tail marker). Selecting APM entry 3 produced exactly the
64-sector data area (APM-relative LBAs 73–136), without the preceding
marker in partition padding at LBA 72 or any neighbouring volumes.
The entire RDB disk remained byte-identical after emulator shutdown.
This test does not qualify Apple driver boot or physical hardware.

### Disk Vet: one Warning Review for HFS repair

Selecting Repair to image keeps the method review open; the ASL save
picker is its child. Dolly adds any partition I/O warnings and then
the verified repair and output path to the same list. No staging output
is opened before Write copy. For a partition repaired in place, any I/O
warning is also attached to the selected method's review without
changing the existing write checks.

WinUAE AmigaOS 3.2, synthetic flat HFS Standard FileDisk with an invalid
alternate MDB signature: Cancel at Write copy left no output or staging
file. Approval produced the exact reference image (SHA-256
`dff2af46e154f48f2b140b73aa00239d9286db331ab18fb85f81a5fedc3a5f1c`)
with the source unchanged. The earlier confirmed method remained
browsable without an enabled action. Both MC68000 builds and 82/82 host
tests passed.

The in-place branch was then tested on two identical synthetic APM
disks in WinUAE AmigaOS 3.2, using the unmodified HFS QA binary. Selecting
Repair in place for entry 3 appended the real destination I/O fallback
warning to the existing review. The previous row was read-only.
Cancel left the complete first disk unchanged. Approval on the second
disk produced the independently prepared whole-disk reference
(SHA-256 `7f95938f348054b817feb8dbab196259c4b92b0f3821c2fe24e1dd30262942ee`):
only 26 bytes in the selected primary MDB at disk LBA 75 changed.
No FileDisk was emitted. This covers unmounted APM in WinUAE, not a
mounted volume or physical hardware.

The complementary no-warning path passed in WinUAE AmigaOS 3.2 on two
identical offline RDB disks with complete partition I/O hints. Cancel
at the method review left the first disk byte-identical. Repair in
place on the second went straight to the result without an additional
pre-write requester. The 8 MiB disk SHA-256 matched the known-good
reference (`c84fee10f3b2193151f09b96f57ee47804afb783288fab18304ba334161a43ad`);
only the two MDB free-block counters changed from 8 to 49. The RDB,
neighbour partition and user data were unchanged. No file was created.

### Select an APM volume for a ShapeShifter partition

FileDisk and DeviceDisk in the published ShapeShifter 3.11 source
present one flat guest volume per configured slot. A complete APM
disk belongs to the separate Direct SCSI path. The earlier 3.12
cold boots in this document exercise flat FileDisk and DeviceDisk,
not attachment of a multi-volume APM image as either of those modes.

Restore Image from a RAW APM image to a selected RDB partition and
sector Copy from a physical APM disk to a selected HFS-tagged RDB
partition now reuse the Disk Vet Macintosh partition ListView.
The source is opened read-only as a selected APM data span. Dolly
revalidates the map and entry after selection and after write approval,
disables oversized or unrecognized volumes without hiding their healthy
neighbors, blocks overlaps with DDR driver spans, and
verifies the write. It never writes the source APM, a driver, or data
outside the selected destination span. There is no implicit resize or
conversion in this path. Whole-disk operations remain separate;
Create Image can still export either the entire disk or a FileDisk.
Restore files for interrupted selected-volume writes are not offered
until their format can preserve and revalidate the APM selection.

Host regression coverage includes a two-volume map, name/offset
revalidation, malformed and overlapping entries, smaller targets,
exact selected-volume bytes and read bounds. The user-facing WinUAE
run (Cancel and exact sector comparison with a neighboring partition)
and the 3.12 two-volume attachment test are separate QA gates.

### Disk Vet: corroborated HFS Standard allocation-bitmap repair

The conservative repair path can mark used blocks incorrectly marked free,
including blocks owned by the Catalog or Extents Overflow file and user
data/resource forks. It requires the complete supported ownership walk
and the strict MDB identity checks. Both clean, unlocked MDBs must agree
byte-for-byte in their defined fields, and their free-block count must
already match the independently projected bitmap. Padding and all unrelated
data are preserved. Dolly refuses orphan allocations, conflicting owners,
uncorroborated counts, and damage spanning multiple bitmap sectors.

Disk Vet exposes this as the same in-place or repaired FileDisk choice
used for MDB repairs. The plugin supplies a checked read-only projection
with a pinned sector preimage. Dolly restricts native writes to the
verified bitmap sector within the selected volume, rechecks the plan,
uses the existing guard and readback/rollback, and scopes APM separately
from its neighboring volumes. The host command is `repair-hfs-mdb`;
`repair-hfs-free-count` still limits edits to the MDB counters.

This is not general catalog or extents-tree reconstruction, nor does it
repair HFS Plus/HFSX. Unsupported overflow chains, malformed tree topology
and missing records remain refusal cases rather than guesses.


### Disk Vet: corroborated HFS Standard B-tree leaf links

Dolly can repair one forward or backward leaf link in the Catalog or
Extents Overflow B-tree. The root index, B-tree header leaf bounds and
all other links must agree on the same ordered leaf list. Each separator
must exactly match its child's first key, ignoring alignment padding.
This is a sufficient repair condition, not a general key-order audit.
Each adjacent
leaf pair must corroborate its relationship in the unaffected direction;
for the ends, the header must name the first and last leaf. All node types,
record boundaries, depths and leaf record counts must agree. Both MDBs
must also agree and the projected volume must pass the strict catalog
identity and fork-ownership audit. The transaction changes only one
four-byte link in a verified inline B-tree extent. No leaf is moved,
re-sorted or created. Broken index paths, ambiguous ownership, a missing
tree, and more than one incorrect link are not accepted.

This closes a recoverable B-tree link case, not general fsck. Remaining
work includes semantic catalog traversal (unique IDs, parents, threads
and script-correct key ordering), an independently proven B-tree node
allocation-map check, overflow/fragmentation support for the B-tree
files themselves, and reconstruction of safe counters or trees from
verified data. Corrupt records or lost fork pointers cannot be guessed.
HFS Plus/HFSX audit/repair is a separate implementation; classic repair
does not apply to a wrapper or an Extended volume.

### Disk Vet: Classic HFS B-tree header node maps

Classic HFS places the first 2,048 node-allocation flags in the
[header node's map record](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=64).
Dolly can set missing in-use bits in one header sector, without
changing free counts or clearing any allocations. Both trees must
have header-only maps, valid complete root traversal and linked
leaves, matching semantic separator keys, and header free-node counts
that agree with the resulting set (including the header itself).
Allocated but unreachable nodes, chained maps, conflicting counts,
multiple affected trees and ambiguous topology are refused. The
read-only projection pins the header-sector preimage before use, then
rechecks both maps and full catalog/fork ownership before offering
repair. The native write guard permits only added bits in the map
record of a verified tree header.

Host tests cover exact repairs in either tree, no-op for a clean map,
orphan refusal, contradictory counters, external map chains,
multiple affected trees, wrong separator and conflicting MDBs. A
converted FileDisk with a single lost catalog-root bit repairs to the
exact pre-damage image. WinUAE execution is a separate QA gate.

### Disk Vet: Classic HFS catalog relationships

After a successful allocation review with no proposed repair, Disk Vet
checks the catalog graph read-only. The host command is
`dolly-image audit-hfs-catalog-graph INPUT.raw [START SECTORS]`.
It reports the first offending CNID for duplicate IDs, missing or
non-directory parents, parent cycles, or missing, orphaned or
inconsistent catalog threads. Directory threads are required; file
threads, when present, must match the file's parent and byte-exact
name. The [Classic HFS catalog record definitions](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=66)
define these IDs and relationships. The graph walk is iterative and
bounded to 8,192 records; dirty volumes or unverifiable trees report
an incomplete check. It does not check script-specific ordering,
rebuild records or modify disk data.

### Disk Vet: one incorrect directory item count

The catalog graph independently counts direct file and directory records
under each directory; thread records are excluded. The optional repair
changes a single two-byte Classic HFS directory count only when both MDBs,
both header-only node maps, complete directory relationships and fork
ownership corroborate it. For the write path, names must be in the
qualified ASCII subset and have no same-parent case-folded duplicates.
Checks of the projected image must pass again before a preview is offered.
A mixed map or count error, unsupported script, or conflicting catalog
record is not repaired by this path. This does not rebuild lost records.
Host tests compare the full repaired output to its undamaged fixture;
emulator qualification remains separate.

### Disk Vet: chained B-tree allocation maps

The verified allocation-map pass also follows continuation map nodes
described in [Inside Macintosh: Files](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=65).
Dolly checks the map record bounds and chain coverage, counts the map
nodes themselves as allocated, corroborates the header free count, and
refuses cycles, missing or surplus links, overlap with live tree nodes,
and unclaimed allocations. It can set missing in-use bits in one sector
of the header or a continuation node. It never reconstructs chain links,
clears allocation bits, or repairs more than one map sector at a time.
The 512-byte node path accepts the Classic 494-byte map record and the
492-byte padded layout; padding is untouched. Host fixtures with 2,051
and 6,004 nodes cover the first and second map continuation, partial
header maps, conflicts, and repeat verification of the full output.
The catalog and extent metadata must still be readable and auditable
within the supported bounds. Native execution remains to be tested.

### Disk Vet: Catalog extents beyond the MDB

The read-only tree, ownership and graph checks can now follow the
Catalog data fork into Extents Overflow records keyed by CNID 4. This
requires an independently readable Extents Overflow tree through its MDB
extents. Each continuation must start at the expected logical block,
stay within the volume, and be disjoint from the other metadata runs;
the ownership pass also rejects overlap with user forks or unused
overflow entries. The Catalog's additional allocation blocks are
included in the audited bitmap and ownership map.

The fragmented fixture places the final Catalog leaf outside the three
MDB runs and verifies the graph and ownership with no writes. Negative
fixtures cover a logical gap, wrong fork, overlapping metadata, shared
user data, and an unused extra entry. This does not bootstrap an Extents
Overflow tree that itself requires overflow mapping, or reconstruct a
lost extent record. The native in-place write guard still does not
write into metadata sectors outside the MDB extents.

### Disk Vet: Classic HFS bad-block reservations

Disk Vet accounts for spared allocation blocks recorded under the
[Classic HFS bad-block file ID](https://developer.apple.com/library/archive/documentation/mac/pdf/Files/File_Manager.pdf#page=72)
without looking for a normal Catalog record or reading those blocks.
The supported representation is a bounded, non-overlapping data-fork
chain starting at logical block zero, with the MDB spared-block flag and
every corresponding on-disk allocation bit already set. Conflicting
flags, missing allocation bits, gaps and overlaps refuse ownership proof
and repair. Other corroborated metadata can be repaired without clearing
any of those reservations. No bad sector is tested, released or remapped
by Dolly. Host fixtures cover valid reservations, independent MDB count
repair, and the refusal paths.

### Disk Vet: qualified HFS catalog key order

Disk Vet additionally checks the linked leaf stream for strictly
increasing catalog keys, including across leaf boundaries, with
index separators corroborated by their children. The optional CLI
`dolly-image audit-hfs-catalog-order INPUT.raw [START SECTORS]`
uses the same check; `audit-hfs-catalog-graph` still checks the
relationships independently. Parent CNIDs compare numerically,
empty thread keys precede named entries, and known ASCII name pairs
use the intersection of the measured Roman and Central European
collations. An exact repeated key is also invalid. Unknown collation
makes the order check incomplete, not evidence of corruption. No
catalog record is rewritten by this check. A directory-count repair
requires this order proof in addition to its prior checks.

### Disk Vet: reconstruct one missing directory thread to a new FileDisk

An existing, unambiguous directory record can supply the CNID, parent
and exact name for its missing thread. Dolly requires a complete ordered
catalog and consistent hierarchy apart from that one thread, agreeing
MDBs, verified ownership and B-tree allocation maps. It inserts only
inside an already verified leaf with room for both the record and slot;
no index separator, allocation bit or link changes. The projection
updates the Catalog header's leaf-record total and pins both original
sectors. The output is verified after reopening before it is published.
This path is copy-only. It refuses root or additional missing threads,
edge insertion, lack of space, unsupported ordering and unrelated
structural damage. It never recovers a missing directory record itself.

Disk Vet can correct one fixed-size Catalog index key in a new FileDisk when its
child is a verified leaf. The leaf chain, ordered catalog, hierarchy,
allocation ownership and both node maps must all corroborate the repair.
Dolly does not rewrite child pointers, resize index records, or attempt
combinations with other tree damage. The original remains untouched.

For a flat FileDisk, the same index repair can also be applied in place when
the index sector lies in an inline Catalog extent. The native writer checks
the exact reviewed sector and write range after locking the file, verifies
the edited bytes and re-runs the audit. The original bytes are restored if
verification fails. FileDisk copy remains available.

Disk Vet applies the same one-sector limit to selected HFS APM and RDB
partitions. A raw device must expose 512-byte sectors and a confirmed,
non-overlapping partition extent; Dolly checks isolation and the current map
before write and checks the map, ownership and Catalog after readback. An
APM image file uses the exclusive FileDisk lock and verified APM bounds.
This does not enable writing an arbitrary Catalog sector or a partition
whose geometry cannot be verified.

Disk Vet can export a verified repaired copy of an explicitly selected
HFS partition (APM or RDB) when the repair cannot be written in place.
For a missing directory thread, Dolly pins the leaf and its Catalog
header; for a single index key outside an inline extent, it pins the
index sector. Dolly rechecks original and projected sector contents
before copying, and audits the staged FileDisk before publishing it.
Neither repair writes to the original partition map, volume or neighbors.

Disk Vet and `dolly-image audit-hfs-extent-index` additionally check Classic
HFS Extents Overflow routing keys and key order, including across leaf
boundaries. Order is by unsigned file ID, fork type, then starting allocation
block, as implemented by [Linux HFS](https://kernel.googlesource.com/pub/scm/linux/kernel/git/sashal/linux-next/%2B/refs/heads/all-next/fs/hfs/extent.c)
and [hfsutils](https://github.com/Distrotech/hfsutils/blob/master/libhfs/record.c).
The check is read-only and does not infer a mapping for an overflow tree
that cannot be addressed wholly through the MDB. A verified-looking
separator is still only a candidate, not an authorized metadata edit.

Disk Vet can now use that candidate to correct exactly one fixed-size Extents
Overflow index key above a corroborated leaf. It requires agreeing clean
MDBs, verified node maps, strictly ordered Catalog and Extents Overflow
trees, and consistent allocation ownership after the projection. It never
rewrites a child pointer or a leaf. Flat FileDisk and selected APM/RDB
partitions can produce a new FileDisk; the original is opened read-only.
Dolly rechecks the reviewed index sector and independently audits the staged
copy before publishing it. Multiple defects, missing evidence, and stale
preimages refuse this repair. In-place write and emulator qualification
remain separate.

Disk Vet can also apply the verified Extents Overflow key repair in place on
a writable FileDisk or on a selected, isolated APM/RDB partition. The
native writer independently bounds the edit to the seven key bytes in one
512-byte index node within the declared inline overflow fork. It rechecks
the exact reviewed sector and MDB before writing, verifies both trees and
allocation ownership after readback, and rolls back on verification failure.
When in-place writing is unavailable, the read-only export remains available.
Host tests exercise the edit bounds, the shared commit helper and rollback,
including preservation of bytes outside the selected partition. Native
runtime verification remains separate.

Disk Vet can correct a single incorrect leaf-record count in the Catalog
or Extents Overflow tree header. Both trees must be completely readable
through the MDB's inline extents. Dolly counts records by walking the
rooted index and cross-checking leaf links independently of the stored
count; it does not scan unattached sectors or recover missing records.
A projected four-byte header change must pass strict Catalog and Extents
Overflow checks, allocation ownership and exact node-map verification.
The copy path audits the staged FileDisk before publishing and leaves
the original untouched. More than one bad count, an empty tree with
contradictory fields, or unrelated metadata damage is refused.

The verified leaf-record counter repair can also run in place on an
exclusively locked FileDisk or on a selected, isolated APM/RDB volume.
Dolly's native writer independently confirms the target is B-tree node
zero in exactly one inline metadata fork and that only that node's
four-byte counter changes. It matches the reviewed sector and MDB before
writing and rechecks both trees, the node maps and allocation ownership
after readback; on verification failure it restores the prior sector.
When it cannot establish a writable scope, repair to a copy remains available.

### Isolated first/last B-tree leaf header repair (Classic HFS)

Correct one endpoint in the Catalog or Extents Overflow header only
when rooted index traversal, key order, both directions of the leaf
chain, and the declared leaf record count agree. The projected edit
must also pass exact node-map and allocation/ownership checks with
unchanged agreeing MDBs. A second damaged field or ambiguous traversal
is not repaired. Disk Vet can apply the four-byte change in place after
proving the inline header sector and obtaining an exclusive file lock
or a qualified selected-partition write lease. Otherwise a verified
new FileDisk is available without changing the source.

### Classic HFS file-ID references

An ordinary Classic HFS file need not have a thread. An existing file
thread must agree with the file record's thread flag, ID, parent and name.
When the flag declares a missing thread and exactly one unambiguous
insertion fits in a verified leaf without changing its separator, Disk
Vet can build a new FileDisk. It preserves the numeric file ID, name,
parent, flags and both forks; the original is not written. The Catalog
header's record count is updated in the copy, then both trees, their
node maps and allocation ownership are rechecked. This does not rebuild
a lost file record or choose between competing references.

Guest verification (not a host result): build
`tests/build_hfs_classic_thread_probe.py build M68K_TOOL_PREFIX OUTPUT` and
import the MacBinary application into a dedicated FileDisk named
`HFSProbeLog`. Mount one disposable, preferably read-only, `Classic`
test FileDisk at a time beside it in Mac OS 8.1. Start the probe from
`HFSProbeLog`. It reads directory CNID 20, independently opens the catalog
entry for `B` by name, and resolves its preexisting file-ID reference 26.
It creates `HFSProbeLog:Thread result` without overwriting an old result
or writing to `Classic`. Do not reuse the writable log FileDisk between
cases. After shutdown extract the result's data fork and run
`tests/build_hfs_classic_thread_probe.py decode FILE file-reference` on
the repaired file reference, or use `no-file-reference` for the
ordinary-file control. Use `missing-directory` only for a negative
directory test on a mounted volume. A failed mount does not prove a
directory or file-ID lookup failed.

Use the `Native*.hfv` fixtures generated by
`tests/prepare_hfs_classic_thread_qa.py` for the guest test. The small
metadata-only unit fixtures deliberately omit unrelated Classic record
details and are not guest mount or boot oracles. Apple fsck_hfs 540.1
read-only accepted both complete Native controls and flagged each injected
fault. Dolly repaired the two thread cases and the first/last Catalog leaf
header cases to their byte-identical complete controls; Apple fsck_hfs
then accepted all four repaired images. hfsutils independently re-exported
140 data bytes and 145 resource bytes with exact contents from the repaired
file-identity fixture. These are host observations, not Mac OS 8.1 results.

The same complete fixture also carries one bad Catalog index key
(`NativeCatalogIndexBad.hfv`). Apple fsck_hfs independently diagnoses
`Invalid index key`; Dolly repairs one sector to the byte-identical
`NativeThreadExpected.hfv`, which Apple fsck_hfs accepts read-only.

Additional full-layout Catalog fixtures cover directory valence, leaf-record
count, both sibling link directions and a cleared bit in the node map.
Apple fsck_hfs independently detects all five corruptions and accepts each
byte-identical repair. The case with both links damaged is deliberately
refused without output or source changes. This does not qualify repair of
arbitrary simultaneous faults or replace a WinUAE run.

A larger complete fixture uses a linked map node at Catalog node 2048.
Apple fsck_hfs reports `Invalid map node` after that node's allocation bit
is cleared. Dolly restores only the bit in the linked map sector; the result
is byte-identical to the independently accepted control. Missing bits in both
the header map and linked map are refused without writes.

Catalog leaf record count and leaf anchor repairs also work in a staged
copy when the Catalog is split across the MDB extents and Extents Overflow.
The latter must pass strict audit without a speculative correction before
its mappings can be used. The existing inline-only native write guard
remains unchanged, so this extension does not enable in-place writes on
those volumes. Independent fsck_hfs and byte comparison cover all three
header fields; the fixture with damage in both trees is refused.

Negative tests point the Catalog continuation at an apparently valid cloned
index node in a free block, the same cloned node in a block also claimed by
a file's data fork, and the wrong logical continuation. Dolly refuses all
three without modifying the source or creating a repaired image. The first
two verify that structural traversal alone cannot authorize a repair.
