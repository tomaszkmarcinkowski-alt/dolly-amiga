# Reference-assisted Unformat to a new HDF

Open **Disk Vet → Unformat**, select **File**, and choose the current
SFS/0, SFS/2 or PFS/3 single-partition RDB HDF. Select **Actions...**,
read the warning, and choose a trusted whole-disk HDF from before Quick
Format. Dolly checks the partition identity, empty post-format state,
and full byte-by-byte differences; no unsupported changes can be
accepted. The verified proposal shows how many metadata sectors differ.
Save to a new filename on a different volume from both inputs. The
native workflow currently supports files smaller than 2 GiB.

Dolly never opens either input for writing. It verifies staged writes,
closes and reopens the stage read-only, checks the entire result against
the trusted reference, and audits the result again. Cancel or failed
verification removes the stage. An existing output is not replaced.
These are not scan-only or in-place repair modes. A trusted pre-format
image is mandatory. Host-only commands for individual variants remain
available under the separate reference documentation.

## Qualification

The MC68000 executable
`3007b23dd73a76398513689be75f0203ef076c548c120d31feb7b21b7c715ea9`
restored SFS/0, SFS/2 and PFS/3 from genuine native Quick Format fixtures
via the GUI in WinUAE on each of AmigaOS 3.1 and 3.2. All six staged
images matched their independently retained pre-format HDFs byte for
byte; the six independent input HDF hashes remained unchanged.
The trusted reference SHA-256 values were:

| Variant | SHA-256 |
| --- | --- |
| SFS/0 | `05717542743a8f3b1d760f4f27a5a0a6ef1df97d15bcf860bd03b65b1ab148d5` |
| SFS/2 | `5a77859aeaf9ddc0f483c26737e0d46c266c62ef8255c819fb1cc309c3cb631a` |
| PFS/3 compact | `96b8fbf0249cf7ba4b6c81dd6ae590a0465d82711ede9a21e491b7822bdc3e20` |

PFS/3 was additionally cold-mounted read-only in WinUAE 3.2 using the
native PFS handler; all 24,576 bytes of `Ref/Ref.bin` matched the control.
SFS/0 and SFS/2 output comparisons prove exact reconstruction; this run
did not separately cold-mount those two results. The integrated host
suite passed; the SFS native-fixture host matrix exercised 20 additional
refusals, including both actual post-format writes. This is not a
claim of physical-Amiga or AmigaOS 2.x testing.
