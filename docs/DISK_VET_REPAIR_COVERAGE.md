# Disk Vet: repair coverage and development tests

This distinguishes implemented source/method combinations from
end-to-end test evidence. A supported combination does not guarantee
that any particular damaged filesystem can be repaired.

## Source and method

| Source selected in Dolly | OFS/FFS | SFS/0 and SFS/2 | PFS/3 |
| --- | --- | --- | --- |
| File | New image; no in-place write | New RDB HDF; no in-place write | New RDB HDF; no in-place write |
| Whole device | New image; in-place on approved offline RDB disk | Same | Same |
| Partition | New image; in-place on exact RDB partition of approved offline disk | Whole-disk HDF; in-place on exact partition of approved offline RDB disk | Same |
| Logical device | New image when device geometry and isolation are confirmed; no in-place write | Whole-disk HDF for matching RDB volume; no in-place write | Same |

- A new HDF for an RDB volume contains the whole backing disk. A plain
  OFS/FFS direct volume with two reserved blocks can instead become a
  raw volume image. A logical device without a matching, usable RDB
  does not qualify for an SFS/PFS repair copy. The copy needs a separate
  device or enough RAM. It does not overwrite the source or an existing file.
- In-place means the supported fixed offline ROM `scsi.device` path
  with 512-byte sectors and a conventional verified RDB. Any DOS
  registration on that unit prevents in-place writes. A logical
  source remains copy-only; to write to the original, make it offline
  and select it as a physical disk or RDB partition. No direct in-place
  edit of HDFs or stand-alone ADFs is implemented in Disk Vet.
- Image repair: OFS/FFS and SFS under 2 GiB; PFS/3 up to 8 GiB with
  suitable file-handler support. In-place: the offline device backend
  requires capacity below 4 GiB; the SFS planner additionally retains
  its under-2-GiB disk limit.

## Repair types

| Filesystem | Repairable conditions in the current implementation |
| --- | --- |
| OFS/FFS DOS/0–7 | Isolated root checksum, only when the proposed repair passes the supported metadata checks. Bitmap for DOS/0–7; DOS/2, /4 and /6 also support offline bitmap repair with DVM3 undo (host-tested). Additional DOS/4 and /5 cache rebuild and DOS/6 and /7 external-comment detachment in a new image or on a supported offline RDB device, under their specific validation rules. |
| SFS/0 v3 and SFS/2 v4 | One reconstructible root, or verified allocation bitmap marking confirmed owners as used (and correcting the count when needed). Two endpoint checksums in a new HDF or on a supported offline RDB device, when both bodies survive and agree on geometry and live metadata. No freeing unknown allocations or rebuilding erased or contradictory roots from candidate data. |
| PFS/3 with a PFS/1 on-disk root | Verified free-data counter correction and confirmed-owner bitmap repair. An isolated bad sequence on a still-rooted bitmap index can be corrected in a new RDB HDF or on a verified offline RDB disk/partition. Missing, detached or ambiguous indexes are diagnostic-only; PFS/2 is not covered. |

Single-sector undo can remain in RAM until the Disk Vet window closes.
Multi-sector writes require a verified persistent journal. DVM3 is
used for SFS, PFS and the extended DOS/2, /4 and /6 bitmap repair; existing FFS backup formats remain supported.
Unknown/torn sectors and wrong disk or geometry refuse restore.

## Verified on disposable images

Host: 52/52 PASS including DVM3 apply, re-derived undo, interruptions,
fabricated journal patches, non-idle and torn-sector refusals.
MC68000 build passed.

WinUAE on AmigaOS 3.2, 68030, ROM IDE and UAE-backed test disks:

| Scenario | Verified result |
| --- | --- |
| SFS/0 bad first root, whole unit | New HDF matched healthy reference byte for byte. Offline write passed re-audit; session undo restored the original bytes exactly after emulator exit. |
| SFS/2 bitmap and count, direct partition | Copy contained the whole backing HDF and matched the healthy reference; source stayed unchanged. Offline write changed the three reviewed sectors; new HDF was byte-exact. DVM3 restored the original after a cold start. |
| PFS/3 counter, whole offline unit | In-place correction re-audited clean and was byte-exact against the healthy reference after exit. |
| PFS/3 counter, registered logical device | No in-place option. Cancel before whole-disk isolation left the source unchanged. Verified output HDF matched the healthy reference. The damaged source was registered but not successfully mounted by PFS3AIO. |
| DOS/5 bitmap, offline direct partition | New HDF and offline write both matched the healthy reference. Existing FFS journal path passed. |

