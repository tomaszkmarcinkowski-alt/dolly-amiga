# Disk Vet: selective Unformat review

Use the existing resizable Disk Vet/Undelete progress and two-list GadTools
view rather than a new window family. After the read-only scan:

- **Items found** on the left shows relative paths and evidence. Display
  alternates for the same destination as `[1]`, `[2]` etc., newest valid
  modification DateStamp first. Equal valid times are ordered by source
  block; missing or invalid dates come last, also ordered by source block.
  Keep numbers stable as rows move. Numbering is display-only, not a rename
  and not a signal that file data survived.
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
and Abort confirmation as Undelete. Disk Vet adapts the row order, version
labels and action only. Classic DOS/0–5 dates are read from checksum-verified
headers; there is no DOS/6–7 date interpretation in this build. Invalid or
unavailable dates rank last.

**Review...** is a no-write preview, not a reconstruction writer.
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
