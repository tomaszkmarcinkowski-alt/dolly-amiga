# Dolly operation modules, ABI 2

This separate native interface moves operation engines out of Dolly without
altering the filesystem plugin ABI (11). The first operation is Undelete for
OFS/FFS images. Its selection window, result tree, source ownership, staging
and publishing recovered files, notifications and warnings remain host code.
The host CLI still links the same portable implementation directly.

## Current filesystem grouping

The native package has one executable HUNK file per family. `ffs.plugin`
contains OFS/FFS Smart Copy/resize, Disk Vet and Undelete. `sfs.plugin`
contains Smart Copy/resize plus SFS/0 and SFS/2 Disk Vet. `pfs.plugin`
contains Smart Copy/resize plus PFS/3 Disk Vet. No SFS/PFS Undelete
capability is implied. Diagnostics and RDB Recovery are still standalone.

A filesystem HUNK begins with the ABI 11 `DOLP`/`DOPT` prefix. Its
operation manifests of 24 bytes each follow immediately: `FVET`,
`UNDL` in that order for FFS, `SVET` for SFS, or `PVET` for PFS.
The offset in each ABI 2 manifest remains relative to the beginning
of the code hunk. The operation loader validates family, manifest ID,
length, ABI, revision and non-overlapping entry boundaries, then
compares the whole prefix after LoadSeg. Standalone operation modules
still start with one `DOLO` manifest. The underlying filesystem ABI
and host callback tables are unchanged.

Canonical local filenames in `PROGDIR:Plugins/` take precedence, with
`DOLLY:Plugins/` used only when the file is absent. An invalid local
module is not bypassed. A module short of memory fails closed. If no
audit engine can run, reports must be incomplete and repairs are not
offered. No old standalone Undelete or audit module is used as fallback.

All calls are synchronous; Dolly retains every writable target,
transaction, verification and journal. Undelete loads FFS once per
scan or export; its audit callback reuses the already loaded image.
The module is released between scan and selection and after export.
This avoids two resident copies in one operation as well as retaining
the full plugin while the user is selecting files. Smart Copy and
Disk Vet still load only the matching filesystem module when needed.

Build targets: `dolly-ffs-plugin`, `dolly-sfs-plugin`, `dolly-pfs-plugin`.
`dolly-plugin-probe UNDELETE LOAD` checks the current FFS descriptor.
`dolly-operation-qa UNDELETE LOAD IMAGE <path>` exercises the native
Undelete scan and audited read on an image with one recoverable file.

The sections below document measurements and qualification of earlier
layouts, not the current installation names.

## Historical stage 1 qualification (ABI 1, local, unpublished)

- MC68000 CMake build and 52/52 host tests passed. The manifest regression
  covers ABI/ID mismatch, truncation, invalid code offsets, loaded-manifest
  mismatch and independence of the filesystem catalogue.
- WinUAE AmigaOS 3.1 and 3.2: native LoadSeg plus scan/read callback probe
  on DOS/1, DOS/5 and DOS/7 each found one file and verified 2,097,664 bytes
  (expected FNV-1a 7a06f7c5). All source HDF SHA-256 values were unchanged.
  All three filesystem modules still validated. On OS 3.1, the native
  probe refused missing and incompatible modules, used the assign when
  local code was absent, and did not bypass an incompatible local module.
- WinUAE OS 3.2 GUI: recovered the DOS/5 selection to RAM:; SHA-256
  8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7
  matched the expected bytes. OS 3.1: disabled Start with no modules
  despite a selected file, and the filesystem audit view still opened.
  The candidate also reached the DOS/7 selection view with its module.
- Main executable: 818,964 B (Alpha 8) to 809,288 B (-9,676 B, -1.18%).
  The new module adds 33,540 B. The executable plus new module together
  add 23,864 B before compression; the probe is not part of those figures.
  The current module and Disk Vet link portions of the same volume audit.
- WinUAE OS 3.1, one warmed comparison using Avail: 9,776 B more free Fast
  RAM at idle, 21,184 B less free with the same DOS/5 results open, and
  9,800 B more free after Abort returned to the main window. These are
  point measurements, not peak memory or low-memory qualification.
- No physical Amiga or AmigaOS 2.x execution.

## Shared audit qualification (ABI 2, local, unpublished)

