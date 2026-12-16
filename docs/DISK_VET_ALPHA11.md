# Disk Vet Alpha 11

Alpha 10 was the internal baseline. This is the chronological Alpha 11
development and qualification record. See “Current image-free coverage and
early Start over” for supported workflows.

| Track | First milestone | Condition for write support |
| --- | --- | --- |
| Selective Unformat, remaining OFS/FFS | DOS/0 read-only plan from an exact pre-format reference; then DOS/2–7 one variant at a time | Validate that variant's names, data ownership, cache or external comments as applicable; qualify ABRT, Stop, IFF Resume and final DosType on disposable images |
| SFS/0 and SFS/2 Unformat | Prove stale/current metadata from independent evidence; preserve the existing export path | Offer in-place writes only when the old layout and exact write set can be rederived; refuse ambiguous or overwritten content |
| Missing SFS main blocks | Compare candidates with trusted geometry and surviving allocation/object trees | Never publish a reconstructed root when two valid histories fit; keep file export available |
| PFS/3 Unformat and missing index pointer | Corroborate the active index and generation with a same-state reference | No pointer update based solely on a plausible detached index |
| DOL-085 | Document driver/version evidence and design the optional external workarounds registry | No speculative overrides, no mandatory driver-specific restriction |
| Batch audit and before/after reporting | Enumerate partitions once, report each independently; compare verified changes in one summary | Batch audit is read-only and never chains repairs; show failures and unresolved items separately |

Unformat without a pre-format image is the current implementation priority
for DOS/0–7, SFS/0, SFS/2 and PFS/3. The final workflow must not require
an HDF or a metadata backup. It may decline an individual write when the
surviving metadata cannot establish ownership, or show independently
recoverable files without guessing about an ambiguous tree. Physical-Amiga
and AmigaOS 2.x runtime tests remain deferred.

| Deferred backlog | Scope |
| --- | --- |
| Optional metadata backup | Create a versioned, optionally compressed recovery file. It can corroborate an Unformat result later, but must never be mandatory. This is separate from the existing IFF for resuming an interrupted operation. |

## First implementation: DOS/0 selective proof

The common read-only planner accepts DOS/0 and DOS/1 with matching DosType.
The existing OFS ownership traversal verifies selected OFS data-block headers,
checksums and chain order in the proposed reconstruction. Host coverage checks
a selected nested file, allocation of selected blocks only, a changed payload,
an incorrect but checksummed owner and a mismatched reference DosType. The
native transaction, GUI enablement and IFF format still permit only DOS/1.

## DOS/0 guarded transaction on host images

The portable DUF1/DURF path now carries and cross-checks DOS/0 in the RDB,
both layouts, the IFF and the boot-sector signature. The DOS/1 encoding
is unchanged. DOS/0 is not accepted by the unguarded executor or native
volatile Apply and Start over. GUI write enablement remains DOS/1 only.

On a host-only two-partition image, DOS/0 stopped at each of five write
boundaries with ABRT still present. Resume and Undo reopened the approved
IFF and produced byte-exact results. The staged image entry point passed
the same path proof and Stop/Resume check. All 24 forward write-failure
injections ran for the OFS fixture; a correctly checksummed IFF with a
mismatched DosType refused before writing. RDB, the neighboring partition
and the payload bytes stayed unchanged. Next: repeat with an actual
AmigaOS-formatted DOS/0 fixture before enabling the native GUI path.

## DOS/0 Disk Vet integration

The ordinary selected-partition path now supports DOS/0 Apply and IFF
Resume under the same geometry, mount identity and Inhibit checks as DOS/1.
A DOS/0 ABRT partition offers Check restore file, not Start over; the latter
still requires DOS/1. Neither the old IFF encoding nor the Abort marker changed.

In WinUAE under AmigaOS 3.2, a disposable native-formatted DOS/0 HDF was
stopped with the GUI after three writes using the pause-enabled QA build.
The GUI exported a 4,524-byte restore IFF. After a cold restart the ordinary
build accepted the independent approval and restored the selected file.
The resulting complete HDF matches the independent host reconstruction for
header 71 byte for byte (SHA-256 af30ef8fdecc6f4f67755f40ef10effc549caedf8a2cf0ce43946bfb7d38774e).

## DOS/0 Start over without the previous IFF

Disk Vet uses the validated RDB PART type to inspect an ABRT-marked
partition. It proposes a new selection against the trusted pre-format
reference and checks the raw on-disk write prefix again before allowing
any write. A complete filesystem follows the one-sector terminal path.

The host suite passed 76/76, including the DOS/1 regression and DOS/0
rejection of unexplained sectors, changed data and a different selection.
On the AmigaOS-formatted fixture, both file selections passed Start over,
Resume and Undo at five guarded write boundaries.

The ordinary MC68000 build (SHA-256
c05a07f56d057903fd3a7e134813bda09b44f82252605f5f853f8f9d4b0d2fa8)
passed three GUI cases on WinUAE AmigaOS 3.2, with no prior IFF:

- ABRT only: changed LBAs 512, 576, 577 and 578.
- Partial metadata: changed LBAs 512, 576 and 577.
- Complete filesystem still marked ABRT: only four DosType bytes changed.

Each full HDF matched the independent reference reconstruction. After
the final read-only cold boot, AmigaOS read the selected file exactly;
the unselected file was not visible. RDB and the neighboring partition
were unchanged. This is emulator qualification, not a physical disk test.

## DOS/2 and DOS/3: international variants, host qualification

The selective planner, guarded transaction, IFF codec and raw-prefix
proof now accept DOS/2 and DOS/3. Original path spelling remains exact
at selection time. Bucket and collision checks use the international
Amiga byte fold (including the accented Latin-1 range, excluding 0xF7).
The initial and final audits still reject unowned allocations; ordinary
bitmap repair policy is unchanged. Directory-cache/long-name formats
remain outside this selective planner.

Host tests exercised accented lower/upper-case names, wrong hash
buckets, case-equivalent duplicates, and the complete guarded
Stop/Resume, Undo and Start over paths for both variants. Each variant
was also formatted and quick-formatted by AmigaOS 3.2 on a disposable
two-partition RDB HDF. On the host, both file selections passed each of
five interruption boundaries, IFF Resume, Undo and Start over. The two
host-generated KEEP results cold-mounted read-only in WinUAE and the
1,200-byte file matched its original bytes.

## DOS/2 and DOS/3: Disk Vet integration

The GUI now uses the core's supported-type predicate for Apply, ABRT
detection, IFF Resume and Start over, so those checks agree for DOS/0–3.
No change to the selected-partition, Inhibit, or reference checks.

WinUAE on AmigaOS 3.2 (dos.library 47.30), using disposable RDB HDFs:
for each variant, selected only DISCARD in the Disk Vet list and chose
Apply in place. The pause-only QA build allowed a real Stop after the
third verified write. The volume stayed ABRT; the Warning checkbox
then opened ASL in save mode and produced a 4,524-byte FORM DURF file
with the correct original DosType and selected header. After restarting,
the ordinary build resumed with that IFF, an independently supplied
matching approval file, and the trusted reference. After another cold
start read-only, the selected file matched the original bytes and KEEP
was absent. Both final HDFs matched the host-generated expectations
byte for byte; the RDB and neighboring partition were unchanged.

| DosType | Final whole-HDF SHA-256 |
| --- | --- |
| DOS/2 | `8c89f12b71dbf2b950cac9d960d2221f36c45340918b1c3739f8c30c207ade34` |
| DOS/3 | `d47f67372fc7f5f590b9b64060105e7c299d3d76ca225304e0f2b682cc2d81fc` |

Host regression passed 76/76; normal and pause-only MC68000 builds
passed. For DOS/2–3, GUI Start over, native accented filenames, and
AmigaOS 3.1 were not exercised in this run. No physical media was used.

## DOS/4 and DOS/5: read-only selection with directory cache

The planner now derives a selective shadow for these variants. It prunes
the directory hash chains, retains independently verified cache block
ownership and chain order, and builds the selected cache records from
their file/directory headers. Unselected records, including names and
comments, do not survive in the rebuilt pages. Only the already
referenced cache chain is retained; no additional cache blocks are
allocated, and the same before/after ownership audits still apply.
Long-name DOS/6 and DOS/7 are not in this planner.

Host regression (76/76) includes a two-page subdirectory cache with an
empty first page after filtering, plus wrong cache owner, changed bytes
and unowned allocation refusals. The read-only planner also passed
three selections in the archived DOS/4 and DOS/5 fixture pairs: a file
in a four-page DOS/4 cache, a deeper nested DOS/4 file, and a nested
DOS/5 file. Those archive pairs have synthesized quick-format states.
The MC68000 GUI/plugin compile passed; no new native write was enabled.

Before enabling writes, qualify the exact ABRT interruption and IFF
paths. Start over without the old IFF must account for the original
empty root cache as well as root, bitmap, and selected directory
caches; the DOS/0–3 empty-map reconstruction is not sufficient.

## DOS/4 and DOS/5: guarded staged-image transaction

DUF1 and FORM DURF now carry DOS/4 and DOS/5 for guarded image copies.
Native Apply/Resume and Start over without the old IFF are still
disabled for these variants. On the host, three archived HDF fixture
pairs passed 26 stops in total (10, 11, and 5 write boundaries).
At each boundary, Resume produced the exact uninterrupted output, Undo
restored the entire original HDF, and an altered independent approval
was refused without writes. The original boot sector matched exactly
once finished, and all bytes outside the selected PART were unchanged.
Native Apply and Start over were explicitly checked to refuse.

Reproduce with test-unformat-selective-txn --native-ofs QUICK REFERENCE
NEW_OUTPUT PATH, selecting Flock/Flock-note-09, Flock/Nested/Longish-name
or Nested/Data in the matching archived fixture. The harness writes
only to memory and creates NEW_OUTPUT only if it does not already exist.

### Cold readback on AmigaOS 3.2

An automated WinUAE run with dos.library 47.30 read the selected files
from all three staged outputs after separate cold starts. C:Copy
produced byte-identical files when compared with the same paths read
independently from the pre-format controls. C:List showed only
Flock-note-09 in Flock in the first DOS/4 case (no Nested directory),
and only Nested in Flock and Longish-name in Nested in the second.
The DOS/5 Nested directory contained only Data.

| Output | Recovered file | Bytes | File SHA-256 |
| --- | --- | ---: | --- |
| DOS/4 note | Flock/Flock-note-09 | 8 | `520a68d4d3513347954cfdf539cffb81c3d47dbcd14f316f6f20121eba1cc6bd` |
| DOS/4 nested | Flock/Nested/Longish-name | 83583 | `30778775d64e5d14740ab04675c2fe251a1a2dc06e66db9d658a784ac720836a` |
| DOS/5 nested | Nested/Data | 9999 | `f9f70c54674b2029e73897386243c33a8f06d74c215a29c3e3c662e24910b1f5` |

The archived RDB has PART automount disabled. For this readback only,
separate copies cleared that flag and updated the PART checksum; the
entire partition and original staged outputs remained unchanged. The
test HDFs were attached read-only and their whole-file hashes did not
change during boot or readback. This is readback evidence, not native
Apply/Resume, Start over, or physical-device qualification.

### Start over without the old IFF: verified early states

