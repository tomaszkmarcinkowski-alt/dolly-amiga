# Dolly localization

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
Czech uses the classic X-ATO-E2 encoding and needs a matching font; the other
five translations use Latin-1. UTF-8 is used for source files, not for rendering
these catalogs on classic Intuition.

## Scope of the first localization pass

The main GUI menus, primary selectors/buttons/group headings and the
Source/Destination selector labels are cataloged. The operation engines and
plugin ABI are not altered. Detailed statuses, Warning Review, Disk Vet detail
windows, report formats and the CLI are not fully translated in this pass.
Do not translate driver names, device/volume names, filesystem signatures,
technical report keys or AmigaDOS command tokens.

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
  Future localized format strings need explicit validation of argument types
  and ordering. The first pass uses plain labels, not catalog-provided
  `printf` templates.

## Verification to run in WinUAE

1. On a disposable image without V38 locale, start Dolly and open both pickers
   in English with no requester. Repeat with the library but no Dolly catalog.
2. Select an installed language without a Dolly catalog before a language
   with one (for example Dutch, then German); restart and check German.
   Reverse two available languages and verify the selection follows the list.
   Test English first and a catalog with a deliberately missing message.
3. Exercise all seven languages on the 640×256 Topaz/8 layout (with fonts
   matching PL and CZ where required), including repeated open, resize and
   close of the pickers. Verify Polish diacritics separately with AmigaPL and
   Latin-2 on the same strings and verify the manual installer in each mode.
   Confirm that the built-in English fallback still starts the application.
4. Check special path spelling from AmigaDOS for French and the Czech alias.
   If a GUI label is too long in a real font, shorten the translation without
   changing the English ID.

Sources: [AmigaOS Translation Guidelines](https://wiki.amigaos.net/wiki/Translation_Guidelines),
[NDK OpenCatalogA autodoc](https://d0.se/autodocs/locale.library/OpenCatalogA),
[Workbench localization](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_Workbench_Localization),
[AmigaDOS character-set conversion](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_AmigaDOS_Command_Reference),
[FlexCat catalog format implementation](https://github.com/adtools/flexcat/blob/master/src/createcat.c).
