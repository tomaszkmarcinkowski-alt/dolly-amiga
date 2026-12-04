# RDB History: repartition and quick-format recovery

Work on a copy of the full disk image, kept offline/read-only. Do not
initialize, reformat, mount writable or restore RDB on the original.
Prefer a different physical medium for recovered files.

```text
dolly-rdb FROM image-copy.hdf CHECK
dolly-rdb FROM image-copy.hdf HISTORY
```

## Current RDB versus an earlier layout

`CHECK` examines a plain 512-byte-sector image. It distinguishes:

- **Structurally consistent:** a supported RDSK and its active PART chain
  pass checksum, range, geometry and collision checks.
- **Damaged or inconsistent:** for example, bad checksum, broken chain,
  overlapping PARTs or an extent beyond the image. Truncation can
  resemble damage.
- **Not found, ambiguous, or not verified:** no RDSK in the standard
  search window, competing headers, unsupported block size, or
  incomplete baseline evidence. No current map is trusted in these cases.

A consistent RDB can still be a *new* map made by an accidental
repartition. CHECK does not certify the contents, file system, device-
specific settings, or ancillary driver/bad-block chains. Return codes:
0 consistent, 5 not found, 6 not usable as a trusted reference, 10 read
failure. Unsupported or incomplete data are not treated as damaged disks.

`HISTORY` is the explicit non-destructive way to **ignore the current
layout as a recovery candidate**. It preserves current RDSK/PART bytes
and uses the validated map only for comparison; it never creates a
reconstruction or a mount. Only a complete sweep decides which finds
match the current start, DosType and supported length range. It reports
unlisted candidates separately. A shared start with an incompatible
DosType or range is unresolved, not evidence of which generation came
first. Unlisted signatures may represent stale or embedded disk images.
An address overlap is a reason to run Disk Vet, never proof that an
old file was overwritten. If the current map isn't trustworthy, raw
leads remain unclassified.

The prototype finds OFS/FFS boot signatures with surviving root and
bitmap evidence. It does not yet search for an orphaned old root at
the same start after the boot sector was replaced. Nor can it date two
same-start filesystems with indistinguishable geometry. HISTORY does not
write anything and does not export recovered files.

## Disk Vet follow-up and export

1. Preserve old and new metadata as two evidence sets with absolute
   LBA and provenance. Search for old root, directory, file-header and
   bitmap fragments whose checksums, types, ownership and links agree.
   Extend the detector with SFS/PFS-specific rules separately.
2. Compare the old file block references with verified current
   metadata and current allocation. Distinguish:
   - **Confirmed changed:** known earlier bytes/hash differ, or a
     validated old structure expected at a sector cannot be the
     verified new structure now there. State what is known to have
     changed, rather than assuming an entire file was overwritten.
   - **At risk:** an old reference intersects a current allocation or
     mapped extent, without an earlier byte-level reference.
   - **Readable, unverified, or unavailable:** correct ownership/links
     may allow extraction, but readable file payload alone does not
     prove it is original. A block marked free after quick format does
     not prove anything about its content.
3. Export to a separate volume, preferably on another device. Refuse
   existing destinations and aliases of the source. Keep a manifest
   with original paths, source block intervals and unreadable/missing
   ranges; any partial files must be explicit, not silently filled or
   reported as recovered intact. Never mount or modify the source to
   make a rescue possible.

The host regression first creates an older filesystem, then overlays
only a new RDB and quick-format metadata for a partition that covers it.
CHECK sees a structurally consistent new map; HISTORY suppresses its
matched partition and retains the older-layout lead with an overlap
warning. Missing, damaged, conflicting and unsupported maps are tested
independently, and the fixture remains byte-identical across the scan.


## Follow up with OFS/FFS file evidence

The experimental host command `dolly-vet FROM="Disk copy.adf" UNDELETE`
first checks the current filesystem and only then scans blocks its
bitmap marks free. It supports classic DOS/0 through DOS/3, a 512-byte
block size, and a plain volume or a supported single-partition RDB HDF.
It assumes a prior file used the same block size and OFS/FFS data
layout. It does not mount the image or write anything.

A candidate needs a checksummed, unlinked file header with the correct
physical block key, a plausible name and parent, and a complete set
of distinct in-range inline data pointers. Only nonempty files with
no extension block are considered in this first pass. Orphaned current
files and older remnants cannot always be distinguished solely by
those checks; the candidate is not proof of a quick format.

