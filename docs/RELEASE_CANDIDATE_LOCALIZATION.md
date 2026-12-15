# Dolly localization release candidate

This is a release candidate, not an installed update or public release.
It combines the frozen APM/HFS work with the active localization branch.
The frozen branch and the earlier integration checkpoint stay unchanged.

## Release notes

- Dolly uses the optional system `locale.library` and AmigaOS Preferred
  Languages. Built-in English works without the library or a matching catalog.
- Catalogs: Polish, Czech, German, Finnish, Swedish, French and Italian.
  The package has 12 catalog files, including the Polish AmigaPL and
  ISO-8859-2 variants and the Czech ISO and legacy E2 directory variants.
- A Polish AmigaPL catalog is placed in the default program-relative drawer.
  With an ISO-8859-2 font, manually use the bundled ISO catalog there instead.
  Using the wrong pair can visibly substitute one accented letter for another.
  No installer or automatic font detection is included. Czech system-locale
  installation and legacy E2 fonts are not qualified by the current QA.
- Localized application UI includes operation selection, Settings, source and
  destination pickers, Warning Review, RDB review/draft/export, recovery
  selection, SFS rescue, and the principal Copy/Restore/Create Image preflight
  warnings and multipart retry controls. Long warning captions are elided
  using the current font; their full titles remain in the details pane.
- Transfer approvals preserve the final overwrite warning. If they cannot
  show its full safety wording, Dolly stops before requesting approval.
  When a path in the summary is abbreviated, the same review includes both
  full paths. Explicit RDB write/restore confirmation is still required.
- Some detail lines returned by filesystem engines, plugins or drivers
  deliberately remain in English; unknown externally supplied text is not
  inferred or passed to printf as a format. CLI, structured report keys,
  technical identifiers, on-disk metadata, and the plugin ABI are unchanged.

## Candidate verification

- Source revision: `cde6e92` (includes frozen APM/HFS `6d9cfe7` and
  localization integration checkpoint `fbbd09a`).
- Strict Release host checks with assertions: 92/92; clean MC68000 GUI
  and six plugins built. All 12 catalog variants and 21 archive files were
  extracted and compared with the staging set.
- Archive SHA-256:
  `e519c0ae4e5eadf336e5ac00981f8aa6e8d44f9d4c6ebf3e3c61a1b453e2b872`.
- Exact candidate executable on visible WinUAE / AmigaOS 3.2 at 640×256:
  main, Settings and physical Source picker in Polish with the included ISO
  catalog and a matching Topaz/8 font, in French, and in built-in English with
  no Dolly catalogs present. Polish Undelete opened both panes from a read-only
  ADF. French RDB Warning Review opened from a read-only HDF and Cancel stopped
  it. The fixture checksums were unchanged, and no disk write was approved.
  The built-in-English test had locale.library present.

## Before publishing

- [x] Verify the candidate ancestry, source revision, and checksum manifest.
- [x] Rebuild and run the strict host suite and MC68000 GUI plus all plugins.
- [x] Validate all packed catalog variants, stable numeric IDs, Amiga filename
  bytes and maximum text/format bounds. Keep the Alpha 11 delta and full
  translations review with the package.
- [x] Open the exact package on disposable WinUAE AmigaOS 3.2 at 640×256.
  Check built-in English with no matching catalog, translated Settings and
  endpoint pickers, and a representative recovery/approval dialog without
  authorizing writes to a disk or source image.
- [x] Record the exact scope of native checks. Do not equate older per-language
  or synthetic glyph diagnostics with certification of a system installation.
  No physical-hardware or AmigaOS 2.x test is part of this candidate pass.
- [ ] Obtain publication direction before making any tag, push or GitHub
  release. Prepare the public README/release notes before that action.

See [Localization](LOCALIZATION.md) for catalog installation and historical
native test details. Device-specific, destructive, and complete language
coverage is not implied by representative emulator checks.