- MC68000 build and 52/52 host tests passed. The audit-service test
  confirms that reads outside the verified extent are refused without
  calling the underlying reader.
- WinUAE AmigaOS 3.1 (DOS 40.3) and 3.2 (DOS 47.30): verified recovery
  of 2,097,664 bytes from plain DOS/1, DOS/5, DOS/7 images and from DOS/7
  in an RDB image. All eight input-image SHA-256 values were unchanged.
  The old ABI 1 module was rejected; the three filesystem modules still
  loaded. The OS 3.2 GUI exported the long-name DOS/7 file from the
  RDB image to RAM: with expected SHA-256
  8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7.
- Dolly is 811,488 B (-7,476 B vs Alpha 8); undelete.plugin is 6,992 B
  (-26,548 B vs ABI 1). The comparable runtime ZIP contains identical
  Alpha 8 docs and excludes regenerated manifests and the QA tool.
  Under identical compression its three sizes were 688,253 B (Alpha 8),
  708,939 B (ABI 1), and 689,158 B (ABI 2).
- OS 3.1 warm Avail snapshots vs published Alpha 8, same DOS/5 image:
  +7,672 B free Fast RAM at idle, +1,696 B with results open, and
  +7,672 B after Abort closed the result view. Not a peak-memory test.
- No physical Amiga or AmigaOS 2.x execution.

## Diagnostics (ABI 2)

`diagnostics.plugin` uses manifest ID `DIAG` and the same installation
precedence. It replaces the experimental `SURF`-only segment and offers
two independent GUI operations: Surface Scan and Information. The
ABI 2 Undelete module and filesystem ABI 11 modules are unchanged.
Without Diagnostics, these two operations are unavailable. Restart
Dolly or re-select the operation after adding the module.

The synchronous STEP action takes the scan position, batch and retry
counters, and read and finding callbacks. Dolly still selects and opens
the device, checks the requested extent, owns the I/O buffer, enforces
the mount guard and writes logs. The segment may ask for one bounded
read per step and never receives a device handle or a write callback.
Dolly's UI loop runs the next step only while the operation is running
and releases its reference on completion, cancellation or error.
Inventory uses the header, row and detail actions with a read-only
snapshot and a host text sink. Device query, partition acquisition,
GadTools windows, clipboard and explicit RDB backup/restore remain with
Dolly. Selecting a detail row issues no media I/O. Both operations can
share one verified loaded segment, which is unloaded by the last client.
Copy, Create Image and Disk Vet do not need this module.

The optional `dolly-surface-qa` target checks the loaded segment with
repeatable synthetic errors and measures the dispatch overhead versus a
direct engine call. It does not open devices and is not shipped.

### Historical standalone Surface Scan qualification (local, unpublished)

- MC68000 build and 53/53 host tests passed. The native test loaded the
  actual segment on WinUAE AmigaOS 3.1 and 3.2 and reproduced batch read
  fallback, recovered short read, an unreadable sector, a fatal read,
  and end-of-range handling beyond the device extent.
- OS 3.2: 16 MiB read-only IDE fixture, 32,768 sectors per completed run,
  zero read errors or retries. Wall time from Start to the summary:
  old core 20.843 / 20.781 s, plugin 20.937 / 20.906 s (ABBA series).
  These small samples are not a physical-controller benchmark.
  Missing module disabled Start with the same valid source. Stop/Abort
  reported 1,280 sectors processed, not completion.
- OS 3.1 GUI: all 32,760 driver-reported sectors processed in 20.844 s,
  zero read errors or retries. The underlying 16 MiB fixture retained
  SHA-256 bc0c18ca42e28537f00d163387005aac04421a2e2c85abaae31ec2004ac92ff6.
- Main executable grew by 900 B vs the shared-audit worktree, and the
  new segment is 1,008 B. This is modular separation, not a byte saving
  by itself. No physical Amiga or AmigaOS 2.x execution.

### Grouped Diagnostics qualification (local, unpublished)

- MC68000 build and 54/54 host tests passed. Loaded-segment tests on
  WinUAE AmigaOS 3.1 and 3.2 checked the Inventory header and RDB/MBR
  fields, plus the same Surface Scan retry/bounds cases. Both clients
  got the same segment, and the remaining client still worked after
  releasing the first reference.
