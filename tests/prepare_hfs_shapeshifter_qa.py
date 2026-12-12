"""Build disposable RDB and exact host reference images for emulator QA."""
import hashlib
import pathlib
import struct
import subprocess
import sys


SECTOR = 512
CYLINDER = 32
DISK_CYLINDERS = 512
FIRST_CYLINDER = 16


def be32(buffer, offset, value):
    struct.pack_into(">I", buffer, offset, value)


def seal(block):
    be32(block, 4, 64)
    be32(block, 8, 0)
    be32(block, 8, -sum(struct.unpack_from(">64I", block)) & 0xFFFFFFFF)


def part(next_block, first, last, name):
    block = bytearray(SECTOR)
    block[:4] = b"PART"
    be32(block, 16, next_block)
    be32(block, 20, 2)  # NOMOUNT: no guest filesystem is assumed.
    block[36] = len(name)
    block[37:37 + len(name)] = name
    for offset, value in ((128, 17), (132, 128), (140, 1), (144, 1),
                          (148, CYLINDER), (152, 2), (164, first),
                          (168, last), (172, 30), (180, 0x1FE00),
                          (184, 0x7FFFFFFE), (192, 0x48465300)):
        be32(block, offset, value)
    seal(block)
    return block


def prepare(tool, source, output, size):
    assert size % CYLINDER == 0 and 0 < size <= 8192
    output.mkdir()
    flat = output / "source.hfv"
    flat.write_bytes(source.read_bytes())
    expected = output / "expected.hfv"
    subprocess.run([tool, "resize-hfs", str(flat), str(expected), str(size)], check=True)
    disk = bytearray(DISK_CYLINDERS * CYLINDER * SECTOR)
    rdb = bytearray(SECTOR)
    rdb[:4] = b"RDSK"
    for offset, value in ((16, SECTOR), (24, 0xFFFFFFFF), (28, 1),
                          (32, 0xFFFFFFFF), (36, 0xFFFFFFFF),
                          (64, DISK_CYLINDERS), (68, CYLINDER), (72, 1),
                          (128, 0), (132, 31), (136, 1),
                          (140, DISK_CYLINDERS - 1), (144, CYLINDER), (152, 2)):
        be32(rdb, offset, value)
    seal(rdb)
    disk[:SECTOR] = rdb
    edge = FIRST_CYLINDER + size // CYLINDER
    disk[SECTOR:2 * SECTOR] = part(2, FIRST_CYLINDER, edge - 1, b"HFSTEST")
    disk[2 * SECTOR:3 * SECTOR] = part(0xFFFFFFFF, edge, edge + 7, b"NEIGHBOR")
    start = FIRST_CYLINDER * CYLINDER * SECTOR
    end = edge * CYLINDER * SECTOR
    disk[start:start + 16] = b"DOLLY-QA-TARGET!"
    disk[end:end + 8 * CYLINDER * SECTOR] = b"\xa5" * (8 * CYLINDER * SECTOR)
    blank = output / "empty.hdf"
    blank.write_bytes(disk)
    disk[start:end] = expected.read_bytes()
    (output / "expected.hdf.sha256").write_text(hashlib.sha256(disk).hexdigest() + "\n",
                                               encoding="ascii")
    print(f"Disposable partition: LBA {start // SECTOR} through {end // SECTOR - 1}.")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        raise SystemExit("usage: prepare_hfs_shapeshifter_qa.py DOLLY_IMAGE FILEDISK NEW_DIR TARGET_SECTORS")
    prepare(sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), int(sys.argv[4]))