The last PFS/3 logical run used the build with scoped preview and
whole-disk isolation confirmation. The other cases used the preceding
build with the same write/rollback code, before that preview change.

## AmigaOS 3.1 regression and mounted-source safeguards

Candidate 5b07ae7 executable (SHA-256
`0fe2bc9d23f731786304eebfc92ab5fdd8d893bcb0005aca54e42a4545de179c`),
WinUAE on AmigaOS 3.1 (dos.library V40) and 3.2 (V47), test disks only.

| Scenario | Verified result |
| --- | --- |
| 3.1 File repair to a new image | DOS/5 cache, SFS/0 first root, SFS/2 bitmap and count, PFS/3 count: four byte-exact results, four clean re-audits, no input changes. |
| 3.1 in-place, whole offline ROM device | DOS/5 bitmap, SFS/0 first root, SFS/2 bitmap and count, and PFS/3 count passed re-audit. DOS/5, SFS/2 and PFS/3 matched their healthy references after exit. SFS/0 session undo restored the exact damaged input after exit. SFS/2 used a persistent DVM3 journal. |
| 3.2 mounted logical SFS/0 | After audit the source remained mounted. During the copy destination requester it was inhibited and the source path could not be chosen. No staging/output was created; the original returned to AmigaDOS, and its marker file was readable. A retry to RAM produced a byte-exact HDF. Input hash unchanged. |
| 3.2 mounted logical SFS/2 | Completed 64 MiB HDF with the 64 KiB batch matched the reference. On retry, Stop after a 9,306-block increase in RAM-disk allocation left no staged or final file, released the mount inhibit, and left the input hash unchanged. |

The initial tight SFS/0 IDE fixture on 3.1 was refused because the
reported device capacity did not cover the RDB partition. The retest
used a disposable HDF with extra trailing space (no RDB or volume
geometry changes). Padded SFS/PFS fixtures were compared against
identically padded references. No physical media or AmigaOS 2.x
runtime tests were run. These are representative cases, not a claim
that every filesystem variant, controller, and source permutation
was exercised. Unsupported repair forms and in-place source limits
remain as listed above.

## Development: PFS/3 data bitmap repair

Disk Vet can clear free bits for blocks with confirmed live file owners
and reconcile the free-data counter, either in a fresh flat RDB image
copy or on a supported offline RDB device/partition. It never frees a
block, rewrites an allocation index or edits a file. The existing
counter-only repair remains independent. The bitmap repair needs a matching PFS plugin
(revision 7). The Alpha 9 PFS plugin can still audit and plan counter-only
repairs but cannot produce the bitmap proposal.

The proposal requires a complete reserved and live data ownership audit,
stable bitmap and root preimages, and a clean strict audit of the proposed
overlay. It refuses overlapping claims, unknown allocations, unreadable
or missing bitmap pages, postponed operations, unsupported layouts and
more than 32 changed metadata sectors. Source and staged copy are
compared with only the reviewed sector changes allowed before publication
of the copy. Original and otherwise unaffected partitions are preserved.

Host tests cover compact and super indexes, a two-page change, optional
counter adjustment, wrong extent, cancellation, changed root, refusal
with unknown allocated blocks, and leaving a neighboring partition
untouched. A native-format PFS/3 test image repaired on the host matched
its healthy reference byte for byte.

WinUAE / AmigaOS 3.2 (DOS 47.30), development build e14071d: Disk Vet
repaired that compact-index PFS/3 fixture from the GUI into a new HDF.
The complete output SHA-256 matched the healthy reference
(`96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20`);
the source SHA-256 was unchanged. After a cold restart, PFS3AIO mounted
the repaired copy read-only. The 24,576-byte Ref/Ref.bin matched the
original file byte for byte. The neighboring-partition test was performed
on the host, not in this emulator mount case. No AmigaOS 3.1 or physical
Amiga execution of this change is claimed.

## First DOS/2 (international OFS) bitmap copy qualification

