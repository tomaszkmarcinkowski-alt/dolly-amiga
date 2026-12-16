# Alpha 10 Unformat release gate (working record)

## Verified paths in the current branch

- Selective offline OFS/FFS scan, version and directory selection, and
  rebuild to a fresh FFS HDF. Native GUI write and exact cold readback
  on AmigaOS 3.1 and 3.2 included both numbered directories and excluded
  the unchosen file version. DOS/7 added ASL cancellation and exact
  cold recovery of a long-name file on 3.2. No selective in-place write is exposed.
  See [native test details](DISK_VET_UNFORMAT_REBUILD_HDF.md).
- Exact same-geometry OFS/FFS reference restore and cold undo are a
  separate existing route, not a way to apply a selective preview.
- SFS/0, SFS/2, and PFS/3 with a trusted whole-disk pre-format reference:
  6/6 GUI runs in WinUAE 3.1/3.2 restored to new images matching the
  archived originals byte-for-byte; all inputs unchanged. Native PFS/3
  cold readback matched. SFS/0 and SFS/2 each cold-mounted read-only on
  AmigaOS 3.1 and 3.2 and passed 40 file comparisons in all. No
  scan-only or in-place writer is exposed. See [GUI scope](DISK_VET_UNFORMAT_REFERENCE_GUI.md).
- Integrated host suite: 64/64 including the new transaction engines.
  The separate native fixture host matrix passed 20 SFS refusal tests,
  including data written after Quick Format.

## Do not mark the release ready before closing or explicitly deferring these

1. **Selective in place:** trusted-reference-only DOS/1 planner proof
   (`8130cf2`) is read-only. Complete the separate journal/apply/undo
   safety proof before adding a device entry point. Test each interrupted
   state, rollback after cold restart, revalidation after reference,
   outside-sector, media, or selection changes, and unchanged neighbors.
   The portable DUF1 engine now passes 32 interrupted apply/undo cases,
   including exact rollback of known full-sector states and refusal of torn
   sectors. Its native adapter is still missing. Do not route a selected
   subset through the existing exact-restore action.
2. **SFS/PFS in place:** full-reference staged HDF is ready. SFS has a
   bounded exact patch list, PFS has independent ordered patch proof
   (`93546b7`). Portable DUR1 passed apply, resume, and undo on simulated
   devices using native SFS/0, SFS/2 and PFS/3 Quick Format pairs.
   This is not a native writer. A durable, independent
   journal, authenticated recovery evidence, verified sector ordering
   with the source kept offline, and rederivation after cold restart
   must precede any native apply/undo. Do not mount intermediate states.
   Do not infer the old tree from internally consistent stale blocks.
3. **Final candidate:** rerun the consolidated host and WinUAE tests
   for the actual candidate, including refusal/cancel/rollback paths,
   and record firmware, plugin compatibility, and exact package hash.
   No AmigaOS 2.x or real Amiga runtime claims. Prepare the separate
   Polish BBCode announcement with verified links only after URLs exist.
   No push or publication has been authorized by this round of work.

### Native device gate

