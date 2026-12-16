# Dolly filesystem plugin API

ABI 11 defines the in-process interface for C99 modules targeting MC68000 and
AmigaOS 2.04 or later. [dolly_plugin_api.h](../include/dolly_plugin_api.h)
defines the binary interface. [ffs.plugin](../amiga/dolly_ffs_plugin_runtime.c)
is the reference implementation. The ABI is checked for an exact match.
Build and install matching versions of Dolly and its modules. The native
CMake target `dolly-plugin-probe` builds `Plugins/ffs.plugin`,
`Plugins/pfs.plugin` and `Plugins/sfs.plugin` alongside the probe. Run
the probe with `LOAD` on
AmigaOS to check discovery and loading.

Current modules also provide audit and recovery entry points; see
[Operation modules](OPERATION_PLUGIN_API.md), including the revision 9 HFS operation module. The earlier revision
descriptions below cover the unchanged Smart Copy and resize contract.

## Discovery

Put each module in `PROGDIR:Plugins/` with a name such as `ffs.plugin`.
Only when there are no compatible descriptors there does Dolly try
`DOLLY:Plugins/` as a separate fallback catalogue.
Dolly scans embedded descriptors at startup and selects a module by the
exact DosType and operation. For compatible RDB endpoints, an advertised
operation takes priority over a built-in planner. With equal-sized
partitions, an advertised Smart Copy operation can trigger the offer
to switch from Clone and resize to Smart Copy. It loads the segment on demand and compares
the loaded descriptor with the scanned descriptor before calling code.
Duplicate matches and load failures block the operation. Dolly can use
its built-in planner for a supported path with no matching module.
Installation and assign behavior are described in [Installation](INSTALLATION.md).

The module is an Amiga HUNK segment with a first `HUNK_CODE`. Dolly accepts
up to 32 hunks and eight DosType entries. All descriptor fields below are
big-endian 32-bit values. The code hunk starts with this manifest.

| Field | Value |
| --- | --- |
| Magic | ASCII `DOLP` |
| Manifest bytes | `24 + 8 × variant_count`, excluding the operation table |
| ABI | `11` |
| Family ID | Nonzero four-byte identifier, such as `DOS\0` for OFS/FFS |
| Module revision | Nonzero module-defined revision |
| Variant count | Number of DosType entries |
| Variant entries | Consecutive pairs of exact nonzero DosType and capability mask |

The 40-byte operation table immediately follows the manifest. It contains
ASCII `DOPT`, the table length, the probe offset and seven operation
offsets indexed from 0 to 6. Offsets are relative to the start of the
code hunk and point to even-aligned entry points after the descriptor.
The mask for a variant sets bit `1u << slot` for each supplied operation.

| Slot | Operation |
| --- | --- |
| 0 | Read-only filesystem preview |
| 1 | Smart Copy |
| 2 | Grow |
| 3 | Shrink |

ABI 11 assigns slot 0 to a standalone read-only preview. Dolly calls
only the `PREVIEW` phase through that slot. It can be offered for a
DosType that has no writable grow or shrink capability. Reserved slots
4–6 have zero offsets and zero capability bits.
A slot used by any variant must have a valid entry offset. Modules
advertising operations must supply a probe entry with the
`DollyPluginProbe` signature. Its input is a byte buffer and length.
Return a recognised exact DosType or zero. The current dispatcher selects
operations using the RDB DosType. It does not call the probe to select a module.

## Calls and phases

Each operation offset uses the same standard m68k C calling convention and
`DollyPluginEntry` signature. It receives host services, a request and,
where required, a result. Dolly provides its native pointer, integer and
struct layouts. Compile with the same m68k toolchain and default C ABI as
Dolly, including 32-bit `int` and pointers. The HUNK entry is a descriptor.
Use `LoadSeg` through Dolly, rather than launching the file as a command.

