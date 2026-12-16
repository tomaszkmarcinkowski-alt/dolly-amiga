# Dolly operations, step by step

This guide covers the native Amiga workflows. The changes specific to the
published Alpha 13 build are listed below. Historical examples may show
older window layouts or labels. See the [release notes](RELEASE_ALPHA13.md)
for qualified configurations and limits.

## Changes in Alpha 13

- **Clone and Resize:** On disposable copies, pick the source and destination
  and review the reported relocation and limits before approving writes.
  The native SFS relocation path requires **512-byte filesystem blocks**.
  Do not treat successful desktop SFS shrink as proof of a native write.
- **Warning Review:** The warning list on the left starts at 25% of the
  available width. Drag the divider to adjust it. Scroll the details on the
  right; action buttons stay at the bottom. A window that cannot fit with
  the chosen font can retry with Topaz/8 without changing preferences.
- **Disk Vet / Unformat:** A metadata backup is optional. Recovery from a
  matching backup is verified to a **new image** on supported flat DOS/0–3
  volumes. It is not a requirement for image-free Unformat.

## Selecting a source and destination

1. Choose an **Operation**. Dolly enables the supported media types under **Source**. Once you choose a source, it enables the corresponding types under **Destination**. The boxes below the buttons show the selected endpoints.
2. **Physical device** selects an entire driver unit. **Partition** selects a range described by the partition table. **Logical device** selects an AmigaDOS device. Dolly reads its driver, unit and range from the DOS configuration. **File** selects a file through the ASL requester.
3. On **Start**, Dolly rechecks the geometry and range required by the operation. For raw I/O, it reads **Mask**, **MaxTransfer** and **BufMemType** from the RDB and applies any manual overrides from **Settings**. When the RDB information is incomplete, Dolly offers safe defaults and gives you the option to stop and review the settings.
4. Legacy `scsi.device` versions have a default addressing limit of 4 GiB, with a qualified UAE-IDE exception for reads. Dolly checks command support for the selected range. The legacy limit override alone cannot enable 64-bit commands. Writes beyond the boundary require NSD READ64 and WRITE64 support.
5. If the RDB declares sectors beyond the capacity reported by the driver, the selector shows the discrepancy. **Allow partitions outside range** lets you choose how supported read operations handle it. Zero-filling preserves the declared length. Partition writes require a destination range within the reported capacity.

## Filesystem isolation

For raw reads (including Surface Scan, Create Image and Copy), Dolly uses
AmigaDOS Inhibit on active source filesystems overlapping the selected
sector range. A refusal or an unverifiable mount state stops the operation.
Dolly monitors the mount state and releases only the inhibits it acquired,
including on Stop, cancellation and errors. A registration that already
has no mounted volume is monitored but is not re-enabled by Dolly.
Unrelated partitions do not need to be inhibited.

File-based operations still need AmigaDOS access to their files: Disk
Vet, RDB Recovery and Undelete do not inhibit the volume carrying an
ADF or HDF. A raw operation is blocked if a required image file or
output drawer lies on a filesystem that would have to be taken offline.
Raw write destinations follow the offline and verification rules below,
not a blanket automatic remount after a partial write.

## Preparing and completing a raw write

**Sector-to-sector**, **Smart Copy**, **Clone and resize** and **Restore Image** share this sequence.

1. Dolly checks the relationship between the source and destination ranges. For image restores, it checks the volumes that contain every image file. A confirmed overlap blocks the operation. It shows a separate warning when it cannot identify the image volume. You can suppress the performance warning for transfers within one unit in **Settings**.
2. Dolly automatically isolates mounted source volumes with `INHIBIT`. It inspects the destination range for existing filesystems.
3. **Warning Review** shows overwrite, size and other compatibility warnings. When Dolly recognizes an existing destination volume, the warning names it, recommends a backup and enables **Proceed** after ten seconds. The final write confirmation also identifies the destination whose data will be overwritten.
4. After the final approval, Dolly isolates DOS filesystems that overlap the destination range. Verified neighboring partitions stay available. Whole-disk writes isolate the entire unit. A changed or busy DOS entry in scope blocks the write. Dolly rechecks the device and partition geometry and compares the first and last sector fingerprints. It records the driver-wide open count and stops further writes if access increases or the mount state changes in the selected ranges.
5. Dolly writes bounded batches and flushes the driver. **Verify writes** adds a readback and byte comparison for each batch. After a successful transfer, Dolly may offer name changes. It releases source inhibits and retries removal of inactive destination entries. The final transfer summary offers to mount eligible destination partitions after verification. The default is configurable in Settings.

See [Device writes](DEVICE_WRITE.md) and [AmigaOS I/O](AMIGA_IO.md) for driver requirements.

An unmounted PFS partition also gets the ten-second overwrite warning
when Dolly recognizes its boot and root sectors. The warning shows the
on-disk PFS/1 or PFS/2 format and the volume label when readable.

Unmounted SFS/0 and SFS/2 destinations get the same timed warning when
Dolly finds a valid start or end root that matches the selected extent.
Dolly reads the root object for the label. An unreadable label leaves
the partition name in the warning. Overwrite review skips the allocation
bitmap and journal.

## Information

1. Choose **Information** with **Physical device** or **Partition**. Dolly inspects the selected unit's partition table and displays its driver, unit, name, geometry, capacity and ATA IDENTIFY data when available.
2. Select a row on the left to view partition details. Clicking a row in the header or details list copies its text to the clipboard. The left list selects the partition.
3. **Backup RDB** opens ASL and copies the validated range from LBA 0 through the reserved RDB area. The button is disabled when Dolly cannot establish a safe range. **Backup MBR** exports the full LBA 0 sector for supported layouts.
4. **Restore RDB** opens a ten-second confirmation. Dolly checks the backup against the destination RDB and qualifies the driver. After final approval, it takes the destination offline automatically, saves a mandatory recovery copy, rechecks the current metadata, writes the changed sectors and verifies the full reserved area. This operation recovers compatible RDB metadata. **Restore MBR** is planned.

For a flat HFS Standard **File**, Information also shows the volume name, format, capacity, free space and System Folders. Each folder shows its Mac OS version. **Bless** updates the selected FileDisk in place after confirmation and verification; it does not create another image.

See [Information](INFORMATION.md).

## Surface Scan

1. Select a device, partition or logical device. The default scan range covers the selected object. Set the first and last LBA or CHS and the retry count to narrow the scan or change how it handles errors.
2. Dolly validates the range and prepares the source. It reads sequential batches. If a batch fails, Dolly reads its sectors individually and applies the selected retry limit.
3. The main window shows progress. **Details** opens Sheep Counter. On its grid, blank space is unprocessed and solid black is complete. A striped tile indicates a retry as soon as one is queued; a hollow outline indicates an unreadable sector. The heading shows how many sectors each tile represents.
4. While the scan runs, **Hide** returns to the main window without stopping it. After the scan, the monitor offers **Close** and disables **Pause**; **Show Log** lists the device, geometry and events with absolute LBA and CHS where CHS can be derived. **Save Log** exports the text through ASL.

See [Surface Scan](SURFACE_SCAN.md).

## Create Image

1. Select a device, partition or logical device. **Destination** opens the ASL save requester. **RAW image** stores sectors in order and can use an extension such as `.raw` or `.hdf`. **IFF DOLY** offers **Not compressed**, **Fast** (PackBits) and **Compact** (LZSS with per-chunk encoding selection).
2. Dolly checks whether the output location conflicts with the source, checks available space, and applies the single-file limit of 2 GiB minus 1 byte. If the image would exceed that limit, it offers to split the image into IFF DOLY parts and reports the planned count. The space warning reports the estimated shortfall. For compressed images, it uses an upper estimate of the required space.
3. Dolly isolates the source, reads batches and writes to a staging location. IFF DOLY stores range metadata and checksums. A split set contains a first file such as `disk.dly`, numbered parts such as `disk.001` and `disk.002`, and set metadata in the parts.
4. If a part fails to write, you can choose another drawer for it. Dolly checks the new destination and retries that part from the beginning. It publishes the finished image after closing the files and refuses to overwrite an existing final file.