Staged DOS/4 and DOS/5 copies now support a read-only restart proof
before any changed directory-cache sector has been written. The
temporary empty bitmap preserves ownership of the verified empty root
cache. Dolly does not synthesize cache before-images or overwrite a
cache merely because its checksum is valid. It rebuilds a new proposal
against the trusted pre-format reference and verifies the raw disk
against an exact write prefix before returning an unapproved IFF.
The caller must review and approve the new plan independently.

| Staged selection | Early proofs, identical rebuilt output | Later states refused |
| --- | ---: | ---: |
| DOS/4 Flock-note-09 | 3 | 7 |
| DOS/4 Flock/Nested/Longish-name | 4 | 7 |
| DOS/5 Nested/Data | 2 | 3 |

The integration harness discarded the old approval, independently
re-derived each of the nine early proposals, then exercised the normal
staged writer with simulated approval. All results matched the
uninterrupted images byte for byte. The 17 later states and six extra
wrong-cache-owner checks were refused without writing any sectors.
The later states still support IFF Resume and Undo with the original
approval. A pristine cache is not assumed just because ABRT is present.

Host regression: 76/76; MC68000 GUI/plugin build passed. Native Apply,
Resume and Start over are unchanged and remain disabled for DOS/4–5.
This step did not run a new WinUAE or physical-device test.

### Private native Apply and IFF Resume qualification

The default build still limits native writes to DOS/0–3.
`DOLLY_QA_CACHED_UNFORMAT=ON` is an explicit private build option
for disposable DOS/4–5 HDF qualification only, not for packages.
It enables Apply in place and IFF Resume, but leaves native Start over
unavailable for cached variants. No change to Inhibit, selected-PART
bounds, independent approval or the ABRT-first / original DosType-last
protocol. The optional pause was armed only for the test fixture.

An automated WinUAE run on AmigaOS 3.2 (dos.library 47.30) exercised
Disk Vet selection, Apply in place, Stop, Warning and ASL IFF export,
followed by a fresh boot and IFF Resume without the test pause. The
stopped images retained ABRT, with no change outside the selected
extent. Both completed backing images matched an independent host
result byte for byte, and the recovered paths were readable after
another cold boot with read-only images.

| Variant | Selected file | FORM DURF bytes | Final whole-HDF SHA-256 |
| --- | --- | ---: | --- |
| DOS/4 | Flock/Flock-note-00 | 9684 | `d69ee2f36b54fb0a240cc4bd039772830e5f88d6b3f7db989a89c6d01d2ecc9f` |
| DOS/5 | Nested/Data | 4524 | `dc107de220a61bb3d00c25439a211be06ca3ce6c733444c6ce082a76b6a06b8e` |

The Retry/Cancel dialog was captured during Apply/Stop and again
over the completed Resume result: "Please insert volume 1 in any
drive". The shared QA Startup-sequence still ran
`C:Copy 1:DIR/AN QARES:raw-cold-AN` for an earlier fixture. The cached
fixture uses VETDOS0, not 1:. A separate copy of the QA system with
only this line removed (original LF line endings preserved) repeated
the Stop → IFF → Resume → cold read cycle for both DOS/4 and DOS/5
without the dialog. For each variant the ABRT-stage and final HDF hashes
matched the first run. The DOS/5 rerun resumed from the 4524-byte FORM
DURF and read `Nested/Data` after a cold read-only boot. No Dolly code
change or global requester suppression was needed.

### AmigaOS 3.1: IDE capacity discrepancy and fresh Apply

On WinUAE AmigaOS 3.1 (dos.library 40.3), the original 2192-sector
HDF was visible in AmigaDOS, but Dolly got a 2016-sector capacity
from the driver. The selected RDB partition spans LBA [264, 2024),
so it extends eight sectors beyond the reported capacity. The
short picker message now says “8 sectors past driver limit (4 KiB)”;
the guard itself is unchanged.

A read-only A/B test kept the controller and existing image bytes
unchanged. Appending 832 zero sectors to a disposable copy enabled
the partition selection while the unpadded control still refused it.
This points to the reported capacity of the small emulated IDE disk,
not an Unformat refusal after selection. Both copies remained byte
identical to their respective inputs during this probe.

With geometry-safe copies, the private candidate completed **fresh
Apply in place** for DOS/4 and DOS/5 on 3.1. Both whole HDFs matched the
padded host oracles byte for byte, and all bytes outside the selected
partition were unchanged. A cold read-only boot recovered the 8-byte
DOS/4 Flock/Flock-note-00 and the 9999-byte DOS/5 Nested/Data.
Host regression: 76/76; MC68000 GUI build passed.

### AmigaOS 3.1: Stop and cold IFF Resume

The private pause build also recognizes the exact 3024-sector padded
fixture. The real Stop button left ABRT and offered ASL IFF export
on both variants. A fresh boot used the ordinary private candidate,
without the pause, to resume using the exported IFF and independently
retained approval. A further read-only cold boot read the selected
files without the stale volume requester. The two recovered files
matched the uninterrupted controls, as did their entire HDFs. All
bytes outside the selected partition were unchanged at Stop and at
completion.

| Variant | IFF bytes | Final whole-HDF SHA-256 |
| --- | ---: | --- |
| DOS/4 | 9684 | `f0e92e1f5cf183a8422292fef00c62cc87c999fcc2974b49ee81054d4fe8ef1c` |
| DOS/5 | 4524 | `cd06c6472b6b26e24ebf538c876b048b32c55745a10294eeed02fa02b82f85c7` |

This completes the private Apply/Stop/IFF Resume emulator cases on 3.1
and 3.2. Native Start over and physical hardware are not qualified.
At this qualification checkpoint the ordinary build had not yet enabled
DOS/4–5.

## DOS/4 and DOS/5 in the ordinary Alpha 11 build

Selected RDB partitions now offer Apply in place and IFF Resume for
DOS/4 and DOS/5 without a special build flag. The disposable Stop
fixture hook remains confined to the private QA executable. Start over
without the original IFF is still unavailable for these variants;
DOS/0–3 behavior is unchanged. The trusted pre-format reference,
approval, partition bounds, Inhibit, ABRT-first and DosType-last checks
are unchanged.

Host: 76/76; the native-transaction integration tests on archived
DOS/4 and DOS/5 fixtures also matched the full independent HDF oracles.
A mismatched approval was refused before any write, including ABRT.
The selected partition was the only writable area in the harness.
The standard MC68000 GUI and FFS plugin built successfully.

Automated WinUAE regression of the ordinary GUI (SHA-256
`be6acdd36f75268a81aca59588f8b5b8bce958fe6adb9b3227ad00a7f06c78d5`):

| AmigaOS | DOS/4 and DOS/5 workflow | Verification |
| --- | --- | --- |
| 3.1 (dos.library 40.3) | Stop in the private pause build → ASL IFF export → cold Resume in the ordinary build → cold read | Both IFFs and output HDFs had the expected sizes, IFF approval was supplied separately for the current test target, and the complete padded HDFs matched the oracles |
| 3.2 (dos.library 47.30) | Fresh Apply in the ordinary build → cold read | Both unpadded HDFs matched the oracles; no bytes outside the selected partition changed |

Both profiles selected the same partition extent, LBA [264, 2024). The
3.1 test HDFs were padded to 3024 sectors; the 3.2 copies used 2192.
The two recovered files (8 and 9999 bytes) had matching hashes between
3.1 Resume and 3.2 fresh Apply. The QA pause binary matched the previous
verified SHA-256, and the ordinary binary does not contain its opt-in
hook. Archived DOS/0, DOS/2 and DOS/3 host fixtures also passed Resume,
Undo and native Start over over all five stop boundaries. No physical
media or AmigaOS 2.x was tested, and no release was published.

## DOS/6 and DOS/7: read-only selective proof

The common selective planner now reads the packed long-name entry format.
It verifies the exact path (up to 107 bytes per component), international
hash placement and the trusted current/reference pair. The existing
ownership walk preserves selected inline comments and allocates selected
external comment blocks without rewriting their contents. An unselected
block is not newly allocated. For DOS/6 the ownership-derived
NumBlocksUsed value is folded into the single final root proposal; no
other root change from the bitmap repair planner is accepted.

Synthetic DOS/6 and DOS/7 tests include a 215-byte path with accented
characters, overlapping hash buckets, and external comments on selected
and unselected entries. Wrong path spelling, wrong bucket, changed
comment bytes, wrong comment owner, and an overflowing packed comment
all refuse. The planner does not change either input. It also checked a
DOS/7 native-format archive and two selections in a DOS/6 derived archive
with consistent external-comment owners. The original DOS/6 archive was
specifically refused because it still contained an allocated orphan from
an earlier comment-detach test. The derived fixture pairs use synthesized
quick-format states, not fresh AmigaOS Format runs.

Staged write, IFF Resume and native Start over are not enabled for these
two variants at this checkpoint.

## DOS/6 and DOS/7: guarded staged-image transaction

The portable DUF1 journal and FORM DURF receipt now carry both LNFS
variants into the staged-image executor. The native Apply/Resume owner
and the generic device writer still stop at DOS/5, and native Start
over is unchanged. DOS/6's final root may update NumBlocksUsed; its
value must be both in range and exactly rederived from the audited
selection. A wrong in-range count with valid journal and IFF checksums
was refused before ABRT and before storing a new approval.

On the host, three full staged results (DOS/6 long file, DOS/6 tiny
file, DOS/7 long file) matched their uninterrupted results at every
Stop boundary: five, five, and four cuts respectively. Each left ABRT,
then IFF Resume matched the entire uninterrupted HDF and Undo matched
the original. Independent byte comparisons confirmed that the selected
files and their expected ancestor alone were reachable, selected
external comment sectors were unchanged and allocated, and nothing
outside the selected partition changed. Wrong approval and both
native/generic writes on these DOS types were refused without writing.
DOS/4–5 archived transactions also matched their previous results.

Host tests: 76/76; MC68000 GUI and FFS plugin built. These are staged
host results, not native in-place qualification.

### AmigaOS 3.2 read-only cold mount of the staged output

On WinUAE (dos.library 47.30), DOS/7 opened the original 74-byte leaf
name under Nested, read the 9999-byte payload with SHA-256
`f9f70c54674b2029e73897386243c33a8f06d74c215a29c3e3c662e24910b1f5`,
and listed its external comment. Two derived DOS/6 inputs with
106-byte and 72-byte path components each retained the external
directory and file comments, and the 83583-byte OFS payload matched
`30778775d64e5d14740ab04675c2fe251a1a2dc06e66db9d658a784ac720836a`.
The read-only backing images were unchanged. Only the separate
cold-mount copies were configured for automatic mounting.

The archived DOS/6 fixture with a 107-byte drawer name was listed
with its comment but AmigaDOS could not open that drawer by name.
The pre-format reference control reproduced the same error without
running Dolly on it; it is not evidence that the selective write
introduced the problem, nor proof of a universal 106-byte limit.
No automatic renaming or limit change was made. Generate a fresh
native Format QUICK fixture and qualify the 107-byte path behavior
before promoting DOS/6 device writes. This test ran no native Dolly
Apply or Resume for DOS/6–7.

### Fresh DOS/6 and the observed name boundary

