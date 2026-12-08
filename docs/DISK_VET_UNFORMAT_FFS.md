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
and select **Actions > Review Unformat**. This mode requires a trusted raw
image of the *partition*, produced before the quick format. A whole RDB
disk image is not the reference accepted here. The selected OFS/FFS volume
and its reference must have the same size, boot sector, root sector
location and inline bitmap page list. Both audits must be complete and
clean. The selected volume's root must be empty and the reference must
contain live entries. All other bytes, including payload and unowned
space, must match. A previous backup is evidence only if it represents
the intended state; no name or timestamp is used as proof.

The proposal writes only rooted bitmap pages, then the root, after explicit
approval. A durable, read-back-verified DVM3 journal on another volume is
mandatory. Dolly rederives the exact plan from both retained sources and
checks the entire offline disk fingerprint before use. The normal Disk Vet
repair route cannot apply an Unformat journal. **Undo Unformat**, including
after restart, requires the DVM3 file and the same pre-format partition image.
Dolly restores only exact before/after sector states; unknown or torn
bytes fail closed. Keep the disk unmounted until the action is verified.

Coverage is DOS/0 through /3, 512-byte blocks, inline bitmap pages and
unchanged geometry. This deliberately rejects some otherwise recoverable
volumes if their format changed other blocks. DOS/4–7, extended bitmap
lists and SFS/PFS are outside this writer. Scan-only evidence may help with
read-only reporting or file export to another volume but does not authorize
a write on its own.

Host test `unformat_ffs_proof`: four variants, exact overlay and selected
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
