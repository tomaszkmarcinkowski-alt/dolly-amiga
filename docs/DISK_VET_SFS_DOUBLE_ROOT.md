# Disk Vet: both SFS root checksums fail

Disk Vet can propose repairing **both checksums in a new copy** on an otherwise
consistent SFS/0 v3 or SFS/2 v4 RDB partition with 512-byte blocks, within the
existing flat-image size limit. This is not a reconstruction from a metadata
survey. Both roots must be readable at the two expected partition endpoints and
must still contain the correct identity, their own physical block number and
matching contents. Only the checksum, own block number and each root's
sequence are permitted to differ, and only the checksum words are changed.

Dolly independently overlays the two proposed checksums in memory and audits the
resulting volume against the selected RDB geometry. A valid transaction marker and
consistent administrative blocks, object/index tree, extents, bitmap ownership
and free count are necessary. Disagreement, unreadable/erased roots, unsupported
version, malformed or pending transaction metadata, unclear ownership, a
changed preimage, low memory or Stop yield no repair plan. Complete historical
structures cannot by themselves determine the current filesystem state; detached
metadata remains diagnostic or export evidence. The audit does not authenticate
historical provenance or verify file contents.

The GUI requires an explicit confirmation, revalidates the same two patches
before staging and again before publication, audits the staged result and compares
the entire source and copy with the two intended changes applied. All other
sectors are preserved, including neighboring partitions. The original source is
read-only and there is no in-place or journal replay path for this repair.

Host fixtures test both supported variants, byte-exact proposals while retaining
independent sequence fields, and refusal for missing or contradictory evidence.
An emulator cold mount is a separate qualification step.
