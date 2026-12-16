# Dolly public revision history

Each entry covers the changes since the preceding public release. Test builds
are included in the public revision that first ships their changes.

## Alpha 13 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.13) · [Changes since Alpha 12](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.12...v0.1.0-alpha.13)

- Live-block relocation for supported OFS/FFS, PFS/3 and SFS shrink
  layouts, plus guarded high-address Classic HFS cloning and offline SFS shrink.
- Verified Disk Vet repair preflight and optional Unformat metadata backup.
- Warning Review divider and scrollable details, clearer sizing errors,
  better window fit, and automatic Topaz/8 fallback.

See the [Alpha 13 release notes](RELEASE_ALPHA13.md) for qualification and limits.

## Alpha 12 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.12) · [Changes since Alpha 11](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.11...v0.1.0-alpha.12)

- Classic HFS audits, targeted repair, startup folder selection, qualified
  HFS+ to HFS Standard conversion, and HFS Clone and Resize.
- Macintosh Apple Partition Map and ShapeShifter media support, including
  explicit compatibility warnings for extended DeviceDisk layouts.
- More readable pickers and grouped warnings, plus optional AmigaOS catalogs
  with seven first-pass machine translations and two Polish encodings.

See the [public release notes in English and Polish](RELEASE_ALPHA12.md) for
details and limits.

## Alpha 11 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.11) · [Changes since Alpha 9](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.9...v0.1.0-alpha.11)

- Disk Vet can selectively undo Quick Format in place without a pre-format image on eligible OFS/FFS (DOS/0–7), SFS/0, SFS/2 and PFS/3 partitions.
- The review shows what Dolly can recover from surviving metadata. Dolly refuses unclear ownership and unsupported layouts; it cannot restore every file or undo a full format. In particular, raw non-empty FFS candidates are not restored when ownership cannot be proved.
- In-place Unformat inhibits the volume and writes ABRT before changing filesystem structures. The normal signature is restored only after the resulting structures check out. An interrupted write can be resumed with a matching external IFF, or restarted without that file if Dolly can still verify a fresh plan from surviving metadata.
- Validate OFS/FFS audits reachable directories and file blocks even when the allocation bitmap is invalid. The scan does not write.
- Qualification: host tests, MC68000 build, and documented WinUAE tests on disposable copies. No physical-Amiga or AmigaOS 2.x runtime qualification for this prerelease. Keep a backup and test on copies first.

See [Disk Vet qualification and limits](DISK_VET_ALPHA11.md). Alpha 10 was an internal milestone.

## Alpha 9 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.9) · [Full change list since Alpha 8](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.8...v0.1.0-alpha.9)

Changes since Alpha 8:

- OFS/FFS Smart Copy, resizing, Disk Vet and Undelete share one filesystem
  module. SFS and PFS/3 each have their own module for copying, resizing and
  Disk Vet. Surface Scan and Sheep Inventory share Diagnostics; read-only RDB
  Recovery planning uses its own module.
- Disk Vet and Undelete reuse the same OFS/FFS validation code. Native
  Undelete needs less working memory than the initial grouped build.
- The GUI disables affected operations when the required module is missing
  or incompatible. If an attempted operation cannot load its module, the
  Intuition requester identifies the module and its required and detected
  interface versions, where readable.