The copy workflow now supports 512-byte DOS/2 volumes with inline bitmap
pages. The plan verifies directory ownership and international name hash
buckets as well as OFS data headers, owner, sequence, checksum and linked
data chain. The bitmap marks confirmed live blocks allocated without
freeing blocks that have no verified owner. The staged copy is re-audited
and compared with the source, allowing only reviewed sector changes.
This earlier build did not yet support DOS/2 bitmap journals or in-place writes. The pre-existing root checksum path is unchanged.

Host coverage: valid non-ASCII hash, wrong hash bucket, broken OFS owner,
sequence, chain and checksum, invalid bitmap flag, preserved unknown
allocation and unchanged sectors before and after the volume. The repair
fixture used for native tests is adapted from a known-good, Amiga-formatted
DOS/0 volume: its type and one file name/hash bucket were changed to DOS/2.

WinUAE / AmigaOS 3.2 (DOS 47.30), development build 6e010c7:
cancelling the Warning produced no output; accepting repaired one bitmap
sector, marking one owned block used and freeing zero blocks. The full
output SHA-256 matched the healthy reference
(`f449831a371f351c8ee7a8ee1c1e25b7656409af92f9f1f6317cffc4c2fba4b8`);
the source SHA-256 was unchanged. After a cold restart the new image was
mounted read-only, and the 9,999-byte file was read and verified using its
original name and by looking up its uppercase accented character.
Host regression suite passed 54/54; the MC68000 GUI and OFS/FFS plugin
built successfully. No physical Amiga or AmigaOS 3.1 runtime test here.

## First DOS/4 (OFS directory cache) bitmap copy qualification

The copy-only DOS/4 path additionally verifies the rooted directory cache
chains and records, including agreement with the directory entries about
type, name, size, protection, date and comment. It checks the international
hash buckets and OFS data headers, owner, checksum, sequence and links.
It can mark a confirmed directory-cache or file-data block as used; it
did not yet rebuild a damaged cache or offer in-place writes. Unknown blocks were not freed. As with DOS/2, existing root-checksum repair is independent.

Host tests preserved an unclassified allocation and all sectors outside
the volume, refused an offline bitmap journal, and withheld the copy on
a wrong owner, loop, stale cache date/protection/comment, bad checksum or
omitted record. The full host suite passed 54/54.

WinUAE / AmigaOS 3.2, build a38f34b: using an Amiga-formatted DOS/4 image
with a multi-block directory cache, Disk Vet corrected two allocation
bits in one sector (cache block 947 and OFS data block 953). The whole
copy matched the healthy reference SHA-256
`caeddbb8b38d5094f6e9427945e5df4081bdfd11eea7527c7bde57c99658130b`.
After a cold restart, read-only mounting and reading the complete
83,583-byte Flock/Nested/Longish-name (including both file extension
blocks) matched the original payload. A separately damaged cache
date with a valid cache-sector checksum blocked the repair in the GUI.
Both input image hashes were unchanged. No physical Amiga or 3.1 runtime
coverage is claimed for this stage.


## First DOS/6 (OFS long names) bitmap copy qualification

Before proposing a copy, Disk Vet walks the live directory tree, checks
international hash buckets for names up to 107 bytes, validates inline
and external comments, and checks OFS data headers, ownership, sequence,
checksums and forward links. It marks only confirmed live blocks used,
preserves unknown allocations, and synchronizes the LNFS root allocation
count when a bitmap is repaired. This earlier build did not detach damaged comments or create an offline bitmap journal.

The MC68000 GUI and FFS plugin built and 54/54 host tests passed. Host
regression includes a wrong hash bucket, broken OFS chain, aliased or
invalid external comment, conflicting inline comment, unclassified
allocation and unchanged sectors outside the volume.

In WinUAE / AmigaOS 3.2, the GUI corrected an OFS data block and an
external comment block plus the root used-block count. The new image
matched the reference SHA-256
`582f84684aa5d0cb3bb0ef845cd3b811415d7b47f0a5b0208c7a411b92f08bcb`.
The original image was unchanged. With a wrong external comment owner
and a valid sector checksum, Disk Vet logged the issue and withheld
the repair option.

