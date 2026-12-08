# PFS/3 Unformat from a trusted reference

The development host command `dolly-unformat-pfs` recovers an eligible
quick-formatted PFS/3 volume to a **new whole-disk HDF**. It is not a
scan-only repair. The operator must supply an independent, trusted
pre-format image of **the same disk**, not merely an image of a similar
volume. The two sources must be ordinary offline raw/HDF images of the
same size, up to 8 GiB. Keep an independent backup as usual.

```text
dolly-unformat-pfs --probe CURRENT-HDF PRE-FORMAT-HDF [PARTITION]
dolly-unformat-pfs --restore-from-trusted-reference CURRENT-HDF PRE-FORMAT-HDF NEW-HDF [PARTITION]
```

A multi-partition image requires the one-based RDB ordinal. Source
selection requires conventional, checksummed, nonoverlapping RDB
geometry and identical 512-byte-sector PFS/3 extents. Both trees and
their data and reserved maps must pass the complete PFS ownership
audit. The current tree must be empty and claim no user data;
the trusted reference must contain live entries. The entire images
must match byte for byte except for sectors in the selected PFS
reserved metadata area; this includes the boot code, other data,
unselected partitions, RDB and unused disk space. Read errors,
ambiguous layouts, an occupied current tree, post-format data
changes, and incomplete ownership all refuse the operation.

The host command retains both inputs read-only. After redoing the
scope and checking the preview fingerprint, it copies only to an
exclusive scratch file next to the named output. It flushes and
independently audits the result, rechecks both sources, and compares
the entire staged image byte for byte against the reference before
publishing by a no-clobber hard link. Existing output paths are
never replaced. Cancel or any failed check discards the scratch
image under normal execution. The destination directory should be
on a filesystem that supports hard links. Proof fingerprints detect
unexpected changes; they do not establish reference provenance.

No direct writes to the original, in-place repair, rollback journal,
mounted-device operation, GUI action, or lost-data guessing are
implemented by this path. The current metadata inspection feature
remains independent. A qualifying output matches the trusted
reference byte for byte; the scope check mainly demonstrates that
restoring it would not replace changed post-format payload or
neighboring bytes.

Host tests cover compact and super-index PFS/3, a neighboring
partition, wrong selection, changed RDB, boot and payload bytes,
cancel, failed scratch write/readback, source mutation during copy,
source-path aliases and refusing to replace an existing destination.
The synthetic cases are not a claim about all PFS3AIO formatter versions
or a physical-media qualification.

The host CLI also passed with a modeled empty state based on the
existing native PFS3AIO compact reference (partition PFQA0). Only
LBAs 514, 515, 542 and 548 differed, all in reserved metadata. The
staged output matched the independently retained reference exactly
(SHA-256 `96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20`);
both inputs remained unchanged. This host test did not invoke the
native Quick Format command, mount the restored output in WinUAE,
or exercise a physical Amiga. The portable core also compiled for
MC68000; the POSIX CLI remains host-only.

Genuine compact PFS3AIO positive: on WinUAE AmigaOS 3.2, the
pre-format PFQA0: image was mounted and its `Ref/Ref.bin` contents
verified. `SYS:System/Format DRIVE PFQA0: NAME QuickPFS QUICK NOICONS`
on a disposable copy produced an empty volume. After WinUAE closed,
the before/after inputs differed only at absolute LBAs 514, 515, 516,
530, 532, 534, 536, 538 and 552 (all reserved PFS metadata).
The host CLI independently qualified two old entries and restored
a verified new HDF byte-identical to the before image. The source
and reference SHA-256 digests stayed unchanged. The after image digest
was `d6b29b2e136918c01020f2feb056646ed0845a1af198b6b0c637c786a9534b28`;
the restored image digest was the reference digest shown above.
This verifies the host path against actual native Quick Format
output, not a native Unformat UI or a cold mount of the restored
image.
