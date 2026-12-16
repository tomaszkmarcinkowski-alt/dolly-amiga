# Alpha 13 SFS smaller-target relocation

The SFS/0 and SFS/2 Clone and resize plugin can now move whole, proven live
file extents when ordinary shrink would intersect them. Dolly retains its
read guard, rechecks both RDB selections before staging, requires an offline
destination, reads the staged extent in full before writing, flushes and
compares every batch, and performs a final full-volume SHA-256 comparison
before verifying SFS metadata. Source payload or metadata changes between
review and staging reject the transfer. No writes target the source.

Relocation requires 512-byte sectors and filesystem blocks, no preallocated
RDB end blocks, and separately selected units on the same driver. A clean
allocation and ownership census must account for every allocated block.
The current limits are 128 live extents, at most eight B-tree leaves and
16 internal nodes within six total levels, and up to 2,097,152 volume
blocks. The operation cannot move fixed filesystem nodes or split extents
and requires an empty recycle directory. Canonical multilevel extent trees
retain their original node addresses and record counts; every changed
separator is derived from the first relocated extent in its subtree.
The host test covers three levels in both variants through plugin planning,
staging and readback verification, and rejects a cyclic branch. The WinUAE
results below cover the earlier shallow-tree fixtures, not the new path.
Ordinary shrink and existing recycle recovery keep their own rules. A
failed relocation preflight does not create an alternate destructive plan.

## Disposable WinUAE QA

Run `tests/prepare_sfs_relocation_native.py OUT CLEAN_SFS0_HDF CLEAN_SFS2_HDF`
on clean native-format reference volumes. This outputs two pairs
`SF0SRC.hdf`/`SF0TGT.hdf` and `SF2SRC.hdf`/`SF2TGT.hdf`. Output files
cannot already exist. Use only a scratch copy of each generated target,
and attach only one pair at a time on distinct `uaehf.device` units. Keep
source HDF read-only. Source and target must not automount. Target's actual
partition is 7,936 sectors for the known images (128 sectors/cylinder);
it begins at LBA 512 and all non-RDB sectors of the unmodified destination
are sentinel-filled. Pass `--neighbor` when generating the fixtures to
put an explicit offline sentinel `GUARD` partition immediately after it.
Source is 15,872 sectors and contains a 64-block
`Ref07.bin` moved on the derivative fixture to relative LBA 7,926.
The original native reference is not changed.

1. In Dolly select the two RDB partitions, then Clone and resize. Confirm
   Warning Review identifies SFS block relocation and its one moved extent.
   Cancel once and compare the entire destination against its initial hash.
2. Repeat and approve. Wait through both source scans and the mandatory
   compare. Read the resulting partition and compare with the hash from:
   `test-disk-vet --sfs-shrink-proof SF0SRC.hdf 7936` (or `SF2SRC.hdf`).
   This utility computes its own live-ownership census and checks every
   logical file payload before printing the projected partition hash.
3. Separately compare the source and all bytes before and after the
   destination interval (first byte 262,144; end byte 4,325,376). Mount a
   separate disposable copy of the exact result using a matching SFS
   handler; keep the verified result and source detached. Compare
   `OldTree/Ref07.bin` with the respective fixture payload hash.
4. Record SFS/0 or SFS/2 variant, exact build, WinUAE configuration, and
   whether destination mount, payload and guards were all checked. This
   fixture is a host-derived relocation case from a native original; it
   is not evidence that the original ever had a tail extent.

Use stock Dolly and `Plugins/sfs.plugin` from the same build. No opt-in
build feature is needed. The standalone preview harness remains read-only.

## WinUAE results

WinUAE on Windows, AmigaOS 3.2, ordinary Alpha 13 MC68000 GUI (`5bece7a`):
both SFS/0 and SFS/2 with `GUARD` separately passed Cancel (complete source
and destination unchanged) and Proceed (15,872 → 7,936 sectors, one moved
64-sector extent). On the completed write, both full partition hashes
matched their independently calculated oracles. In each run the entire
source and every destination byte outside the selected interval, including
RDB, the neighboring partition and the tail, were unchanged.

| Variant | Finished partition SHA-256 | Cold-exported `OldTree/Ref07.bin` SHA-256 |
| --- | --- | --- |
| SFS/0 | `61d8803b2207bb2bee031d9af2918733249b356e2ba9b8d6a49e2fad3ba698f3` | `18443a1092f2757324f4dd3ede278b65a82e1b9e14d14c866ca194f4c7ae2f7d` |
| SFS/2 | `9467cc80f5dda5221fcb1829e697f6049e271b421d40be394fe0c28aeeead2fc` | `4f9401db1912e5e6e61b0b862befeae506bab8a919e4c7cb2b6c2cc4ee6a4026` |

For readback, WinUAE booted on a 68020 with only a separate copy of the
written target attached; its native SFS handler reported zero filesystem
errors. The relocated 32,768-byte file matched for both variants and all
ten files matched for SFS/2. The tested handler failed to start on 68000;
this does not affect the Dolly copy test, which ran on 68000. Neither run
tested physical media or a real controller.

Final `b7db669` repeated both MC68000 GUI trials on fresh scratch images.
Cancel left both complete images unchanged for each variant. Both approved
runs produced the exact same whole HDFs as the respective cold-tested
results, with the entire source, RDB, `GUARD` and tail unchanged. Whole
output SHA-256: SFS/0 `7839635550bb0569448d1e2272840f141098233ab5a3456c8af678dcf0185ea1`;
SFS/2 `194b5d41d2e3b206877fa820ecfb95eed20d30c070276ea12a5731a63f981811`.
The final SFS plugin binary also matched the earlier qualified one exactly.

## Offline flat volume

`dolly-image shrink-sfs-flat SOURCE.raw NEW_VOLUME.raw TARGET_SECTORS
[RESERVED]` applies the same whole-extent proof to an offline, zero-origin
SFS/0 or SFS/2 volume image. TARGET_SECTORS counts 512-byte sectors;
RESERVED defaults to 2. This does not shrink an RDB disk image in place
and does not create or rewrite a destination RDB. Use a detached input,
not an image concurrently mounted by an emulator.

The output is staged in a private scratch directory alongside the named
destination. Dolly verifies readback and the target resize metadata and
reapplies the full source-identity proof before publishing the new file.
An existing destination is never replaced. The layout and depth limits
above still apply. The test `tests/qualify_sfs_flat_shrink.py` checks the
desktop command with the two established native-derived relocation HDFs
(including the deep-tree derivatives).

Wider 1/2/4 KiB filesystem blocks remain outside relocation. Existing
root validation and ordinary resize accept those widths, but the live
ownership proof also interprets the NDC/BNDC node capacities, OBJC
directory and trailing counters, allocation bitmap windows, and each
metadata checksum. Those readers and the projection must agree at the
actual filesystem block width before enabling relocation. A sufficiently
representative test needs a volume formatted with a matching larger-block
DosEnvec by the native SFS handler, a live extent beyond the new cut, and
an independent cold mount and payload check of the relocated output.
