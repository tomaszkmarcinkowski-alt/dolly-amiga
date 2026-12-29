# Installation and directory conventions — Dolly

## Install Dolly Alpha 13 I/O Test 13.3 (test candidate)

Extract `Dolly-Alpha13-IO-Test-13.3-m68k.lha` to a **fresh** Amiga
drawer. Keep Dolly, all six matching plugins, Catalogs and CatalogVariants
together. The default `Dolly.info` is the approved GlowIcons variant; optional
Standard and MagicWB tool icons are in `Icons/`. These existing icon assets
were checked structurally but not requalified at runtime for this candidate.
Copy existing preferences to a separate file before using this build; see
[the I/O test notes](RELEASE_ALPHA13_IO_TEST.md). Do not use the test package
as a verified backup tool until native and physical SCSI qualification.

## Install Dolly Alpha 13

1. Download the [MC68000 LHA](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha)
   and [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-m68k.lha.sha256).
   Verify with `sha256sum -c Dolly-Alpha13-m68k.lha.sha256`, then extract
   to a **fresh** Amiga drawer.
2. Keep the six matching modules in `Plugins/` beside `Dolly`. Keep
   `Catalogs/` for optional translations. See [localization](LOCALIZATION.md)
   for Amiga drawer names and Polish catalog encodings. No installer is included.
3. Use disposable copies for repair and relocation. The new native SFS
   relocation path requires 512-byte filesystem blocks. See the
   [release notes](RELEASE_ALPHA13.md) for the scope of validation.

## Install Dolly Alpha 12

1. Download the [MC68000 LHA](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.12/Dolly-Alpha12-m68k.lha)
   and [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.12/Dolly-Alpha12-m68k.lha.sha256). Verify with
   `sha256sum -c Dolly-Alpha12-m68k.lha.sha256`, then extract the archive to a **fresh** Amiga drawer.
2. Keep the matching `Plugins/` beside `Dolly`. Keep `Catalogs/` there for
   optional localization. Preserve catalog drawer names in Amiga byte
   encoding when transferring the archive. For Polish, use the catalog
   matching your font, as described in [Localization](LOCALIZATION.md).
3. There is no installer or system-wide locale change. Select preferred
   languages in AmigaOS Locale and restart Dolly. The program runs in English
   if locale.library or a matching catalog is unavailable.
4. Use copies for repair tests. For an eligible journaled HFS repair, save
   the journal on a different persistent volume, not in RAM:.

## Install Dolly Alpha 11

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.11/Dolly-Alpha11-m68k.zip)
   and its [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.11/Dolly-Alpha11-m68k.zip.sha256). Extract into a **fresh** Amiga drawer. On the host,
   run `sha256sum -c Dolly-Alpha11-m68k.zip.sha256`, then from the extracted directory use
   `sha256sum -c SHA256SUMS.txt` to verify the individual files.
2. Keep Dolly.info and the five files in Plugins/ alongside Dolly. Use this
   bundle's modules, not a mixture from previous releases. No DOLLY: assign
   is required. Preferences format 10 is unchanged.
3. For write tests, use disposable copies. Save a journal to a separate
   persistent volume for undo after restarting, or for any multi-sector
   in-place repair. Missing or incompatible modules affect only the
   operations that depend on them.

## Install Dolly Alpha 9

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.9/Dolly-Alpha9-m68k.zip)
   and its [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.9/Dolly-Alpha9-m68k.zip.sha256). Extract into a **fresh** Amiga drawer. On the host,
   run `sha256sum -c Dolly-Alpha9-m68k.zip.sha256`, then from the extracted directory use
   `sha256sum -c SHA256SUMS.txt` to verify the individual files.
2. Keep Dolly.info and the five files in Plugins/ alongside Dolly. Use this
   bundle's modules, not a mixture from previous releases. No DOLLY: assign
   is required. Preferences format 10 is unchanged.
3. For write tests, use disposable copies. Save a journal to a separate
   persistent volume for undo after restarting, or for any multi-sector
   in-place repair. Missing or incompatible modules affect only the
   operations that depend on them.

## Install Dolly Alpha 8

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.8/Dolly-Alpha8-m68k.zip)
   and its [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.8/Dolly-Alpha8-m68k.zip.sha256). Extract into a fresh drawer.
   Verify the archive using `sha256sum -c Dolly-Alpha8-m68k.zip.sha256`,
   then use `SHA256SUMS.txt` to check the extracted files.
2. Keep `Dolly.info` and the optional `Plugins/` drawer alongside `Dolly`.
   No `DOLLY:` assign is required. Preferences format 10 is unchanged.
