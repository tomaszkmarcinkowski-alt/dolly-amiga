# Disk Vet module size study

Unpublished experiment on top of `84f7f1b`. Focus: reduce the total
size of the SFS/PFS binaries without widening repair or slowing the
scan. OFS/FFS, the guarded writer and the installed module ABI are
unchanged in the direct-call variant.

The link map showed that the strict SFS root audit called the generic
allocation dispatcher even though its DosType was already known. This
retained `probe_pfs` (12,816 code bytes in A) and dependent copy
helpers in the audit module, although the PFS arm could not be taken.
Dolly already included those routines for copy/mount workflows.
B calls the existing strict `probe_sfs` directly, still re-reading
both roots and preserving the same validations, limit messages and
scratch allocation. The PFS audit continues to use its original audit
routine. The B native main executable was the same size as A.

| Variant | `disk_vet.plugin` bytes | Change from A | Main + module vs. pre-module main |
|---|---:|---:|---:|
| A: original, `-O3` | 121,860 | 0 | +50,656 |
| B: direct SFS probe, `-O3` | 105,912 | -15,948 | +34,708 |
| C: direct, `-Os` on both audit source files | 75,844 | -46,016 | +4,640 |
| D: direct, `-O3 -fno-inline-functions -fno-inline-small-functions -fno-partial-inlining` on both | 94,368 | -27,492 | +23,164 |

Sizes are native development builds, not the full distribution ZIP.
Main binaries: 793,220 B before extraction, 722,016 B after.
Individually deflating these files with level 6 (without headers)
yields deltas vs. the pre-module main of +24,561 B (A), +16,597 B (B),
+1,530 B (C) and +9,061 B (D). Removing all symbols saves roughly
1 KiB in each module; it does not explain the regression.

## Reproduction

Build the optional `dolly-vet-module-bench` target with the native
MC68000 SDK. Use the same probe binary for A–D and put each candidate
in its own `PROGDIR:Plugins/disk_vet.plugin`. Run with
`Stack 200000` and arguments `IMAGE PARTITION REPEATS`.
The probe measures Amiga E-Clock time through filesystem discovery,
LoadSeg, audit and UnLoadSeg (not GUI rendering), and reports outcome,
issue count, bytes read, candidate count and a hash of the diagnostic
messages. C and D change compiler options only on
`src/dolly_vet_audit_engine.c` and `src/dolly_allocation_probe.c` in
the module, not Dolly or the checksum routine.

Use the PFS multi-partition fixture (partition 2, mismatched counter),
the SFS/2 historical-catalog fixture (partition 2, 128 sectors), and
the large SFS/2 historical-catalog fixture (partition 1, 15,872
sectors). These are read-only runs on synthetic test images. B passed
54/54 host tests and all four variants passed the native module fixture
suite on AmigaOS 3.2. No physical hardware or OS 2.x execution.

## Shared-host alternative (size only)

A separate experiment reuses Dolly's strict SFS root/bitmap probe
through a borrowed read-only callback. At `-O3` it builds a 98,148 B
module and 724,364 B main: +29,292 B compared with the pre-module
main, or 5,416 B less than B in total. It increases the core by
2,348 B and requires a new Disk Vet request layout. This alternative
was measured at build time only, not qualified in WinUAE. For that
small gain, prefer B's unchanged interface and smaller core.

## Timing observations

| Emulator workload | A | B | C | D |
|---|---:|---:|---:|---:|
| OS 3.2, 68030/JIT, SFS/2 large, three trials, median, ms | 205 | 218 | 210 | 208 |
| OS 3.2, 68030/JIT, 32 small PFS/3 audits, three trials, median, ms | 96 | 95 | 99 | 99 |
| OS 3.1, PAL 68000 real speed, 12 small SFS/2 audits, first batch, ms | 22,308 | 22,280 | 24,463 | 24,290 |
| OS 3.1, PAL 68000 real speed, 12 small PFS/3 audits, first batch, ms | 4,368 | 4,321 | 4,629 | 4,614 |

On 68030 the SFS samples in milliseconds were A 205/208/204,
B 218/225/206, C 220/208/210 and D 208/208/208. The timing
does not establish that the 13 ms median difference with B is
repeatable (same workload, few very short samples). On the first
stock 68000 batches B was within 1.1% of the original on both
fixtures; C was slower by 9.7% in SFS and 6.0% in PFS.
The diagnostic hashes and read sizes agree within each workload.
The smaller binaries C and D do not justify slower stock 68000
diagnostics as the default. Keep the existing optimization settings.

## Final 68000 check and decision

AmigaOS 3.1, PAL MC68000 at real speed, one full historical SFS/2
audit per variant on the same 15,872-sector HDF: A **150.278 s**,
B **150.160 s**. Both inspected 8,146,944 bytes, reported two issues
and eight catalogue rows, and produced the same diagnostic hash
(`28287a30`) and outcome. This single paired run shows no material
difference, not a speedup. Adopt B with the existing `-O3` flags as
the baseline; leave the smaller compiler variants experimental.
