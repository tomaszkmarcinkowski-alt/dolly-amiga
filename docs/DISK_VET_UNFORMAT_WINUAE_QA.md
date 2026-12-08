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
