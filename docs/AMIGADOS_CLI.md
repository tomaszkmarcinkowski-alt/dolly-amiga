# Dolly auxiliary commands: AmigaDOS-style arguments

Dolly's auxiliary commands accept case-insensitive keywords with no
leading dash. Use `KEY value` or `KEY=value`. Switches such as
`PLAN` or `FAST` take no value. Quote paths containing spaces.
Use `?` for the template, or `COMMAND ?` for one image operation.
On shells that expand question marks, quote the argument (for example
`'?'` in Bash). The tools print the template and return; they do not
prompt for another input line.

```text
dolly-rdb FROM "Disk copy.hdf" PLAN
dolly-rdb FROM=copy.hdf SURVEY FIRSTLBA=88 SECTORS 1
dolly-layout FROM=copy.hdf BLOCKSIZE=512
dolly-image SPLIT FROM "disk image.raw" TO "Dolly parts" PARTSECTORS=8192 FAST
dolly-image JOIN FROM "Dolly parts/disk image.dly" TO joined.raw SPARSE
dolly-dma-advice CODE DMA_ADDRESS_MASK LANGUAGE PL
dolly-physical-probe DRIVER scsi.device UNIT 0
dolly-plugin-probe LOAD
```

## Templates and compatibility

| Command | Template |
| --- | --- |
| `dolly-inspect` / `dolly-iff` | `FROM/A` |
| `dolly-layout` / `dolly-inventory` | `FROM/A,BLOCKSIZE/N` |
| `dolly-vet` | `FROM/A,HISTORY/S` (experimental, read-only host tool) |
| `dolly-rdb` | `FROM/A,OFFSET,BLOCKSIZE/N,SURVEY/S,PLAN/S,CHECK/S,HISTORY/S,FIRSTLBA/K,SECTORS/K` |
| `dolly-dma-advice` | `CODE/A,LANGUAGE` |
| `dolly-physical-probe` (Amiga) | `INSPECT/S,PROBE/K/N,DRIVER/K,UNIT/K/N` |
| `dolly-plugin-probe` (Amiga) | `LOAD/S` |
| `dolly-native-smoke` (developer) | `VERSION/S,SELFTEST/S,CHIPBUDGET/S` (choose one) |

`/A` is required; `/K` must be named; `/S` is a switch; `/N`
is numeric. Larger numeric quantities such as LBA, offsets and size
fields keep their existing validation and ranges, rather than being
limited to a native 32-bit ReadArgs integer. The shared parser uses
these conventions on the desktop and classic AmigaOS; it is not a
general implementation of the AmigaDOS ReadArgs API.

The desktop image tool prints its ten operation templates with
`dolly-image ?`: SPLIT, VERIFY, JOIN, EXPORTAPPLE, IMPORTAPPLE,
RESIZEFFS, RESIZEPFS, PREPARESFS, CHECKSFS and FINISHSFS. In RESIZEPFS
choose either TO or PREVIEW; in EXPORTAPPLE ENTRY and WHOLE are mutually
exclusive. RDB PLAN, SURVEY, CHECK and HISTORY are mutually exclusive. Physical probe
DRIVER requires UNIT; with no arguments the probe only enumerates
validated candidates without opening a device.

The old positional forms and options such as `--plan`, `--survey`,
`--fast`, `--sparse` and `--probe-driver` remain available. Use a
consistent syntax for each invocation. If a file is literally named
after a keyword (for example `FROM`), use `FROM=FROM` or qualify the
path. Existing operation checks, output safeguards and exit statuses
remain in place. The seven desktop tools do not become native Amiga
executables merely by accepting AmigaDOS-style arguments.

## Verification

The full host build runs the same image workflows with both command
syntaxes. The standalone desktop image build does too. Native MC68000
builds of DMA advice, physical probe, plugin probe and native smoke
printed their templates in Vamos; the named Polish DMA query worked,
and the physical probe rejected a driver without UNIT without opening
a device. This is not a WinUAE or physical-device qualification.

For the native conventions see
[AmigaOS input and output: ReadArgs](https://wiki.amigaos.net/wiki/Basic_Input_and_Output_Programming).
