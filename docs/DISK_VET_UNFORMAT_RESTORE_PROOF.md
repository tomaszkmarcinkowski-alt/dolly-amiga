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
