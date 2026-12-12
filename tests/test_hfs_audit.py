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


def tree_node(kind, height, records, forward=0, back=0):
    node = bytearray(SECTOR)
    struct.pack_into(">IIBBHH", node, 0, forward, back, kind, height, len(records), 0)
    offset = 14
    for i, record in enumerate(records):
        assert len(record) % 2 == 0
        struct.pack_into(">H", node, 510 - i * 2, offset)
        node[offset:offset + len(record)] = record
        offset += len(record)
    struct.pack_into(">H", node, 510 - len(records) * 2, offset)
    return node


def tree_header(depth, root, leaves, first, last, keys, total, free):
    header = bytearray(106)
    struct.pack_into(">H4I2H2I", header, 0, depth, root, leaves, first, last,
                     SECTOR, keys, total, free)
    return tree_node(1, 0, (header, bytes(128), bytes(256)))


def run_tree_cases(tool, folder):
    volume = fixture()
    extents = 6 * SECTOR
    cat = (6 + 16) * SECTOR
    leaves = (6 + 4700) * SECTOR
    volume[extents:extents + SECTOR] = tree_header(0, 0, 0, 0, 0, 7, 2, 1)
    volume[3 * SECTOR + 17 // 8] |= 0x80 >> (17 % 8)
    volume[3 * SECTOR + 4701 // 8] |= 0x80 >> (4701 % 8)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", volume, mdb + 34, COUNT - len(USED) - 2)
        struct.pack_into(">I4H", volume, mdb + 146, 4 * SECTOR, 16, 2, 4700, 2)
    volume[cat:cat + SECTOR] = tree_header(2, 1, 2, 2, 3, 37, 4, 0)
    index_records = tuple(bytes([37]) + bytes(37) + struct.pack(">I", child)
                          for child in (2, 3))
    volume[cat + SECTOR:cat + 2 * SECTOR] = tree_node(0, 2, index_records)
    record = (bytes([6]) + bytes(9),)
    volume[leaves:leaves + SECTOR] = tree_node(255, 1, record, forward=3)
    volume[leaves + SECTOR:leaves + 2 * SECTOR] = tree_node(255, 1, record, back=2)
    path = folder / "trees.raw"

    def run(img, success, needle, named=False):
        frame = bytes(11 * SECTOR) + img + bytes(SECTOR)
        path.write_bytes(frame)
        invoke = ["audit-hfs-trees", str(path), "11", str(SECTORS)]
        if named:
            invoke = ["AUDITHFSTREES", f"FROM={path}", "START=11", f"SECTORS={SECTORS}"]
        result = subprocess.run([tool, *invoke], capture_output=True)
        assert (result.returncode == 0) == success, result
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == frame

    run(volume, True, b"Catalog B-tree links and records: 2 leaf records")
    run(volume, True, b"Extents Overflow B-tree links and records: 0 leaf records", named=True)
    for offset, fmt, value in (
        (cat + 14 + 6, ">I", 3),  # leaf record count
        (cat + 14 + 2, ">I", 0),  # missing root
        (cat + SECTOR + 14 + 38, ">I", 1),  # child points back to parent
        (cat + SECTOR + 14 + 42 + 38, ">I", 2),  # repeated child
        (leaves + 508, ">H", 512),  # offset table overlapping data
        (leaves + SECTOR + 4, ">I", 0),  # incorrect backward link
        (leaves + SECTOR, ">I", 2),  # tail loops to the first leaf
        (leaves + 8, ">B", 0),  # index substituted for leaf
    ):
        changed = bytearray(volume)
        struct.pack_into(fmt, changed, offset, value)
        run(changed, False, b"Invalid Catalog B-tree structure")

    changed = bytearray(volume)
    struct.pack_into(">HH", changed, PRIMARY + 154, 0, 0)
    run(changed, False, b"Tree audit incomplete")
    changed = bytearray(volume)
    changed[extents + 9] = 2
    run(changed, False, b"Invalid Extents Overflow B-tree structure")


with tempfile.TemporaryDirectory() as work:
    run_cases(sys.argv[1], pathlib.Path(work))
    run_tree_cases(sys.argv[1], pathlib.Path(work))
