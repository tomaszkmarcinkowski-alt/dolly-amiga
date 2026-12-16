# Disk Vet: selective Unformat review

Use the existing resizable Disk Vet/Undelete progress and two-list GadTools
view rather than a new window family. After the read-only scan:

- **Items found** on the left shows relative paths and evidence. Display
  alternates for the same destination with `_001`, `_002` etc., newest valid
  modification DateStamp first. Equal valid times are ordered by source
  block; missing or invalid dates come last, also ordered by source block.
  Keep numbers stable as rows move. Numbering is display-only, not a rename
  and not a signal that file data survived.
- Same-named sibling directories with different surviving header keys get
  draft names such as `Work_001` and `Work_002`. Rank by directory DateStamp
  (newest first; missing dates last; block key breaks ties). Generated names fit 30 bytes (DOS/0–5) or 107 bytes (DOS/6–7).
  Shorten only the end of the base name, never the number. Preserve every
  original name, including a literal `Work_001`, and skip suffixes that
  would collide after truncation. Files keep the
  directory identity referenced by their checked parent chain, not whichever
  directory has the closest date. A currently allocated ancestor might
  reuse the old directory sector, so Unformat stops that chain and labels it
  with `unknowndir-NNNN`; Undelete keeps its original behavior. A surviving
  free header is still a lead, not proof of historical ownership.
- **Selected for rebuild** on the right, with the existing double-click
  behavior and selected count/bytes. Start empty. Do not silently overwrite
  or replace a selected version: at most one candidate per case-equivalent
  path, and no file can be an ancestor directory of another selection.
- Distinguish files eligible for rebuild from export-only and overwritten
  or unverified candidates. Keep the latter visible with their reasons;
  do not let an uncertain timestamp, signature, or allocation bit enable an
  in-place write. Unresolved parent paths require a separate safe location
  or a deliberate rename; do not graft entries into the wrong directory.
- **Review rebuild** creates a draft of the new structure from the selected
  stable identities and shows it before writes. An exact whole-reference
  restore is still a separate action and never writes an unreviewed
  selection. Selection must feed a filesystem-specific builder, not be
  silently ignored by the existing root/bitmap patch path.
- Recheck chosen identities and content evidence, stage the new graph
  without writes and audit it. If an in-place plan is supported, it stays
  offline, requires a durable external journal and explicit final Warning;
  otherwise offer export to another volume under the existing safety rules.

The portable model and host test are implemented in
`dolly_unformat_selection`: ordering, stable versions, native international
case folding, unknown dates, eligibility, duplicate and file/directory
conflicts, and safe relative paths. `Actions > Review files` uses the real
Undelete scanner restricted to the already selected offline RDB partition.
It feeds the same file rows, ListViews, resize, double-click moves, counters
and Abort confirmation as Undelete. The Unformat-specific scan action requires
revision 2 of the Undelete API in `ffs.plugin`. Disk Vet adapts the row order, version
labels and action only. Dates are read from checksum-verified
headers for DOS/0–7. DOS/6–7 use the LNFS timestamp at longwords 113–115
per the [AmigaOS LNFS layout](https://wiki.amigaos.net/wiki/DCFS_and_LNFS_Low_Level_Data_Structures),
checked against file headers on the native-derived DOS/6 and DOS/7 reference
fixtures. Invalid or unavailable dates rank last.

**Review...** walks a read-only proposed tree from the exact selected header
identities; the preview reports file and distinct parent-folder counts. It
rejects repeated source headers or inconsistent paths before traversing the
draft. This tree is not a reconstruction writer.
Structurally recoverable but historically unverified rows can be included
in the draft only; the strict rebuild eligibility check never accepts them.
No selected-files metadata writer is active. **Reference actions** contains
the separate exact whole-reference restore and its undo.

WinUAE 3.2 GUI smoke on the MC68000 executable SHA-256
`9f0069e295498cafc324a9fc4221f832c9ba9e36d8c5feb78b424db9373fd7ee`:
a native-based DOS/4 fixture contained two unlinked headers for
`Flock/AAA-Duplicate` with different validated DateStamps. The shared window
displayed both ranked rows, moved one on double-click, rejected a second
selection for that same path and opened the preview. The full HDF remained
byte-identical and no journal or output file was created. All 57 host tests
and the MC68000 build passed.

Selected-tree preview qualification (MC68000 executable SHA-256
`2b796ab58916f71a599f884c58d586df1ec237d71e5bc112fee05224579fb4ea`):
in WinUAE AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), choosing version
[1] of the DOS/4 duplicate left [2] in the source list; **Review...** then
reported one file and one folder. Neither result directory contained output.
A cold whole-image SHA-256 comparison on 3.1 matched the original
16 MiB padded fixture (`fea06b0741b9223f50e05c5828747b9e13d4d3bcee8f37585d6b3e3555ce7d51`).
The 3.2 instance was left open, so a cold hash was not taken there.
The LNFS date helper was also checked at host level against the previously
generated DOS/6 and DOS/7 native reference snapshots. The full host suite
passed (57/57); no real-Amiga or OS 2.x tests were run.

Numbered-directory qualification (MC68000 executable SHA-256
`355700096a3ead7aca1e8aaac999c6974a2adaebef5e5a2484f342d40c711bde`):
the DOS/4 test fixture had two free, checksummed Flock headers (867 and
1127). File keys 943 and 945 carry different parent keys, and their dates
were deliberately ordered opposite their parent dates. In WinUAE 3.1 and
3.2, both `Flock [1]/AAA-Duplicate` and `Flock [2]/AAA-Duplicate` could
be selected at once; the draft reported 2 files and 2 folders. Both output
directories remained empty; after closing 3.1 its whole-image SHA-256
matched its starting value (`46cb8b6c8a0535fbde2abcd17eb5dbb76e576ffffec21deb69232c997ecbd8f0`).
The 3.2 preview was left open. The 57 host tests passed, including a
currently allocated parent becoming unresolved for Unformat but not for
Undelete and a literal numbered name reserving its suffix.

Suffix and length follow-up (MC68000 executable SHA-256
`69f82d54abc489a8e1441770fe77848ceb1d544c384cc3dccbdf6fc06f27967d`):
in WinUAE AmigaOS 3.2, 30-byte DOS/4 names were shortened to 26 base bytes
plus `_001` / `_002` in both file labels and directory draft names. The
two numbered directories stayed separate; choosing both display versions
of one original file still produced a selection conflict. The accepted
draft reported three files in total and two folders; the result directory
remained empty. All 57 host tests passed, including suffix collisions
between different truncated stems and the 107-byte LNFS limit.