- Inventory RDB details were displayed through GadTools under 3.1 and
  3.2. The OS 3.2 scan completed in 20.891 s (16 MiB, 32,768 sectors,
  zero read errors or retries); the OS 3.2 GUI exported an 8,192 B RDB
  backup identical to the source prefix. The source HDF SHA-256 stayed
  unchanged. With no Diagnostics, both its Start actions were disabled,
  legacy surface_scan.plugin did not satisfy the dependency, and the
  Disk Vet GUI audit still ran.
- Main executable: 803,660 B, down 8,728 B vs the standalone Surface
  Scan build. Combined Diagnostics: 9,860 B vs 10,180 B together for
  two independently linked, size-matched test modules (-320 B). Core
  plus diagnostic module is 124 B larger than the previous core with
  Inventory built in plus standalone Surface Scan.
- WinUAE OS 3.1 sampled Fast RAM for the modules only: 8,400 B grouped
  for one or two clients, 8,472 B for both split modules, or 728 B
  for the small split module alone. The tradeoff is roughly 7.5 KiB
  additional resident memory when only Scan is open compared with split
  modules. Neither model reserves module memory while idle.
- No physical Amiga or AmigaOS 2.x execution.

## RDB Recovery (ABI 2)

`rdb_recovery.plugin` uses manifest ID `RDBR`. It performs the
read-only sector survey, classifies candidate relationships and builds
the proposed RDB prefix. Source selection and the read-only, bounded
BlockSource remain owned by Dolly. Survey callbacks copy events
synchronously. The planner uses no target or raw-write interface.

The application reviews surviving PART evidence with the user, and then
independently binds the proposed bytes to the captured prefix and approved
slots. It checks untouched sectors, original PART settings, NOMOUNT /
non-bootable flags and reparses the proposal with the shared RDB parser
before offering export or writes. Draft data uses the host allocator;
Dolly unloads the module before it can offer any RDB action. Backup, raw
export, the timed destructive confirmation, target checks, write/read-back
and rollback remain in Dolly. The portable CLI/tests still link the engines
directly. Without the module, only RDB Recovery is unavailable.

### RDB Recovery qualification (local, unpublished)

- MC68000 build and 54/54 host tests passed. Host validation rejected
  forged draft preimages, changed bytes outside the approved slots,
  a changed target size, and a checksummed modification to the original
  PART transfer setting. The existing guarded writer and rollback tests
  still passed.
- WinUAE AmigaOS 3.1 and 3.2 reconstructed a 4,624-sector synthetic HDF
  with RDSK removed and one surviving PART. The 8,192 B export was
  byte-identical to the independently built pre-split reference
  (SHA-256 07028607f16d1c1b81260bd909a442e680e86eaac3493a3ea824fe9b14e61684);
  both sources retained their original hashes. Refusing the surviving
  PART on 3.1 did not offer export. On 3.2 missing the module disabled
  Start even with a valid source selected.
- WinUAE OS 3.2: approved write on a disposable image only, after the
  timed warning and saving a separate 16,896 B RDU1 undo packet. The
  image matched the approved prefix and preserved its full tail.
  Restore using the undo packet recovered the original full-image bytes.
- Core 793,220 B (down 10,440 B vs the preceding Diagnostics build).
  Optional RDB segment 18,040 B; combined uncompressed delta +7,600 B.
  No physical-device writes or AmigaOS 2.x execution were tested.

## Disk Vet: SFS/PFS read-only audit module

`disk_vet.plugin` (`DVET`, operation ABI 2, request version 1) is
loaded on demand after the core recognizes an SFS/0, SFS/2 or PFS/3
layout. It uses the same lookup order and manifest checks as the other
operation modules. With no compatible module, Disk Vet reports an
incomplete SFS/PFS audit and cannot offer a repair based on it. OFS/FFS,
Undelete and the filesystem copy plugins do not depend on this module.

Dolly still owns endpoint selection, geometry validation, source locks,
repair approval, journal validation and all writes. The module receives
a read-only block source, the selected extent, and synchronous progress,
log and cancellation hooks. The same audit runs against both the
source and the read-only post-repair overlay. SFS historical evidence
and bitmap proposals, and PFS counter evidence, return as data only.
No target handle or write callback is supplied. Export staging remains
in Dolly. Any returned patch storage was allocated by Dolly's allocator;
no module pointers or callbacks are retained after unload. The host
suite links the same engine directly.