See [Create Image](CREATE_IMAGE.md), [large image files](LARGE_IMAGE_FILES.md) and the [IFF DOLY format](IFF_FORMAT.md).

## Restore Image

1. **Source** opens ASL. Dolly recognizes flat RAW/HDF and IFF DOLY images. Choose a whole device or an RDB partition as the destination.
2. For a split set, select the first file. Dolly checks the part list, numbering and set identity. If a part is missing or incorrect, use **Locate files...** to select a replacement from another drawer.
3. Dolly assesses the size, image kind and readable metadata. **Warning Review** explains discrepancies. If you approve a size difference, Dolly writes the common range. A smaller image leaves the end of the destination untouched. A larger image loses its tail during restore, which can leave an incomplete filesystem.
4. Dolly validates the full IFF DOLY image and its checksums before the first destination write. An invalid part stops the operation. Dolly then writes within the approved range and performs optional readback verification.

## Copy

### Sector-to-sector

1. Choose two whole devices or two RDB partitions within the reported capacity. Dolly requires equal lengths, equal sector sizes and separate ranges.
2. Once you approve the warnings, Dolly reads and copies every sector. A whole-disk copy includes the partition table and sectors that the filesystem marks free.

### Convert between image formats (File to File)

In **Copy**, choose **File** as the source in **Sector-to-sector** mode.
Dolly inspects the file rather than trusting its extension. Output is
fixed to the other encoding: a flat RAW/HDF/ADF file becomes an
uncompressed IFF DOLY file; a supported IFF DOLY file or verified set
becomes a flat image. RAW, HDF and ADF labels do not imply different
encodings here: changing only a name or extension does not convert an
image. Dolly preserves the sector data in order; it does not change
partition geometry, filesystem structures, or floppy capacity. Flat files
must be non-empty and contain complete 512-byte sectors.

Choose a new destination file via ASL. The source is opened for reading
only, and Dolly will not overwrite an existing destination. Any IFF
DOLY payload is checked as it is decoded; staged output is read back
before the completed file is published. Stop or an error discards the
staging file rather than offering a resumable checkpoint. Dolly reports
a staging cleanup error if the partial output cannot be removed.

This conversion writes a single destination file smaller than 2 GiB,
including IFF DOLY headers and chunk overhead, to stay within the
classic AmigaDOS file-I/O limit. An IFF DOLY set whose expanded data
does not fit is refused before any destination output is created.
Creating a new multipart set is not part of File-to-File conversion.

### Smart Copy

1. Choose **Partition** or **Logical device** independently for each endpoint. Mixed pairs work in both directions. Dolly resolves each logical device to an RDB partition and checks for overlap, equal lengths, compatible block sizes, matching reserved block counts and matching DosType.
2. Dolly isolates the source, checks the filesystem layout and reads the allocation bitmap. The status and progress bar show bitmap validation. An invalid bitmap or incompatible structure blocks the operation.
3. The plan in **Warning Review** shows allocated blocks including metadata, the size of the data to write, skipped blocks and the number of ranges. After approval, Dolly rechecks the RDB and compares the plan with the current bitmap.
4. Dolly writes allocated and reserved blocks at the same relative positions on the destination. Free blocks retain their previous contents. Optional verification covers the written ranges.
5. For PFS/3, SFS/0 and SFS/2, Dolly always checks the destination's allocation metadata against the approved plan before reporting success.

Smart Copy also supports matched PFS/3 RDB partitions with 512-byte sectors and filesystem blocks, two reserved blocks and a supported PFS/1 root. It validates the reserved bitmap and free counts for both compact and super-index layouts. If the root has an extension, Dolly verifies it and refuses to copy a volume with a postponed operation. Super-index layouts require a root extension and every allocation bitmap page. Compact layouts may omit a page when its range is free and the root's free-block count agrees. Free blocks at the destination retain their contents, including areas the source could use for deleted-file recovery. Use sector-to-sector Copy to preserve the source's free-block contents.

If a PFS/3 volume stores its geometry in the root extension, Dolly checks
it against the selected source RDB and checks that the destination RDB
describes the selected extent. It updates the stored heads, blocks per
track and cylinder bounds in the copy and verifies the root extension
after writing. Dolly stops before writing if it cannot validate either
geometry. This path requires RDB partitions with nonzero LowCyl.