AmigaOS 3.2 (dos.library 47.30) formatted a disposable DOS/6 RDB
partition with its own Format QUICK. MakeDir and Copy were asked for
106-, 107-, and 108-byte ASCII components (distinct prefixes).
All six operations succeeded. Reading the actual entry headers
showed that all three drawer names and all three file names were
stored at **106 bytes**. The first 106 bytes matched the names
submitted; the system could also find each entry using the longer
input spelling after a cold read-only restart. This explains why
successful CLI return codes alone cannot establish a 107-byte
on-disk name. It matches the earlier 106-byte readable / 107-byte
unopenable result on older test images in the same profile.
No assumption is made about other handlers or versions.

A second native Format QUICK changed only HDF LBAs 1144 (root) and
1145 (bitmap). Selected Unformat on separate host copies recovered
each of the three exact stored file names (keys 883, 887, 891),
with four stop boundaries per selection. IFF Resume matched each
uninterrupted HDF and Undo matched the exact post-format HDF; the
RDB and all sectors outside the selected partition were unchanged.
Each result then mounted read-only in a cold WinUAE AmigaOS 3.2
session: exactly the selected 106-byte name was present, the
42-byte payload was identical, and the complete HDF stayed unchanged.

This is evidence for storage and lookup behavior in the tested DOS/6
profile and for selective recovery on copies. No Dolly name rule was
changed and native in-place writes remain disabled for DOS/6–7.

### Private GUI Apply in place on disposable LNFS copies

On WinUAE AmigaOS 3.2 (dos.library 47.30), a private MC68000 GUI
candidate performed Apply in place on the DOS/6 native Format QUICK
fixture (root file key 883, 106-byte name, 42-byte payload) and the
DOS/7 archive-derived fixture (key 867, nested long name, 9999-byte
payload and external comment). The target in each case was an
emulated IDE HDF of 2192 sectors, selected PART LBA [264, 2024).
Both whole HDFs matched the independent staged outputs exactly;
the RDB and unused regions were unchanged. A cold read-only boot
confirmed both payloads and the DOS/7 comment.

The private option is OFF by default and affects only the private
GUI executable. Apply is limited to the exact target and reference
hashes, the named test selection and geometry, and a distinct QA
opt-in. Without the opt-in the DOS/6 control remained byte-identical,
including its real DosType. Resume and Start over were not enabled or
tested in this private LNFS run. The ordinary GUI still allows native
writes only for DOS/0–5, and neither physical hardware nor AmigaOS 2.x
was used. Host tests passed 76/76; the ordinary GUI was built and
verified without the QA opt-in path.

### Private GUI Stop, IFF export and cold Resume

WinUAE on AmigaOS 3.2 repeated both LNFS selections with a private
pause-enabled candidate. The real Stop button ran after three
verified writes. Independently reconstructed backing images at
Stop matched byte for byte: the selected boot sector held ABRT,
the root was marked dirty and the bitmap was written. No other
sectors changed. The Warning checkbox opened the ASL save requester
and exported a 3492-byte FORM DURF for each selection. The harness
checked the stored DosType and selected header and supplied a
separate SHA-256 approval file in the next session.

After a cold restart, IFF Resume restored the original DosType and
completed both HDFs. They matched the previous uninterrupted Apply
copies byte for byte. A further cold read-only boot verified the
42-byte DOS/6 file and the 9999-byte DOS/7 file plus its external
comment. No system requester appeared.

| Variant | Stopped HDF SHA-256 | Completed HDF SHA-256 |
| --- | --- | --- |
| DOS/6 | `9a8b0d6cee09da49236990c95e9cd75a8c7dcfe5f5ed5c8a5528d8e74977b479` | `cc0e1d394f7813c98580f5491134173576de21666bdfaa42222867a47a0ff202` |
| DOS/7 | `30f4add772c0ac72be005627e7511e3b2962f914a065056d74d622e48417ff4b` | `6ba95640ded6e231aa40a730e13292ace558707a66c8ba59bafb285ac1964bcb` |

The private candidate remained bound to the exact original HDF,
reference, partition and selection. Its pause was removed before
the Resume boot. The default executable rebuilt with the identical
previous SHA-256 and omits the private path. Start over without the
IFF is still unavailable for LNFS, and native DOS/6–7 writes remain
disabled in the ordinary build pending promotion. Host tests passed
76/76. No publication or physical-device test.

### Ordinary GUI: DOS/6–7 Apply in place and IFF Resume

The ordinary build now offers Apply in place on an eligible selected
RDB partition for DOS/0–7. DOS/6 and DOS/7 use the same verified
transaction and IFF Resume path as DOS/4–5: a trusted pre-format
reference, exact file selection, Inhibit, ABRT first and original
DosType last. Resuming requires the matching independently approved
restore file. Start over without the old IFF remains DOS/0–3 only.

The native writer conservatively allows up to 106 bytes per selected
LNFS file or ancestor directory, not 106 bytes for the whole path.
It checks the actual reference headers before both Apply and Resume.
The selection screen explains the limit before asking to write. No
name is changed. Staged-image analysis and restoration are unaffected
and still accept structurally valid 107-byte names.

The host suite passed 76/76; the synthetic planner checked 106/107
bytes independently on files and directories for both DosTypes.
Native transaction entry points produced the exact uninterrupted HDF
on read-only source fixtures for DOS/6 (106-byte name) and DOS/7.
DOS/6 fixtures with a 107-byte file or an overlong ancestor refused
Apply and IFF Resume without a single write; staged recovery still
completed byte for byte. The controller-maintenance prototype is
unchanged in scope. No publication or physical-device tests.

Automated WinUAE 3.2 regression (dos.library 47.30) exercised the
ordinary MC68000 GUI, SHA-256
`3c48f50c37fb835a932ffd4124ef7aa10b1f99d3b12e07b503b04b4eab878d26`.
For DOS/6 and DOS/7 both fresh Apply and cold Resume from the matching
previously saved ABRT/HDF and IFF copies matched the uninterrupted
reference outputs above byte for byte. This run reused the Stop
receipts; it did not repeat the Stop/export action. No AmigaDOS system
requester appeared. After another read-only boot, the payloads were
still byte-identical (42 and 9999 bytes) and the DOS/7 external comment
was visible. No physical device or OS 2.x was tested.

## SFS/0 and SFS/2: selected-PART transaction groundwork

The reference-assisted SFS proof now selects the exact RDB extent
for both audit passes on a multi-partition disk. It still requires a
trusted equal-sized whole-disk pre-format reference, the untouched
Quick Format scaffold, and byte equality outside the verified
metadata footprint. An unrelated partition is never audited as the
target or changed. This path restores the complete reference-backed
filesystem, not a user-selected subset of its files.

The existing DUR1 transaction now supplies a canonical FORM DURF
builder for SFS. It derives the original and final primary sectors
from the verified patch, rather than inventing a boot sector or
copying a DosType from the RDB. An explicit fresh Apply can approve
the exact receipt in memory, without mandatory journal creation.
An interrupted Resume still requires independent approval of the
saved receipt. PFS does not enter this new fresh-Apply path.

The host regression used archived native WinUAE Quick Format pairs
for SFS/0 and SFS/2, plus a generated, earlier-in-chain DOS/1 PART
with a canary outside the SFS extent. The SFS target was explicitly
PART #2. Both nine-sector plans passed Apply, Stop, Resume, and Undo.
After the primary root's tail was restored, the first four bytes
still contained ABRT; Resume refused a mismatched approval with
zero writes and, with the correct approval, changed only sector 0's
signature to finish. RDB and the other partition remained exact;
changing a neighbor byte made the proposal refuse without writes.
The mocked persistence test exercised twelve interruption points
per SFS variant. The host suite passed 76/76; the transaction object
and ordinary Dolly/SFS targets built for MC68000.

No new WinUAE run was used here: the files came from earlier native
format runs and the write transport in this regression was a host
memory mock. The ordinary GUI still exposes only the existing SFS
image output path. Next: connect the selected RDB PART transport
under Inhibit, with exact-extent writes and the optional Stop export,
then test it in WinUAE on disposable copies before enabling it.

### Private native SFS GUI: Inhibit, Stop, IFF export and cold Resume

A separate MC68000 QA build (SHA-256
`1f333f62a8d793e9bc312d7d321085008405353cfbec50ce0cd0b87ec818a5e5`)
connects the DUR1 engine to Disk Vet. It requires the QA opt-in,
exact selected PART geometry and the two exact known input hashes
for the corresponding format. The existing transport uses Inhibit
and checks that the same volume registration remains offline.
Only the selected extent and planned metadata sectors can be
written. Reference and approval inputs are off the selected
partition. It uses the shared Warning with its initially unchecked
Save restore file option. Bounded 16 KiB read batches keep repeated
whole-image verification practical without changing write ordering.

Automated WinUAE AmigaOS 3.2 (dos.library 47.30) exercised the real
Disk Vet selector, Warning, Stop and ASL for both formats. After
three verified writes the complete interrupted disk matched the
independently constructed state: four ABRT bytes at LBA 512,
replacement metadata at LBAs 514 and 515, and every other byte
unchanged. Each saved FORM DURF contained DUR1 and was 10,620
bytes. On separate cold boots, Resume used the IFF and an
independent fingerprint supplied by the harness. Both complete
8 MiB HDFs matched the pre-format references byte for byte. A
further read-only boot mounted each volume and listed its old
directory and files (including OldBlock.bin, 1,572,864 bytes).
No system requester was captured in the successful runs.

| Variant | Stopped HDF SHA-256 | Recovered HDF SHA-256 |
| --- | --- | --- |
| SFS/0 | `478823bb1c2f6ac5fc9b6492be809fab349727dbe4398e8e8be14efb12eeeebf` | `05717542743a8f3b1d760f4f27a5a0a6ef1df97d15bcf860bd03b65b1ab148d5` |
| SFS/2 | `278bed22d7967202c097bfb643de8adc8f513ce1f261f768d2e4ed6f74fd6b72` | `5a77859aeaf9ddc0f483c26737e0d46c266c62ef8255c819fb1cc309c3cb631a` |

Host 76/76; the standard MC68000 build also compiled. Native SFS
remains private QA-only. Uninterrupted fresh Apply and broader
ordinary-build admission still need qualification. There was no
physical test, OS 2.x test, or publication.

### Ordinary Alpha 11 build: SFS/0 and SFS/2 in-place Unformat

Disk Vet now accepts an eligible selected SFS/0 or SFS/2 RDB
partition in the ordinary build. This still requires the audited,
unchanged Quick Format scaffold and an independently trusted,
equal-sized whole-disk HDF from before the format (under 2 GiB).
The existing SFS planner limits, including at most 56 bitmap pages,
are unchanged. The restored filesystem is complete, not a
per-file selection. No-IFF Start over, scan-only Unformat, physical
testing and PFS in-place support are not enabled by this change.

In WinUAE AmigaOS 3.2 (dos.library 47.30; emulated 68030, 8 MiB
Fast), both complete uninterrupted Apply runs on disposable 8 MiB
HDF copies matched their complete pre-format references byte for
byte. The initial QA build and then the standard MC68000 GUI
(SHA-256 `6df7b37becb028f693dc04448f18a9bba7a746ce5cdde8b5024e07f0c137165b`)
were exercised separately. The ordinary GUI also resumed from both
previously saved, independently approved ABRT/HDF and DURF pairs;
the final HDFs again matched the references. The ordinary binary
contains neither the SFS fixture opt-in nor the QA pause. After a
further read-only cold boot, AmigaDOS read OldBlock.bin from each
restored filesystem: 1,572,864 bytes, matching the reference data,
SHA-256 `df2c52c3cd1c0bc5c226048ad93a7224c72132dbdaa5df77e0d772f1d0e71578`.
Host suite: 76/76. No publication.

