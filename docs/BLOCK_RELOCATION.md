# Shared block relocation planner (DOL-086)

`dolly_relocation_plan()` is a filesystem-independent, read/write-free
planning primitive; it is not wired into Clone and resize or Defragment yet.
It adds no plugin ABI change.

1. FFS/PFS/SFS adapters must independently verify a full allocation/ownership
   census and predict post-resize metadata positions. If the result is
   ambiguous (wrong checksums, orphaned allocations, duplicate owners,
   geometry mismatch), stop. Determine each format's legal extent splits,
   logical block unit and preferred destination arena. Supply sorted occupied
   runs, including reserved blocks, and sorted legal destination holes.
2. The planner copies fixed runs in place. It moves only the out-of-bounds
   portion of a splittable run, or a full run if contiguity is required.
   Explicit MOVE requests also work within the existing volume bounds.
   Target holes exclude all occupied source positions and future metadata.
   There is no capacity-sized bitmap. Adjacent holes coalesce; workspace
   scales with supplied holes, and the result scales with move records.
   Unsplittable runs get best-fit placements before splittable runs.
   The planner does not prove a global minimum geometry or optimal packing.
3. An adapter preflights all rewritten references, extent limits, new
   allocation maps and journal capacity **before** destination mutation.
   Every move retains its opaque owner and the exact source-to-destination
   translation. Clone onto a separate destination can read all payloads from
   an immutable source; the same map also permits copy/read-back before
   switching references in a future offline in-place operation.
4. Any writer must separately enforce source/target identity and bounds,
   revalidate the census before writing, handle interruption, and audit the
   completed clone. For defragmentation, adapters must choose source
   fragments and a legal contiguous destination arena, obtain exclusivity,
   and implement a recoverable metadata switch. This primitive does not
   support overlap/cycles or make a sequence of plans crash-atomic.

Host tests cover tail-only shrink, whole-run moves, split reservations,
adjacent holes, 64-bit bounds, rejection without a published plan, and
4,000 deterministic cases with byte-payload verification after copying.

## Data projection

`dolly_relocation_view_open()` consumes a successful plan and wraps an
unchanged source as another read-only `DollyBlockSource`. Streaming the
projection to a distinct target reads nominated bytes from their original
positions and the rest at the same offsets. New space past the source end
reads as zero except where a move was planned. Released blocks still within
the view retain old bytes, as in an unmodified raw clone; this projection is
not a scrubber or substitute for applying the new allocation map.

The view independently bounds addresses and rejects overlapping targets,
copies the move map, and propagates partial reads/errors without issuing
writes. The adapter can compose its verified metadata overlay on top and use
the existing transfer APIs only after checking physical target identity.

## Alpha 13: OFS/FFS file payload qualification

Clone and Resize now uses the shared planner and read-only projector for
ordinary OFS/FFS DOS/0 through /3 file data outside a smaller target. The
first supported case requires 512-byte filesystem blocks, an empty startup
payload, unique complete ownership and a clean source bitmap. It can move up
to 4,096 data blocks; regular file headers, directory headers had to remain below the boundary. The first implementation
kept file-list extension blocks below the boundary as well. The existing shrink
engine can still move the root, bitmap pages and bitmap extensions. New
payload destinations are chosen only from independently audited free blocks
below the target cutoff, excluding the new root.

The adapter rewrites direct and extension data pointers, first-data pointers
and OFS forward-chain links with corrected checksums. It audits both the
source-size projection and the exact shortened view before output. Native
preflight reinstates the plan from the isolated source after confirmation;
the source stays read-only, existing device/partition write guards apply,
and full destination readback is mandatory for relocated payload.
The standalone image command refuses a pre-existing output and compares
the complete output readback to the projection when relocating payload.

Host fixtures move six blocks in a 100-block file across the list-extension
boundary, for each of DOS/0, /1, /2 and /3 (1,760 → 704 sectors).
Independent xdftool extraction from each source and clone reproduced the
original file byte-for-byte, and all source SHA-256 sums were unchanged.
Automated regressions cover nonzero source partition offsets, OFS chain
checksums, corrupt extension metadata, refusal on insufficient target space,
and preservation of a previously created destination. No physical target
was used and no WinUAE run is claimed for this milestone.

