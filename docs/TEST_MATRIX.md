# Dolly — staged testing matrix

Use the [filesystem qualification plan](FILESYSTEM_TEST_PLAN.md) for the
combined OFS/FFS, PFS and SFS test batch.

## Frozen APM/HFS candidate: final GUI size pass

- Same MC68000 Release configuration: 1,096,440 bytes at `d4463a5`
  and 1,094,564 bytes after the pass (1,876 bytes saved). The picker
  avoids measurements for controls absent from the current view, does
  not retain a redundant capacity string or unused message buffer, and
  formats the existing readout from verified geometry. The layout and
  selection rules are unchanged. Size optimization additionally covers
  one-shot Stop/Resume and window open/close helpers, not the live loop.
- The six plugin binaries and the compiled transfer, surface scan,
  driver query, HFS journal adapter, live progress, SHA-256 and DOLY
  codec objects match the preceding candidate byte for byte.
- WinUAE qualification is pending for this exact executable: Source and
  Destination pickers (Physical, Partition, Logical and File as
  applicable), the timed ShapeShifter DeviceDisk warning and late write,
  and Disk Vet repair, Undo and Finish after restart. Earlier runtime
  results do not qualify this executable; no physical-hardware result
  is claimed.

## Post-Alpha 11 GUI optimization (development, not release qualification)

- The ordinary MC68000 Release executable at `88fe941` is 1,007,860 bytes
  (SHA-256 `ffae349b7c7d2968a0595c439508c0e962488064cba8da485d526ee600ec6132`),
  compared with 1,065,680 bytes for the post-Warning-Review baseline
  `1ad817f`: **57,820 bytes smaller (5.4%)**. Size optimization applies to
  GUI setup, inspection and report export. The tested sector scan, transfer,
  device query, partition read and DOLY codec objects were byte-identical
  before and after the Release GUI flag change.
- A matched WinUAE / AmigaOS 3.1 test (Workbench 40.5, DOS 40.3, emulated
  68000, 8 MiB configured Fast RAM) compared the baseline to `bd2eae1`.
  With just Dolly's main window open, available Fast RAM was 7,393,024
  versus 7,486,704 bytes on two cold boots per build: **93,680 bytes
  (91.5 KiB) more available**. Available Chip RAM was 1,985,408 bytes in
  both cases. This measurement precedes the final log and catalogue changes.
- WinUAE / AmigaOS 3.1: source and destination partition pickers, Cancel,
  multipart Warning Review and exact RAW readback. The HFS Information
  view opened, closed and reopened without changes to the image. A separate
  run without `asl.library` retained manual file selection, with no Browse
  button. The native catalogue probe enumerated OFS/FFS, SFS and PFS,
  loaded and closed the FFS plugin, then released and rebuilt the catalogue.
- WinUAE / AmigaOS 3.2: both partition pickers and multipart RAW conversion;
  RDB and HFS Information; 16,384-sector Surface Scan and log export; native
  Disk Vet log to RAM: with the checksum error identified as `[ERR!]`.
  For OFS/FFS root-checksum repair, Cancel preserved the full disposable
  disk and created no backup. Confirmation produced a 1,536-byte sector
  backup and a disk byte-identical to the healthy reference. The shared
  report writer left a pre-existing `.part` file untouched and saved a
  complete report at a fresh name.
- Follow-up at `893b029`: Disk Vet logs grow in 16-row pages and
  selective SFS/PFS preview storage starts at eight rows. A native helper
  verified preservation of report rows, omitted-row counts and actual text
  wrapping at the unchanged 192-row cap. This does not qualify an entire
  PFS or SFS Unformat operation; a PFS fixture was auto-mounted before
  the preview and is not included as a successful run.
- RDB Recovery now retains PART candidates as discovered. For up to four
  candidates this avoids 51,408 bytes of the earlier reservation (not
  counting allocator overhead). The ordinary GUI declined and accepted
  the draft on the same disposable image in WinUAE / AmigaOS 3.2;
  saved logs confirmed both outcomes and the source SHA-256 stayed
  `ee399ab656dc57b41ef95e93081b19a67787c5964a3744175adf0058a855fbb0`.
  The native helper checked growth limits and forced allocator failure;
  no restore or on-disk write was part of this test.
- The ordinary executable at `893b029` is 1,007,572 bytes
  (SHA-256 `282ef27e014e12b7a0c9e663bd068b727e468738c19a0c6294b52913503a45e2`),
  still 58,108 bytes smaller than `1ad817f`.
- At `c73d3f7` the linker omits additional host- and QA-only entry
  points. Applying function sections to the entire executable instead
  made it larger and was rejected. WinUAE / AmigaOS 3.2 read an IFF DOLY
  multipart source and verified RAW → IFF DOLY → RAW byte for byte.
- At `291d753`, size optimization for main-window and Sheep Counter
  construction (not live redraw) brings the ordinary MC68000 binary to
  997,596 bytes (SHA-256
  `8667d7d85f0d9df2d32ae36b3b8afae29a8d825ccc1041792905d036a916216d`),
  **68,084 bytes smaller (6.4%)** than `1ad817f`. WinUAE / AmigaOS 3.1,
  on the 68000 profile, tested Zoom in both views (600×165 ↔ 560×165
  in the main window, 640×245 → 546×157 in Sheep Counter), Settings,
  completion summaries, and multipart copy to an exact 819,200-byte
  RAW image (SHA-256
  `760648167b6b1e84c7366031077e1927e38d322e48478f84cbf9910cec5abfeb`).
- Repeat GUI check with `291d753` (WinUAE 3.2): actual SFS/0 and PFS/3
  Unformat previews opened on disposable NoMount fixtures, with no reference
  image. PFS opened the separate file-selection view and returned on Abort;
  SFS returned on Cancel. Both complete HDFs were unchanged. This check
  stops before Apply and does not qualify the write or resume paths.
- WinUAE / AmigaOS 3.1, emulated 68000, 2 MiB Chip RAM: the guest confirmed
  zero Fast/slow expansion RAM. At idle with only the main window open, the
  same profile had 466,768 bytes of Chip RAM free at `1ad817f` versus
  574,880 bytes at `291d753` (+108,112 bytes). The optimized build opened
  Settings and both lists in HFS Information on a read-only FileDisk.
- At `fe79d2e`, Unformat outcomes use the common Warning Review.
  WinUAE 3.2 refused overlapping PFS evidence without writes. On a
  separate NoMount test copy, approving PFS in-place changed only
  LBAs 514 and 515 and produced SHA-256
  `2411809cc4afeaeededab6f25bf4768b9784b9f7da308cdd84774532080d9fff`,
  the same as the expected image carrying the same PART flags.
- At `4a28506`, RDB Recovery presents surviving PART rows in one
  read-only Warning Review. On WinUAE 3.2, accepting the first of
  two items then canceling discarded the whole draft; accepting both
  let Dolly create a read-only draft with proposed LBAs 0, 3 and 4.
  A conflicting PART fixture gave no approval action. Both source
  images remained byte-identical. Restore RDB was not changed.
  The ordinary executable is 996,236 bytes (SHA-256
  `86cd2204d3d27442e8171fc12f7075ddafa29a8f24352364165d12d33df91885`).
- At `29f083d`, the transfer workspace is allocated only for Copy and
  Restore, then released when its displayed result is cleared. On the
  same 68000 / 2 MiB Chip-only profile, idle Chip RAM increased from
  576,168 to 581,304 bytes. WinUAE 3.2 checked canceling Restore with
  zero changes, ADF-to-partition Restore and Copy between two emulated
  disks. Both successful outputs matched the full healthy image
  (`a8266b818e2995ae8b4fd562f7cef9e15cd474d05ca34663aea7f283ebc08933`);
  source and neighbor bytes were unchanged.
- At `a90b607`, the row and its mutable description use one allocation.
  An Amiga-native helper checked allocation counts, the 340-byte detail
  case, capacity limits and allocation failure. On WinUAE 3.2, two
  missing multipart inputs were located and the RAW output matched
  the reference. When a disposable output volume filled, the summary
  refused an existing restore-file name unchanged and saved a valid
  386-byte FORM DLRP under a new name. The input HDF stayed unchanged.
- At `dde4c85`, Warning Review lays out the selected text once and
  renders spans without copying fixed-width rows. A native helper
  matched 426 cases against the prior wrapper (including long paths,
  inline badges, narrow widths and blank lines) and rejected allocation
  failure. WinUAE 3.2 checked More, partial RDB approval then Cancel,
  complete read-only draft, conflict without approval, and multipart
  relinking. Source images remained unchanged and result RAW matched
  the reference. The ordinary executable is 996,744 bytes.
- At `bf8de79`, only one-shot transfer/image review and setup helpers
  use GCC size optimization. A same-profile AmigaOS 3.1 real-speed
  68000 survey of the 1,936-sector synthetic HDF took 29.578 s on
  `1ad817f` versus 29.466 s on this variant (median, three runs each).
  The full input image stayed unchanged. This benchmark does not
  measure all transfer or filesystem workloads.
- At `f9efec0`, a hidden Sheep Counter does not calculate the grid.
  WinUAE 3.1 completed RAW-to-IFF-to-RAW with the counter hidden,
  opened, zoomed (640×245 to 546×157), closed and reopened. The result
  matched the complete input (`ee399ab656dc57b41ef95e93081b19a67787c5964a3744175adf0058a855fbb0`).
  WinUAE 3.2 verified Cancel changed nothing, then ADF Restore and
  Create Image both matched the full 8 MiB disk
  (`a8266b818e2995ae8b4fd562f7cef9e15cd474d05ca34663aea7f283ebc08933`).
  The HFS QA build reproduced the previously verified resized
  partition (`acb604352331033a4ab8e3785344475e5542b4b60046a613ca5153c088faf8a1`);
  source, RDB and neighbor were unchanged. Ordinary executable
  988,184 bytes (SHA-256 `beb488beabefa3a1ea0950d3e3be4ae03c1e794736f0558613ed48649cb03aff`),
  77,496 bytes (7.27%) smaller than the `1ad817f` baseline.
- With the same `f9efec0` executable, the 68000 cold-boot measurement
  with 2 MiB Chip and no Fast or slow expansion RAM showed 589,264
  bytes free at idle, versus 466,760 bytes for `1ad817f`: +122,504
  bytes free, and the largest free block grew by 122,496 bytes.
- A separate QA-only binary simulated failure after committing the
  first 16,384 bytes of a 901,120-byte ADF Restore. A 402-byte FORM
  DLRP was saved and the ordinary `f9efec0` build resumed on cold boot.
  The final disk matched the healthy 8 MiB reference. One altered byte
  in an otherwise identical target made the ordinary build report
  Resume blocked; the entire altered disk SHA-256 stayed unchanged.
  The injected failure was not included in the ordinary build.
- At `4b218f7` the unused split diagnostics size experiment was
  retired. The ordinary executable and combined diagnostics.plugin
  remained byte-identical. An extracted ten-file QA package matched
  its release manifest. WinUAE 3.2 loaded the native filesystem
  modules; the grouped module passed the native Surface/Information
  regression and shared one 8,396-byte segment.
- At `d4f06eb`, Information keeps only the compact verified rows and
  releases the fixed-size HFS plugin result after scanning. A two-System
  HFS list uses 8,638 fewer bytes of retained view/row storage.
  In a matched 68000 cold-boot profile with the window open, available
  Chip RAM was 526,776 before vs 533,288 bytes after. Largest available
  block was 497,240 vs 488,944 bytes (do not infer less fragmentation).
  WinUAE 3.2 checked two RDB rows, re-open/zoom, empty HFS list, and
  in-place Bless on a disposable two-System image: Cancel made no
  change; approval changed one byte in the intended four-byte MDB
  field. Original HFS image and both RDB fixtures stayed unchanged.
  Ordinary executable: 988,252 bytes, SHA-256
  `af607e3fe31ffeb51c222f92cf01f5bb3ebb935c8c6456b5e2c5ad6b4f0de752`.
- In a second same-profile real-speed 68000 benchmark, RAW to IFF DOLY
  (source 991,232 bytes; Sheep Counter closed) took 43.692 s on
  `1ad817f` and 44.330 s on `ab521e6` (median of three each, +1.46%).
  All six 992,036-byte outputs matched
  `edcd3edadeb23623057f3e2e57d737de2eb71dc09596d05b82d7e9a52c7c164d`.
  Source image unchanged.
- AmigaOS 3.1 with Helvetica 11 in 640×256: HFS Information opened at
  606×245 and zoomed to 220×187 with both lists and bottom controls
  in bounds. Surviving PART Warning Review fit at 548×209; paging
  and Cancel worked. Only disposable profile preferences were used.
- After warm-up, 20 consecutive HFS Information open/close cycles
  under WinUAE AmigaOS 3.2 left exactly the same total free Chip and
  Fast RAM and the same largest free blocks as before the series.
  The source FileDisk remained byte-identical.
- Fresh host Debug build with AddressSanitizer and UndefinedBehaviorSanitizer:
  82/82 passed. LeakSanitizer was disabled in the sandbox. The separate
  native-only host dry run was 11/11. Neither run tested physical hardware.
- Host Release: 82/82 tests passed. Ordinary and HFS QA MC68000
  executables and the native plugin probe compiled. There was no physical
  hardware or AmigaOS 2.x execution in this pass.

## Alpha 10 Unformat development checks (not a release qualification)

| Path | Evidence so far | Not covered by these results |
| --- | --- | --- |
| OFS/FFS selection and rebuild to fresh HDF | WinUAE 3.1/3.2 cold readback of three selected files, including two distinct recovered directory versions; unselected file omitted and original images unchanged | Additional DOS/7→DOS/7 ASL Cancel and long-name exact readback on 3.2; DOS/1 output format audited on host |
| SFS/0, SFS/2 and PFS/3 with a trusted pre-format reference | Six WinUAE GUI restores, all resulting HDFs byte-identical to their trusted references; 40 SFS cold-read comparisons on 3.1/3.2 and a PFS/3 cold read on 3.2 | No reference-free reconstruction, no source writes |
| In-place transaction prototypes | Host simulations: selective DOS/1 apply/undo; exact-reference SFS/0, SFS/2 and PFS/3 apply/resume/undo; torn sectors refused | No native implementation of exclusive device access or test of direct writes |

See the [Alpha 10 release gate](DISK_VET_UNFORMAT_ALPHA10_GATE.md) for
specific remaining checks and the exact records. No AmigaOS 2.x or
physical Amiga testing is claimed.

## Alpha 9 qualification

- The MC68000 build and 54 host tests pass. Runtime coverage below is for
  the pre-version-bump build at bd73725; package smoke results are separate.
- Exact MC68000 ZIP: archive integrity and all file checksums passed. The
  extracted build reported Dolly 9.0, launched in WinUAE / AmigaOS 3.2 and
  completed a clean DOS/7 Disk Vet audit. The five plugin binaries match the
  preceding runtime qualification.
- WinUAE / AmigaOS 3.1: confirmed per-family isolation for missing OFS/FFS,
  SFS and PFS/3, plus native Intuition messages for an absent FFS module
  and an incompatible operation ABI. The compatible filesystem checks
  remained available.
- WinUAE / AmigaOS 3.2, DOS 47.30: GUI smoke of all five modules. Disk Vet
  passed on DOS/7 and healthy SFS/2 and detected a known PFS/3 count
  discrepancy. DOS/7 Undelete recovered 2,097,664 bytes, matching the test
  file. RDB Recovery prepared a read-only draft; no RDB was written.
  Surface Scan read 4,032 sectors without errors or retries, and Sheep
  Inventory read the same test disk's RDB.
- On disposable images in WinUAE / AmigaOS 3.2, SFS/0 repair-to-copy and
  offline in-place root repair each matched the healthy image byte for byte.
  Restore from a separate persisted journal after restarting WinUAE matched
  the complete damaged pre-image. PFS/3 free-count repair to a new image
  matched the healthy reference and passed repeat audit. Source images were
  unchanged. This is representative coverage, not a new complete repair matrix.
- AmigaOS 2.x and physical Amigas were not tested.

## Alpha 8 qualification

- Host Release: 52/52 PASS. MC68000 Dolly and all three filesystem plugins
  built successfully. Executable SHA-256:
  `0fe2bc9d23f731786304eebfc92ab5fdd8d893bcb0005aca54e42a4545de179c`.
- WinUAE, AmigaOS 3.1 and 3.2: representative OFS/FFS, SFS/0, SFS/2
  and PFS/3 Disk Vet repairs, cancellation, isolation and undo; see the
  [repair coverage and per-case evidence](DISK_VET_REPAIR_COVERAGE.md).
- Extracted package smoke test, WinUAE / AmigaOS 3.2 (DOS 47.30):
  Dolly launched without a DOLLY: assign and all three exact bundled
  modules loaded from PROGDIR:Plugins. ADF → FORM DOLY → ADF recovered
  all 901,120 bytes exactly. A DOS/5 cache repair to a new image changed
  only sector 868, matched the clean reference, and passed re-audit.
  Both source files remained byte-identical.
- The public ZIP updates package documentation but contains the same
  executable, helper tools, icon and three modules as the tested ZIP.
  The public archive and every extracted file were verified.
- No physical Amiga or AmigaOS 2.x runtime claim is made.

## Disk Vet repair-to-copy candidate

- Host Release passed 50/50, including checksum-plan acceptance and
  rejection on a clean source, cancellation, a second bitmap defect,
  and malformed root geometry. MC68000 build succeeded.
- WinUAE / AmigaOS 3.2 repair candidate SHA-256:
  `d2fb673d1072ef867e3288cee0aa77d48596ff99449f7b1b5bb86b040b711b50`.
  Repaired the second DOS/1 partition on a 1,892,352-byte disposable HDF.
  The original stayed byte-identical. Exactly one byte changed, within
  the checksum word at sector 2728; an independent recomputation matched
  the entire resulting image. A separate GUI audit of the published test
  copy completed 4/4 with no findings.
- Cancel in the save requester and in Warning produced no output. An
  existing image was not overwritten. Stop during a 24 MiB copy removed
  staging without leaving a final file or modifying the source.
- In-place repair, writes to devices, and physical hardware or OS 2.x
  qualification were not part of this test.

## Disk Vet direct-source audit (post-Alpha 7 candidate)

- Host Release passed 50/50; MC68000 build succeeded. WinUAE AmigaOS 3.2
  used binary SHA-256 `6490d600339c191f8cf11a4cc767da1172cf81e43c117dfb8ecab5c1c5192f30`.
- Audited a two-partition RDB via the physical device picker (`uaehf.device`
  unit 1), including selection of the first OFS/FFS partition; audited the
  second using the direct **Partition** endpoint and the first using its
  logical DOS device. All three audits completed through stage 4/4.
- The two DOS volumes were readable again after the audit. Exporting a
  direct-audit log to RAM: worked. The write-protected disk's contents
  remained byte-identical.
- Existing File mode still found the deliberately bad root-block checksum
  on the second partition of the companion image without modifying it.
  No physical-hardware or AmigaOS 2.x execution is claimed.

## File-to-File image conversion (post-Alpha 7 candidate)

- Host Release: 50 tests, including the single-file size boundary and IFF
  container overhead. MC68000 candidate from `5fad971` (SHA-256
  `eb1d00b5a9a805f79e2834dcfbebcbb7a8ed663beb40c7088f0918c4d330213c`).
- WinUAE / AmigaOS 3.1 and 3.2: flat `.dly` → IFF DOLY `.raw` → flat
  `.hdf`. The 901,120-byte result and the unchanged source matched
  byte-for-byte; detection followed contents rather than extensions.
- WinUAE / AmigaOS 3.1: three compressed IFF DOLY parts decoded to the
  same flat image. Malformed containers were refused rather than treated
  as flat files. An expanded size of at least 2 GiB and an existing
  destination were rejected without leaving staged output. Replacing
  the source after selecting it with a file in the same encoding as
  the target was also rejected before staging.
- Stop followed by Abort during a 10 MiB conversion removed the staging
  directory without publishing a destination or changing the source.
  The oversized case uses a synthetic manifest, not a 2 GiB write.
- WinUAE / AmigaOS 3.2 transfer regression on the same candidate: Create
  Image (RAW), Restore Image to a disposable IDE unit, and sector-to-sector
  Copy from IDE to a disposable UAE unit. Each result matched all 4,194,304
  source bytes; the read-only source was unchanged.
- Not run on physical Amiga hardware or AmigaOS 2.x.

## Alpha 7 qualification

These are targeted checks, not certification for all filesystems,
displays or drivers.

- Host Release passed 49/49 after the version bump. The MC68000 Release
  executable and all three filesystem plugins built successfully. The
  executable identifies itself as `Dolly 7.0` in AmigaDOS and
  `Dolly Alpha 7` in the GUI.
- The exact Alpha 7 executable (SHA-256
  `8f3214f1343faf6788b4795af1dd15fa79925bcd79827f85fa0d5d7bb683bc11`)
  launched on WinUAE / AmigaOS 3.1 and completed Disk Vet on a disposable
  DOS/5 HDF. Save log was enabled and the source SHA-256 remained
  `5148124ca1efd55be228bfc601adacc46e8a4d9b970b4460436a8e28331c4f2d`.
- On WinUAE / AmigaOS 3.2 (Workbench 47.33, DOS 47.30), the same binary
  scanned 1,936 sectors. The Surviving PART review had a right-side
  scrollbar and zoomed from 608×154 to 640×244. **Do not use** reported
  `PART not used; no draft`; the completed bar showed a centered 100%
  and Save log was enabled. The source HDF SHA-256 stayed
  `ee399ab656dc57b41ef95e93081b19a67787c5964a3744175adf0058a855fbb0`.
- In WinUAE / AmigaOS 3.1, the pre-bump build showed centered live captions
  over the fill in the main window (34%), Sheep Counter (99%) and RDB
  Recovery (47%). Create Image produced all 4,128,768 guest-visible bytes
  identically (SHA-256
  `7d0c8370ef15165fb75fa7f68ca68a67e2102b4485b44545244b2917b85dc329`).
  The read-only RDB survey did not change its disposable source HDF.
  Undelete returned from **Hide** via **Details** and zoomed from
  600×220 to 516×165. Its file-selection view showed a dimmed, centered
  0%, and its active scan showed a centered 4/5 stage count. That build
  recovered the 2,097,664-byte `long-ffs.bin` from DOS/5 to RAM: byte for
  byte (SHA-256
  `8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7`);
  the source SHA-256 remained `5148124ca1efd55be228bfc601adacc46e8a4d9b970b4460436a8e28331c4f2d`.
