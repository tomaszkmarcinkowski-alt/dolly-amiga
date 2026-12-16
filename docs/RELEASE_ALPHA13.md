# Dolly Alpha 13 prerelease

Published **16 December 2026** · [GitHub prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.13) · [source at the release tag](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/tree/v0.1.0-alpha.13).

- [MC68000 archive](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha) and [SHA-256 verification file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha.sha256). Extract into a fresh drawer with the bundled plugins and catalogs.
- [Localization changes since Alpha 12](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-localization-delta.txt) and [full 1,153-ID review table](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-localization-review.tsv). The published delta lists **27** changed entries.
- The [host CI for the tag](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/actions/runs/49800828080) passed. The separate [desktop image-tool workflow](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/actions/runs/49800828156) passed on Windows and Ubuntu; the macOS job was cancelled before it ran. No macOS artifact is claimed here.

The archives below labelled *earlier baseline* or *integrated* are test
evidence, not alternative downloads. Native qualification used disposable
copies in WinUAE, not physical disks or an AmigaOS 2.x runtime.

## Changes / Lista zmian

- **Clone and Resize:** Moves verified data and metadata when cloning onto
  smaller supported OFS/FFS, PFS/3, SFS/0 and SFS/2 layouts. Added wider
  OFS/FFS block-size coverage, larger PFS/3 sources and multilevel SFS
  extent trees. The desktop tool can also shrink supported offline flat
  SFS images. Classic HFS can use the existing guarded high-address
  ShapeShifter 3.20+ DeviceDisk path.
- **Disk Vet:** Classic HFS repairs recheck the reviewed bytes before
  committing. An optional metadata backup supports verified recovery to a
  new image for supported flat DOS/0–3 volumes. Unformat still works
  without a backup.
- **Interface:** Warning Review has a draggable 25/75 divider, independently
  scrolling details and a fixed action footer. Warning titles use
  the normal list inset. Windows calculate fit from the current font
  and labels; Dolly retries with Topaz/8 or explains why a window cannot fit.

- **Klonowanie ze zmianą rozmiaru:** przenoszenie danych i metadanych na
  mniejszy cel. Poszerzono obsługę OFS/FFS, PFS/3 i SFS, dodano zmniejszanie
  płaskich obrazów SFS w narzędziu desktopowym oraz ścieżkę HFS Standard
  dla partycji położonych poza 4 GiB w ShapeShifterze 3.20+.
- **Disk Vet:** ponowne sprawdzenie danych przed naprawą HFS oraz opcjonalny
  backup metadanych i odzyskiwanie do nowego obrazu dla płaskich wolumenów
  DOS/0–3. Unformat nadal działa bez backupu.
- **Interfejs:** domyślny podział 25/75, przeciągana belka i przewijane
  szczegóły w Warning Review ze stałym dolnym rzędem. Etykiety listy bez zbędnych wcięć, dobór
  rozmiaru okien do czcionki i awaryjne użycie Topaz/8.

This is not defragmentation. Native relocation still requires qualified
layouts and isolated units with matching Dolly and plugin versions. HFS+
and HFSX are not resized in place or cloned at a different size while
preserving their filesystem type.

[Block relocation design](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/BLOCK_RELOCATION.md) ·
[PFS/3 limits and validation](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_PFS_RELOCATION_WRITER.md) ·
[SFS limits and validation](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_SFS_RELOCATION_NATIVE.md) ·
[Localization](LOCALIZATION.md)

## Qualification protocol

1. Build the ordinary MC68000 executable, matching filesystem plugins and
   catalogs. Run strict host tests, plugin checks and the localization delta
   from the Alpha 12 tag. Use the same native binary and plugins for all
   emulator tests; an opt-in preview is not a substitute.
2. On disposable, separately attached RDB images in one visible WinUAE
   instance, run Clone and Resize first with Cancel, then with Proceed.
   Keep the source host-read-only. Check all original source bytes, the
   target partition map and the sectors outside the target partition.
   Compare the written partition to the expected output. Use
   `tools/verify_clone_relocation.py`; keep before/after artifacts separate.