- The existing filesystem repair scope is unchanged. The core retains write,
  verification and journal handling. See the
  [qualification notes](TEST_MATRIX.md#alpha-9-qualification).

## Alpha 8 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.8) · [Full change list since Alpha 7](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.7...v0.1.0-alpha.8)

- **Image conversion:** use Copy → File to File to convert supported
  disk images to a different format. Dolly checks the output format and
  size limit, then verifies a new staged image without writing to the source.
- **Disk Vet:** audit supported images, devices, partitions and logical
  volumes. Repair verified OFS/FFS root checksums and allocation bitmaps,
  rebuild a supported DOS/5 directory cache, or explicitly detach an
  irreparable DOS/7 comment. Disk Vet leaves the discarded comment block
  allocated; it does not recover its text.
- **SFS and PFS/3:** repair one reconstructible SFS root, corroborated SFS
  allocation bits, or the verified PFS/3 free-data count. Supported paths
  include a new HDF and eligible offline RDB devices or partitions.
  Historical SFS export to a separate volume is marked unverified.
- **Offline repair and undo:** for eligible one-sector repairs, choose a
  journal file or undo held only in this Disk Vet session. Multi-sector
  repairs require a verified journal on a separate persistent volume.
  Session-only undo is lost on closing Disk Vet or restarting.

See [Disk Vet repair coverage](DISK_VET_REPAIR_COVERAGE.md) for the exact
support matrix and [Alpha 8 qualification](TEST_MATRIX.md#alpha-8-qualification)
for what was checked.

## Alpha 7 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.7) · [Full change list since Alpha 6](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.6...v0.1.0-alpha.7)

- **Surviving PART review:** present descriptor evidence in a resizable,
  read-only GadTools list with its own scrollbar. Keep the question,
  no-write notice and actions visible outside the list. Rejecting a
  required descriptor still discards the draft, and accepting it does
  not permit a write. The short conflict notice is unchanged.
- **Progress bars:** compose the fill and centered caption together before
  painting the window on supported graphics libraries. Avoid repainting
  static labels and frames on every update. Keep the dimmed inactive
  presentation and a direct drawing fallback for older libraries or
  low memory.
- **Internal cleanup:** remove an unused requester wrapper. The Release
  build keeps `-O3`; preferences and filesystem plugin ABI are unchanged.

The exact release executable completed Disk Vet on WinUAE / AmigaOS 3.1
and the Surviving PART reject flow on AmigaOS 3.2, without changing either
test source. See [Alpha 7 qualification](TEST_MATRIX.md#alpha-7-qualification)
for coverage and limits.

## Alpha 6 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.6) · [Full change list since Alpha 5](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.5...v0.1.0-alpha.6)

- **Undelete:** follow validated FFS extension chains for DOS/1, DOS/3,
  DOS/5 and DOS/7; recover to provisional files without a fixed 1 MiB file
  cap. Preserve read-only handling and the separate destination-volume
  requirement. FFS data blocks cannot prove ownership or content integrity,
  so this remains best-effort.
- **Sheep Counter:** adapt the full-row grid to the available frame, report
  the sectors per block, distinguish done, retry and error tiles, and
  size the footer controls from the active font.
- **Main and Settings:** group related controls with pixel-aspect-aware
  frames, show contextual hints in Status, and split Settings into
  Device I/O, Options and GUI pages. The GUI page holds both font
  settings and a persistent switch for centering native Intuition requesters.
- **Requesters and window frames:** use native Intuition for short plain
  dialogs and a font-measured, resizable list for long custom messages.
  Dolly dialogs center on their parent window's content area. Native
  Intuition requesters do so by default, with an option to leave their
  placement to the system.
  Depth is available on Dolly windows; Zoom is reserved for resizable
  windows. Supported configurations can iconify via Workbench.

## Alpha 5 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.5) · [Full change list since Alpha 4](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.4...v0.1.0-alpha.5)

- **Disk Vet:** read-only OFS/FFS image checks with DOS/4–5 directory-cache
  and DOS/6–7 long-name/comment checks. It can audit a selected partition
  in an RDB HDF and export its log.
- **RDB Recovery:** survey for supported OFS/FFS evidence, exclude nested
  and conflicting candidates, review surviving PART descriptors, and
  export a reconstructed RDB. Apply or roll back the reconstruction on the
  same scanned RAW/HDF or supported offline disk, with review and read-back.
- **Undelete:** select recoverable small OFS files from two lists. Copy to
  another volume, retaining recoverable paths. FFS remains evidence only.
- **Interface and utilities:** resizable scan logs, centred progress
  captions, separate fixed-width log font selection, plugin discovery
  beside the executable before `DOLLY:Plugins`, and AmigaDOS-style options
  for the auxiliary tools. The package includes Dolly.info and the
  optional OFS/FFS, PFS and SFS modules.

See the [test matrix](TEST_MATRIX.md#alpha-5-package-check)
for qualification by build, OS and media. AmigaOS 2.x execution and real
disk-controller tests were not performed for this candidate.

## Alpha 4 prerelease

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.4) · [Full change list since Alpha 3.10](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/compare/v0.1.0-alpha.3.10...v0.1.0-alpha.4)

- Split native filesystem support into matching LoadSeg plugins for
  OFS/FFS, PFS and SFS. The MC68000 ZIP ships the executable, all three
  plugins and the `Dolly.info` Workbench icon.
- Expanded **Smart Copy** and **Clone and resize** for supported RDB
  layouts. OFS/FFS preserves directory caches, long names and comments
  where the relevant DOS variant supports them. PFS/3 supports qualified
  super-index growth and shrink; SFS/0 and SFS/2 can mount a verified
  destination in the same session when the handler and partition allow it.
- SFS/2 can export an offline working image for a shrink blocked by the
  recycle bin. The native ASL requester supports both selection and
  cancellation. These are clone operations, not in-place repartitioning.
- Added and extended allocation and metadata checks before writing,
  verification after copying and the resize review. Fixed a host Release
  compilation failure caused by the long PFS/3 review text.
- Qualified on WinUAE with AmigaOS 3.1 and 3.2, plus a separate 68000
  startup check on Kickstart 2.04 and Workbench 2.1. See the
  [qualification results](FILESYSTEM_TEST_PLAN.md#winuae-qualification-of-the-alpha-4-release-candidate).

## Alpha 3.10 prerelease — 2026-12-01

[GitHub prerelease](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.10)

- Added experimental clone-only PFS/3 recycle-bin cleanup when deleted
  references block shrink. Warning Review identifies the omission and
  requires a timed confirmation. Dolly checks the reviewed metadata
  again before staging and requires transfer read-back verification.
- Added checks for reused deleted extents, shared anodes, ordinary and
  rollover files, directory reachability and hard-link backlinks.
- Host regression tests cover source preservation, retained deleted
  entries and changes across deleted-directory blocks. Mount and deleted
  file recovery for the cleanup path await the next FS-UAE test batch.

- PFS/3 resize review reports the index limit for the detected layout
  and flags volumes with stored geometry before staging.
- PFS/3 Smart Copy and Clone and resize reject PFS/1 roots with
  reserved metadata blocks larger than 1024 bytes, matching PFS3AIO.
- PFS/3 resize review checks the stored DosEnvec against the source
  partition size and reports when the stored geometry is unusable.
- The native PFS/3 preview compares stored source geometry with the
  source PART record and checks the destination PART geometry against
  its selected byte range. Copy revalidation now checks the PART
  geometry after confirmation.
- Native PFS/3 resize can update the stored DosEnvec from verified RDB
  geometry for partitions with nonzero starting cylinders and requires
  read-back verification for this path.
- The native PFS/3 geometry warning shows the old and new cylinder
  ranges, heads and blocks per track. A timed confirmation is required
  even when the destination does not have a recognized volume.
- Clone and resize rejects destinations that intersect the declared
  RDB reserved area, even when the partition leaves the RDSK and PART
  blocks untouched.
- The desktop `dolly-image` tool can resize a flat PFS/3 volume with
  stored geometry to a new, read-back-verified image or preview the
  same resize plan without creating a file.

## Alpha 3.9 prerelease — 2026-11-30

[GitHub prerelease and WinUAE verification](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.9)

- Equal-size **Clone and resize** selections offer to switch to **Smart
  Copy** when the endpoints are compatible. The switch preserves both
  selections and returns to the main window for a separate **Start**.
- Copy and Restore postpone destination dismount until the complete write
  review is accepted. Cancelling the review releases source Inhibit.
- Added read-only allocation and Smart Copy previews for supported PFS and
  SFS/0 layouts. SFS/2 requires separate validation.
- Enabled Smart Copy writes for a validated PFS/3 subset with matching
  512-byte geometry and a standard bitmap layout. The transfer rechecks
  the allocation before the first write and leaves free blocks untouched.
- Enabled SFS/0 Smart Copy for matching 512-byte or 1024-byte filesystem
  blocks on 512-byte sectors. Moving to another LBA stages and validates
  both roots and their checksums before the first write. The copy
  requires a valid clean transaction marker.
- The Smart Copy completion summary can mount a verified SFS/0 destination
  with a compatible resident handler. The summary offers to rename the
  SFS/0 destination volume and skips mounting if AmigaDOS already uses
  the selected name.
- PFS/3 Smart Copy offers to rename the destination and can mount it with
  a compatible resident handler. Dolly verifies the PFS bitmap and root
  before updating the label or starting the handler.
- **Clone and resize** adds a read-only standard PFS/3 projection of free
  space and bitmap growth, with explicit shrink and growth blockers.
- The PFS/3 resize preview counts free blocks from the reserved bitmap and
  checks deleted-file anode chains for references past the selected end.
- PFS/3 resize previews stage and recheck the resized volume in memory,
  including adding or removing bitmap pages and indexes.
- **Clone and resize** can write a staged standard PFS/3 volume to a
  compatible RDB partition. It rechecks the plan after confirmation,
  preserves the RDB and verifies the destination metadata before
  offering rename or mount.
- **Clone and resize** previews and verifies staged SFS/0 growth and
  shrink for layouts that keep the same bitmap page count.
- The native SFS/0 resize prototype writes supported layouts after
  confirmation, preserves the RDB and compares the written allocation
  metadata with the staged plan before offering rename or mount.
- Added SFS/2 version 4 **Smart Copy** for equal-sized RDB partitions with
  512-byte sectors and filesystem blocks. Dolly checks the clean
  transaction marker, relocates both roots when needed and verifies the
  written metadata. **Clone and resize** reviews unequal sizes read-only.
- Added a timed overwrite warning for recognized offline SFS/2 volumes.
- Added **Rename** and **Keep** to the SFS/2 Smart Copy completion review.
  Dolly verifies the updated label block and preserves the root comment.
- The **Mount destination volumes** option can mount a verified SFS/2
  Smart Copy with a compatible resident SFS/2 handler.
- **Clone and resize** can grow or shrink SFS/2 version 4 on 512-byte
  filesystem blocks, with audited roots and bitmap metadata. Shrink
  preserves recycled files and blocks writes if occupied data would be lost.
- SFS shrink plans explain whether the target fits with the recycle
  bin intact. A blocked plan reports the maximum part of the occupied
  tail that could be recycled file data.
- Blocked SFS/0 and SFS/2 shrink plans report verified recycle-bin
  overlap when the directories and indexes fit the supported layout. They report
  minimum sizes with other allocations fixed before and after freeing
  the verified recycled file data.
- SFS recycle-bin analysis follows up to 64 root and recycle-bin
  directory blocks with validated links and object ownership.
- SFS recycle-bin analysis can follow a file's extents across a
  bounded multi-level extent tree.
- SFS recycle-bin analysis also resolves object ownership through
  bounded multi-level object indexes.
- The desktop `check-sfs-purge` command validates an offline
  handler-purged SFS copy and stages the proposed shrink in memory.
- The desktop `prepare-sfs-purge` command checks whether recycled
  data blocks a shrink and creates a byte-verified working image. It
  lists each recycled file with its logical size, total allocation and
  the number of blocks that obstruct the proposed shrink.
- `check-sfs-purge` checks the full raw image length and rejects
  changes outside the selected partition, reporting the affected LBA.
- `finish-sfs-purge` exports a verified smaller RAW partition image
  with both roots staged for the destination LBA.
- Native SFS **Clone and resize** accepts a manually prepared, offline
  working image when verified recycled blocks obstruct the shrink.
  Dolly checks the working file against the source and preserves the
  original recycle bin.
- SFS working-copy verification rejects changes to the live root hash
  table, unrelated recycle-directory fields and administrative blocks
  that remain in use.
- The desktop tool can prepare a flat SFS working image with
  `--flat`. The desktop check and export commands and native
  **Clone and resize** accept that image directly after a purge.
- Native **Clone and resize** can prepare the flat SFS working file
  through ASL and verify and publish it as a separate file.
- Native **Clone and resize** can omit recycled files directly for
  verified SFS layouts. Dolly stages the modified catalogue, indexes,
  allocation maps and counters in memory and verifies the destination
  without a working file or a mounted handler.
- Direct SFS recycle-bin omission supports multi-level object indexes.
  Dolly clears full flags on affected branches and retains emptied
  object containers for reuse.
- Direct SFS recycle-bin omission rebuilds multi-level extent indexes.
  It preserves live extent links, keeps the original root address and
  releases discarded index blocks in the administrative allocation map.
- Direct SFS recycle-bin omission supports linked administrative maps.
  Dolly checks the chain and frees blocks only in their owning map.
- Direct SFS recycle-bin omission validates allocated recycle hash
  chains and clears the table in the clone for future use.
- Warning Review preserves partition and volume names such as
  `SFS2Source` when highlighting source and destination roles.
- PFS/3 and SFS/0 Smart Copy now revalidate allocation metadata on
  the destination after writing, using the same check as SFS/2.
- PFS/3 Smart Copy and Clone and resize now support the super-index
  PFS/1 layout, including bitmap indexes beyond the first five slots.
  Resize checks deleted-file anodes through the super-index hierarchy
  and preserves the volume's existing index mode.
- SFS allocation checks identify checksum-valid TRST records as stored
  transactions and keep requiring a TROK marker for strict operations.
- Consolidated the operation selector rules and common CMake targets. Retired
  the two standalone Sheep Counter demos and obsolete I/O wrappers.

## Alpha 3.8 — 2026-11-22

Changes since [Alpha 3.7](#alpha-37--2026-11-21).

- Added native import and export of ShapeShifter FileDisk RAW images and
  whole virtual Macintosh disks, with HFS-family and Apple Partition Map
  recognition.
- FileDisk import uses a user-supplied Macintosh driver template. The timed
  write review identifies the destination filesystem and write range.
- Enforced the 2 GiB FileDisk and inner Macintosh partition limits and the
  4 GiB destination RDB boundary. The ShapeShifter workflow uses single
  RAW files.
- Added desktop `import-apple` and `export-apple` commands. The MC68000
  release opened in FS-UAE and passed 38 host tests plus the standalone
  desktop test. Verification inside a Mac OS guest remains pending.

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.8) · [ShapeShifter guide](SHAPESHIFTER_HFS_RESEARCH.md)

## Alpha 3.7 — 2026-11-21

Changes since [Alpha 3.6 Write Review and Mounting](#alpha-36-write-review-and-mounting--2026-11-21).

### Imaging, copy and recovery

- Added **Project → Resume operation...**. Resume a failed RAW, HDF or
  single-file IFF DOLY Create Image from its retained staging file. Dolly
  checks the checkpoint, source identity and staged prefix, including DOLY
  chunk checksums, and preserves the original compression mode.
- Added version 2 DLRP checkpoints for sector-to-sector Copy and Restore
  Image, including single-file and split IFF DOLY input. Resume repeats
  preflight, checks the original destination anchors, compares the committed
  prefix, and rewrites and verifies the failed batch from the saved cursor.
  A changed destination anchor blocks resumption. Smart Copy, resize and
  split Create Image keep their separate recovery paths or limitations.
- Tightened write isolation to the selected partition range. Copy can work
  between disjoint partitions of one unit. Restore checks the volumes and
  open DOS handlers of every image member, including relocated split parts.
  Verified non-overlapping partitions stay available. Confirmed overlap
  blocks the write, and a single optional warning covers same-unit performance.
- Improved handling of a registered unformatted destination whose DOS
  handler refuses shutdown. Dolly can hold the matching handler inhibited
  during the write and bring it back for mounting when eligible. A formatted
  active volume that cannot be taken offline is still protected.
- Extended the DOS/1 and DOS/3 Clone and resize prototype to relocate a
  conflicting bitmap page and extension in supported layouts. Corrected the
  last bitmap word and linked the relocated structures into the resized image.
  Dolly supplies a larger stack when the launcher stack is too small.
- Improved ROM IDE capacity rechecks after block transfers in UAE and
  retained separate approval for additional device-wide opens.

### Results and progress

- Added operation summaries for Surface Scan, Create Image, Copy and
  Restore Image with endpoints, outcomes, sectors and bytes. Additional
  fields cover scan errors and retries, skipped Smart Copy sectors, image
  validation and write verification when applicable.
- Added elapsed and active time, live rate, average rate and compressed output
  size where relevant. The main window and Sheep Counter draw the caption
  over the fill and shorten it to fit the current font and width. Sheep
  Counter can adjust its grid shape when a larger font reduces available space.
  The rate formatter emits one fractional digit and builds with strict
  truncation checks on the MC68000 compiler.
- Moved the destination mounting choice to the successful write summary and
  combined it with any applicable rename review.
- Added Inventory summaries for RDB and MBR backups. Restore RDB reports
  unchanged sectors, written and verified sectors, the final reread and
  the recovery copy. An identical backup requires zero writes and no new
  recovery file.

### Documentation and verification

- Updated the operation guide, device-write rules and DLRP format for the
  new workflows. Added ShapeShifter HFS/HFS Plus feasibility findings and
  the proposed FileDisk conversion and overwrite workflow to the backlog.
- Recorded native FS-UAE coverage for partition isolation, split Restore,
  checkpoint resumption, resize, progress and Inventory metadata operations.
  See the [test matrix](TEST_MATRIX.md) for the fixtures and their limits.

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.7)

## Alpha 3.6 Write Review and Mounting — 2026-11-21

First baseline for this revision history. Unified destination overwrite review,
timed warnings and automatic dismount for Copy and Restore Image. Added
destination mounting from the final review and enabled mapped Logical device
endpoints for Clone and resize. Restore RDB used timed confirmation, a
recovery copy and verified writes. Fixed the Logical device picker and
Start button behavior.

[GitHub release](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/releases/tag/v0.1.0-alpha.3.6-write-review)