Readback was repeated with a file created by FastFileSystem 47.4 on
AmigaOS 3.2, with a 106-byte on-disk name and a 63-byte external comment.
The older ADF fixture's 107-byte path could not be opened even from the
unmodified floppy in this environment, so that fixture was used only for
image comparison, not as evidence of path lookup. With the native file,
Disk Vet corrected two allocation bits in the bitmap. Relative to the
untouched reference, the only differences were the stale root count
(182 to 1696, the total allocated bits in the repaired bitmap) and its
checksum. The source was unchanged. After a cold read-only mount,
AmigaOS listed the original long name and comment, and a complete
9,860-byte read matched the original SHA-256
`bcac9c319404725850d5a93547f35f7dbabaf45174c7df0d75a10090f815b6d7`.
Disk Vet re-audited a separate copy of the output without findings.
No physical Amiga or AmigaOS 3.1 runtime test was run for DOS/6.

## Combined development regression: AmigaOS 3.1 and 3.2

WinUAE on dos.library 40.3 and 47.30 ran the same MC68000 GUI
and modules from the rootless export build (code commit `1d624e1`).
GUI SHA-256:
`08f7f2da507c2e8cdca17cf049bafdfab01429c9ea454de53f33e62a007a5542`.
Disk Vet worked on offline HDFs in File mode. This matrix does not
qualify in-place writes or physical devices.

| Case | Outcome on both AmigaOS versions |
| --- | --- |
| OFS DOS/2, DOS/4, DOS/6 bitmap | Three new HDFs matched their healthy references. |
| Compact PFS/3 bitmap | The new HDF matched the healthy reference. |
| SFS/0 and SFS/2 with both roots zeroed | The 33,000-byte file exported as `.unverified` in each case and matched the original. |
| SFS/2 linked data marked free | No Repair or Export option. |
| OFS DOS/4 stale cache and DOS/6 incorrect comment owner | Neither case offered repair. |
| SFS/2 after partial overwrite, with the old extent records present | Only the untouched historical file was selectable. It exported as `.unverified` and matched all 32,768 original bytes. |

The full output SHA-256 matched across the two OS versions for each
image or exported payload. Source SHA-256 values were unchanged.
No runtime tests on AmigaOS 2.x or physical Amiga hardware.

For an offline in-place bitmap repair, DVM3 stores the exact verified
512-byte preimages and postimages (up to 26 sectors, versus 32 for a
repair copy). A single changed sector allows session-only undo; multiple
sectors require a verified persistent journal on a separate durable
volume. Disk Vet independently re-derives the exact authorized offsets
and bytes from the normalized preimage for apply and undo. It writes the
bitmap before the root counter, if it changes, and rolls back in reverse.
Wrong endpoints/maps, a raised free bit, a forged patch, unrelated disk
changes, a mounted/registered unit, and torn sectors are not accepted as
safe writes. Host tests exercise compact and super indexes, a neighboring
partition, simulated interruptions during apply/undo, and forged data
sector changes. The integrated WinUAE verification is below; no physical Amiga test was run.

An absent or damaged PFS index is not repaired by this path. An orphaned
bitmap page or anode/index block with a matching type and sequence is not
evidence of membership in the active metadata generation. Repair would
need a uniquely verifiable current linkage from the root, full ownership
reconciliation, and a clean independent overlay audit; otherwise Disk
Vet reports incomplete coverage rather than synthesizing a tree.

PFS index test cases cover a missing root link, a root link into a
free reserved slot, and a wrong linked sequence, while a higher-stamped
historical index remains readable. Neither the copy planner nor the
in-place journal accepts these cases. As PFS copy-on-write can leave
old blocks behind, a higher datestamp must not be used by itself to
pick a replacement. The sequence-only repair described below does not reconstruct a missing index.

The in-place transaction was also tested on the host against a genuine
compact PFS3AIO fixture. One case changed only the bitmap sector (LBA
548); the other changed that sector and then the root counter (LBA
514). Both passed a clean re-audit and matched the healthy reference
byte for byte. Restoring each saved DVM3 journal in a separate process
restored the corresponding damaged image byte for byte.

Extended deleted-directory regression: if the strict audit stops at
a live block marked free, metadata it did not reach (such as the two
PFS3AIO deleted-directory blocks) is reported under partial reserved
ownership. The separate repair proof continues through those links
without accepting unverified ownership. It proposes a correction only
when the deleted-directory ownership checks also pass.


