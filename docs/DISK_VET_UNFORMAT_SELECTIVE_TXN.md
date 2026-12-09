# DUF1: selective DOS/1 Unformat journal prototype

This is a portable transaction for the read-only selective OFS/FFS
proof, not a feature wired to a physical device or the Dolly GUI. It
does not extend the DVM3 format. The existing native exact-reference
restore and fresh-HDF export are unchanged.

`dolly_unformat_selective_prepare` accepts a retained offline
`DollyVetSectorIO`, stable nonempty 32-byte media identity supplied by
the caller, a one-based RDB partition index, trusted old reference and
explicit selected file header keys with their trusted exact bytes. The
new journal keeps the keys in canonical order, exact pre- and post-images
of the proposed sectors, both layouts, and two SHA-256 bindings:
the entire current disk before the operation (including all untouched
sectors, RDB and neighbors), and the exact trusted reference extent.
Media identity is separate from the on-disk fingerprint: restoring a
byte-identical different disk or changing the opaque media identity is
not permitted. Geometry and partition coordinates are validated again
from the actual RDB. Only sector-zero conventional, nonoverlapping RDBs
with 512-byte sectors, below 4 GiB, and no disk-resident handler,
bad-block replacement or drive-init chain are eligible.

DUF1 uses big-endian fields, a 256-byte header, 1,032-byte ordered patch
records (64-bit offset, 512-byte before, 512-byte after), and trailing
SHA-256 of the entire serialized body. It rejects alternate length,
duplicate/unaligned/out-of-extent sectors, noncanonical header keys,
and structurally invalid root pairs. The digest is **not authentication**.
On Apply, the caller's `PERSIST_APPROVED` callback must bind the exact
user-approved packet to a verified independent persistent store,
flush and read it back; on Undo it must authenticate the stored packet
against the original approval/immutable trusted receipt, not merely
confirm a checksum or trust whatever packet was found at a path. If
that guarantee is unavailable, the caller must refuse. No native
durable approval/receipt provider is implemented here.

`dolly_unformat_selective_execute` reads the disk through those same
retained I/O callbacks. It independently recomputes the disk and
reference bindings, reopens the normalized exact preimage, reads the
selected header bytes again from the immutable trusted reference,
rederives the complete selective reconstruction, and byte-compares
every ordered patch. The disk and reference bindings are verified again
before attempting the first write. This catches changes while a
durability/approval callback was active. Cancellation is only supported
before sector writes begin.

## Whole-sector writing and cold undo

- On Apply, all sectors must initially match their original bytes.
  Write the original empty root with the allocation bitmap flag clear
  and a corrected checksum, then write the ordered file/directory and
  bitmap sectors, then publish the recovered root **last**.
- A cold Undo accepts an already-original disk, the fully recovered
  disk, or that exact dirty root and a contiguous prefix of verified
  postimage sectors. It rejects unknown/torn sectors and even a
  mixture of known images that is impossible under the protocol.
  Disable the root before Undo of a complete operation, restore the
  changed body in reverse order, then publish the original root last.
- Every write is flush/readback verified. A failed operation after
  the first attempted write is **uncertain**, never best-effort
  continuation. A valid cold retry can reverse only known whole sectors.
  A whole-disk digest and exact write-prefix check must pass with the
  root still disabled before the final root can become valid.
  An independently verified final filesystem audit plus full normalized
  disk digest and exact final root/body state are required for success.
- Keep the entire device offline throughout, including after any crash
  or uncertainty. An invalid bitmap flag does not prevent an operating
  system from trying to validate a mounted volume. A future adapter must
  prevent automount/revalidation and provide a stable identity; a journal
  does not make an unattended reboot or mounted repair safe.

## Qualification

