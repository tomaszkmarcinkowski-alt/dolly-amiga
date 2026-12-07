# Disk Vet differential reference QA (2026-12-07)

Dolly's standard image audit core at 94ee09d (exercised on the host) versus
classic SFScheck 1.3 and PFSDoctor 20.0's CHECK scanner (WinUAE, AmigaOS 3.2).
Ten small disposable HDFs. Emulator attachments were read-only and marked
non-automount; the copied PART labels/flags were changed solely to differentiate
devices and suppress mounting. The partition contents were identical for
both scanners. Whole-image byte comparisons confirmed 10/10 test attachments
unchanged. No repair action was used.

## SFS/0

| Case | SFScheck 1.3 | Standard Dolly audit |
| --- | --- | --- |
| Native-format healthy image | Rejects first extent's zero previous field; other checks pass | No findings |
| Compatibility control, first extent's owner marker set | All checks pass | No findings |
| Live block 40 marked free | Bitmap discrepancy (in addition to the baseline format mismatch) | Free-count discrepancy, no ownership diagnosis |
| Unclaimed block 200 marked allocated | Bitmap discrepancy (in addition to the baseline format mismatch) | Free-count discrepancy, no ownership diagnosis |
| Both bitmap mutations, net free count unchanged | Bitmap discrepancy (in addition to the baseline format mismatch) | **No findings** |
| Overlap within Marker.bin (two consecutive extents claim block 39, first owner marker set as in compatibility control) | **Reports block 39 already claimed**, plus bitmap discrepancy | **No findings** |

The compatibility control is a test derivative, not an instruction to rewrite
root or extent metadata. SFScheck 1.3 sees the changing bitmap bits, but its
baseline previous-link assumption prevents treating it as an unconditional
verdict on later native images. The deliberately overlapping extents are a
separate finding, not an artifact of that assumption. Dolly's ordinary scan
verifies roots, transaction marker, root container and bitmap (including free
count), but does not normally run the deeper linked-owner survey used on
selected recovery paths.

## PFS/3

| Case | PFSDoctor CHECK scanner | Dolly audit |
| --- | --- | --- |
| Healthy compact-index stock-format image | No errors logged | No findings |
| Isolated root free-counter mismatch | 15,439 declared versus 15,438 reconstructed | Same figures and read-only correction preview |
| Live sector 898 incorrectly free; another marked used, free count unchanged | One used-but-free and one allocated-but-not-owned by traversed structures | Reports sector 898; traversal/reconciliation incomplete |
| Unclaimed sector 16,383 marked allocated, count adjusted accordingly | One allocated-but-not-owned by traversed structures | Identifies sector 16,383, concludes ownership incomplete; no repair |

The normal console build did not finish its first CHECK in the isolated
read-only setup. The comparison used a private QA console build that accepts
only CHECK on four inactive QA entries instead of activating/inhibiting their
filesystem handlers. CHECK's raw writer remained a no-op; the scanner and
bitmap code were unchanged. All four commands returned 0 even when log errors
were present. These are compact-index results, not a super-index or a
mounted-PFS qualification.

## Follow-up

Add a bounded, read-only SFS ownership pass to standard Disk Vet. Start with
two corroborated roots and a clean transaction marker; reuse Dolly's linked
tree traversal and distinguish a live block marked free, duplicate claims,
and allocated blocks whose owner could not be established. Incomplete walks
must not yield clean results. Keep repair disabled for ambiguous ownership;
never free sectors solely because no owner was found. Use both the unmodified
native SFS control and the two false-negative rows as regression cases.

