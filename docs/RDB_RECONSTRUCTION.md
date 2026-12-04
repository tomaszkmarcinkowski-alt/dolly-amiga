# Reconstructing a lost Amiga RDB: read-only survey prototype

In a full host build, use:

```sh
cmake -S . -B build
cmake --build build --target dolly-rdb
build/dolly-rdb --survey copy-of-disk.hdf
build/dolly-rdb --survey copy-of-disk.hdf 88 1
```

The optional numbers are the first absolute LBA and how many candidate
starts to examine, in 512-byte sectors. Validation may read supporting
metadata outside that search range but never outside the image. Ctrl-C
keeps already printed candidates and marks the result incomplete. The
ordinary `dolly-rdb IMAGE` inspection still reads the existing RDB.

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

Exit codes: 0 completed with candidates, 5 completed without candidates,
10 partial (cancelled or read failure), 20 input or setup error.

## Next stages

1. Recover independently corroborated start/end evidence from surviving
   PART blocks, bitmap details, known disk geometry, and other filesystem
   structures. Report overlapping or competing hypotheses. Keep known
   facts and guesses separate.
2. Generate a reviewable reconstruction plan. Only verified geometry
   and non-overlapping extents are eligible for a reconstructed RDB.
3. Build and independently re-read an RDB in a **new disposable image**,
   validating source versus candidate data and then testing the copy in
   WinUAE. The current tool has no image writes, no mount and no restore
   path. Applying a reconstructed RDB to a real disk is outside this stage.