Scratch space grows with fragmentation and moved metadata, not with payload
bytes. Audit ownership uses one bit per source block, capped at 256 KiB for
2,097,152 source blocks. An adversarial run/hole census stops at 32,768 records
per kind. The adapter releases run/hole tables and claim bits before
staging changed metadata, and frees the remaining plan and census before
projected verification. A memory-starved machine refuses before any writes.

Not supported by this payload relocation path: special entries (hard/soft
links), directory caches and long names, boot payloads, unowned allocations,
conflicting references, and moving ordinary metadata across the cutoff.

The host regression also uses the production resize review/stage, transfer
stream and verified target-write primitives against a target embedded
between sentinel sectors. All target neighbors and the complete enveloped
source remained byte-for-byte unchanged. Stale approval fingerprints refuse
before a writer view exists, and a deliberately corrupted target readback
ends the stream after the first failed batch without advancing progress.

### DOS/4–7 extension

Independent amitools images also qualify payload relocation on DOS/4 and /5
with live directory caches, and DOS/6 and /7 with a 90+ character filename and
a live external comment. The same six payload blocks moved from both sides of
a file-list extension (1,760 → 1,408 sectors). Independent xdftool extraction
matched both file contents where applicable and retained the long filename
and external comment. The source checksums remained unchanged. Corrupt
directory cache or comment checksums were refused without creating an output.
Run `python3 tests/test_ffs_relocation_xdftool.py DOLLY-IMAGE XDFTOOL` to repeat
this independent test. ## File-list extension relocation

Alpha 13 also moves proved file-list extension blocks that lie past the
new boundary, even when they contain both moved data and data that remains
in place. Dolly updates extension self-links, predecessor links, bitmap
ownership, and checksums, then revalidates the full volume. The independent
DOS/4–7 fixtures place the extension itself beyond the boundary and verify
the original payload, cache or long-name/comment, and source checksum after
relocation; host regressions also cover DOS/0–3. File/directory headers,
directory-cache blocks and external comments themselves still must remain
below the target cutoff.

### Root-slot collisions

The existing shrink logic requires the Standard OFS/FFS root at its
canonical new midpoint. If a checked file-data or file-list extension
occupies that block, evacuation moves it to a different free block before
the root is written. The former file slot is marked free only in the
projection; the ordinary shrink then reserves it for the root. The test
suite covers both collision cases on DOS/0–3 even when no file blocks live
past the target boundary. Unknown owners and unsupported metadata at the
new root location are still refused.

### Subsequent header relocation

A regular file header also has a directory hash/predecessor reference,
extension-parent references, and (OFS) data owner fields. An in-place
transformation of only its self key or its directory reference would leave
the clone inconsistent. A directory can additionally own child headers and
cache blocks, and is referenced by the parent relationship and its own
hash chain. DOS/4 and /5 cache entries name the file/directory header by
block, while DOS/6 and /7 external comments name their owner. These cached
and long-name variants therefore need their reverse references included
before moving a header. A future adapter must derive the whole reference
graph from the verified traversal, move predecessor and successor together
where needed, regenerate allocation and checksums, and pass an independent
readback audit. Do not treat unknown or special entries as ordinary files.

### One ordinary DOS/0–3 file header

The relocation adapter can additionally move one regular file header on
DOS/0 through /3. It reconstructs the incoming pointer from the verified
directory hash chain (direct bucket head or a preceding sibling), rewrites
the header self key and all of its file-list parent keys, and updates every
OFS data owner with a corrected checksum. This also works when its own
file-list extension and selected payload blocks move in one projection.
The OFS owner census is capped at 4,096 data blocks and the incoming hash
search at 4,096 entries. Multiple moved file headers, directory headers and
DOS/4–7 file headers themselves are not yet supported; DOS/4–7 can still
relocate their checked file data and list extensions.

Both incoming-pointer cases were tested for all four DOS types, with one
header, one extension and six payload blocks moved per image. Independent
xdftool extracted the same 100-block file from every source and shrunken
target; all eight source hashes stayed unchanged.

### Multiple regular headers and all eight DOS variants