Build with `dolly-disk_vet-plugin`. The QA-only `dolly-vet-module-qa`
executable accepts `module` (audit, repair evidence and memory-only
transaction fixtures), or `missing` (also tests a wrong-family module).
Run the probe with `Stack 200000` on synthetic QA data; it is not part
of the distribution. No new filesystem-repair cases or writer changes
are introduced at this stage.

### Qualification (local, unpublished)

- MC68000 release-mode development build and 54/54 host tests passed.
  The native fixture probe passed on WinUAE AmigaOS 3.1 (DOS 40.3)
  and 3.2 (DOS 47.30), including read-only partition boundaries,
  cancellation, SFS root/bitmap and PFS counter evidence, and journal
  application/rollback with a mock writer in memory.
- Native GUI: AmigaOS 3.1 offered export for a historical SFS/2 chain;
  AmigaOS 3.2 correctly reported a PFS/3 free-count mismatch of 106 vs.
  107 and offered Repair. SHA-256 verified that the two source images
  were not changed. No actual repair write was requested in the GUI.
- AmigaOS 3.2: an absent or wrong-family module gave an incomplete
  audit and no PFS repair plan, while OFS/FFS still checked normally.
- Main executable before/after: 793,220 B / 722,016 B (-71,204 B).
  The module is 121,860 B, so the combined uncompressed binaries
  grow by 50,656 B. No new timing, low-memory, AmigaOS 2.x or
  physical-drive qualification was performed.

## OFS/FFS boundary preparation (local, unpublished)

`src/dolly_vet_ffs_engine.c` holds the shared OFS/FFS walk used by Disk
Vet, Undelete and the existing repair planners. It reads through the same
counted, cancellable block source and builds cache patches only in memory.
The core still owns selection, read-only repair simulation and validation,
journal handling, and all writes. The engine is still linked into Dolly;
this step does not change module availability or either published ABI.
The private `Vet` work structure is an implementation detail, not a
request layout to export in a future segment.

For a loadable version, start with a bounded reader, opaque audit session
and caller-owned observations, rather than passing the entire `Vet` state.
Disk Vet and Undelete should not load two copies of the traversal. Their
missing-module behaviour must remain clear: no repair can be offered from
partial evidence, and removing an unrelated copy/resize plugin should not
disable either operation. Before removing the linked engine, compare plain
images and RDB partitions, including cancellation, low memory and the
existing OFS/FFS repair and Undelete flows on both WinUAE profiles.

Validation of this linked step: 54/54 host tests and MC68000 cross-build.
Before/after CLI output and exit codes were identical in six comparisons
(Undelete and History on plain DOS/5, plain DOS/7 and RDB DOS/7). Each
reported the expected 2,097,664-byte file. Dolly is 719,864 B versus
722,016 B on the direct-SFS baseline; `disk_vet.plugin` remains byte for
byte identical at 105,912 B. This linked change was not run in WinUAE.

## Shared OFS/FFS module (local, unpublished)

Revision 2 of `disk_vet.plugin` implements a second action,
`DOLLY_VET_OP_OFS_FFS`, with its own versioned request. The existing
SFS/PFS action and operation ABI 2 are unchanged. The core rejects
revision 1 before loading, even when it happens to support the original
SFS/PFS action. The request carries the selected read source, hooks and
layout, never a writer. Scratch retained after the call is plain memory
allocated by Dolly; the segment can unload before Undelete inspects the
result. Undelete's bounded follow-up reads and bitmap classification
remain core services and do not load a duplicate traversal. Host CLI
and tests link the same engine directly.

Disk Vet and Undelete require the new audit module for a complete
filesystem check. A missing, old, or incompatible module yields an
incomplete audit and cannot authorize repair. The GUI also disables
Undelete Start when it discovers the missing dependency. Native
fixtures cover missing-module refusal without producing a plan or
a recoverable-file candidate. Any repair write, rollback, journal and
validation of a proposed result remain in Dolly.

Build results: 54/54 host tests; MC68000 cross-build. Compared with the
linked OFS/FFS step, the core is 704,616 B (−15,248 B), and
`disk_vet.plugin` is 126,556 B (+20,644 B), a net increase of 5,396 B
before compression.

