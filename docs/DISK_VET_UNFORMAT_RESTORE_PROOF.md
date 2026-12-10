# DOS/1 Unformat: restore file and proof of selection

The restore file is an IFF `FORM DURF`, separate from Dolly's
`FORM DOLY` disk image. It uses four-byte chunk IDs, big-endian
32-bit lengths and even-byte alignment. The v1 writer emits `HEAD`
(version, engine, original DosType and target extent), `PRE0` and
`END0` (original and final sector 0), `TXN ` (transaction), and
`SHA2` (SHA-256 of all preceding bytes). Dolly's v1 reader requires
that exact layout, lengths and digest. `SHA2` detects damage; it is
not an authentication signature.

## Why comparing the IFF to itself is insufficient

The test `single_iff_provenance_case` uses the ordinary planner to
prepare two different file selections against the same target and
trusted pre-format reference. It starts only the first and stops
immediately after the ABRT write, with no metadata changes. The
stopped disk is byte-identical to the original except for ABRT. The
first packet verifies; the second refuses with zero writes when
compared with the independently kept first packet. Changing only the
proof input to the second packet makes its read-only check pass too.
Both valid plans fit the same observed state. Neither the digest nor
the old image identifies which selection the user originally approved.

## Ways to use one IFF

- **Preserve exact Resume semantics:** replace the second full file
  with independently retained SHA-256 of the originally approved IFF;
  do not accept a digest computed from the same untrusted file as
  evidence. Keep the existing rederivation, partition checks and
  write order. How to capture, retain and present that digest without
  adding friction is a separate UX decision.
- **New review and approval:** a single IFF and trusted image can
  supply a proposal for a fresh read-only review of the exact selected
  paths and target, followed by explicit approval. It must not be
  presented as proof of the earlier selection. Do not relax the
  current structural, on-disk prefix, reference and write checks.

No production behavior changes in this investigation. Copying a
suspect IFF to a second location after the fact is likewise not
independent proof of the original selection.

## Implemented DOS/1 option

For a native DOS/1 Stop, after saving and verifying the IFF, Dolly
offers to save a separate `.sha256` approval via ASL. The approval is
65 bytes: lowercase SHA-256 of the entire IFF, followed by LF. The
reader also accepts uppercase, no terminator or CRLF. The fingerprint
and IFF must reside on different volumes; a fingerprint recomputed
from an IFF of uncertain origin is not proof of the prior selection.

Native Resume accepts either this fingerprint or the original
two-IFF workflow. The original pre-format image, target checks,
explicit write confirmation and sector ordering are unchanged.
HDF-to-HDF Resume/Undo still uses the previous approval-copy path.

WinUAE / AmigaOS 3.2: started with a disposable copy of the previously
stopped DOS/1 HDF. A separate incorrect fingerprint was refused
before the write confirmation. Using the retained hash of the
known original IFF on a different DOS volume allowed the normal GUI
to resume, remount CURRENT and read the selected file. The closed
HDF matched the full final oracle `7cfde31e...`. This test prepared
the approval record externally from the previously verified IFF; it
did not exercise saving the fingerprint through the new ASL prompt.
Host tests 76/76 and normal and private MC68000 GUI builds passed.

## Start over without the restore file (DOS/1 preview)

The native Unformat actions for a selected DOS/1 RDB partition marked ABRT
now offer **Check restore file**, **Start over...**, and **Cancel**. Start over
does not open ASL or offer an output image. It uses the existing history scan
and two-list review on the same partition. The exact PART is validated and
inhibited; a read-only adapter presents DOS/1 in place of ABRT only to the
scanner, only at the validated offset. The adapter closes before the result
is displayed. It is not used for write authorization, recovery or file export.
If the current root/allocation structures cannot be audited, the requester
explains why the scan cannot complete; it does not conclude the old files are
gone. A safe new in-place plan for a partially applied transaction without an
IFF remains separate work. The existing checked-IFF Resume path is unchanged.

Host suite: 76/76; the selective transaction test checks bounds, an adjacent
ABRT marker, revalidation of a changed marker, a clean early-interruption
scan with two candidates, and refusal on a damaged root. MC68000 GUI and FFS
plugin built. WinUAE / AmigaOS 3.2 (dos.library 47.30), using read-only test
copies on the native PART path: early ABRT-only interruption reached the
two-list view and Review (only OK, no write or HDF); interruption after writes
reached the Intuition refusal. Full image SHA-256 remained identical before
and after in each case (early `f536e9c0277f…`, partial `30ae60704b3e…`).
No physical hardware was tested.

