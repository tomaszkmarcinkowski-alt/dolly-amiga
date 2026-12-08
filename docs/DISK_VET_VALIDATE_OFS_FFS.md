# Disk Vet: Validate OFS/FFS

Choose **Disk Vet → Validate OFS/FFS**. This mode is for cases
where the AmigaDOS filesystem handler cannot validate the volume. It
does not call that validator or rely on its allocation decisions.
It uses Dolly's existing read-isolation guard for a registered device.
It can also run on an unmounted device, a selected supported partition,
or a flat RAW/ADF/HDF source. In an RDB image it offers only OFS/FFS
partitions. It does not inspect unrelated partition contents.

The first pass starts at the checked root and follows directory, file,
extension and supported auxiliary metadata references. Duplicate claims,
bad headers or links, loops and out-of-volume references are reported.
Ownership checks can proceed even if the root marks the bitmap invalid
or an otherwise addressable bitmap page has a bad checksum. A malformed
root or untrustworthy bitmap pointers stop that walk. Special entries
not handled by the existing audit still make the result incomplete.

Only after a complete ownership traversal does Validate compare
allocation with ownership. It reports referenced blocks marked free,
and allocated blocks whose owner was not established. It never trusts a
page with a bad checksum or takes a root-flagged invalid bitmap at face
value. Details are capped at eight examples per type with full totals
in the log. It does not verify the contents of file payloads.

Validation itself makes no disk changes. Independently verified repairs
are available only through the usual Disk Vet preview, confirmation and
verification flow. In Validate, a bitmap proposal that frees a block
without a confirmed owner is not offered, including DOS/0 and DOS/1.
A mount-registered logical source remains copy-only; writing in place
requires the supported offline RDB disk path. Use the regular Disk Vet
repair coverage documentation for journal and undo rules.

A matching `Plugins/ffs.plugin` is required: operation manifest FVET
revision 5 implements read-only request version 2 without a structure or
operation ABI change. Request version 1 remains the ordinary audit and
Undelete traversal. An older FVET module is rejected rather than silently
falling back to the ordinary audit.

Host checks cover an intact volume, invalid bitmap flag, invalid bitmap
page checksum, unconfirmed allocations, referenced free blocks, conflicting
owners, cancellation, and exclusion of a neighboring non-OFS/FFS
partition. The test verifies the complete input stays byte-identical.
