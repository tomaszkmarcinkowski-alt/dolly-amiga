# Dolly Alpha 13 I/O Test 13.3 — test artifact only

The complete MC68000 AmigaOS LHA is built from the immediately preceding source commit `7e6e1403ed8945dd2a79561afb4633abdd317256` (tree `ca34a8193e4bb838f23fd61a36e69da03162a1cf`). Download the LHA and its SHA-256 file. This branch is a test candidate, not a stable GitHub Release. No merge or release publication has occurred.

Qualification: 96/96 host CTest checks, all six MC68000 plugins and Dolly compiled, 12 compiled catalog payloads matched the previous package byte-for-byte, the original Amiga catalog-name byte encodings preserved, LHA internal CRC and manifest CRC32 passed, and all 36 files matched the extracted staging copy byte-for-byte. Existing approved tool icons and documentation included. Physical SCSI, native GUI and WinUAE execution of 13.3 are pending. See [release notes](../docs/RELEASE_ALPHA13_IO_TEST.md).
