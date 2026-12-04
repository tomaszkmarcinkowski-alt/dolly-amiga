# Reconstructing a lost Amiga RDB: read-only survey prototype

In a full host build, use:

```sh
cmake -S . -B build
cmake --build build --target dolly-rdb
build/dolly-rdb FROM=copy-of-disk.hdf SURVEY
build/dolly-rdb FROM=copy-of-disk.hdf SURVEY FIRSTLBA=88 SECTORS=1
build/dolly-rdb FROM=copy-of-disk.hdf PLAN
```

See the [command templates](AMIGADOS_CLI.md). The optional numbers are the first absolute LBA and how many candidate
starts to examine, in 512-byte sectors. Validation may read supporting
metadata outside that search range but never outside the image. Ctrl-C
keeps already found candidates in the diagnostic output but marks the
result incomplete. The survey stores at most 1,024 candidates. If a
further candidate is found, the result is incomplete, not resolved. The
ordinary `dolly-rdb IMAGE` inspection still reads the existing RDB.

For accidental repartition or quick format, see [RDB History](RDB_HISTORY.md).

## What counts as evidence

The survey does not use or require an existing RDSK or PART. It checks
sector-aligned DOS/0 through DOS/7 signatures, then follows a nonzero root
pointer. It verifies root type, hash size, checksum and bitmap validity,
the bitmap-page and extension chain, bitmap checksums, and allocation of
the root, bitmap pages and extension blocks. A bare DosType is never
reported as a partition. This is stronger evidence than a magic
signature, but a stale filesystem or a sector-aligned image stored
inside another filesystem can still appear as a candidate. The checks
do not assert the validity of directories or file contents.

The prototype assumes a plain, uncompressed image, 512-byte blocks,
two reserved blocks and at most 4 GiB per candidate filesystem. Files
and candidate absolute offsets may lie above 4 GiB. It does not infer a
root from a missing boot pointer, and does not recognize PFS or SFS yet.
Unknown types are not evidence of empty space. A failed read stops
the sweep rather than silently skipping sectors. Only ordinary image
files are accepted by the survey command, not raw devices.

The bitmap-compatible length is a range under that model, constrained by
metadata placement, bitmap count and available image bytes. The narrower
midpoint range is printed only if it fits: a conventional midpoint root
can correspond to two lengths, and the original partition end cannot be
read off that field. Even a single remaining length is not confirmation.
The volume label is not necessarily the device name from PART. Boot
priority, heads, sectors, cylinder boundaries, transfer settings and
filesystem driver records are not reconstructed by this survey.

