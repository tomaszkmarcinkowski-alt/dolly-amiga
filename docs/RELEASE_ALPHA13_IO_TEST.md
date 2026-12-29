# Dolly Alpha 13 I/O Test 13.3 — test candidate

**Not a stable release.** Alpha 13 Hotfix 1 is the base; the previously
delivered 13.2 I/O test and the error-classification correction are integrated.
The MC68000 / AmigaOS 2.04+ build is retained. The package includes all six
native plugins, seven catalog languages with the existing AmigaPL, ISO-8859-2
and X-ATO-E2 variants, Polish catalog helper, license, selected documentation,
and the existing approved GlowIcons tool icon plus Standard/MagicWB variants.
Built-in graphics/resources remain in the executable.

## Changes / Lista zmian

- Settings → I/O: **Retries** (0–255 extra tries, default 1) is global for
  device reads, including Surface Scan. No independent scan retry field.
- **Continue on I/O error**, default off, permits approved raw image creation
  and raw sector copy to replace an established unreadable media sector with
  zeroes, after the configured retries. Preserve exact offsets, good sectors,
  and a saveable log of the absolute LBA ranges replaced.
- Confirmed sector/header failures and current SCSI medium error sense on the
  existing qualified direct READ(10) path are distinguishable from transport
  errors or ambiguous status. No zeros for DMA, parity, phase, unknown errors,
  short raw-device transfers, hardware/deferred sense, or contradictory
  transport status. Retry ambiguous reads, then abort if persistent. Unavailable
  device, invalid address, media change/reset and definitive fatal errors stop
  immediately. Surface Scan does not report ambiguous errors as bad sectors.
- No blind write retries or changes to strict filesystem repair, Smart Copy,
  resize or checkpoint revalidation. Damaged output is not a verified backup.

- Globalna liczba ponowień odczytu (0–255), także dla Surface Scan.
- Opcjonalne kontynuowanie po potwierdzonym błędzie sektora; w miejsce
  niemożliwego do odczytu sektora wstawiane są zera, z zapisem LBA w logu.
- Błędy transportu, sterownika, niejednoznaczne statusy lub zmiana nośnika
  nie są podstawą do zerowania. Zapis i naprawa metadanych nadal kończą
  operację po błędzie.

Some physical SCSI drivers return a generic error without trustworthy sense.
This test candidate stops rather than fabricate data in that situation. The
existing direct READ(10) route is limited to qualified UAE IDE; it does not
introduce generic SCSI autosense support for physical controllers. Do not mix
test-version Dolly and older diagnostics plugins. Older binaries may reject a
transfer checkpoint containing the new ambiguity status.

## Qualification

The reconstructed 13.2 baseline reproduced a false successful 2048-byte read
when a fake Exec controller returned HFERR_SelTimeout at the third sector.
It read 8 times (4 retries) and zeroed a sector. The fixed candidate stops
after 2 reads with a valid 1024-byte prefix, 0 retries and no fabricated bytes.
A sector-checksum error under the same conditions preserves all 1536 good bytes
and zeroes only the 512-byte failed sector. The regression uses actual native
read adapter and salvage core against a fake Exec API beyond the 4 GiB boundary.
Tests include 19 device status codes and 7 direct SCSI situations, plus
Surface Scan retry/abort and DLRP checkpoint format coverage.

96/96 host CTest checks pass; MC68000 cross-compilation is qualified.
Physical SCSI, AmigaOS runtime, GUI and WinUAE execution of 13.3 remain pending.
Do not infer physical-device correctness from the mock tests.

## First test

Unpack into a new drawer. Preserve the prior build and preferences. To use
a separate prefs file, from the new drawer:

    Copy ENVARC:dolly.prefs to ENVARC:dolly-io-test.prefs
    Dolly PREFS=ENVARC:dolly-io-test.prefs

If the original prefs file does not exist, omit the Copy. Initially set
Retries to 1–3. Test imaging a known disposable copy and then the damaged
source read-only, save the I/O log and never rely on zero-filled output as a
complete backup. The regular Alpha 13 documentation remains applicable except
for the differences listed here.

[Installation](INSTALLATION.md) · [I/O behavior](AMIGA_IO.md) ·
[Localization](LOCALIZATION.md)