3. For OFS/FFS, PFS/3, SFS/0 and SFS/2, mount a separate copy of the exact
   written result in AmigaOS and compare relocated file content. Test PFS/3
   with a natively formatted source, not just with the synthetic projection
   test. Record formatter, filesystem variant, geometry and any limits.
4. Only then finalize the test matrix and package manifest. Do not infer
   physical-controller or AmigaOS 2.x coverage from WinUAE. Keep
   defragmentation and unsupported cases outside the release claims.

## Earlier baseline package (superseded for publication)

`Dolly-Alpha13-candidate-b7db669-m68k.lha`, SHA-256
`fd7d76eb93fc4582e988e52fad0e00d246d621fd88d1783238089cc5ebdcd70c`.
The archive passed its internal CRC check; all 21 extracted files match
the staged binaries and catalogs (verified with the separate CRC32
manifest). It includes matching MC68000 Dolly and all six plugins, both
Polish catalog variants and the two Czech catalog directory forms.
The five changed labels are tracked in the separate translation delta.

For this candidate, 92/92 strict host tests passed. All four native
transfer cases passed with disposable RDB hardfiles and Kickstart 47.115
in WinUAE: [OFS/FFS](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/BLOCK_RELOCATION.md),
[PFS/3](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_PFS_RELOCATION_WRITER.md) and
[SFS/0 and SFS/2](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_SFS_RELOCATION_NATIVE.md). OFS/FFS and PFS/3
passed detached cold reads; both final SFS hardfiles matched the earlier
cold-read outputs byte for byte. This does not certify external devices,
physical media or AmigaOS 2.x.

## Integrated qualification

Stock `6543d29` passed 94 host tests and built for MC68000 with matching
plugins. Its private LHA round-tripped all 21 files, including 12 catalog
variants with 1,153 message IDs. The Alpha 12 comparison changed 23
localization entries. The final three-dot Warning Review grip passed
the native 640×256 Topaz/8 drag, alignment and Cancel checks.

The expanded SFS/0 and SFS/2 multilevel 512-byte cases matched their
complete transfer oracles and cold-mounted independently with zero
errors; moved 32 KiB files matched the expected contents. The native
1 KiB formatting experiment was refused by the available Format command
with “packet request type unknown”; neither scratch image changed.
That error did not establish a block-size limit. With the matching
classic SFSformat and SFS/0 1.279 handler, a 1 KiB scratch volume
formatted and cold-mounted natively, and both test files read back
byte for byte. An offline projection also relocated the 32 KiB tail
file and passed independent structure and payload checks. Neither
result enables the wide native writer, which remains disabled.

The approved DOS/7 2048-byte-block WinUAE transfer matched the full
independent target oracle and preserved every byte outside the selected
region. A detached cold mount returned the 125,500-byte payload with its
long name and comment unchanged. Revised German labels were checked in
WinUAE on stock 4935b2d: the three frames measured 190/191/191 px at
640×256 Topaz/8 without widening the controls.

The combined MC68000 executable completed 94 host tests and reproduced
all six plugin and twelve catalog binaries from the earlier integrated build.
In WinUAE 68000 at 640×256 Topaz/8, actual DOS/7 Clone and Resize showed
three warning rows, scrolled the details, preserved selection through a
divider drag, and left both whole disks unchanged on Cancel. The final
stock build confirmed the 25/75 default and the fixed bottom action row.
A separate approved run with the same executable wrote the exact previously cold-read
target image, including unchanged RDB/guard partitions and all bytes
outside the destination, while leaving the source unchanged. The packaged
archive round-trips all 21 files and all 1,153 catalog message IDs.

On the same executable, Disk Vet found no issues on the read-only DOS/1
reference. From its matching metadata backup and quick-formatted copy,
Disk Vet recovered to a new image. The recovered image matched the
original byte for byte; the source and backup hashes were unchanged.

The offline 1 KiB SFS/0 projection was mounted read-only in WinUAE. Both
32 KiB files, including the relocated tail, matched the original payloads
with zero native errors and no changes to the image. This is native
readback of a host-produced image, not qualification of native Dolly writes
with wider SFS allocation blocks.