Smart Copy and Clone and resize show a read-only allocation review when
the on-disk root identifies PFS/2. This applies to filesystem blocks of
512, 1024, 2048 or 4096 bytes, including partitions whose RDB DosType is
PFS/3. Dolly opens the review before proposing any destination RDB changes
or preparing a write.
The review identifies the on-disk format and the size of its reserved
metadata blocks. It validates the stored geometry, reserved and data
bitmaps, and the reported free counts. The device sectors are still
512 bytes. [PFS3AIO formatter](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/format.c#L415-L450)

The completion summary offers **Rename** or **Keep** for the PFS/3 label. Dolly revalidates the offline volume and verifies the label sector by reading it back. **Mount destination volumes** uses a resident PFS/3 handler at version 19.2 or newer when RDB automount is enabled and the destination ends within the first 4 GiB. Dolly checks for DOS name conflicts after restoring source access. It estimates the handler's cache and startup memory needs from the destination settings. If free memory falls short, Dolly reports the reason and leaves the copied volume available for mounting after restart.

For SFS/0 version 3, the Smart Copy write prototype requires equal-sized RDB partitions with matching settings, 512-byte sectors and matching 512-, 1024-, 2048- or 4096-byte filesystem blocks. The source must have a valid clean transaction marker. If Dolly reports a pending transaction, mount the source with SmartFilesystem and shut it down cleanly before retrying. When the start LBAs differ, Dolly stages both SFS roots in memory with the destination byte offsets, recalculates their checksums and validates the exact allocation ranges from the staged view before writing.

After SFS/0 Smart Copy, the completion summary offers **Rename** to give the destination a separate label such as `Copy_of_Work`, or **Keep** to preserve the original label. Dolly validates the offline destination before renaming, preserves the root object comment and verifies the updated block by reading it back. The summary also offers **Mount destination volumes** when the destination is verified and RDB automount is enabled. Runtime mounting requires a 68020-class CPU or newer, AmigaOS 3.0 or newer and an already registered SFS/0 handler at version 1.279 or newer. The destination must end within the first 4 GiB. Dolly checks for DOS name conflicts after restoring source access. If a conflict remains or a DOS entry still owns the destination range, Dolly leaves the destination offline and reports the reason.

For SFS/2 version 4, **Smart Copy** writes between equal-sized RDB partitions with matching settings, 512-byte sectors and matching 512-, 1024-, 2048- or 4096-byte filesystem blocks. Dolly checks both roots, their absolute offsets, the SFS/2 checksum, the clean transaction marker, the root directory record and the bitmap free count. With different partition starts, Dolly rewrites both roots for the destination offsets. It reads back and verifies the audited destination metadata after copying, even when optional sector verification is off. A recognized SFS/2 destination gets the timed overwrite warning even if its volume is offline.

The SFS/2 completion review offers **Rename** to apply the proposed `Copy_of_` label or **Keep** to retain the original. Dolly revalidates the offline destination and checks that the proposed label is still available before editing the destination root object. It preserves the root comment, recalculates the SFS/2 checksum and verifies the write by reading the edited block back.

**Mount destination volumes** can mount the verified SFS/2 copy in the same session when RDB automount is enabled. This requires an exact resident SFS/2 registration at version 1.279 or newer, a 68020-class CPU or newer, AmigaOS 3.0 or newer, and a destination within the first 4 GiB. Dolly restores source access before checking for DOS name conflicts and refuses to mount a copy whose device name or volume label is already in use. If a running destination handler refuses to shut down, Smart Copy stops before the first write and requires an offline destination.

**Clone and resize** can grow or shrink an SFS/2 version 4 filesystem. For shrink, Dolly checks whether all live and recycled file blocks fit and reserves space for the end root. See the working-image option below for a shrink blocked by recycled file data.

### Clone and resize

When both resolved partitions have the same size in bytes, Dolly checks
their sector size, filesystem block size, reserved blocks and DosType. If
the combination supports Smart Copy, choose **Smart Copy** to change the
mode while keeping both selections. Press **Start** again to review the
copy or preview. **Cancel** keeps **Clone and resize** selected. The mode
choice happens before source inhibition or destination dismounting.

1. Choose **Partition** or **Logical device** independently for each endpoint. Each logical device must resolve to a single in-range RDB partition. The two partitions must be disjoint and have a matching DosType (DOS/0 through DOS/7, PFS/3, SFS/0 or SFS/2) and matching block and reserved-space settings. All write modes in Clone and resize require 512-byte device sectors. OFS/FFS supports 512-, 1024-, 2048- and 4096-byte filesystem blocks. SFS/0 and SFS/2 support 512-, 1024-, 2048- and 4096-byte blocks. PFS/3 requires 512-byte blocks. PFS/3 requires two reserved sectors. The destination partition size determines the resized filesystem size.
2. Dolly isolates the source and checks the bitmap and root entries. The OFS/FFS write prototype requires an empty startup payload, zero sector origin, no preallocated end blocks on either partition and a layout that keeps files in their existing positions. DOS/4 and DOS/5 clones keep their directory caches. DOS/6 and DOS/7 clones keep their long names and comments. For PFS/3, Dolly stages the resized metadata in memory and checks allocation, reserved space and deleted-file references. For SFS, it checks the clean transaction marker and whether the bitmap can be extended or relocated for the new size.
3. **Warning Review** shows the proposed size and destination overwrite. The FFS plan shows the new root. The PFS/3 and SFS plans show the resulting free space. The PFS/3 plan includes changes to bitmap pages and reserved blocks. After approval Dolly rechecks both RDBs and stages the resized metadata using the rechecked source.
4. Dolly copies the resized filesystem to the destination partition, preserves the RDB and reopens the written metadata for verification. **Verify writes** also compares each written batch. A successful verification allows the name and mount review.
5. Resize recovery via DLRP and native resize testing in WinUAE are pending.

**Cancel** in the write review releases any source Inhibit acquired during
preparation. Dolly starts dismounting the destination after the full review
is accepted. After a confirmed dismount, stopping or a preparation error
can leave the destination offline until remount or reboot. A partially
written destination stays offline.

For an eligible DosType or sectors-per-filesystem-block mismatch, Smart
Copy and Clone and resize open **Destination RDB plan**. The
review shows the current and proposed DosType and block size, the
unchanged destination LBA range and the result of scanning the target
for an exact handler. A checked RDB handler chain does not establish
mount or boot compatibility.

On supported ROM scsi.device targets on a separate unit, **Apply RDB**
becomes available after ten seconds. Back up the destination data first
and save the RDB recovery image on another unit when ASL prompts. Dolly
takes the destination unit offline, verifies the recovery image, applies
the PART change and reads back the reserved RDB. Select the destination
again to start the copy. The previous filesystem can become inaccessible
after applying the change. To reverse it, use **Restore RDB** with the
recovery image before changing other RDB sectors or replacing the old
filesystem data. Configurations outside this write path have the
read-only plan.

The writable review captures the complete reserved RDB before showing
the plan and reads the handler from that snapshot. Dolly compares the
live prefix byte for byte before dismount, before saving the recovery
copy and again before writing the PART. A difference stops the update.

For PFS and SFS layouts outside the write prototype, **Clone and resize** can open a read-only allocation review. The review shows occupied space and occupied blocks beyond the destination size. SFS includes the end root in those counts and identifies a change of absolute position separately. The source supplies the allocation map and the destination supplies its size and position. The preview ends before any destination mount changes or writes.

With matching supported PFS/3 RDB partitions, the **PFS/3 resize limits**
entry also projects the free space and bitmap pages for the selected size.
It checks whether a shrink would cut into occupied blocks or the reserved
area, and whether growth would exceed the root's index capacity or the free
blocks counted in the reserved bitmap. Dolly compares the bitmap count
with the root counter and checks that the bitmap and its indexes are
marked allocated. It follows the anode chains referenced by the deleted-file
directory and reports any references past the new end. A malformed chain,
an incomplete audit, a postponed metadata operation, a sparse bitmap or
insufficient free-space margin is reported as a blocker. The audit checks
sector references, so a deleted-file entry can block the preview even if
its data has already been reused.

When the preflight finds no blockers, Dolly can write the staged PFS/3
volume to the selected destination. It compares the audited metadata on
the destination with the staged view after writing. Dolly keeps the
existing data offsets and applies the size, free-space
and allocation-cursor changes in memory. It allocates new bitmap pages
and indexes from free reserved blocks or removes their pointers and
returns those blocks to the reserved bitmap. Newly exposed sectors read
as zeros and their bits are marked free. The completion summary offers
the same PFS/3 label and runtime mount options as Smart Copy. Dolly
restores source access before checking for destination name conflicts.
Resize keeps the existing compact or super-index mode. Compact layouts
can use up to five bitmap indexes and super-index layouts can use up to
104. The PFS/2 on-disk format remains outside the resize writer's
scope. For stored geometry, the native writer requires two verified
RDB partitions with nonzero starting cylinders. The stored source
geometry must match its RDB, and the destination geometry must describe
the selected byte range. Dolly stages the replacement geometry in the
clone's DosEnvec and requires read-back verification. Warning Review
lists the old and new heads, blocks per track and cylinder range.
If there is no separate timed volume-overwrite warning, the resize
confirmation requires a ten-second countdown. A separate flat
HDF test on PFS3AIO 20.0 restored the stored HighCyl during a zero-LowCyl
mount. PFS3AIO 19.2 required a matching Mountlist in the same setup.
Flat image resizing remains outside the native writer's scope.
[PFS3 on-disk layout](https://github.com/tonioni/pfs3aio/blob/master/pfs3disk.h)

For an SFS/0 volume with version 3 roots and compatible RDB settings,
**Clone and resize** stages both roots for the target's absolute
position, adjusts the bitmap and rechecks the free count. **Warning
Review** shows the old and new bitmap page counts and starting blocks.
Growth extends the bitmap in place when the following blocks are free.
When they are occupied, Dolly can move the entire bitmap to consecutive
blocks in the added area before the new end root. File data keeps its
block positions. Shrink releases surplus pages and requires the discarded
area to be free of file data. SmartFilesystem keeps the extents of files
in its recycle bin allocated. Dolly applies the same boundary check to
those files and shows their count and occupied space in Warning Review. It rejects
inconsistent recycle-bin counters. If the retained pages would
cross the new end root, Dolly searches the source bitmap for enough
consecutive free blocks inside the retained area. If the search fails,
the operation stops at read-only analysis. Both operations require a clean transaction marker
and I/O settings that allow read-back of one filesystem block. Dolly
compares the staged allocation metadata with the destination after
the write. The completion summary offers the same SFS/0 label and
mount options as Smart Copy. If the original label is kept and still
belongs to a mounted volume, Dolly reports the conflict and leaves the
destination offline. A destination that is already mounted must support
handler shutdown. SmartFilesystem 1.279 in the tested AROS m68k setup
returned DOS error 209 for shutdown, so Dolly blocked the write and
reported that the destination has to be offline before retrying.

SFS/2 version 4 resize uses the same bitmap placement rules with the
SFS/2 checksum. Both partitions must use 512-byte sectors and matching
512-, 1024-, 2048- or 4096-byte filesystem blocks, with at most one
preallocated end block per partition. The plan
shows recycled file allocation and preserves both live and recycled
files at their original block positions relative to the partition.
The written metadata is always verified. If the planned boundary would
cut off allocated data, Dolly reports the problem in a read-only review.

For an SFS shrink with recycled files, **Warning Review** reports their
count and allocated size. A successful plan confirms that the target
fits with the bin intact. A blocked plan counts occupied blocks at or
beyond the proposed end root, excluding the old root and bitmap pages
that the plan would release. It shows the upper bound on how many of
those blocks could be recycled file data. For SFS/0 version 3 and SFS/2
version 4, Dolly can follow up to 64 blocks across the root and
recycle-bin directory chains. It audits up to six levels and 64 nodes
in each of the object and extent indexes, with up to 256 extent records.
It validates the links and object references and audits the recycled file extents against
the allocation bitmap and report their verified overlap instead. The
review also shows the minimum block count implied by current placement
and by removing just those file blocks while keeping other allocations
fixed. Both values leave room for the end root and treat bitmap pages
as relocatable. RDB geometry, space for the bitmap and storage changes
made by a purge still need separate checks. Other layouts use the
counter-based estimate.

When the verified recycled file extents are the only blockers,
**Omit recycle-bin files on destination** is available when Dolly can
rebuild and verify the SFS metadata in memory. Dolly clears the recycled
entries and their allocations in the clone, leaves the source unchanged
and verifies the destination writes by reading them back. The direct
option supports up to six levels and 64 nodes in each index and up to
256 extent records. It supports up to 16 linked administrative map
blocks with 32-block records. If the recycle directory has an allocated
hash table, Dolly validates its object chains and clears the buckets in
the clone so the filesystem can reuse the table.

**Prepare a new working copy** exports the selected source partition as a
flat image, with progress, cancellation and readback. **Select offline
working copy** allows an already emptied offline disk or flat image to be
used for the shrink. Dolly compares the selected SFS extent with the
original before showing the destination write review. For the desktop
commands and working image requirements, see [Device writes](DEVICE_WRITE.md#host-workflow-for-an-sfs-recycle-bin-working-copy).

### Name changes after copying or restoring

1. After a whole-disk copy, Dolly can offer to change conflicting RDB device names, for example `DH0 → DH0_0`.
2. For a recognized complete OFS/FFS volume, Dolly can separately offer to change its label, for example `Work → Copy_of_Work`. An unformatted partition can have a device name in the RDB. A volume label requires a valid root block.
3. Each review shows the old and proposed names. Choose **Rename** to approve that group, or **Cancel** to retain the names. Dolly verifies approved changes while the destination is isolated.

## Disk Vet

Disk Vet also offers [Validate OFS/FFS](DISK_VET_VALIDATE_OFS_FFS.md),
a read-only ownership check when the OS validator cannot finish, and
[Unformat OFS/FFS](DISK_VET_UNFORMAT_FFS.md), a reference-assisted
offline action for a narrow class of quick-format cases. Neither action
guesses at metadata that the scan cannot disambiguate.

Select **Disk Vet**, then **Filesystem audit** (the default).
The same Cycle also offers **RDB Recovery** and **Undelete**.

Choose **File** for a RAW/ADF volume or classic RDB HDF. Choose
**Physical device** for a whole unit, **Partition** for one partition,
or **Logical device** for an AmigaDOS device with a verifiable sector range
and filesystem geometry. The audit checks supported OFS/FFS, SFS/0,
SFS/2 and PFS/3 layouts. Whole-device SFS and PFS/3 audits require an
unambiguous RDB. For a directly selected RDB partition or logical device,
Disk Vet checks the selected extent and requires matching filesystem
geometry when the logical device maps to a known RDB partition.
The native reader requires 512-byte sectors. Non-RDB partition selections
without filesystem geometry use the plain OFS/FFS probe.
Filesystem audit itself is read-only and does not mount images.
Repair and Undelete require separate actions.

**Start** opens the Disk Vet window. With a whole disk or an HDF, a single
eligible partition is used automatically; if there are multiple partitions,
choose an eligible entry by RDB number, name, DOS type and size,
then select **Scan**. Unsupported entries are omitted; overlapping extents
in a whole-disk RDB are refused. **Cancel** exits the picker without reading
filesystem blocks. Block numbers are relative to the selected volume.
For direct sources Dolly must isolate overlapping active filesystems before
reading metadata. It releases its inhibits on completion, Stop or failure.
The scan refuses out-of-range partitions rather than reading or padding
them outside the reported disk geometry.

The Disk Vet window shows the source, audit stage,
a resizable chronological log with a vertical scrollbar, and the number
of 512-byte sectors read (including
repeated reads). The recessed progress bar fills behind its centred stage
caption. It shows completed stages, not how much of the disk surface was
scanned. **Hide** (or the window close gadget during an audit) keeps
the audit running and shows stage progress in the main window. **Details**
brings back the same log, size, and scroll position. Use the scrollbar or its
arrows to review earlier messages; it follows new entries when already at
the bottom. **Stop** keeps a partial log and is also available in the main
window when the audit is hidden. Once the audit ends, **Stop** is disabled
and **Hide** becomes **Close**, which dismisses the result.
After completion or cancellation, **Save log...** opens an ASL requester.
For a direct device audit, save in RAM:; for an image audit, use a
different DOS volume. Existing files are not overwritten. The in-memory log retains up to 192 entries and discloses omissions.

### SFS metadata checks (read-only)

For an RDB HDF or a whole device with an unambiguous RDB, the same
partition picker offers SFS/0 v3 and SFS/2 v4 with 512-byte filesystem
blocks and no more than 2,097,152 volume blocks. These variants can
also be audited from a directly selected RDB partition or logical device
with verified geometry, including the volume's absolute disk offset.
Audit reports both
expected root positions separately. Only when the roots agree does it
check the transaction marker, root object and allocation bitmap. Two
plausible but conflicting roots do not authorize a choice. A detached
signature does not replace a failed root. A full directory tree, file
contents and unlinked blocks are not checked by the initial root audit.
See the [repair coverage matrix](DISK_VET_REPAIR_COVERAGE.md) for SFS
repair restrictions. Undelete is not offered for SFS. Plain SFS images without
RDB are not accepted as File sources.

With neither SFS root usable, Disk Vet surveys the whole selected
partition without mounting or writing to it. If a valid root header
instead identifies an unsupported version, Disk Vet does not attempt
the survey. It matches known metadata types to the selected variant's
checksum and each block's recorded position. A root candidate must also
match the RDB geometry. The log shows up to eight sector numbers per
type, totals, and the number of unreadable blocks, if any. Stop keeps
the partial log. After a complete scan, Disk Vet can cross-check the
root directory and reachable ordinary subdirectories against the
root object, a branched object index, each directory's hash chains,
the only complete bitmap found and the clean transaction marker.
It does not descend into the recycle directory or follow aliases.
The link check is bounded to 32 directories including the root,
32 directory blocks, eight levels below the root, 256 entries and
64 object-index blocks across six levels. It reports
either a coherent candidate with unknown freshness or why the links
could not be corroborated. It does not choose between competing
anchors, count unlinked remnants as entries, or treat a checksum or
an allocation bit as proof of ownership. A detached TRST block does
not stop the read-only link check when the expected marker is a clean
TROK with no extra data, all TRST candidates fit the survey limit and
the candidate bitmap marks every one free. The survey stops if the
expected marker is dirty or ambiguous, a TRFA remains unresolved, or a
TRST block is allocated. Disk Vet does not replay the journal.

When a single bounded administrative map (ADMC) chain is consistent
with the allocation bitmap (BTMP), Disk Vet also checks the use of
the linked metadata slots. It can label up to eight initially listed
object-container candidates as possible historical metadata when they
are unlinked and their ADMC slot is free. An occupied but unlinked
slot does not establish ownership. Linked metadata marked free, or
an object-index reference to a listed free container, contradicts the
link check. If the administrative map is absent, invalid or ambiguous,
Disk Vet reports that this additional evidence is unavailable.

After corroborating those directory links, Disk Vet can compare regular
files in the checked tree with one connected extent index (up to 64 BNDC blocks, six levels
and 256 extent records). It checks forward/backward extent links, owner
IDs, block counts and bitmap allocation. It reports competing extent
indexes, conflicting chains, and overlaps with other indexed data,
known metadata or a corroborated administrative region. A missing owner link is inconclusive, not proof that the
blocks are free. This does not check the file contents, prove that a
candidate belongs to the current filesystem, or authorize a repair.

The scan log and **Save Log** include a bounded entry report. Paths
start at the candidate volume root and are only shown when the checked
parent chain gives an unambiguous name. A long path continues on
`[More]` rows; the exported log preserves the full chunks.

- **Linked**: the directory graph agrees; regular files also passed
  the allocation checks. This is not proof of freshness or file content.
- **Links only**: the file's directory links agree but its data allocation
  could not be corroborated by the full check.
- **Conflict**: an explicit allocation or chain contradiction. When
  Dolly identifies the affected entry, the report includes its path.
- **Historical**: a basename from a checksum-valid, unlinked object
  container in a free ADMC slot. For a regular file, a separate line
  compares its recorded starting block with the candidate bitmap and,
  when available, the corroborated extents of directory-linked files.
  A matching object ID cannot establish continuity; a free bit cannot
  establish that old data survived. No parent path or contiguous range
  is inferred from this check.
- **Historical chain**: when a fully read survey cannot establish a live
  extent tree, Dolly may find an independently matching chain in detached
  extent leaves marked free in the administrative map. It requires the
  recorded starting block and owner tag, consistent links in both
  directions and no conflicting or reserved ranges. It reports complete
  metadata coverage, a partial chain stopped at a missing link, or
  rejection. The block count is evidence of recorded ranges, not of
  readable, intact or recoverable file contents.
- **Historical allocation**: a separate count of free, allocated and
  unknown blocks within the accepted ranges only. No missing or rejected
  part is counted. An unreadable bitmap page or exhausted inspection limit
  leaves the relevant count unknown. A free block is not proof of intact
  data; an allocated block does not identify its current owner.
- **Historical owners**: an optional breakdown of allocated blocks
  when one root passes checksum and geometry, its checksum-bad peer
  has matching structure and the independent metadata checks agree.
  Different ID means a different currently linked owner; the same ID
  can have been recycled and never proves continuity. The ownership
  check does not create a repair plan or write to the source.
- **Overlap**: inclusive block numbers relative to the partition start,
  followed by the corroborated current path or owner ID. Adjacent
  blocks are joined only when their verified owner matches. Gaps and
  unverified ownership are not filled. Detail is bounded to 12 ranges
  per historical file and 24 lines overall; any omitted detail is
  flagged without reducing the allocation and ownership totals.

The entry report caps linked/conflicting entries at 24, historical
names at 12 and names/path/evidence rows at 56 lines, with an explicit
omission notice. It prioritizes attributed conflicts. These labels
do not enable file recovery or writes.

### Experimental SFS export

In the Amiga GUI, open the offline RDB image in **Disk Vet**. The
**Export...** button appears after the audit only if there are eligible
SFS files. Rows identify linked candidates and historical records separately.
If independent repair is also available, use
**Actions... → Export...**. Click list rows to select/deselect up to 12
eligible entries, then choose a drawer on a different Amiga volume from
the source image. Keep the image offline: correct metadata cannot prove
the original bytes survived. Dolly checks the
selected partition once before copying, once afterward, and rereads
each payload. Only if the entire selection passes does it rename
the temporary drawer to `Dolly-SFS-nnnn`. The output files retain
`.unverified`; for long or conflicting names Dolly uses unique
short names. The image is never written. Stop discards the provisional
batch and leaves earlier exports untouched. Do not use a drawer still
ending in `.partial`, for example after an unexpected shutdown.

**Host CLI**


Use an **offline regular copy** of an RDB image, not a mounted or
changing image. Choose a new output file on a separate destination
volume. For example, to export the historical entry `Two` from the
log row `Block 10: SFS [Historical] Two` on RDB partition number 2:

```text
dolly-vet FROM=offline.hdf SFSEXPORT PARTITION=2 CONTAINER=10 NAME=Two TO=/recovery/Two.unverified
```

Use the exact basename, not its inferred parent path. A historical
record requires a complete chain with every block marked free. When
both SFS/0 or SFS/2 roots are unusable on an offline 512-byte-block
RDB image, a linked regular file can instead qualify with a unique
directory tree, corroborated administrative map and bitmap, a clean
transaction marker and a complete non-overlapping allocated extent
chain whose owner matches the file. No roots are rebuilt. A conflict
or an incomplete read withholds export. Dolly stages the bytes to a new
sibling `.partial` file, compares two surveys of the source and rereads
the file ranges before publishing. The destination is never
overwritten. A file left with a `.partial` suffix after an interrupted
process is not an export. On POSIX, the destination filesystem must
allow hard links for no-overwrite publication; on Windows, publication
uses a no-overwrite move. CRC is only a change-detection check.
The `.unverified` suffix is mandatory: the result contains the bytes
that are there now, not a guarantee of recovered original contents.
The host CLI and Disk Vet use the same export checks.

### Repair to a new image (experimental)

This also works from supported **Physical device**, **Partition** and
**Logical device** sources. For an RDB-backed volume the new HDF is a
copy of the whole backing disk, including the original RDB and other
partitions; only the selected filesystem's verified repair sectors
are changed. Dolly asks before isolating the whole disk when entered
from an active partition or logical device. Save to a volume on another
physical device or to RAM: if it has enough space. If the destination
cannot be identified as separate, the copy is refused. The source is
never written, and a fresh comparison verifies all bytes of the copy
using the reviewed changes. A directly selected plain OFS/FFS volume
with two reserved blocks can instead produce a raw volume image.

After a File audit reports findings, **Repair...** checks whether the
selected OFS/FFS volume qualifies for a root-block checksum correction.
It only proposes the correction if an audit of the proposed sector
completes without any additional finding or unsupported check. The
requester names the sector, source and new image. On approval, Dolly
writes a new staged image, verifies its bytes, and audits the repaired
volume again before publishing it. Cancel, Stop, an existing destination
or failed verification do not overwrite a file.

This operation supports flat images with 512-byte sectors below 2 GiB.
Disconnect a writable image from any mounted emulator or other writer
before opening it. The original image is never overwritten. Direct
device writes use a separate procedure below. A completed audit validates
the metadata it checks, not file contents.

### Rebuild one SFS root in a new HDF (experimental)

An SFS/0 v3 or SFS/2 v4 RDB source with 512-byte blocks may offer
**Repair...** when exactly one root has an invalid
checksum. Dolly requires the other root and independently derived RDB
geometry to agree. Non-derivable contents must match, except for each
root's own sequence field, which is not rewritten. Dolly rechecks the
clean transaction marker, root object, allocation bitmap and the
administrative, extent and object index anchors. Ambiguity, pending
transactions, unreadable blocks and missing or invalid metadata refuse
the proposal.

The final confirmation names the absolute image sector. Only that sector
may change in the new verified image; the original and existing files
are not overwritten. This does not rebuild a missing tree, recover
files or replay transactions. In-place repair has separate offline-only rules.

### Rebuild the allocation bitmap in a new image (experimental)

In **File** mode, **Repair...** can also rebuild a recognizably damaged
bitmap on OFS/FFS (DOS/0 through /7) with 512-byte blocks and
up to 25 bitmap pages named directly in the root. It does not repair
bitmap extension chains, directory-cache or long-name metadata itself,
damaged directory topology, or unsupported links. It first traverses the file
and directory structure independently of the faulty bitmap; OFS data
headers and the data chain must also be consistent. It only proposes a
rebuild if the root marks the map invalid, a page checksum fails, or a
reachable block is marked free. Unreferenced allocations alone do not
trigger an automatic rebuild.

The warning lists how many sectors and allocation bits would change.
On DOS/0 and DOS/1, blocks without a reachable owner can become free. On
DOS/2 (international OFS), DOS/3 (international FFS), DOS/4 and /5
(directory cache), and DOS/6 and /7 (long names), repair marks verified live blocks as allocated and preserves all other
allocation bits; it does not recover free space. In those variants the
audit also requires supported metadata to be consistent (including cache
chains or comment blocks when present). Blocks without a reachable owner may still
contain recoverable deleted data, so keep the original read-only.
Dolly saves to a new file, then verifies it with an audit and a fresh
comparison of the allocation map to the reachable blocks. Keep the
test image unmounted while comparing the result; AmigaOS can rebuild a
bitmap marked invalid when a volume is mounted or uninhibited. See the
[AmigaOS on-disk documentation](https://wiki.amigaos.net/wiki/DCFS_and_LNFS_Low_Level_Data_Structures).

### Rebuild a damaged DOS/5 directory cache in a new image (experimental)

In **File** mode, **Repair...** can rebuild one directory's cache from its
verified hash chains and file/directory entries. The DOS/5 volume must use
512-byte blocks, and the existing cache chain must contain between one and
eight allocated, uniquely owned blocks with valid structural identities.
The rebuilt records preserve the names, types, sizes, protection flags,
timestamps and comments from the directory entries. Dolly neither alters
the directory entries nor allocates, frees or relinks any cache blocks.
It refuses ambiguous ownership, missing or broken chains, invalid entries,
unsupported links, more than one faulty directory cache, and insufficient
space in the existing chain. Only the new copy is written, after confirmation;
the full audit must pass before the output is finalized. There is no conversion to DOS/3. See [offline cache repair](#offline-cache-and-comment-repair) for the separate direct-disk workflow.

### Detach a damaged DOS/7 comment in a new image (experimental)

In **File** mode, **Repair...** can offer to discard one damaged external
comment from a verified file or directory header on DOS/7 with 512-byte
blocks. The warning identifies the entry and both block locations.
Nothing is removed unless **Discard in copy** is confirmed. The new copy
changes only the entry's comment pointer and checksum; the old comment
sector stays allocated and its contents remain untouched. The source and
file data are unchanged. The copy must pass the full audit before it is
published to the chosen local filename. Invalid or shared pointers,
unreadable blocks and other filesystem problems are refused. This does
not recover the comment text and is not offered for direct disk writes.

### Repair on an offline physical disk (experimental)

Select a whole **Physical device** and audit the eligible OFS/FFS RDB
partition. Native repair requires a fixed ROM `scsi.device` unit with 512-byte sectors below 4 GiB,
a conventional RDB at sector zero, and no registered AmigaDOS partitions.
Direct Partition or Logical device selections, mounted disks, and other
drivers retain read-only audit behavior. Dolly does not unmount a unit to
make it eligible for writing.

For an eligible offline repair, one Warning Review offers **Repair in
place**, **Repair to image** when available, and **Restore repair
journal**. It keeps the chosen method visible and adds the backup
decision and exact write confirmation in the same window. File pickers
do not authorize any writes.

For an isolated root-block checksum error, the repair review asks whether
to save the original sector. **Save backup** opens an ASL picker for a
new .dvb file on a separate persistent volume. **No file** retains the
original sector only until Disk Vet closes or the Amiga restarts.
The same review then adds the final confirmation, with the disk,
absolute sector and backup choice. **Cancel** at final confirmation
writes neither the backup nor the repair. If a backup was selected,
Dolly saves and verifies it before writing the disk.
Optional filesystem repair journals use the same flow.
Dolly checks that the same disk is still offline, rechecks the RDB
and filesystem, then writes and reads back exactly one sector. It audits the selected partition again. A
failed or uncertain write is reported separately from refusal to write;
retain the backup (or keep Disk Vet open if there is no file) and do not
mount the disk if verification fails.

Use **Undo repair...** in the same window. If you saved a file, after
restarting Dolly audit the same offline unit and select the same partition. A clean audit
of an eligible offline partition offers **Restore...**. Choose **Restore sector backup** and the
`.dvb` file from the repair, then confirm the disk, LBA and backup path.
Dolly compares the device selection and partition layout, verifies the
entire current root sector matches the repaired bytes, and compares a
CRC of the whole disk with the original (substituting the saved original
sector for the repaired sector during that comparison). Stop or any
mismatch refuses the write. CRCs detect accidental changes; they do not
authenticate a backup or distinguish a byte-identical clone.

The 1,536-byte **DVB2** backup stores the disk and partition identifiers,
checksums, and both sector versions. The experimental preview's older
backup has no whole-disk fingerprint and cannot be selected for restore.
The backup is not deleted. Restoring deliberately reinstates the bad
checksum; do not mount the disk without deciding how to handle it.

#### Offline allocation bitmap repair and rollback

**Repair... → Repair** can also repair the allocation bitmap on DOS/0,
DOS/1, DOS/3, DOS/5 or DOS/7 under the same restrictions as the staged
copy: 512-byte sectors, up to 25 bitmap pages listed in the root, and a
consistent reachable file/directory tree with no unsupported entries.
Only DOS/0 and DOS/1 can reclaim blocks without a reachable owner.
DOS/3, DOS/5 and DOS/7 never introduce new free bits in a forward repair.
Make a separate image first if you may want to recover deleted data.
DOS/2, DOS/4 and DOS/6 bitmap repairs are available only in new copies.
A DOS/6 bitmap repair also synchronizes the LNFS used-block count if needed.

For a one-sector repair with no other on-disk changes, choose
**Save journal** (recommended) or **Session only**. Session-only undo is
held in memory and works only while Disk Vet remains open. Closing Disk
Vet or restarting the Amiga discards it. A repair affecting multiple
sectors requires a new `.dvm` rollback journal on a separate persistent
DOS volume. Dolly does not accept RAM: or overwrite an existing journal.
When a file is selected, Dolly flushes it and verifies its contents
before the first disk write.

Dolly verifies the entire offline disk against its original fingerprint
before writing. With a saved journal, when bitmap pages need changing,
Dolly keeps or marks the root dirty, verifies and flushes it, then writes
and verifies the bitmap before marking the root valid. Session-only
repair writes just the one affected sector and verifies it by reading
it back. Dolly does not mount or unmount the original unit during repair.

#### Offline cache and comment repair

Under the same offline-disk restrictions, Disk Vet can rebuild the
DOS/5 directory cache for one directory using up to eight verified
existing cache blocks. It can also detach an irreparable external DOS/7
comment after explicit confirmation. Detaching loses the comment, but
does not overwrite or free the old comment block. Repairs are refused
when the remaining structures do not establish a safe plan.

If a write is uncertain or interrupted, keep the unit offline. With
session-only undo, keep Disk Vet open and use **Undo repair...**. If you
saved a file, audit the original disk and use **Restore journal** or
**Restore...** to select it. Restore reinstates the original damage.
Dolly compares the whole disk against the original fingerprint,
accepting only the recorded preimages and postimages of affected
sectors (and the expected dirty root in journaled mode). A sector with
unknown bytes is refused. CRCs detect accidental damage; they do not
authenticate a journal or distinguish a byte-identical clone.


### Offline SFS and PFS/3 repair and rollback

On a verified offline fixed ROM `scsi.device` disk with an unambiguous
RDB, select the whole unit or its exact RDB partition. **Repair...**
offers **Repair to image** and **Repair in place** when both are eligible.
The latter can repair a single SFS root, a verified SFS bitmap (mark
confirmed owners used, never free blocks), or just the PFS/3 free-block
counter. It does not repair ambiguous ownership, other metadata, or
a registered logical device in-place. The disk is never mounted by
this operation. File sources are never overwritten by Disk Vet.

DVM3 stores the exact before/after sectors and binds them to the
selected endpoint, partition and original disk data. Save a durable
journal on a separate persistent volume for multi-sector repairs. A
single-sector repair may use session-only undo instead. To restore
after restart, use the same source-selection route and partition as
when the journal was created. Dolly re-derives the plan on apply and
restore, and refuses a sector that matches neither known version.
Keep the disk offline if repair or rollback is interrupted.

See the [repair coverage and verification matrix](DISK_VET_REPAIR_COVERAGE.md).


### RDB Recovery

In **Disk Vet**, change the second Cycle to **RDB Recovery**. Choose a
plain RAW/HDF image or a supported offline **Physical device** and its
unit as the source, then select **Start**. The survey is read-only.
Review any surviving PART evidence in the resizable **Warning** list.
The question, no-write notice and action buttons remain visible below
the evidence. Accepting a PART adds it to the draft only. Declining a
required descriptor discards the draft, and an ambiguous layout is never
applied.

- **Save RDB...** exports a reconstructed metadata prefix, not a complete
  disk image and not a rollback file.
- **Write RDB...** applies a reviewed reconstruction to the scanned
  source. For a physical device, use a new `.rdu` file on another persistent
  volume. Dolly must save and verify that recovery copy before writing.
- **Restore copy...** asks only for the `.rdu` file: it restores the
  scanned source, with no second unit/image picker. Review the source and
  LBA range in **Warning**. Restoring can remove the recovered partitions
  from the disk map. Neither action mounts partitions.

Physical writes are limited to fixed, offline ROM `scsi.device` units
with 512-byte sectors below 4 GiB; scanned RAW/HDF writes are limited to
512-byte sectors below 2 GiB and require an exclusive file handle.
If the scanned source changes or a physical unit is registered in
AmigaDOS, Dolly refuses the write. Do not mount, hot-swap or run another
raw disk tool while reviewing a physical scan. See
[RDB Reconstruction](RDB_RECONSTRUCTION.md#reconstructed-rdb-output-development)
for evidence checks, capacity limits and the separate write-to-clone action.

### Undelete (experimental)

Select **Disk Vet → Undelete** to look for remnants of deleted files in
an OFS/FFS image. The first four stages audit the current volume; the fifth
scans free blocks only if the current audit finishes without issues. Undelete
scans DOS/0–7 with 512-byte blocks, including directory-cache DOS/4–5
and long-name DOS/6–7. OFS recovery uses inline block pointers only. FFS
recovery follows validated extension blocks without a fixed file-size cap;
its practical limits are the supported volume geometry, available memory
for the block map, and free space on the recovery target. The log lists possible old file headers,
their size, and counts of referenced blocks now used by current metadata or
live files, otherwise allocated, or free. Free OFS blocks may structurally
match the old header; free FFS blocks cannot be verified in this way.

After a complete scan with results, the scan log gives way to two
adjoining file lists that resize with the window. Paths retain the nesting of surviving directory metadata.
Leads whose paths cannot be traced to the root are grouped by their
missing ancestor in synthetic directories named `unknowndir-0000`,
`unknowndir-0001`, and so on. If part of the path survives, it is shown
inside that group. The names are for display only; no directories are
created. An apparent path is a lead, not proof of the historical path
if a parent sector was reused.

The results are not proof of a quick format or of recoverable original
contents. A completely overwritten header can leave no lead at all. The
result distinguishes complete, incomplete, and stopped scans and counts
all detected leads even when log detail is capped. Scanning never
writes to the source. **Hide**, **Details**, **Stop**, and **Save log...**
work as in the regular audit.

Double-click an item in **Items found** to move it to **Selected for
recovery**. Double-click it on the right to return it to its original
position on the left. **Selected files** shows the count and total size,
and the progress bar stays disabled at zero while you select files.
Classic OFS files whose inline data blocks all still match their old
header can be selected. In the development build, DOS/1 and DOS/3 FFS
files with a complete pointer chain can also be selected if all their
data blocks are readable and free in the audited current filesystem.
Allocated, currently referenced or unverifiable candidates marked `[-]`
are scan results only. Alpha 5 does not export FFS candidates.

**Abort**, to the left of **Undelete**, asks for confirmation before
discarding the results. **Yes** returns to the main window, ready to
start again with the same source. **No** leaves both lists and the
selection unchanged. Closing the selection window asks the same question.

For FFS, **Undelete** first warns that historical file contents cannot
be validated. It then opens a directory-only ASL requester, using the legacy
requester flags on ASL V37. Choose an existing directory on another
AmigaDOS volume. Cancel returns to both lists
unchanged; you can edit the selection and retry. After accepting the
directory, Dolly rechecks the source and streams selected files to
temporary files. A temporary file receives its final name only after
verification and a successful close; failed or interrupted files are
discarded. Recovered files are placed into a new `Dolly-Undelete-NNNN` subdirectory, preserving existing
target files and folders. The selection view gives way to the scrolling
recovery log and live progress. At the end, **Warning** summarizes
recovered, skipped and unprocessed items. The completed log disables
**Stop** and replaces **Hide** with **Close**. Interrupted runs keep copies
already completed.
The source is never modified. The FFS export requires that the raw data
blocks stay unchanged between scan and export; this does not detect reuse
that happened before the scan. Even matching OFS structure does not prove
that the original file contents survived.

DOS/0–DOS/7 checks cover the root checksum, allocation bitmap and reachable
directory and file block references. On DOS/4 and DOS/5, Disk Vet also checks
directory-cache chains for bounds, allocation, checksums and ownership, and
matches their records to the authoritative directory hash chains. For
ordinary files and directories it compares type, name, and size (file size
only; a directory cache record has zero size). It does not compare the
cached timestamps, comments, protection bits, or owner IDs.

On DOS/6 and DOS/7, Disk Vet checks the packed name and inline comment
lengths for regular entries. If a separate comment block is referenced,
it checks its bounds, allocation, unique ownership, type, header reference,
length and checksum. It does not validate the contents of names or comments,
check hash bucket placement, or use the LNFS root's cached used-block count.

Special links, unreadable blocks, ambiguous partitions and unsupported
geometry also prevent a clean result. File contents, orphan allocations
and the physical disk surface are not checked. A clean result covers only
the checks performed.

Disk Vet can check PFS/3 allocation on a supported offline RDB image,
whole RDB device, directly selected RDB partition or logical device
with verified geometry. It requires a standard PFS/1 on-disk root,
512-byte sectors and filesystem blocks, two reserved blocks and no
preallocation.
The PFS/3 audit ceiling is 16,777,216 sectors (8 GiB). Available memory
and the existing traversal limits still determine whether the audit
can finish. Select the PFS/3 partition for a multi-partition image.
The log describes the main root and its extension, compact or super
index, and the declared versus observed free space in the reserved
metadata area and the data area. A missing, incorrect or unreadable
data bitmap page leaves its range unknown. Dolly records postponed
operations without replaying them. With a readable, complete map and no
pending operation, Disk Vet walks the reachable directories and checks
regular files' anode chains against the data bitmap. It can detect
shared anodes, loops, overlapping data ranges, and live blocks marked
free even when the counters agree. A missing bitmap page or an
inconclusive directory/anode chain leaves the audit incomplete. The
walk is bounded to 4,096 live anodes and 4,096 directories. It checks up
to 1,024 hard links to reachable files or directories by checking both
directions of the link. Only the original file claims the data blocks;
a directory link does not cause a second traversal. Broken or cyclic
backlinks prevent a complete audit. Soft links, rollover and unknown
entries are not followed. After verifying the live tree, Disk Vet reports
the total allocated data blocks, those claimed by current regular files,
and those with no confirmed owner. It logs up to eight unknown-owner
ranges in partition-relative sectors. Such a range is still allocated
in the bitmap; it is not proof of orphaned data, and Dolly neither marks
it free nor releases it. If the bitmap or live tree cannot be verified,
the report gives only the allocation count in the mapped part, not
ownership totals or ranges. File contents are not checked.

If only the root's data free-block counter disagrees, the Disk Vet log
can show the recorded and proposed counts. It requires a complete data
bitmap, verified live and reserved ownership, a complete supported
deleted-directory pass, matching reserved free count, no postponed
operation, and an unchanged root on re-read. If the mismatch is
isolated, **Repair** can save a corrected copy of a flat RDB HDF up to
8 GiB. For files of 2 GiB or more the destination handler must support
verified 64-bit positioning and file-size checks. This copy limit is
for the whole image, including the RDB. Choose a new filename and
confirm **Write copy** in the warning
showing the original and proposed counts. Dolly audits the staged
copy and compares all bytes before saving it. Only the data free-block
counter changes; the original, bitmap and file contents stay unchanged.
The offline RDB device can also use this repair through the
[DVM3 workflow](#offline-sfs-and-pfs3-repair-and-rollback).
PFS/2 is not supported.

After a successful live pass, Disk Vet also checks deleted entries linked
by the supported extended deleted directory.
For each verified historical chain it separates blocks claimed by current
files, blocks marked free, and allocated blocks without a corroborated
owner. A currently claimed anode does not prove a deleted file's former
layout. A free bitmap bit does not prove that old file contents survived.
A missing or invalid historical chain is reported as unverified, not as
damage to a current file. The report lists up to eight entries and
summarizes the whole bounded pass, without restoring anything. PFS/2
and Undelete are outside this audit. For a mounted logical source the
read-only audit first isolates overlapping filesystems. It never writes
a repair to that source.

The reserved-area report reconciles bitmap entries with the root cluster,
root extension, linked bitmap blocks, anode index and linked anode
blocks, live directories and linked deleted-directory blocks. Index-linked
anode blocks count as occupied metadata even if no live file uses them.
Dolly lists up to eight ranges of occupied metadata without confirmed
ownership (sectors relative to the partition). It does not infer a role
from an isolated signature or release these blocks. The index walk is
capped at 4,096 metadata reads. A referenced block marked free is a
finding even if the free-block counter agrees with the bitmap; skipped
checks are marked as partial.

Disk Vet and RDB Recovery use a shared read-only image reader. If the
actual file handler supports the extended 64-bit size and position packets,
Dolly verifies the image length and end-of-file before scanning. Without
those packets, the legacy reader remains limited to verified sizes below
2 GiB. Large-image qualification is tracked in the [test matrix](TEST_MATRIX.md#current-candidate-disk-vet-rdb-recovery-and-undelete).
The OFS/FFS and SFS audit ceiling remains 2,097,152 filesystem blocks
(1 GiB at 512 bytes per block). PFS/3 has its own 8 GiB limit and
bounded directory, anode and link checks. A scan that exceeds its
filesystem or memory limits is not reported as clean.
The diagnostic log distinguishes size and queue limits, memory
allocation failures, and inaccessible or short reads. An RDB extent past
the known end of the image may indicate a truncated image or damaged RDB;
Disk Vet does not claim which one occurred from that evidence alone.

## Progress, interruption and DLRP files

- In **Settings → GUI**, **Interface font...** controls labels, selectors and
  progress captions. **Set default** on that row restores the public screen
  font, shown as `<screen font>`.
  **Log font...** lists only fixed-width fonts, for the scrolling logs
  in Disk Vet, RDB Recovery, Undelete and Sheep Counter's Surface Scan Log.
  Proportional fonts cannot be used even if entered manually. A saved log
  font that is proportional or unavailable reverts to the default without
  rewriting the preferences file.
- **Surface Scan Log** can be resized using the lower-right corner.
  The list uses the extra space while the status and buttons stay at
  the bottom. Resizing keeps the current page and as much of the scroll
  position as the new window size allows. Click a line to copy it.
- **Set default** on the log row shows `<system font>`: Dolly uses the
  public screen font if fixed-width, then the system font if fixed-width,
  and otherwise Topaz 8. A missing custom interface font falls back to the screen font;
  Topaz 8 is the last resort for an interface that does not fit.
- **Center Intuition requesters**, below the font controls, is on by default.
  Turn it off to leave native Intuition requesters wherever the system
  places them. Dolly's own message windows still center over their parent.
- Preferences version 10 saves both font choices and the requester option.
  Version 9 and earlier are not loaded or migrated: Dolly warns and uses
  defaults without overwriting the old file. Saving Settings explicitly
  writes version 10.

- After a started Surface Scan, Create Image, Copy or Restore Image
  ends, **Operation summary** shows the outcome, endpoints and processed
  sectors and bytes. Surface Scan also shows the requested LBA range,
  read errors and retries. Smart Copy shows free sectors omitted by the
  plan. Create Image counts input bytes before compression. For Copy
  and Restore Image, the summary counts completed write batches and
  reports read-back verification when enabled. Restore shows the
  decoded IFF DOLY bytes validated before writing, when applicable.
  Successful writes show the summary alongside any available
  rename and mount choices.
- The main window and Sheep Counter centre the caption over the filling
  progress bar. Dolly measures the caption in the current GUI font
  and drops the rate, then the elapsed time, as space gets tighter.
  The summary reports elapsed time from **Start**
  to the data result and the time spent actively transferring. Pauses,
  confirmations, destination recovery and the IFF DOLY validation
  pass before a restore count toward elapsed time. The average uses
  active time and the logical bytes actually processed, including only
  allocated ranges for Smart Copy. A successful Create Image also
  reports the total output file size, including container overhead.
- **Start** becomes **Pause** during an operation. **Stop** pauses it and lets you abort or resume. **Quit** during an active operation reports the block in the status bar.
- After an unexpected read or write error, Dolly can offer to save an **Operation Restore File** in IFF DLRP format for supported Create Image, Restore Image and sector-copy cases. The file records the operation state. Surface Scan and manual Stop or Quit do not generate these checkpoints.
- **Project → Resume operation...** opens a RAW, HDF or single-file IFF DOLY
  Create Image checkpoint.
  Keep its original `.part` drawer alongside the intended destination.
  Dolly checks the checkpoint and compares the retained image with
  the source before showing the endpoints and asking to resume. The
  confirmation shows the number of verified sectors and next LBA.
  For IFF DOLY it also checks the chunk CRCs and uses the original
  compression mode.
- For Restore and sector-by-sector Copy, the same command repeats normal
  write preflight and shows the destination LBA in Warning Review. Dolly
  compares the committed destination sectors with the source and reads
  the failed batch before writing. It rewrites that batch from its start
  and verifies it by readback. A changed original last sector blocks
  version 2 resume.

See the [DLRP format](DLRP_FORMAT.md) and the [test matrix](TEST_MATRIX.md).
