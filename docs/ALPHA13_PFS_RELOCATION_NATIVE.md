# Alpha 13 PFS relocation: common lane and native QA preview

Historical prototype notes. Current default (writer) and the separate
QA-only preview toggle are described in [the writer notes](ALPHA13_PFS_RELOCATION_WRITER.md).

The stock selected-partition clone lane reaches
`amiga/dolly_pfs_plugin_runtime.c:resize` with
`DollyPluginRequest` carrying the locked source reader, byte extent,
physical source and destination starts, sector sizes and I/O geometry.
Its PFS plan API is `dolly_pfs3_plan_resize`,
`dolly_pfs3_restage_resize`, and `dolly_pfs3_verify_staged_resize`.
Normal PFS shrink still uses its existing path unchanged.

An MC68000 **QA-only** build can set
`-DDOLLY_QA_PFS_RELOCATION_PREVIEW=ON` (default OFF) and build
`dolly-pfs-plugin`. Only a selected-partition shrink blocked solely by
an occupied tail with individually validated RDB cylinder extents is
eligible. The private projection only returns verified extent/block
counts. `DOLLY_PLUGIN_PLAN` preserves `write_ready=0`; render shows
the read-only QA finding. No preview view is carried into the transfer
lane, and `DOLLY_PLUGIN_STAGE` explicitly refuses a relocation preview
even if accidentally invoked. Preview and PLAN close all owned
wrappers while leaving the common source reader open. The sector
bounce guarantees aligned 512-byte I/O without crossing the selected
volume's bounds (same issue exposed by the stock OFS/FFS native pass).
Physical source/destination geometries are checked in the plugin,
not inferred from a normalized zero-origin PFS reader. The private
projection still refuses stored geometry, history and unsupported scope.

## Stock GUI qualification recipe

1. Build the unchanged Alpha 13 native GUI and replace only the PFS
   plugin in a disposable QA package. Keep both plugin binaries/hash
   manifests. Use the independent PFS3AIO-created fixture recipe in
   [proof notes](ALPHA13_PFS_RELOCATION_PROOF.md), not a boot or office disk.
2. On AmigaOS select two disposable RDB PFS/3 partitions, both starting
   at nonzero LowCyl, with 512-byte sectors/blocks, two reserved sectors
   and one sector per block. The source must have a verified owned
   extent beyond the target and usable allocated-map holes below it;
   target must end on a whole selected cylinder.
3. Preview Shrink/Clone. Expect a verified whole-extent count, the
   original occupied-tail blocker, and no Start/write approval. Cancel;
   verify both HDF hashes unchanged. Repeat a known-invalid metadata
   case and an aligned request with no eligible move; neither may show
   a successful relocation finding. Source/target must not alias;
   even a successful preview is not write authorization.
4. Save the findings and source/target geometry/read logs. Repeat on
   the final application branch after integration. Do not mount an
   image that is the currently scanned source.

## Before write integration

Promote the projection to an explicit plan variant, not a bypass of
the existing occupied-tail guard. Bind an immutable reviewed descriptor
to the locked source device/unit/epoch/extent and distinct approved
destination RDB partition; compare complete deterministic moves,
allocation/metadata fingerprints and staged projection on restage.
Use common transfer readback and the OFS/FFS branch's
`DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK` (bit 8) so
`DollyRestoreTransfer` reads before first write. Verify the destination
against the staged result and independently audit the mounted-closed
filesystem after copying. Retain the host proof's stronger distinct
target tests as regressions, but do not transplant POSIX inode/flock
semantics to UAE or physical Amiga devices. A stored-geometry adapter
must keep the physical partition origin separately, use validated RDB
geometry to rebase the root extension via the existing resize API,
and check the target extension on readback; never accept an unchecked
zero-origin overlay as evidence. Nothing in this QA option enables
relocation writes or changes the default application behavior.
