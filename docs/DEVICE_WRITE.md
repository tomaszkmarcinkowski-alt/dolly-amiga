# Device writes

**Copy → Sector-to-sector** copies between two whole devices or two
in-range RDB partitions with equal byte lengths and sector sizes.
**Restore Image** writes a RAW/HDF or single-file IFF DOLY image, or a split IFF DOLY set selected through its first part, to a whole
device or in-range RDB partition. Native device I/O requires 512-byte logical sectors and, where reported,
512-byte physical sectors. Dolly rejects conflicting sector-size reports,
512e when identified, and 4Kn. A classic driver that reports 512-byte
addressing without the physical size remains usable. In that case Dolly
cannot verify the physical sector size. Filesystem block size is a
separate setting.
A destination extent ending above 4 GiB requires the opened driver to
advertise both NSD READ64 and WRITE64. Classic AmigaDOS file
positions limit each source file to less than 2 GiB. A split set can
represent a larger decoded extent. See [large image files](LARGE_IMAGE_FILES.md).

Dolly checks device geometry, the RDB extent, DMA settings, and logical
overlap. Whole-device Copy treats both devices as raw sectors. Dolly describes
the destination partition table, if recognized, in the warning review.
Partition-level operations require RDB. Whole-device Restore transfers raw
sectors regardless of the partition-table format. Filesystem-aware copying
is available through Smart Copy for matching OFS/FFS RDB partitions.
Clone and resize supports limited FFS, PFS/3, SFS/0 and SFS/2 layouts. For raw sources, Dolly automatically uses DOS Inhibit on active filesystems within
the selected range, then releases the temporary inhibits on completion,
failure or cancellation. The file volume serving a Restore image stays
available for reading. On the destination unit, every image part must
reside on a verified range separate from the selected destination.
Restore checks the ranges of all source volumes, including volumes
selected as replacements for missing parts. Before taking any
destination entries offline, Dolly rechecks their identities and
extents and compares their handlers against every open image file.
The handler check also works when an image file has no DOS lock.
Copy between separate partitions on the same unit and Restore from a
separate partition on that unit show one same-unit speed warning per
operation, unless it is disabled in Settings. An overlapping or
ambiguous range on the same unit blocks the operation.

On a raw destination, Warning Review identifies recognized volumes and
allows their overwrite confirmation after ten seconds. After the full review
is accepted, Dolly takes DOS filesystems overlapping the destination range
offline. Cancelling the review releases source Inhibit before returning
to the main window. A partition operation leaves independently verified neighboring
partitions available. A whole-disk write or Restore RDB still covers the
entire unit for mount isolation. Unknown DOS ranges are treated as possible
overlaps.
A handler that refuses shutdown or an entry that remains active normally
blocks the write with a diagnostic identifying that stage. An eligible
unformatted destination with a verified partition extent and a registered
handler can stay inhibited for the raw write. After a successful
shutdown reply, Dolly briefly waits for the volume to disappear. A completed unmount persists for the session. The existing
post-copy mount option can mount eligible partitions again.