The current native RDB scanner retains an `IORequest`, checks for registered
partitions and changes in the driver's open count, and compares standard
INQUIRY bytes and geometry. These checks are useful but do not acquire an
exclusive lock, prevent later mounts, or distinguish two otherwise identical
disks. A mount or open-count check is a snapshot, not an exclusion guarantee.
A unit number, device model, volume name, or successful `Inhibit()` is not
sufficient to enable the two new transaction engines. The documented
[Exec open flags](https://wiki.amigaos.net/wiki/Exec_Device_I/O) are
device-specific, and the [classic SCSI example](https://wiki.amigaos.net/wiki/SCSI_Device)
opens a unit without an exclusivity option. The [RDB documentation](https://wiki.amigaos.net/wiki/Expansion_Library)
says a `PBFF_NOMOUNT` partition can still be mounted manually, so this
flag is not a general write interlock.

A native backend must independently establish (1) continuous exclusive
access for the complete transaction, (2) a stable identity checked on apply
and cold recovery, and (3) a backup on independent durable storage plus a
trusted receipt that binds the exact previously approved journal packet.
A journal's own checksum cannot serve as that receipt. The existing
exact-reference OFS/FFS route is separate; its availability is not evidence
that the new prerequisites have been met. If any of these prerequisites
cannot be established, leave the original unchanged and offer new-HDF
recovery instead. Witness absence, identity mismatch, and torn sectors
must not become override prompts.

### Maintenance-mode feasibility

The [AmigaOS 3 OpenDevice autodoc](https://developer.amigaos3.net/autodocs/exec.library/OpenDevice.html)
allows driver-specific exclusive modes, not a generic exclusive-open flag.
The documented [trackfile.device](https://developer.amigaos3.net/autodocs/trackfile.device/)
supports floppy-size ADF images, not these RDB hard disks. An AmigaDOS
maintenance boot and pre-existing NoMount flags can reduce accidental
mounts but do not reserve the raw device. Holding a file lock on an HDF
would test the transaction on an image, not establish that the real-disk
backend can isolate a disk. Do not silently substitute either for device
qualification.

A feasible continuation is to target one explicitly supported controller
or maintenance backend rather than all shielded/offline units
generically. Before exposing it, demonstrate that a competing DOS mount
or second raw open/write is rejected while the job runs, the original
media is positively identified after reboot, and reboot cannot activate
an intermediate filesystem before verified Resume/Undo. Use disposable
WinUAE copies for those rejection/rollback tests. No supported adapter
with those guarantees has been identified in the current checkout.
The alternative is to explicitly defer the **new** raw-device modes and
qualify the existing image recovery paths for an Alpha 10 candidate.

### ABRT experiment: persistent interrupted-operation marker

A marker written only after Stop cannot help after power loss. Evaluate a
deliberate guard **before** the first filesystem write: save the original
checksummed PART sector and proposed guard in a verified independent
journal, write and verify a guarded PART (candidate: DosType `ABRT` and
`PBFF_NOMOUNT`), then retain it through apply/resume/undo until the final
state has passed an independent audit. Restore the original PART last.
Neither the filesystem's first four bytes nor the guarded PART alone
enforces exclusive access during a live session. Do not mount intermediate
states; a forced mount is outside this guard. A torn PART, an unmatched
journal or a wrong disk must refuse normal resume; never blindly recreate
the original PART or restore other sectors. The existing journal engines
currently do not authorize any PART writes.

Dolly could recognize the guarded PART on startup and ask for an authenticated
journal to Resume or Undo. Bind the journal to stable media identity, original
and guarded PART sectors and exact transaction; don't assume that unused bytes
or zero-filled sectors are free to repurpose. Keep recovery data on an
independent durable device, not on the target. An on-target locator is
optional only if a proven, explicitly allocated storage scheme exists.

Host fixture preparation (not an AmigaOS result): twenty disposable RDB HDFs
(4 families: DOS/7, SFS/0, SFS/2, PFS/3; 5 cases each). The healthy mountable
control is compared to first-partition-sector ABRT only, PART ABRT only,
PART NoMount only and both PART flags; variants differ from their controls
in exactly the intended single sector. All PART checksums pass.
WinUAE 3.1/3.2 next: use a verified controller and installed filesystem,
prove each control actually auto-mounts and reads a known file, then cold
start each variant and distinguish registered drive, handler activation,
NDOS appearance and actual readable mount. Verify whole HDFs unchanged
after read-only test runs. These are mount-behavior checks, not approval
to change real media or to enable Dolly's native writer.

#### Cold-start results (2026-12-08)

WinUAE, AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), using disposable
read-only HDF attachments. All 35 qualified boots used one test image
at a time. Verified the full image SHA-256 after each boot; all matched
their expected fixture. Read each healthy control's known file through
AmigaDOS and checked its bytes against a retained reference. The FFS
control payload (9,999 bytes) was the same in both runs. The SFS marker
was 33,000 bytes and the PFS reference file 24,576 bytes.

| OS / filesystem | Controller | Healthy control | First sector ABRT | PART ABRT only | PART NoMount only | PART ABRT + NoMount |
| --- | --- | --- | --- | --- | --- | --- |
| 3.1 DOS/5 | UAE | Mounted, file verified | Unreadable, device listed | Device listed only | Not listed | Not listed |
| 3.2 DOS/7 | UAE | Mounted, file verified | Invalid/unknown, device listed | Device listed only | Not listed | Not listed |
| 3.1 SFS/0 and SFS/2 | IDE | Mounted, files verified | Not a DOS disk, device listed | Device listed only | Not listed | Not listed |
| 3.2 SFS/0 and SFS/2 | IDE | Mounted, files verified | Not a DOS disk, device listed | Device listed only | Not listed | Not listed |
| 3.1 and 3.2 PFS/3 | IDE | Mounted, files verified | Not a DOS disk, device listed | Device listed only | Not listed | Not listed |

"Device listed only" means `Assign` listed the device but `Info` had
no corresponding disk or volume. "Not listed" means neither command listed
the target device/volume after boot. This does not disclose internal handler
state or rule out a deliberate raw open or manual Mount.

Two negative controls were excluded before scoring: the AmigaOS 3.1
DOS/7 fixture did not mount, so DOS/5 was used on 3.1 instead; the original
PFS fixture lacked a boot-loadable handler. For the scored PFS matrix the
existing PFS3AIO 19.2 handler (SHA-256
`185fae785d0f6e15a1936ecb44e4cb18a21b6f701094c57edbd331e5f9a16047`)
was placed in checked, dedicated RDB reserve blocks of the **QA copy**
(FSHD LBA 2, LSEG 3–123, partition begins on LBA 512). Bootstrap
layout follows the [RDB documentation](https://wiki.amigaos.net/wiki/Expansion_Library).
The original PFS HDF and every sector inside the partition were unchanged
when constructing the healthy baseline; each scored variant had the same
handler and differed only at the tested first partition sector or PART
sector. The healthy boot-loadable PFS control SHA-256 is
`2f31779ec49285ea75d5e6ed56bc4b019a5a4e1251e2cf220c50105d2421242b`.
Per-boot profiles and logs are retained with the private QA fixtures.

Use **NoMount + PART ABRT** as the candidate *persistent boot guard*:
NoMount suppressed the normal DOS device entry in all seven environments;
ABRT identifies the Dolly marker. A first-sector marker alone still left a
visible invalid device, and a PART tag alone did not remove the DOS entry.
No Dolly write path, concurrent-access isolation, deliberate Mount, damaged
PART, or reboot-and-resume/undo was exercised by this matrix. The Alpha 10
release gate still requires the separate exclusive native backend and a durable,
independently authenticated transaction. Do not rerun this matrix unchanged.

#### Guard transaction host model (2026-12-08)

The Python tests now exercise a **separate outer guard** around approved,
ordered filesystem patches on a mock offline unit. They do not enable native
I/O. The model accepts one checksummed PART in a whole-disk 512-byte RDB;
the existing filesystems' planners remain responsible for which sectors
may be changed and in what order. The independent durable store and
retained lock in the model are simulated contracts, not implementations.

- The canonical receipt binds media identity/capacity, PART location, exact
  original and derived guarded PART, approved sector order, and both
  normalized whole-disk digests. The guard preserves the descriptor apart
  from ABRT, NoMount, removal of Bootable, and its checksum.
- Apply requires a durable approval before the first write. The guarded
  PART must flush and read back before writing filesystem data. Resume and
  undo replay only from verified exact prefixes. An unguarded original
  cannot silently resume; it needs an explicitly reapproved Apply.
- Audit is passed the logical whole disk with its original PART overlaid.
  The original PART is physically restored **last**, after the terminal
  disk matches the approved state. An authenticated cold repeat whose goal
  was already reached writes nothing. A torn/unrecognized PART, wrong
  medium, lost lock, bad digest or altered packet is not an override path.
- Host tests include 45 interruptions at guard, payload and finalization
  writes (before write, full write retained, torn write, failed flush or
  lost lock across apply and undo), plus stale receipt, unexpected sectors,
  invalid position, failed guard readback and failed final audit. Each
  torn/unknown state refused subsequent writes. Three additional passes
  exercised the envelope over the retained single-partition WinUAE SFS/0,
  SFS/2 and PFS/3 Quick Format pairs on a **host mock**, recovering either
  terminal image byte-for-byte after an interruption. This does not test
  the order required by their actual filesystem engines or a native
  durable receipt. Full host CTest: 65/65.

For the next native step, reuse the existing filesystem planners through a
guarded, range-checked I/O adapter rather than copying the mock's test
patch ordering. Integrate the auxiliary receipt as one atomic authorization
envelope and keep it through cold recovery. The adapter must hold the
actual device lock independently of the model, while projecting the
original PART read-only to the inner planner and never allowing it to write
outside the approved partition. A guard release must consume the inner
engine's terminal audit, not a GUI success indication.

#### Additional backend check

[PiStorm PiSCSI upstream](https://github.com/captain-amygdala/pistorm)
is a real candidate for a cooperating backend: it can map an HDF or a raw
host block device through an Amiga-side driver. It is not a qualifying
unmodified backend: its [mapping code](https://github.com/captain-amygdala/pistorm/blob/main/platforms/amiga/piscsi/piscsi.c#L333-L378)
opens the backing object for shared read/write and goes on to discover
partitions. A PiSCSI-based prototype would need a deliberately unmapped/
offline maintenance unit, an enforced host ownership handle for raw
backing media (not a cooperative HDF advisory lock), and an exclusive
driver protocol rejecting new and queued Amiga I/O from other handles.
This would be controller-specific, not a change to stock scsi.device.
No PiStorm device or physical media was accessed.

#### Revised direction: partition-sector marker and same-medium journal

The earlier PART/NoMount experiment and host model are retained as evidence,
not as the intended product path. The current direction is to change only
bytes 0–3 of the selected partition's sector 0 to ABRT while it is incomplete.
Do not write disk LBA 0 unless it is itself the qualified partition start;
do not change PART, flags, or the remaining 508 bytes to store a journal.
Keep the original DosType explicitly in the journal together with the entire
original sector and exact intended final sector. Returning to a readable
filesystem is the last verified sector write. The guard does not replace
exclusive access.

Read-only inspection of seven QA HDFs (DOS/4–7, SFS/0, SFS/2, PFS/3) found
DosEnvec size 16, so no de_BootBlocks field was present. Nevertheless
[AmigaOS documents both boot paths](https://wiki.amigaos.net/wiki/SCSI_Device#Amiga_BootStrap):
without de_BootBlocks a hard-disk boot node uses BootPoint; a qualifying
nonzero de_BootBlocks can load executable boot blocks from the beginning of
a partition. The two SFS samples each had 19 nonzero bytes after DosType,
and [SFScheck treats block 0 as a root block](https://github.com/henrikstengaard/smartfilesystem-src/blob/master/SFScheck/SFScheck.c#L815-L837).
No universal free space in sector 0 follows from absence of boot code.

Prefer an explicitly provisioned journal area on the same physical disk,
disjoint from the target filesystem, RDB structures, handlers, and all other
partitions; a dedicated service partition is one option. Treat its layout
and extent as validated inputs, not inferred from zero-filled sectors.
The journal must survive reset and be discoverable without mounting the
incomplete volume. Validate/persist/read back it before writing ABRT,
retain it until the final sector is verified, and never repartition a
recovery disk implicitly. An optional copy on another medium would protect
against loss of the original media; a same-medium journal is designed for
interruption, not whole-media failure. Do not equate its checksum with the
trusted authorization receipt. For the native gate the device/backend must
provide a durable flush and exclusive access to both approved ranges.

#### Current decision: optional external IFF on Stop

This replaces the service-partition/same-medium journal proposal above.
Only the target partition is writable by Unformat; in particular, no extra
sectors on the source disk, RDB flag changes, or code/metadata overwrites
outside the intended repair. Arm and verify the four-byte ABRT guard in
partition sector 0 **before** the first filesystem write. An aborted
write must stay marked even if the user declines a resume file, cancels
ASL, has no ASL, or the file cannot be verified. Do not mark a cancelled
read-only scan or a transaction that completed and passed audit.

Planned Stop flow: quiesce raw writes, verify the guard, then present
an ordinary native Intuition Yes/No question (No is the safe default).
Only Yes opens the existing ASL save picker. Save and flush to a
separate physical medium, then read back; do not overwrite an existing
approved transaction silently. No/Cancel saves nothing and does not
remove ABRT. If the device connection is lost or the guard readback is
uncertain, report that rather than claiming that ABRT was set.

The portable `FORM DURF` codec now wraps an appropriate DUF1 or DUR1
packet with HEAD (v1, engine, original DosType, sector size and byte
extent), PRE0 (exact original 512 bytes), END0 (exact verified intended
512 bytes), TXN (inner packet), and SHA2 (structural integrity digest).
It checks the exact file length and ordered chunks, sizes, IFF padding,
and consistency of the explicit original DosType with both sector
images. The digest does **not** make a stored packet authoritative.
Actual rederivation, stable media identity and trusted authorization
remain the responsibility of the recovery engine. The codec is tested on
host and builds for MC68000; it is not connected to a GUI or native
device writer yet.

The Stop export is available only if Dolly reaches the requester. It
does not by itself promise recovery after sudden power loss or a reset
before export; ABRT is a mount guard, not a reconstruction record. Keep
the Alpha 10 gate until native stop/resume and the agreed cold-interruption
cases are qualified.

#### Guarded DUR1 transaction prototype (host only)

`dolly_unformat_reference_execute_guarded` joins the IFF envelope to the
portable SFS/PFS transaction. It verifies the whole DURF receipt plus the
inner patch plan and the bound partition. It preserves the actual sector-0
signature, including PFS\x01 on the tested PFS/3 partition (the RDB's
registered DosType is PFS\x03). It does not derive the four original bytes
from the RDB. Writing ABRT uses a read-modify-write with flush/readback;
the other 508 bytes stay intact when the guard is first written.

For SFS the primary root patch updates the sector while leaving ABRT in
place. The transaction's private audit view can reconstruct either exact
approved root from the matching physical tail. Undo keeps the same guard.
The original or final readable signature is physically restored only
after the terminal digest, filesystem audit and exclusive-lock checks.
An unrecognized/torn guarded sector or patch prefix is refused, not
guessed. An unverified write or flush is not claimed to have set ABRT.
A Stop after arming can signal export eligibility; an ordinary I/O error
or a Stop before arming does not. No native requester or backend uses it.

The guarded host tests inject Stop immediately after arming, in the
middle of a patch prefix and before the final audit, then resume or undo
with a fresh call and compare the entire medium. They also cover invalid
IFF, an altered guarded tail, guard flush failure and loss of the last
write before it reaches the disk. The receipt and lock in these tests are
mocks, not proof of AmigaOS device exclusivity or a durable export.

Host CTest: 66/66 with the compact generated PFS/3 fixture included.
The same in-memory harness also passed on three disposable WinUAE 3.2
Quick Format pairs (SFS/0, SFS/2, PFS/3, nine patches each); all six input
SHA-256 hashes were unchanged. Both changed C sources compile with
MC68000 warnings treated as errors. This is not a WinUAE runtime test of
the new write code, and the release gate remains closed.

### Ordinary OpenDevice does not provide the required interlock

WinUAE 6.0.3.0, AmigaOS 3.1 and 3.2, disposable read-only HDF:
two distinct Amiga processes held independent handles for the same
unit at the same time and both read the known sectors. This happened
with UAE hardfile emulation (`uaehf.device`, unit 2) and with built-in
IDE emulation (`scsi.device`, unit 0). The first process successfully
read sector 16 after the second process returned. The diagnostic only
sends CMD_READ, and the complete HDF SHA-256 remained
`0a124878e466dc2a7bc3f9034ab1cac4ab12a1f414655223a15da0a67d8bad40`
after all four runs. Source: `amiga/dolly_uaehf_lock_qa.c`
(`UaeLockQA2` with optional `IDE` argument). Not a test of all device
flags, cache durability, or a physical controller.

This is consistent with the [AmigaOS OpenDevice autodoc](https://developer.amigaos3.net/autodocs/exec.library/OpenDevice.html):
flags and any exclusive-open semantics are driver-specific. The
[upstream WinUAE hardfile implementation](https://github.com/tonioni/WinUAE/blob/master/hardfile.cpp#L2493-L2532)
does not impose a competing-open check in this path.
[Its CMD_UPDATE implementation](https://github.com/tonioni/WinUAE/blob/master/hardfile.cpp#L2789-L2795)
is also a no-op; a success status from it cannot qualify durable flush.

A service boot can remove ordinary filesystem claimants, but booting
from a different volume alone neither prevents automount nor prevents
another raw client from opening the unit. The qualified design needs
continued lock ownership, negative competing-access tests, stable
media identity and independently verified durability. A normal
Workbench path needs a cooperating driver with an enforceable reserve
operation. No fallback to a plain device handle is permitted.

### One-partition AmigaDOS Inhibit

The existing mount catalogue and Inhibit wrapper were run under
WinUAE 6.0.3.0 with both AmigaOS 3.1 and 3.2. The read-only test HDF
had two active DOS/1 partitions on the same unit: QAOFF at LBAs
16–143 and QANEXT at LBAs 144–271. After inhibiting QAOFF by its
checked DOS device name, neither a new file open nor a read on an
existing file handle worked on it. Its DOS device entry and handler
remained registered without a published volume. QANEXT remained
readable throughout. Inhibit(FALSE) restored file access on QAOFF.
The raw device could still read the selected partition boot sector
while its filesystem was inhibited. The HDF SHA-256 stayed
`75868acd60e29a638596958f14f23d18fbbf9794a70998d01e52554366621c09`.
The probe sends no raw writes.

Use Inhibit as **filesystem isolation** for only the exact selected
device/partition. Per the [AmigaOS Inhibit autodoc](https://developer.amigaos3.net/autodocs/dos.library/Inhibit.html),
the argument identifies a DOS device and the packet stops its handler,
not other Exec clients. It does not replace the raw-device interlock.
Revalidate driver, unit, extent, format, startup and handler immediately
before acquiring it and throughout any future permitted write. Decline
ambiguous aliases, remounts or unknown overlaps, and never release an
inhibit that Dolly did not acquire. Keep an unverified write offline.
Use only checked shutdown on handlers that support it; do not use
forced removal as a fallback. Restore RDB is out of this scope.

### Private cooperating-controller range gate

`dolly_maintenance_lease` is a prototype for the controller worker, not a
claim that an existing Amiga driver implements a lease. Its synchronous
dispatcher owns one identified medium. It refuses overlapping normal
I/O while a lease is active, including ranges that cross the boundary.
Maintenance I/O is confined to the selected extent. Adjacent partitions
can still use the same dispatcher. It rejects stale lease grants and
requests (including after normal release), detaches on explicit media or
session loss, and quarantines the unit on failed release flush.

The host regression uses an actual disposable temporary backing file.
It checks that rejected requests never reach that file, RDB and unrelated
data remain unchanged, sibling writes go only to the sibling, and lease
changes cannot enter while the backing operation is in flight. It tests
flush failure, identity/capacity refusal, wrong alignment, and revoked or
old requests. The core also cross-compiles for MC68000. It is not linked
to a production binary and writes no guest or physical device.

A future backend must make this worker the *only* dispatch path for the
medium, including aliases, SCSI-direct, reset and any alternate geometry
commands; unsupported paths must be rejected (not passed around the
gate). Lease cookies are assigned by the driver; the host handle, media
generation, and durability still must be backed by the controller. An
unmodified uaehf/IDE or PiSCSI path is not a qualifying backend. Native
mount, terminal audit, and durable cold authentication tests are separate
gates. The prototype does not write RDB or select an Alpha 10 release.

### File-backed transaction integration (host QA only)

The current DUF1 and DUR1 proofs digest an entire disk. The ordinary
range-only lease from the previous checkpoint cannot back this contract:
it denies owner reads outside the partition and permits sibling writes.
The separate stable-disk lease grants the owner read access across the
digest domain, never broadens the write range, and pauses other writes
until the transaction finishes. Sibling reads remain available. Full
live sibling writes would require a separately qualified partition-scoped
journal format, not disabling the digest checks in this format.

On POSIX, the selective DOS/1 harness now runs Stop, close/reopen, Resume
and Undo on a file-backed worker using real pwrite, fsync and readback
through that gate. The host rejects overlapping ordinary I/O (including
a mutation immediately before each engine write), allows a sibling read
and pauses sibling writes. The test stops after two writes with ABRT
present. After reopening under a new epoch, a stale request, a mismatched
approval, and an altered on-disk receipt are refused before another write.
Resume and Undo independently match the full expected image byte for byte.

These are scratch regular files and a fixture-trusted exact approval in
the harness. Reopening descriptors under a new epoch is not a real guest
reboot or independent receipt storage; nothing about a raw device or
physical power failure is established. The production gate stays closed.

### Driver-neutral Disk Vet admission (2026-12-09)

Disk Vet no longer requires a ROM `scsi.device` for opening a retained
offline physical device or RDB partition. The same open request, fixed-disk
and 512-byte-sector/32-bit capacity probe, DMA constraints, registration,
open-count, change-number checks where available, and partition-map checks
apply to every selected driver. Failure of a required command or verification
is not a reason to bypass these checks. The opened driver name is retained for
subsequent mount checks; the wrapper used by RDB Recovery and its independent
RDB restore/write policies are unchanged.

This is not a new selective in-place write path. The earlier portable
DUF1/DUR1 write/Stop/Resume design still needs live qualification under the
common offline and verification rules. The controller study is test evidence,
not a requirement to install proprietary or custom A4091 firmware.

Private `dolly-vet-driver-qa` invokes the production Disk Vet open/recheck
and the actual strict `dolly_rdb_scan` without any write API. In WinUAE
6.0.3.0, unit 0 was readable offline but rejected after explicitly
registering the target partition from its MountList. Six scored cases:

| Configuration | Reported capacity | Offline RDB outcome | Registered |
| --- | ---: | --- | --- |
| AmigaOS 3.1, official A4091 42.39 | 272 sectors | Both partitions valid | Refused |
| AmigaOS 3.1, built-in IDE | 252 sectors | Refused: second partition ends beyond source | Refused |
| AmigaOS 3.2, built-in IDE | 272 sectors | Both partitions valid | Refused |

The fixture has 272 sectors and two FFS partitions. Its two copied PART
blocks had NoMount set and checksums recomputed **before** the test to
switch off automatic mounting; the runtime probes did not write them or
any other sectors. The same image SHA-256
`2158c878e2e1e0c49c70bd3bcc86c3e91a7ccccecadd4e6adc36a273c50aa439`
was verified before and after each run. AmigaOS 3.2/A4091 was not scored
because the guest did not produce the probe log.
A separate 16 MiB control on 3.1 IDE reported 16,773,120 bytes instead
of the 16,777,216-byte file size. This is an observation in this emulator
configuration, not a physical-driver workaround or a reason to widen the
driver-reported capacity. The native write preflight also independently
checks the entire selected partition against that capacity. This round
did not qualify writing, flush or cold restart recovery.

### What the staged GUI test qualifies

Selective DOS/1 Apply now works from the reviewed list to a new HDF:
WinUAE 3.2 reproduced the independent full-image oracle from a read-only
IDE source; a different native FFS volume held the approved record.
The new HDF's filesystem lock excludes competing opens on that file. It
does not exclude raw I/O to an Amiga device and cannot qualify in-place
Unformat. Do not waive controller exclusion on the strength of the GUI
test or implement driver-dependent exceptions to the admission checks.
Alpha 10 remains withheld.

### Persistent exclusion contract, including the last-write crash window

A cooperating controller now has a portable, optional fence protocol.
Load its trusted slot before registering any ordinary I/O entry point.
An absent, corrupt, unreadable or wrong-media record is not a cleared
record. The store must durably authenticate separate state transitions;
tests use fixture-backed storage, not a production ledger. Arm the fence
only after the exact recovery approval has been flushed and re-read:
an owner using the fenced API cannot write even ABRT until this completes.
During Stop, release the job's handle without clearing the fence. The
controller still denies target reads (including crossing ranges) and
all ordinary writes/flushes to the medium, while sibling reads work.
All writes by a valid lease owner remain within the original partition;
cold acquisition cannot change the fenced extent, size or medium.

The marker on disk and the fence are deliberately separate. Never clear
the latter based only on the absence of ABRT: a process or power loss can
occur after the original DosType is restored but before cleanup. DOS/1 has
a read-only exact-terminal verifier for this state. It authenticates
approval, stable disk identity, RDB and neighbors, original boot bytes,
exact completed (or reverted) patches, and an independent file-system
audit. It refuses an ABRT boot and does not issue writes. The controller
also flushes and re-reads the exact boot sector before accepting a trusted
completion and persists the clear operation before admitting normal I/O.

The integrated host regression uses three separately opened scratch
files (backing disk, exact approved IFF, and controller fence). It parks
on Stop, checks exclusion with no owner, reopens in a new epoch, and
resumes or rolls back. It simulates another restart after the terminal
write but before clearing the fence, rejects the wrong terminal state,
mismatched receipt, and changed neighboring data, then verifies an exact
recovery and clears the fence without further disk writes. This is not a
power-loss test or evidence of live protection by an existing Amiga
controller. MC68000 cross-builds pass. Before using on a source disk,
qualify a backend that owns every access path and can load a trusted
persistent fence before any mount, including a real emulator reboot
test with a second RAW client and a DOS handler. Keep in-place writes
disabled where that cannot be established; do not make a scsi.device
exception. SFS/PFS terminal inspection is not implemented here.

The private cooperating driver has now demonstrated cold target exclusion
even **after** the original DOS/1 marker was restored, with admission
deferred until exact read-only terminal verification. See
[WinUAE proof and limitations](DISK_VET_UNFORMAT_WINUAE_QA.md#persistent-exclusion-in-the-private-mounted-driver-2026-12-09).
This closes the private emulator protocol test, not the physical-device
gate. A release must not recognize the QA driver or its ledger as a
production capability.

### Driver-neutral admission and a candidate IDE backend

`dolly_maintenance_check_offer` is an isolated preflight for a future
production backend. It rejects missing and unknown protocol versions, QA
or unqualified backends, missing guarantees, invalid or mismatched
geometry, a different medium, extent or stale session epoch. It takes no
driver name. Local qualification must come from the reviewed integration;
a driver advertising capability bits is not evidence that they work. A
positive check is not a lease and cannot authorize a write. No production
backend is registered, and the GUI and native write gate are unchanged.

Source audit: [LIV2/lide.device at 06b2808](https://github.com/LIV2/lide.device/tree/06b28085f8a8702b7ee8965ab50ab21ad64cf63a)
is a plausible **candidate to adapt**, not an already qualified backend.
Three concrete integration points:

1. Back both ordinary transfers (including 32/64-bit/format) and Direct
   SCSI with the same per-medium admission decision. These are separate
   paths in [iotask.c](https://github.com/LIV2/lide.device/blob/06b28085f8a8702b7ee8965ab50ab21ad64cf63a/iotask.c#L570-L655).
   While fenced, reject passthrough until its behavior can be classified;
   the initial qualification should cover only non-removable ATA, not ATAPI.
2. Load an independently persisted, verified fence before device
   publication and mounting; the audited [initialization](https://github.com/LIV2/lide.device/blob/06b28085f8a8702b7ee8965ab50ab21ad64cf63a/device.c#L1130-L1178)
   does not do this. Require one controller owner, no alternate access
   path to the same medium, and fail closed on reset or changed identity.
3. Implement an actual storage durability barrier. This revision
   [answers CMD_UPDATE immediately](https://github.com/LIV2/lide.device/blob/06b28085f8a8702b7ee8965ab50ab21ad64cf63a/device.c#L771-L782)
   without issuing a media-cache flush, so a successful reply is not a
   durability guarantee. The pilot needs an explicit ATA flush with
   verified completion and a separate durable store available before mount.

Keep any driver prototype separate from Dolly and disposable media
isolated. Confirm a supported controller profile and test actual reset,
boot-order, durable-store failure and competing I/O before presenting
the capability as supported. A successful emulator test alone cannot
prove physical power-loss behavior. This audit introduces no dependency
on this particular driver and no exception for stock `scsi.device`.

### Portable external commit protocol (no native adapter)

The next independent-store layer implements two exact authenticated
mirrors and a separate rollback-resistant anchor holding the committed
generation **and record tag**. Never select one good-looking mirror, use an
older empty record, or silently provision a missing record. The trusted
adapter must provide durable writes with reload, a protected MAC, an
independent durable atomic compare-and-advance anchor, and one serialized
controller. This is a contract, not implementation of any native
storage medium or proof from WinUAE that physical flush is durable.

The controller may arm only after separately approved recovery; it may
clear only after the terminal verification and storage barrier. A failed
store transition quarantines the current session. A cold load requires
both exact mirrors and an unchanged, independently verified anchor. If
an operation was interrupted and evidence disagrees, no ordinary
admission or automatic reconciliation is attempted. The target's own
sectors are not used to store this record. The optional IFF save on
deliberate cancellation remains independent.

Host tests inject failures and torn mirror writes at every boundary
of arming and clearing, check stale and same-generation alternative
records plus wrong geometry/domain/identity, and exercise the actual
controller lease with target flush failure. The target never writes
while unarmed, and flush failure leaves an active fence across a cold
controller reopen. The production GUI remains unchanged. A future
adapter must validate credential and anchor placement, fail closed on
store errors, and qualify real durable updates and cold remount.

#### Process restart and shared-snapshot negative control

The Linux QA adapter uses three disposable files, with exact-length reads,
file sync, atomic rename, and directory sync. A child exits immediately
after each of the three persisted transitions; a new process loads the
records from disk. Both arming and clearing were tested: one or two new
mirrors with the previous anchor are uncertain; after the third persisted
transition, fresh readers see the matching new state. Missing records
are uncertain.

The control experiment deliberately reinstalls both old mirrors: they
are rejected when the newer anchor remains. Reverting the anchor too
makes the older authenticated EMPTY record indistinguishable from the
original. This is a confirmed limitation, not an accepted production
behavior. Copies under the same VM/backup snapshot (including separate
virtual drives) cannot provide a rollback-resistant anchor. The Linux
adapter has a public fixture key and a single writer; it tests real
process exits, not power loss, native media flush, or concurrent CAS.

For the next emulator qualification, place the anchor outside the
WinUAE snapshot and test the controller against a restored copy of both
mirrors while that authority stays at the latest generation. Also test
authority unavailable at startup: the target must not mount. Keep that
proof separate from a real Amiga deployment; the latter still requires
an authority available before mount, protected credentials, durable
compare-and-advance, and qualified target flush. No native writes are
enabled.

The separate-ROM test passed in four clean emulator processes
([test matrix](DISK_VET_UNFORMAT_WINUAE_QA.md#cold-boot-with-independently-pinned-fixture-digest)):
current evidence exposes only the sibling read path, while historical
mirrors, mixed mirrors, and absent independent authority all quarantine
the entire unit. This closes the startup/rollback logic test; the
fixed test ROM digest cannot serve as a mutable authority. To qualify
full writes, the remaining proof requires a reviewed deployment in
which the driver is the only access path, mounts stay disabled from
reset, the external authority persists authenticated transitions
without rolling back with the target, and target and authority flush
are tested over actual interruption. No release gate has been lifted.

### Mutable authority: deployment options and next proof

| Option | Useful proof | Not a qualification |
| --- | --- | --- |
| Host database outside the WinUAE image directory | Single atomic generation+tag compare-and-advance; fresh-process restart; restore HDFs while keeping the host authority current. | A whole Windows/VM snapshot can still revert both. The database, credentials and access rules are not exposed to the guest. |
| Separate disk on the same emulated controller | Available before mount; useful for mirrors. | Not a separate rollback domain if restored with the target. WinUAE 6.0.3's successful emulated ATA flush is not proof of persistence on host power loss. |
| Separate trusted host reached over native Amiga serial | Plausible independent authority without another driver opening the target. A boot helper on an independent system can use [serial.device](https://wiki.amigaos.net/wiki/Serial_Device) with a bounded wait. | Requires a cooperating driver that fences at reset, authenticated framing with freshness, protected credentials, a trusted host outside the rollback boundary, and a tested installation. Neither a serial path nor a hardware test is part of this candidate. |

The default path is a **host-only QA authority first**. Its isolated SQLite
fixture opens existing state only, validates the domain and exact old
generation/tag, and commits the next tag in a single transaction using
rollback journal and [synchronous=EXTRA](https://www.sqlite.org/pragma.html#pragma_synchronous).
A successful response is emitted only after commit. Fresh subprocesses
confirmed absence and corruption are refused; ending the writer before
commit preserves its old value; dying after commit but before the reply
requires a fresh read and exposes the new value; two simultaneous
differing advances against the same prior state have one winner.
Reverting the two fixture copies without reverting SQLite leaves the
new tag authoritative. This uses actual host files and processes, but
does not exercise the WinUAE transport, guest authentication, arbitrary
power loss or the target's flush. The fixture uses no network service,
is not installed, and is never linked into Dolly.

Next bind the cold-start authority to the existing isolated emulator
controller. Default is deny from driver initialization; late boot from
an independent system can relay a bounded authenticated response, but
the driver must validate the response before considering any mount.
For WinUAE QA use a dedicated read-only exchange from the host, a fresh
per-launch challenge or equivalent host-pinned freshness, and separate
hashes for current and restored HDFs. No native availability is inferred:
the [WinUAE 6.0.3 Windows serial implementation](https://github.com/tonioni/WinUAE/blob/6030/od-win32/serial_win32.cpp)
must not be treated as supporting the newer Unix serial TCP flag.
On real hardware, a qualified serial transport and power-cut proof
would be distinct from those emulator checks. No target access, RDB
or PART modifications, or release permission follows from this work.

[Cold boot with an authenticated assertion](DISK_VET_UNFORMAT_WINUAE_QA.md#cold-boot-with-an-authenticated-assertion-from-the-mutable-host-anchor)
connects the host authority to a private, read-only ATA controller.
[The separate Exec fixture](DISK_VET_UNFORMAT_WINUAE_QA.md#full-write-and-cold-resume-with-the-mutable-host-authority)
then passed five WinUAE 3.2 sessions with live arming and clearing against
the host database. A missing host answer prevents device registration;
Stop writes ABRT and parks, cold resume restores the expected bytes
without mounting, and only the authorized terminal step mounts the
volume. This closes the isolated emulator transaction proof.

The tests are complementary, not production coverage. The Exec fixture
owns a pre-approved HDF file on a directory mount, not the ATA data path;
the ATA boot proof cannot write or report durable flush. Neither uses
production protected credentials. A deployable backend still needs one
fenced data path from reset, stable media identity instead of fixture
geometry, a qualified flush, and a protected authority independent of
the rollback domain. Do not remove the production gate based on either
test or repeat this fixture as a substitute for that work.

### Deployment decision after the isolated write proof

| Path | What it can establish | What remains missing |
| --- | --- | --- |
| Amiga Early Startup or a standalone service boot with a stock driver | A different boot volume and omission of selected automatic mounts, without an RDB change. | No generic exclusive raw-I/O lease, replay-safe fence across a reset, or driver-independent check of durable flush. |
| WinUAE only, with a host-side file barrier | A purpose-built emulator build could drain the real IDE queue and flush the exact backing handle before acknowledging. A cold offline host editor could instead own the exact HDF exclusively while WinUAE is closed. | The former changes the emulator; the latter changes the operating workflow and bypasses the controller. Neither qualifies a physical Amiga driver or medium. A second handle flushing a path is not a substitute for draining and ordering the emulator's writes. |
| One qualified maintenance driver on real hardware | Can enforce the fence before device publication, using a distinct host reached independently of the target and a verified ATA flush/readback path. Dolly consumes the capability, not the driver name. | The actual controller, medium and independent recovery authority need selection and qualification. Do not infer persistence from an accepted command, immediate reads, or a guest restart. |

References: [AmigaOS Early Startup](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_Early_Startup),
[Exec device I/O](https://wiki.amigaos.net/wiki/Exec_Device_I/O),
[WinUAE 6.0.3 IDE FLUSH commands](https://github.com/tonioni/WinUAE/blob/6030/ide.cpp#L1183-L1188)
and [Windows FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers).
WinUAE 6.0.3 also synthesizes the [IDE IDENTIFY serial](https://github.com/tonioni/WinUAE/blob/6030/ide.cpp#L484-L501);
the emulator fixture's independently assigned identity is not proof of
stable physical identity.

Recommend an AlfaPower/AT-Bus pilot **if one is available**, since the
read-only firmware path has already been exercised in WinUAE. A different
controller can qualify against the same contract. Before any destructive
test, identify the exact controller and expendable medium, the isolated
authority reachable from boot, and the forward/undo reference images.
Then require cold verification of the mount and competing I/O gate,
fault injection at persistence boundaries, and real power-cut readback.
Keep an unknown or failed capability audit-only. Do not write RDB/PART
or other objects. Hardware tests require separate authorization; for
now pause emulator-only repetition and retain the Alpha 10 release hold.

### Worker integration without release registration

The DOS/1 transaction now has one worker API that combines local
capability admission, the stable-disk lease, exact independent approval
before arming, in-range writes, and cold terminal sealing. It refuses to
claim through the legacy unfenced endpoint. It never accepts a caller's
separate boot-sector proof: the bytes for final readback come from the
same authenticated IFF whose full filesystem and image were audited.
Stop leaves the fence armed; a restore-file offer must not be presented
until the worker parks successfully. Loss of access or an uncertain
clear cannot be reported as success.

The POSIX scratch-file integration exercises the shared API from initial
claim through Stop, fresh epochs, Resume and Undo. Malformed or stale
admission, a missing exact approval, an unexpected adjacent byte, and a
refused external clear are rejected. The last case confirms a new epoch
can still see the active fence before it legitimately clears, with no
further target writes. This is worker code and evidence only. No driver
advertises it to Dolly yet; no GUI action is enabled, and physical media
identity, mount isolation from reset and power-loss durability are
still unqualified. The Alpha 10 hold remains in place.

### Read-only driver binding (private Exec boundary)

The private Exec QA target can report a fixed 96-byte big-endian DMB1
frame for its already bound scratch unit, through the same serialized
dispatch as its other commands. The query accepts only a correlation
value; it does not accept a replacement identity, epoch, or extent.
The reply describes the currently observed unit and its fixture
partition. It reports only the media-ID bit, not durability, power-loss
recovery, or write eligibility. The command allocates no lease, reads
or writes no sectors, and does not change the fence. The QA CLI has a RAM-only BINDING mode to exercise this query. No production
target is registered and no LIDE source is used.

The receiver checks the exact length and ABI, known capability bits,
zero reserved fields, correlation, nonzero identity and epoch, and
exact bounds against an independently established expected target.
There is no wire value for QUALIFIED. Correlation is not authentication
and not protection against a driver impersonating a trusted endpoint.
Qualification must still come from the release's reviewed local backend
registration; even qualified, complete offers still need claim and
revalidation after the query. A deployment needs a reviewed path to
the already-open unit, a trustworthy independently bound media
identity, and a non-reused controller epoch across rebinding. Those
properties and persistent media barriers are not established by this
scratch Exec fixture.

### Candidate ATA identity, separate from the image hash

The unlinked ATA qualification helper decodes the IEEE Registered
64-bit WWN from normalized IDENTIFY DEVICE words 108–111. The helper
requires valid and consistent WWN support indicators, validates the
optional integrity checksum when present, and rejects incomplete
pages, ATAPI and unsupported or reserved-looking identifiers.
The CFA signature is recognized without treating it as proof of a WWN.
See [T13 ATA8-ACS, §§7.16.7.54 and 7.16.7.82](https://crs.s3lab.io/cs4348/2022/fall/_static/read/hardware/ATA8-ACS.pdf#page=177)
and [T10 SAT proposal 04-218r5](https://www.t10.org/ftp/t10/document.04/04-218r5.pdf#page=9).

The matcher requires an independently enrolled WWN plus two reads
from the same serialized controller binding. The worker must obtain
fresh pages and separately revalidate epoch, unit, capacity, sector
size and extent before use. The helper encodes a distinct ATA domain
tag with the WWN for the existing 32-byte lease ID; no serial, image
digest, controller slot or geometry is used as a fallback. A missing
or unverified identifier keeps the path read-only. This rejects an
ordinary media swap even when the bytes are an exact clone; identical
or forged WWNs are not distinguished by the helper. A bridge that
synthesizes identifiers, a stale cached page, or a hot-swap unobserved by
the controller cannot qualify. Do not treat agreement as evidence of
a trustworthy transport or release qualification.

The synthetic vectors cover an independently enrolled match, short or
contradictory replies, corrupt checksums, word-swapped data, ATAPI,
CFA, duplicate input buffers, and a different WWN with the same model
and capacity. Host suite 74/74 and strict MC68000 test build passed.
No native controller was opened for this step. No device, GUI or
shipping build calls this helper. The prior LIDE observation remains
an image-only test; no production writes or publication are enabled.

### Combine disk identity with actual RDB extent

The isolated DOS/1 read probe now brackets the RDB inspection with
two fresh ATA IDENTIFY pages and checks the controller view (epoch,
unit, sector size and capacity) before and after the operation.
Both pages must match the independently enrolled WWN. It captures
the first 16 sectors, parses just that bounded snapshot against the
true capacity, checks the selected PART block and exact extent, then
re-reads the metadata and compares every byte. A nonstandard PART
chain outside these first 16 sectors, a second RDSK signature,
checksum failure, an overlapping target or a mismatch returns no
offer. The probe never reads a partition's data sectors.
Even a successful probe reports media identity only, not a write path.

Host tests exercised an exact match, epoch or unit change, different
WWN with unchanged RDB, changed disk capacity, missing final view,
short or failed reads, changed metadata, corrupt or shifted PART,
overlap and ambiguous header. The complete host suite passed 75/75
and the stand-alone test cross-linked for MC68000. The probe uses
synthetic controller callbacks only; no shipping target or existing
device invokes it. The controller must serialize the callbacks and
supply an epoch that changes on reset or loss of the media binding.
The probe cannot substitute for that property, a persistent fence or
power-cut verification.

### Explain refusals without reopening a write route

Disk Vet uses the native Intuition requester for an Unformat refusal
and keeps the same reason in its log. It preserves the failure from
opening an offline unit (rather than reporting every failure as the
same offline-device instruction), and explains invalid selections,
unverifiable partition identity and unavailable image/ASL inputs.
Explicit Stop/Close remains distinct from a refusal.

The physical Unformat menu's write action now shows the persistent
guard limitation, without opening a journal or dispatching a write.
The older offline reference/undo path is explicitly guarded against
Unformat at its own entry point as well. This does not change ordinary
Disk Vet filesystem repair or the write-to-new-HDF path.

The unregistered ATA/RDB prototype exposes independent reasons for
short identification, missing or different WWN, controller loss or
session change, failed or changed metadata, invalid RDB, overlapping
ranges and mismatched PART. Its message table has host tests and is
ready to pass to the requester when the real controller is wired.
Host tests passed 75/75 and the MC68000 GUI built; the new requester
was not exercised interactively in this revision.

### Revised Dolly-wide AmigaDOS isolation policy

The project now treats other software that submits its own raw sector
writes, bypassing AmigaDOS, as outside the supported concurrent-use
model. A driver that blocks such software is not an Unformat release
requirement. The earlier persistent-controller experiments above
remain useful evidence, not the current isolation design.

For an active DOS filesystem, identify the DOS device entry and handler
from the driver/unit and partition extent, then obtain Inhibit. For
a previously identified volume, observe its disappearance for up
to about ten seconds without holding the DOS list lock across a
wait or packet. Other volumes may have identical labels: only the
matching entry, handler and extent count. A changed registration,
ambiguous shared handler, or a volume that stays visible must not
be treated as success. Recheck just before proceeding; release only
an Inhibit Dolly acquired. Checking a volume that was already absent
does not give Dolly ownership of another program's Inhibit.

For in-place Unformat, the new plan is to make ABRT durable before
changing structures, then make the rebuilt structures durable and
verify them before restoring DosType as the last commit. Confirming
Inhibit does not attest to write durability. A separate raw-write
interlock after restart is not part of this scope; an interrupted
pre-commit filesystem must remain not mountable by ordinary FFS.
Do not enable physical Unformat writes until the native path can
demonstrate both the DOS behavior and the required write ordering.

The first implementation applies the bounded disappearance check
to the shared read guard (imaging, Surface Scan and Inventory). It
does not yet replace destination unmount/re-registration logic.
Whole-disk operations that change an RDB still need to retire stale
partition registrations before resuming filesystem access: that is
a layout refresh, not a raw-I/O security boundary. Existing paths
must not automatically uninhibit a handler backed by changed geometry.


### Source refusal and the WinUAE durability limit

Dolly's shared source guard reports an in-use DOS device separately
from other Inhibit failures. It does not poll after a refusal or
release an Inhibit it did not acquire. Other returned DOS errors are
shown numerically. A refusal before the DOS packet has no DOS error.

For WinUAE 6.0.3, the [UAE hardfile CMD_UPDATE implementation](https://github.com/tonioni/WinUAE/blob/6030/hardfile.cpp#L2739-L2744),
[emulated SCSI SYNCHRONIZE CACHE(10)](https://github.com/tonioni/WinUAE/blob/6030/hardfile.cpp#L2052-L2056),
and [emulated IDE FLUSH CACHE/EXT](https://github.com/tonioni/WinUAE/blob/6030/ide.cpp#L1183-L1188)
do not flush the backing file in those command handlers. Guest
restarts on a disposable HDF can verify operation order and ordinary
AmigaDOS remount behavior, but even successful flush replies and exact
readback do not establish host power-loss durability. Keep a test of
the ABRT/structure/DosType ordering separate from production write
qualification. A QA-only durable backend could acknowledge a barrier
after syncing the same backing file, not just by simulating success.

### Transport acknowledgement versus durable media barrier

The mounted DOS/1 WinUAE tests qualify DOS Inhibit, write order, and
cold reopen, not persistence through power loss. A CMD_UPDATE success
plus matching readback can both come from a volatile cache. Do not feed
that sequence to the native transaction as proof of durability.

The reusable `dolly_unformat_persistence_bind` adapter takes ordinary
sector I/O and a separate, same-endpoint barrier supplied by a
qualified backend. A missing provider or an ACK-only/error result
at admission does not expose a writable transaction. A lost barrier
during a transaction invalidates the session and prevents any further
write. If the final DosType write was already submitted, its outcome
is uncertain; preceding metadata passed their barriers. Physical sector atomicity and honest
media synchronization remain requirements on the backend, not
guarantees supplied by the adapter. This is separate from AmigaDOS
Inhibit and from the optional user restore IFF.

The DUF1 host regression now models independent volatile and durable
images. It injects an ACK-only result at admission and at each
transaction barrier; discards volatile bytes to simulate cold open;
and checks original-before-ABRT or ABRT-until-complete behavior, exact
cold resume, and unchanged RDB/neighbor. These are host-model results
only. No native driver is qualified by this change; no production
Unformat path or release gate is enabled.

The separate POSIX HDF integration uses a retained regular-file
descriptor, a transport that can acknowledge a pending sector without
submitting it, and `pwrite` plus `fsync` as its explicit barrier. A
child process exits without normal cleanup immediately before or
after each of the six barriers that carry a write. The parent
reopens the same inode and checks all 12 resulting states: the
untouched image before the first barrier, ABRT with a resumable exact
prefix after intermediate barriers, or the complete expected HDF
after the last. Each resumable state restores the expected HDF
byte for byte. This verifies process-loss behavior and the host file
API; it neither cuts host power nor qualifies WinUAE's stock driver.

The same persistence adapter now has DUR1 coverage. Host tests used
the saved WinUAE Quick Format/reference pairs for SFS/0, SFS/2 and
PFS/3 (nine metadata patches per pair). For each pair, the mock
downgraded the response to ACK-only at both pre-write checks and
at each of eleven write barriers: 39 cutoffs across three formats.
Discarding volatile bytes left the original unmodified or a valid
ABRT checkpoint. Every surviving checkpoint supported both cold
Resume and Undo with whole-image byte comparisons. All six input
HDF SHA-256 values were unchanged. This tests the reference-assisted
engine, not scan-only reconstruction, native SFS/PFS in-place
writes, or durability on physical hardware.

### Read-only cache command capability probe

The private `CACHECAP` probe issues only SCSI
[REPORT SUPPORTED OPERATION CODES](https://www.t10.org/ftp/t10/document.01/01-253r2.pdf#page=4)
for SYNCHRONIZE CACHE(10); it never sends the actual cache sync, a
write, an inhibit, or a mode change. Standard/vendor declarations,
explicit negative replies, and an unavailable or malformed report
are distinct. A declaration does not qualify the backing storage.

On WinUAE 6.0.3 / AmigaOS 3.2, IDE `scsi.device` unit 0 with a
disposable HDF configured read-only returned I/O error 45, SCSI
status 02, zero bytes and sense 05/20/00 (unsupported operation
code for the report). The probe left capability unknown, not
"cache sync unsupported," since those are different commands.
The entire HDF SHA-256 remained
`bb00aacc71c1802f1693cb6f1dab3a7abf810c8f36324adf1a8ef95e109fd827`.
The probe is not part of the production binary. No other driver or
physical disk was tested.

### Terminal DosType does not need a separate barrier

Latest behavior supersedes the earlier QA requirement to separately
flush the terminal write. The guarded DUF1 and DUR1 cores still
synchronize and verify the initial ABRT and every rebuilt metadata
write. They audit the result, write the real DosType last and keep the
ordinary readback, but do not ask for another transaction-level
durability confirmation. If the last write remains cached and is lost,
only the marker reverts to ABRT; the audited metadata are already
complete. Inhibit remains the DOS-level isolation, with no new
post-commit fence. The normal transport and staged-HDF close/reopen
behavior are unchanged.

Regression tests keep the on-media and readback images distinct.
They verify an exact, complete filesystem body with ABRT still on
media after the terminal write was accepted; a later ordinary drain
can expose the final DosType. Host file process-exit tests now
exercise the five write barriers preceding the final marker, not a
sixth explicit terminal barrier. Existing WinUAE traces with a
terminal CMD_UPDATE remain historical evidence, not a new requirement.

### Latest: standard GUI native DOS/1 Resume (WinUAE)

Supersedes earlier read-only/fixture-only statements **for the selected
DOS/1 RDB partition Resume path**. The unreleased standard build has a
bounded write adapter gated by separate confirmation, successful Inhibit,
exact registration and DUF1 revalidation. A copied HDF in AmigaOS 3.2
passed the native Resume and separate cold read-only verification; see
the WinUAE QA log. This does not enable fresh native Apply, broad device
qualification, or publication. Alpha 10 remains on hold.

### Latest: standard GUI fresh selective DOS/1 Apply (WinUAE)

Fresh Apply is implemented for the verified selected DOS/1 RDB case
with an independent pre-format reference. Only the exact reviewed
selection can be committed; it needs no external IFF before writing.
The normal build passed fresh Apply and a read-only cold check on a
copied WinUAE 3.2 HDF. Explicit Stop after writes and recovery were
checked by the host transaction test; the live Stop/Save/Resume chain
is still a release item. No broader filesystem/controller qualification
or publication is implied.

### Latest DOS/1 emulated qualification

The earlier read-only and missing-adapter entries describe historical
states. The branch now provides DOS/1 selective Apply and Resume on
the selected native RDB partition. In WinUAE 3.2, a private build that
only adds an opt-in pause after three verified writes allowed the real
Stop/Warning/ASL flow to run; cold Resume used the unmodified normal
build and matched the full expected image. See
[WinUAE results](DISK_VET_UNFORMAT_WINUAE_QA.md#gui-stop-optional-iff-and-cold-native-resume).
The current Resume flow still asks for a separately kept approved
copy of the IFF and the trusted pre-format reference. The same full workflow
passed on AmigaOS 3.1, with byte-identical stopped and restored HDFs.
This does not expand native write coverage to other filesystem variants
or qualify a release.