| Phase | Inputs and successful result |
| --- | --- |
| `PLAN` for Smart Copy | Read the bounded source extent. Emit sorted, nonoverlapping ranges. Return block size, DosType, total and allocated blocks, range count and an optional metadata fingerprint. |
| `PLAN` for Grow or Shrink | Read the source and evaluate the destination byte length. Return an opaque plan, `write_ready` and optional NUL-terminated `plan_details` for Warning Review. A successful plan with `write_ready == 0` can still be displayed. |
| `PREVIEW` | Analyze the extents and emit findings through the callback. Return no plan or staged view. |
| `PLAN_RECOVERY` | Qualify the selected recovery option in place on the existing resize plan. Return that same plan, write readiness and any write requirements. |
| `RENDER_PREVIEW` | Emit findings from the existing plan. Receives no source and performs no I/O. |
| `STAGE` | Revalidate source data against the approved plan and retain the data needed for verification. A resize must return a read-only view of exactly `target_length` bytes. Smart Copy may return a view when the copied metadata needs changes. |
| `VERIFY` | Read the destination extent and compare filesystem metadata with the staged plan. |
| `RELEASE` | Free the opaque plan without I/O. Dolly supplies the operation and plan only. |

`start` is a byte offset within the supplied `DollyBlockSource`. The
`start` and `length` pair describe the source for planning and staging,
and the destination for verification. `block_bytes` and `reserved` are
filesystem block size in bytes and the reserved block count. Reported
copy ranges are byte offsets relative to the partition start. Progress
is an operation-local percentage from 0 through 100.

`source_disk_start` and `target_disk_start` are byte offsets relative to
the start of their physical devices. `source_sector_bytes` and
`target_sector_bytes` are device sector sizes in bytes. Dolly supplies all four fields during planning, preview,
staging and verification. They retain their source/destination meaning at
verification, when `start` instead addresses the destination handle.
Use `start` for BlockSource reads and the disk offsets to interpret
absolute filesystem metadata. Rendering a saved preview and releasing a
plan require no device geometry.

ABI 7 adds the `source_rdb` and `target_rdb` records to the same phases.
Each record carries the RDB head count, blocks per track, cylinder bounds,
block size in bytes, sectors per filesystem block and sector origin.
ABI 9 adds the RDB preallocated end-block count to each record. Zero
heads indicates unavailable geometry. Modules validate that the
geometry corresponds to the supplied partition byte range before relying
on it.

ABI 8 lets Smart Copy return an optional opaque plan from `PLAN`.
Dolly passes that plan back in `STAGE` after approval. During `STAGE`
the module sends the exact ranges it will copy through the range callback
and returns the original allocation counts and source fingerprint.
Dolly compares these with the approved plan. The module may return a
read-only view of `target_length` bytes. A null view retains the original
source. Dolly then calls the module's `VERIFY` on the written target and
`RELEASE` during final cleanup. For a Smart Copy module that returns no
plan, Dolly repeats `PLAN` after approval and uses its existing finish
path. Smart Copy planning and staging receive zero-based, bounded
partition readers. Verification receives the destination device reader
and its absolute partition offset.

A successful writable resize plan may set these `write_requirements`
flags. Dolly applies them before accepting the destructive write.

| Flag | Effect |
| --- | --- |
| `DOLLY_PLUGIN_REQUIRE_READBACK` | Enable read-back verification of each written batch, even when disabled in Settings. |
| `DOLLY_PLUGIN_DELAY_WRITE_APPROVAL` | Require the ten-second countdown on the write plan approval. |
| `DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED` | Require the countdown on the write plan approval if the destination did not already receive a timed volume-overwrite warning. |

These flags supplement the final filesystem verification in `VERIFY`.

### SFS recycle-bin recovery

ABI 10 extends the resize `PLAN` recovery result. If verified recycled file
data accounts for a shrink blocker, the SFS module may report
`DOLLY_PLUGIN_RECOVERY_SFS_RECYCLE_BIN` with `write_ready == 0`, an
owned plan, `recovery_options` and a NUL-terminated `recovery_details`
string borrowed from that plan. The option bits are
`DOLLY_PLUGIN_RECYCLE_DIRECT` for verified omission in the destination
view and `DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE` for an offline purged copy.
The module verifies whether direct omission is feasible before offering it.

