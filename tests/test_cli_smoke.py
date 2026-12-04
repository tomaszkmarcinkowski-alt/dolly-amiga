#!/usr/bin/env python3
"""Deterministic, synthetic, read-only CLI integration smoke tests."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

BLOCK = 512

def put_be32(buffer, offset, value):
    struct.pack_into('>I', buffer, offset, value & 0xFFFFFFFF)

def checksum(buffer, nlongs=64):
    put_be32(buffer, 4, nlongs)
    put_be32(buffer, 8, 0)
    total = sum(struct.unpack_from('>I', buffer, i * 4)[0] for i in range(nlongs))
    put_be32(buffer, 8, -total)

def image_file(path):
    mbr = bytearray(BLOCK)
    for slot, ptype, lba, count in [(0, 0x0c, 2048, 2048), (1, 0x76, 4096, 4096)]:
        entry = 446 + 16 * slot
        mbr[entry + 4] = ptype
        struct.pack_into('<II', mbr, entry + 8, lba, count)
    mbr[510:512] = b'\x55\xaa'
    rdb = bytearray(BLOCK)
    rdb[:4] = b'RDSK'
    put_be32(rdb, 16, BLOCK)
    put_be32(rdb, 28, 2)
    put_be32(rdb, 64, 100)
    put_be32(rdb, 68, 16)
    put_be32(rdb, 72, 4)
    checksum(rdb)
    part = bytearray(BLOCK)
    part[:4] = b'PART'
    put_be32(part, 16, 0xFFFFFFFF)
    part[36:40] = b'\x03DH0'
    put_be32(part, 128, 17)
    put_be32(part, 132, 128)
    put_be32(part, 140, 4)
    put_be32(part, 144, 1)  # de_SectorPerBlock
    put_be32(part, 148, 16)
    put_be32(part, 164, 2)
    put_be32(part, 168, 4)
    put_be32(part, 192, 0x444F5301)
    put_be32(part, 128 + 11 * 4, 30)  # de_NumBuffers
    put_be32(part, 128 + 12 * 4, 0)   # de_BufMemType
    put_be32(part, 128 + 14 * 4, 0x00FFFFFE)  # de_Mask
    put_be32(part, 128 + 15 * 4, 0xFFFFFFFB)  # de_BootPri = -5
    put_be32(part, 128 + 13 * 4, 0x7FFFFFFF)  # de_MaxTransfer
    checksum(part)
    with path.open('wb') as out:
        out.write(mbr)
        out.seek(4096 * BLOCK + BLOCK)
        out.write(rdb)
        out.write(part)
        out.truncate(8192 * BLOCK)

def main(layout, iff, inventory, inspect):
    with tempfile.TemporaryDirectory(prefix='dolly-cli-') as directory:
        disk = Path(directory) / 'sd.img'
        archive = Path(directory) / 'test.dly'
        image_file(disk)
        result = subprocess.run([layout, str(disk)], capture_output=True, text=True)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert 'type=76' in result.stdout and 'DH0' in result.stdout
        assert 'type=0C' in result.stdout and 'RDB block' in result.stdout
        assert 'MaxTransfer 0x7FFFFFFF' in result.stdout
        assert 'ABOVE_REFERENCE' in result.stdout
        result = subprocess.run([inventory, str(disk)], capture_output=True, text=True)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert 'Sheep Inventory' in result.stdout
        assert 'DH0' in result.stdout
        assert 'MaxTransfer' in result.stdout
        assert '0x444F5301' in result.stdout
        assert 'Memory address mask' in result.stdout
        assert '0x00FFFFFE' in result.stdout
        assert 'Initial DOS buffers' in result.stdout
        assert 'Boot priority' in result.stdout and '-5 priority' in result.stdout
        assert 'MBR partition type' in result.stdout
        assert 'RDB block size' in result.stdout
        assert 'MAXTRANSFER_ABOVE_REFERENCE' in result.stdout
        assert 'Suggested check:' in result.stdout
        assert 'Identify the controller and driver' in result.stdout
        for exe in (layout, inventory):
            previous = subprocess.run([exe, str(disk)], capture_output=True)
            named = subprocess.run([exe, "BLOCKSIZE=512", "fRoM", str(disk)], capture_output=True)
            assert named.returncode == previous.returncode == 0 and named.stdout == previous.stdout
        for exe in (layout, inventory, iff, inspect):
            help_run = subprocess.run([exe, "?"], capture_output=True)
            assert help_run.returncode == 0 and b"FROM/A" in help_run.stdout
            invalid = subprocess.run([exe, f"FROM={disk}", "FROM=elsewhere"], capture_output=True)
            assert invalid.returncode == 20 and b"more than once" in invalid.stderr




        anno = b'abc'
        archive.write_bytes(b'FORM' + struct.pack('>I', 16) + b'DOLY' +
                            b'ANNO' + struct.pack('>I', 3) + anno + b'\x00')
        result = subprocess.run([iff, str(archive)], capture_output=True, text=True)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert 'ANNO' in result.stdout and 'envelope valid' in result.stdout
        for exe in (iff, inspect):
            previous = subprocess.run([exe, str(archive)], capture_output=True)
            named = subprocess.run([exe, f"FROM={archive}"], capture_output=True)
            assert named.returncode == previous.returncode == 0 and named.stdout == previous.stdout

        archive.write_bytes(b'FORM' + struct.pack('>I', 16) + b'DOLY' +
                            b'ANNO' + struct.pack('>I', 65536) + anno + b'\x00')
        result = subprocess.run([iff, str(archive)], capture_output=True, text=True)
        assert result.returncode != 0 and 'IFF:' in result.stderr
    print('Synthetic layout, inventory and IFF CLI smoke tests passed')

if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit('Usage: test_cli_smoke.py DOLLY_LAYOUT DOLLY_IFF DOLLY_INVENTORY DOLLY_INSPECT')
    main(*sys.argv[1:])
