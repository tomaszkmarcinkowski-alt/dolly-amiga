# Disk Vet: SFS/PFS quick-format recovery boundaries

**Status: feasibility evidence and design, not an enabled repair.** Correcting
the checksums of two agreeing SFS roots or repairing verified PFS/3 allocation
metadata is not Unformat. Neither operation demonstrates that the roots,
allocation maps, or owners from *before* a quick format can be reconstructed.

## What survives a quick format

- SFS/0 and SFS/2: in the existing native WinUAE [quick-format regressions](DISK_VET_SFS_PFS_PLAN.md#quick-format-and-partial-overwrite-regression),
  checksum-valid historical directories survived after the ADMC no longer
  marked them in use. Data previously belonging to a historical file could be
  allocated to a new owner; the other part of the old extent could remain free.
  The current graph and any detached historical graph therefore provide
  different evidence. Neither checksums nor free bits identify an old generation
  or prove that payload bytes survived.
- PFS/3: PFS3AIO's format path writes a new root (including its volume identity
  and reserved bitmap), extension, data bitmap/index, root-directory anode and
  directory, and boot metadata. See the formatter's `FDSFormat`,
  `MakeRootBlock`, `MakeBitmap` and `MakeRootDir`. A detached PFS block might
  instead belong to an earlier transaction of the current filesystem. See the
  [PFS/3 index ambiguity case](DISK_VET_SFS_PFS_PLAN.md#missing-pfs3-bitmap-index-link-read-only-feasibility):
  matching type, sequence and stamp alone do not authenticate a committed
  parent.

## Paired-history counterexample

A host test created two distinct, cleanly auditable previous states for each
filesystem from the native candidate fixtures. Only the first byte of the
volume label was changed to `A` or `B`, with the SFS checksum resealed.
The same new sector overlaid that location in both states. The two observed
images then compared equal byte for byte, even though the previous volume
labels differed. All six preimages and all three observed images reached a
clean audit with zero issues, and all input hashes were unchanged. This shows
that a clean or uniquely coherent audit cannot certify that overwritten old
metadata has been recovered exactly.

| Fixture | Metadata overwritten (absolute 512-byte LBA) | Prior SHA-256 prefixes A / B | Identical observed SHA-256 prefix |
| --- | --- | --- | --- |
| SFS/0, offline root regression's clean result | 515, root `OBJC` | `b6e0e735b7775a0c` / `31832d5e56d64de9` | `a37906455e39754e` |
| SFS/2, offline root regression's clean result | 515, root `OBJC` | `8cbf8331a49d688f` / `5028aa7173e817aa` | `e58e9f728601bad8` |
| Compact PFS/3, native healthy MI test | 514, PFS root | `a18af3b6a4a76ed9` / `2de455dcf74147e4` | `96b8fbf0249cf7ba` |

Reproduction: make two scratch copies of each fixture. For SFS change the
first character of the NUL-terminated volume name at offset 49 (SFS/0) or 51
(SFS/2); clear the 32-bit big-endian checksum at offset 4 and set it to the
unsigned negative of the sum of all 128 words plus 1 (SFS/0) or 2 (SFS/2).
For PFS edit the first character at offset 21 of the root label, leaving its
length at offset 20 unchanged. Check that the variants differ. Audit each
one via `dolly_vet_image` through a read-only `dolly_block_open_file` and
require a clean report with `reached_end` and no issues. Overlay the original
fixture sector in both scratch copies and verify complete equality and a
clean audit again.

This is a **constructed metadata overwrite**, not a new native quick-format
run. It proves loss of at least one original metadata value when that sector
is overwritten. It does not show that every volume after every kind of quick
format is unrecoverable, or disqualify a separately justified partial
reconstruction that does not claim to restore lost values. The native SFS
reuse tests separately demonstrate overwritten file-data sectors.

## Criteria for a supported write

1. Show an explicitly separate **Unformat** dry run: current/historical
   ownership, unreadable or contradictory ranges, and the decision for any
   proposed metadata restoration. Current roots are evidence for the
   *current* graph only.
2. Scope any proposal to an offline, uniquely identified partition with
   independently supported old filesystem geometry. The proposed graph must
   include complete and mutually consistent reachable directories, allocation
   maps, and a generation/commit anchor. For SFS use the administrative
   space and both extent/object indexes; for PFS use the independent data and
   reserved maps, index/anode/directory ownership, and pending operations.
   Unknown sectors, conflicting owners, missing root/commit evidence,
   unresolved replay or a partially read scan block an in-place plan.
3. Do not mix the former tree with post-format owners, or treat a newer
   stamp, unique scanner hit or a free sector as authority to replace
   active metadata. Separate direct evidence of metadata from indications of
   possible payload survival. File rescue, where evidence permits it, goes
   to another volume without modifying the source.
4. Only after a complete hypothetical overlay has passed the strict audit,
   rederive the plan against current raw bytes at confirmation, verify the
   target is offline, require a durable rollback journal on another volume,
   check each write, and re-audit the result. Result and rollback must be
   independently qualified after cold restart on disposable fixtures.
5. Where a matching old sector or metadata backup on a separate medium gives
   the missing evidence, a separately labelled assisted **restore** is
   possible in principle. Bind it to the correct partition identity and
   prove no unrelated changes or post-format ownership collisions before
   proposing a write. That is not equivalent to scan-only Unformat.

Before enabling a scan-only writer, qualify at least a real native positive
(for each supported variant, complete old graph and exact independent
reference), a pair of distinguishable preimages with identical observations
where no plan is produced, discarded/overwritten files, metadata reused by
post-format activity, shutdown/restart rollback, and unchanged neighbouring
partitions. A sound refusal is a supported result, not a successful write.

## PFS/3 reference-assisted scope probe

The host now has a read-only scope probe that uses typed evidence from the
normal PFS/3 auditor. Both images must have a complete, clean reserved-map,
directory/anode and data-ownership audit. The current live tree must be
empty and claim no data blocks; the reference must contain live entries.
The tested root options and reserved area geometry must agree. For a
filesystem with stored geometry, the reader offsets must agree with the
stored partition positions. The probe compares the entire selected extent:
even one payload, boot-sector or other non-reserved difference rejects it.
It reports the count of changed reserved sectors and never produces a
journal or authorizes I/O writes.

Host controls cover compact and super-index layouts. Resetting the root
directory and allocation maps on disposable fixtures yielded four or five
changed reserved sectors only. The same structurally clean post-format
fixtures were then modified in an old payload sector or in a boot sector;
both changes caused refusal. A nonempty current tree and cancellation also
produce no result. These are controlled synthetic quick-format effects,
not native PFS3AIO Format results. A real before/after pair and a guarded
transaction with write, cold undo and mount verification are still needed.
SFS needs its own rooted administrative-space scope check; unlike PFS,
its metadata is not qualified merely by restricting it to one prefix.

### Measured deltas on native SFS quick-format pairs

The existing AmigaOS 3.2/SmartFilesystem QA fixtures preserve complete
before, immediately-after-Quick-Format, and after-new-file images.
Comparing the complete 15,872-sector partition showed **exactly nine**
changed sectors on both SFS/0 and SFS/2 immediately after Quick Format,
with no bytes changed outside that partition. Relative LBAs were
0 and 15871 (roots), 2 (ADMC), 3 and 8 (OBJC), 4 (HTAB), 6 (BNDC),
7 (NDC), and 34 (BTMP). The corresponding sector type tags agreed; tags
alone are not sufficient to authorize a write. After the new-file step,
3,072 additional sectors differed (relative range 196–3267). This is
a real positive candidate for independent-reference qualification and a
real negative pair for the post-format-write guard. No source was modified.
