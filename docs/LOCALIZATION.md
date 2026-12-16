# Dolly localization

Alpha 13 carries forward the first-pass machine translations in seven
languages introduced in Alpha 12. English defaults and technical
identifiers are retained. The published package contains 12 catalog
variants covering 1,153 message IDs. See the [Alpha 13 localization
delta](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-localization-delta.txt) and
[review table](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/download/v0.1.0-alpha.13/Dolly-Alpha13-localization-review.tsv).
The complete localized interface is not certified on every language
installation; see the [release notes](RELEASE_ALPHA13.md).

Dolly uses the classic AmigaOS `locale.library` V38 catalog API when it is
available. It does not install or require the library. It passes a null locale
and no explicit language to `OpenCatalogA`, so AmigaOS decides according to
**Prefs → Locale → Preferred Languages**. The first preferred language with a
usable catalog wins; if none does, Dolly uses built-in English. English in that
list counts as an available language. Missing entries in the selected catalog
use built-in English on a per-message basis, not a second catalog. Restart
Dolly to pick up language or catalog changes.

Dolly relies on the system search for `PROGDIR:Catalogs/<language>/Dolly.catalog`
and `LOCALE:Catalogs/<language>/Dolly.catalog`. Install the application-local
catalogs beside the Dolly executable. Copy catalog drawers with a tool that
preserves the classic Amiga spelling and byte encoding for non-ASCII names
(`français`, `čeština`). The alternate `czech` drawer uses the same Czech
translation, for systems whose language driver uses that name.

## Polish: choose the code page at installation

`Catalogs/polski/Dolly.catalog` defaults to **AmigaPL (X-ATO-PL)**. Both variants
have the same language name and message IDs; only one can occupy that path.
Use the variant that matches your Polish system font. Stock classic
`locale.library` cannot infer the installed font's byte encoding from the
shared `polski` language name. Dolly therefore does not auto-detect it or
change system fonts or preferences.

A visible symptom of a mismatched pair is `otworzyę` in the
Disk Vet window-open error. The AmigaPL catalog correctly stores the
final **ć** as `EA`, but an ISO-8859-2 font draws that byte as **ę**.
For an ISO-8859-2 font, use the ISO variant, which stores **ć** as
`E6`. Copy the matching catalog only into Dolly's own `Catalogs/polski`
directory and restart Dolly; no system-wide change is needed.

From Dolly's installation drawer in an Amiga Shell:

```text
Execute InstallPolishCatalog AMIGAPL
```

or:

```text
Execute InstallPolishCatalog ISO-8859-2
```

