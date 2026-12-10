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
