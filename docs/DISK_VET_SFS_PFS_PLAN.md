# Disk Vet: SFS and PFS first aid

This is a plan for the development branch after the unpublished Alpha 8
candidate. It does not add audit or repair support to the executable.

## Baseline

- Alpha 8 Disk Vet audits OFS/FFS DOS/0–7. Repairs cover selected OFS/FFS
  metadata, not arbitrary directory damage or cross-linked files.
- Smart Copy and Clone/resize already use the SFS/PFS parsers in
  [dolly_allocation_probe.c](../src/dolly_allocation_probe.c).
  Their existing checks can be reused, but are not a full filesystem
  audit and may bail out at the first discrepancy. Disk Vet needs to
  collect findings without confusing partial coverage with a clean result.
- The [plugin ABI](PLUGIN_API.md) does not currently have Disk Vet
  operations. Keep geometry, source isolation, confirmations, staged
  output and verification in the host. A future plugin can supply a
  bounded, read-only audit and a repair plan; it should not write directly.

## SFS/0 v3 and SFS/2 v4 first

1. Add read-only findings for the two roots, exact RDB geometry, pending
   transactions, root object and bitmap. Report unreadable, invalid,
   unsupported and inconclusive separately. Use SFS/0 and SFS/2
   handler-produced fixtures (512-byte sectors; initially 512-byte
   filesystem blocks). A mismatch is not itself proof of which root is right.
2. First repair candidate: reconstruct one readable but damaged root
   from the other, only if the surviving root's identity, version,
   positions and referenced metadata agree with independently verified
   data and the transaction marker is known clean. Set the destination
   block's identity and format-specific checksum rather than blindly
   copying the source block. Verify both roots and the staged volume.
   Refuse conflicting plausible roots, a pending/unknown transaction,
   unreadable source sectors, or unverified metadata. Do not clear the
   transaction marker or replay the journal.
3. Save only to a new image. On disposable images verify source SHA-256,
   exact changed sectors and unchanged RDB/other partitions, then
   cold-mount the repaired output with the matching handler and compare
   file contents. Test both damaged root positions, and refusal with both
   roots bad or plausible but inconsistent, geometry mismatch, pending
   transaction and cancellation. Qualify 1024/2048/4096-byte blocks
   separately before widening the write scope.

## PFS/3 next

1. Audit the root and root extension, compact and super-index paths,
   both allocation maps, reserved blocks, directory/anode references,
   deleted entries and postponed operations. Start with the supported
   PFS/3 volume whose on-disk root is PFS/1 and whose device/filesystem
   blocks are 512 bytes. Keep PFS/2 on-disk format separate.
2. First possible repair: correct a single free-space counter on a new
   image only when allocation maps, independently checked live and
   reserved ownership, and deleted-file metadata agree. A disagreement
   with a counter alone does not establish that the map is correct.
   Refuse missing/ambiguous ownership and pending operations. Do not
   free blocks as a side effect. Do not use resize to repair a damaged
   source or treat counters, directory trees and anodes as interchangeable.
3. Rebuilding damaged maps, repairing anodes/directories, replaying
   transactions and writing in place remain separate work. When evidence
   does not establish a safe repair, report it and keep recovery to a
   different volume separate from metadata repair.