## Integrated backlog candidate

Host regression: 54/54 at `84a59db`. On disposable native-format
fixtures, offline DOS/2, DOS/4 and DOS/6 bitmap apply matched the
healthy references in full and DVM3 undo restored the damaged originals.
The journal preserves unknown allocations. Failed preconditions,
unrelated changes and torn writes are refused.

DOS/4 cache rebuild in a new image repacks directory-derived records
into existing owned cache blocks without touching file data or freeing
space. DOS/6 may detach a damaged external comment in a new image:
the damaged comment is lost from the file's metadata, but the old
block remains allocated and its contents are left intact.

SFS/0 v3 and SFS/2 v4 may repair both endpoint checksums in a new image
only when both bodies survive, agree on geometry and links, and a full
independent audit of the proposed image is clean. This is not a
reconstruction of fully erased or contradictory root blocks. Without
sufficient evidence, Disk Vet reports candidates and may offer a
separate unverified file export, not a filesystem write.

WinUAE on AmigaOS 3.1 and 3.2, integrated build `d1a0b93`: four copy workflows
(DOS/4 cache, DOS/6 external comment, and both SFS endpoint checksums
on SFS/0 and SFS/2) matched their independent expected images byte
for byte on each OS. All four sources were unchanged.

A genuine PFS3AIO 19.2 5 GiB super-index image with one live block
incorrectly marked free was repaired on AmigaOS 3.1. The source
was unchanged and the complete output SHA-256 matched the healthy
reference: `bb000703def34d7ba47202487eabf92a6d7049241bd616a4743c6e3c6a3ad7b6`.
On a fresh AmigaOS 3.2 boot, mounting a disposable duplicate with PFS3AIO
and reading the 24,576-byte Reference/Ref.bin matched the original
payload. The duplicate was writable because the driver attempts a write
on mount; the verified result and source were not exposed to writes.

On AmigaOS 3.2, a separate compact PFS/3 device fixture passed offline
apply and persistent DVM3 undo after an emulator restart. The applied
image differed from the damaged input only at LBAs 514 and 548, matched
the healthy reference including trailing space, and undo restored the
full damaged image exactly.

AmigaOS 3.2 also passed DOS/6 offline bitmap apply and DVM3 undo after
a restart. The partition was relocated beyond the 256-sector legacy
write guard for this test without modifying its filesystem; the
unrelocated short-prefix image only offered a repair copy. The full
offline output matched the independently relocated reference. Undo
restored the full damaged fixture including trailing space.

## Development: PFS/3 rooted bitmap index sequence

Repair to a new flat RDB HDF or on a verified offline RDB disk/partition can correct the incorrect
sequence of an allocated bitmap index (MI) still referenced by the
active root. The bitmap-page sequences, geometry, and complete active
allocation/ownership audit must corroborate it; plausible alternatives
and other faults are refused. Only the sequence field in one sector is
changed. The source is revalidated, and a strict audit and whole-image
comparison must pass before publishing the local copy. No index pointers
change. The native action re-derives the exact same plan before apply and
undo, changes only the sequence field (bytes 8–11) in one sector, and
verifies the entire offline disk. It offers a DVM3 journal on separate
persistent storage or session-only undo; restart undo requires the file.
It requires PFS plugin revision 8 for the new repair request.

Host (54/54) includes compact and super layouts, wrong or missing
child links, competing allocated metadata, changing reads and Stop.
MC68000 Release build passed. WinUAE / AmigaOS 3.1 and 3.2, code
`389fca9`: the genuine compact PFS3AIO fixture had sequence 1 in the
single index slot (sector 550); both repaired copies matched the healthy
reference SHA-256 `96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20`.
Cancel produced no output; misstating a child-page sequence as well
withheld the repair. The source hashes were unchanged. The offline extension passed 55/55 host tests: compact and
super-index fixtures, including an untouched neighboring FFS partition,
verified application, session-only and persistent undo, interrupted
writes, and refusal of a plausible but unanchored journal patch.
MC68000 Release passed. In WinUAE on AmigaOS 3.1 and 3.2, the stock
compact fixture repaired at LBA 550 and matched complete healthy
references, then restored exactly from a 1,536-byte journal after
a cold restart. The 3.1 test HDF had trailing zero padding to accommodate
the emulated IDE capacity. On 3.2, Cancel and contradictory bitmap-page
sequencing both left the complete HDF unchanged. No native super-index
or physical hardware tests were run.