### Private PFS/3 selected-PART transaction

The private WinUAE path reuses the SFS confirmation, Inhibit, Stop
summary and external FORM DURF receipt. This fixture has PFS/3 in RDB
but PFS/1 in its actual first partition sector. Only those four bytes
are replaced by ABRT at the start; the transaction puts back the
actual PFS/1 signature after the last verified metadata write. The
ordinary Alpha 11 GUI does not expose PFS in-place Unformat.

On the host, a PFS3AIO 19.2 image quick-formatted in AmigaOS 3.2
passed with eight metadata sectors and 11 simulated interruption
points. WinUAE then mounted the empty formatted volume and changed
three sectors before Dolly's first write: 514 (root), 515 (reserved
bitmap), and 538 (new root extension). The resulting nine-sector
plan passed another 12 simulated interruption points; Resume matched
the trusted pre-format image, and Undo matched the exact post-mount
input. The portable verifier did not require a change. Across separate
mounts, three timestamp bytes in sector 538 varied; exact-image QA
allowlists refused before the write confirmation. The private fixture
allowlist now normalizes only those bytes for fixture identification,
and still binds the exact reference and other patch bytes. The actual
on-disk preimage, receipt, and all transaction checks stay exact.

WinUAE AmigaOS 3.2 (dos.library 47.30) exercised the real Stop button
and ASL export. The 10,620-byte IFF retained the PFS/1 signature, and
the volume showed “Not a DOS disk” on the ABRT boot. Resume with
the separate approved SHA-256 and pre-format reference restored the
full image byte-for-byte; the 24,576-byte reference file also matched
after a cold read-only boot.

On another copy, uninterrupted Apply completed with no IFF on disk
and the recovered file matched again after a cold read-only boot.
This copy was not byte-identical after the writable session: only
sectors 514, 515 and 554 differed, consistent with PFS3AIO relocating
its extension on remount (root pointer and datestamp advanced, one
reserved bitmap bit changed, and the previous empty block contains a
new EX). Sector 0 was PFS/1, the RDB and file data were unchanged, and
the subsequent read-only boot did not change any bytes. Qualify this
remount behavior before enabling production PFS in-place Unformat.
The host suite passed 76/76; the standard and private MC68000 GUI
targets built. No physical hardware test was run.

### PFS/3 mount-only control and standard build

On a disposable copy of the exact healthy reference, AmigaOS 3.2
mounted PFS/3 without starting Dolly and read the reference file.
The handler alone changed the same sectors (514, 515 and 554).
Compared with the post-Apply image, only the three timestamp bytes
at offsets 25–27 of sector 554 differed. The RDB, the boot signature,
and the recovered file bytes were unchanged.

The standard MC68000 GUI now includes the reference-assisted PFS/3
planner and exposes Unformat for eligible, explicitly selected RDB
partitions, alongside SFS/0 and SFS/2. This does not enable PFS
Start over without IFF, prove physical durability, or relax the
on-disk verification. The existing pre-format whole-disk reference
remains mandatory. The private fixture and its timestamp
normalization are not compiled into the standard GUI.

The standard binary `f935f6330ab50e59b79eb1fd0314a07bec55ff11884b7dd24ff3dc65e7db5640`
passed an uninterrupted Apply with no restore IFF, and a separate
Resume from the previously captured ABRT state and approved IFF in
WinUAE AmigaOS 3.2. The Apply comparison against the healthy mounted
control differed only at the three timestamp bytes. Resume restored
the complete pre-format image byte-for-byte; both cold read-only
boots reproduced the reference file (SHA-256
`25e45caed23a4fa9616d072d60ea05c90a2e0b98e116feb02bb8120acdc7f6de`).
Neither case used QA feature markers. The original source and
reference fixtures remained untouched.

### Reference-free Unformat: read-only PFS/3 evidence

`dolly-unformat-pfs --survey CURRENT-HDF [PARTITION]` requires no
pre-format image. It selects a single RDB extent, verifies that the
current PFS volume is clean and empty, and surveys the reserved area.
It reports detached nonempty root directory blocks separately from
historical index/anode/directory chains. It leaves ambiguous chains
unselected, does not rank them by datestamp, and cannot write.

On the exact native Quick Format image, partition-relative IB 28
still references AB 26, which leads to root DB 30. A later writable
mount reused AB 26 as an EX block. On that copy the directory is still
present, but the survey correctly reports no intact index/anode path.
This is why the recovery planner must distinguish corroborated
directories and file extents from incomplete metadata rather than
assuming a Quick Format preserves every required block. The test
suite also covers a competing root with a newer datestamp, cancellation,
and refusal of a nonempty volume or an ambiguous partition selection.

Next: validate the whole historical object tree, corroborate extent
ownership against surviving bitmap/index evidence, and build a
read-only overlay for an independent audit before any native write.
The survey alone does not grant write authority. The guarded PFS
route below uses the audited projection as its proposal.

### Optional metadata backup, not a prerequisite

The target Unformat flow starts from the selected partition, without
asking for an HDF. A separate metadata snapshot can supplement the
scan. Keep the existing image-assisted path as an optional fallback
until the reference-free write path covers its cases safely.

A snapshot records creation time, filesystem and partition identity,
geometry, a verified metadata view (names, directory links, extents and
allocation evidence), and a digest of each supported file's logical
contents. It does not contain file data. Create it from an offline or
otherwise demonstrably consistent source and store it outside the
protected partition. Use a versioned chunk format with integrity checks;
reuse Dolly's existing compression only where a chunk becomes smaller.
Treat this snapshot and the interruption IFF as different artifacts.

There is no maximum age in days. A dated snapshot describes that
point in time, not the last moment before Quick Format. A reused or
overwritten extent can invalidate even a recent snapshot; surviving
bytes can verify against an old one. Read and verify every selected
payload before rebuilding its metadata. A matching digest does not
prove that the file still existed immediately before Quick Format;
show the snapshot date and require explicit selection of older files.
Do not silently reintroduce deleted files or overwrite newer files.
A digest mismatch is not repairable from metadata alone.

The next PFS survey pass also reconciles a detached compact-layout
bitmap index and its pages against a unique detached directory tree.
For the native Quick Format fixture it found one matching bitmap
index and two entries (directory and file). The later writable
mount still yields no corroborated tree. Tests reject a file extent
marked free, allocated blocks with no known owner, and two equally
compatible bitmap indexes without choosing by age. This proof
checks extent ownership, not the historical contents of the data
sectors; it still cannot authorize a write.

For the first supported compact PFS case, `--verify-candidate` builds
a synthetic, read-only view over the current disk. It stages the root
and reserved bitmap in RAM, restores only the corroborated historical
anode and bitmap links, and keeps the current format's extension and
delete-directory structures. Disk Vet independently checks the
projected tree, both allocation maps, and the counters before the
view can be used. The initial WinUAE Quick Format capture passes;
the later capture with an overwritten anode is rejected. This
preview does not emit a file or authorize an in-place write.

#### Native mount of the projected PFS/3 candidate

The test materialized the audited view into a fresh disposable HDF
using **only the post-format capture as input**, without opening the
pre-format HDF. Its only changes vs the capture were whole-HDF
sectors 514 and 515 (root and reserved bitmap). The reconstructed
HDF SHA-256 was
`950e68de3177e00633361f90992d407789e80ed44c589fba09be5f0a587f99eb`.

WinUAE AmigaOS 3.2 (dos.library 47.30, PFS3AIO 19.2) mounted it
read-only and read `Ref/Ref.bin`. All 24,576 bytes matched the
known-good payload captured before formatting. The read-only HDF
did not change. On a separate writable clone AmigaOS successfully
created a 131,072-byte file; after a cold read-only restart both
files matched their expected payloads. The RDB and boot signature
were unchanged. This validates the projected filesystem, not the
native in-place transaction. Only disposable HDF files were used;
no physical hardware testing.

#### Portable in-place transaction, PFS/3 without a pre-format image

The projected PFS/3 view now supplies the proposed metadata to the
portable ABRT transaction. The new local engine flag in FORM DURF
distinguishes this receipt from image-assisted DURF. Apply requires
explicit approval but does not require saving a file. Cold Resume
or Undo requires the independently approved local receipt, but no
pre-format image. The engine reconstructs the original view from
the exact recorded prefix and independently derives the projection
again. It checks both full-disk digests and each sector pre/postimage
before writing. The last write restores the real boot signature.
A metadata backup remains optional and is not part of this receipt.

The host regression exercises Apply, Stop after ABRT and after
each of the two metadata writes, cold Resume and Undo at each
point, and refusal without approval or when bytes outside the
planned patch changed.

#### Native Disk Vet entry point

On an eligible PFS/3 RDB partition, **Scan partition** prepares the
local proposal once the partition is offline, with **Use reference...** preserving
the older assisted path. Neither scan nor refusal writes Dolly
sectors. Only an explicitly approved local proposal proceeds to
ABRT and verified writes. For cold Resume, Disk Vet reads and
authenticates the DURF before choosing whether to request a
pre-format image. A local receipt is accepted only for the selected
PFS/3 RDB partition and still needs independent approval. The
older engines still need their respective references.

The emulator fixture generator can export a copy stopped after
ABRT and one metadata write:
`test-unformat-reference-txn --local CURRENT EXPECTED --save-native-fixture`.
Run it in an empty scratch directory. EXPECTED is a test oracle
only, not input to the Unformat engine or to the native Resume.

WinUAE AmigaOS 3.2 verified native cold Resume through Disk Vet
with only the local IFF and its independently stored SHA-256.
The disposable target after Resume was byte-for-byte identical
to the audited projection, retaining the RDB. After a cold
read-only boot, all 24,576 bytes of `Ref/Ref.bin` matched.

The fresh GUI scan on a separate writable copy of the native
Quick Format capture refused before Dolly wrote ABRT or any
metadata. PFS3AIO had reused sector 538 (detached anode block
`AB` replaced by `EX`); the only other changes were the handler's
root and reserved bitmap. This is a safe refusal, not a passing
fresh Apply.

For the local PFS route only, a validated RDB PART that already
disables automount and has no overlapping DOS registration can be
processed without starting a handler simply to inhibit it. This
includes inactive registrations in the check: a new or ambiguous
registration stops the operation. Mounted partitions still require
the original Inhibit and mount-identity checks. Dolly does not set
or clear the PART flag.

WinUAE AmigaOS 3.2 verified fresh in-place Apply after Quick Format
on a disposable copy prepared with the no-automount flag. The
audited reconstruction used no pre-format HDF, metadata backup,
or interruption IFF. Only HDF sectors 514 and 515 changed; the RDB,
boot bytes, and detached anode block were unchanged. The resulting
partition was byte-identical to the independently audited projection.
A separate read-only clone with the original fixture RDB enabled
cold mounting; all 24,576 bytes of `Ref/Ref.bin` matched. No physical
hardware or other filesystems were tested in this run.