Native QA for revision 2: WinUAE AmigaOS 3.1 (DOS 40.3) and 3.2
(DOS 47.30), accelerated 68030 profiles, executing the MC68000 binaries.
On both, the module fixture suite passed for OFS/FFS, SFS and PFS,
including OFS/FFS bounded Undelete reads, root checksum, bitmap, cache
and comment plans. The same Undelete module recovered and verified
2,097,664 bytes from DOS/7 in an RDB image (FNV-1a 7a06f7c5). The source
image SHA-256 matched before and after the runs. In separate directories,
both an absent module and a revision 1 module returned incomplete
audits and refused a repair plan; no Undelete candidates were offered.

The real-speed MC68000 profile passed the absent/old cases but the
positive series was stopped before it finished. Qualification on 3.1
and 3.2 above is from native test harnesses, not a GUI walkthrough,
AmigaOS 2.x run or physical hardware run.

### Startup memory and GUI check

WinUAE on AmigaOS 3.1, accelerated 68030, 2 MiB Chip and an 8 MiB
configured Fast pool. With warmed Workbench and the same startup window,
`Avail` was sampled before launch, at idle with no source selected and
after closing. Order alternated linked / module / module / linked; a
third module run matched and was retained for GUI QA. Each group was
repeatable. This is a settled startup measurement, not peak memory.

| Variant | Available Fast at idle | Fast used vs. prelaunch | Available Chip at idle |
|---|---:|---:|---:|
| Linked OFS/FFS, c35e98e | 6,976,600 B | 1,016,376 B | 1,985,688 B |
| Loadable OFS/FFS, b1f12a9 | 6,991,192 B | 1,001,784 B | 1,985,688 B |

The module variant leaves 14,592 B (14.25 KiB) more Fast free with no
Chip RAM difference. Closing either variant returned available memory
to the matched prelaunch baseline (7,992,976 B Fast, 2,011,432 B Chip).
The full distribution's compressed size and peak audit memory are not
covered by this measurement.

In the same guest, GUI Disk Vet > Undelete opened the DOS/7 RDB HDF,
found one deleted file and moved it to the selected list. Canceling the
destination requester kept the file selected. Choosing the source's
volume as the destination was rejected without creating any files.
Recovery to a new directory on RAM: reported 1/1 files at 100%.
The recovered file was 2,097,664 B and matched the reference SHA-256
`8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7`.
The source HDF SHA-256 was unchanged.

### OFS/FFS scan working memory under pressure

Read-only DOS/7 audit on the same DOS/7 RDB HDF (4,608 filesystem
blocks), WinUAE AmigaOS 3.1, accelerated 68030, 2 MiB Chip and 8 MiB
configured Fast. Two matched MC68000 command-line QA programs used
the actual linked (c35e98e) and loadable (b1f12a9) paths. A read-only
source wrapper and audit callbacks sampled `AvailMem` before/during/after
the audit, including largest contiguous free blocks. The bounds below
refer to *free* memory after opening the QA source and before the
audit, not to installed RAM. Temporary reservations applied only to
each invocation and were freed afterwards; no emulator configuration
was changed.

| Fast / Chip before audit | Linked Fast / Chip drop | Module Fast / Chip drop | Outcome (linked / module) |
|---|---:|---:|---|
| Uncapped (ABBA, repeated identically) | 16,384 / 0 B | 121,048 / 0 B | complete / complete |
| 1,024 / 256 KiB | 16,384 / 0 B | 121,048 / 0 B | complete / complete |
| 256 / 128 KiB | 16,384 / 0 B | 121,048 / 0 B | complete / complete |
| 128 / 96 KiB | 16,384 / 0 B | 121,048 / 0 B | complete / complete |
| 64 / 96 KiB | 16,384 / 0 B | 16,384 / 0 B sampled | complete / incomplete |
| 64 / 256 KiB | not repeated | 16,384 / 121,032 B | not repeated / complete |