References: [PFS3AIO on-disk structures](https://github.com/tonioni/pfs3aio/blob/master/pfs3disk.h)
and [AmiPart SFS resize implementation](https://github.com/ChuckyGang/AmiPart/blob/0f77f10d206415fdc5602d48a83ce412ab84322d/src/sfsresize.c)
are independent implementation references, not evidence that Dolly's
proposed repairs have been implemented or qualified.

### PFS/3 Disk Vet baseline checklist

The existing Smart Copy / resize parser is a useful reference, not a
Disk Vet report. It may stop at the first unreadable or inconsistent
block, can accept absent legacy bitmap pages, and its resize preview
checks the live directory tree only if deleted entries would need
cleanup. A successful resize preview must therefore never be shown in
Disk Vet as proof of full metadata coverage or clean file ownership.

First read-only milestone: accept only RDB-backed PFS/3 with the PFS/1
on-disk root, 512-byte sectors and matching physical/declared bounds.
Report root/extension, pending operation state, index layout, separately
observed vs declared free counts for both maps, and missing pages
explicitly. Distinguish an I/O failure, a missing or inconsistent
metadata reference, and an unsupported layout. In particular no pending
action may be replayed and a skipped page cannot count as confirmed free
space. Until the live directory/anode pass is added, label results
allocation-only even when all covered checks agree.

The first milestone is implemented without changing the existing Smart
Copy or resize acceptance rules. Disk Vet reads the linked index and
bitmap pages, tracks which data blocks each verified page covers, and
compares the observed count to the root only when the entire data map
was read. A reserved-block or data-block count mismatch does not stop
checks of other readable allocation metadata. Unreadable, missing and
inconsistent references are reported separately. An unreachable
directory/anode or a stale unlinked block is outside this audit.

Host checks cover compact and super layouts, independent count
mismatches, missing index and data pages, wrong sequence, out-of-range
references, read errors, a damaged extension, a pending operation,
wrong partition geometry, exact read bounds and cancellation. WinUAE
AmigaOS 3.2 also passed on a compact PFS/1 volume formatted by PFS3AIO
19.2 and a never-mounted copy with one missing data bitmap reference.
See [test matrix](TEST_MATRIX.md#pfs3-disk-vet-offline-allocation-only-audit).
Handler-formatted super-index volumes remain untested.

The live-tree pass now starts at the root anode and uses bounded checks
for directory ownership, loops, file-chain lengths, allocation and
overlapping data claims. It skips this pass if the map is incomplete or
the root has a postponed operation. It does not certify soft links,
rollover entries, orphan allocations or payload. See the [live-tree test
results](TEST_MATRIX.md#pfs3-disk-vet-live-directory-and-anode-ownership).

After a complete live pass, Disk Vet now corroborates chains from the
root-linked extended deleted directory. It reports separately current
file overlap, free blocks and allocated blocks with an unknown owner.
A reused live anode makes the old layout unverified. It does not accept
an unlinked deleted-directory block as historical evidence, validate old
payload, or infer that the old file can be restored. See the [deleted-entry
tests](TEST_MATRIX.md#pfs3-disk-vet-deleted-entry-ownership).

Reachable file and directory hard links now require a matching backlink,
the correct target type and both containing directories. A verified
alias does not claim data again or traverse a directory a second time.
An invalid link blocks the historical ownership pass. See the [link
tests](TEST_MATRIX.md#pfs3-disk-vet-hard-link-ownership).

Disk Vet now reconciles the reserved bitmap against the root cluster
and validated metadata references, including allocated anode blocks
rooted in the index but not used by current files. Occupied blocks
without verified ownership are reported as unknown, not reclaimed or
treated as free. See the [reserved ownership
tests](TEST_MATRIX.md#pfs3-disk-vet-reserved-metadata-ownership).

A separate read-only reconciliation compares the verified data bitmap
with the allocation claims of reachable regular files after validating
the entire live walk, including supported hard links. Unknown owners
make the audit incomplete and are not confirmed orphans. Missing pages,
unsupported entries, or an unfinished live walk suppress the ownership
breakdown rather than treating unseen data as free. See the [data
ownership tests](TEST_MATRIX.md#pfs3-disk-vet-allocated-data-ownership).
A data free-block counter mismatch can now produce an advisory preview in
the log (recorded and bitmap-derived counts). It is withheld unless the
whole allocation and ownership audit completed, the reserved count and
supported geometry agree, no pending operation remains, and the root
can be read again unchanged. Preview does not modify the source.
For an isolated mismatch, Repair can save a new flat RDB image up to
8 GiB when the destination handler supports 64-bit positioning and
file-size checks. It binds the plan to the selected partition, checks the staged
filesystem, and compares the entire copy against the original except
for the reviewed counter before publishing it. PFS/2, devices,
in-place writes and bitmap mutation remain outside scope.


## Whole-partition evidence and freshness

Partition geometry is not a root-block template. From independently
verified bounds and block size, derive the block count, root positions,
their self-block numbers and the encoded absolute start/end positions.
Use the exact supported SFS variant when calculating checksums; a
checksum proves internal integrity, not origin. Do not invent flags,
generation or creation fields, or pointers to live metadata.

Treat a sequential physical scan as an inventory of candidates, not as
an authority. A candidate needs the expected type, checksum, alignment,
self-block number and in-range references. Disk Vet should corroborate
root-object, directory and object-node links, extent ownership, bitmap
and administrative-space allocation and transaction state. Check both
directions of a relation wherever the format stores both. Reject loops,
duplicate owners, unsafe overlaps, and references into blocks already
owned by a different live object. An allocated bit is not proof of
ownership; a free bit is not proof that old data is intact.

- **Confirmed in the current tree:** reachable from independently
  corroborated current anchors and consistent with the relevant indexes,
  allocation and transaction state. Reachability through the recycle
  directory is classified separately from a live ordinary directory.
- **Historical or unlinked:** valid contents without a path from the
  current tree. List separately for possible recovery to another volume;
  never attach them to a repaired tree based on a magic value, checksum,
  free/used bit, mtime or sequence number alone.
- **Ambiguous:** two plausible trees from the same extent (for example
  after quick format), contradictory ownership, or a pending/unknown
  transaction. Show both sets of evidence without silently choosing one.
  Do not auto-reconstruct from scan results in this state.

With neither root usable, a unique and independently corroborated
candidate tree can justify an experimental reconstructed view on a copy
once the fields required for a faithful root have been established.
Where the evidence does not suffice, recover only individually verified
files to another volume. A coherent metadata tree cannot prove that
every payload byte survived an overwrite.

The current survey inventories candidates in the eligible selected
partition when neither root is usable. After a complete read, a narrow
pass compares the root object and chained top-level directory containers
with the forward/back references in a branched NDC index and the hash
chains. It corroborates allocation against the only complete bitmap run
and requires the expected clean transaction marker. A coherent top level
is only a candidate, even if both damaged roots are entirely absent.
A bounded follow-up correlates regular top-level files with BNDC
extent chains and bitmap allocation, and detects physical overlaps
across the candidate index. This does not establish that the indexed
owners outside the top level are current or validate their directory
records. It does not check subdirectories or payload bytes. The one-root copy repair remains separate and does
not use survey results.

The WinUAE SFS/0 quick-format test confirmed real reuse of all 3,072
data sectors and a surviving checksum-valid old directory. It also
found two detached TRST fragments that previously blocked the rootless
link pass despite a clean TROK and bitmap-free fragment sectors. The
read-only survey now distinguishes this case from an active or
unresolved transaction. Ambiguous journal state still blocks the
follow-up checks; no survey result authorizes a write or replay.
The same native quick-format and journal cases have been checked on
SFS/2 v4. In both formats an old OBJC page survived but was marked
free in the administrative map. The survey now corroborates a single
bounded ADMC chain against BTMP, uses it to distinguish some unlinked
historical candidates, and flags links that contradict administrative
allocation. The bounded read-only graph now follows ordinary subdirectories reached
from object 1 and corroborates their ownership, index and hash links
as well as their regular-file extents. It does not merge unlinked
containers into the tree, follow aliases, or open the recycle directory.
The diagnostic log now includes bounded per-entry paths and separate
linked, links-only, historical and conflict labels. A historical
basename is never attached to the candidate tree. For regular historical entries, the report now checks the recorded
starting block against the candidate allocation bitmap and available
corroborated extent ownership. It distinguishes a free bit, a block
claimed by a different linked object, a matching/recycled object ID,
reserved space and unresolved allocation. It does not extrapolate
from size. The survey also independently checks detached BNDC leaves in
free administrative slots when the normal extent check cannot establish a
live tree. Starting from the recorded block and owner tag, it follows
only unambiguous forward and reverse links. It reports either complete
metadata coverage (not file survival), a bounded prefix with a missing
link, or a contradiction. It never uses the current tree to fill a gap.
The report compares the confirmed prefix or full chain with the candidate
bitmap and counts free, allocated and unknown blocks. WinUAE SFS/2
verified the free and reallocated cases on controlled copies. The
bitmap cannot identify a current owner. With both roots unusable a
competing extent tree still blocks ownership attribution. For one
checksum-valid root and a structurally identical checksum-damaged
peer, Dolly now independently checks all five root pointers, the
directory/object/hash links, the transaction marker and allocations.
Only detached extent pages in corroborated free ADMC slots may be
left out of the selected extent tree. A mismatch or allocation
contradiction withholds ownership. For accepted old ranges the report
counts overlaps with linked current files of different or equal IDs;
neither count establishes what bytes survived. The report now shows
inclusive partition-relative overlap ranges and corroborated live
paths, without joining across unassigned blocks. If a path cannot be
established it uses the owner ID. An experimental host CLI export now accepts only a user-selected regular
historical record with a complete chain and every block marked free.
It publishes to a new .unverified file outside the image, never into
the source, after a second survey and payload read agree. Existing
targets and abandoned .partial files are never overwritten. Disk Vet
also offers export of up to 12 files in one selection on Amiga, with
a separate destination volume and the same .unverified suffix. A
single preflight survey and a single postflight survey serve all files;
the provisional drawer is finalized only after every payload agrees.
When neither root is usable, a linked regular file can also qualify for
unverified export. This requires a complete read, a unique candidate
tree and extent index, matching object and hash links, the administrative
map and allocation bitmap, and no competing root or unresolved journal.
A detached TRST is tolerated only with a clean transaction marker and
a free data-area bitmap bit. Its bytes are never replayed.
All indexed extents must have a corroborated reachable owner; the selected
file has a complete non-overlapping allocated chain. A surviving payload
cannot be established from metadata. The same staging and revalidation
rules apply. Rebuilding both roots remains out of scope.

## Scaling PFS/3 repair-to-copy beyond 2 GiB

There are two independent limits. Do not remove either by itself:

| Limit | Current behavior |
|---|---|
| Whole flat HDF | PFS counter repair can use an opt-in verified 64-bit output path, capped at 8 GiB. Small files keep signed 32-bit DOS positioning; other modes are unchanged. |
| Selected filesystem | Both the picker and the PFS auditor cap the PFS partition at 16,777,216 sectors (8 GiB at 512 bytes). Only the PFS ceiling changed; OFS/FFS and SFS keep their existing limits. The PFS walk has separate directory/anode/link and memory limits and fails closed if it cannot account for every allocation. |

PFS3AIO's standard formatter selects super-index above 10,241,440
sectors (5,243,617,280 bytes, ~4.88 GiB at 512 bytes). The small synthetic
super-index test qualifies the algorithm and GUI path, not this capacity.
At the formatter threshold the two full data ownership bitmaps alone
need up to ~2.44 MiB combined, before indexes, metadata and traversal
state. At the audit ceiling, they need up to 4 MiB combined. Audit
limits are not guarantees for all Amiga memory configurations.

Qualification order:

1. Qualify 64-bit positioning and exact length on an exclusively staged
   output file on the same destination handler. Use independently checked
   file positions before and after bounded transfers and verify size and
   EOF before renaming. A handler that fails the capability check must not
   silently fall back to a signed 32-bit seek for large files. Keep the
   existing path and limits for older handlers and unrelated modes.
2. Use a small partition with its repair sector beyond 4 GiB to isolate
   large-file writer testing from the PFS partition-size cap. Verify one
   counter change, boundary markers on either side of 2 and 4 GiB, clean
   staged audit, full byte comparison, original unchanged, and no
   published file on cancellation, short I/O, handler refusal or name
   collision. Do not substitute split DOLY for the requested flat HDF.
3. Separately qualify a bounded PFS-only audit ceiling against a large
   test HDF formatted by stock PFS3AIO. Measure peak Fast RAM and
   cancellation latency; require allocation and ownership completeness,
   including supported deleted entries, before enabling Repair. Mount
   the actual corrected output after a fresh start and verify data.

Steps 1–2 passed on the WinUAE mapped-folder handler for a synthetic
HDF just over 4 GiB; see the test matrix for the exact coverage. The
5 GiB PFS3AIO super-index read-only audit also passed on AmigaOS 3.2;
the Fast RAM sample is recorded in the test matrix. Tests on other
file handlers and a full 8 GiB audit remain separate.

## External reference checkers (comparison, not code imports)

- [PFSDoctor standard scan](https://raw.githubusercontent.com/tonioni/pfs3aio/master/pfsdoctor/standardscan.c)
  maintains separate allocation views for reserved metadata, file data,
  and anodes. Compare its CHECK log with Dolly on a healthy control,
  a wrong free counter, and contradictory ownership or a bitmap error.
  Use only disposable offline fixtures, verify hashes before and after,
  and account for supported variants. Do not equate PFSDoctor's exit
  status with a clean result. The repository has a
  [four-clause BSD license](https://github.com/tonioni/pfs3aio/blob/master/LICENSE);
  no code was incorporated.
- [SFScheck 1.3](https://raw.githubusercontent.com/henrikstengaard/smartfilesystem-src/main/SFScheck/SFScheck.c)
  cross-checks both roots, admin areas, objects against their index,
  extent links/overlap, and allocation reconstructed from those
  structures against the bitmap. Compare logs first on SFS/0 with a
  healthy control, an owned block marked free, overlapping extents,
  and an allocated block with no verified owner. The old
  `checkbitmapblock` can print a mismatch and return success, so treat
  it as a reference, not an oracle. Do not extrapolate to SFS/2 or
  treat an unknown owner as evidence of free space.
- The [SmartFilesystem distribution listing](https://os4depot.net/index.php?file=driver%2Ffilesystem%2Fsfs.lha&function=showcontent)
  includes the SFSSalv executable and change notes, not its source.
  SFScheck source is available and is a separate tool. Keep historical
  file export distinct from verified metadata repair.

### Rootless linked-file export qualification

Host tests cover both variants with native-style ADMC markers and an
untagged first extent, non-sector-aligned EOF, source mutation between
passes, wrong evidence class, a free bit on linked data, an unresolved
extent owner, an invalid ADMC mode, and a competing root candidate.
The CLI publishes only the exact byte count and does not overwrite
earlier output. The host suite passed 54/54 and MC68000 built.

In WinUAE / AmigaOS 3.2, both 8 MiB RDB images had their first and
last SFS root sectors zeroed. Disk Vet offered Linked Marker.bin from
each image and exported 33,000 bytes to a separate RAM: drawer as
Marker.bin.unverified. Both hashes matched the original payload:
`93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44`.
A third SFS/2 image had one linked file-data bit marked free with a
valid bitmap checksum. Neither the GUI nor the CLI offered an export.
All three input hashes were unchanged. This tests file extraction,
not root reconstruction or successful mounting of a rootless image.

### Quick-format and partial overwrite regression

AmigaOS 3.2 and WinUAE, using the build from the rootless export
qualification. Disk Vet audited nine offline, rootless image copies:
before quick format, after quick format and after native reuse for
SFS/0 and SFS/2; two newly produced partial-overwrite copies; and an
SFS/2 partial-overwrite control with stale extent records restored.
Across the native snapshots the old references were not presented as
linked after formatting; a new write appeared as a linked candidate.
The eight native snapshots did not offer export. A reachable file
without fully corroborated metadata is not necessarily exportable.

The two partial writes used equally fresh, already quick-formatted
copies, and their new payloads were independently read back unchanged.
A separate partition-relative block comparison verified the following
against the pre-format images and the new allocation bitmap:

| Variant and old file | Old extent | Blocks changed and reallocated | Blocks unchanged and free |
| --- | --- | --- | --- |
| SFS/0 OldBlock.bin | 196–3267 | 196–1731 (1536) | 1536 |
| SFS/2 Ref00.bin | 3268–3331 | 3268–3299 (32) | 32 |

The unmodified SFS/2 partial case attributed Ref00.bin's old start to
the new linked file, not to Ref00.bin. The separate control placed the
original Ref00.bin and Ref01.bin extent records in one free ADMC slot,
without changing either file's data or allocation bits. Disk Vet reported
Ref00.bin as historical with 32 free and 32 allocated blocks and withheld
it despite the complete old chain. Ref01.bin had 64 free blocks and was
the only selectable export. Its 32,768-byte `Ref01.bin.unverified` in
RAM: matched the original SHA-256
`46c24654ed1ec8ad1fd8021f57bfa7680abef1c1e068959111b81c1fe45f4bbb`.

All nine scan inputs retained their original SHA-256. No SFS root was
rebuilt. A free block still cannot prove data was not overwritten
and freed again earlier.


### Linked export with detached transaction fragments

On WinUAE / AmigaOS 3.1, two native rootless quick-format fixtures
retained detached transaction fragments. Disk Vet accepted the
independently corroborated linked file only after finding a clean
anchored transaction marker and checking that the detached fragments
were in free data blocks. It did not replay any transaction. Both
source hashes were unchanged. The SFS/0 and SFS/2 exported payloads
matched the separate native references, at 786,432 and 1,589,248
bytes respectively. This does not authenticate historical data or
permit writing new roots over incomplete evidence.

### Missing PFS/3 bitmap index link: read-only feasibility

The PFS3AIO [update path](https://github.com/tonioni/pfs3aio/blob/master/update.c)
writes bitmap and bitmap index blocks before the root commit; the old
locations are freed as part of the root update. The
[`indexblock` structure](https://github.com/tonioni/pfs3aio/blob/master/pfs3disk.h)
has a type, stamp, sequence and pointers, but no backlink to the
committed root or field that independently identifies its generation.
An intact-looking newer stamp alone is not evidence that the root
ever committed that index.

Host counterexample, constructed on the native compact PFS3AIO HDF:
copy the 1 KiB MI at LBA 550 verbatim to LBA 552. Pairing each index
with its root pointer and changing only the corresponding two
reserved-map bits yields two distinct images, both passing the
strict audit with zero issues. If both slots are instead marked used,
neither hypothetical pointer yields a complete audit: the other slot
has no confirmed owner.

If the pointer is erased and the first map survives, only LBA 550 is
consistent with that map. The same bytes can also result from the
second state losing its pointer and retaining the first state's
reservation byte. Both damaged inputs had SHA-256
`a33e6508cd3e98a94adc61d948c6bec541c81e3cd711c968244ccadb8fee44a4`.
This is a constructed ambiguity test, not a native power-loss test.
The existing sequence repair correctly withheld a plan on all damaged
inputs; all hashes remained stable during the read-only run.

An offline survey may report a sole candidate consistent with the
surviving reserved map and verified live ownership, while explicitly
leaving its commit generation unverified. A free-slot signature is
historical evidence, not a fallback. No automatic reconstruction from
a missing pointer is justified by the survey alone. Independent evidence
must bind the missing linkage to the same committed filesystem state
before a verified reconstruction can be proposed.

Disk Vet now reports this evidence for supported offline PFS/3 audits
with one missing (zero) MI pointer, a validated reserved map and no
additional index/page failure. The cancellable survey is restricted
to the selected partition and at most 32,768 reserved slots. It lists
up to four allocated and four free-slot signatures. Free-slot
signatures are possible historical evidence, never repair candidates.

Only a sole allocated signature can receive the stronger
“consistent with surviving metadata; active generation unverified”
classification. It must have the expected bitmap children and stamps
with no extra pointers, pass the full strict audit in a temporary
read-only overlay, and survive rereading the root, index and reserved
map. Multiple signatures, failed checks, interruption or a scan beyond
the budget do not certify a candidate. The original audit remains
incomplete; no repair plan, write button or rollback journal is
enabled by the survey. The feature ships in PFS plugin revision 9
(PFS audit operation revision 4).

Host regression covers unique, competing and free-only signatures,
incorrect child sequence, unreadable slot, changing root and Stop. Survey messages are at most
55 characters before the log's prefix, with “active generation
unverified” on its own line for narrow screens.
The normal audit stays incomplete (or stops), neither repair planner
nor the in-place journal accepts the missing link, and sources stay
byte-for-byte unchanged. The MC68000 application and module QA build
were also verified; these host checks alone do not claim WinUAE or
physical hardware execution.

WinUAE qualification of the final wording (build `d376d69`):
AmigaOS 3.1 (DOS 40.3) and 3.2 (DOS 47.30), both at 640×256.
All three cases passed on each system. One allocated candidate was
corroborated, with separate, fully visible “active generation
unverified” and “no repair offered” lines. Two allocated signatures
yielded no unique candidate; free-only signatures did not qualify as
candidates. In all cases Disk Vet reported an incomplete audit,
showed no Repair gadget, and left each source SHA-256 unchanged.
AmigaOS 2.x and physical Amigas were not tested.