Dolly holds the appropriate DOS list write locks when removing a stopped
device entry. It never sends a second shutdown request to the saved
handler after successful shutdown. Once the destination is offline,
the driver-wide open count is used as a baseline. An increase or a new
mount stops the write. See the [RemDosEntry autodoc](https://d0.se/autodocs/dos.library/RemDosEntry).

## Confirmation and transfer

Restore compares the image and destination size, object kind,
filesystem IDs and RDB attributes. Metadata warnings, including missing,
damaged or out-of-range RDB, require explicit approval. A size difference
has its own confirmation and lists the image size, destination size and
difference. Dolly writes only the common sector range. A smaller image
leaves the destination tail untouched and may leave extra capacity unusable.
A larger image loses its tail on restore, which may leave data incomplete
and filesystems corrupt or unreadable. Dolly does not resize partition or
filesystem structures. An invalid write range or unreadable extent
blocks the operation. The image file's actual open handle is
used for the volume overlap check. IFF DOLY is recognized by its container
signature. The decoded sector size must match the destination. After the
warning review, Dolly validates the whole image before it writes any image
sectors. The validation pass can be paused or cancelled.

Restore compatibility review can identify HFS Standard, HFS Plus, wrapped
HFS Plus, HFSX and Apple Partition Map media with 512-byte sectors. It
reports structural findings for both endpoints when either is Apple media
and retains the compatibility warning before a raw transfer. The probe
checks metadata and bounds. When restoring a flat FileDisk to an RDB
partition, **Build disk** assembles the Apple layout from a driver template
and requires timed overwrite confirmation. It checks that the complete
image fits before any write. See the [ShapeShifter workflows](SHAPESHIFTER_HFS_RESEARCH.md#import-a-filedisk-on-amigaos).

Copy and Restore collect their warnings after Start. Smart Copy requires verified source isolation before showing the
validated bitmap plan.
The write review uses one window. The left list shows the warnings in order. The right panel shows
details and the action for the current warning. Cancel aborts the whole
operation. The existing-volume warning has a ten-second countdown. After approval, Dolly checks geometry and partition selection again, compares
first- and last-sector CRCs, and checks for a busy target. A qualified
ROM or UAE-IDE `scsi.device`, or an NSD driver advertising both
`CMD_WRITE` and `CMD_UPDATE`, is required. Dolly also checks that
`CMD_UPDATE` succeeds before submitting any write. The offline and
open-count checks detect AmigaDOS registration and unexpected Exec
opens. External access that bypasses those interfaces requires an
offline test setup.

The application processes one bounded, sector-aligned batch per step.
Its DMA buffer uses the applicable RDB settings, defaults and manual
overrides. Batches entirely within the first 4 GiB use `CMD_WRITE`.
Batches crossing or above that boundary use `NSCMD_TD_WRITE64`.
Both are followed by `CMD_UPDATE`. **Verify writes** adds readback through
`CMD_READ` or `NSCMD_TD_READ64` and byte comparison. Destination rechecks
also use the qualified read command. The legacy `scsi.device` version gate
still applies, including the existing UAE-IDE exception and manual override.
TD64 and direct SCSI writes are pending. Progress advances
only after the whole batch succeeds. Pause and Stop take effect
between requests. A failed batch is never retried automatically.

## Interrupted operations

On unexpected I/O failure Dolly reports the first destination LBA of
the failed batch and offers to save an IFF DLRP checkpoint. The
checkpoint records the committed prefix and the range that may have
been modified by the failed write. It can be saved to RAM or a verified
device other than the destination. Stop does not generate a checkpoint.
**Project → Resume operation...** reopens supported sector-copy and Restore
checkpoints. Dolly repeats write preflight, verifies the committed prefix
and the original destination anchors, and rewrites the failed batch with
readback verification. Both single-file and split IFF DOLY inputs are
supported for Restore. See the [DLRP format](DLRP_FORMAT.md).

## Verification

Host tests cover the portable transfer engine, command selection,
short writes, cache flush and readback failures, and Restore
compatibility rules. The native build targets MC68000. Runtime validation includes an AmigaOS boot from a Smart Copy target in
WinUAE. See the [test matrix](TEST_MATRIX.md) for individual cases.


The filesystem mapping is independent of the partition table format.
Geometry and metadata probes used to discover endpoints precede this
mapping. Surface Scan and partition-table backup use the same raw-read
inhibition policy. Restore RDB offers inhibition and unmount before running its
strict offline checks. DOS file operations keep the file's serving filesystem online.

Whole-disk RAW/HDF restore can reproduce an RDB layout that declares
a partition beyond the driver-reported capacity. The overwrite warning shows
the destination capacity discrepancy. The transfer writes only the common
addressable sector range. It preserves the RDB
as stored in the image and does not extend or repair the affected partition.

### Name conflicts after copying

After a whole-disk copy, Dolly can offer new device names for the
destination RDB, starting with `DH0 → DH0_0` and checking subsequent
suffixes against the known DOS names and other registered RDB units.
A whole-disk image restore gets the same offer on a detected conflict.
For full OFS/FFS volumes, including partition copies, Smart Copy, and
image restore, Dolly can offer `Work → Copy_of_Work`. It checks the boot
DosType and the root block type and checksum before offering a relabel.
An unformatted partition has no verified volume name to relabel.

The RDB and volume decisions are independent. Warning Review lists old
and proposed names. Cancel retains the names in that group. Dolly
applies accepted changes while the destination remains offline, and
always verifies the metadata write. Reload the partition table or
reboot before accessing the destination under its new device names.


A destination handler can return DOS error 209 because it lacks
`ACTION_DIE`. After overwrite approval, Dolly can instead inhibit it if
it publishes no DOS volume and its range, block size and DosType match the
selected classic OFS/FFS RDB partition exactly. Whole-disk writes and
Restore RDB require full dismount because they can change the handler's
startup data. During copying and post-copy rename, a changed DOS entry,
handler, extent or newly published volume blocks further writes.
If the operation stops before writing, Dolly releases the inhibition.
After any possible write, the handler stays inhibited unless the user
requests mounting and the copied volume and original registration pass
revalidation. Dolly reports when a reboot is needed to regain access.

The open count covers the entire Exec driver. Dolly allows the
post-isolation baseline and accepts a reduction while the DOS mount
checks still pass. New opens above the reduced count block subsequent
writes.

### Post-copy names and mounting in Alpha 3.6

The post-copy name review now shows all detected name conflicts in one
window. **Rename** stages the selected group and **Keep** retains its
names. Dolly applies approved groups after the whole review succeeds.
**Cancel** discards the staged name changes. The data copy has already
finished at this point.

**Mount destination volumes** appears in the final transfer summary
for eligible volumes. It is off by default on a fresh installation.
**Mount destination volumes by default** in Settings changes the
initial choice. The checkbox applies only after the data and approved name changes
finish. Dolly closes its transfer handles, restores source access,
then rereads the destination geometry, PART descriptor and OFS/FFS
root block. It checks their identity, the partition's automount flag,
and the live DOS namespace. A matching inhibited handler can resume
through `Inhibit(FALSE)` once Dolly has verified the copied volume and
the partition's original registration. Otherwise an unowned range can
receive a new node through MakeDosNode and AddDosNode. Both paths check
that AmigaDOS publishes the expected volume.

Dolly prefers a compatible resident handler for the exact DosType.
For DOS/0 through DOS/3 it can also use a compatible resident OFS/FFS
handler or let AmigaOS select the standard ROM filesystem handler.
Runtime mounting still requires a verified volume within the first
4 GiB and a valid DOS name and range. It skips unformatted volumes,
conflicting names, partitions with automount disabled and ranges with
an unrelated DOS entry. No handler is loaded from the copied disk. Mount
results are reported separately from copying.

The read-only **Clone and resize** growth preview also prepares the new
root block in memory. It preserves existing bitmap pointers, adds new
root-level references where needed and marks the prospective bitmap as
needing validation. For writable filesystem block sizes it also previews the
two boot sectors with the proposed root pointer and preserves the
original checksum validity. When the root moves, the preview follows its
hash chains and checks allocation, parent pointers and header checksums.
It rejects cycles and duplicate references, computes prospective parent
updates in memory and reports the count in Warning Review. No metadata
is written. The preview identifies nonzero bytes after the partition
boot header and reports them in Warning Review. Such bytes may contain
startup code with fixed block addresses. A checksum cannot establish
whether that code will still work after resizing.

For growth that needs more bitmap references, the preview extends the
last existing bitmap extension in memory when present and builds any
new extension blocks. It preserves the preceding chain, fills new page
references and terminates the last extension with a zero link.

The growth preview generates every new bitmap page and updates the
existing boundary page and the page that contains the new root, when
applicable. It reuses a single page buffer and leaves the old root
allocated. Warning Review shows how many pages were built.

The preview counts free bits in each affected bitmap page and checks
the resulting change against the planned allocation for new bitmap
metadata and the relocated root. Warning Review shows the projected
used and free space, including reserved blocks in the used total.

The preview checks the serialized bitmap references in the prospective
root, the last existing extension when changed, and every new extension.
It verifies the page order, unused slots and the next extension links.
Earlier existing extension blocks retain the links validated on read.

For a smaller target, the read-only preview reports the midpoint root
candidate and whether the source bitmap shows it as free or occupied.
It also reports the page and extension counts required to cover the
target. Relocating occupied blocks from outside the target is a separate
step.

The shrink preview builds boundary bitmap pages, reserves the proposed
root and truncates bitmap references in the root and final retained
extension. Occupied source blocks must fit unless the preview replaces
the original root or detaches bitmap metadata that lies outside the
target. The proposed root position must be free, unchanged, or occupied by
detached bitmap metadata. Detached bitmap pages and
extensions are marked free in memory. The old root remains allocated.

When shrinking moves the root, the preview validates its direct
directory entries and computes their new parent references and checksums.
For writable filesystem block sizes it also previews the new root pointer
in the two boot sectors, preserving the original checksum validity.
Warning Review flags possible custom startup data.

Warning Review reports projected used and free space after shrinking.
The preview verifies that the free block count increases by the number
of detached bitmap blocks and decreases by one if the root moves to a free block.
Reserved blocks remain included in the used count.

Warning Review counts detached bitmap blocks beyond the destination
separately from other occupied blocks. Only detached blocks inside the
destination increase its free-block count.


For writable filesystem block sizes, the original root may lie outside the
target. The preview verifies direct root entries and prepares the new
root and boot pointer in memory. It counts only the new root against
the target allocation when the original is outside.

If the proposed root reuses a detached bitmap page or extension, that
block stays allocated and is excluded from the reclaimed block count.

If required bitmap metadata lies beyond the destination, Warning Review
reports separate page and extension counts and the lowest affected
filesystem block relative to the start of the partition.

### Host prototype for FFS clone and resize

`dolly-image resize-ffs` creates a standalone raw partition image from
an extent of a raw disk or partition image. Offsets and lengths are
decimal 512-byte sectors. The first optional argument is the filesystem's
reserved block count (default 2); the second is the filesystem block size
in bytes (default 512). Supported values are 512, 1024, 2048 and 4096.
Supply the actual size from the source volume; both lengths must be whole
filesystem blocks. The named syntax accepts `BLOCKBYTES` without `RESERVED`.

```sh
dolly-image resize-ffs disk.hdf smaller.raw 504 204120 194560
dolly-image resize-ffs disk.hdf larger.raw 504 204120 819200
dolly-image resize-ffs disk.hdf smaller-2k.raw 504 204120 194560 2 2048
```

### Resize a flat PFS/3 image on a desktop host

`dolly-image resize-pfs-flat` creates a separate RAW image and verifies
every output byte by reading it back. The input must be a flat PFS/3
volume with valid stored geometry starting at cylinder 0. Supply the
target size in 512-byte sectors. It must contain whole cylinders in
the stored geometry. Dolly preserves the cylinder size, updates
HighCyl and applies the normal PFS/3 resize checks before creating
the output file.

```sh
dolly-image resize-pfs-flat partition.raw smaller.raw 13104
dolly-image resize-pfs-flat partition.raw --preview 15120
```

`--preview` stages and checks the requested resize in memory. It
reports the old and new sizes, HighCyl, free blocks and bitmap page
counts without creating a file. The same command supports growth
when the allocation bitmap and reserved space can represent it.

The prototype supports DOS/0 through DOS/7 with 512-byte filesystem
blocks and an empty startup payload. It validates the source allocation
and root entries, copies the relevant extent, updates root references
and bitmap metadata, and reopens the result to check its size, root and
free-space count. The original root is freed in the clone when it moves.
A failed run removes the incomplete output. Existing files are protected.

The output is a partition image without an RDB. The desktop writer can
relocate retained bitmap metadata into free blocks in a smaller target.
Layouts that require relocating file blocks remain unsupported.

### Host workflow for an SFS recycle-bin working copy

`dolly-image prepare-sfs-purge` reads an offline raw image and creates
a separate, byte-verified copy of the entire image. It requires a new
output path and verified recycled file data that accounts for the
occupied blocks at or beyond the proposed end root. If the source
already fits or other allocations still block the selected size, the
command leaves no output. The full copy preserves the partition's
absolute position and any RDB. It still contains the recycle bin.

The plan lists each verified recycled file by name with its logical size,
allocated blocks and blocks at or beyond the proposed end root. This
distinguishes the space a file occupies from the space that prevents
the selected shrink. The command prints the list after verifying the
complete plan.

```sh
dolly-image prepare-sfs-purge source.hdf working.hdf 1008 15120 513
```

Use `--flat` to create a smaller working file that contains only
the selected partition. Dolly relocates both SFS roots to byte zero
and verifies the written file. This format is suitable for mounting as
a single-partition image, for example with `diskimage.device`.

```sh
dolly-image prepare-sfs-purge source.hdf working-partition.hdf 1008 15120 513 --flat
```

Mount only the working image with a compatible
handler, empty its `.recycled` directory and take it offline. The
three decimal values are the partition start LBA, original length and
proposed smaller length, all in 512-byte sectors. Use the same values
with either working image format. If the handler refuses to shut down,
stop the guest before opening the working image in Dolly.

```sh
dolly-image check-sfs-purge source.hdf working.hdf 1008 15120 513
```

The check requires clean transaction markers, matching roots and an
empty bin in the working copy. It verifies the exact allocation change
against the source's recycled file extents and compares live extent
records, retained blocks and unrelated directory and object-index
entries. It preserves the live root hash table. A changed administrative
usage map may only release previously audited metadata blocks that
disappeared during the purge. It then stages and verifies the smaller
layout in memory.
For a full working image, it also requires equal raw image lengths and
byte-identical data outside the selected partition. It reports the
first affected LBA and byte offset if the RDB, other partitions or
unused space differs. A flat working file must have exactly the
original partition length and roots relocated to zero. Dolly
compares both roots against the source allowing only the relocation
and the resulting checksums. It reports the blocks freed and the staged size. The
selected extent still needs to match the destination RDB before any
native write. The desktop command leaves both images unchanged.

To export the verified shrink as a flat partition image, supply the
actual destination partition's start LBA as the final argument.
`finish-sfs-purge` stages both SFS roots for that position, creates
a new file and reads it back to compare every byte. The output can be
restored to a partition at that exact LBA with the selected length,
DosType and filesystem block size.

```sh
dolly-image finish-sfs-purge source.hdf working.hdf new-volume.raw 1008 15120 513 16128
```

In Dolly, select the original partition and the smaller RDB destination in
**Clone and resize**. If verified recycled file data accounts for the
blockers, the working-image review offers three choices.

- **Prepare a new working copy** saves the full source partition as a
  flat file and relocates both roots to byte zero. Dolly reads back each
  batch and publishes the new file only after verification. Use Stop to
  cancel and remove the temporary file.
- **Select offline working copy** opens the prepared image after you have
  emptied its bin and taken it offline. The image can contain the full
  original partition at its original LBA or as a flat partition relocated
  to zero.
- **Show analysis** displays the resize limits.
- **Omit recycle-bin files on destination** is offered after Dolly has
  staged and verified direct omission in memory. It empties the bin on
  the smaller clone while preserving the source. The current direct
  path supports up to six levels and 64 nodes per index, at most 256
  extent records, up to 16 linked administrative map blocks with
  32-block records, and an allocated recycle-directory hash table.
  Dolly empties the hash table and retains it and the emptied object
  containers for reuse. It
  packs the live extent records into the existing root and any needed
  child blocks, then returns unused extent nodes to their owning map
  blocks. Dolly requires readback of the written destination in this mode.

Keep it on RAM: or on an identifiable volume that overlaps neither
partition. The native working file must fit within the classic
single-file AmigaDOS limit. Dolly holds an exclusive DOS file lock and checks the
working volume against the isolated source before and after Warning
Review. Dolly reads the working file and writes the destination within
its selected range. Mounting, emptying and taking a working image
offline are manual steps when using the working-file method.
The exclusive-open sequence uses the AmigaDOS V37 lock semantics
described in the [ROM Kernel Reference Manual](https://developer.amigaos3.net/sites/default/files/downloads/2024-10/Amiga_ROM_Kernel_Reference_Manual_DOS.pdf).

### Native Clone and resize prototype

Select two disjoint RDB partitions through Partition or Logical device.
Each logical device must match exactly one in-range RDB partition. Both
partitions must have a matching DosType (DOS/0 through DOS/7, PFS/3, SFS/0
or SFS/2), 512-byte sectors and matching filesystem and reserved block
settings. OFS/FFS supports 512-, 1024-, 2048- and 4096-byte filesystem
blocks and requires zero sector origin and no preallocated end blocks.
With blocks larger than 512 bytes, Dolly checks the entire reserved
area for custom startup data before approving the resize.
Dolly validates the root DirCache chains of DOS/4 and DOS/5 and updates
their parent references when the root moves. For DOS/6 and DOS/7 it
keeps the existing long-name headers and comment blocks and updates the
root allocation count from the resized bitmap. The SFS/0 version 3
and SFS/2 version 4 subsets support 512-, 1024-, 2048- and 4096-byte
filesystem blocks. They can relocate the bitmap into added space on
growth or a free run of blocks in the retained area on shrink. SFS/2
allows at most one preallocated end block. Shrink preserves recycled files. Dolly stops before writing if
live or recycled data crosses the proposed end.
The PFS/3 subset requires two reserved
sectors. The destination partition sets the new size. Dolly confirms the overwrite in Warning Review and uses
the existing Copy mount checks, write and flush logic, and optional
sector read-back verification. It stages the altered metadata in memory
and presents a read-only virtual source to the transfer loop.

After the write, Dolly reads the destination filesystem metadata and
checks the FFS root and allocation totals or compares the audited PFS/3
or SFS metadata with the staged view before offering rename or mount. The
partition table remains in place. Unsupported layouts still have
a read-only analysis where possible. DLRP recovery for resize needs a
persisted resize plan and is not offered by this prototype.

The shrink relocation plan searches the validated source bitmap for
free blocks within the target, in increasing block order. It reserves
the proposed root separately. Warning Review compares the available
placement slots with the number of required bitmap blocks. When the
slots suffice and no other occupied blocks need to move, the preview
pairs bitmap pages and extension blocks with those slots in chain
order. It rebuilds the root references and extension links in memory,
marks the new locations as allocated, checks the changed page checksums
and reconciles the free-block count. The desktop writer applies this
plan to a new image. Native Clone and resize shows the plan before
overwrite approval, then rebuilds it and compares the relocation
fingerprint before the first write. Dolly validates the generated
filesystem view and later checks the written destination metadata.
