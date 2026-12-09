# Private Unformat guard emulator harness

Build the excluded native target `dolly-unformat-guard-qa` explicitly. It
is not part of a Dolly release and cannot open raw devices. Keep the two
WinUAE directory drives (`DURFTEST:` and `DURFSAVE:`) separate and
disposable. Do not mount the contents of either HDF as a guest disk while
running this harness. Use a standard AmigaOS 3.1 or 3.2 profile.

1. Generate the compact PFS/3 fixture using the host `test-unformat-pfs
   quick.hdf reference.hdf` executable. Put both files and the native
   executable (named `DurfQA`) in the dedicated `DURFTEST:` drive.
2. Run `DURFTEST:DurfQA PLAN`; it creates `approved.iff`, the known QA
   packet the harness compares against in later invocations. It is not
   an implementation of a durable native authorization service.
3. Run `DURFTEST:DurfQA STOP` and choose **Stop** at the first prompt.
   It verifies and saves a new `stopped.hdf` copy, then asks whether to
   save IFF. Choose Yes and use ASL to save `DURFSAVE:resume.iff`.
   Inspect the copy: RDB is unchanged, and the first four bytes of sector
   0 of the partition (offset 8192 in this fixture) are `ABRT`.
4. Close WinUAE and cold-launch the same QA profile. Run
   `DURFTEST:DurfQA RESUME`. Compare the entire new `resumed.hdf` to
   `reference.hdf`. Verify input hashes separately.
5. On separate fresh work/export directories repeat Stop choosing No,
   then Yes followed by ASL Cancel. In either case `stopped.hdf` must
   retain ABRT and no `resume.iff` should be created.

The backend writes only to a private RAM copy. The harness writes outputs
as new AmigaDOS files and reads them back. It tests the native requesters,
cold IFF reload and C transaction together, but it does not demonstrate
device exclusivity, raw-sector persistence, real-device Stop in the
production interface, or automatic recovery after surprise power loss.

## Results (2026-12-08, native build 9f5b02d)

- WinUAE AmigaOS 3.1 and 3.2: Stop after the first real metadata patch
  in the private image, Yes, ASL Save, cold restart of the entire
  emulator process, then Resume. Both output images matched all 139,264
  bytes of the clean PFS/3 reference. Both exported IFF files matched
  each other.
- WinUAE AmigaOS 3.2: No and Yes → ASL Cancel each left the guarded
  image and produced no resume file. The two changed sectors in these
  interrupted copies were LBA 16 (partition start with ABRT) and 22
  (expected first metadata patch). The RDB and neighbors were unchanged.
- Windows host SHA-256 for each input stayed constant. Quick:
  `0a124878e466dc2a7bc3f9034ab1cac4ab12a1f414655223a15da0a67d8bad40`;
  reference and both resumed images:
  `06815ee55c75d50a05168ac9eede842e9cc15d299c824c4652aa0c0238bc00c5`.
  Exported IFF:
  `8846c10f567b2269ac7aeb21ed388c0b42690a30bd462b41be245f315c881e32`.
- This series qualifies the PFS/3 copy workflow only. SFS on the
  guarded path still has host coverage; selective DOS/1 has not been
  integrated with this guard; no native raw-device write was attempted.

## Loss of one-partition Inhibit during selective DOS/1 Unformat

The private harness now has `LOSS0 FFS` and `LOSS3 FFS` modes. It
monitors the real AmigaDOS mount catalogue for the read-only QAOFF:
shadow partition while all transaction writes remain in a separate
private memory disk. Both 3.1 and 3.2 passed:

- With the volume restored after approval and before writing, the write
  count was zero and no resume file was offered.
- With the volume restored after three simulated sector writes, there
  were no further writes and no resume offer. The diagnostic copy still
  contained ABRT; the only differences were LBAs 16, 80 and 83.
- Both QA hardfile volumes were accessible after the injection, the
  export directory was empty and the mounted HDF SHA-256 stayed
  `75868acd60e29a638596958f14f23d18fbbf9794a70998d01e52554366621c09`.

The test requires exactly the expected DOS/1 partition registration
and aborts permanently for that invocation if its volume returns or
the observed registration no longer matches. It does not claim
quiescence for an arbitrary handler, detect transient changes between
observations, or enforce exclusivity against other raw clients.
There is no production or physical write adapter in this test.

## Selected-volume Inhibit across SFS and PFS

The standalone `amiga/dolly_partition_inhibit_qa.c` probe additionally
accepts `SFS0 SFSTEST:Marker.bin`, `SFS2 SFSTEST:Marker.bin`, or
`PFS3 PFQA0:Ref/Ref.bin`. It checks the exact registered name, geometry
and DOS type before inhibiting. This is a private diagnostic, not shipped
Dolly code. These cases use one read-only IDE RDB HDF at a time; the
unaffected control is a file on the system volume (the previous DOS/1
test separately covered a second partition on the same unit).

Six runs in WinUAE 6.0.3.0, AmigaOS 3.1 (dos.library 40.3) and 3.2
(47.30), held a file open before calling Inhibit. All six blocked a
new DOS open and returned -1 from Read on the held handle. The selected
DOS entry and handler remained registered, but the volume wasn't
published. The system volume and a raw read of sector zero of the
selected partition stayed available. PFS/3 used PFS3AIO 19.2; its
on-media magic was PFS/1, distinct from its registered PFS/3 type.

| Handler | 3.1 immediately after release | 3.2 immediately after release |
| --- | --- | --- |
| SFS/0 | Readable | Not yet readable |
| SFS/2 | Not yet readable | Not yet readable |
| PFS/3 | Readable | Readable |

Inhibit(FALSE) returned true in all six runs. For the three immediate
readability failures, the very next host-driven AmigaDOS read succeeded
with the correct bytes (the diagnostic itself returned 20, as designed
for an immediate failure). In all six, full-file markers matched before
and after and SHA-256 confirmed each target HDF remained unchanged.
The delayed observation does not measure remount latency precisely.

Do not equate release acknowledgment with a healthy, accessible mount.
For a completed or undone transaction, distinguish acknowledgment from
verified republication of the exact selected device/extent, using a
bounded check before showing a mount-success message. An interrupted,
confirmed ABRT partition is intentionally not expected to become a
readable filesystem. Neither observed inhibition nor file visibility is
a storage-controller reservation; no raw writes were enabled or tested.

### Bounded DOS publication check

The QA probe now verifies publication of the exact selected DOS device
after Inhibit(FALSE). It checks the original registration and handler,
device/unit, offset, length, block size, DosType and volume name;
overlapping registrations aren't accepted. It uses a nonblocking DOS
list snapshot, at most 21 observations separated by five ticks, and
does not send an I/O request to the filesystem to check publication.
Returned states are pending, published, or changed. Publication is not
proof that a filesystem is healthy or that the medium has not changed.

WinUAE 3.1 (SFS/2, PFS/3) and 3.2 (SFS/0, SFS/2, PFS/3): all five
probe runs observed pending while inhibited, rejected a synthetic
one-sector shift of the expected range, and confirmed the selected
volume returned after release. The probe then opened the known file;
independent AmigaDOS readback matched the complete marker, and all
input HDF hashes were unchanged. This check is exercised in QA only;
it does not enable physical in-place Unformat.

## Private cooperating endpoint with two real guest clients

Build the excluded native target `dolly-maintenance-endpoint-qa`.
Run it with `SCRATCH` and an empty disposable directory drive named
`QACTRL:`. It creates a new 32-sector file and refuses an existing path.
The independent worker holds the file and dispatches sector requests
from the console and a second AmigaDOS process over a private Exec
message port; no raw drive is mapped or opened by this probe.

On AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), the second process was
denied target reads, writes inside or crossing into the reserved range,
sibling writes while the full-disk proof is frozen, and controller
commands not allowed for that client. Reading the sibling stayed
available. The owner was denied a write to LBA 0 and a stale lease write
after release. Exactly one authorized write reached LBA 16; the worker
closed successfully. Both complete files matched the independently
constructed expected bytes (SHA-256
`035d8f77d7910a992be92b02fa6fe87dd7b794b00cf3ef0094014d2582e4c05a`).

The endpoint is a private process, not an installed device; its
cooperative client identity is not a security boundary. Its DOS
[Flush](https://developer.amigaos3.net/autodocs/dos.library/Flush.html)
and the host readback do not certify controller or power-loss durability.
The probe is not yet attached to the transaction engine inside the guest.
This result authorizes no native raw writes and changes no release flag.

### Guarded DUF1 and DUR1 through the guest sector queue

On 2026-12-09 the private `dolly-unformat-guard-qa` MC68000 target
used the same message-port dispatcher as the two-client QA, but ran the
actual guarded transaction engines. A separate AmigaDOS process services
sector read/write/flush for an existing **unmounted disposable file**
`QACTRL:transaction.hdf`. The chosen range and engine are constrained by
the fixture packet. The engine authenticates the exact packet against
`QAAPP:approved.iff`, from a separate read-only directory mapping;
`DURFTEST:` is read-only and `DURFSAVE:` is a distinct export mapping.
These are independently provisioned QA inputs, not production
authentication or separate physical failure domains.

For reproduction, provide the existing quick-format and reference pair
(and independently prepared `expected.hdf` for selective FFS) on
`DURFTEST:`. Mount the approval mapping read-only after producing the
packet with the existing QA PLAN on a separate setup. Copy the quick
image to the fixed scratch filename. Run `EBATCH [FFS]` to select the
test stop without UI, export a DURF IFF, and verify ABRT. Restart the
entire WinUAE process and run `ERESUME [FFS]`. Use a separate untouched
copy of the stopped state plus its IFF for another full process restart
and `EUNDO [FFS]`. The interactive `ESTOP` path uses the existing
requesters; it was not exercised in this run.

Both AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), WinUAE 6.0.3:
12 operation invocations, all passed. A different AmigaDOS process
probed the same private queue before and after the operation under each
lease. Unauthorized and crossing reads/writes, sibling writes, and
control commands were refused as applicable, the non-overlapping read
succeeded, and the former owner could not write after release.
Windows independently compared all 139,264 bytes of every output. Each
fixture produced identical hashes on both OS versions:

| Fixture | ABRT change sectors | Resume SHA-256 (exact expected result) | Undo SHA-256 (exact Quick Format input) |
| --- | --- | --- | --- |
| Selective DOS/1 (DUF1) | 16, 80, 83 | `7877aa23ae035f483a6eba8292b3ae57228db1100fc728d43450c27d1e108d22` | `5776d3a4c3d7df74b3c5645518e8f5434ed81be57381ec97ea3e98fd1c9fc10d` |
| PFS/3 (DUR1) | 16, 22 | `06815ee55c75d50a05168ac9eede842e9cc15d299c824c4652aa0c0238bc00c5` | `0a124878e466dc2a7bc3f9034ab1cac4ab12a1f414655223a15da0a67d8bad40` |

The stopped file's first four bytes in the selected boot sector were
ABRT, the exported IFF matched the prepared approval byte-for-byte, and
the input mappings were unchanged. Host regression: 67/67; both native
QA targets built with warnings as errors. Restart was clean process exit,
not forced power loss. Role and epoch values are assigned in a private
QA session; the dispatcher does not prevent bypass through the DOS
directory mapping, and DOS Flush plus close/readback is not a hardware
durability guarantee. SFS, filesystem-mounted writes, production UI and
physical device I/O were not tested by this run. The native write release
gate remains closed.

### Registered Exec device, RAM-only qualification

