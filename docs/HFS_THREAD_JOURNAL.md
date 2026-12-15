# Disk Vet: Classic HFS catalog-thread restore files

Disk Vet repairs one proven missing directory thread or flagged file-ID
reference in a detached, flat HFS Standard ShapeShifter FileDisk. It writes
only the 512-byte Catalog leaf and 512-byte Catalog header. HFS Plus/X,
APM images, raw partitions and physical disks do not acquire this in-place
option. Repair to a new image remains separate.

1. Quit ShapeShifter or detach the FileDisk before opening Disk Vet.
2. Choose Repair in place for a verified thread repair. Save a new external
   restore file on a different non-RAM volume and review the intended
   changes. Dolly will not overwrite an existing restore file.
3. After an interruption, choose Restore repair journal for the same
   FileDisk. Finish repair completes the writes; Undo repair restores
   the original damaged metadata. If the volume size, any unaffected
   bytes or either target sector no longer match, Dolly refuses to write.

Dolly verifies exclusive AmigaDOS access using the same file identity and
a pinned parent, rederives both sector edits under that lock, flushes and
reopens the external journal before the first write, and flushes and checks
each submitted sector. Keep the restore file; Dolly never deletes the
published journal. FORM HFTX v1 is distinct from Unformat and is not a
metadata or image backup.

## Developer verification

The host CTest hfs_thread_journal_v1 checks two synthetic archives from
the original native HFTX QA. The optional MC68000 dolly-hftx-native-qa
target loads the adjacent Plugins/hfs.plugin and calls the same DOS adapter
as Disk Vet. Run it on disposable WinUAE disks with two independent freshly
formatted FFS volumes, VOLWORK: and VOLJOURNAL:, and copies of the QA inputs:

| VOLWORK: file | Starting image | VOLJOURNAL: file |
| --- | --- | --- |
| FileFresh.hfv | FileMissing.hfv | none |
| DirFresh.hfv | DirectoryMissing.hfv | none |
| FileFinish.hfv | FileHeaderOnly.hfv | FileFinish.iff = FileRestore.iff |
| DirFinish.hfv | DirectoryLeafOnly.hfv | DirFinish.iff = DirectoryRestore.iff |
| FileUndo.hfv | FileLeafOnly.hfv | FileUndo.iff = FileRestore.iff |
| DirUndo.hfv | DirectoryHeaderOnly.hfv | DirUndo.iff = DirectoryRestore.iff |
| Wrong.hfv | FileHeaderOnly.hfv | Wrong.iff = DirectoryRestore.iff |
| Changed.hfv | FileHeaderOnly.hfv | Changed.iff = FileRestore.iff |
| Busy.hfv | FileMissing.hfv | none |
| Same.hfv | FileMissing.hfv | none |

The runner deliberately mutates Changed.iff on the disposable volume.
Validate successful Finish/Fresh files against the respective Expected
image, Undo against Missing, and refusals against their starting bytes.

The optional dolly-hftx-race-qa target additionally swaps a second identical
file into the selected name in the acquire/reopen gap (test hook only, absent
from Dolly and dolly-hftx-native-qa). On VOLWORK: stage Race.hfv and
RaceSpare.hfv as separate copies of FileMissing.hfv. Both Race.hfv and
RaceOriginal.hfv must remain byte-identical to FileMissing.hfv. No Race.iff
may exist, and the stale selection must be cleared.
