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
The integrated host suite passed; the SFS native-fixture host matrix
exercised 20 additional refusals, including both actual post-format writes.

### Independent SFS readback after cold start

The two actual SFS GUI outputs produced on AmigaOS 3.2 were cold-mounted
separately in WinUAE on each of AmigaOS 3.1 (dos.library 40.3) and 3.2
(dos.library 47.30). WinUAE was configured to attach the HDF read-only
over IDE. Each session listed 10 files and copied all 10 with AmigaDOS
to a separate output directory. Dolly was not involved in the readback.

| Payload on the recovered volume | Size | Matched in all four mounts |
| --- | ---: | --- |
| `Marker.bin` | 33,000 bytes | SHA-256 `93424adbea0d11338455f50f725d08072cbe0d1598d0c18ab6f67e2708d62b44` |
| `OldBlock.bin` | 1,572,864 bytes | Exact original payload, SHA-256 `df2c52c3cd1c0bc5c226048ad93a7224c72132dbdaa5df77e0d772f1d0e71578` |
| `OldTree/Ref00.bin` through `Ref07.bin` | 32,768 bytes each | All eight exact copies of the original shared test payload, SHA-256 `46c24654ed1ec8ad1fd8021f57bfa7680abef1c1e068959111b81c1fe45f4bbb` |

Both entire HDFs still matched the trusted images byte-for-byte after
the four mounts. This qualifies the new-image readback, not in-place
writing, enforcement of guest write protection, physical Amiga hardware
or AmigaOS 2.x.
