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

## Qualification of e1f2da7

Host suite **55/55** passed on the exact commit. The MC68000 GUI, matching
plugins and native test harness cross-compiled. The private WinUAE 3.2
build (dos.library 47.30) exercised the actual Disk Vet cycle, source
file selection, Validate, and Save log on two DOS/1 ADF copies:

| Source state | Result |
| --- | --- |
| Healthy | Completed; zero referenced-free blocks, zero unknown owners and zero unchecked bitmap pages. |
| Root marks allocation bitmap invalid | Flag reported; reachable directory and file ownership still checked. Untrusted bitmap bits were not classified. No Repair button on this fixture. |

The binary SHA-256 was
`a6c3c2e477ce2b6469e033e0d5672530a3ab32fe43fa255e7dba3523862d35c0`.
Both ADFs and all binaries matched their SHA-256 manifest after the
scans. These are read-only GUI results from AmigaOS 3.2, not evidence of
a Validate-initiated repair write. AmigaOS 3.1, AmigaOS 2.x and physical
hardware were not tested in this run.

### Follow-up on the combined build

WinUAE AmigaOS 3.1 (dos.library 40.3) repeated both GUI cases and saved
logs on the combined Validate + Unformat build. The pristine ADF reported
zero findings; the invalid bitmap flag was reported without stopping the
ownership walk. Both ADFs remained byte-identical. No Validate-triggered
repair write was exercised in this test.
