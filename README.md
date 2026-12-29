# 🐑 Dolly — Disk Imaging, Cloning & Recovery for Amiga

Dolly is a disk imaging, cloning and diagnostics utility for classic Amiga computers. The native interface uses Intuition and GadTools and targets MC68000 and AmigaOS 2.04 or later.

[Dolly Alpha 13 prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.13) · [Download MC68000 LHA](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha) · [SHA-256](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha.sha256) · [Changes since Alpha 12](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.12...v0.1.0-alpha.13)

[Installation](docs/INSTALLATION.md#install-dolly-alpha-13) · [Release notes / Lista zmian](docs/RELEASE_ALPHA13.md) · [Revision history](docs/REVISION_HISTORY.md#alpha-13-prerelease)

## What's new in Alpha 13

- **Clone and Resize:** Moves verified data and metadata when shrinking supported OFS/FFS, PFS/3 and SFS/0 or SFS/2 layouts. Added guarded high-address Classic HFS cloning for ShapeShifter and offline flat SFS shrink in the desktop tool.
- **Disk Vet:** Rechecks reviewed Classic HFS metadata before repair. Optional Unformat metadata backup supports verified recovery to a new image from eligible flat DOS/0–3 images. Unformat does not require the backup.
- **Interface:** Draggable divider and scrolling details in Warning Review. Improved window fit, a Topaz/8 fallback, and clearer messages for windows that are too large. Shorter German labels keep the main controls aligned.

The new native SFS relocation path requires 512-byte filesystem blocks.
No physical-Amiga or AmigaOS 2.x runtime qualification is claimed for Alpha 13.
The separate **Alpha 13 I/O Test 13.3** candidate adds global read retries and opt-in zero-fill recovery for raw imaging and sector copy, and distinguishes confirmed media faults from transport and ambiguous device failures. See [I/O test release notes](docs/RELEASE_ALPHA13_IO_TEST.md) and [I/O recovery settings](docs/AMIGA_IO.md#global-read-retry-and-damage-tolerant-imaging-io-test-build). Physical SCSI and native runtime validation are still pending.

Work on copies. See [supported configurations and limits](docs/RELEASE_ALPHA13.md).

## What's new in Alpha 12

- **Macintosh disks:** Check and repair specific Classic HFS metadata faults in Disk Vet. Convert eligible HFS+ volumes to HFS Standard, choose an existing System Folder for startup, or clone a supported HFS volume to a different size.
- **ShapeShifter and APM:** Work with FileDisks, dedicated DeviceDisk partitions and supported whole APM disks. Dolly warns when a layout requires Laine Jones's ShapeShifter 3.20 or newer.
- **Interface:** More room for device and partition details, clearer lists, and related warnings gathered in Warning Review.
- **Localization:** Optional AmigaOS catalogs with first-pass machine translations in seven languages. Polish has AmigaPL and ISO-8859-2 editions. English is always available. See [localization and font setup](docs/LOCALIZATION.md).

Classic Mac OS support targets versions through 8.1. Hardware and AmigaOS 2.x were not qualified for this release. Use backups and disposable targets for testing writes.

## What's new in Alpha 11

- Disk Vet can selectively undo Quick Format in place without a pre-format image on eligible OFS/FFS (DOS/0–7), SFS/0, SFS/2 and PFS/3 partitions.
- The review shows what Dolly can recover from surviving metadata. Dolly refuses unclear ownership and unsupported layouts; it cannot restore every file or undo a full format. In particular, raw non-empty FFS candidates are not restored when ownership cannot be proved.
- In-place Unformat inhibits the volume and writes ABRT before changing filesystem structures. The normal signature is restored only after the resulting structures check out. An interrupted write can be resumed with a matching external IFF, or restarted without that file if Dolly can still verify a fresh plan from surviving metadata.
- Validate OFS/FFS audits reachable directories and file blocks even when the allocation bitmap is invalid. The scan does not write.
- Qualification: host tests, MC68000 build, and documented WinUAE tests on disposable copies. No physical-Amiga or AmigaOS 2.x runtime qualification for this prerelease. Keep a backup and test on copies first.

## What's new in Alpha 9

The main program still handles device I/O, confirmations, verification and
undo. Optional modules are now grouped by responsibility: one each for OFS/FFS,
SFS and PFS/3, plus Diagnostics (Surface Scan and Information) and RDB
Recovery. Undelete uses the same OFS/FFS module as Disk Vet.

Missing or incompatible plugins disable the affected actions once their
dependency is known. The other features remain usable. If Dolly discovers
the problem at launch of an action, the Intuition requester names the plugin
and shows the detected and required interface versions.

Use the matching modules from a fresh installation drawer. See the
[installation guide](docs/INSTALLATION.md#install-dolly-alpha-9) and
[qualification notes](docs/TEST_MATRIX.md#alpha-9-qualification).

## What's new in Alpha 8

- **Disk Vet** audits supported OFS/FFS, SFS/0, SFS/2 and PFS/3 images, disks, partitions and logical devices. It can write verified fixes to a new image or, for eligible offline RDB disks and partitions, repair in place.
- **Unformat** can rebuild selected OFS/FFS files into a new FFS HDF, and recover SFS/0, SFS/2 and PFS/3 to a new HDF when a trusted pre-format reference proves the exact change. [OFS/FFS file selection](docs/DISK_VET_UNFORMAT_REBUILD_HDF.md) · [SFS/PFS reference-assisted recovery](docs/DISK_VET_UNFORMAT_REFERENCE_GUI.md).
- **Targeted filesystem repairs** include OFS/FFS bitmap, checksum, directory cache and comment fixes under specific conditions; SFS root or corroborated bitmap fixes; and correction of the PFS/3 free-data counter. See the [repair coverage matrix](docs/DISK_VET_REPAIR_COVERAGE.md) for precise limitations.
- **Copy → File to File** converts supported disk images to a different encoding, checks size limits up front and verifies the new output before publication to its final filename.

Work with copies, not the only copy of your data. A persistent journal on a separate volume is required for multi-sector in-place writes. AmigaOS 3.1 and 3.2 were tested in WinUAE. Physical Amiga and AmigaOS 2.x execution were not tested.

## Screenshots

These screenshots are from the previous Alpha 7 in WinUAE; each caption identifies the recorded view.

![Dolly Alpha 7 main window](docs/screenshots/alpha7-main.png)

![Dolly Alpha 7 Sheep Counter during Surface Scan](docs/screenshots/alpha7-sheep-counter.png)

![Dolly Alpha 7 scrollable Surviving PART review](docs/screenshots/alpha7-rdb-surviving-part.png)

![Dolly Alpha 7 Undelete selection](docs/screenshots/alpha7-undelete-selection.png)

## Features

Native device I/O requires 512-byte sectors. Dolly rejects devices that
report a different logical or physical sector size. Classic drivers that
report only a 512-byte logical sector size remain usable.

| Feature | Current scope |
| --- | --- |
| Information | Inspect device geometry and RDB/MBR partitions, copy details to the clipboard, export partition-table backups and restore RDB on supported offline targets. |
| Surface Scan | Read-only scan of a selected sector range with retries, LBA/CHS reporting and an exportable log. |
| Create Image | Write staged RAW, HDF or IFF DOLY images, with split output available in IFF DOLY. Resume single-file images from a verified DLRP checkpoint through **Project → Resume operation...**. DOLY offers raw, Fast (PackBits) and Compact (LZSS/PackBits) modes. |
| Restore Image | Write RAW/HDF or single-file and split IFF DOLY images to a whole device or in-range RDB partition. Size differences and layout discrepancies require explicit confirmation. **Resume operation...** also accepts Restore and sector-copy checkpoints. |
| Image conversion | Use Copy → File to File to convert between supported image formats, subject to destination size and format checks. |
| Disk Vet | Audit supported images, disks, partitions and logical volumes; repair selected OFS/FFS, SFS, PFS/3 and Classic HFS metadata. Detached Classic HFS FileDisks can use an external [repair journal](docs/HFS_THREAD_JOURNAL.md) for a proven two-sector catalog repair. See the [repair coverage matrix](docs/DISK_VET_REPAIR_COVERAGE.md). |
| Sector-to-sector Copy | Copy equally sized whole devices or in-range RDB partitions, with optional read-back verification. A verified non-hybrid Macintosh APM disk can also be cloned to a larger target without changing the tail. |
| Smart Copy | Copy allocated blocks between compatible RDB partitions with OFS/FFS, supported PFS/3, SFS/0 or SFS/2 layouts. SFS requires a clean transaction marker and equal-sized partitions. SFS/0 version 3 and SFS/2 version 4 support 512-, 1024-, 2048- and 4096-byte filesystem blocks. Partition and Logical device selections can be mixed. |
| Clone and resize | Supported OFS/FFS (DOS/0 through DOS/7), PFS/3 and SFS layouts may relocate live data when shrinking. The new native SFS relocation path requires 512-byte filesystem blocks; other SFS resize and Smart Copy modes have separate limits. See the [Alpha 13 release notes](docs/RELEASE_ALPHA13.md) for verified layouts and refusals. Equal-size compatible partitions offer a switch to Smart Copy. |
| ShapeShifter | Copy between Macintosh RAW FileDisks, dedicated DeviceDisk partitions and complete APM disks. Use a user-supplied driver template when building a whole Macintosh disk. Qualified HFS Standard volumes can be resized; qualified HFS+ can convert to HFS Standard with Roman or Central European names and Classic startup metadata for Mac OS 8.1. [ShapeShifter guide](docs/SHAPESHIFTER_HFS_RESEARCH.md). |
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

Download the MC68000 LHA, extract it to a new drawer on your Amiga,
and launch Dolly from Workbench or Shell. Keep the matching filesystem
modules in the Plugins drawer and optional translations in Catalogs.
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