References: [AmigaOS on disk DCFS/LNFS structures](https://wiki.amigaos.net/wiki/DCFS_and_LNFS_Low_Level_Data_Structures),
[amitools bootblock implementation](https://github.com/cnvogelg/amitools/blob/main/amitools/fs/block/BootBlock.py).

## Surviving PART descriptors

For a completed whole-image scan, Dolly can match a checksummed orphan
`PART` against a filesystem candidate even if `RDSK` is missing. It
only considers the first 256 sectors and stops trusting the metadata
area at the earliest candidate filesystem start. The descriptor needs a
fully checksummed DosEnvec, supported 512-byte geometry with two
reserved blocks, and an extent within the file. The proposed start,
DosType and length must agree with the filesystem evidence; competing
descriptors with different geometry, length or device name, or a
matching start with a contradictory DosType or length, block the
shortlist. A bare or corrupt descriptor is not a partition candidate.

The report shows the surviving name, cylinder geometry and exact
length claimed by the matching descriptor. A surviving descriptor can
be stale, so this is corroboration rather than proof of the original
layout. It does not relax the independent exclusion of nested hits or
uncertain overlaps and does not authorize writing an RDB.

An independent DOS/7 HDF with only its RDSK sector erased gave LBA 88
through 1847, matching the intact image's 1,760-sector partition.
The settings matched the bytes of its PART (30 buffers, MaxTransfer
0x00FFFFFF, Mask 0x7FFFFFFE, no recorded BootBlocks); MaxTransfer was
flagged above the conservative reference rather than changed. The
complete HDF SHA-256 stayed unchanged during the survey.

## Nested images and overlaps

Only after a successful whole-image scan does Dolly compare the candidates.
A raw DOS type plus a consistent filesystem can still be a disk image
stored in a file on another disk. The log shows the inclusive sector
range with its minimum and maximum possible last sector, and the LBA
of the earlier candidate that supplied the overlap evidence.

- If even the largest possible inner extent fits within the smallest
  possible outer extent, the inner entry is logged as fully contained.
- A start inside the outer minimum extent but with an uncertain end, or
  an overlap only under some possible lengths, is logged separately.
  Both sides of any unresolved conflict are held out of the shortlist.
- The separate recovery shortlist omits contained and conflicting entries.
  A fully contained entry does not block the enclosing candidate. Two
  extents touching at a boundary do not overlap.

These are results under the supported filesystem model, not claims about
every partition. Other filesystems are not yet scanned, and no length
inferred from a midpoint alone is used to establish containment. A
range-limited, interrupted, truncated-sector or otherwise incomplete
scan never emits a shortlist. A shortlist is for review only, not a
finished reconstruction.

Exit codes: 0 completed with candidates, 5 completed without candidates,
10 partial (cancelled, candidate cap, or read failure), 20 input or setup error.

## Reviewable reconstruction plan

`--plan` requires a whole-image scan and prints a separate read-only
table after the survey log. A plan uses only exact intervals from
compatible surviving PART descriptors. It omits proved nested
images. If broad bitmap bounds seemed to overlap but corroborated
exact PART extents are disjoint, those extents can appear together.
Two extents that only touch at a boundary are allowed.

The table is withheld if any remaining volume lacks corroborated
bounds, exact extents overlap, PART geometry is inconsistent or does
not tile the image, or a credible descriptor in the metadata prefix
has no supported match or unusable geometry. For a withheld plan
`--plan` returns 6; existing scan error/partial codes still apply.
Exit code 0 means the geometry table is available for human review,
not that the entire original disk layout is known. Unsupported or
completely destroyed filesystems may not be visible.

The report lists each surviving device name, DosType, cylinder range,
LBA range and source descriptor. From that checksummed PART it
reports the recorded bootable/automount flags, signed BootPri, HostID,
OpenDevice flags, MaxTransfer, Mask, buffers, buffer memory type and
interleave. Optional BootBlocks, Baud and Control are reported only
when their indexes are present in DosEnvec: a stored zero is distinct
from a missing field. Additional flag bits and environment fields
are identified as not interpreted. The recorded values are evidence,
not a controller recommendation, and filesystem driver records and
device-wide RDB settings are not established by this plan.

When two credible PART descriptors agree on geometry but disagree
on settings, the survey logs both descriptor LBAs. Neither is picked
for the plan and no placement is proposed. Comparison includes the
declared DosEnvec bytes, including optional and unknown extension
words, plus the header's HostID and flag fields. Old Next pointers
may differ; they are not partition settings. This follows the
[AmigaOS hardblocks definitions](https://wiki.amigaos.net/wiki/SCSI_Device).

The plan creates no sidecar or replacement RDB and does not change
the source.

### Placement review

After a valid geometry plan, Dolly looks for zero-filled sectors
inside the first cylinder, no farther than the first 256 sectors,
and strictly before the first recognized filesystem. The RDSK
candidate must also be in the first 16 sectors, per the
[AmigaOS hardblocks specification](https://wiki.amigaos.net/wiki/Expansion_Library).
Each new PART needs its own slot. Original nonzero sectors, including
the surviving PART descriptors, are never proposed for replacement.

If that prefix contains an RDSK or FSHD/LSEG/BADB, the reviewed image
does not get a placement proposal. A possible MBR/GPT also blocks
placement. Missing slots or no blank RDSK sector in the first 16
block it even when the partition geometry is usable.
`PLAN` returns 6 on a placement blocker, retaining the validated
geometry report for review. A zero-filled sector may still be reserved
by metadata that the scan cannot see. This evidence is only for
proposing an isolated test copy, not permission to write an existing
image or a device.

On the DOS/7 HDF with the RDSK sector erased, Dolly proposed RDSK
at LBA 0 and a new PART at LBA 2, preserving the existing PART
at LBA 1 and the first partition at LBA 88. SHA-256 stayed unchanged.
The intact HDF was explicitly blocked due to the existing RDSK.

Host regressions cover adjacent validated PARTs, conflicting geometry,
an exact overlap, an unresolved candidate, an unmatched or unsupported
PART, a trailing partial sector and a nested image. With only RDSK
erased on the independent DOS/7 HDF, the plan matched the original
LBA 88–1847 and 4 × 11 geometry; the image SHA-256 stayed unchanged.

## AmigaOS: Warning before using PART evidence

Choose **Disk Vet** in Dolly, then **RDB Recovery** in the second Cycle.
Select a plain disk image and click **Start**. No destination is shown. The recovery window has a resizable
log with a vertical scrollbar and arrow controls. It follows new entries
while at the bottom, or keeps the current place when you scroll up.
The progress percentage is centred over the fill. **Hide** keeps the
scan or result in memory and shows progress in the main window;
**Details** restores the log window and its scroll position. A warning
that needs a decision can still appear while the log is hidden.
The percentage bar is above the right-aligned **Pause**, **Save log...**
and **Hide** row, as in Sheep Counter. **Pause** keeps the current scan
position until **Resume**; the main window's **Stop** ends the scan
without accepting a draft. Closing the scan window while it is running
hides it. **Save log...** remains available after completion or cancellation.
The read-only image reader shared with Disk Vet can open larger files
when the AmigaDOS file handler supports and correctly answers the
[extended 64-bit position and size packets](https://github.com/tonioni/WinUAE/blob/f46074378db53d3c1050627590428622e58367dc/filesys.cpp#L6202-L6268).
Dolly checks the end position and end-of-file before scanning. On
handlers without those packets, it keeps the verified legacy path
below 2 GiB. RDB Recovery refuses images that end inside a sector.
It never attaches a physical drive; this does not change copying,
cloning, or restoring through the GUI.

When the completed scan yields a consistent plan, **Dolly - Warning:
Surviving PART** lists the descriptor LBA, partition bounds and
geometry, boot and mount flags, buffer and transfer values, and any
recorded optional fields. **Use in draft** explicitly accepts that
record for the current read-only draft. **Do not use**, Esc, closing
the requester, or failure to open it all reject. Every selected PART
needs approval; refusing any record discards the entire draft. Closing
the recovery window loses the draft and no permission is remembered.

Conflicting PARTs get an informational Warning and no use button.
Nested candidates are logged, never offered as partition rows.
A valid consent step does not authorize or perform any disk/image
write. No on-disk RDB is generated, and an unresolved placement remains
blocked. Only the optional text log is saved, to a separate volume.

Host tests exercise the approval gate, including accept, reject, close,
and conflicting/incomplete input. The MC68000 GUI cross-build succeeds;
WinUAE interaction and rendering are not yet verified.

## Next stages

1. Extend the start/end evidence with additional filesystem structures
   and externally known geometry. Keep corroborating evidence, unknown
   settings and guesses separate before re-evaluating overlaps.
2. Validate storage placement, choose whether to preserve or override
   settings, and establish sufficient evidence for any additional
   filesystems. Do not silently fill missing settings.
3. Build and independently re-read an RDB in a **new disposable image**,
   validating source versus candidate data and then testing the copy in
   WinUAE. The current tool has no image writes, no mount and no restore
   path. Applying a reconstructed RDB to a real disk is outside this stage.

## Regression evidence

The CLI test embeds an OFS image as the contiguous data of an FFS
file named `nested.adf`. An independent amitools 0.9.0 read of that
file matched the embedded payload byte-for-byte. The inner candidate
is logged with its LBA range but omitted from the recovery shortlist.
Tests also cover a separate partition, touching extents, ambiguous
overlaps, a range-only scan, cancellation, read failure and the
candidate cap. Host Debug and ASan/UBSan CTest pass 42/42; the two
survey checks also pass in host Release. No Amiga GUI test is implied.