## Unified regression of the production rescue QA build

Host release build from the exact `5552100` source: **55/55** tests.
Every binary, plugin and fixture in that QA kit matched its SHA-256
manifest. WinUAE AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30) used
the same MC68000 GUI at 640×256 (SHA-256
`bf2cf0102f17744d1a9d06b30bf146d17af306f2b882edb0c12b60c6287a1826`).

| Check | Result on each AmigaOS version |
| --- | --- |
| DOS/4 cache, DOS/6 external comment, SFS/0 and SFS/2 dual-root checksums, PFS/3 rooted index sequence | Five new HDFs matched their intended complete references byte for byte. |
| PFS/3 wrong index and child sequence; PFS/3 missing index link; SFS/2 rootless allocation conflict | Read-only diagnostics; no recovery write was offered. |
| SFS/2 linked file rescue with both roots erased | The fresh DOS/1 HDF matched the previously cold-mounted rescue reference. |

**18/18** across both WinUAE versions. All nine sources were unchanged.
This matrix covers file-based GUI operations. See [production rescue
qualification](DISK_VET_SFS_RECOVER_TO_HDF.md) for positive SFS/0 export,
independent cold mounts, collision/readback and aborted-output checks.

The host also ran the exact production read-only planners against 13
actual-format fixture images. Five repair images matched their references.
The compact PFS/3 bitmap copy changed only LBAs 548 and 514 and passed a
full re-audit. The PFS/3 missing-link, both-allocated and stale-only
fixtures and the index-plus-child corruption all refused repair, as did
attempted checksum repair of fully erased SFS roots. The host catalog,
guarded export, new DOS/1 serializer and target audit regenerated both
native rescue images byte for byte (SHA-256
`33c3faf345ae60910d613cda8f3fefe9e8cddcf619231f2358bfed93ae139f1f`);
the conflicting source had no candidate and produced no file. All 13
fixture hashes were unchanged.

For the compact PFS/3 image, host DVM3 apply on a disposable memory copy
matched the clean standalone copy across the entire image. A fresh reader
and freshly decoded 3,072-byte journal undid it byte for byte. Missing
journal approval, an active source and unrelated media changes were
refused without writes. The host suite separately tested interrupted
writes, corrupt and fabricated journals, and recovery of allowed partial
apply states. These host checks do not substitute for an emulator restart.

On AmigaOS 3.2, the unified build additionally applied an offline DOS/6
bitmap repair through the GUI. The full 9,510,912-byte padded RDB work
copy matched the repaired reference (SHA-256
`36cc0e160a63d76e653a2c30be63eac1615bdc25923f4ffed18fef63cb60e9e9`).
A persistent 3,072-byte DVM3 journal was saved to a separate volume. After
a cold restart, loading that journal for the same emulated
`scsi.device` unit 0 restored the complete original bytes (SHA-256
`2f8c70de2c930117eb15b17a2d3fe1d2565509e08036df502ea639bb49a6f00d`).
This case used an offline disposable WinUAE unit, not a physical disk.
No AmigaOS 2.x or real Amiga hardware tests were performed; nothing was
published.

## DOS/4 and DOS/6 offline metadata repair

Disk Vet can use the existing DVM2 transaction for DOS/4 directory-cache
rebuild and DOS/6 damaged external-comment detachment on supported offline
RDB devices. As with DOS/5 and DOS/7, it recomputes the exact repair from
the preimage before writing or restoring. It does not free the detached
comment block, change file data or mount the source. When exactly one
sector changes, undo can remain in RAM; multi-sector repairs still need a
verified journal on another durable volume.

Host tests exercised both formats with and without a persistent journal,
a fresh journal decode for rollback, interrupted writes at each of the
three durable write steps, rejection of torn sectors, and a refusal on
an unrelated change outside the selected partition. Successful apply and
undo matched the expected full disk, including the unchanged partition
prefix and trailing space. Host suite 55/55; MC68000 build passed.