At 96 KiB Chip the module case also completed at 124 KiB Fast
(minimum sampled largest Fast block 1,504 B), but returned incomplete
at 120 and 112 KiB. These are fixture-specific results, not minimum
requirements. The kernel loader may need a contiguous block, and
different media, layouts and resident tasks may change the result.
With too little usable Fast or Chip in this test, the valid module
was reported as invalid or incompatible. This diagnostic needs to
distinguish low memory from an actual ABI or descriptor mismatch.

All successful reports agreed (zero issues, 4,612 B examined, report
hash `439e7abb`). Both memory pools returned to their pre-audit free
totals following all runs. The source's SHA-256 stayed
`59d84dfe20ab5c8f219bdd575804ab58712f3785894c4da97940f75aac4f995e`.
The module used 104,664 B (102.21 KiB) more **working** Fast in the
uncapped audit, even though its separate GUI startup saved 14.25 KiB.
These callback-sampled peaks are for the QA audit, not a whole Dolly
GUI scan; momentary allocations between callbacks are not measured.
No AmigaOS 2.x or real-hardware execution.

### Loader diagnostics and OFS/FFS-only experiment

When DOS explicitly returns `ERROR_NO_FREE_STORE`, the operation
loader now reports insufficient memory. Failure to load with no such
DOS error receives a generic load message; actual descriptor, revision,
or loaded-header mismatches still report incompatibility. An unreadable
file is distinct from an absent one. An invalid local plugin still does
not fall through to a different installation.

On the same WinUAE AmigaOS 3.1 DOS/7 image, the revised loader reported
three distinct outcomes in the native QA runner: insufficient memory
(64 KiB free Fast, 96 KiB free Chip, combined module), incompatible
(revision 1), and missing. All returned incomplete with no writes.

For the comparison only, the same native QA runner loaded a 24,568 B
OFS/FFS-only build under the Disk Vet descriptor in an isolated test
directory. This stand-in rejects SFS/PFS actions and is not an
installable or production split. The unchanged combined module was
126,556 B. The uncapped ABBA runs repeated exactly: the observed Fast
drop went from 121,048 B to 22,840 B (98,208 B or 95.91 KiB less),
with no Chip change. At 64 KiB Fast / 96 KiB Chip the prototype still
completed with 42,696 B Fast remaining; the combined module did not.
Both successful paths had report hash `439e7abb`; RAM returned to its
pre-audit totals and the source SHA-256 stayed unchanged. This measures
one native DOS/7 audit, not whole-GUI peak memory, complete SFS/PFS
coverage, or a separately qualified release package.

## Split audit modules (current, unpublished)

`ffs_vet.plugin` (`FVET`, revision 1) handles OFS/FFS, including the
shared Undelete traversal. `disk_vet.plugin` (`DVET`, revision 3)
now handles SFS/0, SFS/2 and PFS/3 only. Both use operation ABI 2 and
independent named lookups. The OFS/FFS entry rejects the SFS/PFS
action and vice versa. A new build rejects the old combined Disk Vet
revision 2 and does not use it as an OFS/FFS fallback. Install both
modules with the matching Dolly executable. The regular `ffs.plugin`
for Smart Copy/resize is unchanged.

Host suite: 54/54; MC68000 build and private package CRC checks passed.
Native QA from the package on WinUAE AmigaOS 3.1 (DOS 40.3) and 3.2
(DOS 47.30), using accelerated 68030 profiles, passed the OFS/FFS,
SFS, PFS and repair-plan fixtures. Native Undelete verified one
2,097,664-byte file (FNV-1a `7a06f7c5`) on both systems; source SHA-256
did not change. Removing either module left the other one working.
Misnaming the SFS/PFS binary as the OFS/FFS auditor, and using the old
combined revision 2 for SFS/PFS, were both rejected without authorizing
a repair for the affected filesystem. These are native QA harness
results, not a new GUI walkthrough, AmigaOS 2.x or real-hardware run.

The final OFS/FFS auditor retained the prototype's Fast working
memory result: 22,840 B during the DOS/7 scan, versus 121,048 B for
the combined module in the matched benchmark. The split build also
completed at 64 KiB free Fast and 96 KiB free Chip on both systems
with 42,696 B Fast remaining; report hash `439e7abb`, no Chip
change. The two module files total 130,480 B instead of 126,556 B
(+3,924 B before compression).

## Filesystem-group integration qualification