Dolly presents available choices and obtains user selection. It calls
`PLAN_RECOVERY` with the original plan, one `recovery_choice` and, for
the working-image option, an exclusively opened `working_source` on a
volume separate from both selected partitions. The module revalidates
the selected source and produces a writable plan or a diagnostic.
A successful call updates the original plan in place and returns the
same pointer. It does not open a staged view. On failure it leaves the
original plan available for release.

Dolly still owns destructive approval, file selection, working-image
locks and flat image export. After approval, `STAGE` gets the same
working reader when applicable. It rechecks the approved allocation
fingerprints and the number of blocks released, then returns a view for
the destination. Dolly closes that view and releases the plan before
closing the working reader. The source filesystem and its recycle bin
remain unchanged.

Return `NULL` for success or a borrowed diagnostic string on failure.
Dolly consumes diagnostics before unloading. Callbacks run synchronously.
Range and finding callbacks return zero if Dolly cannot store an item. The module
must stop and report failure in that case. A failed operation retains
ownership of its partial allocations and returns no new plan or view.
Dolly discards partial findings and ranges from failed calls.

## Ownership and I/O

The host service table provides memory management, formatting and bounded
read-only I/O. The plugin checks the table size before use. Source handles and
request callbacks are borrowed. A staged view can borrow the underlying
source until Dolly closes the view. Keep the module and its host services
available through that close. The module owns its plan. Dolly closes the
staged view, calls `RELEASE`, then unloads the segment, including on cancellation
or failure. Calls are synchronous. Dolly serializes calls for a loaded operation.

An entry can describe a filesystem warning and decide whether its plan is
usable. Dolly controls Warning Review, user approval, mount isolation,
device writes and final cleanup. Plugins run as trusted native code in
Dolly's process. The read-only service interface constrains the supported
I/O contract and provides no process isolation.

## Current integration

