# Alpha 13: PFS/3 smaller-target relocation

The stock PFS plugin supports a bounded source projection when the existing
shrink planner refuses **only** because a verified whole file extent crosses
the destination boundary. The original source opens read-only, and the
existing Clone & Resize transfer controls the destination write lock,
partition selection and overlap guard. The plugin never owns a writer.
This does not make same-volume relocation or defragmentation writable.

- PLAN approves only a complete, unambiguous ownership census; it hashes the
  entire original selected partition and the entire projected destination.
- STAGE checks both selected RDB geometries and the original source hash,
  replans, and checks the move counts and projected hash before handing a
  view to transfer. The ordinary endpoint/RDB rechecks still run.
- SOURCE_PRECHECK and READBACK are mandatory through the common transfer.
  VERIFY reads the exact destination length through the selected endpoint,
  verifies its complete SHA-256, and audits the output through a sector
  bounce adapter. The normal PFS same-size/growth paths are unchanged.

Limits: separate selected units on the same driver, RDB-selected
whole-cylinder partitions with nonzero LowCyl,
512-byte sectors/blocks, two reserved sectors, <=16384 source sectors (8 MiB),
compact/super-index PFS/1 structures within PFS/3, and no active deleted-file
history or stored geometry. Extents are moved as whole runs, never split.
Larger/ambiguous layouts stay refused. The existing QA preview toggle
explicitly switches this particular relocation path back to read-only.

## Validation

Build MC68000 normally, without the preview toggle. On the host, compile the
actual plugin entry point with host BlockSource and an aligned-only I/O mock:

```sh
cc -std=c99 -O2 -Wall -Wextra -Wpedantic -Werror \
  -DDOLLY_PFS_RELOCATION_WRITER -DDOLLY_AUDIT_PFS_ONLY \
  -Iinclude -Iamiga tests/test_pfs_relocation_plugin_host.c \
  amiga/dolly_pfs_plugin_runtime.c src/dolly_allocation_probe.c \
  src/dolly_pfs3_resize.c src/dolly_format.c src/dolly_relocation.c \
  src/dolly_relocation_view.c src/dolly_sha256.c \
  YOUR_HOST_BUILD/libdollyblock.a -o pfs-relocation-host
./pfs-relocation-host synthetic-preview-source-rdb.hdf expected-volume.raw
```

The optional output is the raw **target partition** (not the whole HDF).
For the current synthetic test image, the 4000-sector oracle SHA-256 is
`291f1d078852e21928ef3746cdadda48d7d38c3b27d723882cdf26fb3373f16c`.
This tests PLAN/STAGE/VERIFY, not the native transfer or PFS3AIO mount.

For native QA use two disposable, separate WinUAE RDB images, host-source
read-only and no PFS automount before transfer. Select source PFS/3 cylinder
1–128 and target 1–125 (32 sectors/cylinder) in Clone & Resize. Check Cancel
first and compare complete image hashes. Then Proceed, re-extract the full
target partition, compare to the oracle, compare all sectors outside the
partition, and verify the source hash again. The synthetic image primarily
exercises metadata; an independently formatted PFS3AIO fixture with an
actual relocated file must also mount and pass file readback before release.

### Independent fixture preparation and scope growth

The offline format kit supplies a blank 4096-sector PFS/3 RDB image,
a separate 3456-sector target, and three deterministic binary files.
In WinUAE only, use the supplied QA PFS3AIO executable with the default
deleted directory disabled, explicitly mount the blank partition, then
quick-format it. Copy `head.bin` (64 KiB), `filler.bin` (1664 KiB),
and `tail.bin` (64 KiB), in order. Delete only the filler and let the
handler flush before closing. By design, contiguous sequential allocation
puts the start of tail.bin beyond the target once reserved blocks are
included, but verify from the actual image instead of assuming this.
Then cold boot with no automount for Dolly's source/target run. For an
oracle from the native source, pass `108` as the fourth argument to the
host test (after the output RAW path). After transfer mount only the
disposable result and export head.bin and tail.bin to compare SHA-256 with
the supplied originals. A QA image formatted with this custom no-history
default is not a stock PFS3AIO default-format workload.