The matched release-shaped ZIP drops from 607,154 to 579,011 bytes
(4.64%) with three filesystem modules instead of six; Diagnostics and
RDB Recovery retain their separate modules. This comparison holds
the non-binary files constant and does not describe a published release.

Host 54/54, MC68000 build, and WinUAE AmigaOS 3.2 loaded-manifest, audit,
and module isolation tests passed. Removing each of FFS, SFS, or PFS
independently left the other auditors usable. FFS DOS/7 verified
2,097,664 recovered bytes to a hash sink (FNV1a 7a06f7c5). Smart Copy
planning returned matching ranges; the fixture HDF was unchanged.
No GUI workflow, real hardware or OS 2.x result is asserted here.

The matched low-memory fixture with 64 KiB free Fast and 96 KiB free
Chip still passed Disk Vet and Smart Copy planning, but grouped
Undelete did not complete. With plentiful memory, DOS/7 Undelete
sampled a Fast RAM drop of 152,984 B instead of 79,760 B on the
split baseline. The grouped layout is intentional; reduce this
footprint and repeat the low-memory test without adding plugin files.

### Undelete memory follow-up

Native FFS stores only the block number for each candidate reference;
the GUI already uses aggregate counts rather than individual roles.
Host CLI reference details are unchanged. Table growth releases old
scratch first, and an allocation failure can discard the optional
read-ahead buffer and retry without skipping or trusting a sector.
The bitmap, duplicate detection, ownership checks and data stamps
are unchanged.

Host 54/54 and MC68000 build passed. Matched WinUAE AmigaOS 3.2 DOS/7
test now verifies the same 2,097,664 bytes (FNV1a 7a06f7c5) with
64 KiB free Fast + 96 KiB free Chip, where the original grouped
module failed. With abundant RAM the measured Fast working peak
drops from 152,984 to 136,664 bytes. At 64 KiB Fast + 48 KiB Chip,
the combined LoadSeg still cannot fit, and reports insufficient RAM.

WinUAE AmigaOS 3.1 GUI: Disk Vet found no issues on the test volume;
Undelete selected one file, retained the selection after ASL Cancel,
and recovered that file to RAM:. SHA-256 matched the reference:
8649d947aec84230c18e4eaf44dd2f4c285fbd696b813f508c353b0518c7aff7.
Original image SHA-256 was unchanged:
59d84dfe20ab5c8f219bdd575804ab58712f3785894c4da97940f75aac4f995e.

### Unavailable modules in the GUI

An unavailable module disables its dependent action once the relevant filesystem
is known. On mixed RDB sources, Disk Vet labels the affected rows with the
required module name and disables Scan on those rows; other rows remain usable.
When a source has to be identified during Start, or a plugin cannot load after
the availability check, the checked loader stops before dispatch and the GUI
shows a native Intuition requester with the filename, detected ABI/revision
(where readable), and required ABI. Availability probes themselves do not show
requesters. Reading version fields for display does not approve the module.

Internal WinUAE / AmigaOS 3.1: exercised omission of each filesystem plugin on
mixed fixtures and verified Scan remained disabled for its row and usable for
the other filesystem. Undelete Start remained disabled with no FFS module.
On a single DOS/7 partition, checked the native requester both with FFS omitted
and with filesystem ABI 11 / revision 8 but operation ABI 1 substituted for ABI
2. The SFS control reached the SFS module, whose audit on the synthetic fixture
was partial; OFS/FFS controls with SFS or PFS omitted completed. Host suite:
54/54; MC68000 build passed. No AmigaOS 2.x or physical-hardware run.

## Macintosh filesystems: one HFS module (development)

Use one `hfs.plugin` for HFS Standard and HFS+, including Macintosh
filesystem identification, Classic System version detection, Disk Vet
audit and repair, ShapeShifter resize, and HFS+ to Standard conversion.
There is no separate repair module or Plus module. The operation
descriptor uses standalone ID `HFS `, operation ABI 2 and HFS operation
revision 9. Unlike the native Amiga filesystems, the HFS module is not
dispatched by the partition's configured DosType.

