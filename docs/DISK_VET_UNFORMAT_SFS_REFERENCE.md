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

## Selective reconstruction without a pre-format image

The bounded detached-journal route can now keep a strict subset of the
verified files in its corroborated drawer. It still validates the entire
surviving directory before selection. Object IDs and exact reviewed names
must agree; duplicates, an empty selection and ambiguous metadata are
refused. Dolly rebuilds the child's directory and hash table, the node
index and only the selected allocation records. No file data is written.
The result is a partial reconstruction, not proof of historical content.

The separate DURF engine 7 uses a `DUS1` selection recipe: eight-byte
magic, big-endian 32-bit count, records in increasing object order
(big-endian 32-bit object and path byte length including its NUL, then
the exact filename component), followed by DUR1. Apply, Resume and Undo
rederive the plan from the normalized preimage. This does not change the
legacy full-projection recipe. Native **Choose files...** in the SFS
review opens the shared two-pane selector. Double-click to move files
into or out of **Selected for rebuild**; nothing is written until the
separate **Apply in place** confirmation. Selecting all files keeps the
existing full-projection recipe. Native Resume accepts engine 7 with the
matching RDB partition and an independent approval, without requesting
a historical image.

Host qualification on disposable SFS/0 and SFS/2 copies selected either
one nonempty and one empty file (nine metadata sectors), or only the empty
file (six). Both variants matched an independent full-image oracle.
Across 34 simulated stop points, Resume matched uninterrupted Apply and
Undo restored the exact post-format image; a re-encoded alternate
selection with the old plan and a matching test receipt was refused.


WinUAE on AmigaOS 3.2 (8 MiB Fast RAM), ordinary MC68000 build:
SFS/0 Abort left the Quick Format copy unchanged. Native Apply selected
only `Ref00.bin` (32 KiB) and `Empty.bin` on SFS/0 and SFS/2, changing
exactly LBAs 514, 515, 516, 518, 519, 520, 521, 522 and 546 on each
disposable image. On cold read-only restart only those two files were
listed and both payloads matched. Native SFS/2 Resume from a separately
prepared ABRT checkpoint with one metadata sector applied produced an
image identical to uninterrupted Apply.

A separate WinUAE run exercised **Stop** and ASL save on both SFS/0 and
SFS/2. An isolated QA build paused after the third verified write
(ABRT plus two metadata sectors, disk LBAs 512, 514 and 515). The
operator's Stop left exactly that prefix. The warning's **Save restore
file** option was initially unchecked; enabling it and saving in ASL
produced a 10,668-byte IFF with engine 7, both selected filenames and
a valid SHA2 chunk. The harness copied the IFF out of the guest and
generated its independent SHA-256 approval. An ordinary build then
resumed that actual IFF after a cold restart without a historical
image; each result matched uninterrupted Apply byte-for-byte. The
test used disposable copies and did not exercise the GUI fingerprint
save or physical disks.