WinUAE on AmigaOS 3.2 (dos.library 47.30), using disposable full RDB
images as offline ROM-IDE unit 0, exercised the new native actions. The
DOS/4 cache repair changed only two intended sectors; the DOS/6 comment
repair changed only the intended file-header sector and retained the
old comment block. Both entire repaired images matched independent
reference copies (SHA-256 EC8E9C99… and F725B79B…). A cold restart and
DVM2 restore (4,096 and 2,560 bytes respectively, on a separate guest
volume) restored the original images in full (9DF1925F… and 1E2DF4F4…).
The preserved source images remained unchanged. This test did not cover
AmigaOS 3.1, AmigaOS 2.x or physical hardware.

## SFS/0 and SFS/2: both root checksums offline

The offline action reuses the full validator from the image-copy path.
It changes only the two checksum words, and only when both root bodies
agree and the proposed filesystem passes a clean live-metadata audit.
It does not recover erased root bodies or elect a winner between
conflicting copies. A verified persistent DVM3 journal on another
volume is required; the backup root is written first, then the primary.
Restore re-derives the exact plan from the journal preimage, works in
reverse order, and refuses torn or unknown bytes.

Host suite: 55/55, including both variants, full-image equality after
repair and undo, interrupted application or restore after each sector,
no-journal and non-idle refusals, and rejection of conflicting roots.
MC68000 Release build passed.

WinUAE on AmigaOS 3.2 (dos.library 47.30), using separately preserved
8 MiB RDB sources and disposable offline ROM-IDE unit 0 copies: the
repaired SFS/0 and SFS/2 images matched independent expected images
(SHA-256 A3790645… and E58E9F72…). Only sectors 512 and 16383 changed
on each; each 3072-byte journal restored the entire damaged preimage
after an emulator restart (96067042… and 4CE0C804…). Preserved sources
were unchanged. This native action was not run on AmigaOS 3.1, AmigaOS
2.x or real hardware.

## Final offline-transaction regression on one build

All ten repair/restore cycles used the same `c5dabcf` MC68000 GUI
(SHA-256 `4f84181782eee39acaf636cbc586fed04ddaa43543a02db9218be8ad15171b1f`)
and the same verified plugin binaries. Each cycle used an isolated
WinUAE RDB disk as `scsi.device` unit 0 and a journal on a different
guest volume. The complete repaired image matched its reference, and
loading the journal after restarting WinUAE restored the complete
original image. The fixture and binary manifest still matched after all
runs; OS 3.1 reference copies were padded where necessary for emulated
IDE capacity.

| Disk Vet offline action | Persistent journal | WinUAE / AmigaOS 3.1 | WinUAE / AmigaOS 3.2 |
| --- | --- | --- | --- |
| DOS/4 directory cache rebuild | DVM2 / 4,096 B | Pass | Pass |
| DOS/6 damaged external comment detachment | DVM2 / 2,560 B | Pass | Pass |
| SFS/0 two root checksums | DVM3 / 3,072 B | Pass | Pass |
| SFS/2 two root checksums | DVM3 / 3,072 B | Pass | Pass |
| PFS/3 bitmap and free-count repair with a neighboring partition | DVM3 / 3,072 B | Pass | Pass |

The PFS/3 fixture had two real filesystem partitions. On both OS versions
only LBAs 514 and 548 of the selected first partition differed from the
original after repair; the entire second partition was unchanged. On 3.2,
Stop during repair preflight produced neither a write nor a journal.
The host suite also passed 55/55, including simulated interrupted writes;
a separate host run against this two-partition fixture verified clean
apply, fresh journal decode and exact rollback. No physical hardware
or AmigaOS 2.x was tested, and no release was published.

## Classic HFS: binding repair to the selected FileDisk review

Disk Vet now records the exact preimage, proposed bytes, sector positions
and unchanged guards for each available FileDisk repair. Before starting
either an in-place write or an export, it re-derives and compares the
repair. A second fault of the same kind at another sector or with
different bytes now requires a fresh Disk Vet scan. If the projection
cannot be captured, the repair is not offered. A projected copy is
tracked separately from a native write plan; the two-sector HFTX thread
repair retains its existing durable-journal flow.