The 16384-sector limit is a qualification/performance bound rather than the
logical block-format limit. The current ownership auditor allocates a
bitmap of one bit per data block, and reads all allocation-map regions;
the plugin performs full source and projection SHA-256 passes at PLAN
and STAGE and full target SHA-256 at VERIFY. Before raising the cap,
measure CPU time and peak allocations on MC68000/020; prefer chunked
progress/cancellation and a windowed/extent-based audit over innocent
constant increases. Repeat native tests with more bitmap/index pages,
fragmented whole extents and an over-cap refusal. A practical release
also needs the stock-formatter deleted-directory case qualified; current
writer does not silently discard history.

### Native qualification recorded

WinUAE on AmigaOS 3.2 and the ordinary Alpha 13 MC68000 GUI/plugin:
the synthetic 4096→4000-sector source passed both Cancel with unchanged
complete images and a full verified transfer. The independent PFS3AIO
live-file source described above also passed 4096→3456 sectors, with a
128-sector file extent moving from relative sector 3745 to 386. The
finished target matched the complete host oracle, and the complete source
and all bytes outside the target partition were unchanged. On cold boot
with the former source detached, the PFS3AIO handler mounted a separate
copy of exactly that result and AmigaDOS extracted both 65,536-byte files
byte for byte. This used the test format configuration without deleted
history; it did not qualify physical hardware or broader PFS layouts.

The final `b7db669` host/plugin pair, which refuses relocation requests
without the explicit guarded-transfer grant, reproduced both writes on
fresh disposable images. The live-file clone matched the earlier complete
target and left the complete source and every sector before the selected
partition unchanged. It cold-mounted as `PFSAlpha13` with no source
attached and zero errors. AmigaDOS exported both 65,536-byte files, matching
their original SHA-256 sums, including the relocated tail file.

### Larger PFS3AIO fixture

A disposable 512-cylinder (16,384-sector) RDB-selected volume was formatted
in WinUAE with the same PFS3AIO 20 QA handler and deleted history disabled.
The retained files are 64 KiB each; a temporary 7 MiB filler put the tail
outside the 432-cylinder target. The actual plugin host test on that source
passed PLAN/STAGE/VERIFY, refused source and target-geometry drift and
rejected a corrupt readback. Run the same host plugin command with arguments
`SOURCE EXPECTED.raw 432 512`. Expected target partition SHA-256:
`5f15f9b7596db618a30ca6264788962d24ef622bfe96756a352ea2a33e3abdef`.
The MC68000 plugin built; native Clone & Resize transfer and detached
mount of this larger projection are distinct tests.

For the opt-in relocation path the PLAN progress reserves the first 15%
for allocation inspection, then advances during both linked byte
digest passes over the source and relocation projection. STAGE reports
a new 0–99% sequence during its repeated digest passes; only a verified
PLAN or STAGE reports 100%. Values sent through the existing plugin
callback remain ordinary percentages. Verification, approval and write
ordering are unaffected. This is progress reporting, not an increase
in the checked volume-size limit or a reduction in verification time.

### Native 8 MiB result

The stock `bf9fd84` MC68000 GUI with Kickstart 47.115 in visible
WinUAE, maximum emulated CPU speed and no FPU/JIT, ran the independently
formatted PFS3AIO 20 fixture (deleted history disabled). Cancel kept
both complete images unchanged. Proceed cloned 16,384 → 13,824 sectors,
relocating one 128-sector extent from relative LBA 15,329 to 962. The
full output matched the independent SHA-256 oracle
`53a9c955e9a8dd35de07f9a9bcc86ad5dd7d2f2bdbc9247c1982fd2bf4f238ff`.
The original source and all bytes outside the selected destination
partition were unchanged. A cold mount of a detached read-only copy
reported zero errors and recovered both 64 KiB files byte for byte.

Measured wall-clock time in that profile was 39.1 seconds to Warning
Review and 75.1 seconds after Proceed through final validation. These are
emulator timings, not physical throughput. Later progress-only changes
report PFS planning and staging digest progress without changing the write
or verification rules; production host callback tests are now part of
CTest. No real-controller, default deleted-history, or higher capacity
claim follows from this result.