References: [classic SFS distribution](https://aminet.net/package/disk/misc/SFS),
[SFScheck 1.3 code](https://raw.githubusercontent.com/henrikstengaard/smartfilesystem-src/main/SFScheck/SFScheck.c),
[PFSDoctor standard scanner](https://raw.githubusercontent.com/tonioni/pfs3aio/master/pfsdoctor/standardscan.c).
No reference implementation code was imported into Dolly.

## SFS/0 ownership implementation and regression

The standard SFS/0 scan (512-byte blocks, both roots agree and the transaction
marker is clean) now follows the root-linked directories, object index,
administrative map, and extent index. The reconstructed claims are compared
page by page with the on-disk allocation map, including when its global free
count is correct or is the only inconsistency in the preliminary checks.
No scan of arbitrary sectors for signatures is needed on this healthy-root
path. An owner's first extent may use zero or the matching owner-ID marker.
Duplicate claims are findings; unconfirmed allocations and insufficient
coverage never become a clean verdict. Existing limits on tree depth and
record counts remain, and unsupported special entries report incomplete.
This pass does not check file contents, free allocations, modify metadata,
or extend the ordinary SFS/2 scan.

Host Release: 52/52, including balanced bitmap corruption, overlapping extents,
a cyclic extent index, cancellation, and existing historical and repair tests.
WinUAE/AmigaOS 3.2: 9 GUI scenarios with the exact MC68000 build
(SHA-256 `dda5336d6574c5c9ecb4cbe265c5172eded6f8bc2ffe82f9404b4038774d4c14`).
The original SFS/0 image and owner-marker control both pass; the live/free
and unconfirmed allocation variations are identified independently. The
balanced case reports partition blocks 40 and 200, and the overlap reports
block 39. The SFS/2 baseline and the PFS/3 unknown-allocation behavior are
unchanged. A verified isolated SFS/0 root repair still produced a separate
copy byte-identical to the healthy reference, and its new deep scan passed.
The original images retained their input hashes. No write mode was added.

## SFS/2 ownership extension and native quick-format regression

The same anchored, bounded ownership pass now also runs on SFS/2 with
512-byte blocks. It uses SFS/2's 16-byte extent records, 32-bit block counts
and 48-bit file sizes. The post-format native snapshots exposed unused
object-index leaf slots containing all bits set. Those slots no longer
look like dangling pointers when there is no corresponding live entry.
A live entry must still have a precise backlink; other unvisited nonzero
pointers still make coverage incomplete. No update or replay was added.

Final MC68000 GUI SHA-256:
`ff5f9c7c63390ae2cca6bf26c06f04a998486eb4a79506431ea977448ad71571`.
Host Release: 52/52. WinUAE / AmigaOS 3.2: 12 GUI scenarios with input SHA-256
unchanged. SFS/2 controls: clean mount-qualified derivative, linked data
marked free at block 40, unknown allocation at block 4020 on the second
bitmap page, both defects with an unchanged free count, overlapping
extent at block 39, and an active stored transaction stopping the pass.
The isolated end-root recovery still produced a separate copy byte-identical
to the healthy reference and passed the new scan. The SFS/0 balanced case
still reported both discrepancies. Four more clean scans used existing
SmartFilesystem 1.279 snapshots: before formatting (10 files), immediately
after native QUICK (0), after writing a new file (1), and with nested
directories (3). File payload, wider blocks, large-volume scaling, and
physical hardware were not qualified by this run.

## SFS/2 scale probe: catalog limits before bitmap repair

WinUAE on AmigaOS 3.2, SmartFilesystem 1.279, native format and writes on
a disposable 64 MiB image (130,560 partition sectors, 512-byte blocks).
The QA guest created one parent directory containing 12 directories, each
with a nested directory and 16 files (192 files total); another snapshot
added 80 files under one of the nested directories. Representative
35,003-byte files read back exactly, including after a cold mount for
the second snapshot. The scratch image was detached before producing
each RDB-wrapped snapshot; neither snapshot was mounted during Disk Vet.
The executable was the same MC68000 GUI build identified above.

Both ordinary Disk Vet runs verified matching roots, clean transaction
state, root object and the preliminary bitmap checks. Both returned
**Audit incomplete** after 76 sector reads with
`directory blocks exceed survey limits`, and offered no Repair.
Input SHA-256 remained unchanged:

- 192 files: `22cc572e61e95f582686890383aae698a5a589e55a01f5c9c6d7efc37a9dcdc2`
- 272 files: `484612ccc9f2d6da005df39106a8ac93a642d87a91a41c539831fb0a064e1562`

This is the total 32 directory-block ceiling of the shared bounded
survey, not a 64 MiB capacity error or evidence of corruption. Neither
run reached the later ownership/bitmap reconciliation. The tests
characterize a safe stop, not successful ownership qualification.
Before enabling SFS bitmap repair, give the live audit its own growing,
explicitly memory-bounded workspace. Keep historical recovery limits
independent. Recheck both snapshots and a count-balanced bitmap damage
control on a later page, plus an insufficient-memory case. A partial
walk must continue to prohibit repair; no filesystem writes were added.

## Budgeted live ownership pass

The live walker grows the directory queue, entries, claimed block list
and indexed data ranges under a shared 128 KiB heap workspace budget.
The budget accounts for simultaneous old and new arrays during growth.
Depth and administrative-map constraints still apply. Historical
recovery keeps its separate fixed limits. Limits or allocation failures
return an incomplete audit, never permission to repair.

The large native samples also exposed a second NDC branch-pointer
encoding. With 512-byte blocks, older [SFScheck source](https://raw.githubusercontent.com/henrikstengaard/smartfilesystem-src/main/SFScheck/SFScheck.c)
uses the 32-byte-offset shift; the SmartFilesystem 1.279 fixture
instead has one low flag bit. Live Disk Vet requires an unambiguous
first-child match (address, checksum, start ID and span), then uses
that one encoding for the entire tree. It does not search for
replacement nodes. The offline host regression exercises both
encodings and rejects a deliberately ambiguous first child.

WinUAE on AmigaOS 3.2, MC68000 GUI build:
`c1799b5ffc6a107e0d6bd3620c63ca149a987ffa102fb7cdded857495c73f159`.
Both 64 MiB inputs above are now clean: 192/192 files/extents in 163
sector reads and 272/272 in 177. A derivative of the 272-file image
kept its original free count but marked live block 8100 free on
bitmap page 3 and unowned block 120123 allocated on page 31.
Both were reported; it finished incomplete and offered no Repair.
Derivative SHA-256:
`31d48be9d88c6c7b5d3750b3c3647655781884fb9827947cfba9c9c064c7c40b`.
SFS/0 balanced allocation, SFS/2 extent overlap and PFS/3 unknown
allocation controls reported the expected discrepancies.

A QA-only 24 KiB build
(`3cbb33413d962b1fc28198b26cfa14666b8498bf779af733facab25217af36cc`)
completed the 192-file scan, then reported exhausted workspace,
Audit incomplete and no Repair on the 272-file scan. This verifies
budget refusal without requiring an actual runtime allocator failure.
All tested source hashes stayed unchanged. No bitmap writes,
in-place repair or release publication was added.

## SFS bitmap correction preview (read-only)

For 512-byte SFS/0 and SFS/2, a completed live audit can describe
how many verified live blocks are marked free, how many bitmap pages
would need to change, and whether the recorded free count would need
adjusting. These are log lines only, not a sector plan or a Repair
action. If any allocated block lacks a verified owner, the preview is
withheld even when the recorded free count agrees with the bitmap.
No historical candidate is used. A clean bitmap or a counter-only
mismatch does not get a bitmap preview.

Host Release: 52/52, including both variants, keep/adjust count,
counter-only, unknown ownership with unchanged count, and overlap.
WinUAE on AmigaOS 3.2, five GUI cases, MC68000 SHA-256:
`d9373481e5ea80a3bc378694268ee9ad8cd7c1f7a2534d4be215ccc99d5ee912`.
On the 64 MiB image with 272 files, only blocks 8100 and 12100
were marked free in the two-page defect fixture. The preview
correctly showed two blocks on two bitmap pages and a change
from 111630 to 111628 free blocks with the recorded value kept.
It withheld the preview for balanced SFS/0 and SFS/2 conflicts,
and did not show it for a clean image or a pending SFS/2 transaction.
No Repair was offered and all input SHA-256 values stayed unchanged.

## SFS bitmap simulation and metadata re-audit

After an eligible preview, Disk Vet builds a temporary read overlay
of at most 16 bitmap pages plus the root object container if the
free-block counter needs adjusting. It never sets a used bit to free.
It recalculates checksums in memory and checks the exact original
bytes when a candidate sector is read again. It then repeats the
root, clean transaction, ownership and bitmap checks on the overlay.
A success line describes the simulation; the report still shows
the findings on the original. No file is written or Repair offered.

Host Release: 52/52, including both SFS variants, simulated source
changes, cancellation, and keeping or adjusting the recorded count.
WinUAE on AmigaOS 3.2, MC68000 GUI SHA-256:
`c4032cbf7f0484e7e97f525a66ad8adef4d209a069f3b4dc49b15399b5918575`.
Three 64 MiB SFS/2 GUI cases: two damaged bitmap pages passed the
second audit both with the recorded count kept and with it corrected
in memory (351 and 352 sector reads total, respectively). The balanced
unknown-owner control did not start a simulation. All input hashes
remained unchanged. The adjust-count fixture SHA-256:
`93b7630af113040ac47f5babdab51adc881c390f5b8b78c519ccc07fd4482651`.

## SFS bitmap repair in a new HDF

Disk Vet can now offer Repair for the simulated SFS/0 and SFS/2 fixes,
only for a new single-file RDB HDF with 512-byte blocks, within the
existing SFS audit and flat output limits. It retains the exact reviewed
sectors, reselects the same RDB layout and regenerates the plan after
confirmation and again before committing the copy. The staged file is
audited and compared in full with the original plus those patches.
No SFS bitmap write path to the original image, device or volume is
enabled. No bitmap bits are set to free; the counter changes only when
required, and unknown ownership or a pending transaction prevents repair.

Host Release: 52/52. For both SFS variants the planner was also checked for
exact sector preimages and healthy postimages, the correct RDB selection,
no plan on a clean or ambiguous image, cancellation and source mutation.

WinUAE on AmigaOS 3.2, MC68000 GUI SHA-256:
`ecea95148dc99544b798dbed6f30a02b5186b655e3eabb64cab176930230fcff`.
Tested through the Disk Vet, save and confirmation dialogs:

| Input | Changed absolute sectors | Result |
| --- | --- | --- |
| 8 MiB SFS/0, one live block marked free | 546 | Healthy reference match; clean rescan |
| 64 MiB SFS/2, two live blocks marked free, counter already correct | 548, 549 | Healthy reference match; clean rescan |
| 64 MiB SFS/2, two live blocks marked free, counter also wrong | 515, 548, 549 | Healthy reference match; clean rescan |
| SFS/2 unknown allocation or pending transaction | None | No Repair offered |
| Cancel at the confirmation | None | No destination or staging file created |

All three finished copies matched their healthy references byte for byte
with no staging file left over. All input hashes remained unchanged.
The output was not mounted in this test round. No AmigaOS 3.1 or real
hardware claim is made for this new write path.

### Follow-up: cold mounting and file reads

Each of the three repaired HDFs was duplicated, attached read-only and
mounted from its embedded RDB filesystem handler in a fresh WinUAE
process (68020, 8 MiB Fast RAM). The guest booted from a separate system
volume. Six mount-and-read runs passed: all three copies under AmigaOS
3.2 (dos.library 47.30), and all three under AmigaOS 3.1 (40.3).
`Info SFSTEST:` reported zero errors and the expected 15768 free blocks
(SFS/0) or 111628 (SFS/2).

SFS/0 Marker.bin (33000 bytes) matched its original payload:
`93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44`.
In both SFS/2 outputs, Tree/D11/Nested/F15.bin and
Tree/D00/Nested/X79.bin (35003 bytes each) matched the source data:
`307e0f12a5657bbfa620ebd3be034dfef4be156f0c3a19123ac9e84d98fe1891`.
The saved outputs and the read-only duplicates retained their hashes.
IDE worked on 3.2 and for the 3.1 SFS/0 test. The 3.1 IDE run with the
larger SFS/2 image did not reach Workbench; the same SFS/2 copies
passed on the UAE controller. This is readback coverage, not a test of
running the repair GUI on 3.1, and not hardware qualification.

### Follow-up: repair GUI and Stop on AmigaOS 3.1

WinUAE on AmigaOS 3.1 (dos.library 40.3; 68020, real-speed profile)
ran the same GUI build through the actual Disk Vet Repair action on
unmounted image files. The 8 MiB SFS/0 and 64 MiB SFS/2 keep-count
repairs passed a fresh Disk Vet audit and matched the healthy references
byte for byte. The unknown-owner SFS/2 control offered no Repair.

The separate SFS/2 adjust-count run exercised Stop while writing,
after 16384 of 67108864 bytes were observed in the staging file.
Disk Vet reported the stop; the staging directory and its contents were
removed, no final filename appeared, and the source and both prior
completed repairs retained their hashes. The successful 64 MiB repair
and verification exceeded the automation's initial four-minute wait on
this profile, but finished without intervention. This was not a timed
performance benchmark or a real-hardware test.

### Timed 64 MiB SFS/2 repair on 68020

One run, on the same real-speed 68020 / AmigaOS 3.1 WinUAE profile,
with the two-page keep-count fixture and unchanged 16 KiB batches.
A QA-only build sampled guest DateStamp (50 ticks/s) at the phase
boundaries after Write copy was confirmed. GUI binary SHA-256:
`116361132b5e96c37947949b6b6a44c50f8808bd044236bcbe07c7ff3f327716`.

| Phase | Ticks | Seconds |
| --- | ---: | ---: |
| Revalidate before staging | 134 | 2.68 |
| Write with flush and immediate readback per batch | 8473 | 169.46 |
| Audit staged image and revalidate source plan | 201 | 4.02 |
| Full staged-vs-source comparison, with reviewed patches | 6071 | 121.42 |
| Close and publish staged HDF | 3 | 0.06 |
| Total after confirmation | 14882 | 297.64 |

Host wall time from Repair click through dismissal was 308.34 s,
including the requesters. The final HDF matched the healthy reference
SHA-256 and its source hash remained unchanged. This measured phase
cost, not the contributions of I/O, memory comparison or drawing.
The two bulk phases together account for about 98% of the measured
time. The first A/B candidate is larger batches, with low-memory
fallback, unchanged per-batch readback, and unchanged full comparison.
No production logic was changed for this measurement.

### A/B: 16 versus 64 KiB repair I/O batches

Same 64 MiB keep-count SFS/2 fixture and real-speed 68020 / AmigaOS
3.1 WinUAE profile. One run per size with the same timing boundaries.
The test-only 64 KiB build changed just this SFS bitmap-copy batch size;
flush and immediate readback per batch, full comparison, patch checks,
and staged output semantics were retained. Native QA SHA-256:
`5f5a3ce67088de8eff587023cbe89a72bfe630a8959cf1ae09aa3e1d672d476d`.

| Phase | 16 KiB | 64 KiB |
| --- | ---: | ---: |
| Revalidate before staging | 2.68 s | 2.66 s |
| Write with immediate readback | 169.46 s | 152.72 s |
| Audit and revalidate plan | 4.02 s | 3.96 s |
| Full staged-vs-source comparison | 121.42 s | 109.62 s |
| Finalize | 0.06 s | 0.02 s |
| Total after confirmation | 297.64 s | 268.98 s |

The 28.66 s improvement (9.6%) is specific to this comparison.
Both final HDFs matched the healthy reference byte for byte and the
source hash was unchanged. In a separate adjust-count run, Stop
was pressed after observing the first 65536 written bytes. It removed
the staging directory without publishing a final file or changing
the source or earlier repairs. The three transfer buffers increase
from 48 to 192 KiB in total; low-memory fallback was not part of this
experimental build. Production keeps its existing 16 KiB behavior.

### Adaptive batch sizing for SFS bitmap repair copies

The production implementation now prefers 64 KiB once the plan has been
revalidated and before staging starts. It estimates Fast RAM for all three
buffers (192 KiB), adds 2 KiB for overhead, and leaves 384 KiB for the
audit and UI. It also checks that a 66 KiB contiguous block is available.
If the estimate or an actual buffer allocation fails, the operation
silently uses 16 KiB instead. Output/handler errors are not retried as
memory failures. The log shows `Repair copy batch size: 64 KiB.` or
`Repair copy batch size: 16 KiB.`. Other repair types are unchanged.

- Host: 52/52 PASS, including a simulated staging-writer buffer
  allocation failure before any staging is created, successful retry
  with 16 KiB, and no retry classification for target errors.
- MC68000 AmigaOS build passed. WinUAE AmigaOS 3.1 / 68020 selected
  64 KiB with 8 MiB Fast RAM and 16 KiB with no Fast RAM. On both,
  Disk Vet repaired the same 8 MiB SFS/0 bitmap fixture into a new HDF.
  Both logs recorded the selected size. Each new copy matched the
  healthy reference (SHA-256
  `d9be79ec3d5289b67d079f058eae53bededee2cc2aaef2e2f3a409d48e947cbf`),
  reopened with no repair offered, and left the input untouched.
  No timing comparison was made in these runs.

### AmigaOS 3.2 regression after adaptive batching

WinUAE, AmigaOS 3.2 (dos.library 47.30), 68030, 8 MiB Fast RAM;
candidate 9ad1b1c. Four new image copies matched their healthy
references byte for byte and passed a Disk Vet re-scan: DOS/5 cache,
SFS/2 terminal root, SFS/0 allocation bitmap (log confirmed 64 KiB),
and PFS/3 free-count repair in a multi-partition image. The FFS
partition in the mixed image also passed a separate read-only audit.

No repair was offered for the wrong-owner DOS/5 cache, two bad SFS/2
roots, unconfirmed PFS/3 ownership or conflicting SFS allocation evidence.
The old synthetic SFS/0 fixture passed only the bounded header checks
before ownership verification was extended; the current result is
incomplete with no Repair option. A driver-formatted clean SFS/0 image
passed the ownership audit.

Cancel left no working or final file. Stop removed staging after
5,701,632 bytes had been observed in a 64 MiB SFS/2 repair copy and did
not produce a final file. All 15 input hashes rechecked unchanged.
This was image-based regression only, not a physical-media or in-place
write test.

### Direct SFS and PFS/3 audit sources

The read-only Disk Vet auditor now accepts supported SFS/0, SFS/2 and
PFS/3 geometry through Physical device (whole RDB), Partition (selected
RDB extent) and Logical device (verifiable AmigaDOS device). The reader
retains absolute partition offsets for SFS root validation and rejects
reads outside the guarded extent. SFS/PFS repair and SFS historical
export remain image-only; no native write path was enabled.

Host: 52/52 PASS including direct-volume read fences, cancellation,
unsupported geometry and whole-device PFS/3. MC68000 build passed.
WinUAE 3.2, 68030, 8 MiB Fast RAM, three driver-formatted read-only
RDB HDF fixtures. All nine audits completed without findings:

| Filesystem | Controller | Whole disk sectors read | Partition | Logical |
| --- | --- | ---: | ---: | ---: |
| SFS/0 | IDE scsi.device unit 0 | 25 | 22 | 22 |
| SFS/2 | uaehf.device unit 2 | 25 | 22 | 22 |
| PFS/3 | uaehf.device unit 2 | 30 | 27 | 27 |

The PFS/3 fixture used a compact index and AmigaDOS mount via PFS3AIO.
Both SFS variants corroborated one file and its extent. PFS/3 checked
both bitmap pages and all 48 allocated data blocks had confirmed owners.
All three HDF SHA-256 values matched the reference files after the runs.
These are device-path tests in emulation, not physical-media tests.
