"""Exercise the actual CLI with a lost RDB and unrelated DosType signatures."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
TOOL = sys.argv[1]


def put(b, i, value):
    struct.pack_into(">I", b, 4*i, value)


def checked(block, field):
    put(block, field, 0)
    put(block, field, (-sum(struct.unpack(">128I", block))) & 0xFFFFFFFF)
    return block


def volume(root, variant, label, bitmap, ext=0):
    boot, header = bytearray(SECTOR), bytearray(SECTOR)
    put(boot, 0, 0x444F5300 + variant)
    put(boot, 2, root)
    for i, v in ((0, 2), (3, 72), (78, 0xFFFFFFFF), (104, ext), (127, 1)):
        put(header, i, v)
    for i, v in enumerate(bitmap[:25]):
        put(header, 79+i, v)
    header[432:433+len(label)] = bytes([len(label)]) + label
    out = {0: boot, root: checked(header, 5)}
    for index in bitmap:
        out[index] = bytes(SECTOR)  # all blocks marked allocated
    if ext:
        extra = bytearray(SECTOR)
        for i, index in enumerate(bitmap[25:]):
            put(extra, i, index)
        out[ext] = extra
    return out


def write_parts(path, total, parts):
    with path.open("wb") as file:
        file.truncate(total * SECTOR)
        for start, volume_blocks in parts:
            for index, value in volume_blocks.items():
                file.seek((start + index) * SECTOR)
                file.write(value)


def command(*args, expected):
    got = subprocess.run([TOOL, "--survey", *map(str, args)], capture_output=True, check=False)
    assert got.returncode == expected, (got.returncode, got.stdout, got.stderr)
    return got.stdout.decode("ascii")


def main():
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / "missing-rdb.hdf"
        first = volume(64, 0, b"OFS", [65])
        second = volume(80, 7, b"Long names", [81])
        bad_sum = volume(16, 5, b"Broken", [17])
        bad_sum[16][511] ^= 1
        fake = volume(8, 1, b"Decoy", [9])
        page = bytearray(fake[9])
        put(page, 1, 1 << (8-2))  # claim root is free, even with correct checksum
        fake[9] = checked(page, 0)
        no_root = bytearray(SECTOR)
        put(no_root, 0, 0x444F5303)
        write_parts(path, 512, [(12, {0: no_root}), (32, first), (200, second),
                                (370, bad_sum), (420, fake)])
        original = hashlib.sha256(path.read_bytes()).digest()
        out = command(path, expected=0)
        assert out.count("Candidate:") == 2, out
        assert 'start LBA=32 byte=16384 DOS/0 root=64 bitmap_pages=1 volume="OFS"' in out
        assert 'start LBA=200 byte=102400 DOS/7 root=80 bitmap_pages=1 volume="Long names"' in out
        assert "Length if root is central: 127..128 sectors (hint only)" in out
        assert "DosType hits=5 candidates=2 zero root pointers=1" in out
        assert "Scanned=1 DosType hits=1 candidates=1" in command(path, 200, 1, expected=0)
        assert "candidates=0" in command(path, 370, 140, expected=5)
        command(path, 512, 1, expected=20)
        command(path, 0, 0, expected=20)
        command(Path(work), 0, 1, expected=20)
        assert hashlib.sha256(path.read_bytes()).digest() == original

        # Survey one boot sector, while validating the bitmap extension
        # and root well outside the requested search window.
        path = Path(work) / "bitmap-extension.hdf"
        root = 51000
        good = volume(root, 1, b"Big", list(range(root+1, root+27)), root+27)
        write_parts(path, 102016, [(16, good)])
        out = command(path, 16, 1, expected=0)
        assert "bitmap_pages=26" in out and "Scanned=1" in out
        put(good[root+27], 127, root+27)
        write_parts(path, 102016, [(16, good)])
        assert "candidates=0" in command(path, 16, 1, expected=5)


if __name__ == "__main__":
    main()
