# Filesystem copy and resize qualification

This plan covers Smart Copy, Clone and resize, and the shared overwrite
review for OFS/FFS, PFS and SFS. All native test devices use 512-byte
sectors. Filesystem block sizes are listed separately. Test results
from older builds remain in the [staged testing matrix](TEST_MATRIX.md).

## Published Alpha 13 results

Start with the [release qualification summary](RELEASE_ALPHA13.md#integrated-qualification)
for the combined package. Detailed records are pinned to the release tag:
[OFS/FFS relocation](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/BLOCK_RELOCATION.md),
[PFS/3 relocation](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_PFS_RELOCATION_NATIVE.md) and
[SFS/0 and SFS/2](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/blob/v0.1.0-alpha.13/docs/ALPHA13_SFS_RELOCATION_NATIVE.md).
The native writer was qualified with 512-byte SFS filesystem blocks. The
1 KiB SFS/0 cold read verified an offline projection, not a native write.
All WinUAE results use disposable copies.

## Host and MC68000 checks

Run the host tests and build the application and all filesystem plugins.
The native build requires an AmigaOS SDK and an m68k-amigaos compiler on
`PATH`.

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Debug
cmake --build build-host
ctest --test-dir build-host --output-on-failure

cmake -S . -B build-m68k -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/amigaos-m68k.cmake
cmake --build build-m68k --target dolly-two-window-demo dolly-plugin-probe
```

In the test installation, assign `DOLLY:` to the drawer containing the
executable and its `Plugins` subdirectory. Run `dolly-plugin-probe LOAD`
and expect three compatible descriptors and successful load and unload
for each. The module harness can exercise planning, staging, transfer
ranges and metadata verification on images. The AmigaOS batch below
covers the live handler, Warning Review and device I/O.

## Prepare the AmigaOS batch

- Record the Git commit, executable and plugin SHA-256, emulator version,
  controller, Kickstart and Workbench versions, and the exact filesystem
  handler versions. Use disposable HDF copies and a separate boot volume.
- Use an MC68000 and AmigaOS 2.04 or 2.05 for supported classic layouts.
  Add an AmigaOS 3.2 profile with the appropriate FFS, PFS3AIO and
  SmartFilesystem handlers for long names and the newer layouts. Select
  the target as an RDB partition on a 512-byte device.
- Format sources with their own handlers. Include a directory tree,
  more than one file size, an empty file, and a file spanning several
  filesystem blocks. Record the paths, sizes and hashes. For DOS/4 and
  DOS/5, make enough entries to span multiple directory-cache blocks.
  For DOS/6 and DOS/7, include a long filename and external comment.
- Give each destination a distinct RDB device name. Create disposable
  destinations of identical size, a larger size, and two smaller sizes.
  Choose one smaller partition with all retained blocks inside the
  boundary and another with an occupied tail. For resize, choose a
  destination whose intended metadata placement is also free. Fill
  a neighboring partition with sentinel data and record its hash.

### AROS m68k automation profile

The shared test environment uses FS-UAE 3.1.66 and its bundled AROS m68k
ROM with an A1200 profile, a 68020, 2 MiB Chip RAM and 8 MiB Zorro II
Fast RAM. Attach a boot directory and separate RDB HDF copies through
UAE hardfile emulation. This profile qualifies the automated runs under
AROS. Record AmigaOS 3.2 and WinUAE results under their own profiles.

Use the standard m68k PFS3AIO 20.0 build from upstream revision
`4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0` and the AmigaOS m68k
SmartFilesystem 1.279 handler from Aminet. Record the version and
revision for any handler substitution. [PFS3AIO source](https://github.com/tonioni/pfs3aio/tree/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0), [SmartFilesystem distribution](https://aminet.net/package/disk/misc/SFS)

The profile smoke test verified the CPU and Fast RAM in the guest,
loaded all three Dolly plugins and mounted two disposable 32 MiB
RDB partitions with 512-byte sectors. PFS3AIO formatted its test
partition with its own format action. SFS wrote and read back a marker
file and retained it after a cold boot. In the first PFS trial, the
marker written in the formatting session was absent from the mounted
volume after reboot, although the host found its bytes in the HDF.
The successful PFS sequence used separate boots for formatting and
populating the volume, flushed the handler after writing, and read the
same marker after a third boot. Use that sequence when preparing PFS
fixtures. These are handler and profile checks.

### Kickstart 3.1 A1200 profile

FS-UAE 3.1.66 recognized the supplied A1200 Kickstart ROM as 3.1
(40.068). The guest reported Exec 40.10, a 68020 and 8 MiB Fast RAM.
An AmigaDOS startup sequence ran from a boot directory without a
Workbench installation. The probe loaded all three Dolly plugins,
and the guest read and byte-compared the marker files from separate
PFS3AIO 20.0 and SmartFilesystem 1.279 RDB HDF copies. In another
boot, a guest probe observed the `Dolly Alpha 4` window in Intuition.

This verifies the ROM, startup, plugin loading and handler readback.
Record live Workbench behavior, Warning Review and Dolly transfers
as separate results.

The SAFE-01 pilot exercised the SFS/0 case on separate disposable
`uaehf.device` units with the destination unmounted. A diagnostic build
supplied the endpoints and entered the normal transfer preflight.
The guest driver used Intuition and input.device to operate Warning
Review. The early Proceed click was ignored. The control stayed
disabled until the ten-second timer ended. Cancel closed the review
both during the countdown and after it elapsed. Both attempts
returned `Transfer cancelled.`, and both complete HDFs matched
their pre-test copies byte for byte.

The pilot exposed a transient enabled state while GadTools rebuilt the
button during the countdown. The review already guarded approval
against the remaining timer value. The fix also constructs the gadget
in the disabled state so that it stays disabled through each redraw.
The pilot supplied the endpoints directly. The picker and other
filesystem variants remain separate cases.

The SFS-01 pilot used two offline 32 MiB SFS/0 partitions on separate
`uaehf.device` units. The source started at 2 MiB and the destination
at 3 MiB. Both used 512-byte sectors and filesystem blocks. With
**Verify writes** enabled, the guest driver clicked **Start** and
approved the destination overwrite after the ten-second countdown,
then approved the Smart Copy plan. Dolly reported 54 sectors copied
and verified (27,648 bytes). The guest chose **Keep** for the volume
label, acknowledged the operation summary and confirmed that the
main window returned to its idle state.

An independent bitmap comparison matched the entire destination HDF
against the expected image, including both relocated SFS roots and
their checksums, all 65,482 skipped sectors, the RDB and the adjacent
partition. The entire source HDF was unchanged. On a separate cold
boot with only a copy of the destination HDF and automount enabled
for `DST0:`, SmartFilesystem 1.279 read the 31-byte marker exactly
and created and read back a new file. The diagnostic build supplied
the endpoint selections and bypassed the font fallback notice on
the minimal boot profile. This run covers SFS/0 with verification
enabled.

A second SFS-01 pilot used SFS/2 v4 with 1 KiB filesystem blocks on
512-byte device sectors. The same 32 MiB partition extents and offline
`uaehf.device` setup were used with **Verify writes** disabled. The
guest approved the overwrite after the countdown, approved the Smart
Copy plan, chose **Keep** for the volume label and closed the operation
summary. The main window returned to idle. The transfer reported
226,304 bytes written without errors.

The independent bitmap comparison matched the entire destination
image, including both relocated root blocks and their checksums,
221 allocated filesystem blocks and 32,547 skipped blocks. The
comparison also confirmed an unchanged destination RDB, adjacent
partition and source image. On cold boot with only the destination
copy and automount enabled for `DST0:`, SmartFilesystem 1.279 read
both the 31-byte marker and a 184,320-byte payload byte for byte,
then created and read back a new file. The diagnostic build again
supplied the endpoint selections and bypassed the font fallback
notice. These pilots cover two SFS-01 combinations. The remaining
block sizes, the endpoint pickers, Dolly's in-session mount path and
Workbench remain separate cases.

The SFS-02 pilot grew two SFS/2 v4 fixtures from 6 MiB to 10 MiB on
offline `uaehf.device` units with 512-byte sectors and 1 KiB filesystem
blocks. The guest approved each plan, kept the volume label and
returned to the idle window after Dolly wrote and verified all 20,480
destination sectors. Both variants grew the bitmap from one page to
two and increased free space from 5,927 to 10,022 filesystem blocks.

In the first run, the bitmap stayed at block 34. To cover relocation,
the second source fixture moved its bitmap to free block 95 beside
occupied block 96, updating both roots and the allocation bits.
Dolly relocated both pages to the added area starting at block 6,144.
Independent inspection checked both root extents and their checksums,
the bitmap, the free count, unchanged retained data and the cleared
old end root. In each run the source image, destination RDB and
adjacent partition remained unchanged.

Each destination copy booted without the source attached. SmartFilesystem
1.279 read both retained files byte for byte, then wrote, flushed and
read back a new 8 MiB file. The allocation bitmap showed that the new
file used space beyond the former 6 MiB boundary in both cases.
The diagnostic build supplied the endpoint selections.

The SFS-03 and SFS-04 pilots used copies of the 10 MiB SFS/2 v4 clone
whose bitmap started at block 6,144. The new partition ended before
that bitmap. With the original two files and a free data tail, Dolly
moved the bitmap to block 34, reduced it from two pages to one and
reported 5,927 free 1 KiB blocks. Dolly wrote and verified all 12,288
destination sectors, then returned to idle after the operation
summary. Independent inspection confirmed both root checksums, the
bitmap, the free count and unchanged retained data. The source HDF,
destination RDB and adjacent partition were unchanged. On cold boot
with only a destination copy attached, SmartFilesystem 1.279 read
both retained files byte for byte and wrote and read back a new file.

The second source included the 8 MiB file created in the growth pilot.
Independent inspection found 2,368 occupied blocks at or beyond the
shrink boundary after excluding the roots and bitmap, and confirmed
that the recycle bin was empty. Dolly reported that occupied blocks
would be overwritten or cut off, and offered no write approval.
Closing the preview returned the main window to idle. Both HDFs
remained byte-for-byte identical to their pre-run copies. Both runs
used the diagnostic build to supply endpoints.

The SFS-05 pilot used SmartFilesystem 1.279 to delete the 8 MiB file
on a copy of the 10 MiB SFS/2 v4 volume with 1 KiB filesystem blocks.
The handler exposed the deleted file in `.recycled`. The resize
target was 6 MiB, with 2,368 recycled data blocks beyond its boundary.
Dolly reported one recycled file, 8,192 allocated blocks and estimated
minimums by block placement of 8.32 MiB with the bin intact and
278 KiB without its file data. The guest selected **Omit recycle-bin
files on destination**, then cancelled at the final write review.
Dolly returned to idle and both images were byte-identical to their
pre-run copies.

On a fresh target the guest approved the same plan. Dolly wrote and
read back all 12,288 destination sectors and returned to idle after
the operation summary. The full source HDF, including its recycle
bin, the destination RDB and the adjacent partition were unchanged.
On cold boot with only the destination copy, SmartFilesystem read
both retained files byte for byte, reported an empty recycle bin
and no deleted file at its former path, and wrote and read back a
new file. The diagnostic build supplied the endpoint selections.

The SFS-06 pilot used the same SFS/2 v4 volume and selected **Prepare
a new working copy**. Dolly exported and read back a 10 MiB flat image
on a separate OFS/FFS-family volume formatted as DOS/1. After emulator
shutdown the file was present under its final name and the staging
drawer was gone. Its contents matched the source partition byte for
byte after independently relocating the two SFS roots to byte zero.
The selected source and destination HDFs were unchanged by export.

For cleanup, a disposable RDB wrapper mounted the exported bytes with
SmartFilesystem 1.279. The test relocated the roots to the temporary
partition offset and restored them to byte zero after the handler
deleted the entry from `.recycled`. The unmounted flat image was then
returned to the separate DOS/1 volume. Dolly accepted the working
copy and verified all 12,288 destination sectors of the 6 MiB clone.
The source HDF, the working-image carrier, the destination RDB and
the adjacent partition were unchanged. After cold boot the clone had
an empty recycle bin, both retained files matched byte for byte, and
the handler wrote and read back a new file.

For the altered-data case of SFS-07, a separate working image changed
one byte in a retained file while keeping the filesystem layout intact.
Dolly identified a changed retained block before write approval and
returned to idle. The source, destination and working-image carrier
were unchanged. The diagnostic build supplied both endpoint and file
selections because the minimal Kickstart 3.1 boot profile lacked
`asl.library`.

A follow-up installed `asl.library` 40.6 from the supplied Workbench
3.1 boot disk in the test profile. The native **Select offline SFS
working image** requester used Dolly's regular path handling. In one
run, **Cancel** returned the main window to idle without a write
review. The source, destination and working-image carrier matched
their pre-run copies. In another run, the guest entered the drawer
and filename and selected the purged image on the separate DOS/1
volume. ASL returned both fields and Dolly presented the resize plan.
Dolly then wrote and verified all 12,288 destination sectors. The
source, working-image carrier, destination RDB and adjacent partition
were unchanged. After cold boot the clone had an empty recycle bin,
both retained files matched byte for byte and a new file could be
written and read back. The diagnostic build supplied the partition
selections. The native save requester was outside this follow-up.

The PFS-04 Smart Copy pilot used offline 32 MiB partitions on separate
`uaehf.device` units and PFS3AIO 20.0. The source had a PFS/1 root,
RDB DosType PFS/3, a compact bitmap, 512-byte blocks and two reserved
blocks. The handler wrote the files used for readback. The fixture
enabled the stored geometry flag in the source root to exercise the
geometry update with a nonzero LowCyl. The source and destination
RDBs used 1 head and 128 sectors per track at cylinders 32–543, and
2 heads and 32 sectors per track at cylinders 96–1119, respectively.

With **Verify writes** enabled, the guest approved the overwrite and
Smart Copy plan, kept the volume label and closed the operation
summary. The main window returned to idle. The full image comparison
confirmed that Dolly copied and verified 3,179 sectors (1,627,648
bytes), skipped 62,357 sectors and changed the four stored geometry
fields in the destination root extension to match the destination
RDB. The source image, destination RDB and adjacent partition were
unchanged. After cold boot with only the destination copy and
automount enabled, the handler read the 31-byte marker and a
184,320-byte payload byte for byte and wrote and read back a new file.

The PFS-05 Smart Copy pilot used a separate source copy with stored
geometry of 2 heads and 64 sectors per track, while its RDB still
specified 1 head and 128 sectors per track. The geometry covered the
same extent. Dolly reported the inconsistency with the source RDB
before offering write approval. Closing the requester returned the
main window to idle. Both complete images were byte-identical to
their pre-run copies. Both PFS pilots used the diagnostic build to
supply the endpoints. A destination change after approval remains a
separate case.

The PFS-02 and PFS-04 growth pilot reused the compact source and the
same diagnostic setup. **Clone and resize** grew the volume from
32 MiB to 36 MiB on a separate offline partition at cylinders 96–1247.
The review showed the geometry update, bitmap growth from eight to
nine pages and one additional reserved metadata block. The guest
approved the write after the ten-second countdown, kept the volume
label and closed the completion summary. Dolly reported 36 MiB
written and read back for verification in 3:28 of active transfer
time on this profile.

Independent inspection confirmed 70,549 free sectors, the existing
bitmap page addresses and the additional page in a previously free
reserved block. It also checked the stored destination geometry, all
source data sectors and zero-filled added sectors. The source HDF,
the destination RDB and the adjacent partition remained unchanged.
Using only a copy of the destination HDF with automount enabled,
PFS3AIO 20.0 read both original files and wrote, flushed and
byte-compared a new 32 MiB file. A bitmap comparison found 3,179
newly allocated sectors beyond the old volume boundary. A second cold
boot read all three files and verified the new file byte for byte.
This covers compact PFS/3 growth across a bitmap-page boundary.

The compact shrink pilot used the same 32 MiB source and an offline
4 MiB target at cylinders 96–223. Warning Review reported that the
bitmap would shrink from eight pages to one and release seven reserved
metadata blocks. The guest accepted the plan after the ten-second
countdown. Dolly wrote and verified all 8,192 destination sectors.
The guest kept the volume label, closed the completion summary and
confirmed that the main window returned to idle.

Independent inspection confirmed 5,013 free sectors, the seven
released blocks in the reserved bitmap and cleared index references.
The stored geometry matched the destination RDB and all retained data
sectors matched the source. The complete source, destination RDB and
adjacent partition remained unchanged. After cold boot with only the
destination copy and automount enabled, PFS3AIO 20.0 read both files
byte for byte and wrote and read back a new file.

The occupied-tail check used a copy of the populated 36 MiB volume
from the growth pilot, with 60,523 allocated sectors at or above the
4 MiB cut-off. Warning Review reported that occupied blocks would be
lost and offered only the read-only preview. Closing both findings
returned the main window to idle. Both complete images matched their
pre-test copies.

The PFS-01 and PFS-03 super-index Smart Copy pilot used two offline
5 GiB partitions on separate `uaehf.device` units. PFS3AIO 20.0
formatted the source with a PFS/1 root, RDB DosType PFS/3, a
super-index, 512-byte sectors and 1 KiB reserved metadata blocks.
The fixture set the allocation cursor above 4 GiB before the handler
created the marker and payload files. Independent bitmap inspection
found 1,295 bitmap pages and 361 allocated sectors above 4 GiB,
including the marker data.

With **Verify writes** enabled, the guest approved the Smart Copy
plan for the blank target, kept the volume label and closed the
completion summary. Dolly returned to idle after writing and reading
back 5,611 sectors (2,872,832 bytes). The full sparse image comparison
confirmed that all 10,480,149 skipped sectors, the destination RDB
and the adjacent partition retained their previous content. The
source image was unchanged. After cold boot with only a copy of the
destination and automount enabled, PFS3AIO read the 31-byte marker
and the 184,320-byte payload byte for byte, and wrote and read back
a new file. The diagnostic build supplied the endpoint selections.

The PFS-02 super-index shrink pilot populated a separately formatted
5 GiB volume with files near the beginning and chose a 6 MiB target.
With the formatter's default free-space margin of 524,025 sectors,
Dolly explained that the result would fall below the source margin.
The review offered only the read-only preview. Closing it restored
the idle window, and both HDFs were unchanged.

To exercise the metadata changes on the same small target, the writable
run used a separate fixture with only the source free-space margin
reduced to 351 sectors. Dolly retained the PFS/1 super-index layout,
reduced the bitmap from 1,295 pages to one and its index blocks from
six to one, and released all 1,299 obsolete reserved blocks. The
clone had 6,677 free sectors. Dolly wrote and verified the entire
6 MiB partition. Independent inspection confirmed that the source,
destination RDB, adjacent partition and retained data sectors were
unchanged. After cold boot with only the destination copy mounted,
PFS3AIO 20.0 read both files byte for byte and wrote and read back a
new file. The diagnostic build supplied the endpoint selections.

A follow-up grew the verified 6 MiB super-index clone to 10 MiB on a
separate target. Dolly added one bitmap page in a previously free
reserved block, kept the existing index block and verified all 20,480
destination sectors. Independent inspection confirmed 14,869 free
sectors, an unchanged source, destination RDB and adjacent partition,
and zero-filled added sectors. After cold boot the handler read both
original files and wrote, flushed and byte-compared a new 5 MiB file.
The on-disk bitmap showed 3,563 occupied sectors above the previous
6 MiB boundary. Both write cases returned to the idle window after
the operation summary.

## Common setup and pass criteria

- In the tables, `S` is the source partition and `D` is the destination.
  Give them distinct RDB device names, such as `SRC0:` and `DST0:`.
  Use equal lengths for Smart Copy and matching DosType, filesystem
  block size and reserved-block settings unless the case says otherwise.
  Block sizes in the tables refer to filesystem blocks. Device sectors
  stay at 512 B except in the media-rejection tests.
- A practical starting size is 64 MiB with a 96 MiB grow target and
  a 48 MiB shrink target. Round to whole RDB cylinders. Use the actual
  allocation layout to qualify a shrink fixture. Free space totals alone
  do not show whether any live blocks cross the proposed boundary.
  Create the occupied-tail fixture by choosing a cut that intersects a
  known live file extent.
- Prepare an unformatted target, an unmounted formatted target, an
  eligible mounted target and a target with a neighboring partition
  containing known data. Restore a fresh destination copy for each
  destructive test and for each cancellation test.
- After a successful write, save the completion status, confirm the
  source files, neighboring partition and destination RDB are intact,
  then remount the clone with a compatible handler. Compare directory
  trees, file contents and filesystem-specific metadata. Create and
  read back a new file, then remount again for the persistence check.
- For preview, refusal and cancellation, compare the target HDF with
  its pre-test copy byte for byte, including the reserved RDB region.
  To avoid counting unrelated writes from handlers, take image baselines
  after flushing and compare offline copies. For live-source cases that
  cannot use a byte-stable HDF, record file comparisons and verify that
  the source is accessible again after Dolly exits the review.
- Use SHA-256 on the host or compare byte-for-byte copies. If the Amiga
  has no checksum utility, copy the test files back to the host for
  comparison. A directory listing and a successfully opened file are
  partial evidence. A live handler or fixture the tester cannot obtain
  is **Blocked**, and a combination the handler explicitly cannot
  format or mount is **Not applicable** for that profile.

## Installation and safety

| ID | Preconditions | Steps | Expected result |
| --- | --- | --- | --- |
| SET-01 | MC68000 with AmigaOS 2.04 or 2.05. Dolly and all three plugins from the same build. | Assign `DOLLY:`, run `dolly-plugin-probe LOAD`, then start Dolly. | Three compatible descriptors and three successful load checks. Dolly opens and remains responsive. |
| SET-02 | Same installation, with no `DOLLY:` assign in this session. | Start Dolly, acknowledge the requester, then quit. Restore the assign and restart. | The first run explains why plugins are unavailable and opens without them. The second run discovers them. |
| SET-03 | One plugin temporarily absent from the test installation. Two compatible partitions in that filesystem. | Restart Dolly. Select Smart Copy or Clone and resize for that filesystem. Try sector copy separately on fresh target images. | Plugin-dependent writes are unavailable. A read-only preview appears where Dolly supports one. The sector copy path remains available after approval. |
| SAFE-01 | Unmounted, formatted SFS/0, SFS/2, PFS/1 and PFS/2 destinations. One disposable target per variant. | Start sector copy. In each overwrite entry, try **Proceed** during the countdown, then wait ten seconds. Choose **Cancel** for the operation. | The warning names the destination, volume and recognized format. **Proceed** stays disabled during the countdown. Cancel restores the idle UI and leaves the target unchanged. |
| SAFE-02 | Same offline variants. Make the volume label unusable on a copy while retaining the identifying roots. For SFS, also prepare a case with a corrupt start root and a valid end root. | Start Restore Image with an equal-size RAW image. Inspect the overwrite entry, then cancel. | Dolly still identifies the format and shows the RDB partition name when the label is unavailable. The SFS end-root case still triggers the warning. No image bytes change. |
| SAFE-03 | Two same-size, compatible partitions on disjoint ranges. | Select Clone and resize. Cancel the equal-size prompt, repeat and choose **Smart Copy**, then press **Start** again. | Cancel leaves Clone and resize selected. Accepting switches mode and preserves both endpoints. Copy preparation starts on the second **Start**. The mode prompt leaves the mount state and images untouched. |
| SAFE-04 | Two partitions with different byte lengths. | Try sector copy twice, swapping source and destination between attempts. Repeat with Smart Copy. | Each write path requires equal lengths. Any read-only plan remains a preview. Neither direction starts a write. |
| SAFE-05 | A validated partition selectable as both Partition and Logical device. | Choose it as both endpoints and start Smart Copy, then Clone and resize. | Dolly reports overlapping source and destination ranges. No destination write or RDB edit occurs. |
| SAFE-06 | Mounted source on a disposable disk. Target mounted on another unit, with a known file. | Start the copy and cancel in Warning Review. Restart and cancel at a different review entry. | Source access is restored after each cancellation. Target remains mounted, the HDF is unchanged after flushing, and Start is usable again. |
| SAFE-07 | A formatted destination that cannot be taken offline. For example, a known handler refuses shutdown while the destination is mounted. | Approve the pre-write review and let Dolly attempt isolation. | Dolly explains the failure and stops before writing. The destination contents remain intact. |
| SAFE-08 | Two disjoint partitions on the same unit. The same-unit performance warning is enabled. | Open preflight, acknowledge the performance information and cancel. Repeat with the setting disabled. | The information appears in the first run and is suppressed in the second. Other applicable warnings remain visible. |
| SAFE-09 | Source and target differ in DosType or sectors per block. Both are recognized and eligible for the RDB plan. | Start Smart Copy. Review current and proposed settings, the handler finding and LBA range. Cancel. | Dolly presents the RDB plan with the same destination range, and cancellation leaves the complete HDF unchanged. |
| SAFE-10 | Disposable target with an eligible separate ROM `scsi.device` unit and supported handler configuration. A separate volume can hold the recovery file. | Open the plan from SAFE-09. Wait for **Apply RDB**, save the recovery image and approve the edit. Reselect the target. | The recovery image is verified, only the approved PART change is applied and verified, and the user is asked to reselect the target. The copy has not started. |
| SAFE-11 | Controller or test adapter with known reported geometry. Prepare 512n, 512e, 4Kn and a 512 B logical-only report where available. | Query each and attempt to select or operate on it. | Dolly accepts 512n and refuses reported physical or logical sizes other than 512 B. Classic logical-only 512 B remains usable. Record that its physical size was unverified. |
| SAFE-12 | Configure at least two warnings for one operation, for example an overwrite warning and the same-unit performance warning. | Open Warning Review, select different entries, acknowledge only one, then cancel. Repeat and acknowledge all applicable entries. | The details correspond to the selected entry. A single acknowledgment cannot start the write while a required warning remains. Cancel preserves the target. Each required approval is collected before the approved write. |

## OFS and FFS

| ID | Preconditions | Steps | Expected result |
| --- | --- | --- | --- |
| FFS-01 | Populated DOS/0 through DOS/7 fixtures. Use a compatible equal-size target with known data in a source-free range. | Run Smart Copy once per DosType. Across the cases use Partition → Partition, Logical device → Partition and Partition → Logical device. | The plan shows allocated blocks, skipped free blocks and range count. Files and metadata survive. The sampled source-free range retains the target's previous data. |
| FFS-02 | DOS/0 through DOS/7. Repeat per supported block size 512 B, 1 KiB, 2 KiB and 4 KiB. Empty startup payload, zero sector origin, zero preallocated end blocks. Larger target. | Run Clone and resize with **Verify writes** on for one case. Inspect the plan and remount. | The root, boot pointer and bitmap agree with the new size. File hashes match and new space can be used after remount. |
| FFS-03 | Same variants and block sizes as FFS-02. Smaller target with no live data beyond the new boundary and suitable metadata placement. | Run Clone and resize and remount. | The clone has the requested size and correct free space. Retained files survive with their original data. |
| FFS-04 | DOS/4 and DOS/5, multiple root directory-cache blocks. DOS/6 and DOS/7, long names plus a known external comment. | During FFS-02 and FFS-03, check directory enumeration, long-name access and the exact comment after remount. Write a new entry and remount again. | Directory-cache links and parents remain usable. Long names and comments survive, and new entries persist. |
| FFS-05 | Two separate negative fixtures. One has a custom startup payload. The other has a live extent at or above the shrink boundary. | Attempt Clone and resize for each. | Dolly identifies the unsupported payload or occupied tail, and the target remains byte-identical. |

## PFS

| ID | Preconditions | Steps | Expected result |
| --- | --- | --- | --- |
| PFS-01 | PFS/1 root, RDB DosType PFS/3, compact bitmap, 512 B filesystem blocks, two reserved blocks. Equal target. | Run Smart Copy and remount. Repeat with super-index. | Both layouts copy allocated data and verify the allocation metadata. Sampled target sectors marked free by the source are preserved. |
| PFS-02 | Valid compact and super-index fixtures and targets that cross a bitmap-page boundary on resize. | For each layout, grow, then shrink a fresh copy. Compare free counts and the number of bitmap pages. | Dolly keeps the index mode, adjusts pages and reserved allocation, and verifies the new metadata. Remount and new-file readback succeed. |
| PFS-03 | Super-index volume with an allocated marker beyond the 4 GiB device offset. Controller and handler support access there. | Run Smart Copy, read the marker on the target and compare against the source. Resize with a boundary that retains the marker. | The marker is preserved at the correct offset. Resize verifies the expected extent and does not wrap at 4 GiB. |
| PFS-04 | PFS/3 volume with stored geometry. Two validated RDB extents with nonzero LowCyl, a different start and different heads or sectors per track. | Smart Copy to the equal-size target. Repeat Clone and resize against a different-size target. Inspect the destination root extension and remount. | The stored heads, sectors per track, LowCyl and HighCyl agree with the destination. Source metadata remains unchanged. |
| PFS-05 | PFS/3 volume with stored geometry that disagrees with the source RDB, or the actual target descriptor changes after review. | Start Smart Copy or Clone and resize. Inspect the refusal. | Dolly stops before writing. Any preparation or recheck error explains the geometry or partition change. |
| PFS-06 | Genuine PFS/2 root under RDB DosType PFS/3. Repeat with each available filesystem block width from 512 B to 4 KiB and with an equal and a mismatched target. | Run Smart Copy and Clone and resize. Close the allocation review. | Warning Review identifies PFS/2 and its reserved metadata block size. The operation has no destination-write approval or RDB edit proposal. Both images remain unchanged. |
| PFS-07 | Three PFS/3 shrink fixtures. Deleted entries lie within the retained range, extend beyond it with a qualified cleanup plan, or extend beyond it with unqualified references. | Review each plan. For the qualified cleanup, cancel once and then approve on a fresh target. | The retained entries survive. Cancel preserves both images. An approved cleanup removes only qualified entries from the clone. Unqualified references block the write. |
| PFS-08 | Separate compact fixtures with a pending operation, a reserved free-count mismatch, or an index/page marked free. Include one valid compact fixture with an omitted free bitmap page and consistent count. | Run Smart Copy on each. | Existing inconsistencies block the transfer before writes. The valid sparse compact fixture copies and verifies successfully. |
| PFS-09 | PFS/3 resize fixture whose target needs unavailable reserved metadata slots, or cannot represent the new size with its index mode. | Attempt growth and read the allocation findings. | The findings report the capacity or reservation blocker. The target HDF is unchanged. |

## SmartFileSystem

Run each applicable case on SFS/0 v3 and SFS/2 v4 with 512 B, 1 KiB,
2 KiB and 4 KiB filesystem blocks. Keep SFS/2 preallocated end blocks at
zero or one during positive resize tests.

| ID | Preconditions | Steps | Expected result |
| --- | --- | --- | --- |
| SFS-01 | Clean populated source. Equal target at a different absolute start. | Run Smart Copy and remount. Check both roots and destination allocation counts. | Both roots reference the target's absolute byte extent. File hashes and free counts are correct, including with optional batch verification disabled. |
| SFS-02 | Clean source and growth target that requires more bitmap pages. Prepare one fixture with room after the bitmap and one where the bitmap must move to free space in the added area. | Run Clone and resize for each fixture. Read the bitmap placement in the review and compare with the clone. | Dolly extends or relocates the bitmap as required. Both roots and the free count verify and the handler can use the added space. |
| SFS-03 | Smaller target, retained live files and optional retained recycle entries fit. Include a layout with surplus bitmap pages. | Run Clone and resize with the recycle bin intact, then remount. | Surplus pages are released. Live files and retained recycle entries stay readable, and the new end root matches the target boundary. |
| SFS-04 | Live file extent crosses the target boundary, or the retained area has no suitable run for the bitmap. | Attempt shrink. | The review explains the occupied tail or bitmap placement blocker, and the destination is unchanged. |
| SFS-05 | Recycled file crosses the new boundary, live data fits, and the layout qualifies for direct omission. | Compare the displayed recycle counts and estimated minimum sizes. Cancel once, then retry and choose **Omit recycle-bin files on destination**. | The review reports the space and boundary impact. Cancel changes neither image. On approval, the clone omits recycled entries and retains live files. The source recycle directory is unchanged. |
| SFS-06 | Shrink blocked by recycled file data. A separate volume has space for a single flat working image. | Choose **Prepare a new working copy**. Check the exported image, purge the copy with a compatible handler, take it offline and choose **Select offline working copy**. | Export writes only the selected working image. Dolly accepts a verified compatible image and shows the write review. The subsequent clone mounts and the original source is unchanged. |
| SFS-07 | Working-image route available. Prepare a working image on the source or target volume, an in-use image, and one with altered live data. | Try each image in turn. Cancel the ASL requester in a separate attempt. | Dolly rejects unsafe or inconsistent working images. Cancel returns to idle with source access restored. No destination write starts. |
| SFS-08 | Separate fixtures with a pending transaction, bad bitmap or disagreeing roots. | Try Smart Copy and Clone and resize on each. | Writable modes refuse the damaged or pending layout. No sectors are written. |
| SFS-09 | SFS/2 destination configuration with more than one preallocated end block. | Attempt Clone and resize. | Dolly restricts the operation to analysis or blocks the unsupported geometry. The target does not change. |

## Completion, remount and write verification

For an in-session mount, prepare an RDB target with automount enabled
and an end offset at or below 4 GiB. Keep missing or incompatible
handler cases separate from the positive test. Use a resident PFS/3
handler at version 19.2 or newer for PFS/3. Use an exact resident SFS/0
or SFS/2 registration at version 1.279 or newer, a 68020-class CPU or
newer and AmigaOS 3.0 or newer for SFS. Ensure no DOS entry owns the
target extent and no device name or volume label conflicts remain
after the chosen rename.

| ID | Preconditions | Steps | Expected result |
| --- | --- | --- | --- |
| FIN-01 | Compatible OFS/FFS, PFS/3 or SFS source and target. The resulting label conflicts with the mounted source. | Finish a successful copy. Record the old and proposed labels. Choose **Rename** and check **Mount destination volumes** in the completion review. | Dolly applies the verified label on the clone and preserves the source label. An eligible target mounts under its own device name and the new volume name. |
| FIN-02 | Same label-conflict setup. Source will remain mounted. | Repeat with **Keep** and request mounting. | Dolly preserves the original label. If the conflict remains, it reports why the destination stays offline. The source remains accessible. |
| FIN-03 | Target is otherwise eligible to mount. Run with the saved mount default both on and off. | Finish a copy in each setting. Check the checkbox default in the completion review and finish once with it unchecked. | The checkbox reflects Settings and is offered during completion. An unchecked choice leaves the clone available for later mounting. |
| FIN-04 | For PFS/3 or SFS, use a test profile with an absent or incompatible resident handler, automount disabled, or a target beyond the current runtime mount range. | Complete a supported copy and inspect the mount result. | Dolly preserves the verified copy. It reports the reason the destination remains offline where the relevant mount path is offered. |
| FIN-05 | Matching targets with known source files. A separate disposable fixture supports a repeatable read-back fault. | Run a successful copy with **Verify writes** per family. In the fault fixture, trigger a read-back mismatch after write starts. | Good copies complete with matching data. The mismatch is reported as a failure and the partially written target stays offline. Record the range written before failure. |
| FIN-06 | A sufficiently long sector copy on disposable media. | Pause and resume. Repeat and use **Stop**, first selecting resume and then confirming interruption on a fresh run. | Pause and resume preserve progress. The Stop requester identifies the operation. An intentional stop releases source access and leaves a partially written destination offline. |
| FIN-07 | Bootable RDB fixture with a known-working handler and boot setup. Equal-size target, with matching handler and boot settings for a partition-level Smart Copy. | Complete Smart Copy, shut down, disconnect the source and boot from the clone. Compare files after startup. | The clone boots using its own contents. Record boot success separately from file comparison and same-session mounting. |

## Result record

Record one row for each expanded combination, for example FFS-02 with
DOS/7 and 2 KiB. Use **Pass**, **Fail**, **Blocked**, **Not applicable** or
**Pending**. Add the warning message, screenshot or log when it helps
reproduce a failure.

| Case and variant | Result | Emulator, OS and handler | Source and destination | Observed result and evidence |
| --- | --- | --- | --- | --- |
| | Pending | | | |

## Alpha 4 release-candidate qualification

Candidate source commit `efd0fb76e16d73f5e68b9ace92f6d7d29f298ed2`.
The FS-UAE 3.1.66 profile used Kickstart 3.1 (40.068), an A1200 with
a 68020, 2 MiB Chip RAM and 8 MiB Fast RAM, and disposable HDF copies
on `uaehf.device`. The ASL runs used `asl.library` 40.6 from the supplied
Workbench 3.1 boot disk. The candidate was kept local.

### Native ASL export and cancellation

**Pass.** The SFS/2 v4 source had 1 KiB filesystem blocks, 512-byte
device sectors and an 8 MiB recycled file. The native save requester
returned `WORK0:` and `working.raw`, and Dolly wrote and read back
10 MiB. Inspection after emulator shutdown found the final file at
the root of the separate DOS/1 carrier without a staging drawer. The
flat image matched the previously independently verified export.
The source and selected resize target HDFs were unchanged. On another
copy, Cancel returned the main window to idle before any transfer and
the source, target and carrier matched their pre-run images. The
diagnostic build supplied partition selections and logged the ASL
result. It used the real save requester and normal file path handling.

### Standard build with both partitions selected in the GUI

**Pass.** The standard MC68000 Release binary, with SHA-256
`2f473e1ca7152aa30997c089dcc669b6b56c0cfed993bbda4f6405e2a599b847`,
ran without application instrumentation. Guest input selected Clone
and resize, then queried and selected the SFS/2 partitions on units 1
and 2 in the native Source and Destination windows. ASL selected the
purged 10 MiB working image, the guest approved the resize review,
and Dolly returned to idle. The full 6 MiB clone matched the earlier
independently verified ASL result. The source and working-image HDFs
were unchanged. After cold boot the clone had an empty recycle bin,
both retained files matched byte for byte and a new file could be
written and read back. This run used the RDB Partition pickers.

### SFS/0 same-session destination mounting

**Pass.** Smart Copy used two 32 MiB SFS/0 partitions with 512-byte
filesystem blocks and sectors. A guest fixture registered exact
SmartFilesystem 1.279 resident metadata and enabled automount on the
offline destination PART entry after boot, so no DOS device owned the
range before the transfer. The diagnostic build supplied endpoints
and checked the completion mount option by default. After keeping
the label and acknowledging the summary, the guest read the 31-byte
marker from `DST0:` byte for byte without rebooting.

### SFS/2 same-session destination mounting

**Pass.** The same procedure was repeated for 32 MiB SFS/2 v4 with
1 KiB filesystem blocks and 512-byte sectors. The preflight confirmed
that `DST0:` was absent and the exact SFS/2 handler was resident.
Dolly mounted the clone after the completion review and the guest
read the same marker byte for byte. The first harness attempt checked
for idle too early. The repeat waited for mount completion. For both
variants the source HDF, adjacent partition and destination RDB were
unchanged from the prepared baseline. The runs cover an offline,
automount-enabled partition and a resident handler. Dismounting an
already mounted destination and the mount preference UI were outside
these runs.

### PFS/3 super-index growth

**Pass.** A fresh copy of the validated 6 MiB PFS/1 super-index
fixture grew to 10 MiB under PFS3AIO 20.0. The fixture used 512-byte
filesystem blocks and sectors and 1 KiB reserved metadata blocks.
Dolly added one bitmap page and verified all 20,480 destination
sectors. Independent inspection confirmed 14,869 free sectors and
unchanged source, destination RDB and adjacent partition. After
cold boot both retained files matched and a new 5 MiB file was
written, flushed and read back. The bitmap showed 3,563 occupied
sectors beyond the old boundary. The diagnostic build supplied
endpoints. Growth to a destination larger than 4 GiB was outside
this run.

### PFS/3 super-index shrink

**Pass.** A fresh copy of the handler-formatted 5 GiB fixture shrank
to 6 MiB using PFS3AIO 20.0. This test fixture has the previously
adjusted free-space margin of 351 sectors and puts retained data near
the beginning. Dolly kept super-index mode, reduced the bitmap from
1,295 to one page and the indexes from six to one, and released 1,299
reserved blocks. All 12,288 destination sectors were verified. An
independent comparison confirmed 6,677 free sectors and unchanged
source data, destination RDB and adjacent partition. Both files matched
after cold boot and a new file could be written and read back. The
diagnostic build supplied endpoints. This run does not qualify a
5 GiB source with the original free-space margin for a 6 MiB target.

### Full host CTest

**Pass in Debug.** A fresh Linux x86-64 build with GCC 14.2.0 ran
all 39 CTest cases successfully. A fresh host Release build hit
GCC's `-Werror=format-truncation` in `dolly_pfs3_review_resize_limits`
in `src/dolly_pfs3_resize.c`, so the Release host suite could not
run. The source candidate was kept unchanged for this qualification.

### MC68000 Release cross-build

**Pass.** A fresh CMake cross-build used the AmigaOS m68k toolchain,
AmigaDev GCC 16.2.1b, `-m68000` and libnix (`-noixemul`). Dolly
and all three LoadSeg plugins (`ffs.plugin`, `pfs.plugin`,
`sfs.plugin`) matched the files in the standard GUI test installation
byte for byte. MC68000 here refers to compiler code generation.
The runtime qualification above used a 68020.

### WinUAE launch

**Blocked.** Launch attempts for `WinUAE.exe` and `winuae` returned
exit status 127 on the current Linux host. The Wine launch check
also returned 127. No WinUAE executable or Windows runtime was
available for the rebuilt candidate, so application startup in
WinUAE remains unverified.

## Latest automated batch

Application source revision `b261aac`. The host build was configured
from scratch. All 39 CTest cases passed. The MC68000 application and
plugins cross-built successfully. The loader probe checked all three
descriptors and loaded each module under vamos from amitools 0.8.1.

| Module | Cases passed | Independent checks |
| --- | ---: | --- |
| OFS/FFS | 64 | DOS/0 through DOS/7, four block sizes and both resize directions on populated amitools images. Verified payloads, file creation and readback after resize, DOS/4 and DOS/5 cache links, DOS/6 and DOS/7 long names and external comments, and unchanged source hashes. |
| SFS/0 | 12 | Smart Copy, grow and shrink at all four block sizes on AmiPart-created partitions. AmiPart SHRINKINFO accepted the output metadata, and the source hashes matched. |
| SFS/2 | 12 | Smart Copy, grow and shrink at all four block sizes on AmiPart-created partitions. Checked destination root offsets, checksums and bitmap free counts, and unchanged source hashes. |
| PFS/3 | 7 | Two Smart Copy runs with a stored geometry change, two valid compact layouts, and three compact layouts rejected before output creation. Checked stored geometry and allocated ranges in the written copies and unchanged source hashes. |

The AmigaOS cases remain pending for this batch.

## WinUAE qualification of the Alpha 4 release candidate

Tested code: `67dbb5b36590675025619d37015f2031730bfb1f`. The uninstrumented
MC68000 Release executable SHA-256 was
`bfe9f5c807de2d5d6e35eca05eeb1a1e52003f57e07ef0fb789ef94406516da1`.
WinUAE 6.0.3 used Workbench/Kickstart 3.1 and disposable HDFs. The
filesystem operations used a 68020; a separate 68000 run covered startup,
loading all three matching plugins and cancelling the native ASL requester.
Host CTest passed 39/39 in Release and under sanitizers.

| Case | Result and independent checks |
| --- | --- |
| SFS/2 native ASL export and cancel | With `asl.library` 40.6, exported 10 MiB to `WORK0:working.raw` and read back 20,480 sectors. The image matched the expected partition bytes with only the two relocated SFS roots adjusted. Source and resize target were unchanged. On the separate cancel run, the selected carrier did not gain a working image. |
| SFS/2 shrink with offline purged working image | On 68020, the 10 → 6 MiB clone completed all 12,288 sectors. Cold mounting found an empty recycle directory and both retained files matched. A new small file could be written and read back. The source and working image data were unchanged. An already mounted target whose handler refused shutdown was correctly blocked without altering either HDF. |
| SFS/0 and SFS/2 same-session mount | On 32 MiB fixtures, SmartFilesystem 1.279, 512-byte sectors and 512/1024-byte filesystem blocks respectively, each target was DOS-absent before the copy. A fixture enabled RDB automount after startup. **Rename** and **Mount destination volumes** produced a unique label and a matched 39-byte marker from each target without reboot. Source images and adjacent ranges were unchanged; target RDB differences were limited to the fixture's automount flag and checksum. SFS/0 **Keep** correctly kept the clone offline on a duplicate-label conflict. |
| PFS/3 super-index shrink | With PFS3AIO 20.0, 512-byte sectors and a separately prepared 351-sector free-space margin, 5 GiB → 6 MiB preserved the PFS/1 on-disk signature and super-index mode. The bitmap changed from 1,295 to one page and released 1,299 reserved blocks. Dolly completed 12,288 sectors, and an independent read found 6,140 free sectors. On a cold-mounted copy, both retained files matched and a new file could be written/read. The read-only source, target RDB and adjacent range were unchanged. In a negative control the default margin blocked the shrink before any target write. |
| PFS/3 super-index growth | 6 → 10 MiB preserved super-index mode, expanded the bitmap from one to two pages, and completed 20,480 sectors. Independent inspection found 14,332 free sectors and no changes to the source, target RDB or adjacent range. The cold-mounted clone retained both files and supported a new bit-identical 5 MiB write/readback, exceeding the usable capacity before growth. |

These runs qualify the listed candidate scenarios, not every combination
in the general test plan or operation on physical media.

### Additional native compatibility checks

These checks used the same uninstrumented Alpha 4 executable and plugins
(`67dbb5b`) in WinUAE 6.0.3. No physical media were attached.

- **AmigaOS 3.2, 68020: Pass.** Kickstart 47.115, Workbench 47.2 and
  `asl.library` 47.9. The GUI started and the native file requester
  cancelled without starting a transfer. The plugin-loader probe reported
  all three compatible descriptors. SFS/2 Smart Copy mounted the 32 MiB
  destination in the same session and returned the same 39-byte marker
  from source and clone. Independent comparison confirmed that the
  source and adjacent areas were unchanged. The only RDB change was the
  fixture's deliberate automount flag and checksum preparation.
- **Kickstart 2.04 / Workbench 2.1, 68000: Startup pass.** Kickstart
  37.175, Workbench 38.36 and Intuition 37. Startup passed with both
  2 MiB and 512 KiB of configured Chip RAM, each with 8 MiB Fast RAM.
  An independent native check
  observed the active Dolly window with its expected gadgets at two
  points after startup. The plugin loader reported three compatible
  descriptors. No filesystem operation was tested on this OS.
  The initial automation attempt reported that its UI inspection needed
  graphics.library v39 or newer, and a Guru was observed during that
  attempt. In the clean startup check without AmiAgent and with emulator
  networking disabled, the Guru did not recur.

### Final Alpha 4 package smoke test

**Pass.** The exact MC68000 ZIP attached to the GitHub release draft
(SHA-256 `53f91a6ea21dd0a1ff450a2837b85d8d797076bf0161a3ac137294ff86d4a0a2`)
was extracted into a fresh drawer. The archive and per-file checksums
passed, including `Dolly.info`. On AmigaOS 3.2 the application opened
and the separate loader probe found all three compatible plugins in
that drawer. No physical media or writable filesystem test HDF was attached.
