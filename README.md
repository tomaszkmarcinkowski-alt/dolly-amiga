# 🐑 Dolly — Disk Imaging, Cloning & Recovery for Amiga

Dolly is a disk imaging, cloning and diagnostics utility for classic Amiga computers. The native interface uses Intuition and GadTools and targets MC68000 and AmigaOS 2.04 or later.

[Dolly Alpha 7 prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.7) · [Download MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.7/Dolly-Alpha7-m68k.zip) · [SHA-256](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.7/Dolly-Alpha7-m68k.zip.sha256) · [Full change list](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.6...v0.1.0-alpha.7)

[Installation](docs/INSTALLATION.md#install-dolly-alpha-7) · [Revision history](docs/REVISION_HISTORY.md#alpha-7-prerelease) · [Package verification](docs/TEST_MATRIX.md#alpha-7-qualification) · [Previous release: Alpha 6](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.6)

## What's new in Alpha 7

- [RDB Recovery](docs/OPERATIONS_EN.md#rdb-recovery) shows surviving PART evidence in a resizable, read-only list. The prompt, no-write notice and decision buttons stay visible while the evidence scrolls. Accepting a record adds it to the draft; it does not authorize a write.
- The main window, Sheep Counter, Disk Vet, RDB Recovery and Undelete share a progress-bar update to reduce flicker. The caption stays centered over the fill and is dimmed when the bar is inactive. Older graphics libraries and insufficient graphics memory use a direct drawing fallback.

See the [test matrix](docs/TEST_MATRIX.md#alpha-7-qualification) for the scope of emulator checks. Work with copies, not the only copy of your data.

## Screenshots

All views below are from the released Dolly Alpha 7 running in WinUAE on AmigaOS 3.1 or 3.2.

![Dolly Alpha 7 main window with controls grouped by purpose](docs/screenshots/alpha7-main.png)

*The main window groups operation, source, destination, controls and status.*

![Dolly Alpha 7 Sheep Counter with its sector grid and progress bar](docs/screenshots/alpha7-sheep-counter.png)

*Sheep Counter during Surface Scan on AmigaOS 3.1. Completed blocks and the live transfer rate are visible.*

![RDB Recovery showing the resizable Surviving PART review and its scrollbar](docs/screenshots/alpha7-rdb-surviving-part.png)

*Surviving PART lists the recovered descriptor fields. Its two decision buttons remain visible below the evidence.*

![Dolly Alpha 7 Undelete view with found files and files selected for recovery](docs/screenshots/alpha7-undelete-selection.png)

*Undelete lets you select individual files before choosing a destination on another volume.*

## Features

Native device I/O requires 512-byte sectors. Dolly rejects devices that
report a different logical or physical sector size. Classic drivers that
report only a 512-byte logical sector size remain usable.

| Feature | Current scope |
| --- | --- |
| Sheep Inventory | Inspect device geometry and RDB/MBR partitions, copy details to the clipboard, export partition-table backups and restore RDB on supported offline targets. |
| Surface Scan | Read-only scan of a selected sector range with retries, LBA/CHS reporting and an exportable log. |
| Create Image | Write staged RAW, HDF or IFF DOLY images, with split output available in IFF DOLY. Resume single-file images from a verified DLRP checkpoint through **Project → Resume operation...**. DOLY offers raw, Fast (PackBits) and Compact (LZSS/PackBits) modes. |
| Restore Image | Write RAW/HDF or single-file and split IFF DOLY images to a whole device or in-range RDB partition. Size differences and layout discrepancies require explicit confirmation. **Resume operation...** also accepts Restore and sector-copy checkpoints. |
| Sector-to-sector Copy | Copy equally sized whole devices or in-range RDB partitions, with optional read-back verification. |
| Smart Copy | Copy allocated blocks between compatible RDB partitions with OFS/FFS, supported PFS/3, SFS/0 or SFS/2 layouts. SFS requires a clean transaction marker and equal-sized partitions. SFS/0 version 3 and SFS/2 version 4 support 512-, 1024-, 2048- and 4096-byte filesystem blocks. Partition and Logical device selections can be mixed. |
| Clone and resize | Prototype for OFS/FFS (DOS/0 through DOS/7), PFS/3 with compact or super-index bitmaps, and supported SmartFilesystem layouts. SFS/0 version 3 and SFS/2 version 4 can grow or shrink with 512-, 1024-, 2048- and 4096-byte filesystem blocks. Dolly can omit verified SFS recycle-bin files on the clone during shrink. Experimental PFS/3 cleanup can omit verified deleted entries from the clone when they block shrink, after timed confirmation. Equal-size compatible partitions offer a switch to Smart Copy. |
| ShapeShifter | Import a Macintosh FileDisk into a dedicated RDB partition with a user-supplied driver template. Export a virtual disk or eligible HFS-family volume as a single RAW file. [ShapeShifter guide](docs/SHAPESHIFTER_HFS_RESEARCH.md). |
| Sheep Counter | Open the resizable Details window during an operation for the sector grid, block and error counts, and the log when available. Its progress bar shows the elapsed time and live transfer rate when space permits. |

Dolly reviews warnings before raw transfers and checks related AmigaDOS
filesystems. It attempts to inhibit raw sources and take filesystems in the
destination range offline. Operation summaries report processed data and timing.
For supported filesystems, the Smart Copy summary can rename and mount the
verified destination. See the [operations guide](docs/OPERATIONS_EN.md#smart-copy)
for the handler and configuration requirements.
Use disposable media for alpha write tests. See [device writes](docs/DEVICE_WRITE.md)
for size mismatch consequences and [the test matrix](docs/TEST_MATRIX.md)
for the boundary between host tests, cross-builds and native runtime evidence.

The desktop resize tool produced verified DOS/3 images at 95 MiB and 400 MiB.
FS-UAE also verified a native DOS/3 resize with bitmap relocation and checked
that writes left the source and destination RDB intact.

The complete SFS/0 shrink workflow passed in FS-UAE, including GUI partition
selection, cancellation, a confirmed write, and mounting and checking the
clone after reboot. SFS/2 recycle-bin handling was also checked with linked
administrative maps and an allocated hash table.

Smart Copy on AmigaOS 3.2 was verified in WinUAE by booting from the
destination and mounting the renamed volume after reboot with RDB mode enabled.

## Getting started

Download the MC68000 ZIP, extract it to a new drawer on your Amiga,
and launch Dolly from Workbench or Shell. Keep Dolly.info beside the
executable and the optional filesystem modules in the Plugins drawer.
Use the operation, source and destination selectors in the main window.
Settings holds font, I/O and destination mounting options. See [installation](docs/INSTALLATION.md)
and [AmigaOS I/O](docs/AMIGA_IO.md) for runtime details.

Build and test the portable tools on a host:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

See [native build instructions](docs/NATIVE_SMOKE.md) for the MC68000 toolchain.
The [filesystem plugin API](docs/PLUGIN_API.md) documents the module format and operation lifecycle.

## Documentation

- [Operation workflows, step by step](docs/OPERATIONS_EN.md)
- [Filesystem copy and resize test plan](docs/FILESYSTEM_TEST_PLAN.md)
- [User and developer documentation](docs/README.md)
- [AmigaDOS-style syntax for the auxiliary commands](docs/AMIGADOS_CLI.md)
- [Roadmap](docs/ROADMAP.md), [backlog](docs/BACKLOG.md) and [GitHub Issues](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues)
- [Contributing](CONTRIBUTING.md) and [MIT License](LICENSE)

## Goals

- Support classic AmigaOS on baseline MC68000 without an FPU or MMU.
- Fully resolution, font size and aspect ratio aware GUI with resizable windows.
- Extend image and recovery support with resumable transfers,
  filesystem-aware copying and resizing, and controlled Disk Vet repair.
