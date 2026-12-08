# Operation summaries: Save restore file

Use a shared, font-sensitive Warning-style summary with a neutral title
when the operation succeeds. Report the actual result, target, effects
already verified and what can be done next. Keep existing logs and
pre-write confirmations separate.

Only an explicit **Cancel** of an active operation may offer an optional
**Save restore file** action. It is not shown on success or on an ordinary
I/O failure. Backing out of a picker or a destructive confirmation is not
an interrupted operation; there is no file to offer if nothing started.
Show the unchecked control only when a valid recoverable state was
retained. When selected, expose **Select file…** to open ASL in save mode.
Cancel within ASL returns to the same summary and retains the state so
the action can be retried. Never claim a file was saved until verified.
Keep the Unformat-specific Intuition Yes/No → ASL Stop flow already
agreed; its summary reports the result without asking twice.

- **Create Image / Copy / Restore Image:** use the existing checkpoint
  rules. Before discarding a partial image, closing the active transfer
  or cleaning staging data, capture the verified progress and retain
  any data the checkpoint needs. Do not offer unsupported transfer
  shapes or treat a partly written batch as verified.
- **Restore RDB:** belongs in the pattern. Its original recovery copy
  must still be written and verified **before** any RDB sector is changed.
  The current Inventory writer is synchronous and has no user cancel
  point once the RDB write loop begins. Introduce cancellation only at
  a verified boundary with an actionable recovery record; never interrupt
  an active sector I/O or create a later restore file as a substitute for
  the pre-write copy. If the operation never wrote or an automatic
  rollback restored everything, do not imply further recovery is needed.
  Keep the original recovery copy on failure regardless of the summary.
- **Backup RDB/MBR, Surface Scan, and Convert:** use the same summary
  styling but no restore checkbox unless a resumable state actually
  exists. Save Log is separate, and Backup's saved path is its result.

This is the agreed UI and safety contract, not evidence that the new
gadget or safe mid-write cancellation has been implemented.