The adapter now allows up to 128 ordinary relocated file headers and a
combined census of up to 8,192 checked owner-pointer changes. Simultaneously
moved hash-chain siblings are rewritten at their new locations. DOS/4 and
/5 also update the audited directory cache record for the moved file; DOS/6
and /7 update the owner key of its audited external comment when present.
Actual cache and comment blocks still stay below the cutoff. The standalone
independent fixtures now move an actual cached file header for DOS/4 and
/5, and a long-name file header with an external comment for DOS/6 and /7;
each retains its original contents and attributes. A directory cannot yet
move as an entry by itself.

### Nested ordinary directories

The same audited entry graph can relocate directory headers, child-parent
keys, moved or retained hash predecessors, and the directory's owner keys in
retained cache blocks. It retains and updates audited LNFS comment owners.
Independent amitools images moved both a parent directory and its child file
on all eight DOS variants; xdftool traversed the original and new nested path
and recovered exactly the same bytes. Root/child cache records and nested
cache owners were exercised on DOS/4 and /5. The combined moved regular
file/directory header count remains capped at 128; cache and comment blocks
are still retained at their original offsets.

### Directory cache blocks and external comments

Confirmed cache-chain blocks or external comments can themselves lie past
the cutoff. Dolly moves those blocks, with corrected self keys, checksums and
links from the predecessor cache block or owning header. It also updates
cached entry keys and cache/comment owner keys if the associated file or
directory moves simultaneously. Native/CLI write verification is required
for these moves too. Independent DOS/4 and /5 fixtures move live root and
nested cache pages, and DOS/6 and /7 fixtures move a live external comment
along with its long-name file header. All payloads and attributes tested
survived; deliberate corrupt cache/comment checksums stopped before output.

Current payload relocation bounds: 512-byte filesystem blocks, a clean
recognized OFS/FFS volume, no custom startup bytes, and exact ownership of
every allocation. The initial limits are 4,096 moved blocks, 128 moved
ordinary entry headers and 8,192 additionally patched ownership pointers.
Hard links, soft links and unknown entry kinds remain refused rather than
altered.

Two consecutive root cache pages were also moved on independent DOS/4 and
DOS/5 fixtures. The full chain retained its records, self/owner/next links
and checksums, and xdftool extracted the test file byte-for-byte.

For relocation, the approved native transfer drains the locked, read-only
projection once before submitting a destination write. The standalone
image tool also drains it before creating the destination file. A host test
injects an I/O failure in one far payload block after planning, confirms the
precheck fails with zero target writes, and compares every target byte to
its original sentinel. The existing stable-media guards and mandatory
destination readback remain in force; this is not physical bad-media
qualification.

Plain OFS/FFS DOS/0–3 also supports 1,024-, 2,048- and 4,096-byte filesystem
blocks on 512-byte sectors. Host tests exercise review, stage, a streaming
verified target, read error before write, and exact reconstructed payload in
all sixteen DOS/0–3 × filesystem-block-size combinations. These larger
blocks do not use the CLI's 512-byte-only resize route. The expanded host suite also tests DOS/4–7 with those same block sizes:
live cache records or external comments and their owning file move together
with the payload. A checksum-valid invalid cache reference or comment owner
cannot be staged. These are host fixtures; the larger cached and long-name
variants still need a native handler round trip. Large-block relocation caps
retained patch payload at 6 MiB, declining the plan before writing if it
needs more.

Relocation additionally verifies the actual directory hash bucket using the
appropriate Classic name folding and the filesystem block's true hash
width. A fixture with a checksum-valid header in the wrong hash bucket
refuses before output. The host stale-plan test independently changes a
source payload location while preserving its file bytes, owner, bitmap
allocation count and valid metadata checksums; the re-derived plan no longer
matches and no target write is issued.

### Native WinUAE plugin check

The exact `fbab135` `ffs.plugin` was loaded in a single visible foreground
WinUAE on an AmigaOS 3.2 scratch profile, at 640×256. The native probe
(`dolly-ffs-relocation-qa`, an opt-in build target) checked PLAN flags,
constructed a STAGE projection, compared every projected byte to an
independently host-checked flat clone, and called VERIFY against it. Results:
DOS/3: 360,448 bytes identical; DOS/5: 720,896 bytes identical; DOS/7:
720,896 bytes identical. All SHA-256 values for the fixtures, plugin and
probe were unchanged after the run. The hardfile contents were ordinary
read-only fixture files under the emulator's read-only QA drawer, not
device endpoints. No stock GUI or actual device write is implied by
this result. A separate writable scratch Workbench drawer held the log.

