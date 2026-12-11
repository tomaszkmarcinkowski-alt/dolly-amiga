# PFS/3 Unformat from a trusted reference

The development host command `dolly-unformat-pfs` recovers an eligible
quick-formatted PFS/3 volume to a **new whole-disk HDF**. It is not a
scan-only repair. The operator must supply an independent, trusted
pre-format image of **the same disk**, not merely an image of a similar
volume. The two sources must be ordinary offline raw/HDF images of the
same size, up to 8 GiB. Keep an independent backup as usual.

```text
dolly-unformat-pfs --probe CURRENT-HDF PRE-FORMAT-HDF [PARTITION]
dolly-unformat-pfs --restore-from-trusted-reference CURRENT-HDF PRE-FORMAT-HDF NEW-HDF [PARTITION]
```

A multi-partition image requires the one-based RDB ordinal. Source
selection requires conventional, checksummed, nonoverlapping RDB
geometry and identical 512-byte-sector PFS/3 extents. Both trees and
their data and reserved maps must pass the complete PFS ownership
audit. The current tree must be empty and claim no user data;
the trusted reference must contain live entries. The entire images
must match byte for byte except for sectors in the selected PFS
reserved metadata area; this includes the boot code, other data,
unselected partitions, RDB and unused disk space. Read errors,
ambiguous layouts, an occupied current tree, post-format data
changes, and incomplete ownership all refuse the operation.

The host command retains both inputs read-only. After redoing the
scope and checking the preview fingerprint, it copies only to an
exclusive scratch file next to the named output. It flushes and
independently audits the result, rechecks both sources, and compares
the entire staged image byte for byte against the reference before
publishing by a no-clobber hard link. Existing output paths are
never replaced. Cancel or any failed check discards the scratch
image under normal execution. The destination directory should be
on a filesystem that supports hard links. Proof fingerprints detect
unexpected changes; they do not establish reference provenance.

No direct writes to the original, in-place repair, rollback journal,
mounted-device operation, GUI action, or lost-data guessing are
implemented by this path. The current metadata inspection feature
remains independent. A qualifying output matches the trusted
reference byte for byte; the scope check mainly demonstrates that
restoring it would not replace changed post-format payload or
neighboring bytes.

Host tests cover compact and super-index PFS/3, a neighboring
partition, wrong selection, changed RDB, boot and payload bytes,
cancel, failed scratch write/readback, source mutation during copy,
source-path aliases and refusing to replace an existing destination.
The synthetic cases are not a claim about all PFS3AIO formatter versions
or a physical-media qualification.

The host CLI also passed with a modeled empty state based on the
existing native PFS3AIO compact reference (partition PFQA0). Only
LBAs 514, 515, 542 and 548 differed, all in reserved metadata. The
staged output matched the independently retained reference exactly
(SHA-256 `96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20`);
both inputs remained unchanged. This host test did not invoke the
native Quick Format command, mount the restored output in WinUAE,
or exercise a physical Amiga. The portable core also compiled for
MC68000; the POSIX CLI remains host-only.

Genuine compact PFS3AIO positive: on WinUAE AmigaOS 3.2, the
pre-format PFQA0: image was mounted and its `Ref/Ref.bin` contents
verified. `SYS:System/Format DRIVE PFQA0: NAME QuickPFS QUICK NOICONS`
on a disposable copy produced an empty volume. After WinUAE closed,
the before/after inputs differed only at absolute LBAs 514, 515, 516,
530, 532, 534, 536, 538 and 552 (all reserved PFS metadata).
The host CLI independently qualified two old entries and restored
a verified new HDF byte-identical to the before image. The source
and reference SHA-256 digests stayed unchanged. The after image digest
was `d6b29b2e136918c01020f2feb056646ed0845a1af198b6b0c637c786a9534b28`;
the restored image digest was the reference digest shown above.
This verifies the host path against actual native Quick Format
output, not a native Unformat UI or a cold mount of the restored
image.

