# Disk Vet: evidence-assisted OFS/FFS Unformat

Status: candidate feature, not released. The MC68000 build and host tests
pass. WinUAE AmigaOS 3.1 and 3.2 apply and cold undo passed for DOS/1.

Quick format can replace the root's hash table and allocation bitmap without
erasing the file headers and payload. The same readable header can therefore
represent a live pre-format file or a file deleted earlier. A valid header
checksum, a complete file chain and a clean reconstructed allocation map do
not disambiguate these cases. FFS payload is opaque to the metadata audit;
being readable or currently unallocated does not prove its old content.

Choose **Disk Vet > Unformat OFS/FFS**, select an offline RDB disk/partition,
and select **Actions > Reference actions > Restore reference**. This mode requires a trusted raw
image of the *partition*, produced before the quick format. A whole RDB
disk image is not the reference accepted here. The selected OFS/FFS volume
and its reference must have the same size, boot sector, root sector
location and inline bitmap page list. Both audits must be complete and
clean. The selected volume's root must be empty and the reference must
contain live entries. All other bytes, including payload and unowned
space, must match. For directory-cache variants DOS/4 and DOS/5, the
empty post-format root cache may also be replaced, but only when both
roots refer to the same cache sector and both filesystem audits accept
its ownership and contents. Subdirectory cache blocks, file comments,
and any extended portions of the old root cache must remain unchanged. A previous backup is evidence only if it represents
the intended state; no name or timestamp is used as proof.

The proposal writes only rooted bitmap pages and an eligible root cache,
then the root, after explicit approval. A durable, read-back-verified DVM3 journal on another volume is
mandatory. Dolly rederives the exact plan from both retained sources and
checks the entire offline disk fingerprint before use. The normal Disk Vet
repair route cannot apply an Unformat journal. **Undo Unformat**, including
after restart, requires the DVM3 file and the same pre-format partition image.
Dolly restores only exact before/after sector states; unknown or torn
bytes fail closed. Keep the disk unmounted until the action is verified.

Coverage is DOS/0 through /7, 512-byte blocks, inline bitmap pages and
unchanged geometry. This deliberately rejects some otherwise recoverable
volumes if their format changed other blocks. Extended bitmap lists and SFS/PFS are outside this writer. Scan-only evidence may help with
read-only reporting or file export to another volume but does not authorize
a write on its own.

Host test `unformat_ffs_proof`: eight variants, exact overlay and selected
partition bounds; two prior histories with an identical post-format image;
already nonempty destination, changed FFS payload despite a clean metadata
audit, corrupt/missing reference and cancellation; DVM3 apply, freshly
decoded undo, abrupt interruption and torn-sector refusal. Also checks no
write with a wrong reference, a registered/active target, a missing durable
journal, or a change outside the selected partition.

## WinUAE 3.1 and 3.2

On AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), the GUI used the offline ROM IDE
target, a write-protected pre-format partition image, and a separate
writable journal drawer. The target was based on a native DOS/1 partition
with its root hash table reset and its allocation map set to an empty
volume (controlled quick-format effect, not a fresh native Format command).
Apply changed only the two expected sectors (bitmap 1145, root 1144) and
matched the entire pre-format HDF byte-for-byte. The 3,072-byte DVM3
journal and reference were accepted on a fresh emulator launch and the
entire HDF matched the post-format original after Undo Unformat.

The 3.1 fixture was padded to 16 MiB for ROM IDE geometry; the partition
data and expected two mutations were identical. Whole-file comparisons
included the trailing padding. The read-only reference, both ADF control
inputs, and all packaged binaries/plugins retained their hashes.

## DOS/4–7 host qualification

On four additional controlled quick-format cases based on native
Amiga-created partitions, applying the exact proposal to an in-memory
overlay reproduced each complete disk image byte for byte. DOS/4 and DOS/5
changed LBAs 1130 (root cache), 1145 (bitmap) and 1144 (root), with a 4,608-byte
DVM3 journal. DOS/6 and DOS/7 changed only 1145 and 1144, with a 3,072-byte
journal. A changed subdirectory cache or external comment is explicitly
rejected. Synthetic RDB transaction tests cover apply, freshly decoded undo,
interruption, and torn-sector refusal across all eight variants.

### DOS/4–7 in WinUAE

The pre-PFS-probe candidate (`ef95fd7` code; executable SHA-256
`f4723dfc49589d241df38054908dfb96f5a3d0fa1d353b8e6f845e5601843f76`)
passed all eight GUI apply/cold-undo cycles: DOS/4, /5, /6 and /7 on both
3.1 and 3.2. All sixteen whole-image comparisons matched their expected
states exactly. DVM3 journal sizes were 4,608 B for cached DOS/4 and /5
and 3,072 B for DOS/6 and /7. Reference HDFs, fixtures, and packaged
binaries were unchanged. The test material uses controlled
quick-format effects on native filesystem images.
