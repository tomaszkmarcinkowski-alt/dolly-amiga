# Disk Vet: SFS rescue into a fresh image (feasibility test)

The experiment uses the existing guarded `SFSEXPORT` path to extract a
corroborated linked file, then writes **only the extracted payload** to a new
RDB HDF with a freshly formatted Amiga FFS (DOS/1) partition. It does not repair
or reconstruct SFS root blocks, replay a journal, or copy old filesystem
metadata. The source remains read-only. This is a feasibility test, not a
production Dolly command, bulk-copy feature, or SFS filesystem formatter.

## Host results

The existing 8 MiB native SFS/0 and SFS/2 RDB fixtures each have both
partition root sectors zeroed. For each one, the unchanged host `dolly-vet`
entry point exported RDB partition #1, source container block 8, `Marker.bin`.
The original pre-damage reference for each variant is independently retained.
Both exports were 33,000 bytes and matched their original byte for byte.
`amitools` 0.10.1 created fresh RDBs and formatted the DOS/1 destinations.
Each new HDF was reopened read-only, `Recovered/Marker.bin.unverified` was
read out independently, and an FFS consistency check reported "Filesystem is
clean." The extracted payload and the original matched byte for byte.

| Source | Source SHA-256, before and after | Fresh QA image SHA-256 |
| --- | --- | --- |
| SFS/0 | `ae29a41a016110974d3e2c552f2382f67b29540bb033fa151d83a7548f0dc186` | `70ae5019de38ffe80c37d2cc9bfec74b6a950e2cdbcf90337eab15957a552508` |
| SFS/2 | `a991cfc49d957f0a30199ab4046a57c0c1db46b7cd44bdb2111620fcfbcff92b` | `28137de9a07a1a31ace23434eb68e9635bd09618dd09d6608e36fc69bbec056e` |

Both payloads: SHA-256
`93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44`.
The HDF hashes identify this QA run only, because the formatter stores
timestamps. Geometry: 128 cylinders × 4 heads × 32 sectors × 512 bytes, of
which cylinders 0–3 hold RDB metadata and cylinders 4–127 contain FFS. Device
names are `Rescue0` and `Rescue2`; volume labels `SFS0Rescue` and
`SFS2Rescue`. These are full RDB images, not partition-only images.

For **each** variant, the experiment also constructed two otherwise identical
fixtures: a resealed bitmap that marks a linked data block free, and a valid
second NDC index-root candidate in an otherwise free, empty sector. Dolly
refused both because the evidence was conflicting or ambiguous. All four
negative-test source hashes were unchanged. Neither a final payload nor a
partial export remained after any refusal.

## Reproduce

After building the host `dolly-vet` and installing `amitools` into the
test Python environment, run:

```sh
python3 tools/qualify_sfs_rescue_image.py \
  build/dolly-vet /path/to/rootless-fixtures \
  /path/to/sfs0-reference/Marker.bin /path/to/sfs2-reference/Marker.bin \
  /path/to/new-output-directory
```

The fixture directory must have `SFS0-rootless.hdf` and
`SFS2-rootless.hdf` from the existing rootless SFS qualification. The script
expects their known geometry and marker layout. The selected file is exported
with `SFSEXPORT PARTITION=1 CONTAINER=8 NAME=Marker.bin` to an explicitly new
`.unverified` file. No Amiga driver code is run by the host proof. For a real
filesystem with no independent reference, keep the restored filename marked
`.unverified`: coherent metadata does not prove that the payload survived.
An AmigaOS cold mount is separate from the host consistency check.

## WinUAE cold-mount qualification

Both fresh DOS/1 RDB HDFs identified by the hashes above were cold-mounted
read-only in WinUAE on each of AmigaOS 3.1 (dos.library 40.3) and AmigaOS 3.2
(dos.library 47.30). AmigaDOS read back the file independently from each
volume to a separate destination. All four readbacks were 33,000 bytes and
matched the reference SHA-256 above. The full HDF hashes remained unchanged
after both runs. These are native mount and readback results for the fresh
FFS target images; they do not qualify a native SFS writer, a new production
Dolly command or physical Amiga hardware.