The report lists each candidate's data references in file order, with
volume-relative block numbers. It separates blocks occupied by verified current
metadata from references to reachable current file data, allocated blocks
with no known owner, and currently free blocks. Current metadata is a
verified structural conflict, not a byte-for-byte comparison with a prior
image. For free OFS blocks it validates owner key, sequence, size, next
pointer and checksum; free FFS blocks have no corresponding ownership
marker. See the [ADFlib format reference](https://adflib.github.io/FAQ/adf_info.html)
for the OFS and FFS data block distinction. Even a free block with
matching OFS structure does not prove the original payload is intact.
In the Amiga GUI, choose **Disk Vet → Undelete** for two post-scan file lists with inferred directory paths, and
a saveable log after recovery. The host command prints the same
tree plus individual block references; it still accepts the old
`HISTORY` switch and never exports files. The Amiga GUI can recover
selected, structurally intact classic OFS files to another volume.
It revalidates the image and never writes to the source.

The tree follows checksummed classic directory headers with the correct
block keys, beginning at each file candidate's parent. Current allocated
directory headers must also belong to audited metadata. Known components
remain nested; missing or invalid ancestors get stable, scan-order
`unknowndir-0000` groups. These groups are distinct even if a real
directory has the same display name. Cycles or over-deep chains fall
back to the immediate parent key without inventing a path. Directory
identity and original contents cannot be proved from a reused sector.

### AmigaOS 3.2 Quick Format validation

In WinUAE 6.0.3, two disposable 880 KiB ADFs (DOS/0 and DOS/1) each
received three synthetic files. We captured each disk before the
[system Format QUICK](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_AmigaDOS_Workbench-Related_Command_Reference),
immediately after it, and after copying a new file to the formatted
volume. The host command ran read-only on all six snapshots.

| Snapshot | DOS/0 candidates | DOS/1 candidates |
| --- | ---: | ---: |
| Before formatting | 0 | 0 |
| Immediately after format | 3 | 3 |
| After copying the new file | 2 | 2 |

In these fixtures QUICK changed the boot block, root and bitmap
(sectors 0, 880 and 881); all three old headers and their payload sectors
were unchanged. The new file then reused the first old file's header at
882 and its five data blocks at 883–887. Byte comparison against the
before snapshot confirmed that reuse. The history scanner did not see
that overwritten file in the final snapshot, because its header no
longer survived. This is a blind spot of a single-image scan, not evidence
that the file never existed.

The OFS scan found matching structure in all ten candidate data blocks
immediately after format, and in the remaining five after reuse. FFS
only reported the remaining references as free and unverified, even
though the independent snapshot comparison showed unchanged bytes
there. All six SHA-256 digests were unchanged by Dolly.

The original **File history** preview reproduced all six results on AmigaOS 3.2 and
showed a fifth progress stage during the free-block pass. The final logs
were saved to RAM:. Hide and Details preserved the completed result.
The default Filesystem audit and the RDB Recovery option still opened
and produced their own logs. All six source SHA-256 digests stayed unchanged.


### Undelete tree and selection in WinUAE

The AmigaOS 3.2 `Delete` command was exercised on a disposable OFS ADF.
Dolly showed no deleted files before deletion, then found the former
`Archive/Letters/deleted-letter.bin` and `Gone/deleted-photo.bin`,
although the `Gone` directory had also been removed. On a separate
synthetic image, the result tree grouped common unresolved ancestors
under `unknowndir-0000` and kept a different ancestor under
`unknowndir-0001`. The real and synthetic source hashes remained unchanged.

The Amiga GUI tested per-file toggling, ASL directory selection,
rejection of the source volume, and transition from the result tree
to the recovery log. Selecting only `deleted-letter.bin` produced
a recovery log for one file in a new directory on RAM:, leaving the
pre-existing numbered target directory outside that recovery.


A follow-up AmigaOS 3.2 run verified the paired GadTools lists: a single
click did not transfer a file; double-click moved it in either direction
and restored its previous place when returned. Cancel in the directory
requester left both lists, the count, and the zero progress bar unchanged
and created no directory. After changing the selection and retrying, Dolly
swapped the lists for the recovery log, displayed the final Warning, and
copied just the chosen file. Its 2,200 bytes matched the original;
the source image hash stayed unchanged.
