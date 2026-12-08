# Reference-assisted SFS Unformat to a new HDF

The host tool `dolly-unformat-sfs` can undo the metadata changes of a
specific native **Quick Format** profile for SFS/0 and SFS/2 when supplied
an independently trusted full image of the **same disk from before format**.
This is not scan-only recovery, a forensic freshness determination, or an
in-place repair. It cannot certify the reference's origin; the operator
must obtain and identify that reference independently. The Amiga GUI does
not expose this path.

```sh
dolly-unformat-sfs --probe CURRENT.hdf BEFORE.hdf
dolly-unformat-sfs --restore-from-trusted-reference CURRENT.hdf BEFORE.hdf RESULT.hdf
```

Requirements and behavior:

- Two different, offline ordinary files, equal byte capacity and the same
  single SFS RDB partition. Both have 512-byte sectors and must pass complete
  Disk Vet SFS audits. The command refuses symlink aliases through inode
  identity, checks input file identity/modification times, and opens both
  inputs only for reading.
- Same SFS variant and profile: equal rooted anchors and geometry, matching
  first/last creation times within each image, current creation time later
  than the reference, and identical root bytes except the creation time
  and checksum. The current top-level directory may only contain the
  formatter's empty `.recycled` entry. A complete current bitmap must show
  no allocations beyond the initial metadata run and the last root. The
  reference must have more allocated blocks than the fresh format.
- Every changed sector must lie within the verified, shared formatter
  footprint and retain the correct identity and checksum in both images:
  both roots, first ADMC, the root object container, root hash, empty or
  restored extent/object indexes, first top-level object container and the
  rooted bitmap pages. The transaction marker and every other byte,
  including RDB metadata and data and free sectors, must match. This
  conservative rule rejects changed payloads even when the changed blocks
  are no longer allocated.
- Read-only probe reports patch count. The restore requires explicit
  reference opt-in, re-derives the exact plan before staging, checks
  before-images while applying it to a new scratch HDF, then opens the
  scratch HDF again. It verifies every resulting byte against the reference
  and independently reruns Disk Vet before publishing the new path without
  overwrite. A cancelled, refused or unverifiable attempt never publishes an
  output. Use an ordinary host filesystem supporting same-directory hard
  links, with no concurrent changes to the inputs or output directory.
- Nothing is written to either input or to any device. There is no
  in-place writer or rollback in this feature. For incomplete old
  generations or no independent reference see
  [SFS/PFS recovery boundaries](DISK_VET_UNFORMAT_SFS_PFS.md).

## Qualification

The source triples are existing genuine WinUAE AmigaOS 3.2 snapshots
`01-native-before.hdf`, `02-native-quick.hdf` and
`03-native-after-write.hdf` for each SFS variant. The current quick-format
snapshots differ from their pre-format images at exactly nine 512-byte
sectors: absolute LBAs **512, 514, 515, 516, 518, 519, 520, 546, 16383**.

| Variant | Restored SHA-256 (equals whole independent pre-format HDF) |
| --- | --- |
| SFS/0 | `05717542743a8f3b1d760f4f27a5a0a6ef1df97d15bcf860bd03b65b1ab148d5` |
| SFS/2 | `5a77859aeaf9ddc0f483c26737e0d46c266c62ef8255c819fb1cc309c3cb631a` |

Both new HDFs reached a clean host Disk Vet audit with ten regular files
and ten extents accounted for. Twenty negative tests (ten per variant)
refused actual native post-format data reuse, wrong filesystem reference,
the same input, different unapproved RDB/partition data, a checksum-valid
pending transaction, and existing, aliased or dangling-symlink output
paths. All six fixture hashes remained exact. The portable core compiled
with the m68k toolchain and `-m68000`; construction and verification of
these outputs were performed on the host. No new runtime or write tests
were performed in WinUAE on the user’s computer.

Reproduce with locally available qualification triples (the fixture images
are not release artifacts):

```sh
python3 tests/qualify_unformat_sfs_native.py build/dolly-unformat-sfs FIXTURES
```

`FIXTURES` contains `sfs0/` and `sfs2/` subdirectories with the three
native snapshots named above. The test verifies their fixed SHA-256 values
before attempting recovery and uses separate temporary output files.