### Early-interruption in-place restart

A newly selected and confirmed DOS/1 plan can now be applied directly to
that partition when ABRT is the only change from the verified quick-format
state. It needs no previously saved IFF or fingerprint and creates no HDF.
The existing trusted pre-format partition image remains a read-only input
to prove the recovered paths and payload. The review produces a new
in-memory receipt. The writer uses the real device, requires the full ABRT
sector to match that receipt except for the original DosType bytes, rechecks
RDB, reference and sector before-images, and refuses any pre-existing write
prefix. ABRT is already set, so no additional boot-sector write is issued
at the start. The original DosType is restored last. Stop can offer the new
receipt for normal IFF Resume when the resulting partial state is verified.
Previous interrupted writes without an IFF are still refused.

Verification: host 76/76, including missing marker, changed payload, declined
approval, restart refusal after a partial write, normal Resume of that
verified prefix, and full early restart with no persistent receipt. MC68000
build passed. WinUAE / AmigaOS 3.2: Cancel at the final confirmation returned
to the selection; a second review and confirmation recovered DIR/AN. The
full result matched the independently expected image (`7cfde31e741b…`),
only LBAs 512, 576, 577 and 579 differed from the ABRT-only input, and a cold
read-only boot read the exact payload. No physical hardware was tested.

### Restart after a partial metadata write without the old IFF

This extends the early-interruption case to a checksummed, dirty empty
DOS/1 root and exact prefixes of the newly confirmed plan, including prefixes
that already wrote a bitmap page. For scanning only, Dolly previews the
empty root and maps in memory. Planning uses the trusted pre-format partition
image for selected file headers, their ancestors and payload comparison. A
fresh proposal must pass the normal audit and a second check against the
untouched real disk: every changed metadata sector must be exactly the
before or after image in the new plan and already written sectors must be a
contiguous prefix; all other bytes must agree. Neither the old IFF nor its
fingerprint is loaded. A valid checksum alone is not sufficient. A different
selection that does not match the previous writes, a changed payload, or a
sector outside the plan results in refusal. The unrelated case with a fully
rewritten root and ABRT still present is not handled by this branch.

Host 76/76, including interruption after the first dirty-root write, a file
header and the bitmap. MC68000 GUI/plugin built. WinUAE AmigaOS 3.2: on a
disposable copy actually stopped after metadata writes (SHA `30ae60704b3e…`),
Cancel left the selection reusable. The next explicit confirmation, using
only the pre-format reference, completed the plan. Result matched the
independent image byte-for-byte (`7cfde31e741b…`), only LBAs 512, 576 and
577 changed from the stopped image, and a cold read-only boot returned the
exact DIR/AN payload. No physical hardware was tested.

### Finish an already reconstructed DOS/1 filesystem still marked ABRT

Start over also recognizes a checksummed, populated root as a possible
completed reconstruction. The scan again previews an empty root and bitmap
in memory, but the explicit **Finish in place...** option is separate from
the partial-write action. It requires the selected paths, data, and complete
on-disk tree and allocation map to match an exactly rederived plan using the
trusted pre-format reference. Read-only inspection audits the actual final
metadata, not the hypothetical empty view. The final-only writer repeats
the checks under Inhibit and refuses both an incomplete write prefix and a
different complete tree. It only permits writing the selected partition's
boot sector, preserving every byte other than the original DosType. It
does not read an old IFF or create a new HDF.

Host: 76/76, including wrong selection, unexplained bitmap allocation, a
regression to a dirty root after planning, cancellation, and exactly one
boot-sector write on success. MC68000 GUI/plugin built. WinUAE / AmigaOS 3.2:
a disposable copy of the exact reconstructed disk with ABRT reinstated
(SHA `df390f42317a…`) was used for the test. Cancel preserved the selection,
and **Restore DosType** completed on the second confirmation. Only four
bytes differed (offsets 262144–262147), the full image matched the
independent expected image (`7cfde31e741b…`), and a cold read-only boot
returned the exact DIR/AN payload. No physical hardware was tested.