## Bounded read-only sector patch evidence

A separate portable planner derives at most 26 exact, changed 512-byte
sectors from the same reference-assisted scope. Every offset is absolute
within the source disk. It records the current bytes and their exact
reference replacements, with no writes, and refuses an oversized set
rather than truncating it. A fresh strict PFS audit must pass on a
read-only overlay that checks every touched preimage. A separate complete
byte comparison of that overlay must match the trusted reference,
including all non-metadata bytes; the planner also checks both raw input
fingerprints against the initial proof. Neither the source, reference,
nor any physical disk receives a write command.

Plan order is deterministic: changed reserved sectors outside the root
cluster in ascending LBA order, then changed tail sectors of the root
cluster (including the reserved bitmap), then the root header sector if
it changed. The ordering is for a future, explicitly offline
transaction only. It is not safe to mount a partially applied volume.
PFS normally commits the entire root cluster; writing its header last
does not make the cluster atomic or make intermediate allocations safe.

A future apply/undo path must keep every DOS device/volume on the disk
offline and unregistered; bind the exact disk, RDB partition and trusted
reference; independently rederive the vetted plan; require a verified
persistent external journal before writing; and flush and read back
each write. Undo must check the complete original per-sector preimage
and postimage and restore in reverse order. Interrupted states are
eligible for review only if every touched sector matches one of its
two exact images and no unrelated bytes changed; a torn or unknown
sector refuses automatic writers. After a cold restart, keep the target
offline until a complete revalidation and clean result or verified exact
rollback. That workflow is not part of this planner and has not been
qualified here.

Host tests exercised the generated image and genuine WinUAE AmigaOS 3.2
Quick Format inputs from the previous section. The genuine plan ordered
its absolute LBAs as 516, 530, 532, 534, 536, 538, 552, 515, 514.
Independent scratch-only application matched the full trusted reference;
reversing the changes in that scratch buffer matched the exact quick
image. Tests withheld evidence on payload or neighboring changes, read
failure, post-probe mutation, cancellation, and an over-budget metadata
set. The MC68000 compiler accepted the portable planner; no emulator
or physical device writes were performed.

### Selective PFS/3 transaction proof (host only)

The compact, audited PFS/3 path can prepare and replay an in-place plan
omitting one regular file, provided another regular file remains. The
`FORM DURF` engine 6 contains a `DUP1` recipe: eight-byte magic, big-endian
32-bit anode and path length, 1–255 bytes of exact reviewed path (no NUL),
then the existing `DUR1` before/after sector plan. The legacy whole-tree
engine does not accept this recipe. Apply, Resume and Undo rederive the
plan from the guarded original view and verify the whole-medium digests.
The approval digest still covers the entire IFF; a valid IFF by itself
does not authorize a write.

On a disposable copy with a fragmented file and an empty file, both
omissions matched independent byte-for-byte oracles. Five interruption
points for the empty-file omission and six for the fragmented-file
omission resumed to the same output and rolled back to the exact
post-format input. A re-encoded IFF with the other valid omission recipe
but unchanged patches was refused. The last regular file cannot be
omitted. The Amiga GUI reuses the scrollable Disk Vet picker: choose **Omit a
file...**, select one regular file, and review the exact exclusion
before **Apply in place**. It offers omission only for complete previews
with at least two regular files and no links. The native Resume route
recognizes engine 6 without asking for a pre-format image, but still
requires independently approved IFF bytes and the matching partition.
The native MC68000 build passed; emulator qualification is separate.

WinUAE on AmigaOS 3.2 (8 MiB Fast RAM), ordinary MC68000 build, tested on
separate copies of a PFS/3 RDB partition with automount disabled:

