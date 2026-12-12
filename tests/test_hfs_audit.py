"""Synthetic MDB/bitmap fixtures, not a check of B-tree or guest mountability."""
import pathlib
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
COUNT = 5000
SECTORS = COUNT + 8
ALT = (SECTORS - 2) * SECTOR
PRIMARY = 2 * SECTOR
# Five allocations, including one in the second bitmap sector.
USED = (0, 1, 16, 29, 4700)


def fixture():
    image = bytearray(SECTORS * SECTOR)
    mdb = bytearray(SECTOR)
    for offset, field in ((0, 0x4244), (10, 0x100), (14, 3), (18, COUNT),
                          (28, 6), (34, COUNT - len(USED)),
                          (134, 0), (136, 2), (150, 16), (152, 1)):
        struct.pack_into(">H", mdb, offset, field)
    for offset, field in ((20, SECTOR), (130, 1024), (146, 512)):
        struct.pack_into(">I", mdb, offset, field)
    image[PRIMARY:PRIMARY + SECTOR] = mdb
    image[ALT:ALT + SECTOR] = mdb
    for bit in USED:
        image[3 * SECTOR + bit // 8] |= 0x80 >> (bit % 8)
    # Bits past the end of the declared allocation area do not participate.
    image[3 * SECTOR + COUNT // 8] = 0xff
    return image


def run_cases(tool, folder):
    path = folder / "case.raw"

    def run(image, success, needle, args=(), named=None):
        path.write_bytes(image)
        command = [tool, "audit-hfs", str(path), *map(str, args)]
        if named is not None:
            command = [tool, "AUDITHFS", "FROM=" + str(path), *named]
        result = subprocess.run(command, capture_output=True)
        assert (result.returncode == 0) == success, (command, result)
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == image

    source = fixture()
    run(source, True, b"bitmap: 5 used, 4995 free")
    framed = b"P" * (19 * SECTOR) + source + b"S" * SECTOR
    run(framed, True, b"preliminary audit", (19, SECTORS),
        ["SECTORS=" + str(SECTORS), "START=19"])
    run(framed, False, b"Invalid HFS volume range", (19, SECTORS + 2))
    run(framed, False, b"Provide START and SECTORS together", named=["START=19"])

    def altered(offset, value):
        image = bytearray(source)
        struct.pack_into(">H", image, offset, value)
        return image

    run(altered(ALT + 34, 4000), True, b"No issues")
    run(altered(PRIMARY + 34, 4000), False, b"MDB free count differs")
    run(altered(PRIMARY + 10, 0), False, b"not marked cleanly unmounted")
    run(altered(ALT, 0), False, b"Alternate MDB is missing")
    run(altered(ALT + 18, COUNT - 1), False, b"MDB geometry differs")
    run(altered(PRIMARY, 0), False, b"Primary MDB is missing")
    run(altered(PRIMARY + 14, 6), False, b"Primary MDB is missing")
    run(altered(PRIMARY + 150, 1), False, b"overlapping inline metadata extents")
    run(altered(PRIMARY + 150, COUNT), False, b"overlapping inline metadata extents")
    image = bytearray(source)
    image[3 * SECTOR] &= ~0x40
    run(image, False, b"contains a block marked free")
    run(altered(PRIMARY + 124, 0x482b), False, b"Expected a flat HFS Standard")
    run(altered(PRIMARY, 0x482b), False, b"Expected a flat HFS Standard")
    run(altered(PRIMARY, 0x4858), False, b"Expected a flat HFS Standard")
    run(source[:-1], False, b"Invalid HFS volume range")
    run(source[:-SECTOR], False, b"Primary MDB is missing")


with tempfile.TemporaryDirectory() as work:
    run_cases(sys.argv[1], pathlib.Path(work))
