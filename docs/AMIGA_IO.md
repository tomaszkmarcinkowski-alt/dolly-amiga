# Dolly — experimental AmigaOS native I/O

On the tested FS-UAE 3.1.66 IDE configuration, ATA IDENTIFY could read from
the previous multi-sector transfer's buffer offset. This corrupted the
ROM V37 device's SCSI inquiry and capacity responses. When INQUIRY reports
success with an invalid identity on the verified ROM `scsi.device` V37
path, Dolly retries after a successful single-sector read of LBA 0 into
Chip RAM. A failed retry discards that SCSI probe. The normal large-offset
limits and write checks still apply.
[FS-UAE 3.1.66 IDE implementation](https://github.com/FrodeSolheim/fs-uae/blob/f5bf0271008d6c16eb255475345ee9af1ef3ce7c/src/ide.cpp#L299-L334)

**Status:** native MC68000 build and FS-UAE checks completed for the qualified UAE-IDE read path. The device backend remains read-only. Create Image writes a staged file on a separate destination.

## Architecture

The portable `DollyBlockSource` owns a caller-provided backend and enforces range checks. The POSIX file adapter resides in `src/dolly_file_source.c`; the separate device adapter is `amiga/dolly_amiga_source.c`, with `DollyAmigaDeviceOptions` in `include/dolly_amiga_source.h`.

`DollyAmigaDeviceOptions` deliberately requires **explicit, trusted** device size, physical block size and maximum transfer size. These are **not guessed** from an unverified driver. A bad capacity value or controller DMA constraints can invalidate the safety guarantee; the native picker uses explicit read-only queries and the backend requires explicit DMA constraints.

## Initial read path

1. Create a message port and I/O request, with additional request room for driver compatibility.
2. `OpenDevice(name, unit, ...)` for the explicitly selected unit.
3. Query NSD capabilities with `NSCMD_DEVICEQUERY`; validate response length, format, device type, command list.
4. Use `CMD_READ` only for requests completely inside the first 4 GiB; use `NSCMD_TD_READ64` beyond or across the boundary **only if the driver advertised it**.
5. For the 64-bit command, the high 32 bits of the byte offset go in `io_Actual` **before** `DoIO()`; `io_Offset` holds the low 32 bits. The device normally replaces `io_Actual` with the transferred byte count.
6. Require block-aligned offsets and transfer lengths; cap each transfer by the resolved `max_transfer_bytes`. Use a bounce buffer allocated with the resolved memory attributes and `MEMF_PUBLIC`. The adapter requires explicit DMA constraints and checks start address, alignment and buffer extent; controller-specific bus reachability and cache requirements still require hardware validation.
7. Close the device, free its request/message port and memory on all paths.

The source adapter is **read-only**. The separate [device write adapter](DEVICE_WRITE.md) is a development target.

## Automatic settings and manual override

[Surface Scan](SURFACE_SCAN.md) and [Create Image](CREATE_IMAGE.md) use
the same raw read policy:

1. Auto uses the checksum-validated RDB partition's `Mask`,
   `BufMemType` and `MaxTransfer`. A logical source is matched to
   an on-disk RDB extent. Whole-unit reads intersect the masks,
   combine memory requirements and use the smallest transfer limit
   declared by the validated partitions.
2. With missing or incomplete RDB parameters, including MBR sources,
   an Intuition requester offers **Continue**, **Settings** and
   **Cancel**. Continue fills missing fields with the stock
   `scsi.device` defaults: `Mask=0x00fffffe`, Chip RAM with
   `MEMF_24BITDMA` and 16 KiB per transfer (at least one sector).
   Valid RDB fields and manual overrides still apply. Settings ends
   the current attempt and opens preferences. Start again to retry.
3. The middle **Settings** button opens preferences. With a selected
   physical, partition or logical source, the three per-unit fields
   accept decimal or `0x` hexadecimal values. Blank means Auto.
   **Reset Auto** clears the editable per-unit fields. **Save** applies and
   persists every accepted change. **Cancel** discards the edits. Initial
   geometry and table discovery use small read-only probes before RDB is
   available.

`Mask` constrains the complete DMA allocation and its start alignment.
`BufMemType` supplies Exec allocation attributes, and `MaxTransfer`
caps the sector-aligned request size. Dolly normally caps batches at
16 KiB, or one physical sector when the sector is larger. Invalid
combinations and incompatible allocations stop the operation.

Controller-specific handling is reserved for known configuration
incompatibilities. The active `scsi.device` below version 43 is
limited to 4 GiB by default. The explicit **Bypass legacy scsi.device
4 GiB limit** setting permits NSD capability discovery on those older
drivers. Reads above the boundary still require verified NSD READ64
or the existing INQUIRY-qualified UAE-IDE READ(10) path.

**Verify writes by reading sectors back** defaults to off. When enabled,
the block writer reads each written batch back after flushing and compares
it byte for byte against the input. Connecting the native adapter and
this setting to Restore is pending. See [Device writes](DEVICE_WRITE.md).

## Global read retry and damage-tolerant imaging (I/O test build)

Settings → I/O contains **Retries** (0–255 additional attempts, default 1)
and **Continue on I/O error** (default off). The retry count applies to
device reads during imaging, copy, readback, partition inspection and recovery.
Surface Scan has no separate retry field: its existing per-sector retry step
and event log use the global count, with no second nested retry loop.

If Continue is enabled, Create Image (RAW, HDF or IFF DOLY, including split
output) and untransformed raw sector Copy request explicit approval. A failed
read batch is isolated down to individual sectors. Already read data is retained;
only a sector still unreadable after retries is replaced with zeros. The operation
keeps the original byte offsets. It reports completion with read errors, a count
and a saveable log of the absolute LBA ranges replaced. A damaged raw clone is
not automatically renamed or mounted. Adjacent errors are coalesced in the log;
if memory is exhausted, the report explicitly indicates omitted events.

For raw Amiga devices, only explicit sector/header failures and current
SCSI MEDIUM ERROR sense (on the existing qualified direct READ(10) path)
are eligible for zero-fill. A successful but short device transfer, a DMA,
phase or parity error, hardware or deferred SCSI sense, generic driver status
without sense, and unrecognized failures are ambiguous: retry without
zero-fill, then stop if the same request fails. An unavailable target,
media change or reset, invalid command/address, memory failure and other
definitive fatal failures stop immediately. Surface Scan retries ambiguous
requests without marking sectors unreadable; persistent ambiguity aborts its
scan. Some physical SCSI drivers expose only generic status for damaged media;
these now stop rather than invent data without evidence of a sector failure.

The retry limit applies to reads, including verification reads, not blind
replay of writes or flushes with uncertain results. Write failures, media
changes, unsupported commands, failed source guards and invalid extents remain
fatal. Filesystem metadata inspection/repair, Smart Copy, resize, guarded Apple
whole-disk validation and checkpoint revalidation remain strict. Continue is
not applied to resumed operations that require exact previous source data.
Do not use a damaged copy as a verified backup. Start with only 1–3 retries on a
failing drive; driver timeouts may make additional attempts very slow.

## Preferences file

The default is `ENVARC:dolly.prefs`. From Workbench, set the icon
tooltype `PREFS="path"` (relative paths resolve from the icon drawer).
From Shell, use `Dolly PREFS "path"` or `Dolly PREFS="path"`.
A missing file starts Dolly with built-in defaults. A malformed file
or an unsupported schema version displays a system requester and
ignores the entire file.

The file is an Amiga IFF `FORM PREF` with a six-byte `PRHD` chunk
and Dolly's `DOIO`, `DFNT` and `DLFT` chunks. The first byte of PRHD is the schema
version, currently 11. Version 10 preferences are accepted with default retry/continue settings;
saving writes version 11. Older releases do not load version 11. DOIO contains a 32-bit global flags field (bit 0 enables
the legacy-limit override, bit 1 enables write verification, bit 2 hides
the same-device speed warning, bit 3 is reserved for the retired Restore
compatibility setting, bit 4 allows source partitions outside driver capacity,
bit 5 preselects **Mount destination volumes** in Warning Review, bit 6 centers
Intuition requesters, bit 7 enables Continue, and bits 8–15 contain Retries), a 32-bit
record count, and up to 64 fixed records. Each record contains a
60-byte NUL-terminated driver name followed by five 32-bit fields:
unit, presence flags, Mask, BufMemType and MaxTransfer. IFF integers
are big-endian. DFNT stores a 64-byte NUL-terminated font name, followed by
32-bit height and style fields. An empty name and zero height select Screen Font.
Increment the PRHD version on every structural change.

## Test coverage

`tests/test_io_plan.c` checks the command choice around 4 GiB, alignment, transfer size and overflow. `tests/test_amiga_device_mock.c` exercises open/read/close and 64-bit capability selection with a **mocked Exec**, not a real OS. The [current test matrix](TEST_MATRIX.md) records native and host coverage.

A probe on FS-UAE A600 / Kickstart 2.05 selected the ROM path instead
of the UAE-IDE shortcut. The active resident passed qualification
and 12,096 sectors were read with no errors or retries. The host mock
also checks version 40 at 4 GiB and version 43 with and without
advertised NSD READ64.

## Important limitations

- Qualified reads across 4 GiB use NSD READ64 or the UAE-IDE SCSI READ(10) fallback. Legacy TD64 is pending.
- Real-device capacity and geometry, driver-specific MaxTransfer, DMA reachability, media changes and mounted-volume coordination require physical-controller testing.
- The read callback currently assumes the hardware can satisfy a complete aligned transfer to its bounce buffer. A device-specific failed or short transfer returns an error.
- A large `DollyPartitionMap` still needs heap/scratch-based lifetime management for tiny Amiga task stacks.
- A driver claiming NSD support may still be buggy. No destructive trial-and-error probes are allowed.

## References

- [Exec Device I/O](https://wiki.amigaos.net/wiki/Exec_Device_I/O)
- [NSD Command Specifications](https://wiki.amigaos.net/wiki/NSD_Command_Specifications)
- [TrackDisk64 Standard](https://wiki.amigaos.net/wiki/TrackDisk64_Standard)
- [Trackdisk Device](https://wiki.amigaos.net/wiki/Trackdisk_Device)

The above documents inform design only; they do not constitute hardware validation.

## DMA safety update (2026-11-17)

`MEMF_PUBLIC` alone is insufficient evidence of hardware DMA reachability. The adapter now fails closed unless the caller provides resolved DMA mask/alignment constraints, can optionally request `MEMF_24BITDMA` and rejects a bounce buffer outside the addressable aperture. This remains a **partial** safety check; it does not validate cache coherency, bus routing, controller quirks or active configuration. See [DMA safety](DMA_SAFETY.md) and [Issue #8](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/8).

A local reconstructed adapter/mock suite passed GCC, Clang and GCC ASan/UBSan, with short read and I/O-error injection. Native AmigaOS ABI and real device tests remain open.

### Enumerating disk drivers and units

The picker combines disk startup tuples from the locked AmigaDOS
device list with storage driver candidates from Exec. The Exec list
contains driver names, and AmigaOS has no generic list of their unit
numbers. For drivers with no DOS startup record, Dolly recognizes the
standard resident names and looks for storage-related names in the
loaded Exec list. A driver missing from the list can be entered by name in the **Device**
field.

When a driver is selected, Dolly attempts OpenDevice for units 0–9
and immediately closes successful opens. It merges those units with
AmigaDOS registrations and sorts the list by numeric ID. The same
rule applies to each driver and keeps disks without RDB discoverable.
Dolly does this outside the DOS list lock. No disk I/O commands are
issued by unit discovery. Query separately checks the selected unit
and reads capacity and partition metadata as appropriate. Query
prefers the last addressable LBA from SCSI READ CAPACITY(10) when it
returns a valid count and agrees with the sector size from
TD_GETGEOMETRY. The latter remains the fallback and supplies CHS when
available. RDB partition bounds are checked against the resulting
sector count. An out-of-bounds diagnostic reports the partition's
last LBA and the disk sector count. Partition selection and Sheep
Inventory show structurally valid entries even if some extend beyond
the driver's reported capacity. Affected rows are marked with ! and display the sector and byte
difference. Other in-range entries remain usable.
RDB backup and restore require a map within the reported capacity.

In Physical device and Partition mode, **Device** and **Unit** are
editable. **Device**, **SCSI name** and **Geometry** or **Partition**
share a left edge based on the current font metrics. In Physical
device mode, **Size** shares the **Geometry** row, leaving the full
value column available to **SCSI name**. The **Unit** field defaults
to 0 and accepts any unsigned 32-bit unit number.
Press Return to select it, or select **Query** directly. Partition
mode has an integer **Partition** field. The first entry in the RDB
PART chain is 1. After Query, selecting an item or entering its
number updates the partition choice. A zero or a number outside the
scanned list cannot be committed.

References: [AmigaOS Exec Device I/O](https://wiki.amigaos.net/wiki/Exec_Device_I/O),
[AmiPart device discovery](https://github.com/ChuckyGang/AmiPart/blob/main/src/devices.c),
and [WinUAE hardfile driver](https://github.com/tonioni/WinUAE/blob/master/hardfile.cpp).

Settings places the entry legend below the three I/O fields and above
the checkboxes. The recessed help panel describes the control under
the pointer. Save errors are also shown there.
The Settings window measures labels, help text and gadget rows using
the screen font to size its client area.

### ATA IDENTIFY

The physical and partition pickers, Information, and exported
Surface Scan logs report the ATA geometry and LBA sector count when
the driver returns a complete IDENTIFY DEVICE response through
SCSI ATA PASS-THROUGH(16). Query does not access IDE registers
directly. A driver without passthrough reports Unavailable. ATA
values are advisory and do not change the reported I/O bounds.


### Source partitions outside the reported range

Allow partitions outside range defaults to off and is stored in
dolly.prefs schema v5. When enabled, selecting an out-of-range source
requires a ten-second confirmation with both last LBAs and the size
of the gap. Destination writes remain bounded by reported capacity.

Fill gap with 0s preserves the full RDB length in Create Image. Dolly
only reads the prefix within reported capacity and synthesizes zeros
for the tail. Errors reading the prefix still abort image creation.
Surface Scan marks that tail unreadable without issuing reads.
Use as-is attempts reads over the full selected range using the usual
driver addressing and error handling. Dolly rechecks the partition
and reported capacity before opening the source. Operation Restore
pointers are unavailable for these reads until their format can
preserve the selected policy.


Copy preflight reports incomplete RDB I/O parameters separately for
the source and destination, with the driver and unit in each requester.
Dolly's transfer requesters render the source and destination roles in
bold, including in timed confirmations.