- **Cancel** after omission review preserved the entire input.
- **Apply in place**, omitting `Ref/ZeroBin`, changed only disk LBAs
  514, 515, 538 and 546; RDB bytes and data were identical. A read-only
  cold boot of a clone with mountable RDB offered only `Ref/Ref.bin`
  (24,576 bytes), and the bytes matched the original test payload.
- **Resume** took a host-generated interrupted copy (ABRT plus one applied
  metadata sector) and its IFF with a separately stored SHA-256 receipt.
  It did not ask for a historical image and produced exactly the
  uninterrupted result. This checks native replay, not an interactive
  WinUAE Stop or the ASL save path for this recipe.

The tested path omits one regular file; it is not a general multi-file
selector. Physical hardware was not tested.

### Multiple omissions

The same bounded compact-tree path can now omit a set of regular files.
It merges all changes in one audited overlay, removes directory entries
from highest to lowest offset in each shared directory block and changes
only metadata. It refuses to omit the last regular file, duplicate
selections, a truncated review, links, or an oversized patch footprint.
The existing per-file restrictions (one anode block and one allocation
page per file) remain. The GUI reviews every omitted path before
permitting Apply.

One omission still emits the existing `DUP1`. For two or more, engine 6
stores `DUP2`: eight-byte magic, big-endian 32-bit count, records in
strictly increasing anode order (big-endian 32-bit anode and path byte
length including NUL, then the path), followed by `DUR1`. Apply, Resume
and Undo rebuild the exact selection from the normalized preimage. On the
host, omitting a fragmented file and an empty file which shared metadata
with a retained file matched a separate whole-image oracle in either
selection order. Six interruption points resumed or rolled back exactly;
an otherwise valid recipe naming a different omitted file was refused.

WinUAE/AmigaOS 3.2, ordinary MC68000 build and 8 MiB Fast RAM:
marking all three files disabled Review; unmarking one allowed the
selection. Cancel preserved the complete image. Apply omitted
`Ref/Ref.bin` and `Ref/ZeroBin`, changed only LBAs 514, 515, 538, 546
and 548, and a cold read-only clone showed and copied only the retained
empty `Ref/KeepBin`. Native Resume of the host-prepared ABRT copy with
`DUP2` and a separate approval receipt matched uninterrupted Apply
byte-for-byte, without a pre-format image. This did not exercise
interactive Stop/ASL save or physical media.


### Shared two-pane selection

In PFS/3 Unformat, **Choose files...** opens the same resizable
two-ListView layout as Undelete. All verified regular files start in
**Items found**. A double-click moves a file to or from **Selected for
rebuild**; the file count and size update, and **Review...** is disabled
when nothing is selected. Dolly maps by verified identity and full path,
not the shortened caption. The initial **Continue** remains a shortcut
for the whole-tree plan. **Abort** discards the selection without writing.

WinUAE on AmigaOS 3.2 verified moves in both directions, Review disabled
after removing the last selected file, and Abort leaving the entire
image unchanged. Selecting only `Ref/KeepBin` and applying yielded
the same five-sector metadata diff and whole-image SHA-256 as the
previously qualified checkbox workflow. The read-only cold clone
listed and copied only `Ref/KeepBin`. The replay format was unchanged.

### Native Stop with or without a restore file

WinUAE on AmigaOS 3.2 used an isolated QA build that paused after the
third verified write. With only `Ref/KeepBin` selected, Stop left
`ABRT` and precisely the two expected metadata sectors (LBAs 538 and
546). Closing the warning with **Save restore file** unchecked saved
nothing and retained exactly that interrupted state.

On a separate copy, checking the option and choosing the file in ASL
saved a 6,544-byte engine-6 DURF. Its DUP2 recipe named both omitted
files and the SHA2 chunk matched. The harness copied the IFF out of the
guest and retained an independent SHA-256 approval. An ordinary
build cold-resumed this actual IFF without a pre-format image, producing
an image identical byte-for-byte to the uninterrupted selection. This
did not exercise saving the fingerprint through the GUI or physical
media.
