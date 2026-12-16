# Dolly documentation

**Alpha 13 prerelease:** [Download the MC68000 LHA](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha) · [SHA-256](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha.sha256) · [Release notes and tested limits](RELEASE_ALPHA13.md) · [Revision history](REVISION_HISTORY.md#alpha-13-prerelease).

For release-specific code and detailed engineering notes, use the [Alpha 13 tag](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/tree/v0.1.0-alpha.13).

## Use Dolly

- [Operation workflows, step by step](OPERATIONS_EN.md)
- [Install Alpha 13](INSTALLATION.md#install-dolly-alpha-13)
- [Alpha 13 changes and workflows](OPERATIONS_EN.md#changes-in-alpha-13)
- [Localization and catalog encodings](LOCALIZATION.md)
- [Information and partition-table backups](INFORMATION.md)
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


## Historical note: Alpha 3.10

The [operation guide](OPERATIONS_EN.md) documents operation summaries,
transfer timing and resumption from DLRP checkpoints. [Device writes](DEVICE_WRITE.md)
covers eligibility and verification for resize on supported OFS/FFS, PFS/3
and SFS layouts. The [test matrix](TEST_MATRIX.md) records the full SFS/0
workflow and the SFS/2 recycle-bin checks in FS-UAE. The prerelease page
links to the MC68000 executable, its checksum and a WinUAE test procedure.
[Alpha 3.10 prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.10)