3. For Disk Vet write tests, use disposable copies. Save the journal on a
   separate persistent volume if you need undo after closing Disk Vet or
   restarting. A journal is mandatory for multi-sector in-place repairs.
   See [Disk Vet](OPERATIONS_EN.md#disk-vet) for supported targets.

## Install Dolly Alpha 7

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.7/Dolly-Alpha7-m68k.zip) and its
   [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.7/Dolly-Alpha7-m68k.zip.sha256).
   On a host with GNU coreutils, run `sha256sum -c Dolly-Alpha7-m68k.zip.sha256`.
   After extraction, `SHA256SUMS.txt` verifies the individual files.
2. Keep `Dolly.info` beside `Dolly` and the matching optional OFS/FFS, PFS
   and SFS modules in the `Plugins/` drawer. Launch from Workbench or
   AmigaDOS. No `DOLLY:` assign is required for this layout.
3. Alpha 6 preferences (format version 10) are still accepted. Format
   version 9 and earlier are not loaded or overwritten on startup; Dolly
   warns and starts with defaults. Explicitly saving Settings writes
   version 10.
4. Testing recovery? Use disposable images and keep an independent backup.
   For Undelete, keep the source read-only and use a separate destination
   volume. See [qualification and limits](TEST_MATRIX.md#alpha-7-qualification).

## Install Dolly Alpha 6

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.6/Dolly-Alpha6-m68k.zip) and its
   [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.6/Dolly-Alpha6-m68k.zip.sha256).
   On a host with GNU coreutils, run `sha256sum -c Dolly-Alpha6-m68k.zip.sha256`.
   After extraction, `SHA256SUMS.txt` verifies the individual files.
2. Keep `Dolly.info` beside `Dolly` and the optional OFS/FFS, PFS and SFS
   modules in the `Plugins/` drawer. Launch from Workbench or AmigaDOS.
   No `DOLLY:` assign is required for this layout.
3. Upgrading from a release with a version 9 or earlier preferences file:
   Dolly warns and uses defaults without changing your old file. Back it up
   if you want to keep it. Explicitly saving Settings writes version 10.