Alternatively, copy `Dolly.catalog` from the desired subdrawer in
`CatalogVariants/polski/` over `Catalogs/polski/Dolly.catalog` by hand. Restart
Dolly. The ISO variant is Latin-2 (CSET 5); AmigaPL uses the legacy CSET 0.
Czech defaults to ISO-8859-2 (CSET 5), matching the
[AmigaOS 3.2.2 Czech localization](https://www.amigaportal.cz/node/161507).
Use a Latin-2 font. The classic installation directory and embedded language
name for `čeština` use the bytes `E8 65 B9 74 69 6E 61`. For an older
X-ATO-E2 system, the optional builds under
`CatalogVariants/czech/X-ATO-E2/` use CSET 0. Manually copy the variant
matching the system language driver: ASCII `czech` or the legacy encoded name
`C3 65 D3 74 69 6E 61`. The two localized drawer names look the same in
Unicode but their bytes are different. Do not mix the encoded aliases in an
archive or overwrite a system catalog with the variant for a different font.
The other five translations use Latin-1. UTF-8 is used for source files, not
for rendering these catalogs on classic Intuition.

## Scope of the current localization pass

The catalog covers the main GUI, endpoint selection, Settings, About,
Information, Surface Scan, log controls, Warning Review, and common Disk Vet
and transfer/repair dialogs. The operation engines and plugin ABI are not
altered. Some longer engine/plugin diagnostics and low-frequency messages
still use English; use `tools/audit_locale_ui.py` for direct-literal gaps, not
as proof of coverage. CLI/report protocol tokens, driver names, device/volume
names, filesystem signatures and AmigaDOS command tokens are not translated.

The native GUI translates block status values, Surface Scan DMA failures,
Copy/Restore validation failures (including the failed IFF DOLY part), plugin
availability/version labels and its own HFS plugin fallback messages.
Technical details returned as free text by a plugin normally appear as supplied.
The legacy HFS restore-file requests are the exception: the GUI translates a
closed list of exact English diagnostics, matched within the requesting action.
Unknown details stay as supplied. A host test checks the list against the
portable journal implementation. The portable status APIs, plugin ABI and
structured reports are unchanged. Prefer typed statuses for new diagnostics
and checked format arguments at the presentation boundary.

See the [shared glossary and sources](LOCALIZATION_TERMS.md) before translating
standard AmigaOS actions.

## Maintaining translations

- `locale/messages.def` owns the English text and stable numeric IDs. Add
  new IDs at the end; never renumber or recycle an ID. The catalog version
  protects incompatible changes; additive IDs use the embedded fallback.
- `locale/<language>.tsv` contains one UTF-8 key and translation per row.
  Keep product and filesystem names consistent. Prefer short labels, preserve
  keyboard shortcuts, and test the actual width in the selected font.
- `cmake --build build-m68k --target dolly-catalogs` generates native
  `.catalog` files using host Python. Copy the produced `Catalogs` and
  `CatalogVariants` directories and `InstallPolishCatalog` with Dolly.
  Python is not required on the Amiga; a cross build without Python still
  compiles the GUI with built-in English.
- `tools/make_amiga_catalog.py locale/messages.def Dolly.catalog --language polski-iso --catcomp-dir catcomp`
  also exports a CatComp-compatible `.cd`/`.ct` pair for classic tools.
  Localized formats use `DOLLY_FORMAT`: the compiler checks the English
  fallback, and runtime validation requires identical printf directives in
  the same order before a catalog template is used.

## Release checklist

1. Run `python3 tools/locale_release_diff.py --base <previous-release-tag> --head HEAD --review-tsv Dolly-label-review.tsv`.
   Keep the UTF-8 spreadsheet-ready export and command output with the
   release review. The export includes every label and all seven translations;
   the command output lists additions, edits and deletions by stable ID.
2. Review every added or changed English label in all seven languages.
   Review the context and width even when a translation can remain
   unchanged. Record the decision with the release review.
3. Rebuild all catalogs, including Polish AmigaPL and ISO-8859-2, from the
   release commit. Verify the archive contains those exact files, with
   classic filename bytes for directories such as `français`.
4. Produce the comparison sheet from the release commit for changes that
   affect labels. Run host checks and qualify the affected views in WinUAE
   before publication, including optional Locale fallback and unchanged
   technical outputs where relevant.

## Verification to run in WinUAE

1. On a disposable image without V38 locale, start Dolly and open both pickers
   in English with no requester. Repeat with the library but no matching Dolly
   catalog in either `PROGDIR:Catalogs` or `LOCALE:Catalogs`.
2. Select an installed language without a Dolly catalog before a language
   with one (for example Dutch, then German); restart and check German.
   Reverse two available languages and verify the selection follows the list.
   Test English first and a catalog with a deliberately missing message.
3. Exercise all seven languages on the 640×256 Topaz/8 layout (with fonts
   matching PL and CZ where required), including repeated open, resize and
   close of the pickers. Verify Polish diacritics separately with AmigaPL and
   Latin-2 on the same strings. Installer qualification is deferred until
   the complete Dolly package installer is worked on.
   Confirm that the built-in English fallback still starts the application.
4. Check special path spelling from AmigaDOS for French and the Czech alias.
   If a GUI label is too long in a real font, shorten the translation without
   changing the English ID.
5. Test an upgrade on a disposable system image with Polish first in Locale
   prefs. Put the Polish catalog built from pre-glossary commit `8fa0756` in
   `LOCALE:Catalogs/polski`, and the current catalog in the mounted Dolly
   install's `Catalogs/polski`. With both catalogs present, check that Cancel
   reads “Poniechaj” rather than the old “Anuluj”, while Abort still reads
   “Przerwij”. Then test with only the old system catalog (expect “Anuluj”
   and English for an ID that the old catalog lacks), and finally with neither
   catalog (test English with no other available preferred translation).
   Cold-start AmigaOS between these scenarios to avoid catalog caching.
   Record the two catalog hashes and the selected Polish encoding. These are
   separate from the missing-library and language-preference tests.

### AmigaOS 3.2 qualification of the column-width fix

WinUAE, MC68000, 640×256: the ordinary build from `609c6f3` opened
the English main window without catalogs. With only the German catalog
installed and preferences ordered Dutch, Polish, German, the same build
opened the German source-device picker and returned to the main window
on Cancel. A separate trace build recorded catalog `deutsch` and
`Einstellungen` before and after the first window opened: no font or
English retry was needed.

On separate cold boots, the trace build selected the application-local
Polish catalog over the older system catalog. With only the older
catalog present, it selected that catalog; with neither present it used
the built-in English strings. The system-only catalog had a test marker
in the Settings label to distinguish the two sources. Without access to
`locale.library` and with IPrefs omitted in that disposable boot, Dolly
reported no Locale library and opened the main window in English.

### Polish glyphs with matching fonts

Two more clean WinUAE AmigaOS 3.2 boots (640×256) used the packaged
catalogs manually staged with matching 8-pixel fonts. The ISO-8859-2
test used `Topaz_iso-8859-2.font` from the AmigaOS 3.2 Polish locale
disk. The AmigaPL test used `ISO-topazPL.font` from the
[ISO-AmigaPL font archive](https://se.aminet.net/text/bfont/). These were
test fonts, not Dolly package additions.

A diagnostic build captured pixels from the real main window and drew a
separate atlas using the same active font. Both runs displayed the Polish
main-window captions correctly, including “Źródło” and “Wybierz
źródło.”, and rendered all 18 uppercase/lowercase Polish diacritics.
The eight-pixel height and 640×256 screen were confirmed at runtime.
The physical source picker opened and Cancel returned to the main
window in both configurations.

This does not qualify every localized window, older AmigaOS versions,
or the installer. The Polish priority test above confirms the catalog
source, not a full check of Cancel/Abort or missing older entries.

### Seven-language startup and source-picker smoke coverage

In addition to German and both Polish encodings above, isolated WinUAE
AmigaOS 3.2 boots at 640×256 selected the French, Italian, Swedish,
Finnish, and Czech catalogs. The diagnostic build confirmed the catalog
and translated Settings caption before and after the first window opened
without a font or English retry. The physical source picker opened with a
translated title, and Cancel returned to the main window in every case.
Both the French directory name with cedilla and the classic-encoded
Czech catalog alias loaded successfully. The Czech run also passed with
the ASCII `czech` catalog path. Those two Czech runs used the original
X-ATO-E2 test package, before switching the default to ISO-8859-2.

French, Italian, and Swedish used their system language files; the
Finnish and Czech tests set the synthetic Workbench preference strings
directly. The latter verify Dolly's catalog lookup and GUI startup, not
that a particular stock Locale editor offers those languages, or that
the installed font renders Czech diacritics correctly.

With the German and Italian catalogs available concurrently, reversing
their order in Locale preferences reversed the language used. With
English first and German second, Dolly used its built-in English strings
even though the German catalog was installed.

### Czech glyphs with ISO-8859-2

In WinUAE AmigaOS 3.2 at 640×256, the `czech` and Latin-2
`čeština` catalogs produced identical main-window pixels with the
official `Topaz_iso-8859-2.font` at 8 pixels. The translated source
picker opened and Cancel returned to the main window with both names.
A no-label-override raster probe confirmed the real captions, including
“Cíl”, “Nastavení”, and “Fyzické zařízení”. A separate font atlas drew
all 30 uppercase/lowercase Czech accented glyphs. As a negative
control the legacy E2 catalog on that same Latin-2 font displayed
“CÉl” instead of “Cíl”.

These tests configured the Czech preference string in an isolated
Workbench copy. They do not qualify the installation of the official
Czech system locale or E2 rendering with a legacy font.

### Private localization test archive

After building Dolly, its plugins and `dolly-catalogs` for MC68000,
run on a POSIX host with LHa:

```sh
python3 tools/package_locale_preview.py build-m68k Dolly-locale-preview.lha --lha lha
```

The preview packager checks each built catalog against the source, sets
classic single-byte archive names, and verifies all paths and contents
by extracting the resulting LHA. The default `čeština` drawer uses
Latin-2 bytes; its X-ATO-E2 counterpart uses legacy bytes and stays
under `CatalogVariants`. The French drawer uses Latin-1, and both
Polish encodings remain separately available. No installer is included.

### Packaged build: Settings and source picker

The 09d8f94 private LHA was unpacked with an independent extractor and
the exact Dolly executable was exercised in isolated WinUAE AmigaOS 3.2
profiles (MC68000, 640×256, 8-pixel fonts). In each of the seven catalog
languages, all three Settings pages (Device I/O, Options, GUI/Fonts) opened;
Cancel returned to the main window. The physical source picker also
opened with a localized title and Cancel returned to the main window.

| Language | Settings | Source picker |
| --- | ---: | ---: |
| Polish (AmigaPL font and catalog) | 514×170 | 606×214 |
| Czech (Latin-2 alias) | 428×170 | 606×214 |
| German | 530×170 | 606×214 |
| Finnish | 570×170 | 628×214 |
| Swedish | 498×170 | 606×214 |
| French | 546×170 | 628×214 |
| Italian | 594×170 | 610×214 |

This checks window bounds and navigation, not every translated caption
for clipping or every language's font mapping.

### Older native environments

The exact 09d8f94 private package opened on WinUAE AmigaOS 3.1
(MC68000, PAL 640×256). Without a configured locale it used built-in
English: the main window, physical source picker, Cancel and Settings
were exercised. In a separate profile with stock 3.1 German language
files and German first in Locale preferences, the physical source
picker used the German catalog.

On an isolated Kickstart 2.04 / Workbench 2.1 system without
`locale.library`, the native shell listed that same uninstrumented
Dolly process still running six seconds after launch. A separate
instrumented 7b9398b build on the same guest verified that the 628×165
main window opened on the 640×256 screen with `locale.library`
unavailable and the built-in English Settings label. No full set of
older-system dialogs or physical hardware was tested.

### Long Warning Review messages

A private MC68000 diagnostic exercised the normal Warning Review
renderer on WinUAE AmigaOS 3.2 at 640×256 in Czech, French, Italian,
and Polish. The 548×179 review paginated a synthetic ShapeShifter
3.20+ DeviceDisk warning into 18–23 lines. Measurements were taken
from the actual paint routine: every line stayed inside the details
panel, the two full-length paths and both 64-bit numbers were reachable
via More, and Proceed was disabled during the countdown. A second
fixture used the same window and control layout as the HFS+ conversion
review and exercised the Roman/CE selector and Cancel. No disks were
written; this was not a new HFS transfer or physical-hardware test.

The host catalog test checks the formatted DeviceDisk warning against
the native 700-byte buffer for both the high and crossing cases, in
English and every shipped catalog variant. The Macintosh review and
both shared restore-source reviews now use the localized default window
title rather than an English override.

A separate instrumented WinUAE run used the actual HFS conversion
and omission review from 0671517 in Polish (AmigaPL) and French.
Both 640×256 profiles switched Roman to CE, accepted Convert and
reviewed all five synthetic omission types in the same window.
Confirming the omissions kept CE selected; Cancel returned no
approval. All detail lines fit within the panel (at most 416 of
420 pixels). Some long list labels can still be clipped; their
complete descriptions are available in the detail panel. This test
did not write to an HFS volume.


The multipart IFF DOLY restore dialogs also localize the part number,
missing/wrong-part reasons, replacement status and file-picker actions.
A host regression expands maximum filenames and part counters with
each possible translated diagnostic and checks the native buffers.

On WinUAE AmigaOS 3.2 at 640×256 an instrumented build ran the real
native reader against a three-part, host-generated IFF DOLY set.
Opening the second part triggered the localized first-part review.
After accepting the first part, the missing third part opened the
localized ASL request for that exact filename. In Polish, cancelling
ASL returned to the review and cancelling again left no open image
reader. In French, selecting the matching third part in another
drawer completed the reader open. The read-only fixture files kept
their hashes. The diagnostic did not perform a restore write.


Sources: [AmigaOS Translation Guidelines](https://wiki.amigaos.net/wiki/Translation_Guidelines),
[NDK OpenCatalogA autodoc](https://d0.se/autodocs/locale.library/OpenCatalogA),
[Classic locale.library autodoc: search paths and cache](https://www.theflatnet.de/pub/cbm/amiga/AmigaDevDocs/locale.html),
[Workbench localization](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_Workbench_Localization),
[AmigaDOS character-set conversion](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_AmigaDOS_Command_Reference),
[FlexCat catalog format implementation](https://github.com/adtools/flexcat/blob/master/src/createcat.c).

Warning Review now measures list captions with the current GadTools font.
The split gives long captions more room where possible, without increasing the
minimum screen size or taking room required by the details pane and its controls.
Captions that do not fit show `...`; selecting one shows its full original
caption above the details. This also applies to rows appended after a user
choice, such as HFS conversion omissions. This is automatic sizing, not a
draggable divider.

The `dae5460` layout was retested in an instrumented WinUAE MC68000 build at
640×256 (Polish AmigaPL and French). The native text space for the left captions
grew from 62 to 216 pixels in Polish and 100 to 236 pixels in French when the
script control gave way to the omission list. All captions and wrapped detail
lines stayed within their measured budgets across 17 layouts per language.
The selected shortened captions appeared in full at the top of the details.
All five synthetic HFS omission rows remained selectable, and CE selection,
approval and cancellation produced the expected results. No real HFS writes
or physical hardware tests were performed; alternate font families were not
separately exercised in this run.

### Scope of the catalog review

The 863-message preview review compares all seven translations with the
built-in English. Compared with private preview 7b9398b, 18 new IDs cover
the HFS script selector, conversion omissions and confirmation; compared
with Alpha 11, the catalog inventory is new.

`tools/audit_locale_ui.py` found no remaining direct literals at its
recognized native UI sinks in this preview. That limited result does not
prove full localization: it does not follow strings through variables,
printf calls, plugins or all ASL tags. Confirmed examples still in English
include the Disk Vet/RDB Recovery/Undelete Save Log requester titles and
the save result or destination feedback in `save_log()`. Prioritize those
visible paths and the remaining dynamic repair or recovery messages,
rather than translating every string flagged by the broader heuristic.
Keep diagnostic report formats, filesystem identifiers and filenames
unchanged unless explicitly reviewed.

The next private candidate, `b2c5d83`, adds 23 messages in all seven
translations: eight for Disk Vet's Save Log flow (including Undelete
and RDB Recovery), five for the Undelete/SFS export destination flow,
and ten for the read-only RDB survey and PART review controls. The ASL
destination validation, report filenames, and RDB write policy are
unchanged. A corrupt or unexpectedly long SFS consent string cannot
permit a truncated warning to request approval. The catalog regression
checks all packed variants, the longest count in the SFS consent text,
and bounded save and survey feedback. Formatted RDB evidence/details
and some lower-level RDB, Disk Vet and Undelete status lines are still
in English; the change is not full localization of those operations.

The original 447394d preview failed to open Disk Vet at 640×256 in a
Polish ISO profile because that window gave three footer buttons the
widest shared caption's width. At 8437554 the native window measures
each control group, and moves the counter to its own line when needed.
The exact 8437554 preview opened Disk Vet at 636×220 on WinUAE AmigaOS
3.2 at 640×256 with a Polish ISO catalog and ISO Topaz/8. The actual
Save Log requester opened with its Polish title, Cancel created no
file, a request to save on the read-only source volume was refused,
and saving to a separate disposable volume produced a valid report.
The ADF's hash did not change. This does not qualify every language
or every Disk Vet/SFS/RDB action on the final preview.

### Dynamic RDB PART evidence

The private `059f8ec` preview adds 18 messages for the read-only RDB PART
survey and review, including the per-partition geometry and environment
fields, conflict diagnostics, missing field notes, and cancellation result.
LBA values, DosType, device names, and technical keys such as MaxTransfer,
Mask and BootPri are unchanged. Lower-level plugin and post-approval export
diagnostics are not covered by this pass. Catalog tests check the packed
format signatures and the widest 32-bit and LBA evidence in all encodings.

The exact executable and bundled catalogs were tested in foreground WinUAE
AmigaOS 3.2 at 640×256 in Polish (ISO-8859-2 catalog with ISO Topaz/8) and
French. The read-only damaged-RDB fixture surveyed 4,624 sectors and showed
the surviving DH0 PART at LBA 1 and partition LBA 16 through 4623. Both pages
of the localized review were checked, including the page containing unset
BootBlocks, Baud and Control. Cancel returned to the RDB result without a
draft in either language, and the fixture SHA-256 stayed
`67dada48cfbb76786fde266246790872f4c5e398d6ad8b7bf07d9a07a65de6ed`.
No draft was approved, exported or written; no physical media was used.

### RDB draft and verified file export

The private `585db70` preview adds 16 translated messages for read-only
draft creation, proposed RDSK/PART placement, and the ASL requester and
result for verified export. Exact matches translate four legacy planner
diagnostics at the presentation boundary. Disk-write controls, filenames,
checks, and the plugin's diagnostic strings/ABI are unchanged. The packed
catalog test compares those four source literals and checks every translated
formatted draft row against its 116-byte native log record.

The exact preview passed a foreground WinUAE AmigaOS 3.2 check, 640×256 in
Polish ISO Topaz/8 with the matching catalog. The damaged RDB input was
mounted read-only, and the reviewed draft proposed RDSK LBA 0 and PART LBA 2
without writing. The Polish ASL title was shown; Cancel produced no file.
Export to a separate disposable drawer then produced 8,192 bytes, identical
to the independently prepared fixture oracle (SHA-256
`07028607f16d1c1b81260bd909a442e680e86eaac3493a3ea824fe9b14e61684`),
and Dolly displayed the localized verified-export confirmation. The input
retained SHA-256 `67dada48cfbb76786fde266246790872f4c5e398d6ad8b7bf07d9a07a65de6ed`.
No physical disks, disk-write approval, restore, or write-to-clone path
were exercised.