`dolly-maintenance-exec-qa SCRATCH` does not use a raw disk, HDF, DOS
device, startup file, resident module or system patch. Its short-lived
`dolly-test-maint.device` is registered using
[MakeLibrary](https://developer.amigaos3.net/autodocs/exec.library/MakeLibrary.html)
and [AddDevice](https://developer.amigaos3.net/autodocs/exec.library/AddDevice.html).
[RemDevice](https://developer.amigaos3.net/autodocs/exec.library/RemDevice.html)
invokes Expunge, which refuses removal while there is an open request
handle. Only after the last close is the node removed and its data
freed by the test program.

The simulated 32-sector medium lives solely in the test device's RAM.
An independent AmigaDOS process opens unit 0 before maintenance claims
LBA 16–23. The two processes submit ordinary Exec requests via both
DoIO and SendIO/WaitIO. The driver's one dispatcher refuses protected
reads/writes, crossing and sibling writes, foreign Update and Format,
and foreign privileged requests; a sibling read still works. The
maintenance handle changes one allowed sector, cannot write outside
the claim, and cannot use a late maintenance request after release.
The test compares every byte and checks that a second invocation can
register and withdraw the same device name. Four runs passed: two
consecutive invocations each in WinUAE AmigaOS 3.1 (dos.library 40.3)
and 3.2 (47.30). Build: MC68000, warnings as errors, target excluded
from release.

This proves dispatch and registration/withdrawal in a real guest,
not persistent I/O or mounted-filesystem behavior. The simulated
medium is intentionally not exposed through any other driver or DOS
mapping; process identity does not protect against arbitrary memory
writes in classic AmigaOS. The RAM test completes synchronously under
a short Forbid; do not make a DOS, controller, or flush call that can
block in that region. A persistent implementation must serialize I/O
and completion, and verify exclusion at the sole media owner before
it can authorize direct writes. A disposable mounted DOS/1 fixture
should next verify handler traffic before, during and after a claim
and clean withdrawal without forcing an unmount. Native Alpha 10
write access is not enabled.

### Mounted DOS/1 exercise, partial matrix

The private Exec QA target now has a `MOUNT` mode. It copies the
139,264-byte two-partition fixture to RAM from `QABIN:fixture.hdf`
(SHA-256 `75868acd60e29a638596958f14f23d18fbbf9794a70998d01e52554366621c09`).
It loads the system's actual FFS from a separate read-only
`QAOS:FastFileSystem` mapping. Use the corresponding licensed Install
disk's handler, not a redistributed copy. The test uses the LF
`tests/dolly_maintenance_exec_qa.mountlist` as `QABIN:MountList` and an
empty dedicated writable `QARES:` for its result. Do not mount that
HDF via another device in the same VM.

AmigaOS 3.2 (dos.library 47.30), WinUAE: both DOS/1 partitions read
successfully through the same registered driver. After
[Inhibit](https://developer.amigaos3.net/autodocs/dos.library/Inhibit.html)
on the first partition, a fresh file open and a read through a held
file handle failed; a file on the second was still readable.
An ordinary Exec handle could not read or write the claimed extent
but could read the neighbor. The maintenance path rewrote the exact
same boot sector in RAM, flushed and released the lease; only then
did the test unwind Inhibit. The first file's contents matched their
initial readback, and all fixture bytes matched the original.
The final build logged 30 reads, one write, and three RAM updates.
The original file checksum also matched on Windows. The driver
and live FFS handlers remain resident until the dedicated
emulator process exits; the test does not force a dismount.

AmigaOS 3.1 (dos.library 40.3, disk FFS 40.1) is **not qualified**.
Initially the sample driver rejected eight legacy Open calls that
reported an IO message length of zero. Binding the two legacy
request objects only in the private mounted test eliminated the
Open errors, but FFS still did not reach a successful block read
(12 calls, last wire command TD_REMOVE, no writes, input and RAM
fixture unchanged). Supporting the bounded non-removable notification
and recognized extended trackdisk commands did not change that result.
The separate raw SCRATCH regression still passed on both versions.
A command-by-command trace must identify the first startup refusal
rather than broadly relaxing request bounds. None of these tests
qualify persistence, physical-device exclusion, or the Alpha 10 gate.

### Mounted FFS: 3.1 request-copy compatibility

The pre-fix 3.1 trace showed twelve valid-unit requests with zero message
length, none matching the request object's address from OpenDevice. That
included plain CMD_READ, so extended command mapping did not explain the
failure. The RAM-only QA now recognizes ordinary legacy requests by the
already-open fixture handler task and exact device/unit; it retains the
original request for Close and does not permit privileged requests on
the legacy path. The path is not a general compatibility concession for
other devices. The bounded trace records numeric fields only; no
addresses, payload, DOS calls or waits are added to BeginIO.

The same MC68000 Werror binary
(SHA-256 `54252b2d0997335ad73b933699e5d3078c1b9c0cd1e45cc40a2fa00d0eaf78bb`)
passed SCRATCH and MOUNT on AmigaOS 3.1 (FFS 40.1, DOS 40.3;
59 requests, 27 reads) and 3.2 (DOS 47.30; 62 requests, 30 reads).
Each MOUNT performed exactly one authorized identical-sector write and
three RAM update calls. Both rejected ordinary read and write to the
leased partition, allowed the sibling read, and recovered the original
marker after release and uninhibit. The RAM snapshot and original host
fixture were unchanged. This validates the mount/interlock on a fixed RAM
unit only, not a persistent storage backend, physical devices, or the
production Unformat release gate.

### Persistent Exec queue: fixed scratch image

In the private `PERSIST` mode, BeginIO enqueues a bounded request and
clears IOF_QUICK; the DOS worker issues I/O outside Forbid. AbortIO
removes a waiting request and replies once. If the worker already took
the request, it retains the buffer and replies normally when done.
The driver never maps the scratch file as a second disk. The worker
obtains an exclusive write lock and converts it with
[OpenFromLock](https://developer.amigaos3.net/autodocs/dos.library/OpenFromLock.html)
without truncation. It proves all initial bytes on that handle before
installing the device. A separate process tries shared Lock and
MODE_OLDFILE on the same DOS path using a case variant. A failure to
prove exclusivity prevents the maintenance claim. Binding is for this
one opened file and fixture content; this is not physical media identity.

WinUAE on AmigaOS 3.1 and 3.2, MC68000 Werror binary
`08a76e4fb85944b5c17e61ae9a0ffad99a0623e376baf25fdf98bca7cc1cf93e`:
both alternate DOS accesses returned OBJECT_IN_USE, the queued abort
returned IOERR_ABORTED without touching the file, the independent Exec
client was blocked in the leased partition, and the authorized write
changed exactly LBA 16. The worker flushed, closed, and a distinct
full emulator restart passed VERIFY. Host byte comparisons on both
runs matched the entire 16384-byte expectation (SHA-256
`035d8f77d7910a992be92b02fa6fe87dd7b794b00cf3ef0094014d2582e4c05a`).
On 3.2, PERSIST rejected the already-modified file at startup without
changing any bytes, and RAM SCRATCH regression passed. The holder is a
DOS directory backed by a disposable host directory; the result does
not prove exclusion of host-side edits, a second mapping, arbitrary
memory access, or durability under power failure. This does not yet
route DUF1/DUR1 through the installed Exec device or qualify the real
Unformat production write path.

### Full guarded transaction through the persistent Exec device

The separate, non-packaged `dolly-unformat-exec-qa` target reuses the
existing DUF1/DUR1 harness and installs the private Exec device; it
does not link or call the previous message-port transaction endpoint.
The worker locks and opens the fixed controller backing file without
truncating it, compares its whole prestate against an independently
retained control on the read-only approval volume, and installs the
device only after exact comparison. The resume packet is independent
of both of these. The lease is limited to LBA 16..143 on the fixed
272-sector test fixture. Through real Exec DoIO and SendIO/WaitIO a
second process could read the neighbor but not read/write the leased
range, write a crossing range, write the neighbor, flush, format, or
release. Both direct DOS file opens by the competing process and
writes from the expired maintenance handle were refused.

MC68000 Werror binary SHA-256
`d8dde689002de36c5c2eecfaa24cc1ec6c8c7dee8b1db9df1dee877a606a208a`
passed 12/12 operations: DOS/1 selective and PFS/3 reference-based
Unformat, each on WinUAE AmigaOS 3.1 and 3.2, with a full emulator
relaunch for each Resume and Undo. After Stop the boot magic was ABRT,
all 139264 bytes matched the independent stopped control, and the IFF
matched the separate trusted approval. After Resume the full
image hashes were `7877aa23ae035f483a6eba8292b3ae57228db1100fc728d43450c27d1e108d22`
(DOS/1) and `06815ee55c75d50a05168ac9eede842e9cc15d299c824c4652aa0c0238bc00c5`
(PFS/3). Undo from an independently re-seeded interrupted copy matched
the quick-format image exactly, including the neighbor and RDB.
A negative test on 3.1 PFS/3 presented a valid receipt for the
interrupted prestate while the full image was in the quick-format state:
both Resume and Undo refused with return code 20 and zero changed bytes.

The target was not mounted in these transaction runs; the separate
mounted RAM fixture above is evidence of Inhibit only. A host-provisioned
prestate and approval on a read-only emulator mapping are test controls,
not product authentication or bypass-resistant physical media identity.
No power-loss qualification or production write permission is inferred.

### Mounted FFS on the persistent controller

The independent `dolly-unformat-mounted-qa` target uses the same
locked file and two real mounted FFS handlers (not a second raw hardfile
mapping). Its two-partition fixture replaces the previous neighbor
sentinel with a known good DOS/1 sibling; the healthy/quick/stopped
controls therefore all share exactly the same neighbor bytes. A new
trusted plan was generated for that precise full-disk fixture. The
target alone is inhibited before the worker grants the range lease.
Stop leaves it inhibited. On a fresh restart Resume and Undo first see
a readable sibling and an unreadable ABRT target (IO error 225,
ERROR_NOT_A_DOS_DISK) before claiming it. It is reactivated only after
the pipeline verifies terminal bytes and releases the worker's lease.

WinUAE AmigaOS 3.1 and 3.2 passed all six stages with the same
MC68000 Werror binary
`1b692089b6633106dcb9eed44e4796a746097560bc4e277e16e186b563e1413a`.
The target and sibling began readable on quick format; during Stop
the target became unreadable but the sibling stayed readable.
The cold Resume published the target and `DIR/AN`; cold Undo
published the empty quick-format volume, without that file. Host
comparisons covered all 139264 bytes, not just the changed sectors:
Stop `7c44a059a1ed6fd425aad9624dc2efd0c436b2d5a569ce995c6d92c43ba2a7c6`,
Resume `c71845fc846a8242eb881c19aaf324e084764f17b06e8118a1da8801758b6311`,
Undo `5c3e17157b7b3e0314a6de775fb3cc1353d08dd44f955a705114735c2d3cedb7`.
The sibling and RDB did not change. The generic `closed=1` log line
means the maintenance handle and lease ended, not that the backing
file closed in the guest: the installed device and worker stay alive
with both FFS handlers until the emulator closes. This deliberately
does not exercise force-unmount, physical-controller exclusion,
a previously open file handle on the empty target, or power loss.

## Stock controller, selective FFS transactions (2026-12-09)

The private `dolly-unformat-stock-qa` target reuses the actual Disk Vet
retained-device open, offline recheck, bounded sector writes, and readback
with the existing DUF1/IFF engine. It does not ship. It demands an exact
separately provisioned prestate and a fixture marker, and accepts only
partition LBAs 512–639 of the disposable test image. The independently
relocated Quick Format, expected selected restore, and interrupted
states are made by `tests/prepare_unformat_stock_qa.py`. Only those synthetic
inputs set PART NoMount before the run; no operation changes the RDB,
PART blocks, or sibling partition at 640–767. The image is 1,008 sectors.

WinUAE 6.0.3.0, official A4091 42.39 on AmigaOS 3.1 and stock IDE on
AmigaOS 3.2: both passed controlled Stop with an external IFF, cold
Resume with the same IFF, and independent cold Undo. The actual Stop
differs from Quick Format only at sectors 512, 576, and 579. All six
whole-image comparisons after closing WinUAE cleanly passed:

| State | SHA-256 |
| --- | --- |
| Stop (ABRT at LBA 512) | `1ae58d3a0f522da9c60218e04a45bed57b4d2add07fb33ad5d754eb80ca464c1` |
| Resume | `0b8770a5787b81acbdb9f4db8f6d12efe29cc4ea7589812e5b88d4155693d593` |
| Undo / original Quick Format | `bfb46cff3f89d525e0ebaa12f07a7c4a273bff8ae1240c6f6e0a97771674a34f` |

The read-only BUSY check used a second ordinary Exec request. Both
drivers allowed it to open, but the retained Disk Vet session detected
the changed open count and could not be revived after the contender
closed. Both copies remained byte-identical. This tests observed
competition, not continuous exclusion of raw I/O. Tests do not claim
power-loss durability: a successful CMD_UPDATE plus readback and a
clean emulator exit are not proof that a real drive cache is durable.

The final separate IDE read-only cold mount of the actual resumed
image copied `DIR/AN` and listed the sibling. The copied byte matched
the original allocation in the reference image (SHA-256
`3f39d5c348e5b79d06e842c114e6cc571583bbf44e4b0ebfda1a01ec05745d43`),
and the full HDF remained unchanged. This is native code in the emulator,
not a production GUI, physical disk or mounted-target write test.
The prototype's private fixture approval is not general production
authorization. Alpha 10 remains unpublished.

### Persistent exclusion in the private mounted driver (2026-12-09)

The separate `dolly-unformat-fenced-qa` target reuses the Exec worker,
known locked scratch file and two real FFS handlers. On AmigaOS 3.2
under WinUAE 6.0.3.0 it loaded a separate, fixture-specific ledger before
registering the device. It refused a corrupt ledger before Mount and did
not modify the scratch disk or create a recovery export. For the valid
case, the worker flushed/re-read the ledger before the first transaction
write. An ordinary raw client was refused after the maintenance handle
parked and again on cold boot before claiming a new lease. Normal target
reads, crossing requests, normal writes (including sibling writes), and
unexpected commands were refused; the sibling could still be read.

| Guest boot | Verified result |
| --- | --- |
| Invalid ledger | No device admission, no writes, and no restore file. |
| EBATCH | Stop after three verified writes; ABRT present; fixture stop image and independent IFF match exactly. |
| EPARK (cold) | Resumed to exact expected FFS data; DOS/1 marker already restored, but durable fence deliberately retained. |
| ESEAL (cold) | FFS handler still couldn't open the target before the lease even though DOS/1 was back; independent terminal verification and fence clearance allowed mounting and reading DIR/AN, with zero disk writes. |
| EUNDO (separate cold replay of the exact stopped fixture and recorded fence) | Restored the quick-formatted image byte-for-byte; volume returned, with no DIR/AN. |

The full 139,264-byte images match the earlier mounted controls: Stop
`7c44a059a1ed6fd425aad9624dc2efd0c436b2d5a569ce995c6d92c43ba2a7c6`,
resumed/sealed
`c71845fc846a8242eb881c19aaf324e084764f17b06e8118a1da8801758b6311`,
undo `5c3e17157b7b3e0314a6de775fb3cc1353d08dd44f955a705114735c2d3cedb7`.
The RDB/PART blocks and all sibling sectors were unchanged throughout.
The MC68000 Werror test executable SHA-256 was
`c4ace39c957cfcbc2e6985978505417e7ddebd0cbbfa1df9d6df70fd6686fb0c`.
This ledger belongs to an isolated known fixture and does not implement a
hardware-backed identity or qualified power-failure storage. The private
driver is not shipped. The result is not proof of an equivalent capability
in stock IDE, SCSI or any physical controller.

### AlfaPower / AT-Bus 2008 baseline (2026-12-09)

The [official LIDE 40.12 distribution](https://github.com/LIV2/lide.device/releases/tag/Release-40.12)
contains **lide-atbus.rom** for AT-Bus 2008 and clones. Booted that ROM
under WinUAE 6.0.3.0 with its AlfaPower/AT-Bus 2008 expansion and
AmigaOS 3.2 (dos.library 47.30). Connected only the scratch image as
read-only IDE unit 0 (`ide0_alfapower`); the QA system volume used
directory-backed UAE I/O, not IDE. The guest reported live
`lide.device 40.12`. Disk Vet's read-only physical-source probe
read and matched LBAs 0 and 16, reported 139264 bytes, rechecked its
retained session, and verified both partitions within bounds. Image
SHA-256 `2158c878e2e1e0c49c70bd3bcc86c3e91a7ccccecadd4e6adc36a273c50aa439`.
No raw write was attempted. This demonstrates that the released driver
and emulated controller are compatible in the tested setup, not that
the released driver enforces maintenance exclusion or flush durability.

The separate 40.99 QA ROM (local LIDE branch commit `8ec3c51`,
ROM SHA-256 `4d6a9ab6ea98832cb54de18ab3910df591e9c4320118403a2ef9770090930a62`)
also booted. The same read-only test passed, and the guest probe's
`CMD_UPDATE` returned success through the queued ATA command on unit 0.
The read-only image hash was unchanged. Register-level host mocks also
covered rejected/missing support, a busy or unavailable drive, device
fault, unexpected DRQ, and timeout without treating any as a successful
flush. No sector writes or mount-inhibition claims are part of this test.

In the exact [WinUAE 6.0.3 ATA implementation](https://github.com/tonioni/WinUAE/blob/6030/ide.cpp#L1183-L1188)
FLUSH CACHE/EXT signals completion without flushing the backing HDF.
Its [default IDENTIFY serial](https://github.com/tonioni/WinUAE/blob/6030/ide.cpp#L484-L501)
is shared across ordinary emulated disks. Do not use either success or
that serial as production evidence.

Still to verify with the AT-Bus maintenance backend:

- Cold boot with DosType already restored but independent evidence
  absent or unreadable: refuse both bootable and nonbootable mounts.
  Include a legitimate sibling-read control and competing ordinary
  raw I/O and Direct SCSI.
- Swap a disposable HDF for a different one of identical geometry and
  reported serial at the same slot. Refuse resume and confirm that
  both image hashes are unchanged.
- Inject a rejected or timed-out flush while already fenced. No progress
  can be declared durable and ordinary access must remain blocked.
- Deliberate Stop may export the optional external IFF, but that file
  cannot replace an independent authoritative record persisted before
  the first write. Do not use spare sectors or modify RDB/PART.

### AT-Bus pre-mount exclusion with an immutable QA record

The separate MC68000 LIDE QA ROM 40.98 (local driver commit `96f8ff9`,
ROM SHA-256 `cc73f110db298f1a2eadf7cf92e4e39cb70eb9928be1abb621e262404676b015`)
scans the exact disposable 139264-byte image in the controller worker
before publishing ordinary I/O or calling the ROM mounter. Its immutable
ROM manifest contains the two valid whole-image digests. It authorizes
no writes, cannot accept an uploaded record, and cannot clear quarantine.

Three cold boots in WinUAE 6.0.3.0 / AmigaOS 3.2 (dos.library 47.30):

| Attached image | Target registered | Sibling DOS volume lock |
| --- | --- | --- |
| Approved fixture, target bootable | No | Yes |
| Approved fixture, target nonbootable | No | Yes |
| One-byte-different image in the same slot and geometry | No | No |

Both approved fixtures had a valid DOS/1 marker already present; the
target PART was ineligible for registration without changing its flags.
Ordinary 32-bit and NSD 64-bit target reads, a read spanning the fence,
Direct SCSI, CMD_UPDATE and ordinary writes all returned UNITBUSY with
zero bytes. On approved fixtures a raw sibling read and RDB read worked;
on the unrecognized fixture every read was refused. All three HDFs were
attached read-only and compared to their original full SHA-256 after each
boot. No media or partition table was modified.

This is evidence that the actual emulated controller's ROM mounter and
I/O worker can enforce the same exclusion before Workbench incl. both
partition registration paths. It is not a dynamic persistent store,
physical media test, resume authority, or proof of media-cache durability.
Next retain default quarantine until the independent store can be loaded
and checked, then qualify its failure/restart behavior without changing
RDB or relying on the optional Stop export.

### AT-Bus ROM reads an independent test record before publication

Built LIDE QA ROM 40.96, private driver commit `ef18a31`,
SHA-256 `790d1e75b99d3ed5ff242dfd66e701431599aa8b2276696a24ab2d5dd98dc605`.
Before ordinary I/O or DOS registration, the controller worker reads a
sector from a separate read-only emulated service medium, checks framing,
generation, target extent and checksum, then compares the whole target
image to the record. The ROM has no hardcoded acceptable image hashes
in this trial. It still cannot write or clear the fence; this fixture
checksum is not authentication or a durable-store implementation.

WinUAE 6.0.3.0 / AmigaOS 3.2 dos 47.30: six cold boots with a valid,
missing, stale, shifted-range, wrong-content and corrupted record. Only
the valid record allowed a DOS lock and raw read of the sibling volume;
the target was still absent and unreadable. With each other record,
the entire target was unreadable despite a valid DOS/1 marker, and no
partition got registered. Direct SCSI, ordinary writes and CMD_UPDATE
were refused with no bytes; all attached target and store SHA-256
values were unchanged. The emulated store is not the optional external
IFF and does not occupy space on the target disk.

### Cold boot with independently pinned fixture digest

Private LIDE experiment `db4e00f`, AmigaOS 3.2 dos.library 47.30,
WinUAE 6.0.3 emulated AlfaPower/AT-Bus 2008. Both mirror frames are
read together from the last two sectors of one dedicated, read-only
auxiliary HDF, before publishing volumes. The expected digest is
provisioned separately in the host-supplied test ROM, not read from
either HDF. All four runs launched a new WinUAE process; no saved
machine state was loaded.

| Disk-record set | ROM authority | Target registered | Sibling DOS Lock/raw read |
| --- | --- | --- | --- |
| Current, matching mirrors | Current (40.95) | No | Yes |
| Two intact historical mirrors | Current (40.95) | No | No |
| Mixed current and historical mirror | Current (40.95) | No | No |
| Current, matching mirrors | Digest absent (40.94) | No | No |

The entire unit refused ordinary reads for the three failure cases.
Target and crossing reads (including target NSD64), Direct SCSI, write
and flush were rejected in all four cases. SHA-256 verified target,
mirror images and ROMs unchanged. Exact test ROMs:
40.95 `f6eb7fffebc6b79e8f0869af150d3c79bf5615dc6513d87e8ef93690de1fa2d3`;
40.94 `5f6594a1a40d2e1214491c05d73ef1993e40df2572acc4e19aefff47d513939c`.
This establishes a cold-start comparison against evidence outside the
HDF set, not resistance to restoring the host ROM/config, and not a
runtime durable compare-and-advance. The separate private ROM project
is not linked into Dolly and has no write or release capability.

### Cold boot with an authenticated assertion from the mutable host anchor

Private LIDE experiment 0c79556, ROM 40.93 SHA-256
`dfb8a6ca68a97182fe3b2dfe7fa50d4073495f0e217084ac9a2e0f51713f9cae`.
The host generated the response from a fresh SQLite read after advancing
generation 1 to 2 through the tested transaction. The database never
enters the emulator. The guest reads the host response and two copies
of the record from a read-only auxiliary HDF; the transport is not the
authority. The lab ROM pins a newly generated matrix challenge and MAC
key, not a record tag or generation. The controller checks response
authentication, freshness against the matrix challenge, exact
generation and tag, the two frame copies and the target digest before
any volume registration.

Five cold WinUAE 6.0.3 / AmigaOS 3.2 boots (dos.library 47.30):
the current assertion and current records permitted only sibling
read/Lock. Two historical records with the current assertion, a full
historical set with its previously signed assertion, a missing response
and a corrupted MAC all quarantined the whole unit. The raw target,
crossing and NSD64 target reads, writes, flush and Direct SCSI were
denied. The target, all auxiliary HDFs and the ROM retained their
before-test hashes.

This is a pre-staged one-way boot fixture, not an interactive host
service, one-time consumer, or protected key placement. The lab key and
fresh challenge are shared across this five-scenario matrix. It tests
a replay from an earlier challenge and image-only rollback; replay
under a reused ROM challenge is outside the proof. No target or RDB
write, lock clear, hardware flush, or power-cut durability was qualified.

## Full write and cold resume with the mutable host authority

Private MC68000 WinUAE 6.0.3 / AmigaOS 3.2 (dos.library 47.30),
`dolly-unformat-host-anchor-qa` SHA-256
`ae03522004ff98c70be7fdef46ed3fa531fd5c5e2b3c8ebe107ef62bb440dec4`.
The actual Exec device locks a disposable RDB HDF as a DOS file,
verifies the entire locked file against that phase's independent
read-only oracle, then exchanges authenticated fixture messages with
the Windows SQLite process. A separate direct native RPC probe
confirmed that the directory mount can send and receive packets.
An initial integrated refusal was caused by supplying the stopped
oracle to a quick-format phase. The rejection occurred before making
a request or writing to the image. Phase-matched oracles then passed:

| New emulator process | Expected result evidenced by device and host logs | External state |
| --- | --- | --- |
| Host service absent | An actual request received no answer; device was not added, no IFF created, image unchanged | 1 EMPTY |
| Stop | Target initially readable; after arm, rival read/write/flush on the target refused, sibling still readable. Three writes, optional IFF byte-identical to approval. | 2 ACTIVE |
| Cold resume and park | Target stayed inaccessible, including after DOS/1 marker restoration; sibling still readable. Three writes, full HDF equals expected. | 2 ACTIVE |
| Cold seal, host refuses | Terminal read verification passed, host rejected clear, target stayed unavailable; zero target writes. | 2 ACTIVE |
| Cold seal, host permits | Same exact bytes; target, recovered file, and sibling readable; zero target writes. | 3 EMPTY |

Stop changed only absolute LBAs 16, 80, 83; bytes 0–3 of LBA 16
became ABRT and its remaining 508 bytes were unchanged. The final
image differed from the quick-formatted control only at LBAs 80, 81,
83. RDB/PART and the neighboring partition were unchanged. Full
SHA-256 is `5c3e17157b7b3e0314a6de775fb3cc1353d08dd44f955a705114735c2d3cedb7`
for no service, `7c44a059a1ed6fd425aad9624dc2efd0c436b2d5a569ce995c6d92c43ba2a7c6`
after Stop, and `c71845fc846a8242eb881c19aaf324e084764f17b06e8118a1da8801758b6311`
for resume, denied clear, and successful seal. Hashes were checked
after closing the owned emulator process; the active worker's
exclusive lock prevented the normal host hash reader during the run.

This matrix exercised DOS/1, not SFS/PFS or the stock/physical ATA
driver. It did not test a host power cut or whole-VM rollback, and
its mailbox key is for a trusted lab only. No production write path
or release flag is enabled.

## Read-only maintenance binding through Exec

The private MC68000 `dolly-maintenance-exec-qa BINDING` command
from 6e978aa passed twice on each of two fresh WinUAE 6.0.3 boots:
AmigaOS 3.1 (dos.library 40.3) and AmigaOS 3.2 (47.30).
The exact executable SHA-256 before and after the runs was
`a427cc4b3c6de7e569ee83a253615198bb67b9b33750d8373f6bc80c0486be86`.

Each invocation first requires Exec to reject the wrong buffer length,
then accepts the correctly correlated reply describing the test unit.
An incorrect correlation is rejected, the locally fixture-classified
driver is not admitted for writes, and even a hypothetical locally
qualified backend is denied because the fixture reports only identity.
The result also requires the test unit to record zero block reads,
writes, or flushes and no lease or armed fence. Tests used a RAM-only
unit, copied boot directories, and a read-only binary mount. This is
native transport evidence, not proof of actual media identity,
controller isolation, or physical storage durability.

## AT-Bus controller observation, without write admission

The separate LIDE QA revision cab06ff (ROM 40.92) exposes a queued
observation of the already verified boot fixture. It does not expose
Dolly's binding protocol: an image digest is evidence of the image
contents at verification, not a stable device ID. This packet carries
no capabilities, cannot arm or clear the fence, and does not issue
disk I/O at query time.

On two cold WinUAE 6.0.3 / AmigaOS 3.2 boots (dos.library 47.30),
the current reference returned all 80 expected bytes including the
request correlation, generation 2, the expected range, and the full
image SHA-256 verified independently on the host. A malformed buffer
was refused. Replaying the older mirrored records with the current
assertion denied the observation entirely, without modifying the
response buffer. Both runs preserved the SHA-256 of their target and
auxiliary HDF files, which WinUAE mapped read-only. ROM SHA-256 was
`b55e62bf3594a1789fbd86ad1636ab62d12f383c7274445c6d592f8885002760`;
probe SHA-256 was
`f78368b23425286ab839a52fba27756664460c989fbb861bf6d57e5dc9ea1468`.
Host tests also checked the exact wire fields, malformed requests
and rejected previous record sets. No real media ID, durable ATA
flush, native write barrier or production path was qualified.

## Native FFS Inhibit with an existing writer and duplicate labels

`dolly_inhibit_open_writer_qa.c` using the shared DOS-list helper,
WinUAE 6.0.3 and stock AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30).
The disposable RDB image has devices QAOFF and QANEXT, distinct
handler ports and creation dates, but both labels are CURRENT.
On both systems:

- With no writer, Inhibit succeeded, the target volume disappeared,
  the same-label sibling was still readable and the target resumed.
- A separate DOS process opened a file for writing and wrote 15 bytes.
  With the handle open, Inhibit refused (IoErr 202); the test did not
  try a second write on the unprotected volume.
- An immediate retry after Close in an initial probe still refused.
  In the final two runs, reattempting five seconds after Close
  succeeded; only the target disappeared, the sibling stayed
  readable, and after releasing Inhibit the file contained exactly
  the original 15 bytes. Do not equate an accepted file-level Flush
  with a physical persistence barrier.
- Host comparison after closing each emulator changed only sectors
  80, 81, 85 and 86, all inside the target FFS partition. RDB and sibling
  were identical. The only test writes were ordinary DOS file I/O.

Final probe SHA-256:
`162909b0c98e78799a230997be7655fad4570ff148cf7d2b260e6df8d9f1be17`.
Initial fixture SHA-256:
`a0b23b47694d6a58b39e5d0fac2922755c801cd3e8b34829ed81c098b06c4c1a`.
This establishes a refusal case and a positive DOS Inhibit case, not
a physical write ordering or power-loss qualification.

## Traced DOS/1 commit order on stock IDE

WinUAE 6.0.3 / AmigaOS 3.2, three separate boots on a disposable
516,096-byte HDF. The stock private probe logs successful sector
writes, driver flush replies and sector readbacks. The exact trace
passed `python3 tests/check_unformat_stock_order.py <logs-directory>`.
The test uses the same fixed NoMount fixture as stock QA above, not
a writable mounted production volume.

- Stop: LBA 512 became ABRT, the driver accepted CMD_UPDATE and the
  marker read back before writing LBAs 576 and 579. The complete HDF
  matched the independent stopped fixture and the external IFF
  matched the approved IFF exactly.
- Cold Resume: the probe observed ABRT while writing LBAs 577 and
  576 and verified each change after CMD_UPDATE. The final write
  restored DOS/1 at LBA 512, followed by its own flush and readback.
  The entire HDF matched the expected image, including the RDB and
  neighboring partition.
- A third cold boot mounted the image read-only, copied DIR/AN
  with the expected hash and listed the sibling. The full HDF hash
  remained unchanged.

Probe SHA-256:
`ef2f2dc574384367256beafcab5be818688cc5d6ed204c8fef557006201b9714`.
This establishes guest write order and cold recovery in a test harness.
It does not establish that the emulated driver made data durable on
host power loss, or enable any production in-place write.

## DOS/1 stock IDE: Inhibit, Stop and cold ABRT with automount enabled

WinUAE 6.0.3 / AmigaOS 3.2, disposable 516,096-byte two-partition HDF.
Clear NoMount in both PARTs of the initial and independent expected
fixture, recompute their checksums, and generate a new fixture approval
with the private `PLAN FFS` command. The packet covers the **whole**
initial image; the original NoMount packet was refused with zero writes
and the original volume reappeared after release.

With a separate approval volume containing a `mounted` marker, the
private stock `EBATCH FFS` probe requires a published DOS/1 volume for
exactly the selected extent. It confirms successful Inhibit and checks
the same DOS registration and handler have stopped publishing the
volume before permitting the fixture-only direct writes. They start
with ABRT (LBA 512), then touch LBAs 576 and 579. Each write is followed
by CMD_UPDATE and exact readback. The HDF equals the independent
stopped fixture byte for byte; the saved IFF equals the fresh approval.
RDB and sibling bytes did not change. The sibling directory listing
matches before and after the operation and after the cold boot.

Releasing Inhibit after Stop did not remount CURRENT. A separate boot
with the stopped HDF mapped read-only still listed device `1` as
`Invalid/unknown`, not a mounted CURRENT volume, and mounted Sibling
normally. The HDF hash after that check was unchanged. This test does
not qualify persistence after power loss; the separate Resume check
is recorded below. Production in-place Unformat remains disabled.

Probe SHA-256:
`b69847d7b23a86daab97906127c298b9cbebf3469f2fc39acfe95afd91b78b3d`.
Stopped HDF:
`ee7d00844aefc4dc0eb4a69c840877892b4d644665c4b3459f07c2327abf297c`.
Restore IFF:
`ca08c45f1bdadbefc0f67ca74b4a1ed2ac789a45456965261bb471d9bbd15b26`.

### Cold Resume with automount still enabled

WinUAE 6.0.3 / AmigaOS 3.2, on a fresh copy of the exact stopped HDF
above. The probe opened the same registered partition with no volume
published, obtained Inhibit and confirmed its exact backing DOS
registration before writing. It used the exported IFF unmodified, with
the initial approval on a separate read-only directory volume.

Successful writes were LBA 577, then 576, then 512 (original DOS/1);
each was followed by CMD_UPDATE and readback. ABRT was still present
between writes. The resulting 516,096-byte HDF matched the independent
expected image byte for byte; only the three specified sectors
changed. The sibling partition and RDB did not change. CURRENT
reappeared after release without reboot. A separate cold boot from
the HDF mapped read-only also mounted CURRENT and Sibling and
copied `1:DIR/AN` with the expected SHA-256; the image hash was unchanged.

Probe SHA-256:
`aff310c34a2dc2924d01ab0eee8e87e3acee6002970a3dd7683f766de676324f`.
Result HDF:
`bb00aacc71c1802f1693cb6f1dab3a7abf810c8f36324adf1a8ef95e109fd827`.
File:
`3f39d5c348e5b79d06e842c114e6cc571583bbf44e4b0ebfda1a01ec05745d43`.
This is private fixture evidence, not a production GUI test, proof of
physical crash durability, or a change to the release gate.

### Resume after removing the extra terminal barrier

Repeated the automount-enabled DOS/1 cold Resume in WinUAE 6.0.3 /
AmigaOS 3.2 with code revision `08fb17d` (probe SHA-256
`cc6a8d10f993d4398bd355b728b1551ce91c7799a4a073e015aa0fd77c784e2e`).
The verified trace was:

```text
ORDER W 577 c000000b
ORDER F 1
ORDER R 577 c000000b
...
ORDER W 576 00000002
ORDER F 1
ORDER R 576 00000002
...
ORDER W 512 444f5301
ORDER R 512 444f5301
```

ABRT read back between writes. No separate transaction-level flush
was sent after the terminal write; normal transport behavior remains
unchanged. CURRENT mounted as soon as Inhibit was released. Only
LBAs 512, 576, and 577 changed from the stopped image and the complete
HDF matched the expected result byte for byte. After a separate cold
boot from the restored HDF mapped read-only, CURRENT and Sibling
mounted and `DIR/AN` had the same expected hash. The input fixture,
RDB and sibling were not modified. This is the private DOS/1 fixture
path; production GUI in-place writing is still not enabled.

### Disk Vet GUI on a disposable native IDE target

The optional MC68000 `dolly-unformat-device-gui-qa` target reuses the GUI
Check restore file path and the stock private endpoint. It requires a
separate test opt-in, an exact independently approved IFF, the trusted
reference and a matching full test HDF prestate, including its fixture
marker. It accepts only the known geometry on the WinUAE test
`scsi.device` unit 0, DOS device `1:`, and an unpublished DOS/1 volume.
A separate dialog confirms the direct write. The ordinary GUI binary
was rebuilt and had exactly the same hash as before this change.

WinUAE 6.0.3 / AmigaOS 3.2, GUI QA binary SHA-256
`873bc50280b36564c2d1006d0c6bc716e94803fabdcb7ac95eddbe1394c7ab74`:
Cancel returned without mounting the ABRT target. On a second pass,
confirming the write resumed the exact copied HDF. The original source
HDF, two IFFs, prestate and reference hashes did not change. The result
matched the expected whole disk (`bb00aacc71c1802f1693cb6f1dab3a7abf810c8f36324adf1a8ef95e109fd827`),
and CURRENT mounted immediately after release. After a new WinUAE
boot with the result attached read-only, CURRENT and Sibling mounted
and `DIR/AN` matched the expected payload. This is native GUI-to-device
integration for a disposable fixture, not a shipping selector or a
test on physical hardware.

### Explicit RDB partition selection: read-only restore check

The standard Disk Vet GUI can offer **Actions... → Check restore file** when
the explicitly selected DOS/1 RDB partition starts with ABRT. It requires the
existing IFF, its exact approved copy on a different volume, and the trusted
pre-format partition image. It checks the selected PART ordinal and byte
extent, re-reads the live RDB, and uses the existing DUF1 content verification.
The check does not offer a write action and does not rely on QA fixture flags.
Only the selected extent is guarded through DOS. The DUF1 disk digest also
covers sibling sectors: concurrent changes there can cause verification to
fail; sibling volumes are not inhibited merely to read the digest.

Host suite: 76/76; the receipt scope test covers a matching target, wrong
ordinal, shifted start, shorter extent and a truncated receipt. MC68000 GUI,
FFS plugin and private QA target build successfully.

The synthetic stock-transaction fixture was created with explicit zero
`Mask` and `MaxTransfer` values in both PARTs. The ordinary surface reader
correctly rejects these values before reading sector zero. Disk Vet now
shows the actual probe error rather than falling through to the older
offline-repair refusal. A read-only QA control can supply a private
`PREFS=` file for this emulated unit with mask `0x00fffffe`, Chip/24-bit
buffer flags, and a 512-byte maximum transfer. Do not edit the fixture's
PART blocks after preparing its IFF: that would invalidate the disk digest.

WinUAE 6.0.3 / AmigaOS 3.2 (dos.library 47.30), normal GUI at d72e40e:
with the default QA profile the native requester and RAM log reported
invalid I/O parameters and zero sectors read. With the private override,
the same explicitly selected `scsi.device / Unit 0 / 1` was verified
against the IFF, approved copy, and reference. The log reported 1,008
sectors and no writes. The target still had no mounted CURRENT volume and
SIBLING remained mounted. ASL Cancel returned to the view; choosing an
unapproved input was refused. SHA-256 of the entire read-only HDF before
and after all cases was
`ee7d00844aefc4dc0eb4a69c840877892b4d644665c4b3459f07c2327abf297c`.
The refusal log also exposed a stale success summary on early input
rejection; the follow-up clears that summary without altering the earlier
log entries.

### Explicitly selected partition: private native Resume and cold readback

The private writable QA target now offers Resume only after the actual
selected-partition read-only path succeeds. The test confirmer repeats the
selected device path and confirms before opening the retained writable
test adapter. That adapter rechecks the exact stopped HDF, and DUF1
rederives and verifies the transaction after Inhibit before it writes.
Choosing an HDF file in the GUI no longer offers the fixture disk writer.
The ordinary GUI binary was byte-identical to the earlier read-only
build (SHA-256 `c70e473b9796b1f1bd29b11486c0f0c0ff4fc534ffd82515e6c232b63c566866`).

WinUAE 6.0.3 / AmigaOS 3.2 selected `scsi.device / Unit 0 / 1` from the
normal picker of the private QA binary. Cancel left CURRENT unmounted;
the writable adapter later compared the full stopped prestate
byte-for-byte before accepting the subsequent confirmed write. On
confirmation CURRENT remounted immediately, SIBLING remained mounted,
and all five separate inputs matched their original hashes. The entire
scratch HDF matched the independent final oracle SHA-256
`bb00aacc71c1802f1693cb6f1dab3a7abf810c8f36324adf1a8ef95e109fd827`.
Only LBAs 512, 576 and 577 differed from the stopped HDF; sector 512
returned to DOS/1. This list is a comparison, not a trace of write order.
A new emulator process mapping the result read-only mounted both volumes
and re-read the exact payload from `1:DIR/AN`. No physical-hardware
or non-fixture writable endpoint was tested. Host tests 76/76; MC68000
builds passed.

### Standard build: native Resume on the chosen DOS/1 RDB partition

The standard GUI now follows a successful read-only IFF check with a
separate overwrite confirmation naming the chosen PART. The native
adapter uses the same DMA-validated Exec request for verification and
writes; it does not depend on QA assigns, a fixed driver/unit, a fixed
partition, or an external prestate HDF. It requires a single matching
DOS registration and a successful Inhibit, observes the exact selected
registration, and rederives the proposal with the trusted reference
and approved IFF. Writes are limited to the selected partition's boot
sector and the derived metadata patches. CMD_UPDATE is checked before
the first write and the existing verified transport is used thereafter;
there is no extra terminal engine barrier. An uncertain result tells
the user to keep the restore file, not that no sectors changed.

WinUAE 6.0.3 / AmigaOS 3.2, standard MC68000 GUI SHA-256
`ace9f7e19b4173ab9430d9c3ee60aff6d6501207cc09546258641a62c54c97f0`:
a fresh writable copy of the stopped DOS/1 HDF and a separate approved
copy of the IFF were used, with no fixture prestate or enabling files
on the mapped approval volume. Cancel left the target unmounted.
Confirmation resumed the selected PART, remounted CURRENT, and did
not disrupt SIBLING. All original inputs were unchanged. After closing
WinUAE, the HDF matched the independent final oracle SHA-256
`bb00aacc71c1802f1693cb6f1dab3a7abf810c8f36324adf1a8ef95e109fd827`;
only LBAs 512, 576 and 577 changed from the stopped image. Readback on
a new read-only WinUAE boot mounted both volumes and matched the
recovered file byte-for-byte. Host suite 76/76, including acceptance
of a bounded native request and refusal of READ64-only for large
write-capable sessions. This is native Resume qualification for one
emulated IDE fixture only, not a result for fresh native Apply,
other controllers, incomplete native write interruptions, or a release.

### Standard build: fresh native selective Apply after Quick Format

The selected DOS/1 PART can use the existing Unformat file picker on a
mounted disk. The read-only review inhibits only the chosen extent.
The **Apply in place** confirmation names the PART and retains the exact
reviewed receipt in RAM. The native transaction reacquires Inhibit,
reverifies the approved selection on its retained request, writes ABRT
before changing filesystem metadata, and restores the original boot
sector last. It does not create an IFF before writing. A verified Stop
can offer the existing Warning checkbox **Save restore file** and ASL
picker; a refusal before writing does not offer a restore file.
Persisted approval for the staged HDF path is unchanged.

WinUAE 6.0.3 / AmigaOS 3.2, standard MC68000 GUI SHA-256
`cb8fca3889e2b2d1855e4fa7c1cf22b6599fa7b9092ce6b77e8e55b8722372c2`:
a disposable writable copy of the quick-format fixture started at
`373ae7fc1924c75dd26f9cf0d823dc0df58478b863706a246bba54bc3b2ffc45`.
The actual two-list GUI found AN and BA. Selection of AN, reference
verification and confirmed native Apply restored AN without creating an
approval or restore file. The result matched the independently prepared
whole-HDF oracle `7cfde31e741b3f5f4a3d54f60d93331b2bb73acb808362909183f688ad04f60e`.
Only LBAs 576, 577 and 579 differed from the quick-formatted input,
all inside the selected partition. Its boot sector returned to the
original bytes; no physical write order is inferred from this diff.
The control partition was already invalid in this fixture and its
bytes were unchanged. A new read-only WinUAE process mounted CURRENT
and re-read the expected byte from `1:DIR/AN`; the full HDF was unchanged.

Host suite 76/76. The native Apply test refuses withheld approval with
zero writes and stops after three actual writes without invoking a
durable approval sink. It checks ABRT was the first write, the neighbor
was unchanged, an export is offered, and Resume restores DosType last
and matches the independent full-disk oracle.

### GUI Stop, optional IFF, and cold native Resume

WinUAE 6.0.3 / AmigaOS 3.2, on a fresh copy of the preceding DOS/1
fixture. The non-default MC68000 QA target paused after three actual
verified writes, using the explicit marker `QAAPP:stop-after-writes`
on this 516,096-byte fixture. The pause does not inject a cancellation:
the test activated the real Stop gadget in the Disk Vet window. The
ordinary GUI binary was unchanged bit-for-bit by the QA hook.

- The Warning displayed **Save restore file** unchecked, with no
  **Select file...** action until the checkbox was activated. The
  Disk Vet Stop gadget was disabled behind the Warning.
- The ASL save requester exported a 4,524-byte IFF on RAM:. It was
  copied off RAM for the restart, with a second separately mounted
  copy to satisfy the current approved-copy input. SHA-256:
  `9f4eb1d24c200bbd20336a483591808380f82393bc4973ef98ae713c9a3fb9d2`.
- After closing the emulator, sector 512 retained ABRT, and only
  LBAs 512, 576 and 579 differed from the fresh Quick Format fixture.
  The stopped HDF SHA-256 was
  `30ae60704b3ea96a47b29f0ac1641a7d5db5a7f598f5081cfcd7aa082c892fb6`.
  No RDB or neighboring partition bytes changed.
- On a new boot CURRENT was not mounted. The **ordinary** GUI verified
  the saved IFF, separate approved copy and trusted reference, then
  resumed on the selected partition. CURRENT mounted and the file
  read back exactly. After closing WinUAE, the entire HDF matched
  the preceding successful-Apply oracle `7cfde31e...`. On a further
  boot with the image attached read-only, `1:DIR/AN` read back exactly
  again.

This qualifies the combined DOS/1 GUI path for this WinUAE 3.2 fixture,
not all filesystem variants, AmigaOS 3.1, or physical hardware.

### AmigaOS 3.1 repeat

The same DOS/1 fixture and two binaries passed on WinUAE / AmigaOS 3.1
(`dos.library` V40). The real Stop gadget produced Warning; the
unchecked **Save restore file** checkbox exposed **Select file...**
only after enabling it. ASL exported a 4,524-byte IFF with SHA-256
`a4886622185eab959aaa9af1d0a06c3d1a82cc7e3e770ce73b683a216373f9e4`.
The stopped HDF matched the 3.2 stopped oracle byte-for-byte, including
ABRT and the exact changed LBAs 512, 576 and 579. CURRENT was not
mounted on cold start. The ordinary GUI resumed from the generated
IFF with a separate approved copy and the original reference. The
closed HDF matched the full final oracle `7cfde31e...`. On a further
read-only boot, a binary copy of `1:DIR/AN` matched the expected
single byte and SHA-256 `3f39d5c...`. No hardware test or additional
filesystem variant was exercised.