4. For Undelete, keep the source read-only and choose a directory on a
   different volume. Use disposable images and independent backups for
   tests. See [qualification and limits](TEST_MATRIX.md#alpha-6-qualification).

## Install Dolly Alpha 5

1. Download the [MC68000 ZIP](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.5/Dolly-Alpha5-m68k.zip) and its
   [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.5/Dolly-Alpha5-m68k.zip.sha256).
   On a host with GNU coreutils, run `sha256sum -c Dolly-Alpha5-m68k.zip.sha256`.
   After extraction, `SHA256SUMS.txt` verifies the individual files.
2. Keep `Dolly.info` beside `Dolly` and the optional modules in the
   `Plugins/` drawer. Launch from Workbench or AmigaDOS. No `DOLLY:`
   assign is required for this layout.
3. Use disposable media and independent backups for recovery tests.
   See [package verification and limits](TEST_MATRIX.md#alpha-5-package-check).

## Install Dolly Alpha 4

1. Download [Dolly-Alpha4-m68k.zip](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.4/Dolly-Alpha4-m68k.zip) and its
   [SHA-256 file](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.4/Dolly-Alpha4-m68k.zip.sha256). On a host with GNU coreutils, run
   `sha256sum -c Dolly-Alpha4-m68k.zip.sha256`. After extraction, the
   included `SHA256SUMS.txt` also verifies the individual files.
2. Extract into a fresh drawer. Keep `Dolly.info` next to `Dolly` and
   the three matching filesystem plugins in the `Plugins/` drawer.
3. Launch Dolly using its icon from Workbench or from AmigaDOS. For a
   manual assignment, replace the example drawer with the actual one:

```text
Assign DOLLY: DH0:Dolly
DOLLY:Dolly
```

Use the filesystem handlers appropriate for the target Amiga. The native
SFS/0 and SFS/2 runtime-mount path was qualified with a 68020, AmigaOS 3.1
and SmartFilesystem 1.279. The MC68000 startup test does not qualify SFS
operations on a 68000.

## Run Alpha 3.9 manually

Download `Dolly` and `Dolly.sha256` from the prerelease page. On a host
with GNU coreutils, run `sha256sum -c Dolly.sha256` in the download directory.
Copy `Dolly` to an Amiga drawer and run it from an AmigaDOS Shell.
[Alpha 3.9 prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.9)

The classic Installer script is planned. The directory conventions below
describe the intended package and its optional resources.

## One installation root: `DOLLY:`

The program and its optional data should live under one user-chosen installation drawer. The installer creates an AmigaDOS assignment `DOLLY:` to it, and optionally makes that assignment persistent in `S:User-startup` with explicit user consent.

Example, **after choosing the actual destination folder**:

```amigados
Assign DOLLY: Work:Apps/Dolly
```

Illustrative future package layout:

```text
DOLLY:
    Dolly
    Catalogs/
    Docs/
    Icons/
    Presets/
    Plugins/
        GUI/          ; post-MVP ReAction/MUI GUI adapters
        Filesystems/  ; optional filesystem support
        Devices/      ; known controller/device profiles
        Formats/      ; future disk image formats
        Compression/  ; future codecs
```

Resources that use an assign use it as an absolute **logical** root, for
example `DOLLY:Docs/Help.guide` or `DOLLY:Catalogs/dolly.catalog`.
The system `LIBS:`, `FONTS:`, `LOCALE:` and `DEVS:` are not redirected.

Put optional filesystem modules in the **Plugins** drawer next to Dolly
(`PROGDIR:Plugins`). Dolly uses that catalogue if it finds any compatible
module there. Only when it finds none does it try `DOLLY:Plugins`, if an
assign exists. It never mixes the two drawers or uses the Shell's current
directory. No assign is required; Dolly starts without modules if neither
drawer supplies compatible ones.

- `ffs.plugin` for OFS/FFS Smart Copy and Clone and resize.
- `pfs.plugin` for PFS/3 Smart Copy and Clone and resize.
- `sfs.plugin` for SFS/0 and SFS/2 Smart Copy and Clone and resize.

Dolly reads embedded descriptors at startup and loads the matching module on demand.
OFS/FFS Smart Copy and resize require `ffs.plugin`. Smart Copy supports
DOS/0 through DOS/7. Writable grow and shrink cover the same DosTypes
with 512-byte device sectors and 512-, 1024-, 2048- or 4096-byte
filesystem blocks. PFS/3 requires
`pfs.plugin` and SFS/0 and SFS/2 require `sfs.plugin` for Smart Copy and
writable resize. Dolly can still show basic read-only PFS and SFS
allocation previews. Ambiguous matches and
load failures block the affected operation. The module supplies a
read-only plan or staged volume view. Dolly owns device writes and
keeps the resize module loaded until it closes the staged view. The
resize planner reports bitmap relocation to Dolly for Warning Review.
The matching module also produces the read-only resize preview, including
bitmap placement and boot-area findings. When a completed resize plan
cannot be written safely, Dolly uses that plan to display the preview
after releasing the endpoints. This does not read the bitmap again.
Use the ABI 11 modules built with this version of Dolly. See the [plugin API](PLUGIN_API.md).

Open **Project > About** while Dolly is idle or paused to see the compatible
plugins detected at startup, their revisions, and which modules are loaded.
The same window shows the Dolly version, CPU model, and free memory.

For a selected RDB partition, the main window uses its known DosType and
the startup plugin catalog to show whether the requested copy mode can run
or can only open a read-only preview. With a logical device, Dolly checks
filesystem support when Start resolves the live RDB. Dolly also checks the
live RDB before performing any filesystem-aware operation.

### Portable M0 helper

`dolly_path_resource(relative, out, cap)` produces a bounded AmigaDOS logical path beginning with `DOLLY:`. It rejects absolute paths, nested `..` traversal, `.` components, colons, backslashes and control characters. This helper **does not create any assignment and does not touch the filesystem**. It is tested on the host and included in the native-only CMake source subset for later m68k checks.

Do not treat path construction as a guarantee that an existing `DOLLY:` assignment resolves to a trusted installation directory. The actual AmigaOS adapter must verify the destination and file content as needed.

## Classic Installer (DOL-065, post-M0 packaging)

The requested installer targets **Commodore's classic Installer script language**, not AmigaOS 4's Python-based Installation Utility. Compatibility target: AmigaOS 2.04+ on Motorola 68000. **The classic Installer executable is not guaranteed to be present on a bare OS 2.04 system** (the language entered distributions around 2.1); packaging must document and, if redistributable, bundle a compatible Installer or provide a safe manual/Shell route. Do not assume OS 4's Python utility is present.

Installation steps:
1. Welcome, license and disk-space check; choose destination drawer.
2. Detect an existing installation and previously assigned `DOLLY:`, present a clear choice. Never overwrite the user's existing assign silently.
3. Copy executable/resources. Do not install ReAction/MUI backend modules for MVP; optional backend packages arrive only after MVP.
4. Establish the `DOLLY:` assignment for the session after successful file installation. Offer a **separate opt-in** to edit `S:User-startup` for a persistent assign.
5. For any startup edit: check for an existing `DOLLY:` entry, avoid duplicate lines, preserve other user edits, make a backup where possible and test rollback.
6. Reinstall/update preserving configs and custom presets. Provide uninstall instructions that remove only Dolly-owned files/lines and respect user choice.
7. Test on OS 2.04, 3.1, 3.1.4 and 3.2 in WinUAE, including low RAM, floppy-only setups and no available `Installer` executable.

A startup assignment may be created immediately:

```amigados
Assign DOLLY: Work:Apps/Dolly
```

For drives not mounted during startup, the classic `DEFER` option exists, but the installer should not use it automatically; choose based on deployment context. Always prefer a correct user-selected destination.

**Source:** [AmigaOS Assign command reference](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_AmigaDOS_Command_Reference), [classic Installer tutorial](https://www.ppa.pl/programy/kurs-installera.html), [Installer 43.3 distribution reference](https://www.amigaforever.com/classic/download/).

**Progress tracking:** [Issue #16](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/16).

## File-version and compatibility policy (DOL-068)

**Every optional file must be an exact match for the running Dolly release**, and must also pass its own format/API compatibility and integrity checks. Version information cannot be inferred from the name alone, and a sidecar manifest that is not bound to the actual file is insufficient. Release packaging must generate and embed a single authoritative **release/build identifier** in the main executable and in every owned asset, and record the expected per-resource format version. The native loader must verify the actual content (embedded header or trusted manifest with verified file digest) before attempting to load or interpret it.

If an optional file is absent, inaccessible, from another release, from another API/format, or cannot be verified:
1. Do not use it at all; disable only the dependent optional feature.
2. Show the **exact `DOLLY:` path**, the required and detected release/format when available, the disabled feature and practical reinstatement/update steps.
3. Continue running the core CLI and GadTools with built-in functionality; do not display missing-plugin warnings for features the user has not selected.
4. Keep all DMA safety gates enabled when a controller profile database cannot be loaded. Missing data must not trigger guessed Mask/MaxTransfer values.

The C99 module `dolly_resources_scan_optional()` now makes the deterministic compatibility decision; its `DollyResourceInspect` callback is only a **contract for future AmigaDOS file inspection**. Actual cryptographic/integrity verification, version-bearing package generation and native resource loading **are not implemented or hardware-tested yet**.

Example contextual error text:

> **Plik z innego stada — wersja nie pasuje do Dolly!**
>
> Plik: `DOLLY:Plugins/Devices/ClassicIDE.profile` (illustrative)
>
> Wymagana wersja: aktualne wydanie Dolly. Znaleziona: starsze wydanie.
>
> Skutek: brak automatycznych wskazówek konfiguracji tego kontrolera. Podstawowe funkcje Dolly nadal działają; niepotwierdzone DMA pozostaje zablokowane.
>
> Rozwiązanie: zainstaluj pakiet profili przeznaczony dla tego samego wydania Dolly.

The details must be paged or wrapped to fit the mandatory 640×256 Topaz/8 GadTools layout.

## Main executable self-check (no bootstrap executable)

Dolly performs the CRC32/version check of its **own actual executable file** after startup, before enabling disk operations. The expected CRC32 and release ID are **embedded in that executable itself** during post-link stamping. The standard `$VER:` string remains available for AmigaDOS `C:Version`. The Installer packages the program and creates the `DOLLY:` assign; it installs **no manifest or extra verifier program for the main executable**. This detects accidental file damage but cannot protect code before it starts executing. See [Integrity](INTEGRITY.md).

The filesystem module directory contains one plugin per filesystem family:

- `ffs.plugin` (revision 8): OFS/FFS Smart Copy, resize, Disk Vet and Undelete.
- `sfs.plugin` (revision 7): SFS/0 and SFS/2 Smart Copy, resize and Disk Vet.
- `pfs.plugin` (revision 6): PFS/3 Smart Copy, resize and Disk Vet.

Use the matching modules from the same package. Older versions can still
advertise Smart Copy/resize, but lack the audit or Undelete entries.
The previous `ffs_vet.plugin`, `disk_vet.plugin` and `undelete.plugin`
are no longer used and can be removed when upgrading. Missing or
incompatible modules leave their own audits incomplete and cannot
authorize repairs. Other filesystem modules remain independent.

`diagnostics.plugin` still supplies Surface Scan and Information.
`rdb_recovery.plugin` supplies RDB Recovery; its planner does not write
to devices or images. See the [operation module ABI](OPERATION_PLUGIN_API.md).
