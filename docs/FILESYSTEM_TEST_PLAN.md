# Filesystem copy and resize qualification

This plan covers Smart Copy, Clone and resize, and the shared overwrite
review for OFS/FFS, PFS and SFS. All native test devices use 512-byte
sectors. Filesystem block sizes are listed separately. Test results
from older builds remain in the [staged testing matrix](TEST_MATRIX.md).

## Host and MC68000 checks

Run the host tests and build the application and all filesystem plugins.
The native build requires an AmigaOS SDK and an m68k-amigaos compiler on
`PATH`.

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Debug
cmake --build build-host
ctest --test-dir build-host --output-on-failure

cmake -S . -B build-m68k -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/amigaos-m68k.cmake
cmake --build build-m68k --target dolly-two-window-demo dolly-plugin-probe
```

In the test installation, assign `DOLLY:` to the drawer containing the
executable and its `Plugins` subdirectory. Run `dolly-plugin-probe LOAD`
and expect three compatible descriptors and successful load and unload
for each. The module harness can exercise planning, staging, transfer
ranges and metadata verification on images. The AmigaOS batch below
covers the live handler, Warning Review and device I/O.

## Prepare the AmigaOS batch

- Record the Git commit, executable and plugin SHA-256, emulator version,
  controller, Kickstart and Workbench versions, and the exact filesystem
  handler versions. Use disposable HDF copies and a separate boot volume.
- Use an MC68000 and AmigaOS 2.04 or 2.05 for supported classic layouts.
  Add an AmigaOS 3.2 profile with the appropriate FFS, PFS3AIO and
  SmartFilesystem handlers for long names and the newer layouts. Select
  the target as an RDB partition on a 512-byte device.
- Format sources with their own handlers. Include a directory tree,
  more than one file size, an empty file, and a file spanning several
  filesystem blocks. Record the paths, sizes and hashes. For DOS/4 and
  DOS/5, make enough entries to span multiple directory-cache blocks.
  For DOS/6 and DOS/7, include a long filename and external comment.
- Give each destination a distinct RDB device name. Create disposable
  destinations of identical size, a larger size, and two smaller sizes.
  Choose one smaller partition with all retained blocks inside the
  boundary and another with an occupied tail. For resize, choose a
  destination whose intended metadata placement is also free. Fill
  a neighboring partition with sentinel data and record its hash.

## AmigaOS cases

For each successful copy, confirm that no source data or neighboring
partition changes, verify the destination extent and RDB settings,
reopen or remount using the appropriate handler, compare file hashes
and filesystem-specific metadata, and write and read back a new file.
Use **Verify writes** for one successful case per filesystem family.

| Case | Source and operation | Expected result |
| --- | --- | --- |
| FFS-1 | DOS/0 through DOS/7. Grow and shrink with 512 B, 1 KiB, 2 KiB and 4 KiB filesystem blocks on handlers that support the combination. Start with an empty startup payload. | Root, boot pointer and bitmap agree. OFS payloads, directory-cache entries and long names or comments survive. |
| FFS-2 | Smart Copy on a populated legacy OFS volume and a populated long-name FFS volume. Clone and resize with a nonempty startup payload or occupied tail. | Allocated data copies. Unsupported resize stops before writing, with the reason shown. |
| PFS-1 | Standard PFS/1 roots with RDB DosType PFS/3. Use compact and super-index bitmaps, Smart Copy, grow and shrink. Include a super-index case past 4 GiB on a capable controller. | The allocator reports the expected free space. Existing data remains accessible. A change of bitmap pages and the reserved count can be read back. |
| PFS-2 | PFS/3 with a stored DosEnvec. Smart Copy to the same size at a different start or with a different heads/track geometry. Repeat with resize. | The copy's stored geometry matches the destination. Remount succeeds and the source geometry is unchanged. |
| PFS-3 | PFS/2 root under an RDB DosType of PFS/3, at 512 B, 1 KiB, 2 KiB and 4 KiB where the formatter can produce this layout. Try Smart Copy and Clone and resize with matching and mismatched targets. | Warning Review shows read-only allocation analysis. The target's data and RDB are unchanged. |
| PFS-4 | Shrink with retained, stale and boundary-crossing deleted-file entries. Repeat with malformed reserved allocation or a postponed operation. | Only qualified deleted entries can be omitted from the clone after approval. An unsupported layout or postponed operation stops before the write. |
| SFS-1 | SFS/0 v3 and SFS/2 v4 with 512 B, 1 KiB, 2 KiB and 4 KiB filesystem blocks. Smart Copy at a different partition start and grow and shrink. | Both roots match the destination byte range. The bitmap and free count are consistent. The destination remounts and file contents match. |
| SFS-2 | Shrink with a recycled file beyond the desired end. Exercise direct omission on a qualified layout and cancellation when the review offers a working image. | Dolly reports the limit and the recovered space. An approved omission changes the clone and preserves the source recycle directory. Cancel preserves both selected images. |
| IO-1 | Sector copy or restore into each unmounted PFS and SFS variant, with a readable label and with a damaged label. | Warning Review names the destination, identifies the format and enables **Proceed** after ten seconds. The partition name identifies the target when the label is unavailable. Cancel preserves the destination. |
| IO-2 | Same-sized and mismatched partitions, an overlapping selection, a busy destination, and a missing plugin. | The equal-size workflow offers Smart Copy where supported. Incompatible, overlapping or busy selections block or show the documented review. No unintended writes occur. |
| IO-3 | Run with a mounted source and an eligible destination. Cancel once during preflight, then finish a successful copy with a label conflict and choose the mount option. | Cancel leaves the main window usable and restores source access. The successful copy resolves the chosen conflict and mounts only the intended destination. |
| IO-4 | A controller that reports 512n, 512e or 4Kn, where available. | Dolly accepts 512n and refuses reported physical or logical sizes other than 512 B. Record cases where the driver only reports the logical size as unverified physical geometry. |

For a blocked or cancelled case, compare the destination image with its
pre-test copy. If the test intentionally starts writing before a failure,
also record the written range and whether Dolly leaves the target
offline. Record the filesystem block size, endpoints, observed warnings
and comparison result for each case. Handler support and the mounted
GUI path must be recorded independently of module-harness results.

## Latest automated batch

Application source revision `b261aac`. The host build was configured
from scratch. All 39 CTest cases passed. The MC68000 application and
plugins cross-built successfully. The loader probe checked all three
descriptors and loaded each module under vamos from amitools 0.8.1.

| Module | Cases passed | Independent checks |
| --- | ---: | --- |
| OFS/FFS | 64 | DOS/0 through DOS/7, four block sizes and both resize directions on populated amitools images. Verified payloads, file creation and readback after resize, DOS/4 and DOS/5 cache links, DOS/6 and DOS/7 long names and external comments, and unchanged source hashes. |
| SFS/0 | 12 | Smart Copy, grow and shrink at all four block sizes on AmiPart-created partitions. AmiPart SHRINKINFO accepted the output metadata, and the source hashes matched. |
| SFS/2 | 12 | Smart Copy, grow and shrink at all four block sizes on AmiPart-created partitions. Checked destination root offsets, checksums and bitmap free counts, and unchanged source hashes. |
| PFS/3 | 7 | Two Smart Copy runs with a stored geometry change, two valid compact layouts, and three compact layouts rejected before output creation. Checked stored geometry and allocated ranges in the written copies and unchanged source hashes. |

The AmigaOS cases remain pending for this batch.
