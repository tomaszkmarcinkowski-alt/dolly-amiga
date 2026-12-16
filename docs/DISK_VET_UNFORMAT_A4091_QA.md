# A4091 qualification for Disk Vet Unformat

This is private QA only. No driver from this study is in Dolly's package.
The A4091 name, version and a successful OpenDevice are **not** a
production capability. There is no native write authorization yet.

## Source and build baseline

- [A4091 source, fe7162b](https://github.com/A4091/a4091-software/tree/fe7162b9193184e2ebb482029ab228d6ff893293),
  mounter `560ff266` and salvador `bf562ffc`; inspect notices per file,
  including the imported SCSI stack, before distributing any derivative.
  Nothing is vendored into Dolly.
- Unmodified A4091 C driver built as a private `42.99-qa` with GCC
  16.2.1. Packed into the project's released v42.39 A4091 no-driver ROM
  with its own romtool; this is a mixed test ROM, not a released firmware.
  romtool validates its signature and driver placement. This does not
  substitute for booting WinUAE. No firmware is flashed.
- A separate [official v42.39 release](https://github.com/A4091/a4091-software/releases/tag/v42.39)
  ROM is the untouched baseline. SHA-256:
  `e71290b73c5b0e7f2fc1d49ab50744b2569c00e804d5b10d16aaba9aade54a4e`.
  Mixed ROM SHA-256:
  `d9368d0df136c23d44e4cf0acc71b471b378b20694388756113bdcddc2dc8d95`.
- Dolly's explicit private target `dolly-a4091-read-qa` compiles for
  MC68000 with warnings-as-errors. It sends only CMD_READ and verifies
  RDSK at LBA 0 and DOS/1 at LBA 16; the caller names one SCSI target
  (no discovery sweep). Use only on the synthetic test profile. Its
  SHA-256 is `129630ebd45faaa7a2336b99f42e7bd2644bd795e591c8d2a2e3f427b4def0ce`.

## What must be protected

- Most I/O enters via [drv_begin_io](https://github.com/A4091/a4091-software/blob/fe7162b9193184e2ebb482029ab228d6ff893293/device.c)
  and is processed by the controller task. Normal, format, extended,
  64-bit/NSD and SCSI-direct I/O enter
  [cmd_do_iorequest](https://github.com/A4091/a4091-software/blob/fe7162b9193184e2ebb482029ab228d6ff893293/cmdhandler.c).
  Media-change registration also has immediate paths. An admission
  check at the port is insufficient: wait for an idle command/DMA
  state including outstanding, stalled, continued and completion
  requests before granting a lease; recheck deferred paths and attach,
  close, resets, media changes and aliases. Do not equate unit-number
  spelling with target/LUN or per-handle ownership.
- Upstream CMD_UPDATE acknowledges without issuing a hardware flush.
  Require a separately gated, verified SYNCHRONIZE CACHE or equivalent
  supported by the drive; reject unknown support and any failed flush.
  Bind authority to the controller's actual target/media identity and
  the exact approved partition. A unit, geometry, firmware string or
  successful INQUIRY is not enough. Keep all unqualified controllers
  denied.
- First use a read-only HDF at a single target in a disposable WinUAE
  profile (no pass-through, no duplicate mapping). Compare whole
  image SHA-256 before and after boot/probe. Start with stock ROM
  and repeat with the separately built firmware. A subsequent
  private dry-run gate must reject competing mutation and direct
  commands without *either* client writing. Only then qualify a
  guarded write on a disposable copy under the existing ABRT rule
  (selected partition; no PART/RDB writes; restore DosType last).
  Physical controllers, cold resume authorization and I/O durability
  remain separate qualifications.
