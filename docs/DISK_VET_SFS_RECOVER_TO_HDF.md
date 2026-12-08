# Disk Vet: Recover to HDF

Open an offline SFS/0 or SFS/2 **RDB image** in Disk Vet (File). When a scan
offers corroborated linked files, open **Actions... → Recover to HDF...**,
select the files and confirm the warning. If a separate repair is also
available, **Files...** opens this action. Choose a new destination file on a
different AmigaDOS volume. The original source is opened read-only.

Dolly creates a new, non-bootable **DOS/1 FFS** RDB HDF with one 512-byte-block
partition. It neither generates missing SFS roots nor replays a transaction
journal. A complete structural match does not prove that the original file
contents survived. The output files therefore remain marked `.unverified`.
Historical candidates that are not corroborated linked entries are not offered
in this HDF action.

The files are stored in the root as `item-01.unverified`,
`item-02.unverified`, and so on. `Recovery-manifest.txt` maps each of these
names to the original filename, RDB partition number, relative metadata block
and byte count. The name is losslessly quoted: `\xHH` represents one byte,
and literal backslashes and double quotes are escaped in that form. Neither
long names nor names that differ only by case can overwrite another file.
Original directory paths, protection bits, dates, comments and other source
metadata are not restored.

The first version supports up to 12 selected linked files and **8 MiB total
recovered payload** per image. That is a conservative qualification bound for
this path, not a DOS/1 format limit or an Undelete limit. It keeps the fresh
volume within classic inline bitmap geometry and bounds output and audit sizes.
An over-limit selection is rejected before the destination is staged; select
fewer files or export to a directory. Empty files are not offered by the linked
export. Partitions, mounted volumes and direct devices are not inputs to this
initial file-to-HDF path.

Dolly revalidates the linked source filesystem and all selected file plans,
stages the output in a new private `.part` drawer and rereads each written
batch. It checks the source content again before completing the HDF, and
requires a complete clean Disk Vet audit of the staged FFS filesystem before
renaming it to the final name. Existing final files or staging drawers are
never replaced. Stop or a failed check discards provisional output; if DOS
cannot remove staging, Dolly reports the incomplete drawer. The new image can
be inspected separately without touching the old disk.

## Host regression

Host test suite: 55/55. The independent DOS/1 reader test traverses the root hash chains, file headers,
extensions and bitmap. It verifies four exact payloads including a file
larger than 72 FFS data blocks, two original names sharing the first 30
characters, and a case-only name pair. All four entries and the manifest are
separate. It also checks size rejection before I/O, historical evidence
refusal, out-of-order or incomplete input, Stop in multiple phases and sink
write failure. A synthetic collision fixture independently opened in
`amitools` with a clean FFS consistency check. No such dependency is required
by Dolly at runtime. The serializer also wrote and independently reread a file
exactly at the 8 MiB cap, using multiple inline bitmap pages. Both the collision
and cap images passed a clean read-only Dolly Disk Vet audit. The collision
fixture does not imply that an ordinary
native SFS directory can create case-only duplicate entries.
