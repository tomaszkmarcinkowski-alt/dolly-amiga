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
denied target reads, writes overlapping either part of its request range,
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
