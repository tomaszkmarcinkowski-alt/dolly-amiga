"""Build a disposable root-level file fixture from the Alpha 11 mixed OFS capture.

Usage: python3 tests/qualify_unformat_ofs_root.py BUILD MIXED_QUICK NEW_DIR
The independently constructed oracle is used only for result comparison.
"""
from pathlib import Path
import struct
import subprocess
import sys

SECTOR = 512


def word(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def put(data, offset, value):
    struct.pack_into(">I", data, offset, value & 0xFFFFFFFF)


def seal(data, sector, checksum):
    at = sector * SECTOR
    put(data, at + 4 * checksum, 0)
    put(data, at + 4 * checksum, -sum(struct.unpack_from(">128I", data, at)))


def bucket(name):
    value = len(name)
    for c in name:
        value = (value * 13 + c) & 2047
    return 6 + value % 72


def make_fixture(original):
    data = bytearray(original)
    assert len(data) == 516096 and data[512 * SECTOR:512 * SECTOR + 4] == b"DOS\x00"
    assert word(data, 579 * SECTOR + 125 * 4) == 66
    assert word(data, 578 * SECTOR + bucket(b"KEEP") * 4) == 67
    put(data, 579 * SECTOR + 125 * 4, 64)
    put(data, 578 * SECTOR + bucket(b"KEEP") * 4, 0)
    seal(data, 579, 5)
    seal(data, 578, 5)

    expected = bytearray(data)
    put(expected, 576 * SECTOR + bucket(b"KEEP") * 4, 67)
    seal(expected, 576, 5)
    for block in (67, 68, 69, 70):
        at = 577 * SECTOR + (1 + (block - 2) // 32) * 4
        put(expected, at, word(expected, at) & ~(1 << ((block - 2) % 32)))
    seal(expected, 577, 0)
    changed = [i for i in range(len(data) // SECTOR)
               if data[i * SECTOR:(i + 1) * SECTOR] != expected[i * SECTOR:(i + 1) * SECTOR]]
    assert changed == [576, 577]
    return data, expected


def main():
    build, archive, out = map(Path, sys.argv[1:])
    original = archive.read_bytes()
    quick, expected = make_fixture(original)
    out.mkdir()
    raw, oracle = out / "quick.hdf", out / "expected.hdf"
    raw.write_bytes(quick)
    oracle.write_bytes(expected)
    subprocess.run([build / "test-unformat-selective-txn", "--local-ofs-root-qa", raw, oracle], check=True)
    assert archive.read_bytes() == original and raw.read_bytes() == quick and oracle.read_bytes() == expected


if __name__ == "__main__":
    main()