The host fixture has an explicit two-partition RDB, one nested selected
file sharing a directory hash bucket with an unselected file, and three
patch sectors besides the temporary invalid-root transition. The test
covers each of the four write positions, on apply and undo, in four
failure modes: refusal before issuing a write, known full-sector
mutation followed by reported error, torn/unknown mutation, and failed
flush after mutation (32 injected transitions). Non-torn prefixes rolled
back byte-exactly; torn sectors were detected and refused with no further
write. The neighboring partition stayed byte-identical. Additional
refusals cover online/misidentified targets, changed reference bytes,
changes outside the target or in the RDB, unsupported RDB topology,
cancellation, fake but internally checksummed plans or selections,
malformed or unauthenticated packets, mutation inside the durable
callback, and impossible prefix order. A simulated stray write into
the neighboring volume keeps the root disabled and refuses rollback.
Separate host runs against disposable memory copies of a native
AmigaOS-formatted two-partition HDF restored `Sub/Large.bin` or
`Small.txt`, then reopened the flat reference and performed cold undo.
Both originals and both whole-memory undo results matched byte-for-byte.
Both source images on disk retained their original SHA-256; no real
device or WinUAE write was attempted.

## Optional DURF resume on guarded DOS/1

The portable guarded entry point authenticates the complete IFF envelope,
not only its DUF1 payload. The selected partition's boot sector is not part
of the selective filesystem patch set: PRE0 and END0 must be identical.
Dolly's transaction changes only its four DosType bytes to ABRT and checks
the physical readback before setting the dirty root or touching metadata.
The read view substitutes the original four bytes only for an exact
guarded sector. It refuses an unrecognized tail, prefix, geometry or
receipt. It restores the real DosType last, after a fresh audit and both
digest checks. The legacy, unguarded DUF1 path is still non-cancellable
once it starts writing.

The guarded host harness covers five explicit Stop boundaries with both
cold Resume and Undo at each, 24 injected forward-write/flush failures,
unrecognized guard tails and malformed or unapproved envelopes.
A cancelled preflight performs no writes; a media error does not offer a
resume file. A missing or unreadable ABRT is not treated as a restartable
state. None of these tests provides native raw-device authority.

## Native GUI selection proof

The Disk Vet Unformat review can verify selected DOS/1 entries from an
offline partition against a flat, trusted pre-format partition image.
It checks both the exact original path and the header identity, then
shows the sector count from an independently audited reconstruction
plan. Review names numbered for display are not substitute identities.
The action opens both inputs read-only. It neither creates an authorized
restore file nor exposes any native write entry point.

In WinUAE 6.0.3.0 with AmigaOS 3.2 and stock IDE, a review of the
disposable two-partition RDB fixture verified one selected file and its
ancestor folder, proposing three sector changes. A second reference with
a one-byte payload change was rejected. The selection remained available
for retry and all three input hashes were unchanged. Host suite: 67/67.
The separate native QA executable's controlled writes do not establish
that this GUI action has authority to write a production device.

## Read-only restore-file inspection

The DOS/1 transaction now exposes a read-only inspection using the same
cold-recovery checks as Resume before the first write. It requires the
complete IFF to match an independently authenticated receipt, the same
media identity, exact RDB partition and boot-sector tail with ABRT, an
allowed prefix of sectors, the normalized full-disk digest, the trusted
reference and an independently derived plan. The inspection never calls
the writer, flush or receipt-persistence callback. Success is evidence
about the inspected inputs, not authority to write or evidence of
controller exclusivity.

Host tests verified all five intentional Stop boundaries, including
a separate file-backed run with the interrupted image and receipt both
reopened read-only. Missing approval, changed receipt/envelope, a changed
ABRT tail, a change to the neighboring partition and cancellation were
refused; the full image was unchanged. All 67 host tests passed.
A private stock QA executable exposes CHECK FFS for an interrupted HDF
copy without opening a native device. It cross-builds for MC68000 and
is not exposed in Dolly. In WinUAE 6.0.3.0 / AmigaOS 3.2, two fresh boots
ran it against the actual stopped IDE QA image (SHA-256 1ae58d3a…);
the matched external IFF was accepted and the copy with one byte changed
was refused. Both launches used read-only input mappings and no target
controller was attached. Host hashes confirmed inputs stayed unchanged.