`ffs.plugin` revision 6 implements Smart Copy, Grow and Shrink for DOS/0
through DOS/7. Grow and Shrink require 512-byte device sectors and
filesystem blocks of 512, 1024, 2048 or 4096 bytes. Both partitions
require zero sector origin and no preallocated end blocks.
When using blocks larger than 512 bytes, the reserved area after the
boot header must be empty. The standalone preview supports the same
DosTypes with other recognized filesystem block sizes. The plugin updates the root
directory-cache parents in DOS/4 and DOS/5 and regenerates the root
allocation count in DOS/6 and DOS/7. OFS data blocks retain their
original locations and file-header references. The [AmigaOS format documentation](https://wiki.amigaos.net/wiki/DCFS_and_LNFS_Low_Level_Data_Structures)
describes these fields. The revision adds the OFS resize variants under ABI 11.

`pfs.plugin` revision 5 implements Smart Copy, Grow and Shrink for RDB DosType
PFS/3. It requires matching 512-byte sectors and filesystem blocks
with two reserved sectors. Smart Copy requires equal-sized partitions.
The plugin returns a Smart Copy plan and rechecks its source fingerprint
during `STAGE`. Dolly compares the copy ranges after approval and the
plugin verifies the allocation fingerprint on the destination. For both
compact and super-index layouts it validates the reserved bitmap, checks
that bitmap indexes and pages are marked allocated, and checks for
postponed operations in any root extension. The fingerprint includes the
reserved bitmap and any root extension. For a
volume with stored geometry, the module verifies both RDB endpoints,
stages the destination geometry in the root extension, and includes the
extension in read-back verification. The host still receives the
original source fingerprint in PLAN and STAGE. The PFS/1 signature on disk is shared by PFS variants, so the module probe
defers identification to the RDB.

Dolly identifies PFS/2 from its on-disk root before selecting a write
plugin and opens a read-only allocation review. It does this even when
the RDB advertises PFS/3 and the filesystem blocks are 512 bytes.
The PFS/3 module's write operations require the standard PFS/1 root.

The PFS/3 module advertises a standalone resize preview in slot 0. Its
writable resize path stages a read-only view, reports allocation limits
and handles supported stored geometry and qualified deleted-file cleanup. It rechecks the approved plan before staging for the transfer
and verifies the destination metadata after writing. Dolly retains its
native volume naming and mounting paths.

`sfs.plugin` implements Smart Copy for SFS/0 and SFS/2 with
512-, 1024-, 2048- or 4096-byte filesystem blocks. Both require equal
partition sizes and 512-byte device sectors. The module validates clean
transaction metadata, relocates both root blocks when the physical
offset changes, and verifies the resulting allocation fingerprint on the
target. The module advertises a standalone read-only preview in slot 0
and handles Grow and Shrink with the recycle bin
intact for those block sizes. SFS/2 resize allows at most one RDB
preallocated end block on either partition. The module reports projected
free space and bitmap placement, restages the approved plan, and verifies
the target. For a shrink blocked by verified recycled file data, the
module qualifies direct omission and validates the optional offline
purged working image. Dolly presents the recovery choices and opens the
working file.

For bounded Alpha 13 OFS/FFS, PFS/3 and SFS shrink with relocation, the native caller passes
`DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS` in `recovery_choice` on SHRINK PLAN
and STAGE only. It guarantees separately selected units on one driver and
retained source and destination protection around the transfer. This is
not a recycle recovery choice; the ABI-11 layout is unchanged and old
callers cannot enable the new mode. Different-driver aliases and same-unit
partition relocation are outside this approval, even if the partition
coordinates look disjoint. Ordinary non-relocating resize is unchanged. A relocation plan sets both
`DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK` and `DOLLY_PLUGIN_REQUIRE_READBACK`.
PFS/3 and SFS bind review and staging via an exact source/projection
stamp and verify the complete target payload digest. OFS/FFS revalidates
its selected plan and destination metadata and uses common exact byte readback.
See [SFS relocation QA](ALPHA13_SFS_RELOCATION_NATIVE.md).

Dolly retains basic read-only PFS and SFS allocation analysis. OFS/FFS,
PFS/3 and SFS Smart Copy and writable resize require their matching
modules. The main window uses the DosType learned in the partition picker to show
missing capabilities before Start. When partition sizes are known it
selects the corresponding grow, shrink or equal-size Smart Copy
capability. Dolly checks the live RDB before starting and still offers
basic read-only allocation analysis for PFS and SFS when no matching
write module is installed. Ordinary
sector copy and imaging are available without filesystem modules.
Dolly still owns SFS working-image export and keeps the native volume
naming and mounting paths.

The native linker drops unused PFS/3 and SFS planner sections from Dolly's
executable. The plugin and host test builds retain the shared algorithms.
Endpoint safety and shared RDB compatibility checks remain in Dolly.
Disk Vet and filesystem-specific repair actions have no entries in ABI 11.

The normal `ffs_bitmap_analysis` test exercises the actual OFS/FFS plugin
entry with a generated fixture. For an optional file-based repeat, build against the
same host BlockSource used by the normal tests (assertions must be enabled):

```sh
cc -std=c99 -O2 -Wall -Wextra -Wpedantic -Werror -Iinclude -Iamiga \
  tests/test_ffs_relocation_grant_host.c amiga/dolly_ffs_plugin_runtime.c \
  src/dolly_ffs_relocate.c src/dolly_ffs_analyze.c src/dolly_ofs_ffs.c \
  src/dolly_ffs_findings.c src/dolly_format.c src/dolly_relocation.c \
  src/dolly_relocation_view.c src/dolly_vet_ffs_engine.c \
  YOUR_HOST_BUILD/libdollyblock.a -o ffs-relocation-grant-host
./ffs-relocation-grant-host DOS3-source.hdf
```

The host PFS/3 test documented in [the writer notes](ALPHA13_PFS_RELOCATION_WRITER.md)
covers the same old-host and lost-grant refusal; both tests also stage an
ordinary growth operation without a grant. The native OFS/FFS probe checks
refusal at PLAN and STAGE as well as approved projection/readback.