## SFS/0 and SFS/2 without a reference: detached journal survey

On both archived WinUAE Quick Format fixtures the root pair,
allocation map, top-level container/hash, extent root and object
index had been reset. The old file container and two transaction
fragments survived. A checksum-valid file container gives names,
but does not by itself prove extent ownership or current contents.

`dolly-unformat-sfs --survey CURRENT-HDF` reads only the current
image. It audits the supported empty 512-byte-sector scaffold and
checks the clean marker, the free space it describes, and the
identities, checksums and links of the detached TRST blocks. It
requires exactly one wholly accounted-for chain and checks the
framing and selected-partition bounds of its encoded operations.
The byte layout was cross-checked against the original
[SFS transaction definitions](https://github.com/henrikstengaard/smartfilesystem-src/blob/main/FS/transactions.h)
and [loader](https://github.com/henrikstengaard/smartfilesystem-src/blob/main/FS/transactions.c).
No SFS source code is used in the survey.

Each native test capture contained a two-fragment chain framing
nine operations. The targets include the overwritten BNDC and NDC
blocks. The primary and mirror roots are not in the chain.
Qualification rejects a nonempty volume, pending TRFA, broken link,
cycle, competing chain, truncated record, out-of-bounds or repeated
destination, unsupported flags, and trailing data after the stream.
The assisted path still rebuilds the exact earlier image.

### What the detached records actually contain

The survey now tests the 32-bit run encoding observed in these
native captures. It reports separately how many words depend on a
retained base, whether the decoded metadata passes its header,
self-address and checksum checks, and whether it is byte-identical
to a surviving sector. The original source documents the
[analogous word-run encoding](https://github.com/henrikstengaard/smartfilesystem-src/blob/main/FS/asmsupport.s#L271-L505);
the code does not try alternate encodings until a checksum passes.

In each of the two test captures the zero-based records for blocks
9 (HTAB) and 10 (OBJC) decode byte-for-byte to the surviving blocks,
which match the pre-format copy used only by the test. The other
seven records decode but fail metadata verification when using the
current Quick Format sectors as their base, including BNDC (6) and
NDC (7). Corrupting a run or literal inside the checksum-valid
journal does not create positive evidence for that record. Host
regression: 76/76; MC68000 build passed. No new emulator run.

Do not reseal those seven blocks or replay the journal: unchanged
words refer to a now-lost base, and the original checksum must not
be discarded to make a guess look valid. Even the two exact blocks
do not establish historical freshness or complete file ownership.
Next: derive missing links from independent surviving metadata and
check a read-only projection; where the missing links are ambiguous,
leave the source untouched. Decoded sectors stay temporary and
the survey cannot write or authorize a patch.

### Independent evidence for historical file-to-extent links

The diagnostic keeps a mask of the longwords actually supplied by
the journal, so values merely inherited from Quick Format cannot
be mistaken for historical data. The first corroboration uses a
surviving OBJC directory block and HTAB whose reconstructed bytes
both match the current sectors exactly. It intersects their object
IDs and hash buckets with the journal's explicit NDC slot data,
then requires an explicit BNDC extent start, block count and owner
tag matching the corresponding file record. Unknown entries cannot
be used to prove an extent, rule out global overlaps, or validate a
whole partition.

In each of the SFS/0 and SFS/2 captures this links eight distinct
32 KiB file records (object IDs 6–13 in container 10) to the
non-overlapping first ranges starting at relative block 3268.
Four SFS/0 terminal links are explicit; the other four and all
SFS/2 successors were not recorded. Neither a plausible zero in a
retained word nor the logical file size substitutes for a terminal
link. This diagnostic qualifies only corroborated first ranges,
not payload freshness, complete chains, or a full writable plan.

Fixture mutations that preserve the TRST checksums but introduce an
NDC container mismatch or duplicate extent owner suppress the
affected findings. Broken independent HTAB evidence suppresses
this entire report. Both archived variants passed; 76/76 host tests
and the MC68000 build passed. No new emulator run or writes.

### Historical allocation and read-only payload verification

The survey now checks the identified first ranges against the
literal used bits of the historical BTMP delta, independently of
the OBJC/NDC/BNDC links. It neither borrows bits from Quick Format
nor recomputes the original BTMP checksum. This first check covers
a run wholly within the first bitmap page. The corroborator rejects
explicit contradictory extent backlinks and ranges touching known
journal fragments or metadata targets.

For each qualifying range, the host CLI reads and hashes only the
logical file bytes; it does not create an output file. In both
archived native fixtures all eight ranges passed the bitmap
cross-check and their payload hashes matched the pre-format copy
used solely as the test oracle. Turning literal occupied bits into
either free bits or inherited bits suppressed all eight payload
reads, while a data-byte edit changed only the affected file's
fingerprint. The fingerprint alone never proves freshness.

This confirms enough bytes to cover the logical files in these
cases. It does not recover the missing on-disk successor words or
prove complete volume allocation. Those remain distinct from the
four directly recorded SFS/0 terminators. No journal replay,
in-place write, or new emulator run. Host 76/76; MC68000 built.

### Partial normalized SFS projection, read-only

`dolly-unformat-sfs --verify-projection CURRENT-HDF` creates a
temporary overlay in memory, then passes it through the ordinary
Disk Vet SFS audit and exact partition selection. Neither the input
nor any output file is written. The projection preserves the fresh
volume roots and reuses the already corroborated child directory
and its hash table. A parent record is admitted only when its
literal name and child pointers, the child blocks' parent ID, and
the historical top-level hash bucket agree. It cross-checks the
lookup hashes of the parent and every ordinary file against the
[original SFS name-hash rule](https://github.com/henrikstengaard/smartfilesystem-src/blob/main/FS/support.c#L592-L616)
for the current root's case setting.

For this bounded flat case, only seven metadata sectors exist in
the overlay: ADMC, the root object container's free counter, the
root directory and its hash, the object and extent indexes, and the
first bitmap page. Every entry in the surviving subdirectory must
have a corroborated, non-overlapping data range confirmed by literal
historical allocation bits. A normalized extent ends after the
known logical file length; that is a **new terminal**, not a claim
about a missing historical successor. The projected parent has new
access metadata. Uncorroborated historical top-level files are not
included in the projection. No sectors are available as a patch or
image from this command.

Both native Quick Format fixtures passed the independent host
ownership/allocation audit with the eight files under their former
directory, without either pre-format image as input. A mutated name,
incompatible owner, duplicate owner, or missing bitmap evidence
blocks the whole projection. No new WinUAE run or on-disk write.
Host 76/76; MC68000 build passed.

### Cold read of the SFS partial projections in WinUAE

The private host-only target `dolly-sfs-projection-qa` streams the
same audited overlay to a new disposable HDF with
`--stage-projection-qa CURRENT-HDF NEW-HDF`. The output is opened
exclusively, then reopened and audited as the same SFS partition.
The ordinary CLI does not offer this mode and the Amiga build has
no staging callback. Existing output paths and input-as-output
were refused; a reused volume did not leave an output.

Each QA HDF differed from its post-Quick Format input only at
whole-disk sectors 514, 515, 516, 518, 519, 520 and 546. The RDB,
both SFS roots and file data were identical. No pre-format HDF
was supplied to either reconstruction.

Separate cold starts in WinUAE on AmigaOS 3.2 (dos.library 47.30)
mounted both QA copies read-only. Native AmigaDOS listed
`OldTree` and copied `OldTree/Ref00.bin` through
`OldTree/Ref07.bin`. All 16 readbacks were 32,768 bytes and each
matched its original SHA-256. The uncorroborated top-level files
were not in either projected directory. Both HDFs were unchanged
after shutdown. This qualifies the partial file topology, not a
complete historical volume, writable native mount, or in-place
transaction. No physical target was used.

### Partial SFS in-place transaction, portable qualification

The portable writer now supports a distinct local SFS DURF recipe.
The reconstruction is rederived from the exact selected RDB PART
and the post-Quick Format bytes for every Apply, Resume and Undo.
No reference HDF or metadata backup is an input. An independently
approved IFF is required for a cold Resume/Undo. The receipt can
only describe the seven audited non-root metadata sectors; the
unchanged original primary sector is sealed separately. ABRT is
written first and only the four original signature bytes are
restored after the final full-disk digest and Disk Vet audit.
The mirror root and RDB never enter the write plan.

On each of the two prior native SFS fixtures, the host transport
tested eight interruptions (after ABRT, then after each metadata
write). All resumed to the independently audited partial result
and rolled back to the exact post-format input. Negative cases
included missing authorization, a wrong engine, altered unrelated
bytes, and a re-sealed, independently approved but false postimage.
The matched projected image was used only as a QA oracle.
Host 76/76; MC68000 built. The established WinUAE first-sector ABRT
matrix covers the stock SFS handlers, but this new transaction has
not yet been exercised in a native GUI or on a physical device.

Keep the new mode out of the GUI until it has explicit review of
the files included and the omitted structure, because a partial
rebuild can expose old sectors as free and subsequent allocation
could prevent further recovery. The legacy reference-assisted
SFS mode is unchanged.

The read-only `dolly-unformat-sfs --verify-projection CURRENT-HDF`
review lists the actual retained directory entries with their logical
sizes. It warns that unverified entries are omitted and later writes
can overwrite data still recoverable today. The list is not produced
by the framing-only survey. Local transaction preparation can return
the same review from the exact projection used to create its IFF,
without rescanning to populate a future UI. A cancelled or refused
preparation leaves no valid review or IFF. Native SFS GUI authorization
is not enabled by this change.

### Disk Vet review and native dispatch for partial SFS

On a selected SFS/0 or SFS/2 RDB partition, **Scan partition**
prepares the local proposal without an older image. A scrollable,
read-only list shows the audited drawer, names and sizes and
explains that unverified entries are omitted and later writes can
overwrite recoverable data. **Continue** only opens a second
requester; even then Dolly requires **Apply in place** before the
writer can run. Cancel or close in either window does not authorize
any write. The approved IFF bytes and selected partition are still
rechecked at Apply. Local SFS IFF Resume is separate from the
reference-assisted path and does not ask for a historical image;
the existing separate approval check still applies. **Use
reference...** remains available with ASL.

WinUAE AmigaOS 3.2 (dos.library 47.30), using disposable RDB
copies: Cancel from the review preserved each entire image.
The private SFS/0 GUI stopped after ABRT and two metadata writes,
saved an 8,556-byte DURF IFF, then cold-resumed with its separately
supplied fingerprint. The ordinary SFS/2 GUI completed a fresh
in-place Apply. Neither run attached a historical reference.
Both final images matched their independently audited partial
projections byte-for-byte; only the seven planned metadata
sectors differed from their respective Quick Format inputs. On a
separate read-only cold boot, AmigaDOS read all eight listed files
per variant with their expected SHA-256. Host suite 76/76 and both
MC68000 builds passed. No physical tests, no new OS 2.x test and
no claim of broader SFS coverage.

### DOS/0 and DOS/2 without a reference: selected-file shadow

The new portable read-only path takes just a clean post-Quick
Format volume and the user's exact selected surviving headers and
paths. It starts with DOS/0 and DOS/2 because OFS data blocks carry
an owner, sequence, byte count and checksum. The current root must
be empty. The initial implementation required every selected nonempty
file to be reachable through surviving drawer hash chains (see below
for the later root-level OFS extension). A surviving drawer's parent
pointer anchors the new partial tree, not proof of its historical
membership. Conflicting
retained names, including folded DOS/2 names, are refused rather than
ranked by timestamp. The ordinary bitmap ownership walker verifies
the entire selected OFS chain; it must not free any currently owned
sectors. The shadow is independently audited again. This verifies
surviving consistency, not byte freshness relative to the old disk.

On the natively formatted DOS/0 and DOS/2 WinUAE captures, the host
test harness passed only the post-format HDF, selected
`DIR/KEEP` (header 67), and derived exactly three metadata patches:
the drawer (66), bitmap (65), and root (64). `DIR/DISCARD` remained
excluded; all three retained data sectors remained unmodified and
were marked used in the shadow. Both source HDF hashes were unchanged.
Synthetic negatives cover wrong OFS owner, corrupted checksum, missing
drawer membership, duplicate names, nonempty root and unsupported
FFS. This is not yet a GUI, in-place write or native mount test.

The host test executable's private `--stage-local-qa` mode made
new sector-checked disposable copies; this mode is not exposed
by Dolly. The full-disk comparison found differences only at
LBAs 576–578 (root, bitmap and drawer); all file data, RDB and the
neighboring partition were unchanged. On separate read-only cold
boots, AmigaOS 3.2 in WinUAE (dos.library 47.30) listed
`DIR/KEEP` for DOS/0 and DOS/2 and did not list `DIR/DISCARD`.
The two 1,200-byte AmigaDOS readbacks matched the independently
retained test payload (SHA-256
`21a1c1b2f6810a48b95ea8cdc440497334ab826bbd24407907996002cbdf9ab2`).
Both test images were unchanged after shutdown. This qualifies
the projected filesystem layout, not the in-place transaction.

### Portable in-place transaction for local DOS/0 and DOS/2

The audited local selection now has a distinct OFS-local DURF
engine. It reuses the bounded DUF1 sector records and the existing
ABRT / dirty-root / ordered metadata protocol. Fresh Apply requires
explicit approval of the prepared bytes. Cold Resume and Undo
require an independently retained approval of the same IFF. No
historical image is read. Before a write, Dolly verifies the exact
RDB selection and full normalized pre-state, rebuilds the plan from
its surviving OFS tree and compares every patch with the IFF. The
root and bitmap are finalized and audited before the original
DosType is restored. The previous reference-assisted engine and its
receipt rules are unchanged.

On the host, both natively quick-formatted DOS/0 and DOS/2 captures
matched the previously cold-mounted projections exactly. For each
variant, five verified cuts (ABRT, dirty root, two metadata writes,
final root) resumed to that exact image or undid to the exact
post-format state. Synthetic tests also reject missing approval,
unrelated changes and a resealed receipt whose file key no longer
matches its plan. The optional test harness takes the projected HDF
as an oracle only. Host suite 76/76; MC68000 GUI builds passed. The
local engine is not yet attached to Disk Vet or tested writing via
WinUAE.

Disk Vet's selected-partition dialog now offers **Check surviving
data** for a fresh DOS/0 or DOS/2 selection, with **Use reference...**
preserved as an alternative. The partial result is reviewed before
a separate **Apply in place** confirmation. Dolly keeps the exact
reviewed IFF bytes in RAM, including the original disk digest, so
changes while the requester is open invalidate the approval rather
than silently producing a new plan. The native writer releases the
read-only scan guard, reacquires Inhibit, and rechecks the approved
state under the existing selected-partition write fence. Cold
Resume recognizes OFS-local IFF separately and does not ask for a
pre-format image. This change does not add OFS-local Start over
after ABRT when no approved IFF is available.

WinUAE on AmigaOS 3.2 (dos.library 47.30), using disposable copies:
DOS/0 stopped during in-place Apply, kept ABRT and saved a 4,524-byte
OFS-local IFF. After a cold start, Disk Vet resumed using that IFF
and the separately retained fingerprint. DOS/2 Cancel left the
entire input unchanged, then the ordinary build completed fresh
Apply. No pre-format HDF was attached in either run. Both results
matched their independently audited partial projections byte for
byte, including RDB and neighbors; independent read-only cold
boots recovered the exact 1,200-byte `DIR/KEEP` and did not list
`DIR/DISCARD`. Host suite 76/76; both MC68000 GUI builds passed.
No physical test or public release.

## DOS/4: reference-free partial reconstruction, host qualification

The local OFS planner now handles a clean empty DOS/4 Quick Format
scaffold with one empty root-cache page and verified retained drawer
cache chains (512-byte sectors). The root cache is generated from the
selected tree in its existing page. Below the root, a retained cache
record must independently agree with the corresponding surviving hash
chain and header (identifier, type, name, size, protection, timestamps
and comment). A cache-only pointer never introduces a file. Omitted
entries are stripped from the projected caches, but no cache block is
freed and no file payload is rewritten. Final ownership and DOS/4
cache audits still have to pass. This does not establish historical
freshness or recover the original root wholesale.

Host replay used an archived, natively quick-formatted DOS/4 HDF
without supplying a reference image to the planner or writer. All
three projections were byte-identical across the entire HDF to the
separately built reference-assisted oracles:

| Selection | Changed metadata sectors |
|---|---:|
| `Flock/Flock-note-00` | 8 |
| `Flock/Flock-note-36` | 8 |
| `Flock/Nested/Longish-name` | 9 |

The nested case also passed host Apply and 11 simulated interruption
points: Resume from the independently approved local IFF matched the
oracle; Undo restored the entire input byte-for-byte. The root cache,
retained drawer cache chains, directory headers, allocation bitmap and
root were the only changed structures in the committed projection.
Tests refused invalid and contradictory cache records, missing or
duplicated selected cache records, cache loops and corrupt OFS data.
The DOS/5 FFS variant remains outside this local path. The DOS/4
reference-free option passed a dedicated WinUAE AmigaOS 3.2 QA run:
Cancel left the complete HDF unchanged; Stop kept ABRT in the
selected partition and exported a 9,684-byte local IFF. Cold Resume
with the separately approved checksum required no reference image.
The whole image matched the independent oracle for
`Flock/Flock-note-00` (SHA-256
`d69ee2f36b54fb0a240cc4bd039772830e5f88d6b3f7db989a89c6d01d2ecc9f`),
and a further read-only cold boot opened the eight-byte file and
listed no sibling in Flock. Data outside the selected partition were
unchanged. The ordinary candidate now exposes the same guarded
option. One script-only fresh Apply attempt left the HDF unchanged
without capturing the outcome; the next ordinary-build run captured
“Unformat completed and verified,” matched the same whole-image
oracle and read the same eight bytes after a read-only cold boot
(SHA-256 `adafd0516eaf541502fdb6e77e6f8a51dbae14df830f30dde87a9be051148557`).
No physical tests or release.

## DOS/6: reference-free partial reconstruction

On a clean empty 512-byte DOS/6 scaffold, the local OFS engine can
reconnect a selected nonempty file under a surviving drawer. The native
106-byte component limit is enforced in both review and replay. The
existing ownership walk verifies extension and OFS data chains, claims
valid external comments for the selected file and drawers, and folds
NumBlocksUsed into the final root. A bad comment checksum or owner
refuses the plan. Neither comment nor file payload is rewritten.

Unformat's candidate scan now follows extended OFS chains, including
large DOS/6 files. It checks extension ownership, bounds and duplicates
and verifies the sequence, byte counts, links and sums of the OFS data
sectors. Ordinary Undelete retains its former OFS limits. Host tests
cover a valid 73-block chain, a corrupt tail, a wrong extension owner,
long names and external comments. All 76 host tests and the MC68000
GUI and FFS plugin builds passed.

In the archived derived 72-byte-component DOS/6 case, the projection
matched the separate reference-assisted HDF byte-for-byte; host
Apply, Resume and Undo passed across five interruption points. A
different archived sample with insufficient surviving evidence was
refused. Host verification still does not claim that generic historic
content can be dated or that missing metadata can be guessed.

The ordinary GUI and rebuilt FFS plugin on WinUAE AmigaOS 3.2 selected
and restored the 83,583-byte file in place, without a pre-format image
attached. The complete result matched the oracle (SHA-256
`be889b60e970eb5603254733a1fba2c34448acdbd6175eafedcc938d4c01dc14`).
Only LBAs 1130, 1144 and 1145 changed (drawer, root, allocation bitmap);
RDB and all external comments and file blocks were unchanged. On the
read-only cold boot, the selected file SHA-256 was
`30778775d64e5d14740ab04675c2fe251a1a2dc06e66db9d658a784ac720836a`,
both comments were listed exactly and the unselected sibling was absent.
The unmounted fixture was refused before writing; automatic mounting was
enabled on a separate QA copy only.

WinUAE 3.2 also passed Stop after three verified writes in the private
fixture-gated build. Only the selected boot marker (ABRT), the drawer
and the provisional root differed at Stop. The optional restore file
was a 4,524-byte local FORM DURF; the ordinary build accepted it after
a cold start with its independently approved SHA-256, with no
reference ASL prompt. After another read-only cold start the recovered
file and both comments matched the fresh Apply run, as did the whole
HDF.

The selection lists shorten captions according to the active font and
available width. The full path still drives selection and verification.
On a 640-pixel WinUAE screen, the two paths formerly hidden behind a
shared long drawer became visibly distinct: the long filename keeps
its beginning and end, and the short leaf `tiny.txt` stays visible.
The chosen item stayed readable in the right pane; the ordinary build
then wrote the same reviewed file and matched the full HDF oracle.
No physical tests or release.

## DOS/1, DOS/3, DOS/5, DOS/7: empty-file evidence without a reference

An FFS header and its extension chain describe where a file's bytes
were stored, but an ordinary FFS data sector carries neither an owner
key nor a checksum. The current bitmap can show that a sector is free;
it cannot distinguish the former file bytes from unrelated bytes
written since. A valid header and free sectors alone are not enough
for reference-free in-place Unformat. See the [ADF format
documentation](https://adflib.github.io/FAQ/adf_info.html).
The native reference dialog now explains this difference.

The portable planner accepts a bounded metadata-only case: an empty
file (zero size, no first block, data pointers or extension) whose
exact path is corroborated by the retained drawer chain. The new
empty root must audit successfully. Detached top-level files and
ambiguous names are still refused. DOS/5 cross-checks the retained
cache record, and DOS/7 verifies and preserves the external comment.
The overlay claims metadata only, not a sector previously used as
payload. The IFF decoder carries these local plans under the existing
engine ID; the transaction rederives the exact plan before writing.

Host tests exercised DOS/1, DOS/3, DOS/5 and DOS/7, including refusal of
nonempty selections even on a readable image, and empty headers with
stale data/extension pointers. All four passed guarded Apply and
simulated interruption followed by IFF Resume and Undo at every
pre-commit write boundary: seven boundaries for DOS/5 and five each
for DOS/1, DOS/3 and DOS/7. DOS/5 rebuilt the root and drawer cache
without the omitted file; DOS/7 kept the verified external comment
byte-for-byte. The bitmap claimed no historical file data; Resume
matched the uninterrupted whole image and Undo matched the original
whole image, including the RDB and neighboring partition.

The ordinary Unformat GUI now lists canonical empty FFS file headers
under surviving drawers. The same selection view offers **Check
surviving metadata**, then the existing in-place confirmation. Empty
files must be selected separately from files with data and cannot use
the HDF export route. The planner still revalidates the directory
links, cache/comment evidence and allocation before any write.
Root-level and unresolved empty candidates are not shown. Normal
Undelete and reference-assisted recovery of nonempty files are
unchanged.

Host scan coverage verifies that an empty file becomes selectable
only in Unformat, never exportable, and that residual pointers and
missing ancestors are rejected. The ordinary MC68000 GUI and FFS plugin
compile; host suite 76/76.

WinUAE AmigaOS 3.2 (dos.library 47.30, 8 MiB Fast) validated the
ordinary DOS/1 in-place path on a disposable, synthetic DOS/1 fixture
derived from the archived quick-format RDB test image. No pre-format
image was mounted or requested. The HDF matched the host projection
byte-for-byte: only the root, bitmap and retained drawer changed (LBAs
576–578). After a cold restart with the HDF read-only, AmigaDOS listed
and copied `DIR/KEEP` as a zero-byte file; `DIR/DISCARD` remained absent.
The follow-up on the same emulator covered the remaining odd variants:

| Variant | GUI path | Cold readback and exact HDF check |
| --- | --- | --- |
| DOS/3 | Stop after writes in the private QA build, Save restore file, then restart and Resume with the ordinary build (4524-byte FORM DURF) | ABRT remained before Resume. After Resume, only LBAs 576–578 differed from the original, exactly matching the local projection. `DIR/KEEP` opened at 0 B; `DISCARD` was absent. |
| DOS/5 | Ordinary Apply in place, without a reference | `Nested/Data` opened at 0 B; exactly LBAs 1130, 1144 and 1145 changed (root cache, root, bitmap). The first automation run returned with no changes; a separate run confirmed the write and readback. |
| DOS/7 | Ordinary Apply in place, without a reference | The selected long name and external comment were present in AmigaDOS, and the file opened at 0 B. Exactly LBAs 1144–1145 changed; the comment sector stayed byte-for-byte identical. |

All follow-up fixtures were disposable variants of archived quick-format
RDB images. They prove the GUI and native write/readback paths for
empty files, not historical payload recovery or physical hardware
behavior. No release.

## Mixed empty and nonempty OFS selection without a reference

DOS/0, /2, /4 and /6 can now restore canonical empty files alongside
files whose surviving OFS data chains pass the same owner, sequence,
length and checksum checks as before. Empty entries with any residual
data pointer or extension are rejected. The selected empty header
claims no data sectors; directory, cache and comment validation is
unchanged. Ordinary Undelete is also unchanged. A selection containing
empty files uses the in-place path, not HDF export. Nonempty FFS
admission remains unchanged.

Host tests verified mixed selections across all four OFS variants,
including an inconsistent DOS/4 cache, both DOS/6 external comments,
and refusal if the selected nonempty file's OFS checksum fails. The
DOS/0 transaction passed Apply plus Resume and Undo at all four
pre-commit write boundaries, leaving the RDB and neighbors unchanged.

WinUAE on AmigaOS 3.2 tested the ordinary GUI on a disposable DOS/0 RDB
fixture derived from the native Quick Format capture. The first run
did not change the HDF. The repeat matched an independently constructed
root/bitmap image byte-for-byte; only LBAs 576 and 577 changed. A
read-only cold boot read 1200-byte `DIR/KEEP` with its known SHA-256
and zero-byte `DIR/DISCARD`. No pre-format HDF was attached, and no
physical test or release was made.

## Empty entries in a corroborated SFS/0 or SFS/2 drawer

The local SFS reconstruction can now keep an empty regular file
alongside the verified data-bearing files in the same drawer. It
requires the same independently corroborated OBJC, HTAB and node slot
as for a nonempty entry, a zero size and zero first data block, and
no explicit extent owner contradicting the empty entry. It adds the
object node but no extent or bitmap claim and does not read or
fingerprint payload for the empty file. Existing nonempty extent
checks, the final independent audit, the native IFF format and the
seven-sector write fence are unchanged. This does not broaden the
planner to arbitrary drawers or all-empty detached journals.

`tests/qualify_unformat_sfs_empty.py` adds `OldTree/Empty.bin` to
disposable variants of the two archived native Quick Format
captures, with no older image as input. On the host, both projected
drawers contained nine files: eight unchanged 32 KiB files and the
new 0 B entry. Each kept eight extents and changed only the same seven
metadata sectors. The alternate fixtures with a residual data key,
a contradictory node container or an old extent explicitly naming
the empty object were refused. Both variants passed guarded Apply
and all eight Stop/Resume/Undo boundaries; Resume matched the
projection and Undo returned the original fixture exactly.
Host suite 76/76; ordinary MC68000 GUI and SFS plugin compile.
WinUAE on AmigaOS 3.2 (dos.library 47.30, 8 MiB Fast) now verifies
ordinary GUI Apply for both SFS variants without a pre-format image
attached. Each final image matched its host projection byte-for-byte:
only absolute LBAs 514, 515, 516, 518, 519, 520 and 546 changed.
Separate read-only cold boots copied `OldTree/Empty.bin` as 0 B
and all eight 32 KiB files with their expected SHA-256. A first
pass used an empty file with all access bits cleared; it confirmed
that Dolly retained the file's protection and AmigaDOS denied
the read. The fixture generator now copies the existing file
protection into the new entry. No runtime change was needed.
Both mixed fixtures also completed Stop and IFF Resume in WinUAE.
The private QA build accepts only the known fixture digests and held
at a checkpoint after ABRT and two verified metadata writes. Stop
left changes at absolute LBAs 512, 514 and 515. Dolly saved an
8,556-byte FORM DURF receipt via ASL for each variant. After a fresh
boot, the ordinary build accepted that receipt and its separate
SHA-256 fingerprint without a pre-format image, and reproduced the
uninterrupted Apply output byte-for-byte. A further read-only cold
boot copied the empty file and verified all eight payload hashes
for each variant. No physical tests or release.

## PFS/3 with a fragmented payload and an empty file

`tests/qualify_unformat_pfs_mixed.py` derives a disposable mixed
fixture from an archived native Quick Format capture. The retained
drawer contains the original `Ref/Ref.bin` split across two
nonadjacent 24-sector runs and `Ref/ZeroBin` at 0 B with an
independent empty anode. The historical allocation bits track
the relocated data. The previous audited PFS projection is used
only as an oracle, not as a pre-format source or engine input.

The existing reference-free implementation passed without runtime
changes. Both the read-only projection and host Apply matched the
oracle; all three Stop/Resume/Undo boundaries passed. Overlapping
runs, an empty chain with a successor, two files sharing an anode,
and a stale historical bitmap were all refused.

WinUAE AmigaOS 3.2 used the ordinary build on a single disposable
RDB HDF with automount disabled on the test PART. Fresh GUI Apply
changed exactly absolute LBAs 514 and 515, preserving the RDB,
historical anode chain, and both payload runs. A separate
read-only clone with the original mount setting cold-copied
`Ref.bin` (24,576 bytes, SHA-256 matched the archived payload)
and `ZeroBin` (0 bytes). This qualifies the existing whole-tree
proposal, not per-file selection or arbitrary PFS layouts. No
physical tests or release.

### Review the PFS tree before Apply

The reference-free PFS/3 path now presents a scrollable, read-only
**PFS Unformat - Review files** before the separate **Apply in place**
confirmation. The rows are collected from the final independent audit
of the exact read-only projection used to create the IFF, not from
the preliminary detached-root scan. They show full paths, file sizes
(including zero), drawers and verified links. Ambiguous names cannot
simulate separators or extra lines in the review. The view is bounded
and counts entries it cannot display. It does not change the proposal,
verify historical file contents, or offer selection of individual
files. The transaction and IFF format are unchanged.

The mixed PFS fixture checked the exact paths, sizes, and clean
review state on Cancel during host preparation. Host tests 76/76;
MC68000 GUI and PFS plugin compiled. On AmigaOS 3.2 in WinUAE,
Cancel from the ordinary build's review left the entire test HDF
unchanged. A fresh copy proceeded via Continue and Apply, modified
only LBAs 514 and 515, and cold-read both files with their expected
sizes and the nonempty file's original payload hash. No older image,
physical hardware or release was used.

### Selective PFS proof: omit one regular file (read-only)

The host test now derives a second, read-only view from a fully
audited compact PFS/3 candidate. The omitted regular file must match
both its anode number and the exact reviewed path. The current scope
is one file without hard-link aliases, an anode chain contained in
one anode block, and at most one affected data bitmap page. The full
tree must fit the bounded review. It keeps directories, including
an empty drawer that results from an omission. It drops the reviewed
directory entry, clears only its anodes, and if needed updates the
data bitmap and root free-block count in RAM. The independent Disk
Vet audit must accept the reduced tree. It never writes metadata or
payload to the source, and does not create an IFF.

For the mixed fixture, selecting against `Ref/ZeroBin` or against
`Ref/Ref.bin` produced the two possible one-file views. With the
empty file omitted, no data allocation bits changed. With the
fragmented 24 KiB file omitted, exactly its two 24-sector runs
became free in the overlay. Every byte outside the expected metadata
matched the whole-tree oracle, including both payload runs. A
mismatched path or anode, or cancellation, returned no view. This
is a proof for a future file selection workflow; the ordinary GUI,
Apply and Resume still restore the complete verified PFS tree.


## Root-level nonempty OFS files without a reference

The local OFS planner can now reconnect a selected nonempty file whose
checksummed header names the root as its parent. There is no surviving
forward link from the quick-formatted root. The complete OFS data
chain must independently corroborate the header, owner, sequence,
length, next pointers and checksums; competing names or forward links
from other drawers are refused. This is a new partial tree, not proof
of original root membership or historical byte freshness. Root-level
empty files and nonempty FFS files are not admitted by this rule.

Host proof covered DOS/0, /2, /4 and /6, including root cache generation
and a retained external long-name comment. It refused bad checksums,
wrong owners and sequence, a competing name, or a stale forward link
from another drawer. DOS/0 and /2 passed all four guarded interruption
points for the new path. In WinUAE AmigaOS 3.2, a disposable DOS/0 image
derived from the mixed OFS capture restored only the selected 1,200-byte
root-level `KEEP` without a pre-format image, changed only disk LBAs
576 and 577, and matched the independent byte oracle. After a read-only
cold start the payload matched and the unselected directory was absent.

### A corroborated empty file in the OFS root

A canonical empty file can now be selected alongside a nonempty OFS
file in the root. The empty entry must be the tail of a hash chain:
the selected nonempty entry must be its only surviving predecessor,
both headers must independently name the root and hash to the same
bucket, and the complete OFS data chain of the predecessor must pass
the ownership walk. A different drawer's forward link, an unselected
or missing predecessor, a cycle, a different bucket, or damaged
payload evidence still prevents the plan. This does not certify
historical freshness, and does not make standalone root-level empty
files or raw FFS payloads eligible.

Host tests exercised DOS/0, /2, /4 and /6, including root-cache and
long-name metadata. DOS/0 and /2 passed Apply, IFF Resume and Undo at
all four interruption points each. Both reconstructed files matched
the independent metadata oracle and only the bitmap and root sectors
changed; Undo restored the entire image. The full host suite passed
76/76 and the ordinary MC68000 build succeeded.

The Unformat chooser now surfaces a root-level empty candidate only
from a nonempty OFS predecessor with a fully verified data chain and
a compatible surviving hash link to a free, canonical empty tail.
The selection verifier still checks both exact headers, requires both
files, and refuses competing links. Undelete and file export are
unchanged. Host tests cover a valid pair, a wrong data owner, an
incorrect bucket, and a cycle. The full host suite and MC68000 build
also passed after this chooser change.

Automated WinUAE/AmigaOS 3.2 qualification used only disposable
DOS/0 HDF copies, with no pre-format reference. With a contradictory
old drawer link still present, verification offered no write and the
whole image stayed byte-identical. With that link absent in the
positive fixture, the ordinary chooser accepted both root files
(`AN`, 1,200 bytes; `BA`, 0 bytes). Apply in place changed only
disk LBAs 576 and 577 (root and bitmap); the entire HDF matched an
independent expected image. A read-only cold start listed both
files, and read-back confirmed the exact original payload and
empty file. No physical hardware test was performed.

### A root-level FFS empty file linked from a surviving drawer

A canonical empty file in the FFS root can be restored alongside
a selected empty file in a corroborated drawer. The drawer must
be reachable from the selected nested path and still point from
the correct bucket to its selected direct child or descendant
drawer. Its surviving same-bucket forward link must be the unique
predecessor of the empty root tail. Disk Vet checks the underlying
selection and allocation plan separately; no raw FFS data blocks
participate. The chooser does not expose a standalone root empty
file without this lead, and selecting it alone cannot authorize a
write. Undelete file export is unchanged.

Host fixtures exercised DOS/1, /3, /5 and /7, including the directory
cache and an external comment. They refused a missing drawer link,
a conflicting predecessor, or a different bucket. DOS/1 and /3
each passed four interruption points with exact IFF Resume and Undo.
The full host suite passed 76/76; the ordinary MC68000 build succeeded.

WinUAE on AmigaOS 3.2 exercised the ordinary DOS/1 selection and
Apply in place with no pre-format reference. Only disk LBAs 576 and
577 changed; the entire disposable HDF matched an independent oracle
(SHA-256 `71eadb9576c43e7e3a26d6bb48afc47ab1d4706bbb037355de8d679b300fdc94`).
After a read-only cold start both `AN/KEEP` and root-level `BA`
were readable and exactly zero bytes. This is emulator evidence,
not a hardware result.

### More than one empty file in a surviving root hash chain

The same OFS-file or FFS-drawer witness can now anchor a complete
suffix of several canonical empty files in one root hash bucket.
The chooser requires a bounded, terminating sequence and does not
export those files through Undelete. In-place verification requires
the selected witness and all empty files in that sequence, with one
incoming link per entry and no competing historical names or links.
Cyclic, unanchored, and incomplete selections are refused. The
verification requester explains which companion selection is needed.
The overall selection limit of 16 files is unchanged.

Host fixtures exercised both DOS/0 and DOS/1, rejecting a missing
middle member, a missing final member, a cycle with or without an
anchor, and a competing link. DOS/1 passed Apply, IFF Resume and
Undo at all four simulated interruption points with two empty root
entries and an empty file in the corroborating drawer. Host: 76/76;
ordinary MC68000 build passed.

WinUAE on AmigaOS 3.2 also passed the ordinary DOS/1 in-place
workflow on a disposable disk without a pre-format image. All
three selected files (`AN/KEEP`, `BA`, `FU`) read back as zero
bytes after a read-only cold start. Only root and bitmap sectors
(576 and 577) changed, and the complete HDF matched the independent
oracle (`e136544ee1a69d9572c8c0f39707ddd5afd0c61b3ad249d8dce7c9261066aa96`).

## Current image-free coverage and early Start over

The original notes in this document describe successive milestones.
Current in-place coverage without a pre-format image is:

| Format | Evidence required for a fresh local write |
| --- | --- |
| OFS DOS/0, /2, /4, /6 | Corroborated paths and complete OFS ownership/sequence/checksum chains; eligible empty selections require surviving links. DOS/4 cache and DOS/6 external comments are checked separately. |
| FFS DOS/1, /3, /5, /7 | Canonical empty entries with corroborated paths or a verified root chain. Raw FFS payload is not treated as verified from a header and bitmap alone. |
| SFS/0 and SFS/2 | Bounded, audited selection derived from surviving journal and object/allocation metadata; not an arbitrary lost volume. |
| PFS/3 | Bounded, audited reconstruction from surviving current-generation metadata. A mount may already have overwritten the necessary evidence. |

A **pre-format HDF** and a **restore IFF** serve different purposes.
Fresh local reconstruction does not require either. Resume of a
partially written approved plan still needs its restore IFF and
separate approval. Early OFS/FFS **Start over** can instead create a
new in-memory plan without either file when the ABRT-marked partition
still audits as the empty post-format filesystem. It proposes a fresh
selection for approval. The planning view substitutes only DosType,
not the root, bitmaps or directory/cache blocks. Under Inhibit the
writer verifies the actual ABRT sector (including the other 508
bytes), the exact raw metadata state and the whole-medium digest
before any write. It does not write ABRT a second time and restores
DosType only after the final audit.

Host tests exercised DOS/0, /1, /2, /3, /5 and /7 with early Start
over, read-only rejection of an unmarked or dirty partition, refusal
after a changed boot or neighboring sector, new approval, and
subsequent Resume of the newly interrupted reconstruction. All 76
host tests and the ordinary MC68000 build passed. A dirty local
partition is not made writable by an inferred pre-state; the
reference-assisted legacy path is separate. SFS/PFS no-IFF Start
over and optional metadata backups are not covered by this change.

WinUAE/AmigaOS 3.2 exercised the ordinary DOS/1 **Actions... →
Start over...** path on a disposable disk marked ABRT with its
post-format metadata intact. A preview-only run left the complete
disk byte-identical. On a separate copy, a newly confirmed selection
restored `AN/KEEP`, `BA` and `FU` without any restore IFF or historical
HDF. Only the DosType sector, root and bitmap differed from the
marked input (LBAs 512, 576, 577). The complete output matched the
independent expected image and all three empty files read back after
a read-only cold start. This is emulator evidence only.

### Early Start over for SFS/0, SFS/2 and standard PFS/3

The interrupted-partition dialog now offers a new local review for
SFS and PFS, including the existing file selector. Neither a
pre-format image nor an old IFF is required. The review substitutes
only the four-byte signature; its normal scaffold and ownership
checks are not weakened. For SFS the RDB signature must validate the
retained primary-root checksum; the existing planner verifies the
second root and intact empty scaffold. For PFS/3 the rule is limited
to the standard PFS3AIO boot area (the remaining bytes of both boot
sectors must be zero) with a surviving PFS/1 root at block 2. This
is the layout produced by [PFS3AIO's format code](https://github.com/tonioni/pfs3aio/blob/master/format.c#L313-L347);
other boot layouts or unknown signatures are refused.

The writer rederives this fresh plan and requires a newly approved
exact receipt in memory, the original metadata for every planned
patch, and the same logical whole-medium digest under isolation.
It keeps ABRT instead of rewriting it and restores only the known
DosType after the final audit. A partial write is not treated as an
initial state of the approved plan. If Start over refuses, the
independently approved IFF is still required for Resume.

Host tests exercised standard PFS/3 with and without selective
omissions and SFS/0 and SFS/2 with whole, mixed, and empty-only
selections. They checked boot evidence, preview without writes,
approval denial, a changed sibling byte, refusal of the exercised
written prefix, and Stop followed by an authenticated Resume.
Host suite 76/76; the ordinary MC68000 build passed.

WinUAE on AmigaOS 3.2 passed **Actions... → Start over...** from
ABRT on disposable standard PFS and SFS/2 copies, without an old
IFF or pre-format HDF. PFS kept only `Ref/KeepBin` and restored
the PFS/1 signature; only disk LBAs 512, 514, 515, 538, 546 and 548
differed from the marked input. SFS/2 kept `OldTree/Ref00.bin`
(32 KiB, verified byte-for-byte) and `OldTree/Empty.bin` (0 B).
Its only differences were disk LBAs 512, 514–516, 518–522 and 546.
Both complete images matched independent expected images; both
cold readbacks excluded the unselected files. SFS/0 Start over was
qualified on the host, not in this emulator pass. No hardware test.

### Host-only OFS/FFS snapshot proof

`dolly-image backup-unformat CLEAN.raw NEW_BACKUP` builds and reopens a
versioned DUMB v1 snapshot for stable, standalone 512-byte DOS/0–3
volumes with two reserved blocks, inline bitmap pages and at most 8,192
regular files/directories. It stores the old root and bitmap sectors,
geometry, timestamp, a boot identity digest and a manifest with entry
names/parents, header digests and SHA-256 evidence for each file's
logical contents and extent order. It does not store file payloads.
A second rooted audit must reproduce the published bytes. The file is
uncompressed; neither original source nor an existing output is replaced.

`dolly-image unformat-from-snapshot QUICK.raw BACKUP [NEW_COPY.raw]`
requires a clean, empty current scaffold with identical geometry,
boot identity and root/bitmap positions. It overlays only the old root
and bitmaps; entries and file payloads come from the current input and
must reproduce the complete old manifest. Missing metadata, a changed
file, a nonempty destination scaffold, special entries or an unsupported
layout cause refusal. Omitting the output path previews only. Providing
it explicitly selects this whole historical snapshot for a **new copy**,
never for in-place writes. The copy is staged, verified and reaudited,
and the current input is rechecked before publication. A checksum is
not authentication of the historical source or a guarantee of
pre-format recency.

On Amiga, open a checked flat DOS/0–3 image in **Disk Vet → Actions**.
**Save metadata backup** creates the same optional metadata file;
**Recover from metadata backup** verifies an empty quick-formatted
image against the chosen file, shows its date in Warning Review, and
publishes only a new verified RAW image. Before publication the reopened
working file must match every byte of the final recovery projection,
including free blocks and padding. It recovers the complete
selected historical snapshot rather than applying per-entry selection.
The native path limits the snapshot to 384 files and directories and
60 KiB of serialized data; it does not operate on a live disk or
selected RDB partition. In-place recovery and other filesystem
versions are outside this snapshot path. Existing Dolly Unformat
modes are unchanged and do not require a backup. WinUAE and physical
qualification are tracked separately.

## Native snapshot recovery check

A visible MC68000 WinUAE run with the stock `bf9fd84` GUI and its
matching plugins used detached disposable flat DOS/1 images. Actions
saved and independently read back a 1,368-byte metadata packet. The
Save requester Cancel left no backup. Recovery refused an existing
output name, left the sentinel file unchanged, showed the captured
date in Warning Review, and left no image after Cancel. With an
explicit new path, the restored image matched the original full
image byte for byte (SHA-256
`59a4b7246e7ac85339d8b5ec417bf2adcff573116f98896abbfb5fa436269176`).
Changing the preserved file data caused refusal with no final or
staged output. All original fixtures and package files retained
their hashes. The native run qualifies detached DOS/1 on this
profile, not physical media, selected partitions or all DOS variants.