- Earlier Surviving PART list checks are described in the
  [post-release AmigaOS 3.1 qualification](#post-release-amigaos-31-qualification).
  Screenshots and observed states show layout and operation results;
  they do not prove the absence of brief rendering artifacts.
- No new execution on AmigaOS 2.x or real Amiga hardware; the direct
  fallback for old graphics libraries is not runtime-qualified here.

## Alpha 6 qualification

- Host Release: 49/49 tests passed with the final requester changes.
- MC68000 cross-build: Dolly and the OFS/FFS, PFS and SFS modules built.
- WinUAE / AmigaOS 3.2: the release executable recovered a 2,097,664-byte
  file from a disposable DOS/5 HDF. The recovered file matched the expected
  SHA-256 (`8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7`);
  the source HDF SHA-256 was unchanged.
- The release executable's FFS consent and result used native Intuition
  requesters centered on the Undelete window; the result showed a plain
  target and one OK button. Canceling consent and canceling the ASL directory
  requester both preserved the selected file. An earlier Alpha 6 candidate
  recovered a long-name file of the same size from DOS/7 byte-for-byte, left
  its HDF unchanged, and rejected a destination on the source volume.
- Settings → GUI: the default checkbox was on; saving it off wrote version
  10 and it remained off after restarting Dolly. The same FFS consent
  requester opened at the native origin with the option off and centered
  on the parent with it on. A version 9 file triggered the incompatible-
  version warning, restored the enabled default and was unchanged on disk.
- No new execution on AmigaOS 2.x or real Amiga hardware; this is targeted
  emulator coverage, not certification for all filesystems and drivers.

## Post-release AmigaOS 3.1 qualification

- Released Alpha 6 (`ca25810`): WinUAE / Workbench 40.5 / DOS 40.3
  recovered a 2,097,664-byte DOS/5 file byte-for-byte; the source was
  unchanged. A separate disposable 5 MiB RDB HDF was unchanged after
  canceling the timed write warning. A confirmed retry wrote and verified
  exactly LBAs 0, 3 and 4, with valid RDSK/PART checksums and chain. The
  DH0 (32–159) and DH1 (160–287) partition payloads were unchanged. The
  separate recovery copy is 16,896 bytes. Physical-device/mounted rejection
  was not rerun as part of this file-based test.
- Surviving PART ListView candidate: MC68000 GUI build and Host Release
  49/49. WinUAE 3.1 zoomed the review between 608×154 and 640×245 with
  the question, no-write notice and actions visible. Accept retained the
  read-only draft; reject discarded it; the DOS/7 HDF was byte-identical.
  The new list is not part of the released Alpha 6 executable.

## Alpha 5 package check

The MC68000 release build from `daaa782` reports `Dolly 5.0` in
AmigaDOS and `Dolly Alpha 5` in the GUI. Host Release passed 47/47.
The ZIP's manifest was verified after extraction into a fresh WinUAE
AmigaOS 3.2 QA drawer. RDB Recovery accepted two surviving PART
descriptors on a disposable HDF and exported 8192 bytes identical to
the prior qualification fixture; the source HDF SHA-256 was unchanged.
This exact package check did not repeat write/rollback or AmigaOS 3.1
qualification; those results below refer to the prior code revision.

`Dolly-Alpha5-m68k.zip` SHA-256:
`0899cf87b4308e09d58a1fd0a1fb971e113932cb20def25425e4e4a0711a2687`.

## Current candidate: Disk Vet, RDB Recovery and Undelete

Evidence snapshot: 2026-12-05, code revision `3153985`. The QA ZIP
`Dolly-Recovery-QA-3153985-m68k.zip` contains the exact tested native
executable, Dolly.info and three optional plugins. Its SHA-256 is
`e2333c31ddc32657d2b98dd76d5d9004455a058286938700702256c494b945e4`.
This is not a tagged release. Earlier results are kept below and are not
automatically evidence for a new build.

| Area | Verified on this candidate | Limits |
| --- | --- | --- |
| Host and package | 47/47 host Debug and Release CTest; MC68000 GUI and plugin builds; ZIP manifest verified after extraction. | Host checks and package contents do not prove native plugin-dependent writes. |
| Disk Vet | On WinUAE 3.2 the extracted ZIP reproduced a DOS/5 cache-entry mismatch, exported a log, and left the ADF unchanged. | Broader DOS/4–7, Stop and long-name checks are historical evidence. |
| Undelete | WinUAE 3.2, extracted ZIP: the target requester Cancel retained selection. A second attempt recovered only the selected 2,200-byte OFS file in its original path; data and source checksums matched. | Small OFS files with intact inline data references only. FFS is evidence, not export. |
| RDB Recovery, image | WinUAE 3.2, extracted ZIP: exported 8,192 metadata bytes, wrote only LBAs 0, 3 and 4, and restored the scanned HDF byte-for-byte. A second HDF was untouched. | 512-byte sectors, below 2 GiB, exclusive file handle required for writes. |
| RDB Recovery, disk | Same executable, WinUAE 3.1 and 3.2, disposable IDE HDFs exposed as ROM `scsi.device`. Write and restore were verified byte-for-byte. 3.2 rejected a same-capacity nonmatching disk; 3.1 refused a registered unit and refused again when its scanned volume was mounted during Warning. | No real controller test. Fixed 512-byte units below 4 GiB only and only while offline. |
| Large HDF and OS 2.x | Earlier, the mapped-folder handler supported an 8,390,448-sector survey beyond 4 GiB. Separate static 2.x reviews are recorded below. | Do not advertise newly qualified large-HDF support for this build or certify runtime on 2.x. |

**Before tagging:** give the release binary its final version, rebuild,
and verify the final ZIP. Run targeted launch and recovery smoke checks
on that ZIP. The wording review is deferred and does not block this draft.

### Raw read Inhibit lifecycle

The MC68000 build compiled. Host Release CTest passed 46/46, including
mocked Inhibit refusal, rollback after partial acquisition, a handler
that reports success without going offline, mount changes during a
read, release failure, and preserving an already offline registration.

On WinUAE / AmigaOS 3.1, a mounted OFS logical source on a disposable
32 MiB read-only HDF disappeared from AmigaDOS's mounted-volume list
during Surface Scan preparation and while scanning. The separate
Workbench volume stayed mounted. The source returned after cancelling
warning review, after Stop / Abort at 7,008 sectors, and after normal
completion of an 8,192-sector range with no read errors or retries.
The source HDF SHA-256 remained unchanged. This check did not qualify
raw destination writes or test AmigaOS 2.x.

In a separate WinUAE AmigaOS 3.1 whole-disk sector copy, the mounted OFS
source was a read-only 65,520-sector UAE HDF and the destination was an
unmounted disposable UAE-IDE HDF. Cancelling Warning Review restored the
source mount and left SHA-256 unchanged on both images. On the full run
the source stayed inhibited through the completion review and returned
when it closed. Dolly reported 65,520 of 65,520 sectors copied. The host
compared 33,546,240 bytes directly: the entire destination was identical
to the source, which retained its original SHA-256. Dolly's optional
per-batch Verify writes was off; the byte comparison was independent.

The internal ZIP built from `c8f3548` was verified by SHA-256 after
extraction. It includes the MC68000 GUI, the three newly built filesystem
modules and the existing icon. It opened from that exact ZIP in WinUAE on
AmigaOS 3.1 and 3.2. On each, Disk Vet audited the same synthetic DOS/7 ADF,
reported no issues in the checks it performed, and saved its log to RAM:.
The fixture SHA-256 stayed unchanged. This is not a public release or a
new runtime test on 2.x.

### Create Image from a mounted source

On AmigaOS 3.2, the extracted `c8f3548` QA ZIP imaged a mounted logical
OFS volume from a read-only 4 MiB HDF. During Warning Review the source
was inhibited and the Workbench volume remained mounted. Cancelling
restored access and left no output. The accepted run wrote all
8,192 sectors to a RAW file on RAM:. The source was mounted again by
the completion summary. A host comparison confirmed all 4,194,304
bytes matched the source, which retained its original SHA-256.
This run did not test IFF DOLY creation.

### Restore Image to a larger physical destination

On AmigaOS 3.2, the same extracted `c8f3548` QA package restored that
4 MiB RAW file to a separate disposable 5 MiB WinUAE IDE HDF
(`scsi.device`, unit 0). Warning Review identified the 1 MiB size
difference and the write range (8,192 sectors from LBA 0). Cancelling
returned to the main window at 0%; the sentinel sectors at LBA 0
and at the start of the unused tail were unchanged when read back.

On the accepted run, **Verify writes by reading sectors back** verified
all 4,194,304 bytes. A separate raw read of the entire 5 MiB target
matched the input file byte for byte over the restored range and the
original destination fixture byte for byte over the remaining 1 MiB.
The RAW source retained its original SHA-256, and Workbench remained
accessible at completion. This test did not mount the restored layout
or exercise IFF DOLY restoration.

### IFF DOLY create and restore round trip

On AmigaOS 3.2, the extracted `c8f3548` QA package used **Create Image**
to save a mounted, read-only 4 MiB OFS HDF as uncompressed IFF DOLY.
The source volume was unavailable during Warning Review and mounted
again by completion. Workbench remained accessible. An independent host
parser confirmed the FORM length, all 256 chunk CRCs, contiguous sector
coverage, and exact agreement between the chunk payloads and the source.
The output was 4,200,508 bytes; no partial file remained.

**Restore Image** detected the same file as IFF DOLY and restored it
to a separate synthetic 5 MiB IDE HDF (`scsi.device`, unit 0).
Dolly's read-back verification covered 4,194,304 bytes. A separate raw
read over the entire 5 MiB destination matched the source over all
8,192 restored sectors and the original fixture over the untouched
1 MiB tail. The IFF container and source HDF retained their SHA-256
hashes. This run did not exercise compression or mount the restored layout.

### IFF DOLY Fast (PackBits) round trip

On the same AmigaOS 3.2 profile and package, **Fast** (PackBits) created
a 78,326-byte IFF DOLY from the same mostly empty 4 MiB OFS source.
An independent decoder verified all 256 blocks were PackBits, their
decoded data matched the source, their CRCs matched, and their sector
ranges were contiguous. **Restore Image** with write read-back enabled
restored all 8,192 sectors to a fresh synthetic 5 MiB IDE HDF.
A separate raw read confirmed that the restored 4 MiB matched the source
byte for byte and that the remaining 1 MiB matched the original target.
The source HDF and compressed container retained their SHA-256 hashes.
This run did not exercise Compact (LZSS) or incompressible data.

### IFF DOLY Compact, checksum rejection and multipart restore

These three GUI checks used the extracted `c8f3548` package on AmigaOS
3.2 and a disposable 5 MiB WinUAE IDE HDF (`scsi.device`, unit 0).

- **Compact:** A 4 MiB read-only OFS test image contained long runs,
  a repeated byte sequence and a pseudorandom block. The 92,826-byte
  container contained 253 PackBits, two LZSS and one uncompressed chunk.
  A separate decoder checked the CRC and every decoded byte in each of
  the 256 chunks. Restore read back all 8,192 written sectors. An
  independent full-target read matched the source over the restored
  4 MiB and the original target over the remaining 1 MiB. Source and
  container hashes stayed unchanged.
- **Bad checksum:** A two-chunk file had a valid first chunk different
  from the destination and an incorrect CRC in the second chunk.
  Validation stopped after the first 16,384 bytes. The GUI reported
  failure and zero sectors written; a full read of the target confirmed
  it was byte-identical to its prior state.
- **Multipart:** The GUI opened the first member of a synthetic numbered
  three-part MSET v2 set and restored 96 distinct test sectors across
  both boundaries. A full destination read matched the expected
  49,152-byte payload and confirmed that the rest of the target was
  unchanged. All member hashes stayed unchanged. This check covered
  restoration, not native creation of a multi-gigabyte set.

### Create Image source Inhibit after Stop and disk-full error

On AmigaOS 3.2, the extracted `c8f3548` package created RAW from a
mounted, read-only 4 MiB test volume. `Info` showed the source
unavailable during warning review and active writing while Workbench
remained mounted. **Stop → Abort** ended the transfer after 3,776 of
8,192 sectors (1,933,312 staged bytes observed from the host). At the
summary, the source was mounted and could be listed again; no final
image or staging drawer remained.

A separate run targeted a disposable 1 MiB FFS volume. After accepting
the insufficient-space warning it failed at 1,984 of 8,192 sectors,
with the test destination reporting 100% used. Dolly held the source
inhibit while asking whether to save an Operation Restore File.
After declining, the failure summary reported a write error, the source
was mounted and could be listed, and the destination directory was
empty with its original free space restored. Both runs left the
source HDF SHA-256 unchanged. This check covers the Create Image
source guard, not the guard of a mounted raw-write destination.

### Restore Stop with a mounted raw-write destination

On AmigaOS 3.2 the extracted `c8f3548` package restored a synthetic
4 MiB RAW file to a mounted OFS test HDF at `uaehf.device`, unit 1.
Warning Review identified the affected mounted volume. Workbench and
the input file remained available; the destination volume was removed
from the mounted-device list before the copy. A direct sector read
confirmed the first test marker had been written before **Stop → Abort**.

Dolly reported 192 of 8,192 sectors written and verified (98,304 bytes),
warned that the destination could be partially overwritten, and showed
`Stopped. Target partly written. Reboot to remount.` The target remained
unmounted after dismissing the summary. Independent full-device read-back
matched the expected written prefix and original remainder, and the RAW
input hash was unchanged. Restarting only the isolated WinUAE session
remounted this synthetic target, whose filesystem metadata was unchanged
by construction. This does not imply that arbitrary partially overwritten
volumes can be mounted safely after reboot.

### Smart Copy write smoke with the three candidate plugins

On WinUAE / AmigaOS 3.2, the extracted `c8f3548` package ran Smart
Copy between matching, non-automount RDB partitions on separate
disposable HDFs. The source disks were attached read-only. The target
started with a sentinel pattern filling every partition. The checks
used FFS DOS/1, PFS/3 with a compact allocation map, and SFS/2 v4 with
a clean transaction marker.

| Filesystem | Independent result |
| --- | --- |
| FFS DOS/1 | Seven reserved or allocated sectors written, 2,041 skipped; extracted the copied payload with xdftool and compared it with the original file. |
| PFS/3 | All 11 expected reserved or allocated sectors, including the data marker, matched the source; 13 skipped sectors kept their sentinel. |
| SFS/2 | All eight expected allocated sectors in six ranges, including the data marker, matched the source; 13 skipped sectors kept their sentinel. As a negative control, an invalid start-root checksum was rejected before writing and the entire destination was unchanged. |

For each accepted transfer, an independent full-disk raw read verified
all written bytes and no changes outside the selected extent. Both
source HDF hashes and the target RDB stayed unchanged. **Keep** preserved
the original labels. These were plugin-dependent write checks using
small synthetic fixtures; PFS/3 and SFS/2 were not mounted, and this
does not repeat the Alpha 4 resize or real-handler qualification.

### Candidate Disk Vet, RDB Recovery and Undelete regression

The exact extracted `c8f3548` QA package ran these WinUAE / AmigaOS
3.2 GUI checks. Host SHA-256 confirmed that all four source images
retained their original contents.

- **Disk Vet:** On a DOS/5 ADF with a stale directory cache, the audit
  reported a cache-entry mismatch and saved the log to RAM:. Attempting
  to save on the volume holding the input was refused. On a larger
  synthetic DOS/7 HDF, **Stop** ended the scan at 54 sectors as it was
  checking directory links and long names. The stopped scan still allowed
  **Save log**, and the exported log correctly identified itself as
  partial and gave the same sector count.
- **RDB Recovery:** The same 1,936-sector HDF was surveyed twice.
  **Do not use** produced no draft. **Use in draft** proposed RDSK at
  LBA 0 and a PART at LBA 2, both explicitly marked as not written.
- **Undelete:** The OFS fixture offered two deleted files. Cancelling
  the target requester left the selection view pixel-identical. On
  retry, only the selected `Archive/Letters/deleted-letter.bin` was
  recovered to a RAM directory. All 2,200 bytes matched the independent
  expected SHA-256 and the original directory path was preserved.

This completes the focused recovery smoke check on this package, not
general recovery qualification, AmigaOS 2.x execution or publication.

## Internal MC68000 ZIP smoke: `ffb0a17`

The private QA ZIP was built from the full verified tree at
[`ffb0a17`](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/commit/ffb0a17413a4dce4519f1d7feb6e793c41bf51c2).
It contains the MC68000 GUI, matching OFS/FFS, PFS and SFS modules, and
the existing `Dolly.info`. Host Release passed 45/45 CTest cases.
The ZIP and every listed file were verified by SHA-256 after extraction.
ZIP SHA-256: `fd4722eb08daae63ed252d70dca398b65cf4e70bc488bace56c2843f985ee1a2`.

Dolly opened from this exact extracted ZIP in WinUAE on AmigaOS 3.1 and
3.2. The 1,936-sector synthetic HDF reached the surviving-PART warning.
On 3.1, **Do not use** left no draft. On 3.2, **Use in draft** proposed
RDSK LBA 0 and a new PART at LBA 2 without writing. Both logs saved to
RAM:, and both source images retained their original SHA-256.
On both AmigaOS 3.1 and 3.2, **Project → About** listed
`ffs.plugin` (revision 6), `pfs.plugin` (5) and `sfs.plugin` (6) from
`PROGDIR:Plugins`. All three were catalogued, not loaded at idle.
The byte-identical Dolly executable in a separate drawer with no plugins
also opened on both systems. With no compatible modules detected, Disk Vet
completed the DOS/7 HDF metadata audit; the fixture SHA-256 stayed unchanged.
This checks discovery and operation of the tested read-only core path without
modules, not the execution of plugin-dependent copy or resize paths.

Using the same ZIP, WinUAE Surface Scan completed 8,192 sectors on
AmigaOS 3.1 (LBA 0–8191) and 65,536 sectors on 3.2 (LBA 0–65535), with
zero retries or read errors on both. The 32 MiB fixture was attached
read-only and its SHA-256 stayed unchanged. **Show Log** opened the result
from Sheep Counter. Both windows resized 600×190 → 455×132 → 538×172;
the row stayed visible and clicking it copied `No retry or read error events.`
to the guest clipboard. The text was pasted into a test Shell without
executing it or sharing the Windows clipboard. Multi-entry scrolling was
covered by the separate native harness, not by these clean scans.

The same ZIP was also checked in AmigaOS 3.2 using the WinUAE mapped-folder
file handler. RDB Recovery surveyed all 8,390,448 sectors of the synthetic
4,295,909,376-byte HDF and identified DOS/7 at LBA 8,388,688, past 4 GiB.
Declining the surviving PART left no draft. Disk Vet audited the DOS/7
partition metadata (16 sectors read, no issues in the checks performed).
On the copy truncated by one byte, RDB Recovery reported an incomplete
survey without a draft and Disk Vet reported an incomplete audit because
the RDB points beyond the image. Both fixture SHA-256 values were checked
before and after and were unchanged. This check covers the WinUAE mapped-folder
handler; it does not qualify support on other AmigaOS file handlers.

On AmigaOS 3.1 and 3.2 the same extracted ZIP found two small deleted OFS
files in a synthetic ADF. Cancelling the target-directory requester with
two and with one file selected left both lists and the selection count
unchanged (pixel comparison). After moving an entry back to **Items found**,
3.1 recovered only `Gone/deleted-photo.bin` and 3.2 only
`Archive/Letters/deleted-letter.bin`, each to a separate RAM directory.
Each returned all 2,200 bytes matching the expected SHA-256, with the
original path preserved and no unselected file in the output.
Both source ADF copies retained their pre-test SHA-256.

On AmigaOS 3.1 the same ZIP also refused an existing destination drawer
on the volume containing the source ADF. The warning returned to the
unchanged selection and the refused drawer stayed empty. With a separate
RAM destination that already contained
`Dolly-Undelete-0000/Archive/Letters/deleted-letter.bin`, Undelete created
`Dolly-Undelete-0001`. The original destination file matched its pre-test
contents byte for byte, the new file matched all 2,200 expected bytes,
and the source ADF SHA-256 stayed unchanged.

The wording review is pending. No new AmigaOS 2.x execution or public
release was performed.

## Restore Image development verification

| Scenario | Result |
| --- | --- |
| Published IFF DOLY test binary | The downloaded MC68000 file matched the compiled executable by SHA-256 and opened its main window through `WBStartup` on FS-UAE / A600 / AmigaOS 2.05. Manual ASL selection, Warning Review and Pause/Stop interaction in WinUAE remain to be checked. [Test build](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/iff-doly-restore-test-20261120) |
| Physical-device Restore Image | The maintainer reported completion without an error. Contents of that destination have not yet been compared with the source. |
| IFF DOLY → emulated IDE disk | FS-UAE 3.1.66, A600, Kickstart and Workbench 2.05. A native test harness invoked the normal transfer and warning actions on a disposable 4 MiB HDF with write read-back enabled. All 131,072 decoded PackBits bytes matched the source, and the entire tail, including its sentinel, remained unchanged. |
| Writer-generated IFF DOLY v1 and v2 Compact | Two additional A600 / AmigaOS 2.05 FS-UAE sessions restored writer-generated images to separate 4 MiB IDE HDFs with write read-back enabled. The v1 image contained eight raw chunks. The Compact image contained seven LZSS chunks and one raw fallback chunk. Each restored all 131,072 decoded bytes correctly and preserved the entire destination tail. The subsequent corrupt-image attempt in each session wrote zero bytes. |
| Corrupt IFF DOLY | A separate emulator session rejected a CRC error in the middle of the same-sized image. The transfer reported zero bytes written, and the entire target matched its pre-test copy. |
| Reopen in the same session | FS-UAE 3.1.66 reproduced corrupt INQUIRY and READ CAPACITY responses after a multi-sector transfer, including with cycle-exact enabled. With the ROM V37 retry, both queries reported 8,064 sectors. The second transfer rejected the corrupt image before writing. A host comparison confirmed the entire HDF still matched the previously restored prefix and untouched tail. |

The harness acknowledged warning actions programmatically. These runs establish
native disk I/O and byte integrity for the tested virtual media.

## Alpha 3.3 verification

| Scope | Result |
| --- | --- |
| Host | 36/36 CTest cases passed. Restore coverage includes matching sizes, both directions of size mismatch, bounded writes, RDB diagnostics, and rejection of encoded IFF DOLY input. |
| Build | The GadTools executable cross-compiled for MC68000 with GCC 10 and the AmigaOS toolchain. |
| Native runtime | Verify aligned writes and cancellation on disposable media, both Restore size warnings, and Inhibit/unmount behavior for affected AmigaDOS devices, including a booted volume. WinUAE confirmation for Alpha 3.3 is pending. |

## Alpha 3 verification

| Scope | Observed result | Remaining coverage |
| --- | --- | --- |
| Host CTest | 36 tests, including native Exec mocks, image/target assessment, Restore batch transfer, DLRP serialization and LBA/CHS parsing. | Real-driver behavior. |
| Native build | MC68000 GUI, write adapter and Restore source targets cross-compiled. | Runtime checks of the new scan dialog, Pause/Resume, the Restore timer and checkpoint save. |
| Disk-unit enumeration | User confirmed that the disk-units test build reports the correct units and Query results for scsi.device Unit 0 with a valid RDB and two FFS partitions, and uaehf.device Units 0 and 1 with no RDB. | Additional controller and media configurations. |

### Main-window test build

- MC68000 cross-build and 36/36 host CTest cases passed.
- The maintainer confirmed that an older preferences file triggers the
  version warning and loads defaults.
- Pending on AmigaOS: check the idle and active progress states, Pause/Resume,
  Details opening Sheep Counter, horizontal resizing on 640×256 Topaz 8 and
  a proportional font, and applying a font choice without restarting.
- [Download the test executable](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/main-window-test-20261119).

### Alpha 3.1 warning review and resize

- MC68000 cross-build passed. Host CTest passed 36/36.
- Pending on AmigaOS are warning order, navigation and Cancel, failed
  unmount handling, and source inhibition cleanup. Also verify resizing
  in both directions at 640×256 with Topaz 8 and a proportional font.

### Sector copy and RAW/HDF Restore

- Host coverage includes bounded batches, flush/readback failure, refusal
  of missing NSD flush support, and rejection of renamed IFF DOLY images. A detected MBR/PC signature is advisory for whole-device RAW transfers.
- Pending native runtime checks on disposable media: copy and restore byte
  comparison, offline/busy rejection, Stop, optional verify and DLRP capture
  after a forced failure.

### 512 MiB RDB image on emulated IDE

The supplied HDF contains 1,048,576 sectors of 512 bytes and two valid
PART blocks. UDH0 spans LBA 4032–526175 and UDH1 spans LBA
526176–1048319. In FS-UAE 3.1.66 on A600 with the supplied Kickstart
37.350, the emulator logged translated IDE CHS of 917/9/127. The native
probe saw TD_GETGEOMETRY fail, then received last LBA 1,048,130 from
READ CAPACITY(10), yielding exactly 917 × 9 × 127 = 1,048,131 sectors.

A regression check of the native parser against the supplied RDB
reads both entries with either capacity and flags only UDH1 when
using the reported IDE limit. It also rejects a corrupted checksum.
The image was attached read-only.

## Historical emulator verification through Alpha 2

| Scope | Observed result | Remaining coverage |
| --- | --- | --- |
| Host CTest | 32/32 passed | GitHub Actions is tracked separately. |
| Native build | MC68000 `dolly-two-window-demo` compiled with the m68k toolchain. | Physical Amiga certification. |
| Information | FS-UAE A600 / AmigaOS 2.05 exercised RDB/MBR detail views and clipboard. | Real controllers and broader disk layouts. |
| Surface Scan | Whole-unit and partition checks, a 5 GiB image with distinct test data across 4 GiB, retry/error injection, LBA/CHS log export and Sheep Counter resize. | Interactive ASL selection for log export, all-media coverage and intermittent READ CAPACITY(10) sentinel on reopen. |
| Create Image | FS-UAE wrote a 6,193,152-byte partition HDF to RAM: and matched the source byte for byte. DLY v1 for that extent passed independent CRC32 verification for 378 data chunks. | Interactive ASL selection, output to a separate physical unit and ADF creation. |
| DLY v2 | Both modes decoded byte for byte with independent CRC verification on a 192-sector mixed fixture. Cycle-exact A600: Fast 66,276 bytes in 7.40 s, Compact 38,164 bytes in 9.56 s, raw DLY reference 98,508 bytes. | Larger media and additional profiles. |

The sections below retain historical plans and results.


Created after acceptance of M1.19 on MC68000 / Kickstart 2.04 /
Workbench 640x256. **Planning document only:** listing a test does not
mean it was run. User deferred RTG tests and memory profiling until
later. Keep the accepted 640x256 native GUI as the reference.

## Recording results

For each test write: ID, branch + commit, exact WinUAE configuration,
date, steps, expected and actual behavior, result
(PASS/FAIL/BLOCKED/NOT RUN) and screenshot or console evidence if failed.
Retest changed and adjacent behaviors with each GUI milestone.

## A. Immediate 640x256 regression tests (priority: now)

| ID | Scenario | Expected result | Current evidence |
|---|---|---|---|
| GUI-01 | Launch and exit | Main window only at startup; clean exit, no #8000000B | User confirmed M1.18/M1.19 |
| GUI-02 | Operation selection | Description changes; destination enabled only for Copy/Restore/Create image | User accepted baseline |
| GUI-03 | Physical device | Two touching equal-width lists, parent-child gating | User accepted baseline |
| GUI-04 | Partition | Three touching equal-width lists, device -> unit -> partition | User accepted baseline |
| GUI-05 | Logical device | Single full-width list and selection | User accepted baseline |
| GUI-06 | File Source | ASL accepts full and current-directory filenames; path displayed; metadata size or unavailable | User accepted baseline |
| GUI-07 | File Destination | RAW/HDF/ADF/IFF DOLY Cycle, independent pending file and explicit Use selection | User accepted baseline |
| GUI-08 | Cancel/rollback | ASL Cancel leaves previous selection; chooser Cancel does not commit | Additional explicit regression planned |
| GUI-09 | Toggle type repeatedly | No leftover LISTVIEW pixels, labels or overlapping gadgets | User confirmed earlier fix |
| GUI-10 | Resize Source horizontally/vertically | Gadget widths and list heights follow window; no old-size flashes | User accepted M1.19 at 640x256 |
| GUI-11 | Resize Destination horizontally/vertically | Same behavior as Source, independent selection | User accepted M1.19 at 640x256 |
| GUI-12 | Resize with selection in progress | Selected entries and enabled states remain; no accidental commit | Explicit regression planned |
| GUI-13 | **NEW: pending-selection inset** in Physical | Inset panel below list, above Use selection; device then unit text updates | **NOT RUN** |
| GUI-14 | **NEW: pending-selection inset** in Partition | Inset shows device / unit / partition; panel never overlaps list or buttons | **NOT RUN** |
| GUI-15 | **NEW: pending-selection inset** in Logical | Inset shows selected mounted device | **NOT RUN** |
| GUI-16 | **NEW: pending-selection inset resize** | Panel follows window width and stays above buttons on vertical resize | **NOT RUN** |
| GUI-17 | File mode regression after new inset | Existing File path/metadata/format unchanged; no duplicate inset | **NOT RUN** |
| GUI-18 | Main window resize | Horizontal only; Blocks does not touch Start; recessed Status remains bottom | User accepted earlier milestone |
| GUI-19 | Sheep Counter lifecycle | Closed while idle, available while running, Hide never cancels; progress resumes | Prior GUI and CTest coverage |
| GUI-20 | Source/target conflict | Same file/unit/overlapping partition rejected before Start | Existing CTest coverage + future GUI check |
| GUI-21 | Create image / Restore | Create image destination File; Restore source File; no actual file writer in demo | Existing model + prior GUI |

The **first next test** should be GUI-13..17 on the current WinUAE
reference setup, alongside GUI-03..11 regression. Do not record a PASS
until results are observed.

## A.1 Picker commit and double-click regression (next 640x256 run)

| ID | Input | Expected |
|---|---|---|
| GUI-22 | Physical device: Device 0, Unit 0, Use selection | Main Source/Destination shows whole unit; chooser closes; Start gated correctly |
| GUI-23 | Partition: Device 0, Unit 0, Partition 1, Use selection | Main label includes partition index; chooser closes |
| GUI-24 | Logical device: volume 0, Use selection | Main label shows chosen mounted volume |
| GUI-25 | Physical: double-click selected Unit | Equivalent to Use selection, commits once |
| GUI-26 | Logical: double-click selected Volume | Equivalent to Use selection, commits once |
| GUI-27 | Partition: double-click partition only | Equivalent to Use selection; parent Device/Unit double-clicks do not commit |
| GUI-28 | Fast clicks on different Unit/Volume rows | Never commit when rows differ |
| GUI-29 | Resize/switch type between clicks | Double-click timer invalidated, no accidental commit |
| GUI-30 | File picker ASL and Use selection | File remains explicit-confirm only, no regression |
| GUI-31 | Cancel after partial hierarchy | Previous selection in main window unchanged |
| GUI-32 | Source and Destination for Copy | Both independently commit; target conflicts still refused |

This test group was added after user reported that Physical and
Partition selections did not appear in the main window. The picker
now registers complete LISTVIEWIDCMP, CYCLEIDCMP and BUTTONIDCMP
event masks and routes button/double-click through one commit function.
**Pending compilation and WinUAE verification.**

## B. Next implementation: real, read-only discovery

| ID | Test | Pass criteria |
|---|---|---|
| DISC-01 | Enumerate mounted AmigaDOS logical volumes | Real names without changing mount state |
| DISC-02 | Resolve logical device startup info | Device/unit mapping where available, explicit unknown otherwise |
| DISC-03 | Probe physical device units | Existing units only, correct error for absent/no-media |
| DISC-04 | Read synthetic RDB partition fixture | Correct offsets/sizes/names, never write |
| DISC-05 | Read synthetic MBR partition fixture | Correct offsets/sizes/names, never write |
| DISC-06 | Malformed RDB/MBR | No phantom partitions, no crash or unbounded traversal |
| DISC-07 | Partial I/O, device error and timeout | Clear status, cleanup, main GUI remains usable |
| DISC-08 | Inventory refresh with picker open | No dangling list entries; selection not silently changed |
| DISC-09 | Logical vs physical aliases | Detect same underlying disk/partition before any future write |

**Gate:** read-only API paths verified; corrupt or missing data cannot
crash the application. Actual write access remains disabled.

## C. Future format, recovery and imaging tests

| ID | Scenario | Pass criteria |
|---|---|---|
| FMT-01 | RAW/HDF/ADF selection | Chosen output format preserved, not inferred from extension alone |
| FMT-02 | ADF geometry validation | Invalid source geometry rejected |
| FMT-03 | IFF DOLY fixtures | Correct FORM/chunk layout, endian and padding; unknown chunks handled |
| FMT-04 | File signature probing | Separate verified content type from filename hint |
| FMT-05 | Relative filename handling | Correct original directory context, no ambiguous write path |
| FMT-06 | Large file / >32-bit block count | No signed overflow, existing 64-bit planner tests reused |
| FMT-07 | Nonexistent/empty/truncated file | Accurate error, no false success |
| FMT-08 | Same source and target, including aliases | Refuse before creating any output |
| FMT-09 | Existing destination | Explicit overwrite confirmation, Cancel has no side effects |
| FMT-10 | Read errors, retries, cancellation | Status, counters, abort and resource release consistent |
| FMT-11 | Create image progress | Main and Sheep Counter reflect actual processed blocks |
| FMT-12 | Partial output / volume full | Report partial data, no silent success |

Future disk-write tests must be isolated to explicitly authorized
**sacrificial test media**, with verified alias detection and safeguards.

## D. Deferred compatibility and optimization

| ID | Scenario | Status |
|---|---|---|
| RTG-01 | 800x600 / 1024x768 and graphics-card Workbench modes | DEFERRED by user |
| RTG-02 | Extreme resizing, font sizes, palettes and pixel aspect | DEFERRED |
| RTG-03 | Multiple windows, screen switches and refresh storms | DEFERRED |
| MEM-01 | Peak Chip/Fast usage with picker, ASL, Sheep Counter | DEFERRED |
| MEM-02 | Long reopen/resize runs and leaks | DEFERRED |
| PERF-01 | Progress/scan CPU time and redraw cost | DEFERRED |
| COMP-01 | OS 3.x, 68020/040/060 and Fast RAM variants | DEFERRED |
| RELEASE-01 | Full host CTest, Docker -Werror build and WinUAE smoke | Prior to release |

## Existing automation (do not duplicate without reason)

The repository already defines CTest cases such as
\`gui_content_minimum\`, \`endpoint_selection_safety\`,
\`operation_session_hide_does_not_cancel\`,
\`gadtools_640x256_font_fallback\`,
\`screen_preferences_relayout\`, \`rdb_read_only\`,
\`partition_map_read_only\`, \`file_probe\`, \`iff_form_doly\`,
\`io_64bit_planning\`, \`amiga_exec_mock\`,
\`inventory_streaming\`, \`rdb_collision_audit\`,
\`crc32_integrity_stream\` and other conditional tests.
Existing CTest targets do not automatically imply that native GUI
behavior or future read/write paths have been tested.

Host command:
\`\`\`sh
cmake -S . -B build-native-tests -DCMAKE_BUILD_TYPE=Debug
cmake --build build-native-tests -j2
ctest --test-dir build-native-tests --output-on-failure
\`\`\`

Native UI acceptance remains on the established WSL2 -> Docker m68k
build -> WinUAE route. Do not run AmigaOS binaries on the WSL host.

## E. M1.21 live AmigaDOS logical discovery (next WinUAE run)

This is a **read-only preview** of names registered in the AmigaDOS
device list (LockDosList(LDF_DEVICES|LDF_READ) /
NextDosEntry(LDF_DEVICES)). A DOS device list entry is **not**
proof that a medium is currently inserted or that a filesystem is
mounted. The physical and partition chooser lists remain synthetic.

| ID | Case | Expected result |
|---|---|---|
| DISC-10 | Open Logical on reference Workbench 640x256 | Real DOS device names, not synthetic DH0/DH1 |
| DISC-11 | Machine has DF0: and/or DH0: | Present names appear only if registered; no fabricated entries |
| DISC-12 | Select registered DOS device and Use selection | Main shows its actual name with colon; Source/Destination independent |
| DISC-13 | Double-click registered device | Same result as Use selection |
| DISC-14 | Repeat opening both pickers | No crash, stale names or unexpected mutation |
| DISC-15 | Switch modes, resize, Cancel | Selection controls remain usable; Cancel does not commit |
| DISC-16 | No registered entries or discovery unavailable | Explicit preview message; no selectable fake item |
| DISC-17 | More than 24 entries | No overflow, explicit first-24 limitation |
| DISC-18 | Source and target refer to same DOS name | Refuse Copy even if entry ordering changes |
| DISC-19 | Physical device / Partition after upgrade | Clearly synthetic test labels remain; no physical I/O |
| DISC-20 | Startup Shell and exit | No Software Failure, exit cleanly |

**Do not infer** media presence, unit index, device driver or RDB/MBR
from a DOS registration name. No OpenDevice(), DoIO(), TD_READ,
CMD_READ or write operation is introduced in M1.21.

State: **implementation committed; untested in Docker/WinUAE**.
RTG tests and RAM profiling are still postponed.

## F. M1.22 filtering and disk-identification panel (reference 640x256)

| ID | Action | Expected |
|---|---|---|
| DISC-21 | Open Logical device on AmigaDOS | RAW:, CON:, RAM:, SER:, PAR:, PRT: absent regardless of case |
| DISC-22 | Select nonstandard DOS device name | Not excluded solely for unusual name (entry still not verified block) |
| DISC-23 | Physical: select Device then Unit | First inset shows hierarchy; second inset reports INQUIRY not queried (demo) and size unavailable |
| DISC-24 | Partition: select Device, Unit, Partition | Both inset panels stay visible; second panel applies to selected physical unit |
| DISC-25 | Switch modes and resize on 640x256 | No overlapping gadgets; list/panel and panel/panel spacing approx. 3 px |
| DISC-26 | Double-click Physical Unit / Partition | Closes chooser and commits selection; no stale info |
| DISC-27 | Logical/File modes | No unintended second disk-info panel |
| DISC-28 | No hardware discovery yet | No SCSI commands sent; demo fields do not claim real identity |
| DISC-29 | Explicit physical discovery later | Query only verified driver/unit, INQUIRY vendor/product/revision then GETGEOMETRY or READ CAPACITY; unsupported queries report unavailable |

The six-name exclusion is an explicit known-nonblock filter,
**not a complete, authoritative test of block-device capability**.
AmigaDOS DLT_DEVICE includes ordinary file/stream handlers.
The second inset is deliberately provisional: the Physical/Partition
inventory still uses synthetic driver/unit candidates and must not
issue HD_SCSICMD or TD_GETGEOMETRY to an invented endpoint.

## G. M1.22 vertical margins for non-square-pixel screens

| ID | Screen | Expected |
|---|---|---|
| GUI-33 | 640x256 classic Workbench | 5 px tighter top content, bottom action buttons 8 px nearer window edge; no overlap |
| GUI-34 | 640x256 Physical/Partition | Both inset panels remain 3 px apart and below list; extra space enlarges LISTVIEW |
| GUI-35 | 640x256 File Source/Destination | Browse/path/details/format captions follow new top offsets; Use/Cancel stay reachable |
| GUI-36 | Proportional 4:3 display, later | Original baseline vertical offsets retained; RTG test remains deferred |
| GUI-37 | 640x256 resizing and mode changes | No stale pixels, clipping, inaccessible controls or lost selections |

The compact-mode criterion is screen width > twice screen height,
rather than a hardware/RTG detection or fixed display-name check.
It targets non-square-pixel classic Workbench geometries while leaving
4:3-like screen ratios unchanged. A screen with conventional square
pixels and very wide proportions may also trigger compact mode.

## H. M1.23 verified physical driver/unit diagnostic

This milestone introduces a **separate Shell executable**,
\`dolly-physical-probe\`. The normal Dolly GUI remains unchanged.
Before integrating probe results into Physical device and Partition
pickers, obtain a reliable physical-driver/unit map on the reference
WinUAE setup.

| ID | Command or case | Expected |
|---|---|---|
| PHYS-01 | \`dolly-physical-probe\` | Prints bounded real DOS startup candidates, with **zero** OpenDevice/DoIO calls |
| PHYS-02 | Repeated no-argument enumeration | Stable candidates, no Guru / Software Failure |
| PHYS-03 | \`dolly-physical-probe --probe 0\` | One selected candidate only; OpenDevice handled or cleanly reported |
| PHYS-04 | Supported unit | TD_GETGEOMETRY reports sector count/size and capacity in MiB |
| PHYS-05 | Driver supports SCSI-direct | INQUIRY returns model/manufacturer/revision; missing support reports unavailable |
| PHYS-06 | Driver without media | Reports unavailable without invented geometry or product |
| PHYS-07 | Non-disk handler startup value | No unvalidated BPTR dereference; handler excluded from probe candidates |
| PHYS-08 | Multiple DOS partitions on one driver/unit | Only one physical candidate entry |
| PHYS-09 | Invalid index or omitted index with --probe | No device opened |
| PHYS-10 | Reopen existing Dolly GUI | Previously accepted 640x256 Source/Destination functionality unchanged |

Safety boundaries:
- Enumeration only takes the AmigaDOS device-list **read lock**;
  it does not call OpenDevice until the explicit --probe INDEX option.
- A candidate is accepted only if startup BPTR, FileSysStartupMsg,
  BSTR driver name and DosEnvec show plausible structure and the
  driver name ends with .device. These checks are heuristic, **not a
  universal proof** that a third-party handler follows this structure.
- Probe sends only TD_GETGEOMETRY and HD_SCSICMD with opcode 0x12
  (SCSI INQUIRY). No CMD_READ/CMD_WRITE, no TD_FORMAT, no partitions
  parsed yet. The diagnostic sends commands synchronously and does
  not yet have a timeout; test **only in WinUAE** until reviewed.
- Chip RAM buffers are used for the SCSI data/CDB. Driver-specific
  noncompliance can still produce unexpected behavior. Never treat
  read-only intent as a guarantee of driver stability.

**Gate before UI integration:** successful 640x256 WinUAE candidate
listing and explicit safe probing, including at least one device and
one unsupported/no-medium outcome. RTG and memory profiling remain
deferred by the user.

## I. M1.24 inline labels and independently recessed disk size

Current UI refinement (source and destination) on the 640x256
reference screen. This change is independent of the M1.23 console
probe and does not issue any new device commands.

| ID | Mode / action | Expected |
|---|---|---|
| GUI-38 | Physical device, select unit | Upper inline label "Selected device", followed by recessed chosen endpoint |
| GUI-39 | Partition, select a partition | Upper inline label "Selected partition", followed by recessed chosen hierarchy |
| GUI-40 | Logical device | Upper inline label "Selected device", no redundant disk-identification row |
| GUI-41 | File source and destination | Upper inline label "Selected file", pathname field same row, ASL and Use selection unchanged |
| GUI-42 | Physical/Partition bottom row | Left label "Device name" and inset value, right label "Size" and separate inset value |
| GUI-43 | No real physical probe in GUI | Identity says "Not queried (demo)" and Size "Unavailable", with no invented capacity |
| GUI-44 | Resize picker and change modes | Size box stays right anchored, name box expands, labels do not overlap fields |
| GUI-45 | File source details / destination format | "File info" and "Image format" labels remain beside their respective fields |
| GUI-46 | Source and Destination selection + double click | Previously accepted commit, rollback and double click behavior preserved |

**Pending:** Docker m68k compile and WinUAE confirmation. RTG remains
deferred.

## J. M1.24 bridge: independent Device name and Size diagnostics

The approved M1.24 GUI already has two separate recessed fields:
Device name and Size. The independently launched diagnostic now prints
exactly those two keys; it still does **not** populate the GUI directly.

| ID | Scenario | Expected |
|---|---|---|
| PHYS-11 | No-argument physical candidate listing | No physical device opened; no geometry or SCSI queries |
| PHYS-12 | Explicit probe of supported SCSI-direct device | Device name contains sanitized INQUIRY vendor/product |
| PHYS-13 | Geometry supported | Size is independently reported in MiB |
| PHYS-14 | SCSI-direct unsupported, geometry available | Device name: Unavailable, Size: measured value |
| PHYS-15 | Geometry unsupported, SCSI INQUIRY available | Device name: product, Size: Unavailable |
| PHYS-16 | OpenDevice failure | Both labeled fields Unavailable; device not CloseDevice'd |
| PHYS-17 | GUI Source/Destination Physical/Partition | Keeps the two inset fields unchanged, still displays demo placeholders |

**Integration gate:** do not wire physical probe results to the
selection dialog until real driver/unit candidates and read-only query
results have been verified in WinUAE. Do not map hardware to the
synthetic Device/Unit indices.

## K. M1.24 WinUAE regression: physical candidates always zero

Observed: initial 68000/OS2.04 with no controller media produced
Candidates: 0, skipped/unknown: 8. A1200/OS3.1 with IDE disk attached
to scsi.device still produced Candidates: 0, skipped/unknown: 14.

Do **not** infer that the Amiga does not have an IDE drive from this.
The existing strict FileSysStartupMsg/DosEnvec heuristic may reject
legitimate handlers or structures. An extra no-physical-I/O diagnostic
now records each DOS entry's name and first failure reason, then
prints diagnostics *after* releasing the LockDosList read lock.
There is no automatic OpenDevice/DoIO.

| ID | Run | Expected |
|---|---|---|
| PHYS-18 | dolly-physical-probe, no args | If no candidates, prints device-by-device rejection reasons |
| PHYS-19 | dolly-physical-probe --inspect | Always prints per-entry reasons (no hardware I/O) |
| PHYS-20 | Boot A1200/OS3.1 with scsi.device IDE | Determine whether actual disk's DOS node is rejected by pointer, environment validation or .device name |
| PHYS-21 | Diagnostic errors | No unvalidated BADDR dereference, no calls to OpenDevice or DoIO for enumeration |

Do not enable an automatic GUI probe until the actual IDE DOS startup
record can be identified and validated. The M1.24 Device name/Size
recessed fields remain distinct.

## L. Physical candidates: A1200 / OS3.1 diagnostic findings

Observed \`--inspect\` after attaching an IDE HDF on \`scsi.device\`:
14 registered DOS device entries; 0 candidates. In particular,
OS:, WB_1.3:, WB_2.x: and GRY: reached DosEnvec, with
\`de_TableSize=16\` and \`de_SizeBlock=128\`. Those values are
ordinary (128 longwords = 512-byte blocks). Other devices,
such as PIPE:, RAM:, CON:, SER:, PAR:, PRT:, are not assumed
to be physical disks. DF0: and CC0: have invalid driver-name
pointers or bytes under current heuristic; do not force them.

The previous extractor incorrectly treated \`de_Surfaces\` and
\`de_BlocksPerTrack\` as strict requirements for *identifying*
a driver/unit. These are filesystem geometry hints; a virtual
disk's hints need not correspond to measured hardware geometry.
The extractor now accepts structurally plausible filesystem
startup entries without requiring heads or sectors-per-track
to be nonzero or below arbitrary small limits, but retains
bounds on table size and block size, and still requires a
valid BSTR driver name with a .device suffix. In \`--inspect\`
it reports table, blockwords, heads, spt, driver and unit.

Tests:
- PHYS-22: OS3.1 A1200 IDE / --inspect: reveal whether OS:/WB/GRY
  have recognized .device driver/unit tuples
- PHYS-23: without --probe INDEX: never OpenDevice/DoIO, including
  when a candidate is discovered
- PHYS-24: unsupported handler/startup: excluded safely rather
  than interpreted as a physical disk
- PHYS-25: Device name and Size remain distinct; GUI still shows
  unavailable until a tested real unit is integrated

This patch is **not yet compiled or WinUAE tested**.

## M. A1200/OS3.1 IDE: every disk DOS entry fails driver BSTR validation

New user WinUAE result: DB0:/CC0:/OS:/WB_1.3:/WB_2.x:/GRY:/DL0:
reach DOS startup geometry, including ordinary \`table=16\` and
\`blockwords=128\`, but fail \`fssm_Device\` BSTR validation.
Even the directly mounted IDE disk on \`scsi.device\` does not
appear as a physical candidate. Do not further relax geometry
checks or guess/force scsi.device unit numbers.

The next no-I/O diagnostic now captures, **only for failed driver
BSTR validation**, the raw BCPL pointer, its translated address,
Exec TypeOfMem result, reported BSTR length (only if the first byte
is in valid memory) and up to 8 validated bytes in hexadecimal.
This enables differentiation among invalid pointer, unusual memory
mapping, empty/oversized BSTR and actual unexpected contents.

Test M-01: build and run \`dolly-physical-probe --inspect\` in the
same A1200/OS3.1/WinUAE configuration. Record one or two complete
entries of OS:/WB_1.3:/DL0: with the new bracketed diagnostics.
Never run \`--probe INDEX\` until a correctly identified candidate
appears; current normal enumeration performs no physical I/O.

## N. M1.24 A1200 driver BSTR: trailing zero identified

WinUAE OS 3.1 screenshot showed validated addresses and recognizable
ASCII hex prefixes for driver names. For example: OS: length=12,
bytes \`736373692e646576\` = "scsi.dev...", whereas "scsi.device"
is 11 characters. DB0: length=17 versus "trackdisk.device" at 16;
CC0: 16 versus "carddisk.device" at 15; DL0: 13 versus
"uaehf.device" at 12.

Likely cause: startup BSTR includes an optional terminal NUL counted
in its length. The original parser rejected control bytes entirely.
The amended parser first validates memory for the complete length,
accepts exactly one terminal NUL, and continues rejecting any
embedded NUL or other control byte. The DOS device-name path uses
the same bounded function.

| ID | Next WinUAE check | Expected |
|---|---|---|
| PHYS-26 | A1200/OS3.1 IDE, no arguments | Detect real \`scsi.device\` and other valid \`.device\` pairs |
| PHYS-27 | \`--inspect\` | Shows accepted driver/unit candidates; no I/O |
| PHYS-28 | Other handler names, unknown formats | Still rejected when their startup data is not a well-formed device record |
| PHYS-29 | Physical probe | Not run until candidate driver/unit verified against actual emulator configuration |

Do not automatically send read-only hardware commands merely because
candidate enumeration now succeeds. Keep the approved GUI's
Device name and Size in **separate fields**.

## O. Device support decision: trackdisk only excluded

- `trackdisk.device`: excluded from the normal Physical/Partition
  picker and generic imaging; floppy support is reserved for a future
  filesystem repair module
- `carddisk.device`: **keep** in discovery and normal selection;
  study PCMCIA SRAM-specific behavior with real hardware later
- `scsi.device`, `uaehf.device`: current controlled WinUAE targets

| ID | Scenario | Expected |
|---|---|---|
| PHYS-30 | Enumerate with DF0: | trackdisk.device reported as excluded, absent from probeable candidates |
| PHYS-31 | Enumerate with CC0: | carddisk.device remains a candidate (not silently filtered) |
| PHYS-32 | Reference GUI | No trackdisk entry; carddisk is retained in synthetic picker until real discovery replaces it |
| PHYS-33 | Later SRAM card hardware test | Record carddisk-specific geometry / errors without assuming SCSI behavior |
| PHYS-34 | Future filesystem repair | Floppy-specific handling independent from generic disk workflow |

Following the filter, do not reuse an old --probe INDEX; run the
enumeration again and confirm the driver/unit identity first.

## P. M1.25 named, confirmed driver/unit probe

The previously accepted no-I/O discovery returned four unique
devices before excluding trackdisk.device:
trackdisk.device unit 0, carddisk.device unit 0,
scsi.device unit 0, uaehf.device unit 0.
After the agreed floppy exclusion the list is reordered.
Do not reuse an old numerical INDEX for a physical probe.

M1.25 adds a stable alternative:
\`dolly-physical-probe --probe-driver scsi.device 0\`

The diagnostic first enumerates and validates AmigaDOS startup
driver/unit records without device I/O. It only calls OpenDevice
when the exact requested driver name and numeric unit match one of
those current validated candidates. It refuses missing, stale or
unrecognized pairs; trackdisk.device cannot be probed through this
candidate list. carddisk.device is still enumerated but its
special characteristics are postponed for testing with a real PCMCIA
SRAM card.

| ID | Test | Expected |
|---|---|---|
| PHYS-35 | List with no arguments | Enumerates without opening devices; trackdisk excluded, carddisk retained |
| PHYS-36 | \`--probe-driver scsi.device 0\` | Opens only confirmed scsi.device unit 0; separately reports Device name and Size |
| PHYS-37 | \`--probe-driver scsi.device 9999\` | No match; does not call OpenDevice, returns error |
| PHYS-38 | \`--probe-driver trackdisk.device 0\` | Excluded; cannot call OpenDevice |
| PHYS-39 | \`--probe-driver scsi.device bad\` | Invalid argument, no I/O |
| PHYS-40 | scsi.device SCSI INQUIRY unsupported | Device name Unavailable, independently report capacity if geometry works |
| PHYS-41 | scsi.device TD_GETGEOMETRY unsupported | Size Unavailable, independently report INQUIRY if supported |

This opt-in diagnostic still uses synchronous DoIO without a
timeout; run only in controlled WinUAE, on a test image. Automatic
GUI probing remains disabled pending test verification. The M1.24
GUI uses two distinct recessed fields: Device name and Size.

## Q. M1.26 WinUAE: SCSI INQUIRY succeeds but Size unavailable

Confirmed on A1200/OS3.1/WinUAE with \`scsi.device unit 0\`:
- Discovery shows carddisk.device 0, scsi.device 0 and uaehf.device 0;
  trackdisk.device is deliberately excluded.
- SCSI INQUIRY returns real virtual identity **UAE-IDE rafael.hdf**.
- Original TD_GETGEOMETRY path reported **Size: Unavailable**.
  This alone is not evidence of a zero-sized drive.

Next build:
- Allocate a full \`struct IOExtTD\` for the block-device request
  (rather than a smaller \`IOStdReq\`).
- Print TD_GETGEOMETRY return status, io_Error and actual geometry.
- If geometry fails or reports zero size, send optional read-only
  SCSI READ CAPACITY(10), opcode 0x25, with a 10-byte CDB and 8-byte
  result in Chip RAM. Interpret big-endian last-LBA-plus-one and
  block size as capacity, with explicit 0xFFFFFFFF limit handling.
- Preserve independent **Device name** (INQUIRY) and **Size**
  (TD_GETGEOMETRY or READ CAPACITY) outputs.

| ID | Test | Expected |
|---|---|---|
| PHYS-42 | \`--probe-driver scsi.device 0\` | INQUIRY still identifies virtual UAE-IDE; geometry status printed |
| PHYS-43 | TD_GETGEOMETRY unavailable | Optional READ CAPACITY(10) attempted and result printed |
| PHYS-44 | READ CAPACITY succeeds | Size computed from (last LBA + 1) * bytes/block |
| PHYS-45 | READ CAPACITY unavailable | Device name retained, Size: Unavailable, no false value |
| PHYS-46 | \`--probe-driver trackdisk.device 0\` | Not in candidates; no OpenDevice |
| PHYS-47 | Plain listing | No disk I/O, no geometry or INQUIRY commands |

No automatic GUI probe yet. M1.24 still presents Device name and
Size in **two separate recessed boxes**. Do not connect commands to
physical UI selections until query results are verified under WinUAE.
READ CAPACITY(10) does not support >2 TiB: those drives remain
unavailable pending READ CAPACITY(16) support. Commands use
synchronous DoIO without timeout, so run only with a test HDF.

## R. M1.26 WinUAE verified — A1200 IDE HDF

Observed in WinUAE (Amiga 1200, AmigaOS 3.1, internal IDE using
`scsi.device`, unit 0), after `--probe-driver scsi.device 0`:

- Candidates: 3: `carddisk.device` unit 0, `scsi.device` unit 0,
  `uaehf.device` unit 0. `trackdisk.device` excluded as agreed.
- `TD_GETGEOMETRY`: `rc=-1`, `error=-1`,
  `sectors=0`, `sector_bytes=0` — unusable on this controller.
- `INQUIRY`: `rc=0`, `scsi=0`, `actual=36`,
  `Device name: UAE-IDE rafael.hdf`.
- `READ CAPACITY(10)`: `rc=0`, `scsi=0`, `actual=8`;
  `Size: 1881 MiB`.

Therefore PHYS-42, PHYS-43 and PHYS-44 have been **verified
in WinUAE** for this configuration. This proves read-only capacity
fallback works; it does not prove TD_GETGEOMETRY behavior on other
controllers or a safe automatic GUI probe. Continue with a separate,
bounded hardware-discovery GUI integration, retaining the M1.24
`Device name` and `Size` recessed fields as independent values.

## S. M1.27 — user-driven physical Query in the native GUI

| ID | Test on 640x256 | Expected |
|---|---|---|
| GUI-47 | Open Source/Physical | Real DOS-startup driver list (no trackdisk), NO physical I/O |
| GUI-48 | Select scsi.device | Real registered units shown, Query remains disabled until unit selected |
| GUI-49 | Select Unit 0 but do not press Query | Device name says Press Query; Size says Not queried, no OpenDevice/DoIO |
| GUI-50 | Press Query on scsi.device unit 0 | Device name = UAE-IDE rafael.hdf, Size = 1881 MiB on observed WinUAE HDF |
| GUI-51 | Query again | Explicit second query, no automatic background retries |
| GUI-52 | Switch driver/unit after Query | Previous results cleared; displays prompt until next Query |
| GUI-53 | Resize after Query | Values persist, separate right-hand Size box and Query alignment stay correct |
| GUI-54 | Double-click Unit without Query | Commits physical selection; no implicit device I/O |
| GUI-55 | Physical Use selection | Main window displays real driver name/unit, not Demo device index |
| GUI-56 | Source/Destination independence | Querying one chooser does not change the other's selection |
| GUI-57 | Partition mode | Real device/unit list but empty/disabled Partition list; no fabricated RDB/MBR |
| GUI-58 | Logical/File modes | No Query button, existing behavior unchanged |
| GUI-59 | carddisk.device | Visible, but special behavior deferred to physical SRAM test |
| GUI-60 | Missing media or unsupported query | Unavailable per field; no crash or invented size |
| GUI-61 | Test release | Native m68k -Werror and portable endpoint test pass |

Query is the **only** GUI action that sends physical device commands.
All other actions (opening, listing, selecting, double-clicking,
resizing, switching modes, cancelling) must remain free of OpenDevice
and DoIO. Synchronous commands currently have no timeout, so test
this build on WinUAE disposable images only. RTG and memory testing
are still deferred.


## T. M1.28 — explicit Query, partition scanning and details

| ID | Scenario | Expected |
|---|---|---|
| GUI-62 | Physical, select Unit 0 | Use selection disabled; no device I/O |
| GUI-63 | Physical, Query succeeds | Device name and Size independently populated; Use enabled |
| GUI-64 | Physical, Query fails | Use stays disabled; no false success |
| GUI-65 | Change driver or unit after Query | Old identity/capacity cleared, Use disabled |
| GUI-66 | Double-click Unit / Volume / Partition | No automatic Use/Close in ANY mode |
| GUI-67 | Logical/File Use selection | Explicit button unchanged; no double-click |
| GUI-68 | Partition, before Query | Third list empty, Use disabled, extra Partition info inset visible |
| GUI-69 | Partition, Query finds valid whole-disk RDB | Third list shows actual PART names (e.g. OS:, WB_1.3:), no duplicates invented |
| GUI-70 | Highlight RDB partition | Extra inset shows volume, MiB, DosType, LowCyl, HighCyl, block size, sectors-per-block |
| GUI-71 | Valid simple MBR, Query | Four primary entries at most, each labelled MBR n; metadata uses type code and LBA, no fabricated volume/cylinders |
| GUI-72 | No recognized map or invalid RDB checksum | Third list empty, Use disabled, explicit status |
| GUI-73 | GPT / extended MBR / MBR 0x76 nested RDB | Unsupported, no selectable unverified partition |
| GUI-74 | RDB cycle or partition extent outside medium | Reject map without silently returning partial partitions |
| GUI-75 | Change selection after partition Query | Partition nodes and detail cleared before list rebuild |
| GUI-76 | Resize 640x256 Partition window | Third inset above actions; no list overlap or field clipping beyond approved widths |
| GUI-77 | Device-vs-partition copy of the same unit | Reject same physical address even when displayed endpoint strings differ |
| GUI-78 | Different units 1 and 10 | Not incorrectly identified as same unit |
| GUI-79 | Source vs Destination | Query and partition selection are independent, Cancel does not commit |
| GUI-80 | Native cross-compile / endpoint portable test | \`-Werror\` build and \`test-endpoint\` pass |

**Strict safety gate:** these are tests to run, not claims of PASS.
Do not run this unverified build against real media. Scanner reads
only on explicit Query; no sector writes exist, and the source
driver may still block on synchronous DoIO. Use the controlled
WinUAE A1200/OS3.1 test HDF. RTG and memory usage profiling remain
postponed.

## U. M1.28 confirmed WinUAE screenshot (A1200 / OS 3.1 / 640x256)

The user confirmed the M1.28 GUI starts and works, with a screenshot
of **Source → Partition** after Query of `scsi.device` Unit 0.
Observed, not simulated:

- Physical identity: `UAE-IDE rafael.hdf`
- Media capacity: `1881 MiB`
- Third LISTVIEW populated with RDB names:
  `WB_1.3`, `WB_2.x`, `OS`, `GRY`
- `Selected partition`: `scsi.device / Unit 0 / OS`
- `Partition info`: `OS 600MiB DOS1(FFS) Cyl860-1990 Blk512 SPB1`
- Third recessed information row and bottom buttons visually fit
  the classic 640x256 selector without visible overlap.

The screenshot supports successful native compilation and the
tested RDB/INQUIRY/READ CAPACITY display path. It does **not** by
itself verify all M1.28 tests, particularly cancellation semantics,
Query gating before selection, failure paths, MBR interpretation,
or actual copying/imaging. No write operations have been added.
Keep those cases pending before treating M1.28 as fully validated.

## V. M1.29 — list selection persistence and partition ordinals

| ID | Test | Expected |
|---|---|---|
| GUI-81 | AmigaOS 3.1: click Device row | Selected row stays highlighted after release |
| GUI-82 | AmigaOS 3.1: click Unit / Partition / Logical | Each selected row remains highlighted until another selection |
| GUI-83 | Rebuild or resize with a selected row | Persistent highlight restored through GTLV_Selected |
| GUI-84 | RDB Query for rafael.hdf | Third LISTVIEW displays `1: WB_1.3`, `2: WB_2.x`, `3: OS`, `4: GRY` |
| GUI-85 | Select `3: OS` | Upper preview and committed endpoint use `OS`, not `3: OS` |
| GUI-86 | RDB order | Ordinals represent encountered PART-chain sequence, no alphabetical sorting |
| GUI-87 | AmigaOS 2.04 / GadTools V37 | Selected entry appears in a read-only field under list; V39 highlight cannot be assumed |
| GUI-88 | Query gating and no double-click | Existing explicit Query and Use requirements unchanged |

These tests remain pending WinUAE verification. Numbering affects
display only and does not alter the on-disk RDB, parser or source/target
identity. Extra V37 selection display may reduce visible list rows.

## W. M1.30 — reported Destination Unit click Guru #8000000B

User-confirmed M1.29 persistent GadTools LISTVIEW highlighting works,
but the following regression was reported on WinUAE A1200 / OS 3.1:

1. Choose and commit Source device.
2. Set Copy disk-to-disk operation.
3. Open Destination physical device chooser.
4. Click Unit 0.
5. System crashes with Guru \`#8000000B\` (CPU Line-F exception).

The exact corruption site is **not yet proven**. One suspicious pattern
in M1.29 was destroying and recreating GadTools LISTVIEW gadgets and
mutating their linked lists directly inside a GADGETUP message handler.
The failure happened on a Unit change, which uses that path. With
GTLV_ShowSelected enabled on V39+, GadTools keeps selection state and
may reference its existing list until all pending messages are replied.

M1.30 first drains all GT_GetIMsg messages, using GT_ReplyIMsg on
each, *without* modifying any LISTVIEW nodes or destroying gadgets.
An update flag remembers whether Mode, Device, Unit, or a Partition
Query needs a rebuild. At the end of the pump, the old gadget list
is detached, then node lists and query state are updated, then the
new GadTools context is constructed. Further queued messages
while an update is pending are replied and ignored as stale.
Physical Query remains explicit and never fires due to selection.

| ID | Regression sequence | Expected |
|---|---|---|
| GUI-89 | Source physical → Query → Use | Source committed normally |
| GUI-90 | Change operation to disk-to-disk | Main selector keeps stable source |
| GUI-91 | Destination Physical → driver → Unit 0 | No Guru/Line-F; persistent unit highlight |
| GUI-92 | Query destination then Use | Two independent endpoints, stable name/size |
| GUI-93 | Alternate Source/Destination chooser multiple times | No crash or stale gadget pointers |
| GUI-94 | Repeated driver changes in Partition mode | Gadgets rebuilt only after message drain |
| GUI-95 | Partition Query → RDB list → selection | Persistent highlight and numbered entries preserved |
| GUI-96 | OS2.04 / V37 after tests on 3.1 | No crash; version-specific list rendering unchanged |

This patch is a **hypothesis-driven fix**, not a confirmed root cause.
Compile and controlled WinUAE reproduction are required.
Do not enable real-media writes; Query remains read-only.

## X. M1.31 — Destination Query HALT3 diagnostic isolation

Additional user observation: in the exact Source -> disk-to-disk ->
Destination -> scsi.device Unit 0 path, **Unit selection completed**
and the failure appeared only on **Query**. WinUAE displayed HALT3.
This supersedes the earlier assumption that clicking Unit 0 itself
caused the crash. The previous M1.30 deferred-message patch did not
resolve it.

M1.31 is a **diagnostic and lifetime-management patch**, not a
verified cure. It adds a key separation: after draining the
GT_GetIMsg queue, destroy the old GadTools context with FreeGadgets
**before** repopulating any LISTVIEW node chain or executing a Query
that may mutate Partition labels. Removing gadgets from the Window
alone does not release references retained by the GadTools context.

Temporary flush-to-stdout trace markers:
- DOLLY M1.31 DEST Query: gadgets teardown
- DOLLY M1.31 DEST Query: device commands begin
- DOLLY M1.31 DEST Query: device commands returned
- DOLLY M1.31 DEST Query: partition scan begin
- DOLLY M1.31 DEST Query: partition scan returned
- DOLLY M1.31 DEST Query: populate partition nodes
- DOLLY M1.31 DEST Query: partition nodes ready
- DOLLY M1.31 DEST Rebuild: begin/completed

Run from AmigaShell with Stack 16384 and keep stdout visible.
If HALT3 recurs, capture the *last printed marker*, differentiating
query/driver/RDB from GadTools rendering/rebuild. Source and
Destination traces include their role. Only the explicit Query path
uses hardware requests; nothing is written to the disk.

Test: re-run the previously crashing sequence on A1200 / OS3.1 /
controlled WinUAE test HDF. Inspect that Query returns Device name
and Size and creates numbered RDB partition rows. Also test Source
alone; repeat Source -> Destination and Destination -> Source.
Do not use a physical Amiga until the HALT3 failure is resolved.

## Y. M1.32 — Partition Query rendered corrupted text after M1.31

A1200 / OS 3.1 WinUAE user test: M1.31 eliminated the observed
HALT3 crash on the Source -> disk-to-disk -> Destination -> Partition
-> scsi.device Unit 0 -> Query sequence. The final console markers
were \`DEST Query: partition nodes ready\`, \`DEST Rebuild: begin\`,
and \`DEST Rebuild: completed\`. The Device name and Size were
correct (UAE-IDE rafael.hdf / 1881 MiB), but the newly recreated
Partition LISTVIEW displayed corrupted entries (\`0:\`, garbage)
instead of \`1: WB_1.3\`, \`2: WB_2.x\`, \`3: OS\`, \`4: GRY\`.

GadTools documentation explicitly requires detaching a List by setting
GTLV_Labels to \`~0\` before mutating its List/Node structures, and
reattaching it afterward. Merely removing a Gadget from Intuition
does not substitute for that documented contract.

M1.32 avoids removing/freeing/recreating GadTools completely on a
Partition Query:
1. Drain all IDCMP messages / reply to each as in M1.31.
2. \`GT_SetGadgetAttrs(partition_list,...,GTLV_Labels,~0,...)\`.
3. Perform the already validated read-only device/partition queries.
4. Rebuild private RDB/MBR nodes and stable numbered display strings.
5. Print each raw RDB label and displayed label to AmigaShell for
   verification (only in this diagnostic version).
6. \`GT_SetGadgetAttrs(...,GTLV_Labels,&partitions,
   GTLV_Selected,~0,...)\`, refresh independent device/size,
   partition info, preview, and Query-gated Use button.

Query does NOT rebuild the Gadget context. Mode/Driver/Unit changes
still use the M1.31 delayed rebuild path pending broader refactor.

| ID | WinUAE verification | Expected |
|---|---|---|
| GUI-97 | Repeat Source then Destination Partition Query | No HALT3 or Guru |
| GUI-98 | Shell debug \`DOLLY M1.32 DEST PART ...\` lines | Correct raw volume names and numbered display strings |
| GUI-99 | Third LISTVIEW immediately after Query | \`1: WB_1.3\`, \`2: WB_2.x\`, \`3: OS\`, \`4: GRY\` |
| GUI-100 | Select a third-list partition | Persistent highlight; Selected partition and Partition info show original name |
| GUI-101 | Repeated Query without reopening picker | Stable list, no ghost entries or dangling labels |
| GUI-102 | Query error / no partition table | Empty list, Use selection disabled |
| GUI-103 | Destination Physical Query | Existing name/size behavior unchanged |

If the Shell shows correct \`name=\`/\`label=\` but LISTVIEW is still
corrupt, next isolate the GadTools attribute update / gadget context.
If Shell labels are wrong, investigate parser/map overwrites before
further GUI work. Cross-compilation and WinUAE testing are pending;
do not use against real hardware yet.

## Z. M1.33 — Query returns from RDB scan then hangs before first row trace

User's last observed M1.32 message: \`DEST Query: partition scan returned\`.
No subsequent \`DOLLY M1.32 DEST PART ...\` lines appeared.
This narrows the fault to reading \`partition_map.count\` and preparing
the third LISTVIEW's node/label storage, although hidden memory
corruption during the completed scan remains possible. The old fix
which rebuilt all GadTools after Query caused display garbage; the
in-place-label update of M1.32 could still be touching LISTVIEW data
by reusing the same \`struct List\` and \`struct Node\` memory.

M1.33 is an **unverified isolation patch**, not a confirmed fix:
- Keep two complete, persistent banks of partition List, Nodes, and
  display strings within each Source/Destination picker.
- Build only the **inactive** bank; never mutate the active
  LISTVIEW-owned nodes or their text, even across repeated Queries.
- Limit to DOLLY_PART_MAX=16; fail closed on an inconsistent count.
- Build numbered display strings explicitly without \`sprintf\`
  or shared source/destination buffers.
- After \`GTLV_Labels=~0\`, attach the fully prepared bank by its
  independent List pointer; only then allow selection again.
- Emit flushed Shell trace of the count/bank, and before/after
  each individual AddTail call. If the emulator crashes, the exact
  last line will show whether failure happens at a specific node.
- Original names and descriptive fields in partition_map remain
  unchanged. No read/write behavior changes.

| ID | Regression sequence | Expected |
|---|---|---|
| GUI-104 | Destination Partition Query on A1200 OS3.1 | No HALT3; RDB labels correctly numbered |
| GUI-105 | Before/after per-row trace | Four rows linked, names WB_1.3 / WB_2.x / OS / GRY |
| GUI-106 | Repeat Query | Alternate banks safely; no stale or corrupted strings |
| GUI-107 | Source then Destination; reverse | Independent lists and queries; no cross-window corruption |
| GUI-108 | Query no map/unsupported | Empty third LISTVIEW, Use disabled |
| GUI-109 | Use selection after choosing RDB partition | Stable original partition identity, not list number |

Only test with a disposable WinUAE image. Do not use real media until
the crash is resolved. RTG and memory profiling remain deferred.

## AA. M1.33 verified in WinUAE — Destination Partition Query

User confirmed screenshot on the previously crashing scenario:
Source selected, disk-to-disk operation, Destination -> Partition ->
scsi.device Unit 0 -> Query.

**Observed PASS for this one scenario:**
- No HALT3 or Guru.
- Third LISTVIEW displays `1: WB_1.3`, `2: WB_2.x`,
  `3: OS`, `4: GRY` correctly.
- Device name: `UAE-IDE rafael.hdf`; Size: `1881 MiB`.
- Partition info prompts "Select a partition..." until one is chosen.
- Use selection appears disabled before partition choice.
- Console reports "Query: reattach partition labels" and
  "Query: in-place update completed".

This confirms the M1.33 double-buffered list mechanism fixes the
previously observed crash/corrupted-display scenario **in this
WinUAE configuration**. Not yet tested: repeated Query, selecting
another driver/unit after Query, alternating chooser roles repeatedly,
or invalid/empty RDB. These remain pending before removing
diagnostic traces or declaring the whole picker robust.

## AB. M1.33 repeat interaction verification; M1.34 diagnostics cleanup

The user confirmed that multiple cycles of selecting items, closing
the chooser and reopening it work correctly after the M1.33
double-buffered partition LISTVIEW fix. This extends the previously
verified single Destination Query path with repeated interaction
and window lifecycle behavior. The exact repetitions and failure
cases were not separately itemized, so keep untested media formats,
unsupported device I/O and AmigaOS 2.04 as pending.

M1.34 removes only temporary M1.31-M1.33 AmigaShell debug trace
prints, including per-node and per-Query messages. The live
double-buffered List/Node/text banks, explicit Query gating,
GTLV_Labels detach/reattach, persistent selection, numbered RDB
names, and separate Device name/Size boxes remain unchanged.

| ID | Test | Status |
|---|---|---|
| GUI-104 | Destination Query displays correct numbered RDB partitions | PASS on user WinUAE A1200/OS3.1 |
| GUI-106 | Repeated selecting/opening/closing chooser | PASS per user report |
| GUI-110 | Rebuild without M1.31–M1.33 shell trace | Pending M1.34 build |
| GUI-111 | Repeat Destination Query after trace removal | Pending WinUAE |
| GUI-112 | Reopen/close Source and Destination repeatedly in M1.34 | Pending WinUAE |
| GUI-113 | Invalid RDB, MBR, no media, OS2.04 | Not yet verified |

This is a trace-only cleanup and is not yet cross-compiled or
tested in WinUAE. Continue controlled test-HDF use; RTG and RAM
profiling remain deferred.


## AC. M1.35 contextual Cycle filtering and Disk Vet

| ID | Test | Expected |
|---|---|---|
| GUI-114 | Main at 640x256 | Operation Cycle on top, followed by Source and Destination; no overlap |
| GUI-115 | Change Operation with Source/Target chosen | Previous values retained but incompatible Start disabled with explanatory status |
| GUI-116 | Restore Image -> Source chooser | Cycle shows File only; no Physical/Logical/Partition choice |
| GUI-117 | Restore Image -> Destination after File Source | Cycle shows Physical and Partition only; correctly maps positions 0/1 to mode enum 0/2 |
| GUI-118 | Create Image -> Destination | Cycle contains File only (mode enum 3), no index confusion |
| GUI-119 | Copy -> Source Physical -> Destination | Physical only in Normal; Partition hidden |
| GUI-120 | Copy -> Source Partition -> Destination | Partition only in Normal; physical hidden |
| GUI-121 | Copy -> Source Logical -> Destination | Logical only in Normal |
| GUI-122 | Copy -> Source File -> Destination | File only; identical paths rejected, distinct files allowed by demo validator |
| GUI-123 | Disk Vet | Visible sixth Operation; Source chooser offered, Destination disabled; Start never enabled |
| GUI-124 | Scan/Inventory | Destination disabled, proper Source page subsets |
| GUI-125 | Change Source while choosing Destination | Operation control cannot change while picker is open |
| GUI-126 | Picker Mode selection | Correct interpretation of filtered GTCY_Active/IDCMP Code |
| GUI-127 | Source/Destination Query and RDB | Explicit Query gate and double-buffered numbered PART list unaffected |
| GUI-128 | Portable endpoint test with -Werror | Mode mask and validation assertions pass |
| GUI-129 | OS2.04 / MC68000 | Dynamic NULL-terminated GTCY_Labels works on GadTools V37 |
| GUI-130 | Conversion/Doctor | File-to-File Copy is demo only; Disk Vet never invokes a repair backend |

All M1.35 rows remain **pending** until the feature branch is built
and tested. Berserk is only a future policy parameter, with no
active UI toggle or authorization to write. No RTG/memory profiling
in this stage.

## AD. M1.36 — main-window visual polish

| ID | 640×256 WinUAE regression | Expected |
|---|---|---|
| GUI-131 | Open main window | Operation, Info, Source, Destination in order; no decorative heading |
| GUI-132 | Sheep Counter / Information / Quit | Equal widths and even gaps, no overlap |
| GUI-133 | Information | Always disabled; never launches a window or operation |
| GUI-134 | Main titles, buttons, Operation Cycle | No visible "demo" or "preview" suffixes; title "Dolly" |
| GUI-135 | Main Progress at idle | `0 / 192 (0%)`, recessed field and Progress label |
| GUI-136 | Run demo engine (no actual I/O) | Percentage reaches 100% without overflowing its field |
| GUI-137 | Lower status area | Compact gap beneath Progress; recessed status remains legible |
| GUI-138 | Resize and relayout | No overlap/clipping at 640×256 and on proportional screens |
| GUI-139 | Open Source / Destination and Query RDB | Previously verified M1.33/M1.35 picker behavior unchanged |

M1.36 is a layout/label-only update. Functional engine still only
simulates progress and is not authorized to copy or write real media.
Cross-compile and WinUAE testing are pending.

## AE. M1.37 — compact main and Create Image output format

| ID | WinUAE scenario | Expected |
|---|---|---|
| GUI-140 | Open Dolly main on 640×256 | Shorter initial window (195px outer), status fully visible |
| GUI-141 | Middle button | Blank caption, still disabled; Inventory remains in Operation Cycle |
| GUI-142 | Resize main (minimum and larger) | No overlap or chopped status/progress at lower bound |
| GUI-143 | Create Image -> Destination File -> HDF | Recessed target path ends in ` (HDF)` |
| GUI-144 | Change Destination output format -> RAW/ADF/IFF DOLY | Corresponding suffix updated after committing selector |
| GUI-145 | Destination name very long | Truncation preserves complete trailing format suffix |
| GUI-146 | Copy File->File and Restore Image | No appended output format suffix |
| GUI-147 | Reopen Destination picker | Output image_format persisted; file path not modified |
| GUI-148 | Source and Destination Partition Query | M1.33 double-buffered LISTVIEW behavior unchanged |

M1.37 source changes are not yet cross-compiled or exercised in WinUAE.

## AF. M1.38 — Stop / Quit alongside compact Progress

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-149 | Main upper action row | Sheep Counter, blank disabled, blank disabled; equal widths |
| GUI-150 | Main Progress row | Only percentage in recessed field (0%, 50%, 100%); no block count or parentheses |
| GUI-151 | Stop / Quit | Same line as Progress; Stop immediately left of Quit; identical widths |
| GUI-152 | Stop while idle and while operation running | Always disabled; no cancellation handler or fake behavior |
| GUI-153 | Quit on Progress row | Exits through the original Quit path |
| GUI-154 | Minimum-width resize | Buttons shrink from 90px to 70px together, no overlap with 66px percentage well |
| GUI-155 | Sheep Counter | Full block count plus separate percent indicator still shown |
| GUI-156 | Create Image destination | Filename (HDF/RAW/ADF/IFF DOLY) suffix retained |
| GUI-157 | Main window size | Initial 195px outer, recessed status fully visible, no new empty row |
| GUI-158 | Existing Source / Destination Query | No regression from main-window-only change |

Not yet built or tested in AmigaOS/WinUAE. No operation is currently
classified as safely stoppable; capability and actual cancellation
semantics must be specified and tested in a later task.

## AG. M1.39 — shorter footer and build identity

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-159 | Main window at default 600px width | Outer height 190px; reduced empty space below recessed status |
| GUI-160 | Progress row | Centered `Dolly build M1.39` between percentage well and Stop |
| GUI-161 | Resize to minimum usable width | Build label disappears when it cannot fully fit; no overlap with Stop or percentage |
| GUI-162 | Stop and Quit | Both remain functional/disabled as in M1.38; same alignment |
| GUI-163 | Main window on OS2.04 / alternate font | Status bezel remains visible, no clipped gadgets; check actual border metrics |

M1.39 is not yet cross-compiled or WinUAE-tested.

## AH. M1.40 — measured minimum and compact version

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-164 | Open main after M1.39 failure | No `WINDOW FAIL: measured minimum does not fit` at default 640×256/Topaz configuration |
| GUI-165 | Progress row at default and measured minimum width | Full `Dolly M1.40` label visible between percent well and Stop |
| GUI-166 | Short main window | Measured min-height matches bottommost status/control geometry and real borders |
| GUI-167 | Resize and reopen main | No overlap or clipped status box; Quit and disabled Stop unchanged |

M1.40 has not been cross-compiled or checked in WinUAE.

## AI. M1.41 — horizontal-only resize and system SHINEPEN

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-168 | Resize Dolly vertically | Height remains unchanged |
| GUI-169 | Resize Dolly horizontally | Width changes, controls remain correctly aligned |
| GUI-170 | Build label | `Dolly M1.41` uses active screen SHINEPEN |
| GUI-171 | Open main | No measured-minimum failure; unchanged compact footer |

Not yet cross-compiled or tested in WinUAE.

## AJ. M1.42 — registered versus verified physical media

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-172 | Open Physical Source on AmigaOS 2.04 | Physical drivers and units come only from DOS startup registrations; no fabricated unit numbers |
| GUI-173 | Select a registered unit before Query | Preview reads `Registered; press Query`; capacity `Not verified`; Use selection disabled |
| GUI-174 | Query a device with verified TD_GETGEOMETRY or READ CAPACITY(10) | Reported capacity displayed; physical Use selection enabled |
| GUI-175 | Query a driver with no media, failing geometry or INQUIRY only | Unknown capacity; physical Use selection remains disabled |
| GUI-176 | Query a unit in Partition mode | Partition scan requires verified capacity; existing double-bank list remains safe |
| GUI-177 | Main window | M1.41 layout unchanged except version text `Dolly M1.42` |

M1.42 code not cross-compiled or WinUAE-tested; no real media writes enabled.

## AK. M1.43 — validated device geometry and query provenance

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-178 | Physical Source, valid TD_GETGEOMETRY | Capacity accepted only with power-of-two sector size 128–65536 bytes |
| GUI-179 | Unsupported/invalid TD geometry, supported SCSI READ CAPACITY(10) | SCSI probe supplies verified capacity and size |
| GUI-180 | Invalid sector size in both queries | Unknown capacity and Use selection disabled |
| GUI-181 | Geometry available but no SCSI INQUIRY name | Device info shows sector size and whether TD geometry or SCSI capacity supplied it |
| GUI-182 | Main Dolly window | Same approved M1.41 geometry, `Dolly M1.43` SHINEPEN label |

Source changes not yet cross-compiled or tested in WinUAE. Device selection is not permission to perform writes.

## AL. M1.44 — Physical device information (read-only)

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-183 | Source picker / Physical, before Query | Three rows under LISTVIEW; Geometry says `Press Query` |
| GUI-184 | Query device with TD_GETGEOMETRY | Device name and size retained; Geometry says `N B/sector \| TD_GETGEOMETRY` |
| GUI-185 | Query device with READ CAPACITY(10) fallback | Geometry says `N B/sector \| SCSI READ CAPACITY(10)` |
| GUI-186 | Query fails or no capacity | Geometry says `Unavailable`; Use selection disabled |
| GUI-187 | Device/unit changes and picker reopen | Previous geometry not reused for a different unit; Query required again |
| GUI-188 | Partition mode and 640x256 screen | Partition details remain on third row and no overlap with LISTVIEW or buttons |
| GUI-189 | Main window | M1.41 layout remains frozen; SHINEPEN version reads `Dolly M1.44` |

Native cross-build and WinUAE tests remain pending; this is not media-write certification.

## AM. M1.45 — first native Information view

| ID | WinUAE check | Expected |
|---|---|---|
| GUI-190 | Select Information operation, Source Physical, press Start | Opens separate Dolly - Information; no synthetic Sheep Counter operation |
| GUI-191 | Query supported 512 B/sector physical unit | Shows queried device name, capacity and source of geometry |
| GUI-192 | Drive with valid RDB/MBR | Read-only scan lists up to 16 partition labels and reports declared partition count |
| GUI-193 | Unsupported/failed RDB/MBR or sector size !=512 | Explicit unavailable/unsupported message, not a fabricated partition list |
| GUI-194 | Logical/File source selected | Explicit not-yet-supported Inventory notice; never opens guessed physical unit |
| GUI-195 | Close Inventory and reopen | Fresh Query; no stale list nodes or geometry |
| GUI-196 | Quit while Inventory open | Inventory gadgets/window released before closing libraries |
| GUI-197 | Main window and picker | Approved M1.41 layout unchanged; only build label M1.45 |

This code has not been cross-compiled or tested in WinUAE. Device reads occur only after pressing Inventory Start and are limited to the existing read-only query/partition scanner. Partition labels and RDB fields are *declared metadata*, not independently verified filesystem state.

### M1.45 regression — empty partition list (WinUAE screenshot)

A verified device (`scsi.device` unit 0, UAE-IDE image) returned `RDB: 0 partition(s) declared`, but the initial Inventory LISTVIEW showed repeated `0:` and corrupted text. The fix skips LISTVIEW creation when the validated partition count is zero and paints `No partitions to display` as ordinary text. A nonempty LISTVIEW is now explicitly noninteractive and retains its view-owned nodes for its entire lifetime. Validate both zero-partition and actual multipartition disk images in WinUAE; the latter remains unverified. No source or disk data is changed.

### M1.45 regression — confirmed four-partition image, incorrect zero output

User confirmed the tested UAE-IDE image has four partitions. Initial screenshot displayed four list entries as `0:` with damaged captions and `RDB: 0 partition(s) declared`. Thus the earlier empty-list hypothesis was wrong and did not explain the defect. The native inventory renderer used `%u` for its list indices/count while existing working Amiga GUI code uses `%lu` with `(unsigned long)`; the affected formatting is now consistent with the working code. Added diagnostic `INVENTORY:` lines for scanner result/count and each raw partition label in the Amiga Shell. RDB/MBR default partition labels also use `%lu`. Re-test the same four-partition disk: require count 4 and all four correct labels before closing the incident. If raw diagnostic labels are also corrupt, the partition parser needs a separate correction; never misreport the medium as empty.

## AN. M1.46 — Information: selected partition details

| ID | WinUAE test | Expected |
|---|---|---|
| GUI-198 | Open four-partition UAE-IDE HDF, Inventory | Four correctly named entries; initial prompt on right |
| GUI-199 | Click each partition | Selection remains active; right panel updates without a new disk read |
| GUI-200 | RDB DOSx/PFS/SFS partition | Hex and escaped ASCII DosType, declared filesystem name, Bootable, Automount, signed BootPri, MaxTransfer and Mask |
| GUI-201 | RDB short DosEnvec | Missing optional values displayed as unavailable, not zero |
| GUI-202 | RDB cylinders and block size | Low/high cylinder, filesystem block bytes, SectorPerBlock and partition size (bytes below 1 MiB, otherwise whole MiB) |
| GUI-203 | MBR image | Declared type code/name, role, active flag, LBA range, sector count and size |
| GUI-204 | Refresh/close/reopen | Selected row and text stay consistent; no stale gadgets |
| GUI-205 | Main Dolly window | M1.41 approved layout unchanged, SHINEPEN build marker Dolly M1.46 |
| GUI-206 | Resize Information with a selected MBR or RDB row | Driver, Unit, Geometry, Disk Name and the partition count stay at the top. The list scales, the selection stays visible, and the buttons follow the bottom edge. |

M1.46 Release cross-build passed with `-m68000 -noixemul`.
`m68k-amigaos-objdump -f` identified `dolly-two-window-demo` as Amiga
format with architecture `m68k:68000`. WinUAE checks GUI-198 through
GUI-205 are pending.
The ten native console test executables and `dolly-native-smoke --selftest`
passed in vamos with CPU 68000 and 512 KiB of emulated RAM. That run used
vamos library emulation and did not exercise GadTools or real Chip RAM.
In FS-UAE 3.1.66, Dolly opened on an emulated A600 with Kickstart 2.05
37.350, Workbench 2.05 and GadTools 37.110. Inventory opened for the
logical source DF0:, displayed the unsupported-source status, closed
and reopened, and Dolly exited with code 0. A separate read-only UAE-IDE
HDF prepared with AmiPart exposed DH0–DH3 on `scsi.device` unit 0. All
four rows displayed the expected DosType, BootPri, MaxTransfer, Mask,
block geometry and cylinder range. In a second read-only HDF, the DH3
PART checksum covered a shortened DosEnvec ending at index 12. The
four optional fields showed `unavailable`; cylinder range and size
were still visible. Closing and reopening Inventory restored all four
rows with no selection. On a separate read-only MBR image at
`scsi.device` unit 1, Inventory showed one partition of type `0x83`
and size 4 MiB, marked the RDB-only fields as absent from MBR, and
disabled **Backup RDB**. The AmigaOS 2.04 run remains pending.
The view uses a saved, bounded read-only scan result; selection never sends
additional device I/O and all displayed RDB fields are *declared* metadata,
not an assertion about active filesystem/controller configuration.

### Information RDB backup

On the same FS-UAE A600 with GadTools 37.110, **Backup RDB** opened the
ASL save requester and saved to the selected `DOLLYTEST:` drawer. The
2,560-byte output matched the source HDF byte for byte across all five
reserved sectors. Cancelling the requester returned to Inventory.
Selecting the existing destination again was refused and preserved the
first backup.
A host run of the native scanner with mock Exec/DOS and UBSan also
covered a short write, an RDB reserved area overlapping a partition,
and an MBR-only disk. The backup call failed in all three cases.

After adding MBR export, selecting the read-only MBR disk in FS-UAE
showed **Backup MBR** and disabled **Restore MBR**. The file saved via
ASL was exactly 512 bytes and matched LBA 0 byte for byte. Switching
to the RDB disk showed **Backup RDB** and disabled **Restore RDB**.
The resulting RDB backup still matched all five reserved sectors.

The expanded Inventory view was checked in FS-UAE on AmigaOS 2.05.
The MBR fixture showed active primary `0x07`, extended `0x0F`, unknown
`0x99` and FAT32 LBA `0x0C` entries with their LBA ranges. The extended
container was listed without traversing its contents and disabled backup.
The RDB fixture showed `DOS\7` as FastFileSystem (long filenames),
`DOS\1` as FastFileSystem and `PFS\3` as ProfessionalFileSystem 3.
The shortened DosEnvec still showed the DosType as unavailable.

On the same A600, shrinking the MBR and RDB Inventory windows kept the
selected row, header and details visible. The list grew again when the
RDB window was enlarged. The footer buttons tracked the window edge,
and the partition count appeared only in the list heading.

The reordered header was verified in FS-UAE at the actual Inventory
limits of 504×230 and 640×256 pixels, using the same selected MBR row.
SCSI MODE SENSE reported 130 cylinders, 4 heads and 63 sectors per
track. Capacity remained 32,760 sectors of 512 bytes in both views.

The experimental right-hand LISTVIEW was tested with GadTools 37.110
in FS-UAE. Right Amiga+C copied the selected MBR detail to the actual
guest clipboard. Reading unit 0 returned a valid FTXT/CHRS clip with
`Last LBA: 24287`. At minimum window width, a clipped role row still
returned the full text `Role: Extended | Active: No`.

With click-to-copy enabled, clicking the geometry row, the extended
partition and its Last LBA detail separately put each full row on
clipboard unit 0 without a keyboard shortcut. The partition and
details lists aligned above the shared recessed status box.

### NSD writes across 4 GiB

A MC68000 test program called Dolly's destination adapter under FS-UAE
on an emulated A600 with Kickstart 37.350 and a disposable sparse 5 GiB
hardfile on `uaehf.device` unit 0. The driver advertised the required
commands. A verified 1 KiB write at 0xfffffe00 and a verified 512-byte
write at 0x100000200 both succeeded. On the host, the three written
sectors matched their patterns and the first two sectors retained their
canary. This exercises the actual driver and Dolly's block write adapter.
The complete Copy and Restore workflows across the boundary still need
end-to-end coverage.

The classic image size check was also exercised through the FS-UAE
directory filesystem on the same A600 configuration. It reported a
1,024-byte RAW file correctly and rejected both a sparse 5 GiB file
and a sparse 4 GiB + 1,024-byte file. The latter checks that a large
file does not pass as a small image after a 32-bit wrap.

### Create Image warning and split output

MC68000 build and all 36 host tests passed. An A600 / Kickstart 37.350
FS-UAE probe used the native staging and write code, with a synthetic
source, mocked volume information and warning decisions, and reduced
split thresholds. It published a three-part RAW image and a three-part
compressed DOLY image. The host verified RAW bytes, DOLY FORM lengths and
starting LBAs, and checked that cancellation left no output. The probe
also verified that a small RAW image still publishes as a single file
without a size or free-space warning. The full-size GUI pathway remains
to be tested.

### Restore split IFF DOLY

The host manifest test covers a logical image larger than 4 GiB, the final
partial part, incorrect order and geometry, and malformed manifests.
A POSIX shim for AmigaDOS exercised the native source adapter with a
three-part compressed IFF DOLY fixture. It verified cross-part reads,
missing-part rejection, handle cleanup, and a damaged chunk stopping
validation before the first destination write callback. All 36 host
tests passed. The MC68000 build and end-to-end GUI Restore in UAE remain
unverified because the build environment ran out of disk space.

### Numbered multipart files

The portable test covers MSET v2 writes and reads for each part, including
the short final part, and rejection of damaged numbering metadata.
The AmigaDOS shim exercised opening part 3/3, redirecting to the matching
first part, resolving a missing part on another volume and reading bytes
across part boundaries. Native MC68000 compilation and the ASL/requester
flow in UAE remain unverified due to the full build environment.

### Native build and multipart read follow-up

After reclaiming workspace space, the full `dolly-two-window-demo`
MC68000 build succeeded. The rebuilt application opened its main window
in FS-UAE 3.1.66 on an A600 with Kickstart 37.350. A separate native
probe ran the current Restore source adapter against the real AmigaDOS
folder filesystem, with test substitutes for the dialog and ASL choices.
It opened part 3/3, switched to the first part, identified missing part
2/3, opened it from an alternate drawer and verified bytes across a
part boundary. The probe exited with status 0. Host CTest passed 36/36.
The interactive ASL presentation, the write-retry path in UAE and a
complete destructive Restore to disposable media remain to be tested.

### Multipart Restore to a disposable HDF

A native MC68000 probe in FS-UAE 3.1.66 (A600, Kickstart 37.350)
used the current multipart source adapter, Restore transfer engine,
and verified device writer. ASL and confirmation choices were stubbed.
A corrupt chunk checksum in part 2/3 blocked the source with zero
write callbacks. A clean three-part set with part 2/3 in an alternate
drawer was validated and restored through `uaehf.device` unit 0 in
three 1,536-byte batches with readback verification. The host compared
the entire destination HDF byte for byte, including both guard regions.
The control HDF was unchanged. This exercises the native transfer
path independently of the main window's interactive preflight.

### Native retry of a split output part

An MC68000 probe under FS-UAE on A600 / Kickstart 37.350 ran the
current image staging and retry code with real AmigaDOS files and
two mounted directory volumes. Test-only limits forced a three-part
image from nine synthetic sectors. The probe injected a short write
during part 2/3, selected the second volume through a scripted chooser,
and observed a rewind to the first sector of the failed part. Part 1/3
was published on the original volume, and parts 2/3 and 3/3 on the
replacement volume. The host verified all payload bytes, part numbering,
set ID, manifest and chunk checksums, and absence of incomplete files.
The chooser and warning actions were scripted. Host CTest passed 36/36,
including regression coverage for operation-progress rewind.

### Desktop Fast compression above 4 GiB

On Linux, `dolly-image split --fast` converted a sparse 4 GiB + 1 KiB
RAW fixture into 17 IFF DOLY files occupying approximately 72 MiB.
`dolly-image verify` decoded and verified all 4,294,968,320 bytes.
An independent PackBits decoder verified distinct sector patterns at
offset zero, immediately before 4 GiB, and in the two sectors above it.
A separate three-part Fast set passed the native Restore source probe
in FS-UAE on A600 / Kickstart 37.350. Host CTest passed 37/37.

The Linux large-image fixture also completed the reverse operation
with `dolly-image join --sparse`. The rebuilt RAW had the full logical
size of 4,294,968,320 bytes and used 36 KiB of disk blocks on the test
filesystem. A byte-for-byte `cmp` found no differences across the
entire image. The CLI regression covers leading, internal and trailing
zero runs as well as a wholly zero image. Host CTest passed 37/37.

### Restore source preview

The MC68000 build passed with the image-header preview. A native probe
under FS-UAE (A600, Kickstart 37.350) reported part 16/17 and the full
decoded size of 4,294,968,320 bytes for a real numbered file. It rejected
the same file with a damaged manifest CRC and retained the HDF size hint
for a flat file. The probe verified the text produced by the preview
function. Interactive ASL selection was not part of that probe.

### Incremental IFF DOLY Restore validation

The MC68000 build passed. A native FS-UAE probe on A600 / Kickstart
37.350 opened a three-part set with valid metadata and a corrupt data
chunk in part 2/3. The Restore validation advanced by 1,536 bytes,
identified part 2/3 and stopped with zero write callbacks. The host
compared the writable target HDF against its original bytes and found
no changes. A clean three-part set, with part 2/3 selected from an
alternate drawer, passed validation and restored all 4,608 bytes in
three verified batches.

The portable regression asserts that opening a lazy reader reads one
prefix and that sequential verification of each test chunk takes at
most three backend reads, including a possible IFF padding read. It also
checks seeking back across the sparse index boundary. Pause, Stop and
the two graphical progress displays were not driven by the native probe.

### Read-only FFS Clone and resize analysis

The host regression uses a synthetic partition starting above 4 GiB
with a bitmap-extension block. It checks the exact used and out-of-target
counts and rejects invalid bitmap state, duplicate metadata, a repeating
extension, metadata marked free and a page with a bad checksum.

An independent formatted DOS/3 fixture created with AmiPart started at
byte 4,644,864,000 in a sparse 5 GiB HDF. Dolly and AmiPart both reported
37 of 131,040 blocks occupied and block 65,554 as the highest occupied
block. For a target of 49,152 blocks, Dolly reported 35 occupied blocks
outside the target and an in-place floor of 65,555 blocks. This floor
retains current metadata positions. Host CTest passed 38/38.
The MC68000 build passed with the analysis entry point. The interactive
requester and source inhibit flow were not exercised in UAE for this feature.

The growth planner is covered for a free root slot, a slot occupied by
data, a slot occupied by metadata and a root in the added range. Tests
also cover bitmap extension growth. In a comparison on a disposable
copy of the DOS/3 fixture, AmiPart grew the partition from 131,040 to
262,080 filesystem blocks. Its new root pointer (131,040) and bitmap
chain (33 to 65 pages, one extension throughout) matched Dolly's plan.
AmiPart left the bitmap marked for revalidation, and this comparison
only inspected its resulting metadata placement.

The read-only bitmap placement plan assigns the 32 new pages of the
same DOS/3 fixture to blocks 131,041 through 131,072, skipping the planned
root at 131,040. The host regression also checks page and extension
ordering and rejection of a tail with only one free block when a new
bitmap page and extension are both required.

The FFS bitmap generator passed tests for a moved root in the source
or in the added area, preservation of the old root and other allocations,
new metadata reservations, final-page masks, in-place buffer reuse,
and rejection of a damaged input checksum. The read-only preview also
succeeded on the formatted DOS/3 fixture above 4 GiB.

### DOS/5 and DOS/7 Clone and resize qualification

Use disposable RDB hardfiles with matching DosTypes, zero sector origin,
no preallocated end blocks, and 512-byte sectors and filesystem blocks.
Keep a SHA-256 baseline for the source, RDB and bytes outside the selected
destination. Run each write case against a clean copy of its fixture.

| Layer | Scenario and acceptance | Result |
|---|---|---|
| Host | Grow and shrink DOS/5 and DOS/7, including bitmap extension removal and relocation. Read back the root, bitmap, parent pointers, directory-cache chain, long name and external comment. | Passed in `ffs_bitmap_analysis`. |
| Host | Reject missing, free, cyclic or inconsistent DOS/5 cache blocks and a conflicting DOS/7 signature or allocation count. Recheck the existing boot payload, bitmap corruption and occupied-tail guards. | Passed. |
| Native module | On emulated MC68000, discover and load ABI 11 revision 4, then plan, stage, write, reopen, verify and unload for both growth and shrink of each variant. | Passed for all four combinations using vamos. |
| Native module | Supply 4096-byte sectors, nonzero sector origin or end preallocation. Corrupt the DOS/5 root cache checksum or the DOS/7 allocation count. No output file may be created. | Passed for both variants using vamos. |
| Independent image checks | Format each source with amitools 0.8.1. Grow a 4,000-sector volume to 6,400 sectors and shrink a fresh copy to 3,200. Verify multiple DOS/5 root cache blocks, the DOS/7 allocation count, the external comment, file SHA-256 and source SHA-256. Add and read back a new file on each clone. | Passed for all four combinations using xdftool and an independent metadata check. |
| AmigaOS GUI and handler | Run all four cases with a compatible native handler. Exercise both Partition and Logical device selection and a mounted destination. Cancel at Warning Review and check that all sectors match, that source Inhibit is released and that Start works on retry. Approve a second run and verify the destination extent, source, RDB and surrounding bytes. | Pending a bootable AmigaOS installation with both handlers. |
| AmigaOS remount | Confirm the reported capacity and free space after mount, run the available filesystem checker, read the nested payload, enumerate the DOS/5 directory, inspect the DOS/7 name and comment, then create and reread a file after reboot. Exercise post-copy rename and mounting. | Pending a compatible native handler. |
| Regression | Retest equal-size Smart Copy for DOS/1, DOS/3, DOS/5 and DOS/7. In the same emulator batch, verify startup discovery with modules present and missing, plus one Smart Copy and one resize per SFS and PFS/3 module. | Host regressions and module harnesses passed. Interactive AmigaOS batch pending. |

Use AmigaOS 3.x with a directory-cache-capable handler for DOS/5 and
AmigaOS 3.1.4 or newer with a long-name-capable handler for DOS/7.
The host and vamos results cover the binary module and disk structures.
The Intuition workflow, device mount lifecycle and native filesystem
handlers are tracked separately in the pending rows.

### FFS resize with 1024-, 2048- and 4096-byte filesystem blocks

The host regression exercises growth and shrink for DOS/1, DOS/3, DOS/5
and DOS/7 at each block size. It checks the root location, root directory
parent references, boot-sector pointer, unchanged payload, and refusal
when the reserved area contains a nonzero byte after the first two
physical sectors.

All 24 native plugin cases passed under vamos on the emulated MC68000.
Amitools 0.8.1 formatted the test volumes, and independently reopened
each clone after the plugin staged and verified it. The tests compared
source and payload SHA-256, checked the DOS/5 root cache and DOS/7
allocation counter and external comment, then added and read a file on
each clone. Source images had 512 filesystem blocks and the clones had
768 or 384. These are flat-image and plugin tests.

Add these widths to the AmigaOS RDB and handler batch. Use 512-byte
native sectors with `de_SectorsPerBlock` set to 2, 4 or 8. Check the
live range before copying and verify mounting and filenames after the
write. Test both 512-byte and wider filesystem blocks on the same
controller. End-to-end RDB and handler results are pending.

### SFS/0 with 2048- and 4096-byte filesystem blocks

The host allocation regression includes Smart Copy ranges, clean
transaction validation, relabeling, growth, shrink, bitmap expansion,
occupied-tail refusal and recycle-bin omission at both widths. The
recycle fixture reaches the last slot of a leaf in a multilevel object
index and verifies that the source and retained records remain intact.

AmiPart at revision `0f77f10` formatted two SFS/0 version 3 RDB
fixtures. The MC68000 module in vamos planned, staged and verified
Smart Copy, growth and shrink at both widths, relocating the destination
to a different absolute offset. AmiPart SHRINKINFO accepted the output
bitmaps, and the source HDF hashes remained identical. These six cases
use formatter images. The separate AmigaOS batch still needs handler
mount, remount, and file readback on populated RDB volumes. Use 512-byte
device sectors with sectors-per-filesystem-block set to 4 or 8.

### OFS resize with DOS/0, DOS/2, DOS/4 and DOS/6

The host regression covers every DOS/0 through DOS/7 variant at 512-,
1024-, 2048- and 4096-byte filesystem blocks. It also checks refusal of
a DOS/4 root cache with an incorrect parent and a DOS/6 root with an
allocation count that disagrees with the bitmap.

Amitools formatted and populated flat OFS images at each width. All 32
native plugin cases passed in vamos on the MC68000. Independent
readback verified the nested file contents and source SHA-256, checked
the DOS/4 root cache chain and the DOS/6 allocation count and external
comment, then wrote and read another file on each clone. Source images
had 512 filesystem blocks. Growth produced 1088 blocks and shrink
produced 448.

The AmigaOS batch should test both resize directions on RDB partitions
with a handler that supports the selected DosType and block width. Check
destination mount and file readback, including the long name and
external comment for DOS/6.

### Destination RDB plan for filesystem-aware copy

The host test stages a change from DOS/1 at 512 bytes per filesystem
block to SFS/0 at 1024 bytes. It compares all 512 bytes of the proposed
PART, including its checksum, and checks that different extents,
`de_SizeBlock`, reservation settings and misaligned layouts are rejected.
It also checks an exact PFS/3 handler lookup, an absent DosType, a cyclic
LSEG chain and a segment outside the reserved area.
The host test reverses the proposed PART change and compares all 512 bytes
to the original, including the checksum.

The Exec mock exercises the same single-PART commit used by Apply RDB
and its reverse through Restore RDB. Fifteen cases cover a successful
commit, busy or changed media before writing, an unavailable CMD_UPDATE,
DMA rejection, short writes, failed flush or readback, a successful
read that returns no data, a mismatch during the final verification,
and failures that prevent or invalidate a rollback. A reported rollback
requires a byte-for-byte reread of the entire original reserved area.
The mock checks that no write targets an LBA other than the selected PART.

The same mock checks the read-only snapshot comparison used before
dismount and recovery backup. It accepts an unchanged prefix, detects a
PART change and a checksum-preserving LSEG payload change, and rejects a
successful-looking read that leaves the DMA buffer unchanged.

In the next AmigaOS batch, select RDB partitions with mismatched
DosTypes for Smart Copy and Clone and resize. Check Warning Review
with a valid handler, a missing handler and a damaged LSEG chain.
Repeat with different sectors per filesystem block and with the
destination selected as a logical device. Close each review, confirm
that Start is available again, then compare the entire source and
destination HDFs with the SHA-256 baselines. This check is pending.

On ROM scsi.device with separate test units, record the target's
reserved RDB bytes before applying the plan. Cancel during the delay
and in ASL, and reject a recovery path on the destination unit. Verify
that these cases issue no writes. Confirm a second run with a recovery
path on a different unit. Compare the backup to the original reserved
area and check that only the selected PART checksum, DosType and
sectors-per-block words changed. Reselect the partition and run the
filesystem-aware copy. Check mounting and booting as applicable.
In a separate run, change a reserved sector while the review is open and
confirm that Apply RDB stops before writing or saving a recovery image.
In a separate run restore the saved RDB before starting the copy and
verify exact recovery. Also repeat fault cases where the emulator can
inject write, flush or readback errors. The interactive AmigaOS tests
are pending.

### Smart Copy write path

Host regressions validate the exact bitmap ranges for DOS/0 and DOS/3
and exercise the shared copy engine with a hole between write batches.
The engine rejects overlapping plan entries before issuing a write.

A host-side write and readback on a disposable HDF used the formatted
DOS/3 fixture above 4 GiB. An independent bitmap walk verified all
37 copied blocks byte for byte. All 131,003 free blocks retained their
initial pattern, and the destination RDB bytes stayed identical.
Native driver write, mount handling and the Warning Review flow still
require an interactive WinUAE test.

### Post-copy name conflicts

Host regression checks PART and OFS/FFS root names, checksum validation,
name mismatch and unformatted metadata. A disposable DOS/3 HDF with a
partition above 4 GiB exercised both updates. `DH0 → DH0_0` and
`DollyFFS → Copy_of_DollyFFS` reread with valid checksums, and bytes
outside the name and checksum fields remained unchanged. WinUAE
verification still needs to exercise both independent choices and the
subsequent remount with both disks attached.


The user confirmed Smart Copy in WinUAE on the previously tested
system HDFs. After disconnecting the source HDF, AmigaOS booted
successfully from the copied target. The subsequent fix for empty DOS
nodes awaiting shutdown still needs a WinUAE regression run.

### Cancel during transfer preparation

In FS-UAE on an A600 configuration, the preceding published build
opened Warning Review for a sector copy from a formatted UAE-IDE unit
to a blank unit. After approval of destination I/O settings and one
source inhibit, Cancel returned to the main window with
`Transfer cancelled.` and Start enabled. Both HDF checksums matched
the pre-test state. The reported WinUAE freeze did not reproduce in
this narrower test.

The updated path restores focus, displays the cancellation phase
before cleanup, and suppresses DOS media requesters during uninhibit.
WinUAE still needs a regression run that cancels the same warning
as the original report, including the late Driver access warning if it
appears after the destination handle opens.

### Volume label write after Smart Copy

The host Exec mock exercises the post-copy read/modify/write path for a
volume root block at an offset within a destination partition. It checks
the destination LBA, CMD_WRITE, CMD_UPDATE, CMD_READ and the new label
with its checksum. The native MC68000 target builds with reduced
requester stack use and distinct status messages for metadata
validation, the verified write, and source reactivation. Reproducing
the reported WinUAE HALT3 at the original confirmation is still open.


### Post-copy completion and retained destination handler

A WinUAE report showed Dolly stuck with Copying sectors at 99% after
volume label confirmation while the rest of the system remained
responsive. The test build now redraws 100% before the metadata review,
shows each finalization phase, and avoids retrying synchronous ACTION_DIE
on an inhibited destination handler after writing. Dormant DOS nodes
can still be removed. If a live handler remains, the status reports that
a reboot is needed to remount it. The original WinUAE case still needs
verification.

WinUAE confirmed successful Smart Copy finalization and an accessible
`Copy_of_Test` destination volume on `scsi.device` unit 1 after reboot
with RDB mode enabled. The readback with RDB mode disabled contained
an additional 256 KiB virtual RDB, followed by the original HDF
byte for byte.

Post-Alpha 3.5 regression for the consolidated name review. Clone a
disposable disk with both a duplicate device name and a duplicate
volume label. Choose Rename for one group and Keep for the other.
Check both names after reboot. Repeat with the opposite choices.
Finally, choose Rename for the first group and Cancel on the second.
Both names should retain their original values and the copy should
still finish. This review does not require the future mounting backend.

Development mount regression. Copy compatible OFS/FFS partitions with
both disks attached. Test disabled mounting, accepting a new label and
mounting, retaining the conflicting label, and leaving a handler
registered on the same target extent. For a whole-disk copy also test
an unformatted partition and one with RDB automount disabled.
Check AmigaDOS device name, mounted volume label and source visibility
after each run. A mounting failure should leave the copy result
successful and report the skipped partition separately.

The existing 100 MiB WinUAE fixture has DOS/3, an FFS 47.4 header and
patch flags 0x190 in RDB. The target metadata passes the static
requirements for the prototype. Verify that the running AmigaOS also
has a matching resident DOS/3 handler and that no old target DOS entry
remains. The runtime mount regression is pending.

The Settings regression for the mount default covers Save and reopen,
a fresh operation with the checkbox preselected, overriding that
choice for one operation, and cancellation without changing preferences.
PRHD version 6 is rejected according to the existing compatibility
policy. Verify these UI cases in WinUAE.

The FFS growth preview now builds a checksummed prospective root in
memory. Host fixtures check preservation of existing bitmap references,
creation of the first bitmap extension pointer, rejection when space
is insufficient and in-place buffer use.

The read-only FFS growth preview also generates bitmap extension blocks.
The host test fills the last existing extension, links it to a new
extension, and checks the new page reference, zero-filled unused
slots and chain terminator byte for byte.
A read-only run on the supplied DOS/3 HDF projected growth from 204,120
to 819,200 filesystem blocks. It generated the preview with 151 added
bitmap pages and one added extension.

The FFS growth preview regression covers both 512-byte boot sectors. It
checks root-pointer relocation, carry-aware checksum calculation, preservation
of an invalid boot checksum and rejection of a root outside the target.
The read-only DOS/3 HDF preview also completed for a 400 MiB target.

The read-only FFS root relocation regression covers a directory and a file
in the same hash chain, plus rejection of a cycle, a duplicate reference,
an incorrect parent and a free block. The DOS/3 HDF preview for a 400 MiB
target validated 27 direct root entries.

The full FFS bitmap growth preview test checks the allocation bit for
the new root on an intermediate bitmap page and the adjacent free bit.
The DOS/3 HDF preview for a 400 MiB target built 152 affected pages,
including 151 new pages.

The FFS shrink preview tests reuse of a detached bitmap page and a
detached bitmap extension for the new root. They check the resulting
free-block count and verify that a retained bitmap page still blocks
root placement.

The host `resize-ffs` prototype grew the DOS/3 partition from the supplied
HDF to 400 MiB and shrank it to 95 MiB. Amitools 0.9.1 found no errors or
warnings in either output. All 1,178 directory entries and the file
content hashes matched the source. The source HDF SHA-256 was unchanged.
An independently formatted DOS/1 image also passed the shrink check and
file readback. The host regression covers output collision protection,
an unsupported boot payload, and the serialized root and parent pointers.

The native Clone and resize integration cross-builds for MC68000.
The host CLI exercises the same virtual resized source as the Amiga
transfer. Its DOS/3 results at 400 MiB and 95 MiB were byte-identical
to the independently checked images from the host patch prototype.
Native transfer, Warning Review and remount testing in WinUAE remain
pending.

### WinUAE cancellation retest before the destination mount build

The tester cancelled Clone and resize on the first preflight warning,
started again, and cancelled on the second warning. Dolly stayed
responsive and could start the operation again after both cancellations.
On the third attempt, the tester approved both warnings and the transfer
completed. The destination mounting option was left unchecked.
Automatic mounting remains to be verified with the destination mount
test build.

The Alpha 3.6 destination mount test build successfully dismounted EX0:
in the reported WinUAE configuration. Transfer completion and automatic
mounting in that run were pending when the result was reported.

The tester confirmed that the Alpha 3.6 destination mount test build
dismounted EX0: and automatically mounted the destination partition
after Clone and resize in WinUAE.

The raw-write review is shared by Sector-to-sector, Smart Copy, Clone
and resize, and Restore Image. The whole-device review lists detected
OFS/FFS volumes and also lists other mounted volumes in the overwritten
range. Restore RDB now uses the same automatic dismount after its final
timed approval. Its metadata-only scope, required recovery copy and
mandatory readback verification remain in force. The revised Restore RDB
flow still needs a WinUAE run.

The desktop shrink writer relocated a retained bitmap page and its
extension from blocks 102901 and 102900 into blocks 2 and 3. Amitools
0.9.1 fsck and file readback passed at 102514 blocks. At 102500 blocks,
fsck passed after correcting the validator's final bitmap word mask to
cover in-range bits. The output bitmap was unchanged by that check.
The input SHA-256 and the file payload matched after both runs.
The portable regression verifies both the opt-out and opt-in paths.
Native Clone and resize now opts in after Warning Review. Regression
coverage confirms that moving a different page changes the plan
fingerprint, and that preview and output produce the same fingerprint.

For native relocation tests, use disposable RDB hardfiles and attach
them through `uaehf.device` so the driver exposes the full image extent.
Place a 103000-block DOS/3 filesystem at LBA 32 in the source with a
retained bitmap page at relative block 102901 and its extension at
102900. Disable source automount in RDB before boot. In FS-UAE with
Kickstart 37.350, allowing the source to mount changed its bitmap
placement before Dolly started. Use a blank 102500-block DOS/3
destination partition at LBA 32 with automount also disabled. When the
blank destination was registered as `RT0:NDOS`, its handler returned
DOS error 209 (`ERROR_ACTION_NOT_KNOWN`) for `ACTION_DIE`, and Dolly
blocked the operation before writing. Select both offline partitions
by device and unit, then start Clone and resize. Warning Review should
show one page and one extension moving into blocks 2–3. After the copy,
check the destination root and bitmap references, compare the payload,
and verify the destination RDB and complete source image against pre-run
hashes.

On the default Shell stack, the preflight hit MC68000 exception 3
before Warning Review. The transfer preflight and its destination
reader alone have stack frames of 2792 and 800 bytes respectively. The
same binary finished the clone when launched with a 32 KiB stack.
The native partition matched the desktop output byte for byte. The
new root was at block 51250, the relocated bitmap page at block 2, and
its extension at block 3. The source and target RDB hashes and the
payload comparison passed, and Amitools fsck accepted the filesystem with
the final-word mask correction described above.
Dolly now provides a 32 KiB stack through Exec V36 `StackSwap` if the
launcher's allocation is smaller and restores the original stack on exit.
The rebuilt MC68000 program completed the same clone from the default
Shell in FS-UAE (A600, Kickstart 37.350). The byte comparison, hashes,
and independent filesystem and file checks passed again. Closing Dolly
returned to the Shell with status 0.
Native relocation to a mounted filesystem remains to be tested in WinUAE.

### Registered NDOS destination in FS-UAE

On the A600 with Kickstart 37.350, attach a 4096-sector DOS/3 source
partition and a blank 6144-sector DOS/3 destination through
`uaehf.device`. Disable RDB automount for the source and enable it for
the destination. Select the source by partition and the destination by
its registered DOS device (`RT0:`). Clone and resize should complete
with the handler inhibited if it rejects `ACTION_DIE` with DOS error
209. Accept the label change and select **Mount destination volumes**
in the final summary.

Workbench published `Copy_of_CloneSource` without a reboot. The source
and destination RDB hashes matched their pre-run values. The copied
partition matched the desktop resize output apart from the renamed
root block, and the payload matched byte for byte. Amitools fsck
passed with the final-word mask correction described above.
The rebuilt program reported `Mounted: 1`. A second attempt against
the now-mounted volume showed the timed overwrite warning. Its handler
again returned error 209, and Dolly blocked the write. The full
destination image hash matched its value before the attempt.

### Partition isolation on one device unit

In FS-UAE on an A600 with Kickstart 37.350, attach one RDB hardfile
through `uaehf.device` with three DOS/3 partitions. Use an active
4096-sector source (`SR0:`), a blank 6144-sector automount destination
(`TR0:`), and an active neighboring volume (`NR0:`). Start **Clone and
resize** from `SR0:` to `TR0:` as logical devices. Dolly showed one
**Same unit** warning. After approving the new label and enabling
mounting, it reported `Mounted: 1`. AmigaDOS listed the source, the
neighbor and the copy as mounted. The RDB, source and neighboring
partition hashes matched their pre-run values. The target matched the
desktop resize apart from the renamed root block, and filesystem
validation and file readback passed.

In a second hardfile, place `restore.raw` on the mounted `ARC0:`
partition and select the separate, blank `TR0:` as the destination.
**Restore Image** showed one **Same unit** warning and copied all
4096 sectors. The target matched the RAW image byte for byte. The RDB
and the partition holding the image retained their pre-run hashes.
Selecting `ARC0:` itself as the destination blocked Restore before
writing, with an explicit overlap message. The complete disk hash
matched the value recorded after the successful restore.

### Split image files on separate partitions

In FS-UAE on an A600 with Kickstart 37.350, generate a 2048-sector
DOS/3 image with two 1024-sector IFF DOLY members. Place `split.dly`
on `AR0:` and `split.001` on `PR0:` of the same `uaehf.device`
unit. Open the first member, then use the missing-part requester to
locate the second member. Selecting `PR0:` as the destination
blocked Restore before writing and preserved the full disk SHA-256.
Selecting the separate blank `TR0:` with the same relocated second
member showed one **Same unit** warning. Dolly validated both members,
wrote 2048 sectors, and mounted `SplitRestored` without rebooting. The
restored bytes matched the original image exactly. The RDB and both
partitions holding image members retained their initial hashes.

A separate native probe opened `PR0:split.001` without obtaining a
DOS lock. The file handle matched the DOS handler for `PR0:` and
did not match the handler for `AR0:` or the empty target partition.

### Operation summary in FS-UAE

On the A600 with Kickstart 37.350, Restore Image showed the full
source and destination, 2048 of 2048 sectors at 512 bytes and
1048576 bytes copied. The same summary offered **Mount destination
volumes**. The restored partition matched the input image and the
destination RDB retained its SHA-256.

Surface Scan of the same device showed LBA 0 through 2079, 2080
sectors processed, 1064960 range bytes checked, and zero errors and
retries. The result window used the existing Warning Review layout.

### Transfer timing and compressed output in FS-UAE

On the A600 with Kickstart 37.350, Create Image in **IFF DOLY / Fast**
read an 8224-sector RDB hardfile. The main window and Sheep Counter
both showed elapsed time and the live payload rate. **Pause** froze
the sector count and hid the live rate. **Resume** restarted sampling.
The summary recorded 9:25 elapsed, 8:07 of active transfer, and an
average payload rate of 8.4 KiB/s in emulated time.

The summary reported 4210688 input bytes and 73238 output bytes.
The output size matched the actual file. Decoding reproduced the
entire source, whose SHA-256 remained unchanged. The operation
session tests cover excluded preflight and pause time, a retry
rewind, a sub-second transfer and an unavailable clock.

### Progress caption with a larger font

In FS-UAE on an A600 with Kickstart 37.350, Surface Scan of a
synthetic RDB hardfile showed the fill, elapsed time, live rate and
percentage together in the main window and Sheep Counter on an
880 × 256 ECS Super Hi-Res public screen with Topaz 9. Sheep Counter
opened after the minimum-size calculation accepted an alternate
grid shape and drew all 192 tiles. The source hardfile SHA-256
matched after the test. At 640 × 256 the existing font-fit check
chose Topaz 8. Host tests cover the shared exact fit threshold for
the full caption, its reduction to elapsed time, and the
percentage-only layout.

The overlay was checked during a separate 30,001-sector scan on
the same screen. The fill used the entire interior width in the
main window and Sheep Counter. At 84% the main fill had reached
the rate text, with the remainder of the caption visible in the
unfilled area. Both areas use the same screen text pen.

### RAW image resumption from DLRP

FS-UAE on an A600 with Kickstart 37.350 used a synthetic 3,904-sector
RDB disk. A native test fixture retained the first 64 sectors and
wrote a version 1 checkpoint using the DLRP writer. After restarting
with the production binary, **Project → Resume image...** verified
the prefix, reported LBA 64 and published a 1,998,848-byte RAW file.
The output matched the source byte for byte, the source SHA-256
remained unchanged, and Dolly removed the empty staging drawer.
A second checkpoint with a one-byte change in its retained prefix
failed before publishing. The checkpoint and stage hashes were
unchanged. Host coverage includes HDF decoding, a truncated form,
CRC corruption, an invalid cursor, missing anchors and an unsupported
version.

The checkpoint save path was also checked with an injected write
failure after two committed batches and a 73-byte uncommitted tail.
Dolly trimmed the stage to 32,768 bytes and saved a valid DLRP. The
retained bytes matched the source prefix and an independent CRC
calculation confirmed the checkpoint.

### Single-file IFF DOLY resumption

Host tests cover uncompressed, Fast and Compact output. A resumed
container matches a fresh one byte for byte, and the regular reader
decodes the result. Prefix tests accept a header with no committed
chunks and reject an unaligned cursor, a bad chunk CRC and an
uncommitted tail.

The FS-UAE A600 test injected a 73-byte uncommitted tail after 64
sectors in Fast mode. Dolly saved the checkpoint, verified the
retained prefix, and resumed from LBA 64. The final FORM length
matched the published file size. The desktop tool verified and
decoded all 1,998,848 source bytes. A byte comparison and the
original source SHA-256 both matched.

### Version 2 Restore and sector-copy checkpoints

Host tests validate both checkpoint operations, CRC rejection,
inconsistent uncertain ranges, and 64-bit partition offsets. The
transfer tests simulate a partially written batch. They confirm
that the committed prefix and the uncertain range are checked
before writes, the replay starts at the committed cursor, and
readback is forced only for the uncertain batch when verify is
disabled. A mismatching prefix and an unreadable uncertain batch
both produce zero writes.

In FS-UAE on an A600 with Kickstart 37.350, sector Copy from
`uaehf.device` unit 1 to unit 2 and RAW Restore to unit 3 each
started from a completed 32-sector prefix and a 32-sector failed
batch with one sector already written. Warning Review showed LBA
32. Both completed 3,904-sector targets matched their sources
byte for byte. The source hardfile and source image SHA-256 values
were unchanged.

An A600 test harness also ran Restore from a single PackBits IFF DOLY
file and a two-member PackBits set. Each 224-sector destination had
32 committed sectors and one sector already written in the following
32-sector batch. The harness supplied confirmation for its disposable
targets while running the native checkpoint parser and transfer code.
Both finished destinations matched the decoded source byte for byte.
A separate target with a changed final anchor was blocked in preflight
and retained its complete pre-run hash.

### Alpha 3.7 public release build

The Release configuration passed all 38 host tests. The native
executable was built with libnix and `-m68000`. The executable format
reports `m68k:68000` and the AmigaDOS `Version FILE` command reported
`Dolly 3.7`. The same executable opened its main window in FS-UAE on
an A600 with Kickstart 37.350. See the separate operation fixtures for
transfer coverage.

### ShapeShifter media recognition

Host Restore tests cover HFS Standard, HFS Plus, HFSX, wrapped HFS
Plus, and an Apple Partition Map inside a nonzero destination extent.
They reject a truncated volume, an out-of-bounds embedded extent,
overlapping Apple partitions, and a data range that exceeds its map
entry. The tests also verify that Restore reports the detected endpoint
formats while requiring compatibility approval.

An independently formatted 4 MiB HFS Standard FileDisk was recognized
as HFS Standard. Its Disk Jockey Jr conversion was recognized as a full
Apple Partition Map disk. All 38 host tests passed and the Amiga build
linked for MC68000. GUI behavior in the emulator remains unverified.

### APM and Classic HFS follow-up: 2026-12-15

- WinUAE, AmigaOS 3.1, MC68000, isolated files only: rebuilt native
  `7aeccb8` copied an entire 160-sector APM disk to a 256-sector device
  and built another 160-sector APM disk from a 64-sector ShapeShifter
  DeviceDisk using a separate Macintosh driver template. Dolly verified
  all 81,920 bytes after each write. Full target hashes matched the
  previously qualified references, including the 49,152-byte unchanged
  tails. Both source hashes were unchanged. Host checks refuse a hybrid
  marker, unsupported block size, overrun and driver outside its entry.
- The earlier native WinUAE matrix also wrote a complete 43,460-sector
  disk from a flat Polish 8.1 FileDisk and a donated Apple driver
  template. ShapeShifter 3.12 cold-booted it as the sole Direct SCSI
  storage device with direct transfers enabled. The earlier whole-disk
  RAW export matched the source, including the driver and partition map.
  These are emulator results, not physical hardware qualification.
- The desktop `import-apple` regression tests now also check that the
  shared native/desktop composer rejects an APM driver template with
  either the MBR signature or an RDB marker in the reserved area before
  it produces output. The original source and donor remain unchanged.
  The existing pure-APM donor round-trip still matches both driver and
  volume byte for byte.
  In a separate WinUAE AmigaOS 3.1/MC68000 console replay the same shared
  code produced all 81,920 reference bytes from the known-good Macintosh
  driver donor, and rejected both markers overlaid on reads from that
  donor. All inputs were mounted read-only and independently hashed.
- The reconstructed Classic HFS shrink adapter reproduced the complete
  prior WinUAE reference hardfile exactly by shrinking a 5,024-sector
  source to 256 sectors. Both forks and the Catalog and Extents trees
  moved inside the new geometry. Both the reconstructed host adapter and
  Dolly's native `017aab6` Clone and resize GUI (WinUAE, AmigaOS 3.1,
  MC68000) matched the whole-disk reference. The GUI re-read all 131,072
  target bytes and audited the new HFS volume. Source, target RDB and all
  bytes outside the selected partition were unchanged.
- Independent Apple `fsck.hfs` detected damage in five full Classic HFS
  test images and accepted the repaired copies: linked-map free-node
  count, fragmented Catalog node count, first-continuation index key,
  fixed-slot Pascal key length and anchored single-leaf root. Originals
  remained unchanged. This is guarded repair of proved defects, not an
  arbitrary reconstruction of an inconsistent Catalog.
- Native Classic catalog-thread journal, WinUAE AmigaOS 3.2 and MC68000:
  the shared plugin/DOS adapter passed 11 console checks on two separate
  FFS hardfiles, including wrong journal, busy target, same volume,
  changed journal and a same-name replacement in the reopen gap. The
  actual Disk Vet GUI on a fresh pair of FFS hardfiles then repaired a
  flagged file-ID reference in place, saved the 2,180-byte journal on the
  other volume, undid the repair, cold-started WinUAE and finished the
  repair using the same journal. The three exported FileDisk states and
  the retained journal matched their byte references. No physical media
  was used.
- Native MC68000 conversion of the Polish Basic fixture in a synthetic
  Classic wrapper reproduced the already cold-booted HFS Standard
  reference byte for byte. An Apple-formatted populated wrapper and its
  extracted inner volume both reached alias validation and correctly
  refused an alias referring to a separate volume. No output was
  published for either negative case.
- A separate copy of the Apple-formatted wrapped volume had its one
  external alias regenerated locally in the Polish 8.1 Finder. The
  rebuilt converter produced a 35,417-sector HFS Standard FileDisk with
  both MDBs blessed to folder ID 18. An independent comparison checked
  81 catalog items, 131 exact forks and only the expected local-alias
  normalization in the remaining fork. ShapeShifter 3.12 cold-booted
  that sole FileDisk to the Polish Mac OS 8.1 Finder without any other
  Mac medium or manual blessing. This qualifies the copied Basic System
  Folder, not direct installation to HFS+ or a full optional install.
  With the optimized converter installed in WinUAE AmigaOS 3.1/MC68000,
  native replay matched all 18,133,504 bytes of that cold-booted FileDisk
  without changing the wrapped source or its existing reference copy.
- The default `abf1307` MC68000 build restored the second of two volumes
  from a separate APM image in WinUAE AmigaOS 3.2. The picker distinguished
  HFS Standard and wrapped HFS+; the Roman option converted the selected
  HFS+ volume and Dolly re-read and audited all 819,200 destination bytes.
  The whole target matched its expected reference and the source APM image
  matched its original hash. This was an isolated emulator test.
- The default MC68000 build now includes the qualified native HFS paths.
  The wrapper allocation scan checks groups of bits without permitting
  any hole; sparse tests cover both ends and bitmap sector crossings.
  A GCC `-O2` host microbenchmark of a 49,129-block wrapper measured
  2.8–3.2× faster header validation over three paired runs with an
  in-memory backend. The test is not a measurement of complete HFS
  conversion on Amiga hardware. A flat HFS+ header pair now takes two
  backend reads instead of three.

- Shared native pickers, WinUAE AmigaOS 3.1, PAL 640×256, Topaz/8:
  the `?` button selected a test `.device` from DEVS: through ASL,
  loaded it through the same probe as a typed name and showed units 1
  and 3. The physical picker showed device identity and a separate
  geometry/capacity line; the partition picker showed three complete
  lines, one prompt before Query, and accepted the first RDB entry
  directly after Query. The read-only RDB fixture displayed 32 KiB and
  position 16–17; the second entry displayed 128 KiB. No writes to the
  fixture, and no change to the AmigaOS 3.2 profile.

- Classic HFS audits now count allocations and compare ownership by
  bitmap byte. The checker still verifies both metadata extents and
  ignores undeclared padding bits; a new synthetic test compares 160
  cases against a bit-by-bit oracle, including short tails, sector
  crossings, allocation 65,535 and injected read errors. Strict GCC
  and ASan/UBSan host suites each pass 88/88, and the MC68000 plugin
  builds. The 5,024→256-sector relocation and wrapped 1,600-sector
  conversion both reproduce their established host byte references.
  In a GCC `-O2` memory-backed microbenchmark over 65,535 allocation
  blocks, preliminary MDB/bitmap audit took about 51× less time for
  the sparse sample and 7.6× less for an all-allocated sample (median
  of three paired runs); this is not an emulator or full Disk Vet
  measurement, and each variant still reads the same 18 sectors.
  A matched `-Os` MC68000 probe (WinUAE AmigaOS 3.1, accelerated 68000,
  E-Clock at 709,379 Hz; 32 audits per run, three pairs) measured about
  95.6× for the sparse and 7.6× for the filled in-memory fixture, with
  the same 576 sector reads per run. The same optimized `hfs.plugin`
  then passed all 11 native FileDisk journal cases on AmigaOS 3.2;
  12 exported FileDisks and two newly written journals matched their
  byte references. No physical media was used.

- The conversion projection no longer holds a separate output bitmap
  or reserves fork descriptors for directories and empty catalogs.
  A two-sector bitmap with an occupied partial byte was checked against
  a generated bit map, including arbitrary byte reads across its first
  sector boundary. In WinUAE AmigaOS 3.1/MC68000 the two matched
  `hfs.plugin` builds generated all 819,200 expected bytes for both
  a wrapped HFS+ sample and a 599-empty-file catalog. The latter used
  229,376 bytes of additional Exec memory while the new projection was open, versus
  331,776 for the old projection: 100 KiB less additional Exec memory
  committed. This is measured committed memory for the fixture, not a
  peak-memory claim. The wrapped sample measured no change in committed
  Exec memory at the allocator's granularity. All input hashes matched.
- GCC standalone desktop configuration `-DDOLLY_IMAGE_ONLY=ON`
  builds without any native plugin test target, links the same HFS
  relocation code, and passes its own eight tests. The full host
  configuration still runs the native-plugin dispatch tests on host.

- The native HFS operation loader passed four checks in WinUAE AmigaOS
  3.1/MC68000: current revision 30 loads; old revision 29, missing and
  corrupt plugins are refused. Status-only probing produced no
  notification; attempted loads of the bad cases each produced one
  notice naming `hfs.plugin`, the detected revision/state and the
  required ABI/revision. This exercises the message passed to the
  requester, not the native requester's visual layout. To repeat, build
  `dolly-hfs-module-gate-qa` and run it in isolated drawers with
  `current`, `legacy` (one revision older), `absent` or `corrupt`;
  assign `DOLLY:` to an empty drawer to exclude fallback installations.

### ShapeShifter 3.20 DeviceDisk compatibility

The host restore suite exercises both sides of the 2 GiB and 4 GiB
boundaries, crossing or starting at 4 GiB, the driver capacity bound,
alignment, and the limits of the editable sector fields. The Amiga
writer mock separately verifies that an unqualified range is rejected
without a write and checks the high and low offset words for NSD
write and read-back. The native GUI cross-builds for MC68000.
The new confirmation and live transfer path still require a WinUAE
end-to-end run; there is no TD64-only write or hardware qualification.

### ShapeShifter export prototype

`dolly-image export-apple` extracted a 4 MiB HFS Standard FileDisk
from the Disk Jockey Jr disk fixture at LBA 96. A byte comparison
matched the original FileDisk. The `--whole` output matched the full
4,259,840-byte APM image, including its driver and descriptor.

The synthetic desktop test exercises selection from two Apple
volumes, a nonzero logical data offset, automatic single-volume
selection, preservation of the full extent, and rejection of an
overlapping map, a driver entry and an existing output. The portable
parser test checks that offsets are relative to the containing span
and that a failed inspection publishes zero entries.

### Native ShapeShifter export

An FS-UAE A600 with Kickstart 37.350 used a synthetic Apple disk inside
a dedicated 64-sector RDB partition at LBA 32 on `uaehf.device`. A test
harness supplied the endpoints and used Dolly's native selection window,
preflight, staging and imaging code. The window showed both Apple
volumes. Selecting the second volume wrote a 7,168-byte FileDisk that
matched the data range exactly. Selecting the whole disk wrote the
complete 32,768-byte RDB partition, including its padding past the Apple
capacity. Cancel left neither an output file nor a staging drawer.
The source HDF SHA-256 was unchanged. All 38 host tests and the MC68000
cross-build passed.

### ShapeShifter import image builder

The desktop round-trip test uses an HFS Plus FileDisk and a smaller
three-entry Apple disk template. It checks the new disk and volume
lengths, unchanged driver bytes, cleared gaps, a byte-identical export,
and rejection of an out-of-range driver descriptor, a whole disk in
place of a volume, and an existing output path.

An independent check used a 6 MiB HFS Standard FileDisk with the earlier
4 MiB Disk Jockey Jr output as its driver template. Disk Jockey Jr
recognized Dolly's 12,384-sector result, its Apple HD SC 7.3.5 driver,
and the HFS volume at LBA 96. Extraction with Disk Jockey Jr matched
the FileDisk byte for byte. The retained driver partition also matched
the template byte for byte, and both input hashes were unchanged. All
38 host tests, the standalone desktop test and the MC68000 build passed.

### Native ShapeShifter FileDisk import

An FS-UAE A600 with Kickstart 37.350 used a 28-sector synthetic HFS Plus
FileDisk, a separate three-entry driver template and a disposable RDB
hardfile. A test harness supplied the endpoints and ASL template selection.
The native type choice, timed Warning Review, preflight and write engine
ran unchanged. Warning Review identified the old DOS/3 signature and
showed the destination range. Proceed was disabled at ten seconds and
enabled after the countdown.

Cancel left the entire hardfile byte-identical. The successful run wrote
the 40-sector assembled Apple image at LBA 32. Byte comparison confirmed
the enclosing RDB, the destination tail, and the neighboring partition
were unchanged. A second destination had room for the FileDisk alone
but not the complete Apple layout. Dolly reported the required 20,480
bytes and available 16,384 bytes and blocked the write. Both source file
hashes were unchanged. All 38 host tests and the MC68000 build passed.

### Native ShapeShifter 4 GiB boundary

FS-UAE 3.1.66 on an A600 with Kickstart 37.350 used two disposable sparse
hardfiles on `uaehf.device`. A harness supplied endpoint selections and
acknowledged warning items, running their normal approval actions. The
native Restore preflight and write engine ran unchanged.

- Restore wrote a 64-sector RAW Apple disk to RDB LBAs 8,388,544 through
  8,388,607. Host comparison verified the image bytes through the last
  allowed sector, the RDB and both neighboring sectors.
- Restore to an equally sized RDB partition ending at LBA 8,388,639
  reported the 4 GiB limit and blocked the write. The entire sparse
  hardfile matched its initial contents.
- An IFF DOLY set containing the same RAW image was rejected in Restore
  with the single-RAW-file requirement.

The host suite also covers crossing 4 GiB by exactly one 512-byte sector,
and the 2 GiB single-file and allocated Apple partition boundaries.

### Formatted HFS Plus and mounted FFS follow-up

On Linux `mkfs.hfsplus` formatted an 8 MiB non-journaled HFS Plus
volume. Dolly added a driver and map, then extracted the volume at
LBA 96. The resulting FileDisk matched the input bytes and an
independent `fsck.hfsplus -fn` accepted its allocation bitmap, catalog
and extent metadata. This checks the disk format on the host. A
ShapeShifter guest test still requires a compatible Macintosh ROM and
bootable system media.

An A600 test in FS-UAE mounted two formatted DOS/1 partitions on
one `uaehf.device` unit and created and read back files through native
AmigaDOS. Dolly identified FastFileSystem and showed its timed write
warning on the selected partition. The 2.05 handler refused shutdown
with DOS error 209. Dolly blocked the write, both filesystems remained
readable, and the settled hardfile matched its pre-approval snapshot.

A second boot used a copy of the same disk with automount disabled
for the selected FFS partition. The neighboring FFS stayed mounted.
After the timed approval, Dolly wrote the expected 40-sector Apple
image. A full disk comparison showed no change outside those sectors,
and the neighboring file was still readable through AmigaDOS.
All 38 host regression tests passed.

### PFS and SFS read-only allocation

Host tests cover nonzero source offsets, occupied blocks beyond the
destination, PFS reserved-area index bounds and root free-count mismatch,
and SFS/0 absolute positions, root checksums and allocated metadata bits.
The SFS/2 case requires an explicit unsupported-layout result. The full
host suite passed 39 tests and the native binary built for MC68000.

On an FS-UAE A600 with Kickstart 37.350, Dolly opened three 4 MiB RDB volumes
formatted by AmiPart on `uaehf.device`, with RDB automount disabled.
The PFS/3 report counted 450 of
8,192 512-byte blocks occupied. The SFS/0 report counted 36 of 4,096
1,024-byte blocks occupied, including the end root at block 4,095.
SFS/2 reported that it requires separate layout validation. A harness
supplied the endpoints and captured the Warning Review text. All three
hardfile hashes remained unchanged.

### PFS and SFS Smart Copy preview

On FS-UAE with the same offline hardfiles, the native Smart Copy preview
reported PFS/3 blocks 0–449 as one range and flagged mismatched RDB settings
on the selected target. SFS/0 reported ranges 0–34 and 4,095–4,095. Its
matching destination began at byte 131,072 instead of 65,536. The preview
identified both roots as needing new absolute positions. SFS/2 reported
an unsupported layout. All four hardfile hashes remained unchanged.
Host tests check that allocated blocks on consecutive bitmap pages merge
into one range and an invalid allocation map yields no range report.

### SFS/0 root relocation preview

The host test assembles an equal-size copy at an absolute position above
4 GiB. It verifies six copy ranges, both root checksums, untouched free
blocks, partial reads crossing the staged roots and rejection of an invalid
end root or a destination offset that would overflow.
The copy planner also rejects a pending transaction, a corrupt transaction
marker or a bitmap that marks the transaction marker as free.
A 512-byte fixture above 4 GiB verifies that occupied blocks on either
side of a bitmap page boundary form a single range and that an invalid
checksum on the second page invalidates the plan.

An FS-UAE A600 with Kickstart 37.350 ran the native read-only preview on two
offline 7.38 MiB partitions formatted by AmiPart. Their SFS blocks were
1024 bytes. The preview staged both roots from byte 516,096 to byte
8,257,536 and verified both checksums and the two bitmap ranges. The
hardfile SHA-256 remained unchanged.

### Native SFS/0 Smart Copy

SmartFilesystem 1.279 under AROS m68k on an FS-UAE A1200 mounted the
source SFS/0 partition, wrote a file and a nested file, and read both
back. The handler left a valid clean transaction marker. On a separate
FS-UAE A600 with Kickstart 37.350, Dolly copied
199 1024-byte blocks in three ranges between equal offline partitions,
from byte 516,096 to 8,257,536, with read-back verification enabled.
Host comparison confirmed both new root checksums and offsets, all
7,361 skipped blocks, and the unchanged source and RDB.
The destination alone then mounted under SmartFilesystem 1.279 on
AROS m68k. Both files matched the originals byte for byte.
An offline repeat with a pending transaction marker was blocked before
write approval. The hardfile SHA-256 remained unchanged.

With 512-byte filesystem blocks, the same relocation covered four bitmap
pages. The FS-UAE A600 harness wrote and verified 5,247 blocks (2,686,464
bytes) in three ranges. Host comparison confirmed both destination roots,
the 9,873 untouched free blocks, and the unchanged source and RDB. A
separate boot mounted the destination under SmartFilesystem 1.279 on
AROS m68k. All three files, including the 2,500,123-byte file in a
subdirectory, matched their originals byte for byte. The equal-size
**Clone and resize** review offered to switch to Smart Copy
and left the hardfile unchanged. A pending transaction and a bad checksum
on the second bitmap page each blocked the write. Both hardfile SHA-256
checks matched their respective baselines.

#### SFS/0 mount from the completion summary

An FS-UAE A1200 with AROS m68k and resident SmartFilesystem 1.279 ran
Smart Copy between offline partitions with matching blocks of 512 bytes,
then repeated the test for 1024-byte blocks. The harness
enabled RDB automount for the destination after the copy, then selected
**Mount destination volumes** in the production completion path. The
destinations appeared immediately as `SF1:` with their original volume
labels. Both test files were read back byte for byte without rebooting
in each run. With an existing DOS assign using the destination label,
Dolly reported the conflict and skipped registration. With the handler
absent, Dolly reported the missing resident handler and skipped mounting.

#### SFS/0 destination label after Smart Copy

On an FS-UAE A1200 with AROS m68k and SmartFilesystem 1.279, a
512-byte-block source began mounted as `TestSFS:`. After Smart Copy
and **Rename**, both the source and `Copy_of_TestSFS:` were available
without rebooting. The same destination label and mount path worked
for 1024-byte blocks with another mounted volume using the original
label. Both copied files matched their originals byte for byte in each
run. Host inspection verified the unchanged source label and the
destination object checksum.

**Keep** preserved the original destination label. Dolly detected that
the name was already in use and skipped mounting. The host regression
also verifies label growth and shrink, comment and root info preservation,
and rejection of stale names and nonzero bytes in the expansion area.

### Native PFS/3 Smart Copy

FS-UAE on an A600 with Kickstart 37.350 used the Aminet PFS3AIO 19.2
handler. The handler formatted both 7.38 MiB partitions and created three
files in the source, including files in a subdirectory. After Inhibit
and release, the bitmap described 1,159 occupied or reserved blocks in
two ranges. An empty volume of the same size used 834 reserved blocks.

The native harness approved the existing copy review and enabled write
verification. Dolly copied 593,408 bytes to an offline, same-size RDB
partition. The copied blocks matched the source, and all 13,961 skipped
blocks kept their sentinel values. The RDB and its handler data were
unchanged. The PFS handler updated three sectors of its source metadata
during the mount and flush workflow. A separate boot with only the
destination registered mounted the result under the same native handler.
All three files, including the two nested files, matched their original
bytes. Host tests cover adjacent bitmap pages, failure to collect a range
and rejection of unsupported layouts or an inconsistent free count.

#### PFS/3 destination label and mount after Smart Copy

FS-UAE on an A600 with Kickstart 37.350 and 8 MiB Fast RAM, and an A1200
with AROS m68k, ran Smart Copy using resident PFS3AIO 19.2. The source
started mounted as `PfsSource:`. The harness enabled automount on the
test destination after the copy and selected **Rename** and
**Mount destination volumes**. The original volume and
`Copy_of_PfsSource:` were accessible without restarting. All three
destination files matched their originals byte for byte. With **Keep**,
the original label remained on the destination and Dolly reported the
conflict instead of registering it. A separate cold boot also mounted
both renamed volumes under Kickstart 37.350.

With about 133 KiB of public RAM left just before mounting, Dolly
completed the copy and label readback, reported insufficient memory and
left `PF1:` unregistered. The source remained online. After restarting
with the same hardfile, both volumes mounted and all three files on the
destination matched their originals byte for byte.

The host regression validates the supported PFS root and bitmap before
reading the label. It verifies that relabeling changes only the root's
32-byte label field and rejects stale, oversized or invalid names.

#### PFS/3 resize preview

An FS-UAE A600 with Kickstart 37.350 and 8 MiB Fast RAM ran the
read-only **Clone and resize** preview on a 15,120-sector PFS/3 volume
prepared by PFS3AIO 19.2. The 14,112-sector target retained two bitmap
pages and projected 12,953 free sectors. The 18,144-sector target
required one additional bitmap page and no additional index block.
The source root reported 405 free reserved blocks. The SHA-256 sums of
all source and destination hardfiles remained unchanged.

Host cases cover an occupied tail, a destination encroaching on the
reserved area, an insufficient free-space margin, a sparse bitmap,
exhaustion of declared reserved blocks and the five-index limit.

#### PFS/3 reserved bitmap and deleted-file audit

PFS3AIO 19.2 created and deleted a 600,000-byte file on the
15,120-sector test volume. The native FS-UAE preview for a 2,016-sector
destination found zero live allocated blocks beyond the selected end.
It read two deleted-file entries and followed one chain past that end.
The preview reported a blocker and the hardfile SHA-256 was unchanged.
The reserved bitmap and root both reported 405 free 1024-byte blocks.
With the original source image and the same target size, the existing
deleted-file entry stayed within the target. The preview reported that
the checked limits were met, and SHA-256 again confirmed an unchanged
hardfile. The 18,144-sector growth preview also passed the checked limits
with both partitions offline. It needed one of the 405 verified free
reserved blocks and left both hardfiles unchanged.

Host cases also check a contradictory reserved count, an index marked
free in the reserved bitmap, a cyclic deleted-file chain, a legacy
deleted-file directory and a postponed metadata operation.

#### PFS/3 staging within existing bitmap pages

The host materialized the read-only staged view into separate scratch
hardfiles. Their test RDB extents matched the staged lengths of 14,112
and 16,128 sectors, compared with the original 15,120 sectors. PFS3AIO
19.2 mounted both in FS-UAE on an A600 with Kickstart 37.350 and 8 MiB
Fast RAM. The three existing files matched byte for byte, and a new
file survived handler write and readback on both volumes. The original
hardfile SHA-256 was unchanged.

The direct AmigaDOS `Info()` calls reported 12,564 and 14,580 usable
512-byte blocks, compared with 13,572 in the control, and all reported
a validated disk state. The Workbench 2.05 shell `Info` command printed
“Unreadable disk” on the control as well as on both mounted test volumes.
The native **Clone and resize** preview also reported verified staging
without changing its hardfile SHA-256.
In a separate growth test, PFS3AIO wrote a 7,220,000-byte file and
committed 142 allocations beyond the original end of the volume.

#### PFS/3 staging across bitmap page boundaries

From the 15,120-sector source, the staged 18,144-sector growth needed one
new bitmap page. The staged 8,064-sector shrink removed one page. Both
scratch hardfiles mounted under PFS3AIO 19.2 on an FS-UAE A600 with
Kickstart 37.350. Direct AmigaDOS `Info()` reported 16,596 and 6,516
usable blocks respectively, with validated disk state. All three existing
files matched their originals and a test file could be written and read
back on each volume. The source hardfile SHA-256 remained unchanged.

On the enlarged volume, an 8,250,000-byte file used 248 sectors from
the new bitmap page. The native growth preview also staged and
rechecked the result without modifying either hardfile.

The host regression crosses the 125-page index boundary on a synthetic
512-byte reserved-block layout. Growth adds a bitmap page and its index.
Shrinking the staged view removes both pointers and restores the original
reserved bitmap. The test also rejects an occupied index slot beyond the
old logical page count.

### Equal-size Clone and resize and Smart Copy cancellation

On an FS-UAE A600 with Kickstart 37.350, two mounted DOS/1 partitions on
the same `uaehf.device` unit had equal 32 KiB extents. A native harness
selected the endpoints and supplied the dialog responses. Cancelling the
strategy prompt preserved Clone and resize. Accepting the prompt returned
the Smart Copy selection without opening a transfer. Neither choice sent
Inhibit or requested a destination dismount.

Cancelling the subsequent Smart Copy write review sent one successful
Inhibit release for the source and made no destination dismount request.
The mounted source and destination files were readable after cancellation.
The hardfile SHA-256 was unchanged. The MC68000 build and all 39 host
tests passed.

### Shared selector and build cleanup

A clean MC68000 build produced the main Dolly executable and native
diagnostic tools. The retired standalone sheep demos are absent from
the build. All 39 host tests passed, along with the isolated desktop
image test and all 11 tests in the host native-smoke configuration.
An A600 FS-UAE run with Kickstart 37.350 started the refactored GUI.
A native harness exercised the selector construction and update paths
for RAW, IFF DOLY, ShapeShifter's RAW-only mode, Smart Copy and both
Disk Vet modes. It also checked that operation options are disabled
while an operation is running.

### Information metadata results

FS-UAE on an A600 with Kickstart 37.350 used two disposable IDE
hardfiles. **Backup RDB** reported 32 sectors and 16384 output bytes.
**Backup MBR** reported one sector and 512 output bytes. Each file
matched the expected source bytes, and both backup operations left
their source hardfiles unchanged.

**Restore RDB** on ROM `scsi.device` changed only one PART sector.
The result reported 32 sectors compared, 31 already identical, one
written and verified, and 32 matching in the final reread. The
recovery file matched the original prefix, and the complete hardfile
matched the fixture with the single planned metadata change.
Reapplying the same backup reported all 32 sectors already identical
and zero writes. The destination SHA-256 remained unchanged and the
independently selected recovery directory stayed empty.

### Native standard PFS/3 clone and resize

An instrumented MC68000 build supplied Warning Review responses in FS-UAE
on an A600 with Kickstart 37.350. With batch read-back enabled, the native
writer grew a standard PFS/3 volume from 15,120 to 18,144 sectors on a
separate `uaehf.device` unit, adding one bitmap page. It shrank the same
source layout to 8,064 sectors on a disjoint partition of the source
unit, removing one bitmap page. Both transfers passed the final
destination metadata check. Each destination matched the staged volume
byte for byte. Whole-file comparisons verified that the source, RDB and
all sectors outside the destination range stayed unchanged.

Copies of the exact written partition bytes mounted with PFS3AIO 19.2
using a handler-bearing RDB in a separate boot. All three fixture files
matched their originals, including both files in the nested directory.
Writing and rereading a new file also succeeded on both volumes. DOS
`Info()` reported 16,596 and 6,516 usable 512-byte blocks respectively.

A shrink with a deleted-file entry referencing sectors past the new end
stopped at the read-only review. The complete hardfile stayed unchanged.
Cancelling in Warning Review with offline endpoints left both hardfiles
byte-for-byte unchanged. With a mounted PFS/3 source, cancellation
restored access to its files and left the destination hardfile unchanged.
The source handler updated four sectors in the reserved area over the
Inhibit cycle. A control boot that read the same source file without
Inhibit left those sectors unchanged. The MC68000 cross-build and all
39 host tests passed.

### SFS/0 resize staging

The MC68000 Dolly preview under FS-UAE on an A600 with Kickstart 37.350
staged a 512-byte-block SFS/0 shrink from 15,120 to 14,112 blocks and
reported 8,865 free blocks. It opened no writer and left the offline
hardfile SHA-256 unchanged.

On disposable HDF copies, the host staging code prepared that shrink
and a 1024-byte-block growth from 7,560 to 8,064 blocks. Both moved the
volume from byte 516,096 to byte 8,257,536. An FS-UAE A1200 running AROS
m68k and SmartFilesystem 1.279 mounted the staged outputs. The existing
fixture files, including a 2,500,123-byte file on the smaller volume,
matched their originals. On both volumes the handler wrote and reread a
new test file. The grown volume then accepted and reread 7,700,480 more
bytes in four files, and the updated bitmap showed 234 occupied blocks
in the added area. The source fixture hashes remained unchanged.

The host regression covers moving the end root, its sequence number
and checksum, the free count, zeroed growth space, and rejected shrinks
at an occupied block or with a nonempty recycle bin. It also checks
rejection of a pending transaction and a resize that changes the bitmap
page count. The MC68000 build and all 39 host tests passed.

### Native SFS/0 clone and resize

An instrumented Dolly MC68000 build supplied Warning Review responses
on an FS-UAE A600 with Kickstart 37.350. On disjoint partitions of the
same `uaehf.device` unit, it shrank a 512-byte-block volume from 15,120
to 14,112 blocks and grew a 1024-byte-block volume from 7,560 to 8,064
blocks. Both operations ran with batch read-back enabled and passed the
final SFS/0 metadata verification. The destination bytes matched the
staged output. The source, RDB and sectors outside the target matched
their original bytes.

With the destination enabled in a separate boot copy, SmartFilesystem
1.279 on an FS-UAE A1200 running AROS m68k mounted both resulting
volumes. Existing files matched their originals and the handler wrote
and reread a new file on each.

Cancelling the write review, crossing a bitmap page boundary and
attempting a 1024-byte filesystem resize with a 512-byte transfer limit
all left the hardfile byte-for-byte unchanged. The last two cases
stopped before write approval. A host regression also verified that a
structurally valid end root with a changed sequence number and a
recomputed checksum fails the staged metadata comparison. The MC68000
build and all 39 host tests passed.

### SFS/0 resize across bitmap page boundaries

On disposable HDFs, the instrumented MC68000 build grew a 512-byte-block
SFS/0 partition from 15,120 to 16,128 blocks and shrank the resulting
volume back to 15,120 blocks. The FS-UAE A600 with Kickstart 37.350 used
two disjoint partitions on one `uaehf.device` unit. The write review
showed four to five bitmap pages and five to four respectively.
Both writes passed batch read-back and final metadata verification.

Direct image checks verified the bitmap at its original relative
address, both root checksums and offsets, and the free-block counts.
The added page's storage was allocated on growth and freed on shrink.
The complete source, RDB and sectors outside the destination matched
their original bytes in both directions. An occupied adjacent bitmap
slot produced a relocation warning before write approval, and that HDF
stayed unchanged.

SmartFilesystem 1.279 on an FS-UAE A1200 with AROS m68k mounted both
results from separate boot copies. All three fixture files matched
byte for byte, including the 2,500,123-byte file. The handler wrote
and reread a new test file on both volumes. A subsequent run on a copy
of the grown volume wrote and reread 5,529,600 bytes in four files.
All 127 usable blocks represented by the new page were allocated.

The host regression covers adding two pages to a 512-byte bitmap, adding
a page to a 1024-byte bitmap, freeing a dropped bitmap block, and
rejecting a growth that would overwrite an allocated sector. The MC68000
build and all 39 host tests passed.

### SFS/0 bitmap relocation on growth

An instrumented MC68000 Dolly build ran on an FS-UAE A600 with Kickstart
37.350. It grew a disposable 512-byte-block SFS/0 volume from 15,120 to
16,128 blocks. Block 38, adjacent to the original four-page bitmap,
was deliberately allocated and filled with a marker. Warning Review
showed the change from four to five bitmap pages and the move from
block 34 to block 15,120. Batch read-back and final metadata verification
passed.

Direct HDF checks verified both roots, the checksums and self-addresses
of all five bitmap pages, and 10,879 free blocks. The original bitmap
blocks became free, the occupied block retained its marker, and the
source, RDB and bytes outside the destination matched their originals.
SmartFilesystem 1.279 on an FS-UAE A1200 running AROS m68k mounted the
result in a separate boot copy. All three fixture files matched and
the handler wrote and reread a new file.

Cancelling during Warning Review left the complete HDF byte-for-byte
unchanged. Shrinking the grown volume back to its original size stopped
at read-only analysis because it would cut off the bitmap. That HDF also
matched its baseline. The host regression additionally checks refusal
when the added area cannot hold the relocated bitmap. The MC68000 build
and all 39 host tests passed.

### SFS/0 bitmap relocation on shrink

On a disposable HDF, the MC68000 Dolly test harness shrank the previous
relocation fixture from 16,128 to 15,120 blocks of 512 bytes. FS-UAE
used an A600 with Kickstart 37.350 and two disjoint `uaehf.device`
partitions. Warning Review reported five to four bitmap pages and a
move from block 15,120 to the free run starting at block 34. Batch
read-back and final metadata verification passed.

Direct HDF checks verified both roots, all four bitmap pages and
9,872 free blocks. The occupied neighbour beside the new bitmap
retained its data. The source, RDB and bytes outside the destination
matched their original bytes. An offline variant with an allocated
block at 15,500 stopped at read-only analysis. Its HDF matched its
baseline byte for byte.

SmartFilesystem 1.279 on an FS-UAE A1200 running AROS m68k mounted the
destination in a separate boot copy. All three fixture files matched
byte for byte, and the handler wrote and reread a new test file.

Host regressions cover relocation back into free blocks and refusal
when the retained area has no run of free blocks for the bitmap.
The MC68000 build and all 39 host tests passed.

### SFS/0 shrink with a populated recycle bin

SmartFilesystem 1.279 on an FS-UAE A1200 running AROS m68k moved two
files into the recycle bin on separate disposable HDFs. Direct checks
followed their extent chains. Every extent remained allocated in its
bitmap after deletion. One image required mounting and Inhibit to
leave the transaction marker clean. Dolly refused the earlier snapshot.

An instrumented MC68000 build on an FS-UAE A600 with Kickstart 37.350
shrank a volume from 16,128 to 15,120 blocks of 512 bytes while
relocating its bitmap from block 15,120 to 34. Warning Review reported
one file in the recycle bin and one occupied block. Batch read-back
and final metadata verification passed. The deleted file retained
its extent and contents, the recycle counters matched, and the HDF
matched its baseline outside the destination.

A separate boot mounted the reduced volume with SmartFilesystem
1.279. A file copied out of the destination recycle bin matched the
pre-deletion original. The two other fixture files matched as well,
and a new file could be written and reread.

The second fixture held a 1,382,400-byte recycled file whose allocated
extent crossed the new end of the volume. Dolly stopped before write
approval and the HDF matched its baseline. The host regression also
covers inconsistent recycle counters. The MC68000 build and all 39
host tests passed.

### SFS/0 resize completion, label and runtime mount

An FS-UAE A1200 running AROS m68k with SmartFilesystem 1.279 mounted
`TestSFS:` on `SF1:`. An instrumented Dolly build shrank it from
16,128 to 15,120 blocks with read-back enabled, relocated the bitmap
and retained a file in the recycle bin. For the completion-only
fixtures, the harness enabled the destination RDB automount flag
after the verified transfer so the destination could begin offline.

**Rename** and **Mount destination volumes** produced
`Copy_of_TestSFS:` without rebooting. The source was accessible
again as `TestSFS:`. Both live files and the recycled file read
from the renamed volume matched their originals byte for byte.
Direct image checks verified both on-disk labels and checksums.
**Keep** preserved the duplicate label and reported the conflict.
Dolly skipped mounting and restored access to the source.

A separate fixture began with both endpoints mounted. The target,
`SF0:` (`OldDest:`), returned DOS error 209 for handler shutdown.
Dolly blocked the write and named the unmount requirement. Both
volumes remained readable and the destination and RDB matched their
baseline. This fixture used the production mount checks without
changing any partition flags during the operation.

The MC68000 build and all 39 host tests passed.

### PFS/3 resize completion, label and runtime mount

On an FS-UAE A600 with Kickstart 37.350, 8 MiB Fast RAM and resident
PFS3AIO 19.2, the instrumented MC68000 build shrank a mounted
`PfsSource:` from 15,120 to 8,064 sectors on the same
`uaehf.device` unit and grew it to 18,144 sectors on a different
unit. Both writes and final metadata checks passed. The harness
enabled destination automount after the verified writes in these
offline-target fixtures. **Rename** and **Mount destination volumes**
produced `Copy_of_PfsSource:` without a reboot in both cases.
The original label and source access were restored, and all three
files on each mounted destination matched their originals.

A repeat with **Keep** preserved the original label on the written
destination. Dolly detected the conflict with the source and left
the destination offline. Direct image inspection confirmed the labels
in both the rename and keep cases.

A separate shrink started with the source and destination both mounted.
Dolly reported the overwrite of `OldPfsD:`, successfully shut down
the old destination handler, wrote and verified the resized volume,
and mounted it as `Copy_of_PfsSource:` in the same session. All three
files matched their originals and the RDB matched its baseline. The
harness made no partition flag changes during this case. All 39 host
tests passed.

### SFS/2 version 4 allocation preview

AmiPart's internal SFS/2 formatter created two 512-byte-block RDB
partitions on a disposable HDF. On an FS-UAE A600 with Kickstart 37.350,
the instrumented MC68000 build reported 39 allocated blocks out of
15,120, including the end root. The **Clone and resize** preview
reported one allocated 512-byte block beyond the smaller destination
and identified it as the end root. Equal-sized selections offered
a switch to read-only **Smart Copy**.

The **Smart Copy** review reported ranges 0 through 37 and block 15,119.
A separate copy with a damaged bitmap checksum stopped at allocation
analysis. The valid and invalid hardfiles matched their SHA-256
baselines and none of the previews opened a writer. The host tests
also cover a pending SFS/2 transaction and rejection of the SFS/0
checksum convention in an SFS/2 bitmap. The MC68000 build and all 39
host tests passed. The runtime handler follow-up is recorded below.

### SFS/2 allocation with a running SmartFilesystem handler

On an FS-UAE A1200 running AROS m68k, the native SmartFilesystem 1.279
handler mounted an AmiPart-formatted SFS/2 version 4 partition with
512-byte blocks. It wrote a 164,931-byte file into a subdirectory and
moved a 25,003-byte file into the recycle bin. Both files were read
back byte for byte. After Inhibit, direct bitmap inspection and the
root object counters agreed on 411 allocated blocks out of 15,120.
The original empty image had 39 allocated blocks. The recycle bin
accounted for 49 allocated blocks.

Dolly's **Smart Copy** preview on the mounted source reported 411
allocated blocks in three ranges and 14,709 free blocks. It restored
source access, and both the live file and the recycled file still
matched their originals. The **Clone and resize** preview on an
offline copy in FS-UAE on an A600 with Kickstart 37.350 reported the
same allocation and identified the end root beyond the smaller
destination. Both runs left their hardfiles' SHA-256 values unchanged.
All 39 host tests passed.

### SFS/2 Smart Copy write and remount

An instrumented FS-UAE A1200 run with AROS m68k and SmartFilesystem
1.279 copied the mounted source above to a disjoint partition on the
same disposable RDB hardfile. Both partitions had 15,120 sectors of
512 bytes. Dolly wrote 411 sectors (210,432 bytes) in three ranges and
verified their readback. Independent image inspection confirmed that
14,709 free sectors, the source and the RDB remained byte-identical.
Both destination roots recorded the new byte offsets and passed the
SFS/2 checksum check. On a separate boot with only the destination
enabled for automount, the handler mounted the copy and returned both
the live file and the recycled file byte for byte.

An offline, formatted destination produced a timed overwrite warning
with its SFS/2 filesystem and volume label. The harness checked the
10-second delay and cancelled the operation. A separate run had a
pending source transaction and blocked before opening the writer.
Both hardfiles remained byte-identical. The MC68000 build and all 39
host tests passed.

### SFS/2 Smart Copy volume label

On an instrumented FS-UAE A1200 with AROS m68k and SmartFilesystem
1.279, the completion review proposed `SFS2Source` →
`Copy_of_SFS2Source`. **Keep** retained the original label.
Compared with **Keep**, **Rename** changed only the destination root
object sector and passed readback verification. The source and RDB
remained byte-identical. After a separate boot, both the live and
recycled files were read by the new volume name and matched their
originals byte for byte. Host tests cover preservation of a nonempty
root comment and rejection of an invalid, stale or wrong-variant
label edit. A separate run with optional sector readback disabled
confirmed that Dolly still invoked and passed the final SFS/2 metadata
verification. All 39 host tests and the MC68000 build passed.

### SFS/2 Smart Copy runtime mounting

An instrumented FS-UAE A1200 run under AROS m68k used the resident
SmartFilesystem 1.279 handler. The source was mounted and the destination
was offline. The disposable fixture skipped destination automount at boot
and enabled its RDB automount flag before Dolly opened either endpoint.
Selecting **Rename** and **Mount destination volumes** published
`Copy_of_SFS2Source:` in the same session. The original remained
accessible, both copied files matched byte for byte, and the RDB
matched its pre-transfer snapshot.

With **Keep** selected instead, the source reclaimed its original
volume label and Dolly reported the name conflict. The destination
remained offline. The MC68000 build and all 39 host tests passed.

With the destination mounted at boot, this handler refused the shutdown
request with DOS error 209. Dolly blocked the operation before the first
write, and direct comparison confirmed the destination bytes were unchanged.

### SFS/2 Clone and resize growth

On FS-UAE A1200 under AROS m68k, Dolly cloned a mounted SmartFilesystem
1.279 volume from 15,120 to 22,176 sectors of 512 bytes. The resize moved
the end root and extended the bitmap from four pages to six. Warning
Review reported 21,763 free blocks after growth and one recycled file
using 49 blocks. Dolly read back the destination metadata and matched
it to the staged plan. Independent image inspection confirmed both
root checksums, the new capacity and all six bitmap page checksums.
The source and RDB retained their original byte contents.

After a separate boot, the handler mounted the grown volume and read
the original live and recycled files byte for byte. It wrote and read
back four additional 2 MiB files, which together exceed the original
partition's capacity. Cancelling the write plan and reviewing a
smaller destination both left their respective hardfiles byte-identical.

The host allocation test covers growth that must relocate the bitmap
into the added space. All 39 host tests and the MC68000 build passed.

### SFS/2 Clone and resize shrink

An instrumented FS-UAE A1200 run under AROS m68k with SmartFilesystem
1.279 cloned a mounted SFS/2 source from 15,120 to 11,088 sectors of
512 bytes. Warning Review showed four bitmap pages reduced to three
and one recycled file occupying 49 blocks. Dolly verified the written
metadata. Direct inspection confirmed the new end root, all three
bitmap checksums and 10,678 free blocks. The source, RDB and all bytes
beyond the destination partition remained unchanged.
After a separate boot, SmartFilesystem mounted the smaller volume.
The original live and recycled files matched byte for byte. A newly
written file also passed byte-for-byte readback.

A separate run used a real volume with files allocated beyond the
proposed end. Dolly reported the occupied-block conflict and remained
in read-only review. A whole-image SHA-256 comparison confirmed that
the hardfile remained unchanged. The host tests cover bitmap relocation
during SFS/2 shrink and rejection of an occupied block at the proposed
end root. All 39 host tests and the MC68000 build passed.

### SFS shrink recycle-bin impact

In the FS-UAE A1200 SFS/2 fixture with an occupied tail, Warning Review
reported one recycled file occupying 49 blocks (24.50 KiB), and 1,826
occupied blocks (913 KiB) at or beyond the planned end root. It reported
an upper bound of 49 blocks of recycled file data in that area and
identified the other 1,777 blocks as outside that file-data estimate.
Dolly opened no writer and the whole hardfile passed the before and
after SHA-256 comparison. The host test covers the boundary count and
protection of the proposed end root. All 39 host tests and the MC68000
build passed.

The successful 15,120-to-11,088-sector fixture used the same recycled
file. Warning Review confirmed that the selected size fit with the
bin intact.

### SFS/2 recycled file extent ownership

On FS-UAE A1200 with SmartFilesystem 1.279, Dolly verified that all
49 recycled file blocks were inside the retained area. The blocked
shrink still had 1,826 other occupied blocks at or beyond the proposed
end root and opened no writer. The portable test also verifies a
recycled extent that crosses a bitmap page and the proposed end root.
A mismatched extent owner falls back to the counter-based estimate.
All 39 host tests and the MC68000 build passed.

The host planner also used the same HDF produced by SmartFilesystem
with a smaller proposed boundary and attributed 49 of 16,442 occupied
blocks in the tail to a recycled file. The image retained its SHA-256
value. A separate native fixture with a modified target RDB geometry
did not complete. After moving a large file to the bin in a different
fixture, SmartFilesystem left a TRST journal marker. Dolly refused
allocation analysis on that fixture pending a clean transaction state.

### SFS/2 handler-mediated recycle-bin purge

FS-UAE A1200 under AROS m68k ran SmartFilesystem 1.279 against
disposable copies. AmigaDOS `Delete` on named entries inside
`.recycled` removed them permanently. Both tests explicitly called
ACTION_FLUSH and Inhibit and received success. The source hardfiles
passed their SHA-256 checks.

- Starting at TROK, purging the single 25,003-byte file reclaimed 49
  sectors. The volume finished at TROK with an empty bin. The host
  planner staged and verified the minimum of 513 sectors, down from
  562 before the purge. At 512 and 561 sectors respectively, the new end
  root would overwrite an occupied sector. These are filesystem
  limits at 512 bytes per block, before RDB geometry constraints.
  The planner wrote neither input image.
- The two-file fixture already had a TRST record before the purge.
  Restarting the holder and flushing it left TRST in place. Deleting
  both files reclaimed 4,145 sectors, clearing all 1,826 occupied
  sectors at or beyond the proposed end root for a 15,120-sector
  destination, excluding the old end root. The four surviving file
  extents, RDB and bytes outside the volume matched the baseline.
  TRST persisted after the purge, so Dolly refused to stage a resize
  and returned the stored-transaction diagnostic.

The 39 host tests and the MC68000 build passed. Automated deletion
from an isolated working copy remains pending.

### SFS/2 minimum size projection for recycled file data

Before deleting the small fixture's recycled file, the host planner
projected placement limits of 562 blocks with the bin intact and 513
blocks with its file data freed. The clean post-purge image matched
the projection in the resize planner. Both hardfile SHA-256 checks
passed. The portable test also covers an extent spanning two bitmap
pages and suppresses the projection when extent ownership is unverified.

In an instrumented FS-UAE Warning Review, all 49 recycled blocks were
below the limiting live allocation. The review showed the same
16,946-block minimum before and after removing the recycled file data.
The blocked shrink opened no writer and left the image unchanged.
All 39 host tests and the MC68000 build passed.

### SFS/0 recycled file extent ownership and minimum size

An instrumented FS-UAE A600 reviewed an SFS/0 v3 volume with 512-byte
blocks and a 2,700-block recycled file created by SmartFilesystem
1.279. The target had 15,120 blocks. Dolly followed both extents of
the file and attributed all 1,008 blocks at or beyond the proposed
end root to the recycle bin. The placement limit with other allocations
fixed was 16,128 blocks with the bin intact and 5,399 blocks after
freeing its data. The same results were cross-checked by direct bitmap
inspection. Dolly opened no writer and the hardfile retained its SHA-256.

Host tests cover the SFS/0 variant with 1024-byte blocks and preserve
the SFS/2 tests. All 39 host tests and the MC68000 build passed.

### SFS recycle-bin directory chains

Host tests put the `.recycled` entry in a later root directory block
and its data-bearing file in a later recycle-bin directory block.
The planner verified the file extents and kept both directory chains
in the minimum-size calculation. A broken reverse link, a cycle and
an index reference to the wrong container each suppressed the
verified estimate. The full 39-test host suite and MC68000 build passed.

SmartFilesystem 1.279 on FS-UAE A1200 produced a two-block recycle
bin with 13 files. The handler left a TRFA marker after disk flush
and Inhibit. Mounting it again and repeating the flush left TRFA in
place. This fixture remains outside strict resize analysis.

On a separate clean HDF with a constructed two-block recycle-bin
directory, FS-UAE Warning Review verified both files, including the
data-bearing file in the second container. It attributed zero of the
1,826 blocking blocks to recycled file data and showed the same
16,946-block placement limit before and after freeing that data.
The host planner produced the same result and the HDF retained its
SHA-256 value.

### SFS multi-level extent index during recycle-bin analysis

An instrumented FS-UAE A600 reviewed a disposable SFS/0 HDF whose
existing extent records were divided between two leaf nodes. The
same recycled file began in the first leaf and continued in the
second. Warning Review verified that all 1,008 blocks at or beyond the
proposed end root were recycled file data. The placement limits were
16,128 blocks before and 5,399 blocks after removing that data, with
other allocations held fixed. Dolly opened no writer and the HDF
retained its SHA-256 value.

The host suite covers an SFS/2 recycled file across two leaves and
rejects a misplaced separator and a branch cycle. All 39 host tests
and the MC68000 build passed.

### SFS multi-level object index during recycle-bin analysis

An instrumented FS-UAE A600 reviewed a disposable SFS/0 hardfile with
constructed two-leaf object and extent indexes. The root and recycle-bin
directory entries remained indexed in the first object leaf, while the
recycled file's object 52 was indexed in the second. Warning Review
verified the same 1,008 blocking blocks and placement estimates as the
extent-tree fixture. The host planner agreed and the HDF retained its
SHA-256 value.

Host regressions cover a three-level SFS/2 object index, a child pointer
with the full flag set, an incorrect child ID range and a repeated child
pointer. All 39 host tests and the MC68000 build passed.

### SFS working-copy checks before shrink

The desktop command compared the original SFS/2 HDF with the
SmartFilesystem 1.279 fixture whose recycle bin had been emptied.
It verified that 49 blocks (25,088 bytes) were freed and staged
a 513-block destination with 154 free blocks. It rejected a
512-block destination and a copy whose bin was still populated.
The original and working images matched their SHA-256 baselines.

The SFS/0 regression fixture verifies a purge with 1024-byte
filesystem blocks. It rejects an unrelated change in the object
index, an allocation swap that preserves the aggregate free count,
a changed retained block and a TRST transaction marker. All 39 host
tests, the standalone desktop image tool tests and the MC68000 build
passed.

### Preparing an isolated SFS working image

The desktop image tool preflighted the 15,120-sector SFS/2 fixture
for a 513-sector target. It identified 49 blocking recycled blocks,
created a separate full HDF and compared the entire new image with
the original. A second attempt at the same output path refused to
overwrite it.

Only the new HDF was mounted in FS-UAE. SmartFilesystem emptied its
bin, and the live file matched its original. The desktop check then
verified 49 reclaimed blocks and the 513-sector shrink plan. The
source SHA-256, the RDB and the bytes outside the purged partition
matched their baselines.

The desktop regression rejects an existing output, the source as
output, an already-fitting target, a target with other occupied
blocks in the tail and a stored transaction. All 39 host tests and
the standalone image-tool test passed.

### Checking the complete SFS working image

The desktop check accepted the complete FS-UAE post-purge image
and verified its 513-sector shrink plan. On disposable copies, a
single changed byte in the RDB region and a changed byte in the
following partition were each rejected with the exact LBA and byte
offset. The source and working images matched their SHA-256 baselines.

The desktop regression also rejects a shorter or longer working
image and confirms that both inputs stay unchanged on rejection.
All 39 host tests and the standalone image-tool test passed.

### Listing files in the SFS purge plan

On the SFS/2 handler fixture, `Deleted.bin` used 49 blocks for
25,003 bytes and all 49 blocked the proposed shrink. On the SFS/0
fixture, `piece3` used 2,700 blocks and only 1,008 blocked the
selected shrink. The generated working images matched both sources
byte for byte, and the source SHA-256 values stayed the same.

The desktop regression checks an extent crossing the new end root
and verifies that a live blocker, an already-fitting target or an
unsafe file name results in no file list and no output image. All
39 host tests, the standalone image-tool test and the MC68000 build
passed.

### Using a verified SFS working image for Clone and resize

An instrumented Dolly build running on an FS-UAE A4000 with AROS
m68k used a working image previously purged by SmartFilesystem
1.279. The original SFS/2 volume started at LBA 1,008 and the
destination started at LBA 16,128. Its 513 sectors could accommodate
the volume after 49 blocks had been reclaimed from the working
image. The resulting destination matched the separately verified
`finish-sfs-purge` export byte for byte. The original partition and
disk bytes outside the destination matched their baselines.

A cancellation from Warning Review left the entire disk unchanged.
An additional read handle to the working file was refused while
Dolly was using it. The file could be opened again after both
cancellation and normal completion. The harness supplied the ASL
selection and warning decisions. Interactive selection remains
available for manual testing.

### PFS/3 and SFS/0 Smart Copy metadata readback

The host regression verifies an unchanged PFS/3 metadata fingerprint
and rejects a modified root. It also rejects an SFS/0 root object
whose label and checksum are individually valid but differ from the
approved plan.

Instrumented native Smart Copy runs under FS-UAE with Kickstart
37.350 succeeded for PFS/3 and for SFS/0 with 1024-byte filesystem
blocks. They processed 593,408 bytes and 203,776 bytes respectively
and passed the destination metadata check. An SFS/0 fixture with a
pending transaction was rejected before write approval. All 39 host
tests, the standalone image-tool test and the MC68000 build passed.

### PFS/3 super-index layouts above 4 GiB

PFS3AIO 19.2 under Kickstart 37.350 in FS-UAE formatted a 5.7 GiB
RDB partition with six bitmap indexes and wrote a marker file.
Dolly's host planner checked 11,953,408 sectors, including the
reserved bitmap and root extension, and verified the Smart Copy
metadata fingerprint. It staged and verified separate resized
views of 11,953,664 sectors and 11,953,152 sectors. The harness
applied the staged metadata to spare sparse HDF copies and set their
RDB partition lengths. PFS3AIO mounted both resized copies in
FS-UAE and read the same marker file. The original HDF matched its
SHA-256 baseline. The harness exercised staging and native mounting.

The host regression places an occupied block in the sixth bitmap index,
above 4 GiB, and exercises removal of that index during shrink. It
rejects a missing bitmap page or index, an index marked free, a
postponed operation and invalid super-index links. It also blocks a
shrink when a deleted file still references the removed sector.

### PFS/3 resize with stored RDB geometry

The host allocation regression marks one block in the second extent
of a deleted PFS/3 file as allocated. The resize preview counts the
stale entry and retains the live block in the allocation report.
When the same chain also extends beyond the destination, the preview
reports both conditions and still blocks that resize.
Two deleted entries with independent anodes may reference overlapping
data extents. A second fixture gives them distinct heads and a shared
terminal anode. The preview reports shared metadata and staging refuses
the resize.
When the preflight finds deleted references that are reused or beyond
the target, it also inspects ordinary files in allocated directory
blocks. The host regression covers overlapping data with independent
anodes, a live file whose chain joins a deleted chain, and a malformed
directory entry that prevents the check from completing.
The host regression also finds a collision through a rollover file's
physical extent chain, reports hard-link entries excluded from the
ownership check, and rejects a deleted entry using the reserved root
directory anode.
The host test also verifies the root directory through its anode and
checks that a continuation pointing into file data leaves the directory
tree unverified. The conservative allocated-directory scan still runs
when the rooted walk cannot complete.
The host regression also verifies a root, child, and grandchild, then
checks that a wrong parent and a cyclic directory continuation each
leave reachability unverified.
The host regression also checks the packed target anode and a hard
link's metadata chain. A missing directory extension blocks the plan,
as does a link chain that reaches a deleted file's terminal anode.
The host regression also checks reciprocal target entries. The target
must exist in the recorded directory, have the expected object type
and include the link in its backlink chain. Missing targets and
missing backlinks block the plan.
The cleanup preview counts an entry once even when both its data was
reused and its extent crosses the target boundary. An unverified tree
or a shared live chain yields no cleanup candidates. Staging continues
to reject a resize with deleted references past the destination.
The cleanup plan identifies each candidate by deleted-directory
sequence and entry slot. Moving an entry changes the slot mask while
preserving the candidate count. An unverified audit publishes no slots.
An explicit prototype stages the cleanup in the read-only resized
view. The host test checks the cleared deleted entry and its anodes,
preservation of another deleted entry and adjacent anodes, the unchanged
data bitmap, and byte-for-byte preservation of the source. Normal
staging still rejects the same resize. A handler mount and recovery
check is pending for the next emulator batch.
The host regression also combines cleanup with stored PFS/3 geometry.
It rejects a missing source endpoint or a misaligned destination, then
checks that the destination geometry and cleared anodes appear in the
staged view while the source image remains byte-for-byte identical.
Cleanup staging reruns the audit and compares it with a separate
reviewed report. The host regression changes a deleted-directory entry
without changing the candidate slots and checks that staging refuses
the outdated preview.
The host regression also removes entries from two deleted-directory
blocks, including the final slot in the second block. Both changes
to the shared anode block survive staging. An unrelated deleted entry,
its anodes, reused data and the entire source image are preserved.

A disposable PFS3AIO 19.2 HDF was seeded with the source PART geometry in
the PFS root extension. The host staging test moved the starting cylinder
from 1 to 2 and reduced the volume from 15,120 to 14,112 sectors.
PFS3AIO mounted the result in FS-UAE on A600/Kickstart 37.350, read the
retained payload and created and read back a probe file.

A separate instrumented native run supplied PF0 and PF1 as endpoints
and approved Warning Review automatically. Dolly copied and read back
all 8,064 sectors with the optional write verification preference off.
The RDB and bytes outside PF1 matched the input. The written root
extension contained the destination cylinders 16–23. After the harness
enabled PF1 automount on the test copy, PFS3AIO mounted it on the next
boot, returned the original payload byte for byte and wrote and read
back a new probe file. Zero-LowCyl mounts were outside this test.

An instrumented cancellation run captured the stored-geometry
Warning Review entries. It reported source cylinders 1–15 and clone
cylinders 16–23, and the final resize warning had a ten-second delay
with no recognized destination volume. Cancelling preserved the whole
test HDF SHA-256. The harness checked the configured delay value.

The standard Dolly Alpha 3.9 executable was also exercised through the
GadTools GUI in FS-UAE on AROS m68k. Both endpoints were selected in the
partition pickers. Warning Review displayed the source and destination
cylinder ranges and kept Proceed disabled during the ten-second delay.
Cancel preserved the full HDF SHA-256. A second run accepted the plan
after the delay and reported 8,064 sectors and 4,128,768 bytes copied.
The RDB, source partition and all bytes outside PF1 matched the fixture.
The clone retained the stored-geometry flag, and its root extension
matched the destination PART geometry. With PF1 automount enabled on
the test copy for a separate A600/Kickstart 37.350 boot, PFS3AIO 19.2
returned the retained payload byte for byte and wrote and read back a
new file.

A separate flat HDF test staged 14,112 sectors with stored cylinders
0–13 and no RDB. In FS-UAE on A600/Kickstart 37.350, Workbench 2.05
Mount loaded PFS3AIO 19.2 with a matching Mountlist. The retained
payload matched the source, and a new file could be written and read
back. On a fresh staged copy, changing only the Mountlist HighCyl
from 13 to 12 resulted in a "No disk present in device PFX" requester.
This configuration did not recover from the mismatch using the stored
geometry. The original source HDF retained its SHA-256.

PFS3AIO 20.0 was built for MC68000 from revision
`4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0` and tested on fresh
copies of the same flat HDF under the same ROM and Workbench. With
stored cylinders 0–13, both HighCyl 13 and HighCyl 12 Mountlists
mounted the clone, returned the matching payload and passed a write
and readback check. Clearing only MODE_STORED_GEOM on a fresh copy
while keeping HighCyl 12 restored the "No disk present in device PFX"
failure. The WORKBENCH Mountlist used `uaehf.device` unit 1, 16
surfaces, 63 blocks per track and 512-byte blocks in all cases.

The desktop `resize-pfs-flat` command then reduced a flat test image
from 14,112 to 13,104 sectors and set HighCyl to 12. It rejected a
13,103-sector request and an existing destination. The source hash
was unchanged. PFS3AIO 20.0 mounted the new image in FS-UAE with a
Mountlist HighCyl of 11, matched the retained payload and passed a
write and readback check.

The same desktop command previewed and grew the 14,112-sector input
to 18,144 sectors, expanding the bitmap from two to three pages and
setting HighCyl to 17. PFS3AIO 20.0 mounted the output with HighCyl 13
in the Mountlist, returned the original payload, and wrote and read
back a probe file. The source hash remained unchanged.

A separate native run extended the declared reserved RDB region by
changing the test header so its last sector coincided with the first
sector of PF1. Dolly reported the overlap before the write review.
The entire disposable HDF retained its SHA-256.

### SFS working-image device and handler lifecycle

In FS-UAE with AROS m68k, Fredrik Wikstrom's `diskimage.device`
52.35 accepted an HDF on an unused test unit when the probe kept
the unit open across `MountDiskImage` calls. The probe verified
the RDB signature, wrote and read back a scratch sector, flushed,
ejected the image and confirmed that reads then failed with no
media. With every handle closed between calls, the follow-up
probe found an empty unit even though the attach command returned
success.

SmartFilesystem 1.279 returned DOS error 225 when the probe
registered the RDB partition at its original offset on the image
device, although a raw read found the SFS/2 signature there. On a
flat partition image with both roots relocated to byte zero, the
handler mounted the volume, found the live payload and deleted the
single file in `.recycled`. Flush and Inhibit succeeded. The
handler refused `ACTION_DIE` with DOS error 209, so the probe
left the mounted image attached until the disposable guest stopped.

Offline, both flat-image roots matched the initial relocation.
Back at the original partition offset, the working-copy checker
verified 49 released blocks and a 513-sector shrink. The original
HDF matched its SHA-256 baseline. Regression tests also reject
checksum-valid changes to the live root hash table, unrelated
recycle-directory fields and administrative blocks still in use.
All 39 host tests, the standalone image-tool test and the MC68000
build passed.

### Flat SFS working images

The desktop regression verifies that `prepare-sfs-purge --flat`
writes exactly the original partition extent, with both roots
relocated to byte zero. It checks that a flat and a full working
image from the same purge produce identical resized exports.
An unrelated change to a correctly checksummed end root is rejected,
as is a flat image with unrelocated absolute positions. The
allocation tests also cover an SFS/0 flat image with 1024-byte
filesystem blocks.

The desktop checker accepted the same flat SFS/2 image that
SmartFilesystem 1.279 had purged through `diskimage.device`, once
the guest had stopped. An instrumented native **Clone and resize**
run in an FS-UAE A4000 with AROS m68k selected the offline flat
file. It wrote 513 sectors and read them back. The result matched
the desktop export byte for byte, the input images retained their
SHA-256 values, and bytes outside the destination were unchanged.

### Preparing a flat SFS working image on AmigaOS

An instrumented native **Clone and resize** run in an FS-UAE A4000
with AROS m68k selected the new working-copy option and saved 7,741,440
bytes to RAM:. The published file matched the reference partition
byte for byte, including both relocated roots and the intact recycle
bin. Mandatory readback remained active with optional write
verification turned off.

Closing the running export after the first batch removed the partial
file and temporary drawer. A file existing before the export and a
file created by another writer before publication both kept their
original bytes. The source and selected RDB destination shared a
hardfile whose SHA-256 did not change during any of these runs.
The harness supplied the review and ASL choices. The 39 host tests
and the MC68000 build passed.

### Direct SFS recycle-bin omission on AmigaOS

In the non-instrumented WinUAE AmigaOS 3.2 GUI, a synthetic SFS/2
RDB disk offered the recycle-bin choices for a shrink from 32 to
20 sectors. **Use this plan** advanced to the remaining checks in
the same Warning Review, with the selected plan visible but no longer
actionable. **Show analysis** reused it as a read-only report. Choosing
a new image in ASL returned to the review; cancelling before creation
left no new image. The complete test disk was byte-identical after
all three trials. These runs verified navigation and cancellation,
not successful export or partition writes.

An instrumented **Clone and resize** run in FS-UAE with AROS m68k used a
SmartFilesystem 1.279 SFS/2 volume. The direct plan released 49 file blocks
and wrote a 513-sector clone. Cancelling at the overwrite review preserved
the entire hardfile SHA-256. The confirmed run preserved the source, RDB
and all bytes outside the destination. Readback ran with optional write
verification turned off. After mounting the clone on the next boot, the
retained file matched its reference and the recycled file was absent.

The allocation regression suite also stages direct omission for an
SFS/0 image with 1024-byte blocks and two levels of object-index
branches. It checks both updated full flags, the unchanged sibling
leaf and source records, and rejection of a live index entry that
links to a recycled object in a different leaf.

For SFS/2, the suite removes a recycled file whose extent chain crosses
two leaves. It verifies promotion to a single root leaf, release of the
old leaves in the administrative map, and rejection of a child block
without administrative ownership. A second case retains 40 live extents
across two leaves and verifies every live record and the new separator.

The SFS/2 fixture also uses three linked administrative map blocks and
places recycle directory containers in two of their reserved areas.
The test verifies both ownership changes, the untouched third map
and original source bytes, and rejection of an invalid back link,
overlapping administrative areas and an area overlapping live file data.

The allocation suite also verifies that a recycle hash bucket and its
two-object chain are removed from the clone. The hash block keeps its
owner and administrative allocation, and Dolly rejects a chain
that leads into a live directory entry.

FS-UAE A4000 with AROS m68k mounted a 513-block SFS/2 clone prepared
from a SmartFilesystem 1.279 image with a second administrative map
and relocated recycle container. The retained payload matched its
reference before and after a write, the old recycled file was absent,
and a newly written file appeared in the bin after deletion.
The test also passed with a populated recycle hash table added to that
fixture. Dolly cleared its buckets in the clone, and the filesystem
wrote a new bucket entry to the same block when it recycled the new file.

An instrumented FS-UAE run supplied the SFS/2 RDB endpoints to the
native transfer entry point and used the actual Warning Review windows.
Clicking Cancel after selecting **Use this plan** preserved the entire
test hardfile SHA-256. In a second run, confirming all four entries,
including the timed overwrite warning, wrote and read back all
262,656 destination bytes. The second administrative map retained
its own allocation and released the relocated recycle container.
The endpoint picker and the SFS/0 GUI workflow were outside this test.

The direct SFS/0 path was checked separately using a SmartFilesystem
test hardfile. Dolly staged and read all 15,120 blocks of the smaller
partition without a working image, omitting the 2,700 blocks owned by
the recycled file. The source hardfile SHA-256 was identical after
the read.

In FS-UAE A4000 with AROS m68k, clicking Cancel in the SFS/0
Warning Review preserved the complete test hardfile SHA-256.
The harness supplied both endpoints. Separately, FS-UAE mounted the
15,120-block clone written by the host harness using Dolly's staging
code. The retained file matched the source, the old recycled file was
absent, and a newly deleted file appeared in the bin. The source
partition matched the original byte for byte.

A second native SFS/0 run supplied both endpoints and the omission
choice through the harness. Confirming all three entries in the actual
Warning Review wrote and read back 7,741,440 destination bytes. The RDB
and all bytes outside the destination matched the input before mount.
On the next boot, the native clone mounted successfully. The retained
file matched its source SHA-256, the old recycled file was absent,
and the newly deleted file appeared in `.recycled`. The endpoint
picker was outside this test.

The standard Dolly executable then passed the complete SFS/0 workflow
in FS-UAE. Both endpoints were chosen in their respective Partition
pickers on `uaehf.device` unit 1, with SF1 as source and SF0 as
destination. Cancel preserved the full hardfile SHA-256. The confirmed
operation reported 15,120 sectors and 7,741,440 bytes copied. The RDB
and all bytes outside the destination matched the input before mounting.
After reboot, the native clone mounted, the retained file matched its
source SHA-256, the old recycle entry was absent, and a new deletion
appeared in `.recycled`.

### 512-byte device geometry and wider SFS/2 blocks

The host suite checks 512n, 512e, 4Kn, conflicting reports and classic
drivers with an unknown physical size. The native device-open mock checks
that a 4096-byte logical sector is refused before opening the device.

AmiPart formatted SFS/2 version 4 fixtures with 1024-, 2048- and 4096-byte
filesystem blocks on 512-byte sector images. The compiled MC68000
`sfs.plugin` passed Smart Copy, growth and shrink at each width in the
module harness. Independent checks verified both destination roots and
their absolute offsets, checksums, bitmap free counts and source image
immutability. A handler-level run with populated volumes and an actual
512e/4Kn controller probe are pending for the next integration batch.

### PFS/3 Smart Copy with stored geometry

The host regression checks the original and staged geometry fingerprints,
refuses source and destination geometry that disagree with the extents,
and refuses a pending operation. The original source fails verification
against the staged fingerprint as expected.

The MC68000 module in vamos planned, staged and verified compact and
super-index fixtures with 512-byte sectors and equal-sized partitions
at different physical offsets. The destination used four heads instead
of two, and HighCyl changed from 16 to 8. A different target geometry
submitted after planning was refused before staging. Independent readback checked
that the root extension matched the destination geometry, the remaining
reserved metadata and allocated payload were intact, the free-sector
payload was skipped, and each source SHA-256 remained identical.
AmigaOS mounting and file readback on populated RDB volumes remain
in the handler test batch.

### PFS/3 compact Smart Copy metadata audit

The host regressions check that a compact bitmap may omit a free page
when the free count agrees. They reject invalid reserved bitmaps, count
disagreements, bitmap pages marked free, inconsistent extension flags
and postponed operations. Verification detects changes to a clean root
extension even when the ordinary allocation bitmap is unchanged.

The MC68000 module in vamos copied two compact fixtures with 512-byte
sectors, one with a clean root extension and one without an extension.
It refused three other fixtures during planning, for a postponed
operation, a bitmap page marked free and a reserved free count mismatch.
The refused cases produced no target image and all five source hashes
remained identical. Test the same cases with handler-formatted RDB
fixtures during the AmigaOS batch.

### PFS/2 allocation preview with wider filesystem blocks

PFS3AIO 20 writes a PFS/2 root for filesystem blocks larger than
512 bytes. The reserved bitmap begins 512 bytes into the root
cluster even if that location falls inside a logical block.
[PFS3AIO formatter](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/format.c#L692-L722)

The allocation tests use 512-byte device sectors and PFS/2 fixtures
with filesystem blocks of 512, 1024, 2048 and 4096 bytes. They verify
occupied blocks and the count outside the destination, and reject
bad stored geometry, a bad reserved bitmap and a missing bitmap page.
The 512-byte fixture also verifies that the PFS/3 Smart Copy writer
rejects a PFS/2 root even when the block sizes match. The AmigaOS batch
still needs handler-formatted volumes and Warning Review checks.
The same allocation regression passed in the MC68000 build under vamos.

The root classification regression distinguishes PFS/1 from PFS/2
under the same selected RDB layout, checks that a root read stays in
the partition and covers an I/O failure at that sector. In the AmigaOS
batch, select a 512-byte-block PFS/2 source declared as PFS/3 in the RDB,
then run Smart Copy and Clone and resize against matching and mismatched
destinations. Expect an allocation review without a destination RDB
change proposal. Cancel the review and compare both disk images.

### Overwrite review for unmounted PFS destinations

The host regression identifies a PFS/1 volume and PFS/2 volumes with
512-, 1024-, 2048- and 4096-byte blocks on 512-byte sectors. It covers
label extraction, an invalid label, a missing boot signature, a root
outside the selected extent and a broken allocation bitmap. An invalid
label or bitmap still permits a warning when the boot and root sectors
identify the layout.

In the AmigaOS batch, use sector copy or restore against an unmounted
PFS destination. Expect the volume name, the on-disk format and the
ten-second delay in Warning Review. Cancel and compare the destination
image. Repeat with an invalid label and check that Dolly identifies the
partition in the warning.

### Overwrite review for unmounted SFS destinations

The host regression identifies SFS/0 v3 and SFS/2 v4 with 512-, 1024-,
2048- and 4096-byte filesystem blocks on 512-byte sectors. It checks
label extraction, use of the end root after a bad start-root checksum,
refusal when both roots fail, a mismatched extent and handling of an
invalid label. Identification still succeeds with a pending transaction
or a damaged bitmap.

In the AmigaOS batch, run a sector copy or restore into each unmounted
SFS layout. Check that Warning Review identifies the destination and
requires the ten-second delay. Cancel and compare the destination image.

## Disk Vet read-only development checks

`disk_vet_readonly_metadata` uses synthetic OFS/FFS volumes and RDB wrappers
to cover clean DOS/0–DOS/3, a root checksum error, a bitmap checksum
error, an out-of-range file reference, a directory cycle, bitmap/free
disagreement, a read failure, cancellation, a truncated HDF and a
multi-partition HDF that must not be auto-selected. New selection fixtures
distinguish a healthy first partition from a corrupt second partition, and
assert that reads stay outside the unselected partition. Other cases include
invalid selection, cancellation before filesystem reads, omission of an
unsupported filesystem, truncation and overlapping extents. Each test checks
the source bytes after analysis. In the initial build DOS/4–DOS/7 were
partial audits; see the DOS/4–DOS/5 follow-up below.

Disk Vet development build: host Release and ASan/UBSan CTest each passed
40/40 (LeakSanitizer was disabled in the restricted host runner). The
MC68000 Release target cross-built. Independent amitools 0.8.1 fixtures
with nested files and file extensions checked clean on DOS/0–DOS/3;
DOS/4–DOS/7 correctly reported partial coverage.

On WinUAE with AmigaOS 3.2, the native window reported a clean FFS ADF,
a bad root checksum, a partial DOS/7 audit, and a clean single-partition
RDB HDF. **Stop** interrupted a larger audit and its partial log saved
to RAM:. On AmigaOS 3.1, a clean OFS ADF and the RDB HDF passed; log
export to the source volume was refused and export to RAM: succeeded.
SHA-256 of all fixture input images matched before and after the
emulator tests. These tests did not attach physical disks or test 2.04.


Multi-partition picker follow-up: host Debug and ASan/UBSan CTest each
passed 40/40 (LeakSanitizer disabled); the MC68000 Release target cross-built.
Automated WinUAE QA on AmigaOS 3.1 and 3.2 used an amitools two-partition
DOS/1 HDF: **Scan** disabled before selection, **Cancel** after reading only
RDB metadata, first partition reported no findings, and second partition
reported the intentionally damaged root at volume-relative block 880.
All three logs exported to RAM: on both systems. The HDF SHA-256 matched
before and after each run. Manual review and physical hardware qualification
are separate; 2.04 was not part of this test.


DOS/4–DOS/5 follow-up (layout: [ADFlib format reference](https://adflib.github.io/FAQ/adf_info.html)):
synthetic cases cover nested and chained caches,
a bad checksum, invalid owner and record framing, a free cache block,
a cache cycle, an unreadable cache block, missing and duplicate records,
mismatched type/name/size, and cancellation mid-cache. A cache-only pointer
does not trigger a block read. Source bytes are compared after each case.

Independent images generated with [amitools 0.9.0](https://github.com/cnvogelg/amitools/releases/tag/v0.9.0)
exercise both DOS/4 and DOS/5 with nested and empty directories, multiple
cache blocks in a directory, and an 83,583-byte file with extension blocks.
The host checks traversed both healthy images; a separate DOS/5 copy with a
stale cached name and an intact checksum reported a mismatch. SHA-256
matched for all three inputs before and after the checks. Debug and
ASan/UBSan CTest each passed 40/40 (LeakSanitizer disabled); the MC68000
Release target cross-built. This change still needs WinUAE 3.1/3.2 GUI QA.


DOS/6–DOS/7 follow-up (layout: [AmigaOS LNFS documentation](https://wiki.amigaos.net/wiki/DCFS_and_LNFS_Low_Level_Data_Structures#Long_Name_File_System_(LNFS))):
synthetic cases cover the 107-byte name boundary, name and inline-comment
length errors, conflicting inline and external comments, out-of-range,
shared, free and unreadable comment blocks, a wrong owner, a bad checksum,
a bitmap reload after an external comment, and special links remaining
incomplete. Source bytes are compared after each case.

Independent images generated with amitools 0.9.0 include DOS/6 and DOS/7
ADFs and a DOS/7 RDB HDF with 107-byte directory and file names, 79-byte
inline and external comments, and an 83,583-byte file with extension
blocks. The host runner and MC68000 runner in Vamos checked all three
healthy images and rejected a DOS/7 copy with a valid comment-block checksum
but wrong owner at volume-relative block 1038. Both runners also repeated
the three independent DOS/4–DOS/5 cases above. SHA-256 remained unchanged
for all seven images. Debug and ASan/UBSan CTest each passed 40/40
(LeakSanitizer disabled); the MC68000 Release target cross-built.
The GUI run in WinUAE 3.1/3.2 is still pending.


Disk Vet boundary regression: a synthetic RDB partition starts at the 4 GiB
offset; the portable reader reaches it correctly and refuses the same
source with its last byte missing, without reading that partition. Sparse
fixtures exercise the 2,097,152-block audit cap, the allocation bitmap
extension chain and cancellation in that chain. A DOS/5 directory with
4,096 pending entries completes; entry 4,097 produces an explicit incomplete
result. Host Debug and ASan/UBSan CTest each passed 40/40.

A separate host run used actual sparse HDF files through the POSIX adapter:
the volume beyond 4 GiB passed, its one-byte-truncated copy was refused,
and the SHA-256 of both was unchanged. With temporary allocation-failure
injection on DOS/5 ADF and DOS/7 HDF, each of seven allocations per
fixture produced an incomplete result and all tracked allocations were
released. This is host-side evidence, not a WinUAE run or an extension of
the native signed 32-bit file-size limit.


Disk Vet diagnostic-only follow-up: assert different log reasons for a
directory queue cap, volume block cap, failed allocation in a source read,
short reads, I/O errors, and RDB extents beyond the known image length.
These refusals remain incomplete. The native open-failure path reports
incomplete rather than not analyzed, retaining the native 2 GiB limit.
Host Debug and ASan/UBSan CTest passed 40/40; the MC68000 GUI cross-built.
Actual GUI log behavior is still pending on WinUAE.

Disk Vet Stop regression on the host: cancel at each of 59 stop checks
across a healthy DOS/5 cache ADF, a DOS/7 long-comment ADF with bad
ownership or a read failure, and a multi-partition HDF. Compare with
the uninterrupted scan up to that point: exact bytes read, findings,
diagnostic counts and picker calls. No further source reads or log
entries are allowed after cancellation; all fixture bytes stay unchanged.
This checks the audit core; the window's Stop button and Save log still
require WinUAE verification for the current candidate.

Disk Vet partition-isolation regression: a synthetic two-partition HDF
with extra trailing sectors allows reads only from the known RDB
metadata sectors and the chosen partition. For each partition, healthy
DOS/5 and DOS/7 images complete and eight out-of-range or reserved
references are rejected, including a cache-only entry. Assertions check
the specific finding, zero attempted out-of-range reads and unchanged
image bytes. No change to the executable or claim of WinUAE coverage.

Disk Vet RDB diagnostics: faults on the second PART read distinguish
short read (actual partial bytes counted), I/O failure, unavailable
media, unsupported reading, and lack of memory from a fully read PART
with a bad checksum or a partition extent beyond the image. All seven
cases are incomplete, without offering the partition picker or reading
either filesystem. Host Debug and ASan/UBSan CTest passed 40/40; the
MC68000 GUI cross-built. WinUAE verification is still pending.

### Font picker and Sheep Counter log

Regression cases for the fixed-width policy: the interface requester
continues to show both Courier and Helvetica; the log requester excludes
Helvetica and Times. Explicitly entering a proportional font must not apply
that font. Loading a saved proportional log font must use a fixed-width
fallback, leaving the preference file untouched.

Earlier baseline in WinUAE 3.2: Surface Scan on the read-only synthetic
VETGOOD: partition processed
1760 of 1760 sectors (LBA 88–1847) with no errors or retries. The source
HDF SHA-256 was unchanged. Sheep Counter showed 100%, disabled Pause
and offered Close. Show Log opened the completed log; the body used the
log font while status and buttons retained the interface font.

### Reconstructed RDB output

- Host Release: 47/47, including interrupted writes, stale target,
  injected flush/readback failures and no RDSK commit on PART failure.
- WinUAE / AmigaOS 3.2: GUI export and confirmed offline UAE-IDE write
  passed on a 5 MiB disposable image. Full readback matched the expected
  image; backup matched the original prefix; only LBAs 0, 3 and 4 changed.
  The source HDF was unchanged and the target was not mounted.
- AmigaOS 3.1 and physical hardware: not exercised for this write path.

### Requester consolidation

- MC68000 GUI build passed. Host Release: 49/49.
- WinUAE / AmigaOS 3.2 at 640x256: the native Abort Undelete requester
  returned to the file selection on No and to the idle main window on Yes.
- The multipart Restore test presented five missing parts in one Dolly review.
  Cancel did not enter ASL. Locate files opened the existing per-part dialogs
  and ASL accepted all five replacement paths. The downstream write review
  was cancelled; no restore was performed.
- Runtime coverage here does not include AmigaOS 2.x or 3.1.
- Native plain-text wrapping follow-up: AmigaOS 3.2 at 640x256 rendered
  RDB actions and the operation-in-progress dialog as Intuition requesters.
  The latter showed separate Source and Destination lines, wrapped both
  paths and rendered a literal percent sign. Cancel and Resume returned
  the non-affirmative result; this test performed no disk I/O.

### Disk Vet offline root checksum write (experimental, 34f03f5)

- Host Release: 50/50; mock-sector tests cover missing backup, busy unit,
  flush refusal, stale DMA/sector comparison, one-sector write and undo,
  refusal to undo changed bytes, and uncertainty if the driver partially
  changes the sector or reports an error after writing. MC68000 build passed.
- WinUAE / AmigaOS 3.2, A600/ECS, 68020, ROM scsi.device unit 0, IDE,
  synthetic 1,892,352-byte RDB HDF with both partitions marked no-automount.
  Binary SHA-256: `4da552eb9fb7375fd2e51cbeffd3871bd94a8d5b7a5980f4e8ec5315dfe25e78`.
  Disk Vet repaired the checksum on the second partition, DOS/1:
  absolute LBA 2728, partition root block 880.
- The 1,536-byte journal was saved to a separate DOS volume and checked.
  The original and repaired sector snapshots differed only at byte 21.
  The after-sector longword sum was independently checked as zero.
  The program completed a fresh audit at 4/4 with no findings, including
  a cold restart/reopen (no Repair button on the clean partition).
- Warning Cancel produced no backup; RAM: and an existing backup name
  were refused. Undo in the retained device session passed, and after
  closing WinUAE the entire HDF SHA-256 was identical to the original:
  `5db47806a16d8beaf5bfc1490b8fdfd7e6600dd2d589741fd747d77ec78d2828`.
  A second repair changed only byte 1,396,757 across the whole HDF,
  with the repaired sector exactly matching the journal; repaired SHA-256
  `700a55231da018379e378a1149a367dbbca81b450810040829c04f69ac2fc955`.
- No physical-disk, AmigaOS 3.1 or 2.x execution for this new write path.
  An on-disk journal is retained, but restoring it across sessions is not
  yet implemented.

### Disk Vet restore from a saved journal after restart (d161fb5)

- Host Release 50/50; cold-journal codec, length/CRC/version refusal, root
  bounds, full-media comparison, changed non-root bytes and Stop tested.
  MC68000 build passed.
- WinUAE / AmigaOS 3.2, ROM scsi.device unit 0: saved the DVB2 journal
  during repair, closed the emulator, and started a clean session.
  A deliberately damaged journal was rejected. The genuine journal was
  refused on a same-size peer with the same RDB and repaired root but one
  differing non-root byte at offset 409,655. The peer image SHA-256 stayed
  dcf42ff8137749b1085892578d8b1ea20ab1653b6a17f17e26d2e6e7c539dca3.
  These negative tests used the preview build, identical except for
  shortening the Restore button label to fit.
- Final binary SHA-256
  031d1c497c33b7107330842c4b1b1932538897cfe45fd8c351807b642e603f39:
  clean audit, readable Restore button, Warning Cancel, then confirmed
  restore from the saved file on the original disposable disk. The journal
  was retained and after shutting down WinUAE the complete 1,892,352-byte
  HDF had the same SHA-256 as before repair:
  5db47806a16d8beaf5bfc1490b8fdfd7e6600dd2d589741fd747d77ec78d2828.
- No physical-disk, AmigaOS 3.1 or 2.x execution for this new restore path.

### Disk Vet persisted undo on AmigaOS 3.1

- WinUAE A600/ECS, 68000 real speed, Workbench 40.5, ROM scsi.device unit 0.
  Binary SHA-256 031d1c497c33b7107330842c4b1b1932538897cfe45fd8c351807b642e603f39.
  The original 3,696-sector fixture was refused as out of bounds under
  this ROM/controller combination. Zero-padding the disposable HDF to
  4,032 sectors resolved the capacity mismatch without changing its RDB.
- Original and cold-restored HDF SHA-256:
  b52faa0cc601f12f4911fbd393247e2550002fe40119f0266188f5b18e7060cf.
  Repaired SHA-256:
  bd527942ac4e555198dee77ac9b3b1c5848ae6a629925a89b78214bb22022b68.
  Independent comparison: exactly byte 1,396,757 changed at absolute LBA
  2728. Independently verified both CRCs and both sector versions in the DVB2
  packet. Confirmed clean post-repair and post-restart audits before using
  the saved file. Full-image hash after restore and emulator shutdown
  matches the original, and the journal is retained.
- Warning-screen-to-summary for repair: 136.1 s for this single stock-speed
  emulator run, including input and the complete read-based verification.
  This is an observation, not a physical-disk throughput benchmark.

### Disk Vet optional sector backup (36c54a4)

- MC68000 build, SHA-256
  fb7a35bce4e172d71c70a0dd59cd810284acc16e3ce1fa12a5a98fee0d2053e9.
- WinUAE / AmigaOS 3.2, ROM scsi.device unit 0, disposable 1,892,352-byte
  DOS/1 fixture: Cancel reported no write. No file produced the explicit
  in-memory-only warning, created no journal, passed the post-repair audit,
  and restored the original sector in the same window. Save backup produced
  a valid 1,536-byte DVB2 journal, passed the post-repair audit, and allowed
  same-window undo without modifying the journal.
- After shutdown the final full disk hash matched the fixture:
  5db47806a16d8beaf5bfc1490b8fdfd7e6600dd2d589741fd747d77ec78d2828.
  The optional prompt itself was not run on AmigaOS 3.1 or physical hardware.

### Disk Vet verification speed, 68000 (matched emulator trials)

- CRC-32/ISO-HDLC now uses one byte-table lookup and the RDB identity
  read uses 4 KiB batches. The same bytes feed the same checksums;
  disk bounds, offline checks, original-sector comparison, and write
  readback still apply. Host Release 50/50, including an independent
  bitwise CRC reference on long and split input. MC68000 build passed.
- WinUAE repeatable setup: same 3.1 A600/ECS ROM, 68000 real speed,
  scsi.device unit 0, same geometry and independent identical disposable
  2,064,384-byte HDFs. One run per binary, fast then baseline, from Write
  sector click to audit summary (polling at most 0.6 s). Baseline 126.322 s;
  optimized 79.650 s (36.9% less elapsed time). No hardware extrapolation.
- Executables: baseline 661,012 B, SHA-256
  fb7a35bce4e172d71c70a0dd59cd810284acc16e3ce1fa12a5a98fee0d2053e9;
  optimized 662,144 B, +1,132 B, SHA-256
  071683c2fae15c7b5bfe8c1535be2307212003097dca403670fe51dd477efd9b.
- Both complete repaired HDFs were byte-identical (SHA-256
  bd527942ac4e555198dee77ac9b3b1c5848ae6a629925a89b78214bb22022b68),
  differing from the original in only byte 1,396,757. The DVB2 files
  were also byte-identical (SHA-256
  6220e7274a1305bb10f0418623b833eee40f510d4dc09ad1ce9f837fc560726c).
- After a cold restart, the optimized version accepted the baseline
  backup and restored the whole HDF to the original SHA-256
  b52faa0cc601f12f4911fbd393247e2550002fe40119f0266188f5b18e7060cf.
  Restore click-to-summary was 69.811 s; no paired restore timing in this run.

### Classic OFS/FFS bitmap rebuild to a staged copy

- Host Release 50/50 and MC68000 build. Host cases cover a two-page
  rebuild crossing the 4,064-bit page boundary, a corrupt page checksum,
  invalid flag with a valid root checksum, cancellation, bad parent
  links, extra bitmap pointers, unsupported links and DOS variants,
  invalid OFS data ownership, and a clean map producing no changes.
- In WinUAE / AmigaOS 3.2, exact candidate SHA-256
  5a0f25a8ec4b62ed2065c41fca3cbefb0eed892bf456e8a0a6902073bdf1ceed.
  ADFs were ordinary files in a host-backed drawer, not attached or
  mounted as disks. The independently formatted 901,120-byte OFS and
  FFS fixtures contained two nested drawers and a 3,777-byte file.
  A file payload block (869) was marked free and an originally free
  block (1200) marked used; the bitmap checksum was valid.
- With root flag still valid, only LBA 881 changed in OFS and FFS.
  With the FFS flag cleared, only LBAs 880 and 881 changed. Each
  result matched its pristine whole image byte for byte before mounting
  (FFS SHA-256 5e2aa1ab5d352e9cd578c39af68de0592ab39760408310fce849acef2d273baf;
  OFS SHA-256 9ae49fc0aa05caa31028c9e1995f2b1a46127b32f35ca65866fda4ec95c5db4c).
  All damaged input files were unchanged. A separate file-only rescan of
  the repaired FFS image completed 4/4 with no findings.
- Confirm Cancel left no output and no source changes. The same FFS
  corruption plus an invalid file parent was refused before any output.
  No in-place bitmap writes; no 3.1, 2.x or real-hardware execution for
  this change.

### Offline DOS/0–1 bitmap repair and durable journal rollback

- Release host: 50/50; MC68000 GUI build. Host memory-disk transaction
  checked 42 injected interruptions across apply and rollback: initially
  valid and initially dirty root, failure before the sector write, failure
  after the sector write and failed flush, at every write in the two-page
  sequence. A fresh rollback using only the decoded journal restored the
  entire original fixture byte for byte in all 42 cases. The fake device
  asserted every bitmap page write followed a flushed dirty root. A
  third/torn sector version, changed non-journal sectors, no journal,
  cancelled comparison, busy unit, damaged or short journal were refused.
- WinUAE AmigaOS 3.2/A600 ECS/68020, disk attached only as offline ROM
  `scsi.device` unit 0, IDE, 3,153,920-byte disposable RDB HDF with both
  partitions set to no automount. The selected DOS/1 `VETBAD` had live
  file blocks 870 and 4100 marked free in separate bitmap pages. No
  partition was mounted during testing. MC68000 binary SHA-256
  `22c269363d7d201850f95d9d5f300ac7c51f3aaeb51cb254f852a5ba1a02c244`.
- Dolly saved, flushed and verified a 4,096-byte DVM1 journal on a
  separate host-backed DOS volume. The direct repair passed the GUI's
  final 4/4 audit. Cold comparison showed the whole disk byte-identical
  to the independently made pristine reference
  (`e1bb45772bafb369a84b5ea41916d9704638ba8f5b7049e3797f991ce378840e`).
  Only bitmap LBAs 2729 and 3048 changed in the final image; root LBA
  2728 had its original valid bytes again.
- With WinUAE stopped, the same disposable HDF was put into a
  deterministic interrupted-apply state: root dirty, first bitmap page
  repaired and second page still original. After a cold start Dolly
  reported the dirty root, reopened the verified DVM1 journal from ASL,
  and restored the original bitmap and root. After shutdown the HDF was
  byte-identical to the damaged input
  (`4870bb15a7bab768875391dd9d01497f240584ea7a3acc4deba33ce3379c54e6`).
  The journal remained intact. The mixed native state was simulated;
  actual write/flush failure injection was performed on the host.
- No real-hardware, AmigaOS 3.1 or 2.x execution for the new path.

### Offline Disk Vet bitmap repair: newer FFS variants (2026-12-06)

Host Release: 50/50. Added independent DOS/3, DOS/5 and DOS/7 transaction
tests for preserving unclassified allocated bits, repairing referenced
data/cache/comment blocks, decoding the rollback journal, restoring the
original bytes and refusing unverifiable metadata. The newer FFS modes
refuse journals that would introduce new free bits in a forward repair.

WinUAE / AmigaOS 3.1 (Workbench 40.5, DOS 40.3), A600 ECS / 68020:
ROM `scsi.device` unit 0, unmounted synthetic RDB HDF copies, 4,032
sectors each. Candidate executable SHA-256:
`f2dba5d5f26047983e69bd1bbff7817eaf5dff4443413394cf494752db3b3c91`.
Each repair changed exactly LBA 2729 and the entire HDF matched an
independent pristine image. For each rollback, the closed test image had
its root switched to the expected dirty version while retaining the
repaired bitmap, then was cold-booted and restored using its 2,560-byte
DVM1 journal. The complete HDF matched the pre-repair damaged copy.

| DOS type | Referenced block flags repaired | Write | Cold rollback |
| --- | --- | --- | --- |
| DOS/0, OFS control | One OFS data block | Exact | Exact |
| DOS/3, international FFS | One file data block | Exact | Exact |
| DOS/5, directory cache | A file data block and two directory cache blocks | Exact | Exact |
| DOS/7, long names | A file data block and an external comment block | Exact | Exact |

These are offline reads and writes to emulator copies. No filesystem
handler mount, physical controller or AmigaOS 2.x execution is claimed.

Repeated the same DOS/3, DOS/5 and DOS/7 native cases on AmigaOS 3.2
(Workbench 47.33, DOS 47.30) with the same executable and fixtures.
Each repaired and rolled-back image matched the corresponding 3.1
reference. Separate DOS/5 and DOS/7 trials combined bitmap damage with a
bad cache or comment block checksum. Both refused writes, created no
journal and left the entire input HDF unchanged.

### DOS/7 external comment detachment in a new copy

Host Release 50/50. Tested damaged external comments belonging to files
and directories, refusal for shared or out-of-range references, bitmap
inconsistency, I/O errors, and cancellation.

WinUAE / AmigaOS 3.2, A600 ECS / 68020, plain 901,120-byte DOS/7 image:
candidate executable SHA-256
`d28b6f7ee3c016169736022e568b005c3c65a4a63974c6868b88738a80fdb0f6`.
The warning named the long-name file, external comment block 890, and
entry sector 867. Cancel created no output. Confirming produced a copy
with a clean Disk Vet audit and SHA-256
`c1b850877f500985ab2d0af1bd857ceb5fd0010d80085a5779dd2b7e7d7aadd5`,
byte-for-byte identical to an independent reference. Only entry
sector 867 differed from the source; the bitmap, detached comment block
and file contents did not change. Source SHA-256 remained
`b6d4e80d8821d3c56defa35d6145980584697aec159e7b1d041ec2460988fcb4`.

### DOS/5 cache rebuild in a new copy

Host Release 50/50, including rebuilding two blocks in one existing
chain, preserving canonical metadata, and refusal for missing or
misowned caches, cycles, incorrect hash buckets, separate damaged
directories, bitmap conflicts, I/O errors and cancellation.

WinUAE / AmigaOS 3.2, A600 ECS / 68020, unmounted DOS/5 ADF (901,120 bytes).
Candidate SHA-256 `f18becf73b34972377c1aac3f64b454dab861209c0e336d77c671d85d694193e`.
A valid-checksum stale size in directory block 867's cache was corrected
only in a staged copy. The output passed the full audit and matched the
pristine image exactly (SHA-256
`0fc858b57edacca290f8af8ea70d400ce2d1c7e40e10393c9fa28a988ac313ab`).
Only cache sector 868 differed from the source; the source remained
unchanged. Cancel created no output. A cache whose header named the
wrong directory also produced no output and left the source unchanged.
No native disk or AmigaOS 2.x execution is claimed.

### Disk Vet offline metadata repair and optional journal

Host Release: 50/50 tests passed. The native MC68000 executable was
also built. The repair suite exercises exactly one sector in session
mode and refusal to omit the file for a multi-sector plan. It also
checks DVM1 compatibility, DVM2 metadata plan replay, interrupted
writes and restores, and refusal when a live sector matches neither
recorded version.

WinUAE, AmigaOS 3.2, 68020, 8 MiB Fast RAM, on disposable offline RDB
images attached as ROM `scsi.device`, unit 0. The native build tested
below has SHA-256
`b4777e11ed26ef75e62ed08636c1fa5b94bbe5b80b93dbfda2b604ea59634194`.

| Fixture | Action | Result |
| --- | --- | --- |
| DOS/5, damaged directory cache | **Session only**, then compare the HDF on the host | Entire HDF matched the clean reference. No journal was created. |
| DOS/5, fresh copy of the same damage | **Session only**, then **Undo repair...** | The whole HDF matched the original damaged image. No journal was created. |
| DOS/7, damaged external comment | **Save journal**, then confirm discard | The full HDF matched the intended repaired image. Only LBA 2715 changed; the old comment block was not overwritten. The DVM2 journal was 2,560 bytes. |
| DOS/7, after simulating an interrupted transaction with a dirty root | Restart, audit, then **Restore journal** | The full HDF matched the original damaged image, byte for byte. |

No physical Amiga or AmigaOS 2.x execution was performed for this change.

### Release package regression for Disk Vet

The internal MC68000 ZIP `Dolly-RC-0e7496f-m68k.zip` was built from
`0e7496f` with the established GCC Release configuration. Archive
SHA-256:
`1c93d07cf4d19925a761ee4bc8c8c10c77d482ffa82e12c9e7f53e9b0739d4e5`.
All 17 archive entries and the extracted checksum manifest were checked.
The package includes Dolly.info, the license, documentation and all three
plugins. The plugins are byte-identical to their Alpha 7 counterparts.
This testing archive retains the Alpha 7 title in the binary; it does not
replace the Alpha 7 release.

Host Release: **50/50** tests passed. WinUAE / AmigaOS 3.2 used the
binary extracted from the package, on disposable offline RDB HDFs
(68020, 8 MiB Fast RAM). The separate plugin probe found and loaded
the bundled OFS/FFS, PFS and SFS modules from `PROGDIR:Plugins`; this
was a discovery and loading test, not a filesystem write test for PFS/SFS.

| Fixture | Package regression result |
| --- | --- |
| DOS/3 allocation bitmap | Repaired image matched the reference byte for byte; only the planned bitmap sector changed. The DVM1 journal restored the original bytes after a restart from a simulated dirty-root state. |
| DOS/5 directory cache | A session-only repair matched the clean reference. In a separate run, session-only repair followed by Undo restored the complete original HDF. Neither run saved a journal. |
| DOS/7 external comment | Detachment changed only the planned entry sector. The DVM2 journal restored the entire damaged HDF after a restart from a simulated dirty-root state. |

On WinUAE / AmigaOS 3.1 the same extracted binary repeated the DOS/5
session-only repair and Undo. The original HDF checksum returned and
no file appeared in the backup directory. No physical Amiga or
AmigaOS 2.x execution was performed for this package.

## Earlier Alpha 8 candidate qualification

MC68000 executable from source commit `be2d028`; SHA-256 `906d47f348b705d2e52c49dfc83614b4657d4ae860a98444f0be0636c8fa935d`.
The private ZIP checked in both environments was 563,110 bytes, SHA-256
`0fb4cd2bbb68b9d47535c8adb7d84425ebd72a1c90ced4ee3c92a50b7ac9b7b7`.
The executable was identified as Dolly 8.0 in the standard version tag
and Dolly Alpha 8 in the native window. ZIP CRC, the per-file manifest,
the icon and all three unchanged Alpha 7 plugin binaries were verified.
Release host suite: 50/50.

| Environment | Exact Alpha 8 result |
| --- | --- |
| WinUAE / AmigaOS 3.1 | Launched Dolly from the extracted ZIP and observed the Alpha 8 title. |
| WinUAE / AmigaOS 3.2 | Launched the extracted ZIP. Cancelled a DOS/5 cache repair at the final confirmation after selecting session-only undo; the entire HDF was unchanged and no journal was created. |
| WinUAE / AmigaOS 3.2 | A DVM1 journal was refused on a same-size, byte-different DOS/3 HDF. The requester reported that no sectors were written; the entire HDF's SHA-256 was unchanged. |
| WinUAE / AmigaOS 3.2 | A DOS/3 image requiring root and bitmap changes opened the rollback journal saver directly, with no session-only option. Cancelling preserved the entire HDF. |

The full forward/undo regression described above used the previous
release-style ZIP before the version bump, not the Alpha 8 executable.
No AmigaOS 2.x or real Amiga runtime tests were run for this candidate.

## SFS read-only audit in WinUAE / AmigaOS 3.2

The native MC68000 executable from `a5a06c1` (SHA-256
`3fcd19a3ce21e49bb34a4f1b593c51b7a7a24b29793dd18a747cbb70998a8ade`)
was run in the GUI via **Disk Vet → Filesystem audit → Physical device**
(`scsi.device`, unit 0). Four synthetic RDB HDFs had a single 128-block
partition, with 512-byte sectors and filesystem blocks. They were attached
read-only and each full HDF's SHA-256 was unchanged after the audit.

| Fixture | Observed result |
| --- | --- |
| SFS/0 v3, valid supported metadata | No issues in the checks performed, 4/4, 10 sectors read. |
| SFS/0 v3, bad start root checksum | Block 0 invalid checksum, end root candidate, checks not completed, 5 sectors read. |
| SFS/2 v4, valid supported metadata | No issues in the checks performed, 4/4, 10 sectors read. |
| SFS/2 v4, bad end root checksum | Block 127 invalid checksum, start root candidate, checks not completed, 5 sectors read. |

The damaged images differ from their counterparts by one checksum byte.
Repair/Restore were not offered in any run. The screen at 640×256 clips
the end of some longer log lines. This verifies the GUI diagnostic
path for synthetic whole-device RDB fixtures, not a mount trial, a
complete namespace/contents check, or a repair. Native File selection
was not exercised in this run.

## SFS root repair to a new HDF

Commit `1c14883`, native binary SHA-256
`bc1893e48c73cb9d2c12ef60faf748e3c93f879efe59b0e8d82589d7c890292c`.
Release host tests: 50/50. MC68000 cross-build passed. Host tests verified
repair of an isolated bad root checksum, regeneration of derivable
geometry, preservation of the root's sequence field, and refusal for
contradictory anchors, unreadable blocks, damaged referenced metadata,
pending transactions and cancellation.

WinUAE / AmigaOS 3.2, **Disk Vet → File → Repair...**:
- Synthetic SFS/0 v3 with a bad start-root checksum: the new flat HDF
  matched the complete pristine reference byte-for-byte. Cancelling at
  the final confirmation created no output.
- Synthetic SFS/2 v4 with a bad end-root checksum: the new flat HDF matched
  the complete pristine reference byte-for-byte.
- Both damaged inputs retained their original full SHA-256.
- A legacy test image with a plausible SFS/2 root but missing or invalid
  referenced administrative/index blocks did not offer Repair.

Native mount and file readback are not yet qualified. In a separate
attempt to create a handler-formatted fixture, the blank temporary
SFSQA device remained unformatted; system Format returned
`packet request type unknown`. This was a fixture setup failure
before repair, not a test of mounting either repaired image.

### Cold mount and payload check: SFS/0

Follow-up on the same `1c14883` MC68000 executable. An 8 MiB disk
image with an SFS/0 v3 RDB partition and a deterministic 33,000-byte
`Marker.bin` was produced with [AmiDisk](https://github.com/alfishe/amidisk/tree/a4faa7b).
For the RDB fixture, both roots' partition start/end were set to the
absolute RDB byte positions and checksums recomputed before taking the
baseline. SmartFilesystem 1.279 was embedded in the RDB. WinUAE / AmigaOS
3.2 cold-mounted the pristine baseline and the guest read the exact payload.

One byte in the start-root checksum at LBA 512 was flipped on a separate
copy. Dolly used **Disk Vet → File → Repair...** to write a new image.
The damaged source HDF retained SHA-256
`9d67000f0af6236164f346de9c0e4672fd111d1606645ce19cb0a1b712603e45`.
The whole repaired HDF matched the pristine baseline, SHA-256
`d9be79ec3d5289b67d079f058eae53bededee2cc2aaef2e2f3a409d48e947cbf`.
In a separate WinUAE start, the repaired HDF mounted and the 33,000-byte
marker copied from the mounted Amiga volume matched the original byte
for byte (SHA-256 `93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44`).
The repaired HDF retained its SHA-256 after this mount/read. This
qualifies only this SFS/0 case; native mount/readback for SFS/2 remains open.

### Cold mount and payload check: SFS/2

Follow-up on the same `1c14883` MC68000 executable. The disposable
8 MiB SFS/0 fixture above was adapted to SFS/2 v4 for this test,
including root IDs/version and checksums, directory object records,
extent leaf records and RDB DosTypes. This is a generated test fixture,
not evidence that the SFS/2 native formatter was run. SmartFilesystem
1.279 under WinUAE / AmigaOS 3.2 cold-mounted the pristine SFS/2 image
and the guest read the original 33,000-byte `Marker.bin` without error.

One checksum byte in the end root at LBA 16383 was changed in a separate
copy. **Disk Vet → File → Repair...** produced a new HDF that matched the
pristine image in full, SHA-256
`6e029fd49211f93644f6d020afb930e9f398b0d5e19a7a195cf605883898939c`.
The damaged source kept SHA-256
`953f1b66dfd0f7df2eb9924a1944316fa32c37bdc60f15c40604236ac9a4e49e`.
After a separate WinUAE start, the repaired volume mounted and copied
`Marker.bin` back byte-for-byte, SHA-256
`93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44`.
The repaired HDF's hash remained unchanged after mount and readback.
Neither this test nor the SFS/0 test qualifies repair in place,
arbitrary metadata reconstruction, or physical hardware.

### Whole-partition SFS evidence survey

Release host suite: 50/50; MC68000 build passed. Tests for both SFS/0
and SFS/2 include wrong self-block numbers, bad checksums, wrong root
geometry, a checksum-valid unanchored root, per-type log caps, a short
read with sector-by-sector retry, and cancellation. The selected RDB
partition was the only filesystem range read, and the inputs were unchanged.

The exact `022feef` native executable (SHA-256
`4034109c12ff48dd1b0825673bb4d9327468c3f61ee4a144ec9fb4fad5f247af`)
ran in WinUAE / AmigaOS 3.2 via **Disk Vet → File** with an 8 MiB SFS/2
HDF whose two root checksums were damaged. Stop retained a partial log;
a full run surveyed all 15,872 partition blocks, with 15,877 sector reads
including RDB and initial root checks. The saved log found 11 candidates
including OBJC, BTMP, BNDC and NDC; reported ownership as unknown and
offered no repair. The HDF SHA-256 remained
`8eaa309581ba15b57eae565eb71938e440450308df2ddc9773a7b3decc30eb42`.
No reconstruction, new image, mount or physical media write was
attempted by this survey.

### Top-level SFS link corroboration after loss of both roots

Release host suite: 50/50. The MC68000 GUI built successfully
(SHA-256 `8b1e9448ebbe77e69a7342201422f7112c4b6087c6018954b301ebdbfc27adfe`).
The host tests exercise both SFS variants with erased roots and a
detached, checksum-valid directory on a free block, then repeat with
a freed linked directory, index mismatch, hash loop, wrong hash
bucket, overlapping references, duplicate root object, stored
transaction, incomplete survey and Stop in the link pass. No trial
allowed either a repair plan or a claim that the current tree was known.

For separate host runs, both roots were zeroed on copies of the 8 MiB
SFS/0 and SFS/2 cold-mount baselines above. Both scans read 15,872
partition blocks and logged a coherent two-entry top-level candidate
with unknown freshness: OBJC 3, directory 8, HTAB 4, NDC 7 and BTMP
34–37. Each damaged source retained its whole-file SHA-256. These
are host runs on previously mount-qualified fixtures, not a WinUAE
run of this exact build. No recursive tree, file payload or generation
was verified.

### Multi-block top-level SFS directory and branched object index

Host tests extend the rootless SFS/0 and SFS/2 fixtures to two OBJC
directory blocks, two NDC leaves (including object ID 50), and an inner
and outer branch. They reject a broken backlink, a directory cycle,
a missing/rightward duplicate branch, a detached competing first-ID
leaf, a missing root-object branch and a free index block. Read fences,
unchanged source, no usable roots and no disk repair still apply.

Separate host runs on both erased-root 8 MiB fixtures still corroborate
the original topology, and each modified version independently reports
two directory blocks and three index blocks, with two entries whose
freshness remains unknown. The modified images are diagnostics fixtures,
not mount-qualified filesystems. All four HDF inputs retained their
whole-file hashes. Release host suite: 50/50; MC68000 GUI build passed
(SHA-256 `60a5f39c1ebf96bc9d071b946892fc94cd7cdfa3c3a0e8fab3114dc0ba17197a`).
This build has not yet been run in WinUAE.

### Rootless SFS file extent ownership and overlap

For SFS/0 and SFS/2, the host suite checks a fragmented file with a
chain crossing two BNDC leaves, reused blocks (the stale file points
inside an extent whose chain names a different object), physically
overlapping records, overlap with directory metadata, a free bitmap
bit, conflicting backlinks, duplicate BNDC children, a competing
extent index and cancellation. The tests use partition read fences;
they do not read payload or produce any write plan.

Separate host runs on copies of the 8 MiB erased-root fixtures test
three cases for each variant: missing owner backlink (inconclusive);
an injected owner backlink agreeing with the directory; and a
multi-block directory where object 50 still points to a chain owned
by object 3 (conflict reported at partition-relative block 38).
Changing the chain owner to 50 removed that conflict. The fixtures are
diagnostic edits to the earlier mount baselines, not fresh filesystems
written by the native handler. All eight HDF inputs retained SHA-256.
Host suite: 50/50. MC68000 GUI build passed (SHA-256
`dcf48572726bc7f3fe74676d833b6a1c90f256839336abdfd229cc9b73ccad08`).
This build has not yet been run in WinUAE.

### Native SFS/0 quick-format and extent reuse in WinUAE

WinUAE, AmigaOS 3.2, 68020, SmartFilesystem 1.279. Dolly was exactly
the `700a1c0` executable (SHA-256
`dcf48572726bc7f3fe74676d833b6a1c90f256839336abdfd229cc9b73ccad08`).
On an isolated writable copy of the mount-qualified 8 MiB HDF, the
native handler wrote a 1,572,864-byte `OldBlock.bin` (object 4) and an
`OldTree` subdirectory of eight files. Guest readback verified the
large file and the last subdirectory file byte-for-byte. The native
AmigaOS Format command, with QUICK and NOICONS, emptied the scratch
volume. Cold reboot confirmed the new label; writing and reading
`NewBlock.bin` (object 7) verified a different 1,572,864-byte payload.

Host comparison of the three stopped snapshots: the quick format
changed nine sectors but left all 3,072 sectors of the old payload
unchanged. The next native file used exactly the same partition-relative
blocks 196–3267 and changed every one of them. The old directory
container at block 10 remained byte-identical across all three
snapshots, with all eight old names still present in raw metadata.
The RDB area and the original reference HDF stayed unchanged.

For each snapshot, zeroed only the two SFS roots on a separate copy and
ran **Disk Vet → File** with no writable SFS disk attached. Dolly read
all 15,872 partition blocks in each copy (15,877 sector reads total),
listed the old OBJC with unknown ownership, offered no repair and
left all three input hashes unchanged. It did **not** finish the link
and ownership checks. Two valid-checksum, byte-identical TRST fragments
at blocks 3780 and 3781 survived all three snapshots. All three live
snapshots still had the expected TROK at block 5, and the bitmap marked
both TRST fragment blocks free. A global journal-candidate check was
too conservative for this layout.

For a separate diagnostic control, zeroed only those two detached TRST
sectors on a fourth rootless copy of the after-write snapshot. Dolly
then corroborated the two-entry top level, checked the one indexed
regular file and still did not claim freshness or offer repair. The
old OBJC at block 10 remained visible as an unowned candidate. This
control identifies the blocking guard; it does not qualify any journal
change, reconstruction, SFS/2 or write workflow.

### Detached journal fragments versus an active marker

Host suite 50/50 and MC68000 build passed for `f0b0ea9`. Fixtures cover
both SFS variants with bitmap-free detached TRST fragments, an allocated
fragment, an unresolved outside-marker TRFA, anchored TRFA and TRST,
an invalid or nonempty TROK and exhaustion of the 32-fragment limit.
The both-roots-failed repair plan is still refused.

WinUAE / AmigaOS 3.2 ran the exact GUI executable (SHA-256
`962962b2f417cc6638f370bd857a4b79fbe0ee25852ae9651e93f11f469d6add`)
on the unmodified rootless SFS/0 snapshots taken after QUICK format
and after writing the new file. No TRST bytes were removed for
these tests. In both runs Dolly logged the two free, detached TRST
fragments, did not replay them and left the old directory container
listed with unknown ownership. It corroborated zero ordinary files
after formatting and one after writing. A separate copy of the
after-write snapshot with checksum-valid TRFA at the anchored
marker still stopped link corroboration. All three source SHA-256
values were unchanged after the scans and no repair was offered.
The SFS/2 follow-up is recorded below.

### Native SFS/2 quick-format and journal corroboration in WinUAE

Repeated the native qualification with SmartFilesystem 1.279, SFS/2
version 4, AmigaOS 3.2 and a 68020, using the exact same `f0b0ea9`
Dolly executable. Verified the root format and variant checksum before
and after native Format QUICK. The guest wrote and read back 1,572,864
bytes before and after the quick format, and read back the last of eight
old subdirectory files before formatting.

As on SFS/0, formatting changed nine sectors without modifying any of
the old file's 3,072 data blocks. The next file reused partition-relative
blocks 196–3267 and overwrote them all. The old directory container at
block 10 stayed byte-identical across the snapshots and its names remained
in the raw metadata. Independent examination of the administrative-space
map on both SFS variants showed that block in use before the format and
free afterward, even though its OBJC signature and checksum remained
intact. The RDB area and original reference HDF stayed unchanged.

Disk Vet ran on separate rootless snapshots, without a writable SFS
disk attached. Each scan examined 15,872 partition blocks. With the
two detached TRST fragments present at blocks 3780 and 3781, it checked
zero ordinary files after formatting and one after the subsequent write.
It kept block 10 as an unowned OBJC candidate. On a distinct after-write
copy, a checksum-valid TRST at the anchored marker correctly stopped
link corroboration; this contrasts with the TRFA negative control used
for SFS/0. All three source SHA-256 values were unchanged and no replay
or repair was offered. The three rootless input hashes were
`5b21417ce7e9377f8d022646cf9433f2cd59d58ff2a5485a82e71987fdd2104d`,
`a2f25c1941b6d6fa8e73b072575d04ade8a24642b4f46e12bd6ef033c8172f1d`,
and `04dbdf2bb58a84556f99e976196bb1eeff924318162d44288a617a6680431f1c`
respectively (quick, after-write, anchored marker control).

### Administrative allocation evidence after native quick format

The host suite passed 50/50 for `a484373`. Both variants exercise a
validated two-page ADMC chain, unlinked free and occupied OBJC slots,
and failures for a free linked or indexed OBJC, conflicting ADMC heads,
bad backlinks, overlapping regions, a bitmap that does not reserve a
region, an extent into reserved space and a free extent-index slot.

The exact MC68000 GUI (SHA-256
`e7828b009c975b45841c420decb337addaf362859658de483339ff5b0576af67`)
ran in WinUAE / AmigaOS 3.2 on the earlier SFS/0 and SFS/2 native
after-write rootless snapshots. In both, block 10 was identified as an
unlinked OBJC in a free ADMC slot (possible historical metadata), while
linked metadata was marked in use and one ordinary file was checked.
On an isolated SFS/2 control, clearing only the ADMC usage bit for the
linked directory at block 8 and recomputing the block checksum left its
BTMP bit untouched. Dolly detected the administrative contradiction
and withheld corroboration rather than calling that directory
historical. All three input SHA-256 values were unchanged; no replay,
write plan or freshness assertion was made.

### Reachable subdirectories and nested extents in rootless SFS

Host suite 50/50 for `3dfdf49` exercises both SFS variants with nested
and empty directories, a wrong parent, reused directory block, a foreign
entry in a hash chain, disagreement with the object index, a bitmap-free
directory and another owner's extent linked from a nested file. The
rootless write plan remains unavailable.

The exact MC68000 GUI (SHA-256
`632bbe35098fbe34e0186c5562b006d7fe6158145a0e1e9e3ebf4fb879659692`)
ran in WinUAE / AmigaOS 3.2 on native SFS/0 and SFS/2 copies. The native
handler wrote and read back 32,157 bytes in `LiveTree/Tree.bin` and
75,001 bytes in `LiveTree/Inside/Leaf.bin`; `LiveTree/Empty` remained
empty. Dolly scanned separate snapshots with both roots zeroed, and
in each variant corroborated three reachable subdirectories and the
allocation of three regular files (one top-level and two nested).
A SFS/2 control changed only the parent ID and checksum of the inner
directory container. Dolly withheld corroboration despite an intact
checksum. All three source SHA-256 values were unchanged. This tests
the directory/extent evidence, not payload recovery or a repair write.

### SFS path and classification report in Save Log

Host suite 50/50 for `22d2b83` exercises both SFS variants with
linked nested paths, long-name continuations, unsafe separators,
ambiguous parent names, unlinked historical basenames and attributable
file allocation conflicts. An AddressSanitizer/UBSan run passed with
leak detection disabled in the restricted host.

WinUAE / AmigaOS 3.2 ran the exact native executable (SHA-256
`a72e2ed3e0b4d651a808c44604218786e9de1a71bea38fb9da98d9c94884bfca`).
The exported SFS/0 quick-format snapshot log reported `/NewBlock.bin`
as linked and eight old names (including `Ref07.bin`) as historical
with no parent path. The native SFS/2 subtree snapshot logged
`/LiveTree/Inside/Leaf.bin` and the empty subdirectory as linked.
On a separate SFS/2 control, a resealed BNDC leaf assigned Leaf.bin's
extent to another object. Dolly reported the affected full path as
a conflict and the other regular files as links-only, not confirmed
allocations. All three SHA-256 values were checked before and after;
the scans did not change the inputs or offer a repair.

### Historical file starting blocks after native SFS/2 reuse

Host suite 50/50 and MC68000 GUI build passed for `fe1bea1`. Both
SFS variants exercise a free recorded start, a different linked
owner, a matching object ID, allocated space without a corroborated
owner, reserved metadata and an out-of-range start. A failed
extent-index check cannot identify an owner in the historical report.

WinUAE / AmigaOS 3.2 ran the exact executable (SHA-256
`cf65a9d26fda83e66aa02f0210d0ff666b9b33271e1dcffc1ba893896e927c36`)
on two SFS/2 rootless snapshots. In the first, the eight starts
from a surviving old directory were free in BTMP and all were
reported as free with old contents unknown. On a separate writable
copy of the earlier quick-formatted volume, the native handler
wrote and read back 2,200,000 bytes for `ReuseWide.bin`. It
allocated partition-relative blocks 196–4492 to object 7. The
historical directory remained byte-identical and host comparison
independently verified that all eight historical starts were
overwritten. Dolly attributed seven starts to a different
directory-linked file and held the eighth (old object 7,
block 3332) as unproven continuity despite the matching ID.

Both Disk Vet inputs retained their original SHA-256 values;
no repair plan or payload recovery was offered. The scan reports
the allocation of the first indicated sector only, not the
state of the entire historical file.

### SFS Disk Vet: detached historical extent chains

The host Disk Vet regression exercises SFS/0 v3 and SFS/2 v4 with
synthetic, checksum-valid metadata. Both variants report a fragmented
two-run chain as complete and the surviving prefix as partial when the
successor is absent. Controls reject competing predecessors and
duplicate starting keys, wrong backlinks, cycles and lengths that do
not fit the historical object. A survey with an unreadable block does
not report historical chains. A head in an occupied administrative slot
or referenced by another extent page is ineligible. A competing old
tree still prevents the separate check from assigning live ownership.
No file contents are recovered or written.

Historical allocation: both host variants report one free and one
allocated block in a complete two-run chain, and only the single
surviving free block in the partial case. Rejected chains do not emit
allocation totals. Full host suite: 50/50; MC68000 build SHA-256
`53a8f445381b541a5215206fcc010d17e24d4cfb8bfd51ac7a46af5934b7239a`.

WinUAE 3.2, SFS/2 v4: two controlled copies of the native quick-format
test images contained eight genuine pre-format extent records copied
into a checksum-correct detached leaf in free ADMC slot 33. The
detached leaf is a deliberate QA edit, not a naturally preserved leaf.
The native allocation bitmaps were not edited. Disk Vet reported eight
complete 64-block chains in both images: 512/512 free on the first
copy, 512/512 allocated after the native write on the second.
Independent sector comparison found different bytes in every tested
relative block (3268–3779). Both SHA-256 values stayed unchanged during
the scan, the chooser presented no Repair action, and the competing
extent trees caused Dolly to withhold current owner attribution.

### SFS Disk Vet: corroborated surviving-root ownership

Both SFS/0 and SFS/2 host fixtures attribute the non-initial block of a
detached fragmented chain only when the root/peer and independently
checked metadata agree. They distinguish another linked file from a
reused ID and withhold attribution for a detached occupied extent
page, an extent pointer into a free slot, or a peer mismatch. Full host
suite: 50/50. MC68000 GUI SHA-256:
`63c4efc8e877fb29ac5fad49e80050eb25db42d5192e1e9ae716baad42a5335e`.

WinUAE 3.2 SFS/2 used copies of the previous controlled detached-leaf
fixture, restoring the native roots and invalidating the end checksum.
With matching pointers the live graph identified `ReuseWide.bin`,
and the history report counted 448 blocks under a different ID and
64 under a repeated ID with the continuity warning. Changing only the
checksum-bad peer's extent pointer suppressed ownership attribution.
Both scanned image SHA-256 values were unchanged. No repair was run.

SFS overlap ranges: DOS-family variants SFS/0 and SFS/2 emit exact
partition-relative blocks and the linked path for a matching owner.
The test crosses a one-block gap marked allocated but lacking a
corroborated owner: blocks 60 and 62 are reported separately for
`/One`, never as 60–62. Occupied detached metadata and conflicting
root pointers produce no overlap rows. Host suite: 50/50.
MC68000 GUI SHA-256:
`cb1062dad3dbaefa9a63217b56be928f33a4a89271a2b1a9d69d0df01eda8b25`.

WinUAE 3.2 repeated both controlled SFS/2 cases: the matched image
reports all eight exact 64-block ranges at 3268–3779, with
`/ReuseWide.bin` on each; the peer-conflict image reports none.
Both input image hashes remained unchanged.

### SFS Disk Vet: experimental host file export

Both SFS/0 and SFS/2 synthetic RDB fixtures return exactly 777 bytes
from two extents, following file order rather than ascending block
order and trimming the final sector. The core tests reject incomplete
or allocated chains, a wrong partition, source mutation during staging
and cancellation; they also exercise a sink failure. The CLI test
confirms the mandatory .unverified suffix, no overwrite of a final or
provisional file, no file on refusal, and unchanged source hashes.
Host suite: 51/51. The MC68000 GUI cross-build passed; there is no
native export UI in this step.

WinUAE 3.2 SFS/2 qualification: the host CLI exported all eight
`Ref00.bin`–`Ref07.bin` files from the controlled free-block image,
32,768 bytes each. All 262,144 exported bytes matched the original test
pattern independently read back through the native Amiga handler
before formatting. A native file write had reallocated the same ranges
in the second image; all eight export requests were refused. Removing
the deliberately inserted BNDC leaf reconstructed the exact previous
native rootless snapshot; all eight requests were also refused there.
Only the test copies had deliberate metadata edits, and no input hash
changed during export. No refused case left a final or partial file.
The exports retained the mandatory .unverified suffix.

Reproduce with
`python3 tests/qualify_sfs_export_winuae.py <dolly-vet> <fixture-dir> <output-parent>`.
The optional runner accepts only the recorded fixtures by hash; it
does not replace the ordinary synthetic CTest regression.

### SFS Disk Vet: Amiga GUI export

Host suite 51/51. The catalog admits the complete, wholly free test
chain but not the allocated case. The bound selection refuses a
changed source before the first staging write. MC68000 GUI SHA-256:
`0e11cbfce4dc19da1f380f9234ae313ce6db76e669fd040ce8c5c13a04cff273`.

WinUAE 3.2 SFS/2: no Export action on the reallocated image; Disk Vet
offered the screened file list on the free image. The ASL requester
refused the volume hosting the source file. Export to separate RAM:
produced `Ref00.bin.unverified`; its 32,768 bytes matched the original
Amiga readback. Both source SHA-256 values were unchanged.

The same GUI executable was also exercised on WinUAE 3.2 with SFS/0 v3.
A controlled rootless copy of the native post-format image contained
eight genuine pre-format extent records copied to free ADMC slot 33
(test-only metadata edit, image SHA-256
`c05e19f0e3d048baef3f1de000ced6ad8ca9e3da4e2055ec1c1eb5ff0261b697`).
Disk Vet exported `Ref00.bin.unverified` to RAM: and all 32,768 bytes
matched the original native readback. The source copy and the original
native images were unchanged.

SFS/2 Stop control: after a new staging drawer appeared, Stop was clicked
in Disk Vet during revalidation. The log reported cancellation. The new
drawer, the provisional file and the final filename were absent after
cancellation; the previous successful export was left in place and the
source SHA-256 was unchanged.

### SFS Disk Vet: shared verification for multiple selected files

Host suite 51/51. SFS/0 and SFS/2 synthetic regressions verify two
different payloads in request order, with exactly two full partition
surveys per successful batch. A duplicate request, an ineligible name
or unexpected length prevents all staging. A change to the second
payload after staging, cancellation and a failure writing the second
file prevent overall success. The existing one-file host CLI still
passes.

MC68000 GUI SHA-256:
`3cc9776e295995375c7fac29bdd036e3e914fa9a230841e5983b3bd4f5bd1d83`.
On WinUAE AmigaOS 3.2, three entries of the controlled SFS/2 free-chain
fixture were marked in the list and the third unmarked before export.
RAM: contained two `.unverified` files in one completed drawer, both
32,768 bytes and byte-identical to the independent native readback;
the unmarked file and the provisional drawer were absent. During a
second export, Stop was clicked after the next provisional drawer
appeared. The log reported cancellation; no new final or partial
drawer remained, and the earlier export and both fixture hashes were
unchanged. This is not a physical-hardware or AmigaOS 2.x test.

The same GUI executable was verified with SFS/0 v3 on WinUAE AmigaOS
3.1 (Workbench 40.5, DOS 40.3). The controlled rootless SFS/0 fixture
listed above was opened as a file, not mounted. Ref00 and Ref01 were
exported in one drawer to RAM: and matched the independent native
readback (32,768 bytes each). Ref02, selected and then deselected, was
absent. Stop during the second export's revalidation left neither a
second final drawer nor a partial drawer; the log reported cancellation,
the first export remained and the input SHA-256 was unchanged.

### PFS/3 Disk Vet: offline allocation-only audit

Host Release: 51/51. Synthetic RDB fixtures exercise compact
(512-byte reserved blocks, two data bitmap pages) and super index
(1024-byte reserved blocks), with byte-for-byte unchanged input. They
exercise selection next to an OFS/FFS partition without reading that
other partition, separate reserved/data counter mismatches, missing
index and data pages, wrong page sequence, a fenced invalid pointer,
reserved/data read errors, false root-cluster free bits, extension
damage, a postponed operation, wrong volume size, nonzero sector
origin, PFS/2 exclusion, device-path exclusion and cancellation.

MC68000 GUI and plugin probe built. Windows WinUAE (AmigaOS 3.2,
Workbench 47.33 and DOS 47.30) qualified the exact GUI executable
`c30c26823b9bc58f55d87ac77e5938aab7b79ba75431cf7dd09c8ff95c2a9c6c`
from f6d532a. AmigaOS Format QUICK initialized an 8 MiB RDB partition
using PFS3AIO 19.2, with a compact PFS/1 root and 512-byte sectors.
A file written to a subdirectory read back byte-for-byte (24,576 bytes,
SHA-256 `25e45caed23a4fa9616d072d60ea05c90a2e0b98e116feb02bb8120acdc7f6de`).

After closing the formatting session, a new profile with no hardfile
attached opened the original and a copy as files in Disk Vet:

- Original: no issues in the checks performed, 437 reserved metadata
  blocks free and 15,438 data blocks free (each agrees with the root).
  Both bitmap pages covered all 15,486 data blocks.
- Copy: only the second data bitmap pointer was cleared (four bytes in
  the bitmap index at image LBA 550). Disk Vet reported an incomplete
  audit, 1/2 pages, 8,096/15,486 data blocks covered and 8,048 free
  blocks observed within that coverage. It explicitly marked the
  remaining 7,390 data blocks unknown, not free.
- Neither scan offered a repair or SFS export. Both input SHA-256 values
  remained unchanged: original
  `96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20`;
  copy `f3b7ff5e60e05a720950069ef99073fe557fba60c683587d68c78096f55765b7`.

This is allocation-only coverage for the tested native compact layout,
not a directory/anode audit or a write/repair test. Native super-index,
physical Amiga and AmigaOS 2.x were not tested.

### PFS/3 Disk Vet: live directory and anode ownership

Host Release 51/51; Disk Vet fixtures also passed ASan/UBSan. The
compact and super-index cases include nested directories, empty files
and a regular file split across a data-bitmap page boundary. Separate
cases check a live block marked free with the counters still matching,
overlapping extents from distinct anodes, a shared empty-file anode,
a cycle, a directory parent mismatch, out-of-bounds extent refusal,
unreadable anodes, unsupported special entries and cancellation. The
checker does not read file payloads or write the source.

Windows WinUAE AmigaOS 3.2 repeated the compact PFS3AIO 19.2 audit with
MC68000 GUI SHA-256
`00933e52b8a9e998e87c6c0ebd1c624014c0ee42f284daf5b5b83581a9d20470`.
The original showed two directories and one regular file checked,
with no issues. The missing-page control reported an incomplete map
and skipped live ownership. In a separate never-mounted copy, bitmap
block 898 was changed from allocated to free and block 946 from free
to allocated (partition-relative), preserving the free count. Dolly
still reported that a live file claimed block 898. The new copy SHA-256
was `56e7b3c94c1b643a5b7b0f1ceba80c1fca429ebad83dc90ea82a2341863a441c`.
All three input hashes remained unchanged; no repair or SFS export
was offered. Native super-index, physical hardware and AmigaOS 2.x
were not tested.

### PFS/3 Disk Vet: deleted-entry ownership

Host Release 51/51. The synthetic extended deleted directory tests
separate live claims, free bitmap bits and allocated blocks without an
owner. They cover a reused live anode (old layout unverified), a bad
extent, overlapping runs within a deleted chain, a bad/unused deleted
directory pointer, an I/O failure, cancellation, legacy-format refusal
and skipping history when the live pass is incomplete.

Windows WinUAE AmigaOS 3.2, PFS3AIO 19.2, exact MC68000 GUI SHA-256
`7c2cd25ff43558ac3cd8b4b9666d52e103c5652dc9662951e1b9df0fa89292d9`.
A disposable copy of the compact 8 MiB RDB partition was mounted to
write and byte-verify a 24,576-byte file (`Old.bin`) before deleting
it natively. The reference file already in the subdirectory remained
live. Disk Vet opened the resulting image offline and reported
0 current claims, 48 free blocks, 0 unknown owners. An independent
fixture check verified the original deleted extent began at block 946.

In a separate never-mounted copy, only the deleted anode's start
pointer was changed to block 898 (the independent, live reference
file). Dolly reported 48 current claims, 0 free, 0 unknown. This tests
a controlled overlap, not naturally occurring reuse or payload
recovery. Neither read-only scan changed its input SHA-256: native
deletion `7e1934db86fc04faeeaab012f09702a7f5cbd1a1667cd8301a0f44e65c1a366b`;
controlled overlap `a40c6654d5c0aa0201cd4c858b5b6b764f52fc4533f9671e68a0fc02b0b20502`.

### PFS/3 Disk Vet: hard link ownership

Host Release 51/51. Cases include two aliases to one file and a directory
alias, a wrong containing directory or entry type, a missing backlink,
a backlink loop, a duplicate alias number and an alias anode already
claimed by a canonical directory. Genuine overlapping file data still
produces a finding. Unsupported soft links prevent full corroboration;
verified alias anodes are also excluded as historical ownership evidence.

Windows WinUAE AmigaOS 3.2 and PFS3AIO 19.2, exact MC68000 GUI SHA-256
`cc509edb5a63b88beea17b7c3f3b92c4543f34bdf1fffcf6befda7fb8602372b`.
On the disposable compact RDB test image, AmigaOS created two hard links
to the same file (in distinct directories) and one to its directory.
All three paths read back the independent 24,576-byte reference.
After detaching the disk, Dolly qualified all three links as correct,
counted just one regular file and two directories, and still reported the
deleted-file control. In a separate never-mounted copy, only the alias
anode's containing-directory field was changed (image LBA 568). Dolly
reported a hard-link inconsistency, not overlapping file data, and did
not make historical ownership claims. Both hashes were unchanged:
valid `9bd3ca93e6a771fb510cb14d75491c014ca89e789076108bffdfaf53d7f30c83`;
inconsistent `af38a558565b6d56fee7c7025d97a3c750f2d95b07dfc3b4c0ef8bdb051b2756`.

### PFS/3 Disk Vet: reserved metadata ownership

Host Release 51/51. Compact and super-index cases account for all root,
bitmap, index and tree metadata blocks. The same occupied block with an
anode signature is left unknown when detached (and is not read), then
counts as owned when linked by a correct index even without live file
references. A wrong sequence and a free block with an incoming index
pointer stop the walk. A missing bitmap page produces a partial count.

Windows WinUAE AmigaOS 3.2 and PFS3AIO 19.2, exact MC68000 GUI SHA-256
`1ed8f1fe5e3a5f90d3d90088c801501163666f644d7cbee2c0a71aa1ebf6ce8c`.
Three files were audited without mounting any HDF:

- The valid links image had 11 confirmed occupied metadata blocks and
  no missing owners; link verification and deleted-file reporting ran.
- A copy with an extra occupied reserved block at partition-relative
  sectors 896–897 had 11 confirmed and one unknown. The declared count
  matched the bitmap (436 free metadata blocks), but the audit was
  incomplete and did not release anything.
- On a separate copy, the active anode block at partition-relative
  sector 56 was marked free and the free count updated to match (438).
  Dolly still reported the contradictory index pointer, stopped the
  ownership walk and identified the remaining count as partial.

Both modified copies differed only in their reserved bitmap and root
free count. Their SHA-256 hashes were, respectively,
`24992c49187d5ce58c95c221a29970fb8f1980050ff2a00115b4c4a548e19804`
and `d1561d7132b9affcf6a4f79f5e00ba5974657a447a254d9bcce9a36f29055f5a`.
The original and both copies were unchanged by Disk Vet.

### PFS/3 Disk Vet: allocated data ownership

Host Release 51/51. Synthetic compact and super-index cases compare verified bitmap
allocation against live regular-file data claims, separately from
reserved metadata ownership. They cover confirmed ownership, detached
allocated ranges with a matching free count, the eight-range display
cap, and a range ending at the last sector. Detached file data need not
be read to report an unknown owner. Unverified pages, invalid live
chains and unsupported special entries report incomplete coverage
without a full ownership breakdown. A deleted entry does not become
a current owner, and hard links do not count data twice. MC68000 build
verification is separate from runtime qualification.

WinUAE / AmigaOS 3.2 with PFS3AIO 19.2 on three offline HDFs. Exact
MC68000 GUI SHA-256:
`cd347452d24f05d5c22e33a8c5cf95f49e12de24f9dd2ae988e942bce5eaf5f5`.

- Valid volume: 48 allocated data blocks, all 48 confirmed.
- Missing bitmap page: only 8,096 of 15,486 data blocks covered. The
  audit marked ownership coverage as partial rather than reporting
  a complete reconciliation.
- One extra occupied bitmap bit and a matching free count: 49 allocated,
  48 confirmed, and one unknown at partition-relative sector 16,383.
  The audit stayed incomplete and did not release the block.

All three HDFs were unchanged; no repair action was offered.

### PFS/3 Disk Vet: data free-block counter preview

Host Release 51/51. Compact and super-index fixtures with an isolated
counter mismatch preview a correction in opposite directions and retain
the original audit finding. The preview is absent on healthy images
and withheld on incomplete maps, unconfirmed data or reserved
ownership, a separate reserved counter disagreement, pending work,
invalid stored geometry, unsupported live entries, cancellation or a
changed root at the final read. All test inputs remain byte-identical.
MC68000 GUI and plugin probe compilation passed.

WinUAE / AmigaOS 3.2 and PFS3AIO 19.2, exact MC68000 GUI SHA-256
`53a912db063491254eae982cfe52bd4a1533af7b654a47d4d618e90107e5d504`.
A disposable compact image with an isolated mismatch previewed
15,439 -> 15,438 data blocks without offering Repair. Another copy with a
counter mismatch and one extra occupied sector (16,383) of unknown
ownership reported that the preview was withheld. Neither offline HDF
changed (SHA-256 before and after the audit).

### PFS/3 Disk Vet free-counter repair to a new HDF

Host fixtures accepted exactly one four-byte root field correction on
compact and super-index layouts. The resulting copies audited clean.
Clean input, a mismatched RDB extent, unknown allocated blocks, a separate
reserved counter mismatch, a changing root and cancellation returned no
plan and left their inputs unchanged. Host Release 51/51; MC68000 GUI built.

WinUAE / AmigaOS 3.2 and PFS3AIO 19.2, exact MC68000 GUI SHA-256
`842df478b567b35d48afb669968d427d4aed0540656f627a03f5e5d288666b61`.
A disposable compact image with an additional allocated sector of unknown
ownership did not offer Repair. Disk Vet saved a new image from the
isolated 15,439 -> 15,438 mismatch. Of 8,650,752 bytes, only absolute byte
263,239 (LBA 514) changed. The source hash remained unchanged. After a
cold emulator start, AmigaOS mounted the actual Dolly output and read the
24,576-byte reference file and two hard-link paths byte-for-byte; the
output hash also stayed unchanged. Not qualified on physical hardware.

The same GUI was tested in AmigaOS 3.2 on a 139,264-byte synthetic
two-partition RDB HDF (DOS/1 first, PFS/3 with a PFS/1 super-index root
second). Selecting DOS/1 returned a clean audit and no Repair. Selecting
PFS/3 saved a new image and changed 106 -> 107 free data blocks. Only
byte 74,823 (LBA 146) changed; the source, RDB and entire DOS/1 partition
were unchanged. A fresh Disk Vet audit of partition #2 in the output
confirmed super index, 107/107 free data blocks, and no findings. The
fixture tests partition selection and write isolation, not driver
mountability or large-file support. Host Release 51/51, including the
new multi-partition plan test. To reproduce the fixture, run
`test-disk-vet --write-pfs-counter-multi-fixture <new-path.hdf>`.

### Large HDF baseline before the 64-bit writer: separate limits

Host virtual sparse backends verified two separate gates. Disk Vet
completed the checks on a small PFS/3 partition starting beyond 4 GiB
and reported its isolated free-counter mismatch, but the copy planner
refused the large HDF. A separate PFS/3 partition just over 1 GiB was
omitted before any filesystem reads even though the entire HDF was
under 2 GiB. Host Release 51/51. These checks do not qualify writing
large files in an AmigaOS handler.

### PFS counter repair: verified 64-bit HDF output

Host Release 52/52. The mock DOS writer crossed 2 and 4 GiB, and
tested missing 64-bit support, wrapped position, short write, wrong
readback, mismatched final size, interruption cleanup and a destination
collision. The portable plan preserved the absolute patch offset past
4 GiB, refused >8 GiB and retained the 1 GiB partition-audit ceiling.
MC68000 GUI built.

Exact GUI SHA-256
`3c529f63e99b362419607f8d86d94234a0dc51ddcdeb6bee54e83f6a3fb41f4d`
ran on WinUAE / AmigaOS 3.2 with the mapped-folder handler. The GUI
verified and published a new 4,295,041,024-byte synthetic HDF. A separate
full host comparison found exactly one changed byte, offset
4,294,976,583, correcting the count 106 -> 107. Both sides of the
2 and 4 GiB boundaries, RDB and the other partition were unchanged.
Source SHA-256 remained
`48d5559f0b12705006ccef75be0e1dc305e3c1ff27dd6de17814d5ef19e47da6`;
output SHA-256 was
`9d317846d29286ac17f9463c048e5ea80b57c8108459765ac106bae1691d0271`.
Stop during a second write, after observing 14,942,208 staged bytes,
left neither a final file nor a `.part` drawer; the source hash again
matched. This does not qualify other destination handlers, an 8 GiB
full write, or partitions larger than the current 1 GiB audit limit.

### Stock PFS3AIO 5 GiB super-index audit

Host Release 52/52: the former 1 GiB boundary now admits PFS only;
an inconsistent root size is still diagnosed. The 1 GiB OFS/FFS cap
and the new 8 GiB PFS cap are both tested. Instrumented and normal
MC68000 GUI builds passed.

In WinUAE / AmigaOS 3.2, stock PFS3AIO 19.2 quick-formatted a
10,485,760-sector (5 GiB) partition as PFS/1 super-index. AmigaOS wrote
and read back a 24,576-byte reference file. Disk Vet audited the
detached HDF file: 1,274/1,274 bitmap pages, 48/48 allocated file data
blocks claimed, 1,300 reserved metadata blocks claimed, and no
findings. The QA GUI (SHA-256
`4bbb8aa7af538ede7135dfb75afaa156a6a27b66a7ef809354bda38d1df21640`)
samples Exec free Fast RAM at audit callbacks. Of 7,122,632 bytes free
before the audit, the minimum sampled was 4,435,656 (a drop of
2,686,976 bytes, ~2.56 MiB). Free Fast RAM returned to 7,122,632 after
the audit. This is a sampled drop for a small directory tree in an
8 MiB Fast RAM configuration, not a minimum spec or exact allocator
peak. To reproduce the instrumented build, define
`DOLLY_VET_MEMORY_QA` in the native build; the release build does not
sample memory.

The normal GUI (SHA-256
`38a3b3b512e76a8a997dd62b8715411e08d4412e07754496a138d26acc6bb220`)
then repaired an isolated free-count mismatch in a separate copy of the
5 GiB volume, 10,309,519 -> 10,309,518. The 5,368,971,264-byte output
differed from its damaged source only at absolute byte 263,239 and
matched the stock baseline SHA-256
`bb000703def34d7ba47202487eabf92a6d7049241bd616a4743c6e3c6a3ad7b6`.
The damaged source hash remained
`4c5bb854e0e2e28b818edb403a0568fb2723335e447d1d3d4b1bc25b9f0878fa`.
On cold mount PFS3AIO requested a metadata write on the read-only
attachment, so the file readback was done on a separate writable
scratch HDF whose starting SHA matched the untouched Dolly result.
That cold mount succeeded and the 24,576-byte reference read back
byte-for-byte. Neither a full 8 GiB audit nor physical hardware or
other file handlers were qualified by this run.

### PFS/3 super-index: low-memory refusal and near-8-GiB read-only audit

AmigaOS 3.2 / WinUAE, same instrumented MC68000 candidate
(`4bbb8aa7af538ede7135dfb75afaa156a6a27b66a7ef809354bda38d1df21640`):

- **Insufficient memory, stock 5 GiB volume with the isolated counter
  mismatch:** Disk Vet read 2,589 sectors and all 1,274 bitmap pages, and
  reported the mismatch (10,309,519 declared, 10,309,518 observed). It
  could not retain the bitmap for ownership checks, explicitly marked
  the audit incomplete, and withheld the repair preview. The UI offered
  no Repair action and could still export the report. The SHA-256 of
  the damaged source was identical before and after the test. Before
  the scan, the QA GUI sampled 762,744 bytes of free Fast RAM.
- **Stock volume just below 8 GiB:** PFS3AIO 19.2 formatted an RDB
  partition of 16,776,192 sectors (8 GiB minus 512 KiB) in a sparse HDF
  of 8,589,672,448 bytes. With the partition detached and opened as a
  file, Disk Vet found the super-index root, checked 2,040/2,040
  bitmap pages, confirmed owners for all 116 allocated data blocks and
  2,074 reserved metadata blocks, and reported no issues in the
  checks performed. It read 4,158 sectors. The instrumented samples
  were 7,122,632 bytes free Fast RAM before and after, with a minimum
  of 2,879,176 bytes (drop of 4,243,456 bytes, ~4.05 MiB). This
  is a sampled drop for a small directory tree, not a universal
  minimum RAM requirement.

The near-limit case verifies **audit only**. The previously documented
5 GiB case verifies full repair to a separate HDF and stock-driver
readback; neither case authorizes repair in place or on a device.

### PFS/3 super-index: full copy repair just below 8 GiB

The subsequent WinUAE / AmigaOS 3.2 write qualification used the same
8,589,672,448-byte stock PFS3AIO 19.2 HDF and the normal, uninstrumented
GUI (SHA-256
`38a3b3b512e76a8a997dd62b8715411e08d4412e07754496a138d26acc6bb220`).
Only the disposable input's root free-data count was incremented,
from 16,510,026 to 16,510,027. The expected repair was offered only
after the full audit, then Dolly wrote, re-audited, and verified the
separate output. Confirmation to result took 199.1 seconds with the
WinUAE turbo/JIT setup, not a physical-Amiga performance measurement.

Host verification compared all bytes against both the damaged input
and the healthy pre-fault reference. The repaired output differed from
the damaged input only at absolute byte 263,239 (LBA 514), restoring
16,510,026. It exactly matched the healthy reference SHA-256
`685756c0f933bc09c9a64ecab2b622b39e75b547146ac50959aa959c3700a127`.
The damaged input stayed at SHA-256
`6e916185a936a7b911a1b0d6055a280cbbeb068494ca1528f16d5e7e8f3fe1cf`;
no staging file remained. This verifies copy-only repair through the
WinUAE mapped-folder handler near the image limit. The earlier 5 GiB
test remains the cold-mount test; the near-limit output was not mounted.

### Shared Disk Vet regression: DOS/5, SFS/0, SFS/2 and PFS/3

The Release host suite passed 52/52. All nine WinUAE / AmigaOS 3.2
file-source scenarios ran with the same normal MC68000 GUI
(SHA-256 `38a3b3b512e76a8a997dd62b8715411e08d4412e07754496a138d26acc6bb220`).
The three supported repairs used new files; each output matched its
expected reference and passed a fresh Disk Vet audit. All input hashes
remained unchanged.

| Scenario | Observed outcome |
| --- | --- |
| Clean DOS/5 | Clean audit; no Repair. |
| DOS/5 cache block with wrong owner | Audit reports invalid cache. Repair is visible, but clicking it reports “No supported repair could be verified. No file was written.” No destination requester or write. |
| DOS/5 stale cache record | Repair to a copy matched the clean ADF byte-for-byte; clean re-audit. |
| Clean SFS/0, second RDB partition | Clean audit; no Repair. |
| SFS/2 with both root checksums invalid | Report only; no Repair. |
| SFS/2 with invalid end-root checksum | Repair to a copy matched the pristine HDF byte-for-byte; clean re-audit. |
| PFS/3 with unknown data ownership | Incomplete audit; no Repair. |
| Clean FFS on partition 1 of the mixed HDF | Clean audit; no Repair. |
| PFS/3 super-index counter mismatch on partition 2 of the same HDF | Repair to a copy matched the expected whole-image SHA-256; clean re-audit. |

### Repair eligibility for OFS/FFS file sources

Fixed the misleading DOS/5 case in `b50dc57`. File sources now use the
same read-only planner to decide whether to offer Repair and again after
clicking it with the source reopened. Only the second plan can be used
for writing. Existing staged audits and before-image checks still apply.
The native offline-device repair/restore flow was not changed.

Host: 52/52, including clean/refusal, root, bitmap, DOS/5 cache,
DOS/7 comment, cancellation, and a source change between qualification
and replanning. MC68000 GUI SHA-256
`9d8bff5acc6ece551cf2a9acee08fd9cab11d0771b6575204fbabe5ff81af7a8`.
Re-ran all nine AmigaOS 3.2 / WinUAE cases above with this build: the
wrong-owner DOS/5 report remained available, but Repair was not offered.
The stale DOS/5 cache, one SFS/2 root and PFS/3 counter still produced
the expected copies and passed independent re-audits. No inputs changed.

### One Warning Review when resuming Create Image

If preflight has warnings, Dolly retains the review while it checks
the retained image against the source, then appends Verified checkpoint
and the Resume action. Earlier rows can still be read. Without preflight
warnings, only the final review opens. No output is appended until Resume.

WinUAE AmigaOS 3.2, disposable 8 MiB disk: an injected interruption made
a 64-sector RAW checkpoint. Cancel at final approval left the checkpoint
and partial image unchanged. Another run injected a preflight warning
and confirmed that after prefix verification the original row remained
browsable without an enabled action, and only the new Resume row could
authorize writing. Both completed exports matched the whole source
byte for byte; the source remained unchanged after shutdown. The
test-only warning, interruption and automation shortcut are not shipped.

### Disk Vet: backup policy and final write in one Warning Review

WinUAE AmigaOS 3.2, two disposable offline DOS/3 disks: selecting a
sector backup and cancelling at final confirmation left no .dvb file.
The subsequent No file root checksum repair produced the exact clean
reference without a backup. On the second disk, selecting the bitmap
journal path returned to the same review; the journal only appeared
after Write bitmap. The verified 2,560-byte .dvm was retained, and
after emulator shutdown both whole 8 MiB disks matched the clean
reference (SHA-256
`a8266b818e2995ae8b4fd562f7cef9e15cd474d05ca34663aea7f283ebc08933`).
Host tests 82/82 and both MC68000 builds passed. The separate earlier
method and offline-action menus were not changed.

### Disk Vet: grouped offline repair and restore methods

The offline method chooser now shares its window with backup, journal
selection and write confirmation. WinUAE AmigaOS 3.2 and synthetic
DOS/3 RDB disks: cancelling Repair to image after ASL left no file;
Repair in place followed by No file and Write sector repaired the root
and produced a complete disk identical to the clean reference. In a
cold session Restore repair journal plus final approval restored the
second disk to the exact original pre-repair image without changing
the .dvm file. Full-disk hashes matched the references after shutdown.
Both MC68000 builds and 82/82 host tests passed. No hardware tested.

### One Warning Review when retrying a split image part

The failed part and its error are shown in Warning Review. Choose
drawer opens a child ASL requester; destination warnings and Retry are
then added to the same review. Rejected destinations do not retain
write approval. Retry rechecks source access before staging the new
output, and resumes at the failed part's first sector.

WinUAE AmigaOS 3.2, synthetic 8 MiB disk with test-only 4 MiB parts,
an injected failure in part 2 and a test destination warning: Cancel
after choosing the new drawer removed all staging and published
nothing. Retry kept part 1 in the original drawer and published part 2
in the new drawer. Independent decoding checked every chunk CRC and
reconstructed the exact source SHA-256:
`923807c14b5dc9f606d37f4e8ab68f76977da27bb5c0a88f497878d14b9b32dd`.
The original disk hash was unchanged after shutdown. The injected
failure, reduced limit and synthetic warning are not in the production
build. Both MC68000 builds and 82/82 host tests passed.

### Failed operation summary and optional restore file

Eligible Create Image and sector Copy/Restore Image failures use one
Warning Review for progress, error details and Save restore file. ASL
opens only after checking the option and selecting a file. The save
result is shown in the same list. Restore RDB is not affected.

WinUAE AmigaOS 3.2, synthetic 8 MiB disk with a test-only interruption
after 64 sectors: closing the summary without saving removed the partial
image; cancelling ASL returned to the same summary without writing a
restore file. Saving produced a DLRP and retained exactly 32,768 bytes.
Resume produced a byte-identical RAW copy and removed the staging drawer
without changing the checkpoint or source. Both MC68000 builds and 82/82
host tests passed.

Follow-up in WinUAE AmigaOS 3.2: injected a read failure after 64 sectors
in both partition-to-partition Copy and RAW-to-partition Restore Image.
Both offered Save restore file in the operation summary and saved an IFF
DLRP v2 with 32,768 committed bytes, no uncertain write and 819,200 total
bytes. Resuming each operation restored the selected partition byte for
byte. Host comparison after emulator shutdown confirmed the original
source, destination RDB and neighboring partition were unchanged.
The injection and test shortcut were not included in the production
build. The ordinary MC68000 build and 82/82 host tests passed again.

Single-approval follow-up: WinUAE AmigaOS 3.2 reopened both v2 files on
disposable media restored to the exact 64-sector prefix. Both showed the
resume plan and preflight warnings in one Warning Review. A test-only
timed row kept Resume disabled even after selecting another row. Cancel
during the countdown left the full target unchanged. One click after
the countdown completed each operation without a second approval.
After shutdown, both full-disk results matched the reference, including
the untouched RDB and neighboring partition. Both MC68000 builds and
82/82 host tests passed. No test hooks are in the production build.

### Multipart Restore replacement review

WinUAE AmigaOS 3.2 and the ordinary MC68000 GUI: a three-part numbered
DOLY image had two members in a different drawer. Cancel in ASL returned
to the pending row; selecting part 3 for part 2 was rejected without
opening a second error requester. Cancel in Warning Review returned to
the main window and left the full HDF unchanged. On retry both correct
parts were accepted, their resolved rows remained visible when the
destination warnings were added, and the final write required explicit
approval. After shutdown the entire HDF matched the independent reference,
including its RDB and neighboring partition. All input files were
unchanged. Both MC68000 builds and 82/82 host tests passed.

Starting from a later member: WinUAE AmigaOS 3.2 selected part 3/3 with
the correct first and second members in separate drawers. ASL Cancel
returned to First image part, a same-named part 1 from a different set
was rejected in that row, and cancelling left the entire target HDF
unchanged. With the correct part 1, its resolved row stayed in the
review while part 2 was located; the originally selected part 3 did
not need to be chosen again. Destination write approval followed in
the same window. The completed HDF matched the independent reference
after shutdown, and all three source members were unchanged. Both
MC68000 builds and 82/82 host tests passed. The ordinary GUI exercised
Restore Image; the shared conversion reader was compile-tested.

File-to-file conversion follow-up in WinUAE AmigaOS 3.2, ordinary GUI:
opened part 3/3 of the same numbered IFF DOLY set and selected a RAW
destination. The review rejected a same-named first part from another
set. After accepting the correct first part, cancelling the remaining
member review did not create an output or staging file. On retry the
correct middle member produced one 819,200-byte RAW image matching the
independent reference. A separate middle member with a valid header
but a corrupted payload caused conversion to fail with no new output or
staging file. The previously converted RAW, original input parts, and
disposable HDF were unchanged after the error.

Conversion diagnostics follow-up: the runtime failure review shows the
operation result and details together. A failed multipart read now
captures the member number before closing the input; any staging
cleanup error is reported separately rather than hiding the read
failure. WinUAE AmigaOS 3.2 reproduced a bad payload in member 2/3 and
opened the new browsable summary. The failed run emitted neither a final
file nor a staging directory. The earlier valid RAW and the disposable
HDF remained byte-identical. Both MC68000 builds and 82/82 host tests
passed.

Main-operation summary consolidation (ordinary WinUAE AmigaOS 3.2 GUI):
a corrupt middle DOLY member failed Restore Image validation before the
first write and opened an informational Warning Review without a
checkpoint option. The destination HDF was unchanged. During a separate
128 MiB RAW-to-DOLY conversion, Stop still offered the native Abort/Resume
question; Resume continued and a later Abort opened one Warning Review.
Neither final output nor a staging directory remained. Both MC68000
builds and 82/82 host tests passed.

### Retry selection of a rejected operation restore file

WinUAE AmigaOS 3.2 opened a non-DLRP file, then a DLRP v2 with a
corrupted checksum. Both were rejected in one Warning Review. Cancel
in ASL returned to that review, and its Cancel returned to the main
window without entering device-write approval. A further attempt
changed from the rejected file to a valid Copy DLRP v2, reached the
normal write preflight and completed only after Resume. The complete
destination HDF matched the reference, with source unchanged. Both
MC68000 builds and 82/82 host tests passed; the menu shortcut used for
GUI automation was not included in production.

Preflight refusal follow-up: with valid Copy and Restore Image DLRP v2
files, a deliberately changed final destination sector caused both
WinUAE AmigaOS 3.2 runs to show a read-only Resume blocked review. No
Resume action was available and the full destination HDF was unchanged
after shutdown. Both MC68000 builds and 82/82 host tests passed; the
Create Image preflight uses the same notice but was compile-tested only.

Disk Vet result review: WinUAE AmigaOS 3.2 selected a disposable DOS/3
RDB partition, requested the optional DVB2 sector backup and approved
the in-place root repair. One informational Warning Review showed the
result. The backup was present, the complete repaired HDF matched the
reference and the original fixture was unchanged. HFS/bitmap repair
and Undelete/SFS export results share the presenter; those specific
results were compile-tested in this pass. Both MC68000 builds and
82/82 host tests passed.

### First native GUI dead-code pass

Removed four uncalled helper entry points and four write-only GadTools
pointer fields. The controls themselves, the assembly-backed HFS row
painting callback, and the HFS plug-in action ABI were retained. At
matching GCC Release settings, the ordinary MC68000 executable shrank
from 1,065,680 to 1,064,480 bytes (1,200 bytes). A separate experiment
with global function/data sections grew to 1,076,892 bytes, so it was
not applied. Both native builds and a fresh host build with 82/82 tests
passed. WinUAE AmigaOS 3.2 verified partition selection and multipart
replacement in Warning Review followed by byte-exact RAW conversion.

Shared informational-window presenter: main-operation failures and
stops, Disk Vet results and resume refusals share the same review and
native fallback. Ordinary WinUAE AmigaOS 3.2 reproduced a corrupt DOLY
member: the browsable summary opened and no partial/final output was
left. Both MC68000 builds and 82/82 host tests passed. At unchanged GCC
Release settings the ordinary executable went from 1,064,480 to
1,063,712 bytes (768 bytes saved).

### Mixed GCC profile for native window code

In ordinary MC68000 Release, using `-Os` only for eight UI/setup sources
reduced the executable from 1,063,712 to 1,031,304 bytes (32,408 bytes).
Sector scanning, transfer and DOLY codec object files were byte-identical
to baseline. Debug flags and plug-in actions were unchanged. WinUAE
AmigaOS 3.2 opened all four Settings pages and closed without saving,
selected an RDB partition, and completed multipart DOLY-to-RAW through
Warning Review. RAW output matched the independent reference, and the
test HDF was unchanged. Both native builds and 82/82 host tests passed.
No physical hardware or native speed comparison was run.
