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
conflicts, and safe relative paths. The scanner timestamp adapter,
GadTools connection, and selected-files writer are not implemented yet.
