# Dolly documentation

**Alpha 4 prerelease:** [Download the MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.4/Dolly-Alpha4-m68k.zip) · [Revision history](REVISION_HISTORY.md#alpha-4-prerelease) · [Full change list](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.3.10...v0.1.0-alpha.4).

## Use Dolly

- [Operation workflows, step by step](OPERATIONS_EN.md)
- [Installation and paths](INSTALLATION.md)
- [Sheep Inventory and partition-table backups](SHEEP_INVENTORY.md)
- [Surface Scan](SURFACE_SCAN.md)
- [Create Image](CREATE_IMAGE.md)
- [Copy, Restore Image and write safety](DEVICE_WRITE.md)
- [AmigaOS I/O and settings](AMIGA_IO.md)

## Build and maintain Dolly

- [MC68000 build](NATIVE_SMOKE.md) and [test matrix](TEST_MATRIX.md)
- [GUI architecture](GUI_ARCHITECTURE.md)
- [Filesystem plugin API](PLUGIN_API.md)
- [IFF DOLY](IFF_FORMAT.md) and [Dolly Restore Pointer](DLRP_FORMAT.md)
- [RDB parser](RDB_INSPECTOR.md), [nested RDB](MBR_NESTED_RDB.md),
  [MaxTransfer](MAXTRANSFER.md), [DMA safety](DMA_SAFETY.md) and
  [file integrity](INTEGRITY.md)

## Project status

- [Roadmap](ROADMAP.md), [backlog](BACKLOG.md) and [product specification](SPECIFICATION.md)
- [Engineering field notes](ENGINEERING_JOURNAL.md) and [M0 history](SPRINT_M0.md)
- [Public revision history](REVISION_HISTORY.md)
- [GitHub release history](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases)
- [ShapeShifter and HFS feasibility research](SHAPESHIFTER_HFS_RESEARCH.md)


## Alpha 3.10

The [operation guide](OPERATIONS_EN.md) documents operation summaries,
transfer timing and resumption from DLRP checkpoints. [Device writes](DEVICE_WRITE.md)
covers eligibility and verification for resize on supported OFS/FFS, PFS/3
and SFS layouts. The [test matrix](TEST_MATRIX.md) records the full SFS/0
workflow and the SFS/2 recycle-bin checks in FS-UAE. The prerelease page
links to the MC68000 executable, its checksum and a WinUAE test procedure.
[Alpha 3.10 prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.10)