The module reads only a bounded source or returns a read-only projected
view. Dolly keeps ownership of endpoint selection, Apple Partition Map
as a container, warning and omission approval, target locks and
inhibit, all writes and staged verification. Close projected views
explicitly through `CLOSE_VIEW` before releasing their source or
unloading the HUNK. Use the same host service table for all calls
during a view's lifetime. Do not retain diagnostic pointers into a
loaded segment: the request's result contains a host-owned copy.
Strict conversion remains the default. `PLAN_OMISSIONS` returns the
verified list only; it audits a temporary projection and closes it
within the call. The native caller must explicitly obtain consent
before passing that exact list to `CONVERT_APPROVED`. Both source
scans must match the approved rows and per-value SHA-256 digests. This
cannot authorize loss of file data, unknown attributes, or hard links.

The native GUI build produces `Plugins/hfs.plugin` alongside Dolly.
Include it next to Dolly in development packages; the checked loader
falls back to `DOLLY:Plugins/hfs.plugin` only if no local module exists.
Disk Vet's HFS audit and separate-copy repair, the Macintosh System
version check, and both ShapeShifter resize paths now dispatch through
the module. Disk Vet HFS and resize retain their QA build flag. The
resize export choice is hidden if the module is unavailable; a transfer
that requires the Classic version check stops before writes and reports
the absent or incompatible plugin. The HFS container classification
used to route those requests remains available to the core.

Host tests exercise the actual dispatcher on a bounded fixture,
including wrong-host and wrong-view refusal, audit and version detection
while a projection is open, close, reopen and unchanged source bytes.
They do not emulate native loading or relocation. The separate
`dolly-plugin-probe HFS LOAD` checks the native loader; WinUAE tests
using the integrated GUI and missing/incompatible module are still
needed. The desktop CLI links the same engines directly. The QA
Restore Image path can request a strict view, an explicitly approved
bounded omission view, or the strict `CONVERT_MACCE` view introduced in
revision 9. The latter uses the tested Polish Macintosh Central
European repertoire and rejects any omission list. Dolly closes the
read-only preview before offering **Convert (Mac CE)** and repeats
the same conversion after locking the source. Normal conversion is
unchanged and the normal build does not expose the experimental
native actions. The desktop converter requires explicit `MACCE`.

HFS operation revision 25 adds `REPAIR_EXTENT_INDEX`, which can return a
copy-only Extents Overflow index repair projection. The older repair
operations refuse that projection so older callers cannot mistake it for
a different repair. `AUDIT_EXTENT_INDEX` may verify a staged FileDisk
while the host holds the repair view open.

HFS operation revision 26 adds `REPAIR_LEAF_COUNT` for the
B-tree leaf-record counter repair. The plugin returns a read-only
projection; any in-place write must be independently qualified by
the host. Older repair operations refuse the new projection. `VERIFY_NODE_MAPS` accepts a complete flat source and
checks that the node maps require no changes; it may verify staged output
while the repair view is open.

HFS operation revision 27 adds `REPAIR_LEAF_HEADER`. In addition to
older projections, it may return a one-field repair of the Classic HFS
B-tree header's first or last leaf node number (byte offset 24 or 28).
Older actions refuse that projection. The new action uses the same
source, result and view lifetime as `REPAIR_LEAF_COUNT`. The host must
independently qualify in-place edits; the plugin never writes.

HFS operation revision 28 adds `REPAIR_CATALOG_THREAD`. It also accepts
the existing repair cases, and can project reconstruction of a single
missing Classic HFS file thread when the file record already declares it.
The new repair changes the Catalog leaf and its header and is copy-only.
Previous actions refuse this new projection.

HFS operation revision 29 adds `REPAIR_TREE_HEADER` for one provable
Classic HFS structural B-tree header field: root (single verified leaf
only), total nodes (exact fork size), or free nodes (exact visited-node
and linked-map agreement). Older repair actions will not return these
projections. HFS verifies the projected allocation, tree layouts and
catalog order before offering a repair. In-place targets are restricted
to the independently located first allocation block of the selected
tree, and Dolly writes only the four verified bytes.

A Classic Catalog index repair may include a nonzero auxiliary witness
sector and logical node number. These describe the first Catalog
continuation corroborated in the independently audited Extents Overflow
tree. The host independently verifies its inline ownership and the exact
continuation mapping, pins its unchanged sector with the MDB and target,
and writes only the approved key. Later or ambiguous continuations remain
copy-only. A nonzero expected Pascal-length field independently narrows
a length correction to one fixed-size index slot.
