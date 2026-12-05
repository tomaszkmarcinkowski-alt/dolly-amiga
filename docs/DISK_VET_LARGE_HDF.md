# Disk Vet: large HDF compatibility assessment

**Status: feasible with a cooperating file handler; not enabled in Dolly.**
The current Amiga build keeps its verified legacy file-size and seek path.
The portable scanner already accepts 64-bit byte offsets, including a
small RDB partition after the 4 GiB boundary. Neither fact changes the
per-partition budget of 2,097,152 filesystem blocks.

## Which layer has the limit?

| Where the HDF is stored | Evidence | Conclusion for Dolly |
| --- | --- | --- |
| A classic AmigaDOS file handler reached through ordinary `Seek()` and `ExamineFH()` | The [classic dos.library Autodocs](https://developer.amigaos3.net/autodocs/dos.library/) document signed 32-bit file positions and potentially misleading results near the boundary. | Keep the current verified path for files below 2 GiB. Merely upgrading Kickstart or casting a size to 64 bits cannot raise that limit. |
| A Windows folder mapped into WinUAE as an Amiga volume | The [WinUAE directory-handler source](https://github.com/tonioni/WinUAE/blob/f46074378db53d3c1050627590428622e58367dc/filesys.cpp#L7179-L7184) handles the OS4-style 64-bit get-size, set-position and get-position packets. | First candidate for a controlled test on the installed WinUAE. Source support is not proof that the installed build and its guest configuration behave the same. |
| A guest volume using PFS3AIO | [PFS3AIO's build documentation](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/README.md) distinguishes the normal handler from the opt-in large-file variant. The [upstream large-file test](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/tests/largefile64.py) uses the OS4-style 64-bit packet family. | Treat the exact build and volume capabilities as a separate test target. Do not assume that a normal PFS3 volume has the same limit as the optional large-file variant, and do not convert the user's volumes to test this. |

The storage handler above is the one serving the **HDF file**, not the
filesystem inside the HDF. A small OFS/FFS partition can be located beyond
offset 4 GiB in an RDB image stored by a compatible outer handler.

## Proposed acceptance gate

1. Keep the existing read-only path on older/unsupported handlers. For an
   image that cannot be bounded with that path, check capability on the
   actual file handle, not the OS version. The 64-bit operations are
   different DOS packets ([AmigaDOS packet reference](https://wiki.amigaos.net/wiki/AmigaDOS_Packets));
   they are not extra arguments to the legacy `Seek()` call.
2. On the isolated visible WinUAE profile, start with an ordinary
   below-2-GiB image, then synthetic sparse HDFs with selected partitions
   beyond 2 GiB and 4 GiB. Verify the reported length, the exact 64-bit
   position, known bytes at that position, and EOF against host values.
   Audit the intact HDF and refuse a copy truncated by one byte.
3. Check rejected/unsupported replies and prevent fallback to a truncated
   32-bit position after any 64-bit operation fails. Confirm the legacy
   path still handles ordinary images. Verify source SHA-256 before/after;
   no mounts, file resizing, or writes to the HDF.
4. Only after WinUAE verification, consider a separate PFS3AIO test on
   an isolated disposable volume. Keep the old-system baseline and the
   audit footprint unchanged. Neither passing result extends to unrelated
   handlers without evidence.

The host regression already verifies a usable sparse HDF with a partition
beyond 4 GiB and the one-byte truncation case. The native handler test is
pending; do not describe the 2 GiB GUI limit as lifted yet.
