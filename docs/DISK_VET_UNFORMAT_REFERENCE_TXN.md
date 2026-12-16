# Reference-only offline Unformat transaction prototype

The `DUR1` portable core covers the independently trusted **whole-disk**
reference path for SFS/0, SFS/2 and PFS/3 only. It does not cover the
selective DOS/1 codec, scan-only Unformat, a relocated volume, or
an untrusted reference. A ready plan is not permission to write.
**There is no physical-device, AmigaOS or GUI write adapter for this
prototype.**

## Safety contract and journal

An adapter must maintain exclusive control of the same stable physical
medium, with every mounted or DOS-registered volume absent and automatic
mounting blocked, for the complete operation and final verification.
The rechecked exclusive predicate includes an opaque 32-byte medium
identity and its capacity; a device path, unit number or idle result
alone does not suffice. The trusted reference remains independently
identified, immutable and byte-readable. The protocol is never safe
to use with a mounted or otherwise accessible intermediate filesystem.

The journal is big-endian and bounded: a 160-byte header plus 1–64
1,032-byte sector records and a 32-byte SHA-256 trailer. PFS/3 is limited
to 26 records by its proof, and SFS to its own allowed sector set.
The header binds format, selected one-based RDB ordinal, exact
512-byte geometry, disk size, medium identity, applicable root and
metadata bounds, SHA-256 of the entire original disk and SHA-256 of
the entire reference. Each record contains the absolute byte offset
and both exact 512-byte sector images. The trailer detects corruption,
not forgery. A separate durable-store adapter must approve, flush,
reread and retain an independently trusted receipt of the exact
packet on a separate persistent medium before a first write. Resume
and undo require authenticating that same receipt; reading an arbitrary
journal path and recomputing its trailer is not sufficient.

RDB qualification is stricter than new-HDF recovery: conventional
sector-zero RDB, nonoverlapping extents and partition metadata disjoint
from the RDB. Hybrid layouts, BADB remapping, drive init and multiple
embedded handlers are excluded. At most one embedded handler of the
exact selected filesystem type is accepted, after validation of its
FSHD/LSEG chain. SFS retains its single-partition proof restrictions.
PFS retains its bounded reserved-only patch scope. The old/reference
full-image proof and trusted reference are required even on undo.

## Interruption policy

1. **Prepare** uses the SFS/PFS proof, checks an independent full
   read-only shadow against the reference, audits it, and hashes both
   original and reference before and after the proof. No sector writes.
2. **Apply** requires every sector still in its original state and
   the durable approved packet receipt. Before apply, resume or undo,
   the core classifies all patch sectors and normalizes them to their
   recorded originals in a read-only view. It checks whole-disk
   fingerprints and re-derives the exact canonical rows against the
   trusted original/reference evidence. It rechecks the packet,
   retained lock and source fingerprints after the receipt callback.
3. **Resume** accepts only an exact prefix of postimages followed by
   exact preimages, in recorded forward order. **Undo** restores the
   prefix in reverse. SFS writes interior metadata first, then the
   trailing root, then the primary root. PFS writes non-root metadata,
   root-cluster tail, then the root header, where changed. Neither
   strategy makes intermediate states mountable or root commits atomic.
4. Every write is flushed and reread. Success requires exact expected
   prefix endpoint, whole-disk SHA-256 match and a fresh strict audit.
   An interruption after any attempted write is **uncertain** until
   authenticated recovery and verification. An out-of-order mix,
   a torn/unknown sector, altered unrelated data, identity mismatch,
   or unstable reference refuses writes. Keep both backups and
   the disk offline even on refusal; do not assume refusal means
   the disk was in an original or clean state.

## Qualification

The host mock exercises exact byte-for-byte apply and rollback using
an immutable reference, with independent persisted packet bytes passed
into resumed calls. The generated PFS/3 fixture covers all short prefix
lengths, pre-write failure, known-postimage failure, torn sectors and
flush failure in both directions. The three genuine AmigaOS 3.2 Quick
Format fixtures (SFS/0, SFS/2, and PFS/3) each yield nine patches and
also pass whole-image mock apply, subsequent packet-based resume/undo,
torn-sector refusal, altered source/reference refusal, and verification.
These are host simulations using native-format input files, not a
real cold media cycle, real durable-media or native write validation.