## Disk Vet GUI: inspect an image with ABRT

Selecting an offline RDB image in Disk Vet → Unformat offers Actions when
a DOS/1 PART has an ABRT boot marker. Check restore file requests the
exported IFF, an exact approved copy independently retained on another
AmigaDOS volume, and the trusted flat pre-format partition image. The
approved copy is supplied by the operator; it is not generated by this
action and checksums from the untrusted export do not authorize it.
All four inputs are opened for reading. The approved contents, the
interrupted prefix and the rest of the disk are checked against the
same planner used for resume. This is an image-content match only:
no physical-device identity, persistence, or write permission on the
source is attested. The subsequent copy actions have their own gate.

WinUAE 6.0.3.0 / AmigaOS 3.2 (dos.library 47.30), native MC68000 build:
accepted the known stopped IDE QA image with valid matching IFF,
rejected a one-byte modification and refused the same-volume approval
copy. The five input SHA-256 digests were unchanged. No native target
controller was attached. Host tests 67/67 include reference changes,
wrong lengths, aliasing and byte-exact image comparisons after inspection.

## Disk Vet GUI: resume or undo into a new HDF

After a verified inspection, Resume and Undo can materialize a new image
on a separate AmigaDOS volume. The original, reference and both IFFs
remain read-only. Dolly writes a new temporary image, closes its shared
handle, then opens that temporary file using an exclusive lock. It refuses
unless a competing shared lock returns object-in-use and the extent is
exact. This is a guest filesystem test only; it is not raw device
exclusivity. See the [AmigaDOS file access documentation](https://wiki.amigaos.net/wiki/Basic_Input_and_Output_Programming)
and [AmigaDOS ROM Kernel Reference Manual](https://www.aminet.net/docs/misc/rkrm-dos.pdf#page=75).
The transaction checks the staged bytes again before writing any filesystem
patches. Flush/readback checks each write; an independent read-only reopen
must yield the same whole-image digest before Dolly assigns the final name.
A failed or cancelled stage is never promoted to the final name.

WinUAE 6.0.3.0 / AmigaOS 3.2 (dos.library 47.30), using a newly formatted
guest FFS volume: two 516,096-byte outputs matched independent controls
byte-for-byte, both immediately and after a clean reboot. Resume SHA-256
was 0b8770a5787b81acbdb9f4db8f6d12efe29cc4ea7589812e5b88d4155693d593;
Undo SHA-256 was
bfb46cff3f89d525e0ebaa12f07a7c4a273bff8ae1240c6f6e0a97771674a34f.
The interrupted image and three supporting files stayed unchanged.
The source-volume destination was refused; the guest output volume
contained only the two final HDFs. Earlier tests of upgrading a shared
file handle with ChangeMode refused on all three tested handlers;
the delivered implementation does not use that upgrade path.
Host tests 67/67; these include rejection of an unhonored exclusive lock,
wrong IFF, invalid mode and out-of-range staged writes. Fresh Apply,
automatically persisted approval, raw devices and power-loss durability
are not qualified by these tests.

### Staged DOS/1 Apply from the reviewed selection

The read-only staged Apply preparation now binds each selected header to its
exact reviewed path and to the caller's expected RDB partition and transaction
binding. It produces the guarded IFF with the original 512-byte boot sector
(including the original DosType), but does not approve an operation or write
anything. The staged Apply adapter rechecks the supplied target layout,
transaction binding, whole image, reference and exact patch set. It requires the
caller's approved IFF to be persisted and re-read on an independent store
before its first mutation (ABRT at the selected partition start).

On controlled Stop the adapter only marks a stage eligible for retention if the
core can verify the exact guarded state. An I/O failure alone does not qualify.
The eventual GUI must verify a retained stage again after closing and reopening
it, distinguish it from a completed image, and make the portable IFF export
optional. Do not retain an uncertain stage as a final image. A separately
durable approval is not interchangeable with that optional export. The
staged adapter is not wired to Apply in the GUI and grants no raw device write
authority.

The host suite exercises complete Apply, Stop after the ABRT write and Resume
to the exact expected image, with wrong path, extent, binding, unavailable
approval and changed neighboring data refused before writes. The file-backed
host harness also prepares from the checked selection, flushes the approved
record, closes and reopens it read-only and compares its exact bytes before
writing. It then tests Stop, reopens both files, and verifies Resume and Undo
against complete control images. All 67 host tests passed; the MC68000 GUI
and FFS plugin cross-built. No new WinUAE run or physical-device qualification
is claimed for Apply.

**Native GUI integration (staged HDF only).** From a scanned offline RDB
disk choose the DOS/1 Unformat review, pick exact files, then use
`Verify selection...` and `Apply to new HDF...`. The new HDF must be on
a different destination from the raw source and reference. The approval
record is an explicitly approved separate file on a recognized disk volume
(not RAM:). Before ABRT, the adapter flushes the exact record, reopens it,
then verifies it again under its final name. No existing image or raw
device is opened for writing. The new working file remains a private
stage until an exclusive file lock, exact plan, full transaction verification
and close/reopen readback succeed. A stopped stage is retained only after
full verification with ABRT; it is not a completed or mountable image.
Only that Stop summary offers `Save restore file`; enabling it reveals an
ASL save button. The independently kept approval record is still required
for the currently implemented Check/Resume action. This workflow does not
prove raw-device exclusivity or survival of an abrupt power loss.

WinUAE 6.0.3.0 / AmigaOS 3.2 (dos.library 47.30): full Apply from the
exact reviewed DOS/1 file list on the disposable read-only IDE input
passed. The new 516,096-byte HDF on a native FFS work volume had SHA-256
`0b8770a5787b81acbdb9f4db8f6d12efe29cc4ea7589812e5b88d4155693d593`
and compared byte-for-byte with the independently retained expected image.
The 4,524-byte approval record was saved on a distinct native FFS guest
disk. The same-volume approval path was refused. The source disk image
and the reference retained their original hashes. The 67 host tests passed
and the MC68000 GUI and FFS plugin built. This test did not perform a raw
write to the source controller.

The same GUI build also passed actual Stop and portable restore export:
the timed WinUAE run used the Stop gadget after approval. Reopening the
interrupted 516,096-byte HDF showed ABRT in exactly the first four bytes
of partition LBA 512; the other 508 boot-sector bytes and RDB were
unchanged. Only LBAs 512, 576, 577 and 579 differed from the quick-formatted
source. In the Warning window, checking `Save restore file` opened
the path via `Select file...` and the exported FORM IFF matched the
separately approved record byte for byte (SHA-256
`8ba0ae74891799978075ea8f44ffa75ade623c99b4de4f1b3337fcc9b6d8ff80`).
After closing WinUAE and booting a fresh instance, Check and Resume
accepted these files and produced a complete HDF exactly equal to the
independent expected image (`0b8770a5...`). Only LBAs 576, 577 and 579
differed from the source; the original DosType was restored. The source
and reference hashes did not change.

### GUI retest after removing the separate terminal barrier

WinUAE 6.0.3 / AmigaOS 3.2 (dos.library 47.30), using the MC68000
build for `438bdb4` (Dolly SHA-256
`7d622a054f863f532b5f8e1114ddb42774dad9c199bce82980044ccc67f0acab`).
Disk Vet accepted the stopped DOS/1 HDF and the matching external
IFF through the normal GUI requesters. Resume to a new HDF and Undo
to a new HDF on a separate guest FFS volume both matched the two
independent 516,096-byte controls above, after the GUI's standard
final reopen. Saving to the source volume was refused. The four
input hashes were unchanged and the output volume showed only the
expected final images, with no new temporary file left. This
retest covers the staged file path, not GUI writing to a raw device.
