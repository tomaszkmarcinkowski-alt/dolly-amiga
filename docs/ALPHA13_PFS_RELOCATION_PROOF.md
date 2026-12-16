# Alpha 13: preliminary PFS/3 relocation preview

Historical prototype notes. Current default (writer) and the separate
QA-only preview toggle are described in [the writer notes](ALPHA13_PFS_RELOCATION_WRITER.md).

The optional projection is compiled only into the Disk Vet host test
executable, not the application. It opens a borrowed, read-only view;
it neither creates a target nor writes the source. It supports compact and super-index
PFS/1 with 512-byte sectors, up to 8,192 sectors and 256 regular-file
extents, fixed metadata, and no deleted-directory history or stored
volume geometry. Unmet limits or inconsistent evidence refuse the
preview. The caller must keep the original source isolated and open
until it closes the projection.

The complete ownership audit records each regular-file extent and its
AB data-address field, requiring resolved allocation and reserved
ownership. The planner selects disjoint destinations for whole extents.
The preview redirects payload on demand and retains only a move table
and up to 128 sparse metadata blocks (at most 128 KiB of patch bytes).
Bitmap and AB updates, zeroed vacated ranges, and the existing PFS
resize overlay compose without copying the complete input or output.
The entire graph and the resulting shortened graph are both audited
before exposing the view. Closing the view releases internal readers
but never closes the original input.

Fixtures cover compact bitmap-page removal, unchanged bitmap page
count, whole relocation of an extent straddling cutoff, payload/order
preservation through a multi-anode file, and withholding a preview for
insufficient space, unknown owner, and missing bitmap page. Tests
verify zero payload reads during planning/audits, out-of-order streaming
reads crossing relocation boundaries, source usability after closing
the preview, and full input byte equality.

Production integration remains gated on a caller holding verified
source isolation for the entire transfer, approved distinct target and
safe commit/readback workflow, and independent WinUAE verification using
a PFS3AIO-created image. Do not enable this route on stored-geometry or deleted-directory
sources until separately qualified. Super-index host qualification
does not substitute for a native image.

For a disposable, offline HDF, manually invoke the host test binary:

```text
test-disk-vet --preview-pfs-relocation IMAGE START_LBA SOURCE_BLOCKS TARGET_BLOCKS
```

All counts are decimal 512-byte sectors. This entry point creates no
image or target file. A successful response verifies the projected
metadata, not a byte-for-byte transfer of file contents.

### Super-index host fixture

A selected 128-sector partition uses 1024-byte reserved blocks and a
rooted EX→SB→IB→AB anode lookup. Its regular file's sector 126 must move
to sector 20 for a 96-sector projection. The fixture checks the payload,
the rewritten AB address and untouched second half of the 1024-byte
metadata block, and all bytes of the original source. Both a broken
SB→IB reference and invalid stored geometry refuse to expose a view.

### Independent native fixture recipe (not yet run)

Use a disposable copy of the blank 4,128-sector raw HDF and a separate
native QA descriptor. Model one head, 32 blocks per cylinder, 512-byte
sectors and partition cylinders 1–128, giving start LBA 32 and length
4,096. Use the QA-only PFS3AIO formatter compiled with default deleted
directory creation suppressed; the format-time patch leaves deleted
directory support in the handler. Keep original configurations
unchanged and never use this formatter on a real device.

Quick format the disposable volume, then copy distinct head, filler,
and tail files in order; delete only filler and flush/unmount. Confirm
the tail really has allocated blocks beyond the proposed cutoff and
that enough audited free space remains below it. Compare original
source and projected hashes and independently mount only disposable
outputs when a native test runner exists. The read-only host preview
takes LBA 32, 4,096 source sectors, and a target sector count chosen
from the actual census. It does not construct an RDB, write a target,
or verify native mounting. Windows attachment in this pass was
read-only and no emulator instance was started or modified.