At this checkpoint the strict host suite passed 92/92, the standalone image
suite passed 8/8, targeted ASan/UBSan tests passed and the MC68000 GUI plus
six plugins cross-built successfully. Scope limits above still apply.

### Stock Clone and Resize qualification

A foreground WinUAE AmigaOS 3.2 at 640×256 ran the stock GUI with the
`34bb0e1` FFS plugin. Two separate disposable RDB hardfiles exposed
`QASRC` on read-only `uaehf.device` unit 2 and `QASTGT` on writable unit 3.
Dolly shrank the selected 1,760-sector DOS/3 source to the 704-sector target
at LBA 110, relocating six data blocks, one file-list extension and two
file headers in the same hash chain. It also rebuilt the normal root and
bitmap metadata. An initial run before the sector adapter correctly
blocked without writing; the fixed build passed. Cancel at Warning Review
left the entire target bit-for-bit unchanged, verified from the guest
before retrying. Approval on the disposable target finished as 704/704
sectors, 360,448 bytes. The target range matched the independently checked
oracle, and native readback confirmed unchanged full source, destination
RDB and all target bytes outside the selected range, including the two
neighbor sentinel partitions. No target label rewrite was selected.
Independent xdftool extraction from the actual written partition then
recovered the fixture's original payload exactly. No physical media were
attached.

The final compatibility build `b7db669` repeated this GUI trial on fresh
images, with the same 1,760→704 geometry and an identical partition SHA-256
`1ddf05b97b63193e5adfc3f5edfd09b37ed4f65bd5bd68ad1f90fc7ff37e9870`.
Independent Cancel left both entire images unchanged. The successful run
left the entire source, the destination RDB and both neighboring ranges
unchanged. A cold WinUAE 68000 boot of a separate target copy, with no
source attached, reported zero errors. AmigaDOS copied the relocated
`payload.bin`: 50,825 bytes, SHA-256
`c1ffccee2fc75915baf71c3ce757252f27ecb21ebb3aef294991b84990639fb1`.

## HFS Standard and high-address ShapeShifter targets

The HFS Standard projection already relocates verified data forks, resource
forks and metadata-tree extents. Native Clone and Resize uses this projection
for selected HFS/0 RDB partitions. The destination may be a small DeviceDisk
whose range crosses or lies beyond 4 GiB when the same NSD READ64/WRITE64
checks and ten-second ShapeShifter 3.20+ Warning Review used by raw copying
succeed. These address checks do not raise the plugin's under-2-GiB volume
limit. The relocation source remains in the legacy range.

HFS+/HFSX do not provide a filesystem-preserving Clone and Resize writer.
HFS Plus to HFS Standard conversion is a separate workflow, not a way to
silently resize an extended filesystem. A direct HFS Standard resize must
not reinterpret extended metadata as Classic HFS.

The high-address resize adapter is build-qualified; run an exact native
Cancel/Proceed on a disposable NSD-capable image and compare the resulting
partition and all outside bytes before marking it emulator-qualified.

## Classic HFS at a high DeviceDisk address

A single visible WinUAE AmigaOS 3.2 instance with an MC68000 profile
ran the stock `bf9fd84` Clone and Resize path. Two disposable RDB
images exposed HFS/0 through separate `uaehf.device` units. The
source was 5,024 sectors beginning at LBA 512; the selected target
was 256 sectors beginning at LBA 8,388,640, beyond 4 GiB.

Warning Review identified the higher address, Laine Jones's
ShapeShifter 3.20+ requirement, the 3.11 data-loss risk and the
10-second wait before Proceed. Cancel was immediately available
and left both complete images unchanged. An approved run validated
the 131,072-byte source projection and read back 131,072 written
bytes. The complete sparse destination matched the independent
oracle (SHA-256
`703d72b1d2d90c7e83570ad06e55fb701392443bdc4ab1e9c247fed848eb27cc`);
the source, RDB and neighboring regions remained unchanged. This
tests the Dolly NSD write path and a Classic HFS data volume, not
booting that fixture or operating any physical or TD64-only device.
