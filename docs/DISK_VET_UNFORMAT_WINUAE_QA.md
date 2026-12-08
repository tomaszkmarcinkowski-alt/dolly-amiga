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
