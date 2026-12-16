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
    run(changed, False, b"Missing, duplicate, invalid or unused file extent overflow record")
    changed = bytearray(volume)
    changed[extents + 9] = 2
    run(changed, False, b"Invalid Extents Overflow B-tree structure")


def run_owner_cases(tool, folder):
    volume = fixture()
    extents = 6 * SECTOR
    cat = (6 + 16) * SECTOR
    volume[extents:extents + SECTOR] = tree_header(0, 0, 0, 0, 0, 7, 2, 1)
    volume[cat:cat + SECTOR] = tree_header(1, 1, 1, 1, 1, 37, 2, 0)
    # Catalog file occupies block 16–17; two data runs and one resource block.
    volume[3 * SECTOR + 17 // 8] |= 0x80 >> (17 % 8)
    volume[3 * SECTOR + 30 // 8] |= 0x80 >> (30 % 8)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", volume, mdb + 34, COUNT - len(USED) - 2)
        struct.pack_into(">I", volume, mdb + 84, 1)
        struct.pack_into(">I2H", volume, mdb + 146, 2 * SECTOR, 16, 2)
    key = bytes([7, 0, 0, 0, 0, 2, 1, ord("A")])
    file = bytearray(102)
    file[0] = 2
    for at, val in ((20, 25), (26, 700), (30, 1024), (36, 12), (40, 512)):
        struct.pack_into(">I", file, at, val)
    struct.pack_into(">6H", file, 74, 29, 1, 4700, 1, 0, 0)
    struct.pack_into(">6H", file, 86, 30, 1, 0, 0, 0, 0)
    leaf = cat + SECTOR
    volume[leaf:leaf + SECTOR] = tree_node(255, 1, (key + file,))
    path = folder / "owners.raw"

    def run(img, success, needle):
        framed = bytes(4 * SECTOR) + img + bytes(3 * SECTOR)
        path.write_bytes(framed)
        out = subprocess.run([tool, "AUDITHFSOWNERS", f"FROM={path}",
                              "START=4", f"SECTORS={SECTORS}"], capture_output=True)
        assert (out.returncode == 0) == success, out
        assert needle in out.stdout + out.stderr, out
        assert path.read_bytes() == framed

    run(volume, True, b"2 data blocks, 1 resource blocks; 0 unclaimed, 0 claimed but free")
    input_file = folder / "hfs-repair-input.hfv"
    repaired = folder / "hfs-repaired.hfv"

    def run_repair(image, success=False, dest=repaired, named=False):
        input_file.write_bytes(image)
        args = (["REPAIRHFSFREECOUNT", f"FROM={input_file}", f"TO={dest}"] if named else
                ["repair-hfs-free-count", str(input_file), str(dest)])
        out = subprocess.run([tool, *args], capture_output=True)
        assert (out.returncode == 0) == success, out
        assert input_file.read_bytes() == image
        assert not list(folder.glob("*.dolly-*"))
        return out.stdout + out.stderr

    stale = bytearray(volume)
    struct.pack_into(">H", stale, PRIMARY + 34, 1234)
    struct.pack_into(">H", stale, ALT + 34, 88)
    # Only the defined counters may change; preserve even unrelated tail bytes.
    stale[ALT + 500] = 0xa5
    expected = bytearray(volume)
    expected[ALT + 500] = 0xa5
    assert b"1234 -> 4993" in run_repair(stale, success=True, named=True)
    assert repaired.read_bytes() == expected
    assert b"Existing files are protected" in run_repair(stale)
    assert repaired.read_bytes() == expected
    assert b"Existing files are protected" in run_repair(stale, dest=input_file)
    repaired.unlink()
    assert b"No incorrect HFS free-block count" in run_repair(volume)
    for offset, fmt, value in (
        (PRIMARY + 10, ">H", 0),  # dirty primary
        (ALT + 10, ">H", 0),  # alternate does not corroborate
        (ALT + 150, ">H", 20),  # layout conflict
        (ALT, ">H", 0),  # missing alternate
        (PRIMARY + 124, ">H", 0x482b),  # embedded HFS Plus
        (cat + 9, ">B", 2),  # damaged catalog B-tree
        (3 * SECTOR + 30 // 8, ">B", stale[3 * SECTOR + 30 // 8] & ~(0x80 >> (30 % 8))),
    ):
        ambiguous = bytearray(stale)
        struct.pack_into(fmt, ambiguous, offset, value)
        run_repair(ambiguous)
        assert not repaired.exists()
    alternate_only = bytearray(volume)
    struct.pack_into(">H", alternate_only, ALT + 34, 88)
    assert b"alternate 88 -> 4993" in run_repair(alternate_only, success=True)
    assert repaired.read_bytes() == volume
    repaired.unlink()
    primary_only = bytearray(volume)
    struct.pack_into(">H", primary_only, PRIMARY + 34, 1234)
    assert b"primary 1234 -> 4993" in run_repair(primary_only, success=True)
    assert repaired.read_bytes() == volume
    repaired.unlink()
    both_equal_stale = bytearray(primary_only)
    struct.pack_into(">H", both_equal_stale, ALT + 34, 1234)
    assert b"alternate 1234 -> 4993" in run_repair(both_equal_stale, success=True)
    assert repaired.read_bytes() == volume
    repaired.unlink()
    alternate_only[ALT + 2] ^= 1  # Same geometry but metadata elsewhere disagree.
    assert b"disagree outside the free-block count" in run_repair(alternate_only)
    assert not repaired.exists()

    def run_mdb_repair(image, success=False, dest=repaired, named=False):
        input_file.write_bytes(image)
        args = (["REPAIRHFSMDB", f"FROM={input_file}", f"TO={dest}"] if named else
                ["repair-hfs-mdb", str(input_file), str(dest)])
        out = subprocess.run([tool, *args], capture_output=True)
        assert (out.returncode == 0) == success, out
        assert input_file.read_bytes() == image
        assert not list(folder.glob("*.dolly-*"))
        return out.stdout + out.stderr

    signature_bad = bytearray(volume)
    signature_bad[PRIMARY:PRIMARY + 2] = b"\0\0"
    # Boot code and bytes beyond the defined MDB are not taken from the backup.
    signature_bad[80] = 0xfe
    signature_bad[PRIMARY + 500] = 0xa5
    signature_bad[ALT + 500] = 0x5a
    expected = signature_bad[:]
    expected[PRIMARY:PRIMARY + 2] = b"BD"
    run_repair(signature_bad)  # Legacy command must remain counter-only.
    assert not repaired.exists()
    assert b"primary MDB signature repair" in run_mdb_repair(signature_bad, True, named=True)
    assert repaired.read_bytes() == expected
    assert b"Existing files are protected" in run_mdb_repair(signature_bad)
    assert repaired.read_bytes() == expected
    assert b"Existing files are protected" in run_mdb_repair(signature_bad, dest=input_file)
    repaired.unlink()
    for changes in (
        [(PRIMARY + 2, b"\xf0")],  # Another defined MDB field differs.
        [(ALT, b"\0\0")],  # Missing backup.
        [(PRIMARY, b"H+")],  # A recognized Extended signature is never replaced.
        [(PRIMARY + 124, b"H+"), (ALT + 124, b"H+")],  # Embedded Extended.
        [(PRIMARY + 10, b"\0\0"), (ALT + 10, b"\0\0")],  # Dirty MDBs.
        [(PRIMARY + 34, b"\0\x58"), (ALT + 34, b"\0\x58")],  # Compound damage.
        [(cat + 9, b"\2")],  # Broken catalog.
        [(SECTOR, b"PM")],  # Apple Partition Map, even if it is damaged.
        [(0, b"ER")],  # Macintosh driver descriptor.
    ):
        ambiguous = bytearray(signature_bad)
        for offset, patch in changes:
            ambiguous[offset:offset + len(patch)] = patch
        run_mdb_repair(ambiguous)
        assert not repaired.exists()
    run_mdb_repair(signature_bad + bytes(SECTOR))  # Not the exact flat span.
    assert not repaired.exists()

    def entry_key(parent, name=b""):
        k = bytes([6 + len(name), 0]) + struct.pack(">I", parent) + bytes([len(name)]) + name
        return k + bytes(len(k) % 2)

    def directory(parent, name, ident, children):
        d = bytearray(70)
        d[0] = 1
        struct.pack_into(">HI", d, 4, children, ident)
        return entry_key(parent, name) + d

    def thread(ident, parent, name, typ=3):
        t = bytearray(46)
        t[0] = typ
        struct.pack_into(">I", t, 10, parent)
        t[14] = len(name)
        t[15:15 + len(name)] = name
        return entry_key(ident) + t

    intact = volume[:]
    volname = b"Classic"
    foldername = b"System Folder"
    items = (directory(1, volname, 2, 2), thread(2, 1, volname), key + file,
             directory(2, foldername, 20, 0), thread(20, 2, foldername))
    intact[cat:cat + SECTOR] = tree_header(1, 1, len(items), 1, 1, 37, 2, 0)
    intact[leaf:leaf + SECTOR] = tree_node(255, 1, items)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", intact, mdb + 12, 1)
        struct.pack_into(">I", intact, mdb + 30, 26)
        intact[mdb + 36:mdb + 37 + len(volname)] = bytes([len(volname)]) + volname
        struct.pack_into(">HIII", intact, mdb + 82, 1, 1, 1, 20)
    intact[PRIMARY + 500] = 0xa5
    intact[ALT + 500] = 0x5a
    intact[80] = 0xfe
    def graph_case(img, success, needle, order=False):
        framed = bytes(4 * SECTOR) + img + bytes(3 * SECTOR)
        path.write_bytes(framed)
        method="AUDITHFSCATALOGORDER" if order else "AUDITHFSCATALOGGRAPH"
        out = subprocess.run([tool, method, f"FROM={path}",
                              "START=4", f"SECTORS={SECTORS}"], capture_output=True)
        assert (out.returncode == 0) == success, out
        assert needle in out.stdout + out.stderr, out
        assert path.read_bytes() == framed

    graph_case(intact, True, b"catalog relationships verified")

    def graph_variant(records):
        variant = intact[:]
        variant[cat:cat + SECTOR] = tree_header(1, 1, len(records), 1, 1, 37, 2, 0)
        variant[leaf:leaf + SECTOR] = tree_node(255, 1, records)
        return variant

    graph_case(graph_variant(items[1:]), False, b"root directory")
    graph_case(graph_variant(items[:3]+(directory(2, foldername, 25, 0),thread(25,2,foldername))),
               False, b"Duplicate HFS catalog node ID")
    graph_case(graph_variant(items[:2]+(entry_key(66,b"A")+file,)+items[3:]),
               False, b"parent is missing")
    graph_case(graph_variant(items[:2]+(entry_key(25,b"A")+file,)+items[3:]),
               False, b"parent is missing")
    graph_case(graph_variant(items[:-1]), False, b"catalog thread")
    graph_case(graph_variant(items[:-1]+(thread(20,2,b"Wrong"),)),
               False, b"catalog thread")
    graph_case(graph_variant(items+(thread(42,2,b"Orphan"),)),
               False, b"catalog thread")
    root_records=items[:2]
    graph_case(graph_variant(root_records+(directory(21,b"P",20,1),thread(20,21,b"P"),
                                         directory(20,b"Q",21,1),thread(21,20,b"Q"))),
               False, b"Cycle in the HFS directory hierarchy")
    graph_case(graph_variant((directory(1,volname,2,1),)+items[1:]),
               False,b"CNID 2: HFS directory item count")
    graph_case(graph_variant(items[:3]+(directory(2,foldername,20,1),items[4])),
               False,b"CNID 20: HFS directory item count")
    file_thread=thread(25,2,b"A",4)
    flagged=file[:]
    flagged[2]|=2
    flagged_items=items[:2]+(key+flagged,)+items[3:]
    graph_case(graph_variant(flagged_items+(file_thread,)),True,b"catalog relationships verified")
    graph_case(graph_variant(flagged_items),False,b"catalog thread")
    graph_case(graph_variant(items+(file_thread,)),False,b"catalog thread")

    graph_case(intact,True,b"supported key order verified",order=True)
    by_name=graph_variant(items[:2]+(items[3],items[2],items[4]))
    graph_case(by_name,True,b"catalog relationships verified")
    graph_case(by_name,False,b"keys are duplicated or out of order",order=True)
    by_parent=graph_variant((items[1],items[0])+items[2:])
    graph_case(by_parent,False,b"keys are duplicated or out of order",order=True)
    dupe=graph_variant(items[:3]+(directory(2,b"a",20,0),thread(20,2,b"a")))
    graph_case(dupe,True,b"catalog relationships verified")
    graph_case(dupe,False,b"keys are duplicated or out of order",order=True)
    unqualified=graph_variant(items[:3]+(directory(2,b"\x8e",20,0),thread(20,2,b"\x8e")))
    graph_case(unqualified,True,b"catalog relationships verified")
    graph_case(unqualified,False,b"outside the verified subset",order=True)
    # Both observed Classic collations sort '_' after ASCII letters,
    # unlike a lexicographical comparison of upper-case ASCII bytes.
    z_folder=directory(2,b"Z",20,0)
    underscore_file=entry_key(2,b"_")+file
    z_thread=thread(20,2,b"Z")
    graph_case(graph_variant(items[:2]+(z_folder,underscore_file,z_thread)),
               True,b"supported key order verified",order=True)
    graph_case(graph_variant(items[:2]+(underscore_file,z_folder,z_thread)),
               False,b"keys are duplicated or out of order",order=True)

    # The complete catalog and matching MDB pair can prove a missing
    # allocation bit, but may never be used to discard an orphan.
    bitmap = 3 * SECTOR
    lost_bit = intact[:]
    first_owned = next(bit for bit in range(8) if intact[bitmap] & (0x80 >> bit))
    lost_bit[bitmap] &= ~(0x80 >> first_owned)
    assert b"Verified HFS bitmap repair" in run_mdb_repair(lost_bit, True)
    assert repaired.read_bytes() == intact
    repaired.unlink()
    data_bit = intact[:]
    data_bit[bitmap + 30 // 8] &= ~(0x80 >> (30 % 8))  # Resource fork.
    assert b"Verified HFS bitmap repair" in run_mdb_repair(data_bit, True)
    assert repaired.read_bytes() == intact
    repaired.unlink()
    two_sectors = lost_bit[:]
    two_sectors[bitmap + 4700 // 8] &= ~(0x80 >> (4700 % 8))
    run_mdb_repair(two_sectors)
    assert not repaired.exists()
    orphan = lost_bit[:]
    orphan[bitmap + 1] |= 1
    run_mdb_repair(orphan)
    assert not repaired.exists()
    mismatch = lost_bit[:]
    mismatch[ALT + 34] ^= 1
    run_mdb_repair(mismatch)
    assert not repaired.exists()
    run_repair(lost_bit)
    assert not repaired.exists()

    # Two independent paths lead to each leaf: the root index and the
    # forward chain. A single corrupt reverse link is redundant.
    pair = intact[:]
    left = cat + 2 * SECTOR
    right = cat + 3 * SECTOR
    for new_block in (18, 19):
        pair[bitmap + new_block // 8] |= 0x80 >> (new_block % 8)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", pair, mdb + 34, COUNT - len(USED) - 4)
        struct.pack_into(">IHH", pair, mdb + 146, 4 * SECTOR, 16, 4)
    pair[cat:cat + SECTOR] = tree_header(2, 1, len(items), 2, 3, 37, 4, 0)
    pair[leaf:leaf + SECTOR] = tree_node(0, 2, (
        entry_key(1, volname) + struct.pack(">I", 2),
        entry_key(2, b"A") + struct.pack(">I", 3),
    ))
    pair[left:left + SECTOR] = tree_node(255, 1, items[:2], forward=3)
    pair[right:right + SECTOR] = tree_node(255, 1, items[2:], back=2)
    graph_case(pair,True,b"supported key order verified",order=True)
    index_conflict=pair[:]
    index_conflict[leaf+22]^=1
    graph_case(index_conflict,False,b"could not be fully checked",order=True)
    ext_header = 6 * SECTOR
    map_record = 248
    clean_map = pair[:]
    clean_map[ext_header + map_record] = 0x80  # Empty extents tree: header only.
    clean_map[cat + map_record] = 0xf0         # Header, root and both leaves.
    run_mdb_repair(clean_map)
    assert not repaired.exists()
    # Fix a key, not the child pointer, using verified leaves and maps.
    sep = clean_map[:]
    sep[leaf+22] ^= 1
    assert b"Verified HFS catalog index repair" in run_mdb_repair(sep, True)
    assert repaired.read_bytes() == clean_map
    if len(sys.argv)>2:
        subprocess.run([sys.argv[2],str(input_file),str(repaired),"index-copy"],check=True)
    repaired.unlink()
    run_repair(sep)
    assert not repaired.exists()
    # The overflow keys reserve verified bad blocks, without relying on
    # a fabricated or unresolved user-file owner. Both tree maps are exact.
    extent_expected = clean_map[:]
    for block in (2, 3, 50, 51, 53):
        extent_expected[bitmap+block//8] |= 0x80 >> (block%8)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", extent_expected, mdb+10, 0x300)
        struct.pack_into(">H", extent_expected, mdb+34, COUNT-len(USED)-4-5)
        struct.pack_into(">IHH", extent_expected, mdb+130, 4*SECTOR, 0, 4)
    ext_root, ext_left, ext_right = (ext_header+n*SECTOR for n in (1, 2, 3))
    extent_expected[ext_header:ext_root] = tree_header(2, 1, 2, 2, 3, 7, 4, 0)
    extent_expected[ext_header+map_record] = 0xf0
    reservation = (struct.pack(">BBIH6H", 7, 0, 5, 0, 50, 2, 0, 0, 0, 0),
                   struct.pack(">BBIH6H", 7, 0, 5, 2, 53, 1, 0, 0, 0, 0))
    extent_expected[ext_root:ext_left] = tree_node(0, 2, tuple(
        rec[:8]+struct.pack(">I", child) for child, rec in enumerate(reservation, 2)))
    extent_expected[ext_left:ext_right] = tree_node(255, 1, reservation[:1], forward=3)
    extent_expected[ext_right:ext_right+SECTOR] = tree_node(255, 1, reservation[1:], back=2)
    extent_stale = extent_expected[:]
    extent_stale[ext_root+21] ^= 1
    assert b"Verified HFS Extents Overflow index repair" in run_mdb_repair(extent_stale, True)
    assert repaired.read_bytes() == extent_expected
    if len(sys.argv)>2:
        subprocess.run([sys.argv[2],str(input_file),str(repaired),"extent-index-copy"],check=True)
    repaired.unlink()
    run_repair(extent_stale)
    assert not repaired.exists()
    for offset, flip in ((ext_root+33, 1),            # second separator
                         (ext_root+25, 1),            # repeated child pointer
                         (ext_header+map_record, 32), # free bit in node map
                         (leaf+22, 1),                # broken Catalog index too
                         (ext_right+21, 2),           # duplicated leaf key
                         (bitmap+53//8, 0x80>>(53%8)), # allocation contradicts ownership
                         (ALT+39, 1)):               # conflicting MDBs
        mixed = extent_stale[:]
        mixed[offset] ^= flip
        run_mdb_repair(mixed)
        assert not repaired.exists()
    # Independent fork size and exact allocated-node map must agree with
    # every unedited field before restoring one damaged structural count.
    for tree in (cat, ext_header):
        for field in (36, 40):
            recorded = struct.unpack_from(">I", extent_expected, tree+field)[0]
            for bad in (0xFFFFFFFF, 0x1234, 0 if recorded else 1):
                damaged = extent_expected[:]
                struct.pack_into(">I", damaged, tree+field, bad)
                assert b"Verified HFS B-tree structural header repair" in run_mdb_repair(damaged, True)
                assert repaired.read_bytes() == extent_expected
                if len(sys.argv)>2:
                    subprocess.run([sys.argv[2],str(input_file),str(repaired),"tree-header-copy"],check=True)
                repaired.unlink()
                mixed = damaged[:]
                mixed[tree+map_record] ^= 0x20
                run_mdb_repair(mixed)
                assert not repaired.exists()
    mixed = extent_expected[:]
    struct.pack_into(">I", mixed, cat+36, 0xFFFFFFFF)
    struct.pack_into(">I", mixed, ext_header+40, 0xFFFFFFFF)
    run_mdb_repair(mixed)
    assert not repaired.exists()
    # Count only records reached by independently agreeing index and
    # leaf chains; exhausted, lost or ambiguous trees are not reconstructed.
    for tree,old in ((cat, 0), (cat, 0xffffffff), (ext_header, 1)):
        miscount = extent_expected[:]
        struct.pack_into(">I", miscount, tree+20, old)
        assert b"Verified HFS B-tree leaf record count repair" in run_mdb_repair(miscount, True)
        assert repaired.read_bytes() == extent_expected
        if len(sys.argv)>2:
            subprocess.run([sys.argv[2],str(input_file),str(repaired),"leaf-count-copy"],check=True)
        repaired.unlink()
        run_repair(miscount)
        assert not repaired.exists()
    miscount = extent_expected[:]
    struct.pack_into(">I", miscount, cat+20, 1)
    for offset, flip in ((ext_header+23, 1),          # Two incorrect counts.
                         (ext_header+map_record, 32), # Missing node-map bit.
                         (ext_left+3, 1),             # Invalid next leaf.
                         (leaf+22, 1),                # Bad Catalog separator.
                         (ext_root+21, 1),            # Bad Extents separator.
                         (right+4+3, 1),              # Bad Catalog backlink.
                         (ALT+39, 1)):               # Conflicting MDBs.
        mixed = miscount[:]
        mixed[offset] ^= flip
        run_mdb_repair(mixed)
        assert not repaired.exists()
    # Ordered index and a complete forward/backward chain must prove one endpoint.
    for tree,field in ((cat,24),(cat,28),(ext_header,24),(ext_header,28)):
        for old in (0, 0xffffffff, 1):
            if struct.unpack_from(">I",extent_expected,tree+field)[0] == old:
                continue
            misplaced = extent_expected[:]
            struct.pack_into(">I", misplaced, tree+field, old)
            assert b"Verified HFS B-tree leaf anchor repair" in run_mdb_repair(misplaced, True)
            assert repaired.read_bytes() == extent_expected
            if len(sys.argv)>2:
                subprocess.run([sys.argv[2],str(input_file),str(repaired),"leaf-anchor-copy"],check=True)
            repaired.unlink()
            run_repair(misplaced)
            assert not repaired.exists()
    misplaced = extent_expected[:]
    struct.pack_into(">I", misplaced, cat+24, 0)
    for offset,flip in ((cat+31,1),                     # Two fields in one header.
                        (ext_header+31,1),              # One in each tree.
                        (cat+23,1),                     # Wrong record count.
                        (ext_left+3,1),                 # Broken forward chain.
                        (right+7,1),                    # Broken backward chain.
                        (ext_header+map_record,32),     # Contradictory node map.
                        (leaf+22,1),                    # Wrong catalog separator.
                        (ext_root+21,1),                # Wrong overflow separator.
                        (bitmap+53//8,0x80>>(53%8)),    # Inconsistent allocation.
                        (ALT+39,1)):                    # Conflicting MDBs.
        mixed = misplaced[:]
        mixed[offset] ^= flip
        run_mdb_repair(mixed)
        assert not repaired.exists()
    second_key = leaf+14+len(entry_key(1,volname))+4
    for offset, patch in (
        (second_key+7, b"W"),                            # Two wrong separators.
        (second_key+len(entry_key(2,b"A")), struct.pack(">I",2)),  # Repeated child.
        (cat+map_record, b"\xd0"),                        # Bad node map too.
        (right+4, struct.pack(">I",0)),                   # Broken leaf chain too.
        (ALT+37, bytes([clean_map[ALT+37]^1])),           # Conflicting MDBs.
        (leaf+20, b"\x00"),                               # Different semantic key size.
    ):
        mixed = sep[:]
        mixed[offset:offset+len(patch)] = patch
        run_mdb_repair(mixed)
        assert not repaired.exists()
    for at, mask in ((cat, 0x70), (ext_header, 0x80)):
        lost_nodes = clean_map[:]
        lost_nodes[at + map_record] &= ~mask
        assert b"Verified HFS B-tree node map repair" in run_mdb_repair(lost_nodes, True)
        assert repaired.read_bytes() == clean_map
        repaired.unlink()
    lost_nodes = clean_map[:]
    lost_nodes[cat + map_record] &= ~0x20
    for offset, patch in (
        (ext_header + map_record, bytes(1)),                  # A second affected tree.
        (cat + 40, struct.pack(">I", 1)),                      # Free-node count contradicts traversal.
        (cat, struct.pack(">I", 1)),                           # External map chain not proven.
        (leaf + 22, b"X"),                                    # Index separator no longer matches.
        (ext_header + map_record, bytes([0xc0])),             # Unreferenced extents node marked used.
        (ALT + 37, b"X"),                                     # No matching alternate MDB.
    ):
        ambiguous = lost_nodes[:]
        ambiguous[offset:offset + len(patch)] = patch
        run_mdb_repair(ambiguous)
        assert not repaired.exists()

    # Rebuild a thread strictly inside a leaf, with room and without
    # changing the index separator. The original directory is authoritative.
    empty_file=bytearray(102)
    empty_file[0]=2
    struct.pack_into(">I",empty_file,20,26)
    short_name=b"Folder"
    nested=entry_key(20,b"B")+empty_file
    subject=directory(2,short_name,20,1)
    intact_thread=thread(20,2,short_name)
    thread_expected=pair[:]
    thread_expected[6*SECTOR+248]=0x80
    thread_expected[cat+248]=0xf0
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">I",thread_expected,mdb+30,27)
        struct.pack_into(">I",thread_expected,mdb+84,2)
    struct.pack_into(">I",thread_expected,cat+20,6)
    thread_expected[right:right+SECTOR]=tree_node(255,1,(items[2],subject,intact_thread,nested),back=2)
    missing_thread=thread_expected[:]
    missing_thread[right:right+SECTOR]=tree_node(255,1,(items[2],subject,nested),back=2)
    struct.pack_into(">I",missing_thread,cat+20,5)
    assert b"Verified HFS directory thread reconstruction" in run_mdb_repair(missing_thread,True)
    assert repaired.read_bytes()==thread_expected
    if len(sys.argv)>2:
        subprocess.run([sys.argv[2],str(input_file),str(repaired),"thread-copy"],check=True)
    repaired.unlink()
    for change in ("unrelated_count","separator","alternate"):
        uncertain=missing_thread[:]
        if change=="unrelated_count":
            directory_rec=right+struct.unpack_from(">H",uncertain,right+508)[0]+len(entry_key(2,short_name))
            uncertain[directory_rec+5]^=1
        elif change=="separator":
            uncertain[leaf+22]^=1
        else:
            uncertain[ALT+37]^=1
        run_mdb_repair(uncertain)
        assert not repaired.exists()
    no_room=missing_thread[:]
    filler=bytearray(empty_file)
    struct.pack_into(">I",filler,20,27)
    no_room[right:right+SECTOR]=tree_node(255,1,(
        items[2],directory(2,short_name,20,2),nested,entry_key(20,b"C"*30)+filler),back=2)
    struct.pack_into(">I",no_room,cat+20,6)
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">I",no_room,mdb+30,28)
        struct.pack_into(">I",no_room,mdb+84,3)
    assert b"existing verified leaf" in run_mdb_repair(no_room)
    assert not repaired.exists()
    two_threads=missing_thread[:]
    two_threads[right:right+SECTOR]=tree_node(255,1,(
        items[2],subject,directory(20,b"B",26,0)),back=2)
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">II",two_threads,mdb+84,1,2)
    run_mdb_repair(two_threads)
    assert not repaired.exists()
    missing_tail=pair[:]
    missing_tail[6*SECTOR+248]=0x80
    missing_tail[cat+248]=0xf0
    missing_tail[right:right+SECTOR]=tree_node(255,1,items[2:-1],back=2)
    struct.pack_into(">I",missing_tail,cat+20,4)
    run_mdb_repair(missing_tail)
    assert not repaired.exists()

    # A normal Classic file has no thread. A saved file-ID reference
    # requires one; recover it without allocating a new ID or modifying the file.
    input_file.write_bytes(thread_expected)
    assert subprocess.run([tool,"audit-hfs-catalog-graph",str(input_file)],capture_output=True).returncode==0
    run_mdb_repair(thread_expected)
    assert not repaired.exists()
    file_thread_flagged=empty_file[:]
    file_thread_flagged[2]=0x03  # Keep both the lock flag and the existing file-ID flag.
    fd=entry_key(20,b"B")+file_thread_flagged
    reference=thread(26,20,b"B",4)
    file_thread_expected=thread_expected[:]
    file_thread_expected[right:right+SECTOR]=tree_node(255,1,(items[2],subject,intact_thread,fd,reference),back=2)
    struct.pack_into(">I",file_thread_expected,cat+20,7)
    missing_file_thread=thread_expected[:]
    missing_file_thread[right:right+SECTOR]=tree_node(255,1,(items[2],subject,intact_thread,fd),back=2)
    input_file.write_bytes(missing_file_thread)
    assert subprocess.run([tool,"audit-hfs-catalog-graph",str(input_file)],capture_output=True).returncode!=0
    assert b"Verified HFS file-ID reference reconstruction" in run_mdb_repair(missing_file_thread,True)
    assert repaired.read_bytes()==file_thread_expected
    if len(sys.argv)>2:
        subprocess.run([sys.argv[2],str(input_file),str(repaired),"file-thread-copy"],check=True)
    repaired.unlink()
    contradictory=thread_expected[:]
    for altered in ((items[2],subject,intact_thread,nested,reference),
                    (items[2],subject,intact_thread,fd,thread(26,2,b"B",4))):
        contradictory[right:right+SECTOR]=tree_node(255,1,altered,back=2)
        struct.pack_into(">I",contradictory,cat+20,7)
        run_mdb_repair(contradictory)
        assert not repaired.exists()
    twice=missing_file_thread[:]
    twice[right:right+SECTOR]=tree_node(255,1,(items[2],subject,fd),back=2)
    struct.pack_into(">I",twice,cat+20,5)
    run_mdb_repair(twice)
    assert not repaired.exists()
    for where,flip in ((cat+map_record,0x20),(leaf+22,1),(ALT+37,1)):
        inconsistent=missing_file_thread[:]
        inconsistent[where]^=flip
        run_mdb_repair(inconsistent)
        assert not repaired.exists()

    # Four noncontiguous catalog runs. The last leaf is reachable only
    # through a Catalog (CNID 4) data-fork record in Extents Overflow.
    fragmented=pair[:]
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">6H",fragmented,mdb+150,16,1,18,1,20,1)
    for old in (17,19):
        fragmented[bitmap+old//8] &= ~(0x80>>(old%8))
    for block in (20,22):
        fragmented[bitmap+block//8] |= 0x80>>(block%8)
    for logical,physical in ((1,18),(2,20),(3,22)):
        at=(6+physical)*SECTOR
        fragmented[at:at+SECTOR]=pair[cat+logical*SECTOR:cat+(logical+1)*SECTOR]
    overflow_hdr=6*SECTOR
    overflow_leaf=7*SECTOR
    fragmented[overflow_hdr:overflow_hdr+SECTOR]=tree_header(1,1,1,1,1,7,2,0)
    def catalog_extent(fork,start,block):
        return struct.pack(">BBIH6H",7,fork,4,start,block,1,0,0,0,0)
    fragmented[overflow_leaf:overflow_leaf+SECTOR]=tree_node(255,1,(catalog_extent(0,3,22),))
    run(fragmented,True,b"Matched 1 Extents Overflow records")
    graph_case(fragmented,True,b"catalog relationships verified")
    bad_link=fragmented[:]
    struct.pack_into(">I",bad_link,(6+22)*SECTOR+4,0xffffffff)
    assert b"Verified HFS B-tree leaf backlink repair" in run_mdb_repair(bad_link,True)
    assert repaired.read_bytes()==fragmented
    repaired.unlink()
    for fork,start,block in ((0,4,22),(255,3,22),(0,3,18),(0,3,0),(0,3,29)):
        bad=fragmented[:]
        bad[overflow_leaf:overflow_leaf+SECTOR]=tree_node(255,1,(catalog_extent(fork,start,block),))
        run(bad,False,b"Ownership audit incomplete")
    bad=fragmented[:]
    bad[overflow_hdr:overflow_hdr+SECTOR]=tree_header(1,1,2,1,1,7,2,0)
    bad[overflow_leaf:overflow_leaf+SECTOR]=tree_node(255,1,(catalog_extent(0,3,22),catalog_extent(0,4,24)))
    run(bad,False,b"Ownership audit incomplete")

    # HFS allocation sparing reserves blocks under CNID 5 without a
    # Catalog file. Keep the reservation even during other repairs.
    def spared_extent(logical,block,count):
        return struct.pack(">BBIH6H",7,0,5,logical,block,count,0,0,0,0)
    spared=fragmented[:]
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">H",spared,mdb+10,0x0300)
        free=struct.unpack_from(">H",spared,mdb+34)[0]
        struct.pack_into(">H",spared,mdb+34,free-3)
    for block in (50,51,53):
        spared[bitmap+block//8] |= 0x80>>(block%8)
    spared[overflow_hdr:overflow_hdr+SECTOR]=tree_header(1,1,3,1,1,7,2,0)
    spared[overflow_leaf:overflow_leaf+SECTOR]=tree_node(255,1,(
        catalog_extent(0,3,22),spared_extent(0,50,2),spared_extent(2,53,1)))
    run(spared,True,b"Matched 3 Extents Overflow records")
    stale_spared=spared[:]
    struct.pack_into(">H",stale_spared,PRIMARY+34,88)
    assert b"Verified HFS free-block repair" in run_mdb_repair(stale_spared,True)
    assert repaired.read_bytes()==spared
    repaired.unlink()
    for change in ("flag","bitmap","gap","collision"):
        uncertain=spared[:]
        if change=="flag":
            for mdb in (PRIMARY,ALT): struct.pack_into(">H",uncertain,mdb+10,0x0100)
        elif change=="bitmap":
            uncertain[bitmap+53//8] &= ~(0x80>>(53%8))
        else:
            logical,block=(3,53) if change=="gap" else (2,22)
            uncertain[overflow_leaf:overflow_leaf+SECTOR]=tree_node(255,1,(
                catalog_extent(0,3,22),spared_extent(0,50,2),spared_extent(logical,block,1)))
        run(uncertain,False,b"Ownership audit incomplete")
        run_mdb_repair(uncertain)
        assert not repaired.exists()

    # Sparse tree with a verified continuation map. Its root leaf and
    # continuation node lie beyond the header's 2,048-bit capacity.
    chain = intact[:]
    first_block,nodes = 100,2051
    chain_cat = (6+first_block)*SECTOR
    chain_leaf = chain_cat+2049*SECTOR
    map_node = chain_cat+2050*SECTOR
    for bit in (16,17):
        chain[bitmap+bit//8] &= ~(0x80>>(bit%8))
    for bit in range(first_block,first_block+nodes):
        chain[bitmap+bit//8] |= 0x80>>(bit%8)
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">H",chain,mdb+34,COUNT-len(USED)-nodes)
        struct.pack_into(">IHH",chain,mdb+146,nodes*SECTOR,first_block,nodes)
    chain[ext_header+map_record]=0x80
    chain[chain_cat:chain_cat+SECTOR]=tree_header(1,2049,len(items),2049,2049,37,nodes,nodes-3)
    struct.pack_into(">I",chain,chain_cat,2050)
    chain[chain_cat+map_record]=0x80
    chain[chain_leaf:chain_leaf+SECTOR]=tree_node(255,1,items)
    chain[map_node:map_node+SECTOR]=tree_node(2,0,(bytes(494),))
    chain[map_node+14]=0x60
    run_mdb_repair(chain)
    assert not repaired.exists()
    for padded in (False,True):
        for at,mask in ((map_node+14,0x20),(map_node+14,0x40),(chain_cat+map_record,0x80)):
            good = chain[:]
            if padded: struct.pack_into(">H",good,map_node+508,506)
            lost = good[:]
            lost[at] &= ~mask
            assert b"Verified HFS B-tree node map repair" in run_mdb_repair(lost,True)
            assert repaired.read_bytes()==good
            repaired.unlink()
    for off,fragment in (
        (chain_cat,bytes(4)),                           # Missing required continuation.
        (chain_cat,struct.pack(">I",2049)),              # Reaches an occupied leaf.
        (map_node,struct.pack(">I",2050)),               # Loop/extra map.
        (map_node+4,struct.pack(">I",2049)),             # Conflicting reverse link.
        (map_node+508,struct.pack(">H",504)),            # Unknown record span.
        (map_node+14,bytes([0xa0])),                     # Extra allocation + missing leaf.
        (chain_cat+40,struct.pack(">I",nodes-2)),        # Free count disagrees.
        (chain_cat+map_record,bytes(1)),                 # Two sectors need edits.
    ):
        bad = chain[:]
        bad[map_node+14] &= ~0x40
        bad[off:off+len(fragment)] = fragment
        run_mdb_repair(bad)
        assert not repaired.exists()

    # More than 6,000 nodes, with a second map node linked from the
    # first. Move the fixture's second data extent out of the expanded tree.
    count2,nodes2 = 7200,6004
    twice = chain + bytes((count2-COUNT)*SECTOR)
    alt2=(count2+6)*SECTOR
    twice[alt2:alt2+SECTOR]=chain[ALT:ALT+SECTOR]
    for mdb in (PRIMARY,alt2):
        struct.pack_into(">H",twice,mdb+18,count2)
        struct.pack_into(">H",twice,mdb+34,count2-len(USED)-nodes2)
        struct.pack_into(">IHH",twice,mdb+146,nodes2*SECTOR,first_block,nodes2)
    for bit in range(first_block+nodes,first_block+nodes2):
        twice[bitmap+bit//8] |= 0x80>>(bit%8)
    twice[bitmap+7000//8] |= 0x80>>(7000%8)
    file_record = chain_leaf+struct.unpack_from(">H",twice,chain_leaf+506)[0]+len(key)
    struct.pack_into(">H",twice,file_record+78,7000)
    struct.pack_into(">II",twice,chain_cat+36,nodes2,nodes2-4)
    map_node2=chain_cat+6002*SECTOR
    struct.pack_into(">I",twice,map_node,6002)
    twice[map_node2:map_node2+SECTOR]=tree_node(2,0,(bytes(492),),back=2050)
    twice[map_node2+14]=0x20
    damaged=twice[:]
    damaged[map_node2+14]=0
    assert b"Verified HFS B-tree node map repair" in run_mdb_repair(damaged,True)
    assert repaired.read_bytes()==twice
    repaired.unlink()
    struct.pack_into(">I",damaged,map_node2,2050)
    run_mdb_repair(damaged)
    assert not repaired.exists()

    valence_clean = intact[:]
    valence_clean[ext_header + map_record] = 0x80
    valence_clean[cat + map_record] = 0xc0
    root_count = leaf + 14 + len(entry_key(1,volname)) + 4
    folder_start = struct.unpack_from(">H", valence_clean, leaf + 510 - 6)[0]
    folder_count = leaf + folder_start + len(entry_key(2,foldername)) + 4
    for at in (root_count,folder_count):
        damaged = valence_clean[:]
        damaged[at+1] ^= 0x17
        assert b"Verified HFS directory item count repair" in run_mdb_repair(damaged, True)
        assert repaired.read_bytes() == valence_clean
        repaired.unlink()
    for change,mask in ((folder_count+1,1),(cat+map_record,0x80),(ALT+37,1)):
        ambiguous = valence_clean[:]
        ambiguous[root_count+1] ^= 0x17
        ambiguous[change] ^= mask
        run_mdb_repair(ambiguous)
        assert not repaired.exists()
    for name in (b"a",b"\x8e"): # Ambiguous sibling under ASCII fold, or unqualified script.
        records=(directory(1,volname,2,7),)+items[1:3]+(directory(2,name,20,0),thread(20,2,name))
        uncertain=graph_variant(records)
        uncertain[ext_header+map_record]=0x80
        uncertain[cat+map_record]=0xc0
        run_mdb_repair(uncertain)
        assert not repaired.exists()

    lost_back = pair[:]
    struct.pack_into(">I", lost_back, right + 4, 0xffffffff)
    assert b"Verified HFS B-tree leaf backlink repair" in run_mdb_repair(lost_back, True)
    assert repaired.read_bytes() == pair
    repaired.unlink()
    for at, corrupt in ((left, 0), (left, 0xffffffff), (right, 2)):
        lost_forward = pair[:]
        struct.pack_into(">I", lost_forward, at, corrupt)
        assert b"Verified HFS B-tree forward leaf link repair" in run_mdb_repair(lost_forward, True)
        assert repaired.read_bytes() == pair
        repaired.unlink()
    lost_forward = pair[:]
    struct.pack_into(">I", lost_forward, left, 1)
    for offset, patch in (
        (right, struct.pack(">I", 2)),                    # Two broken forward links.
        (right + 4, bytes(4)),                            # Conflicting reverse evidence.
        (cat + 24, struct.pack(">I", 1)),                 # Wrong first leaf in header.
        (cat + 28, struct.pack(">I", 2)),                 # Wrong last leaf in header.
        (leaf + 22, b"X"),                                # Altered separator key.
        (leaf + 28, struct.pack(">I", 1)),                # Index child no longer points to a leaf.
    ):
        ambiguous = lost_forward[:]
        ambiguous[offset:offset + len(patch)] = patch
        run_mdb_repair(ambiguous)
        assert not repaired.exists()
    for offset, patch in (
        (left + 4, struct.pack(">I", 3)),                  # Two damaged backlinks.
        (left, struct.pack(">I", 1)),                      # Forward/index disagreement.
        (cat + 20, struct.pack(">I", len(items) + 1)),      # Uncorroborated node count.
        (right + 10, struct.pack(">H", 2)),                 # Bad record table or leaf count.
        (bitmap + 30 // 8, bytes([pair[bitmap + 30 // 8] & ~(0x80 >> (30 % 8))])),
        (ALT + 37, b"X"),                                 # Alternate MDB differs.
    ):
        ambiguous = lost_back[:]
        ambiguous[offset:offset + len(patch)] = patch
        run_mdb_repair(ambiguous)
        assert not repaired.exists()

    missing = intact[:]
    missing[PRIMARY:PRIMARY + 162] = bytes(162)
    assert b"erased primary HFS MDB" in run_mdb_repair(missing, True)
    assert repaired.read_bytes() == intact
    repaired.unlink()
    for offset, patch in (
        (PRIMARY + 38, b"X"),  # Unexplained surviving metadata is not erased.
        (ALT + 37, b"X"),  # The backup uses a different volume name.
        (ALT + 12, b"\0\2"),  # Root file count does not match.
        (ALT + 34, b"\0\x58"),  # Stale free count.
        (ALT + 30, struct.pack(">I", 25)),  # Next ID already allocated to file.
        (ALT + 88, struct.pack(">I", 2)),  # Stale directory count.
        (ALT + 92, struct.pack(">I", 25)),  # Blessing points to a file.
        (leaf + 14 + len(items[0]) + len(entry_key(2)) + 15, b"X"),  # Root thread conflict.
        (3 * SECTOR, b"\0"),  # Allocation bitmap conflict.
    ):
        ambiguous = missing[:]
        ambiguous[offset:offset + len(patch)] = patch
        assert run_mdb_repair(ambiguous)
        assert not repaired.exists()

    # A backup can retain an older blessing even though the primary's
    # surviving selection is consistent with the very same catalog.
    newer = intact[:]
    switched = (directory(1, volname, 2, 3), *items[1:4],
                directory(2, b"Startup Two", 21, 0), items[4])
    newer[cat:cat + SECTOR] = tree_header(1, 1, len(switched), 1, 1, 37, 2, 0)
    newer[leaf:leaf + SECTOR] = tree_node(255, 1, switched)
    for mdb, blessed in ((PRIMARY, 21), (ALT, 20)):
        struct.pack_into(">HIII", newer, mdb + 82, 2, 1, 2, blessed)
    damaged = newer[:]
    damaged[PRIMARY:PRIMARY + 2] = bytes(2)
    assert b"Kept the primary System Folder choice" in run_mdb_repair(damaged, True)
    assert repaired.read_bytes() == newer
    repaired.unlink()
    for offset, patch in (
        (PRIMARY + 92, struct.pack(">I", 25)),  # Primary points to a file.
        (ALT + 92, struct.pack(">I", 22)),  # Alternate points to a missing folder.
        (PRIMARY + 92, bytes(4)),  # No positive primary selection to corroborate.
        (PRIMARY + 2, b"\xa5"),  # Conflict outside the blessing.
    ):
        ambiguous = damaged[:]
        ambiguous[offset:offset + len(patch)] = patch
        run_mdb_repair(ambiguous)
        assert not repaired.exists()
    # With all primary fields lost, only the alternate's older choice survives.
    lost = newer[:]
    lost[PRIMARY:PRIMARY + 162] = bytes(162)
    assert b"older System Folder choice" in run_mdb_repair(lost, True)
    expected = newer[:]
    expected[PRIMARY:PRIMARY + 162] = newer[ALT:ALT + 162]
    assert repaired.read_bytes() == expected
    repaired.unlink()

    # Repair the backup without touching the live primary or boot area.
    lost_alternate = newer[:]
    lost_alternate[ALT:ALT + 162] = bytes(162)
    run_repair(lost_alternate)  # Counter-only entry point stays unchanged.
    assert not repaired.exists()
    assert b"erased alternate HFS MDB" in run_mdb_repair(lost_alternate, True)
    expected = newer[:]
    expected[ALT:ALT + 162] = newer[PRIMARY:PRIMARY + 162]
    assert repaired.read_bytes() == expected
    assert b"Existing files are protected" in run_mdb_repair(lost_alternate)
    assert repaired.read_bytes() == expected
    repaired.unlink()
    alternate_signature = newer[:]
    alternate_signature[ALT:ALT + 2] = bytes(2)
    assert b"alternate MDB signature repair" in run_mdb_repair(alternate_signature, True)
    assert repaired.read_bytes() == newer  # The verified, older backup blessing survives.
    repaired.unlink()
    for payload, offset, patch in (
        (alternate_signature, ALT + 2, b"\xa5"),
        (alternate_signature, ALT, b"H+"),
        (alternate_signature, ALT + 92, struct.pack(">I", 25)),
        (lost_alternate, ALT + 38, b"X"),
        (lost_alternate, PRIMARY + 10, bytes(2)),  # Dirty primary.
        (lost_alternate, PRIMARY + 34, bytes(2)),  # Compound damage.
        (lost_alternate, PRIMARY + 37, b"X"),  # Root name conflict.
        (lost_alternate, 3 * SECTOR, bytes(1)),  # Bad bitmap.
    ):
        bad = payload[:]
        bad[offset:offset+len(patch)] = patch
        run_mdb_repair(bad)
        assert not repaired.exists()
    run_mdb_repair(lost_alternate + bytes(SECTOR))
    assert not repaired.exists()

    record = leaf + 14 + len(key)
    changed = bytearray(volume)
    struct.pack_into(">H", changed, record + 86, 29)
    run(changed, False, b"Multiple forks or metadata extents claim")
    struct.pack_into(">H", changed, record + 86, 0)
    run(changed, False, b"Multiple forks or metadata extents claim")

    changed = bytearray(volume)
    changed[3 * SECTOR + 30 // 8] &= ~(0x80 >> (30 % 8))
    # Swap bits without changing free count: the ownership audit still detects both errors.
    changed[3 * SECTOR + 31 // 8] |= 0x80 >> (31 % 8)
    run(changed, False, b"1 unclaimed, 1 claimed but free")

    changed = bytearray(volume)
    struct.pack_into(">I", changed, record + 36, 513)
    run(changed, False, b"Invalid Catalog record or file count")
    changed = bytearray(volume)
    struct.pack_into(">H", changed, record + 86, COUNT)
    run(changed, False, b"Invalid Catalog record or file count")

    changed = bytearray(volume)
    struct.pack_into(">I", changed, record + 30, 1536)
    run(changed, False, b"Ownership audit incomplete")
    changed = bytearray(volume)
    struct.pack_into(">I", changed, PRIMARY + 84, 2)
    run(changed, False, b"Invalid Catalog record or file count")

    changed = bytearray(volume)
    changed[extents:extents + SECTOR] = tree_header(1, 1, 1, 1, 1, 7, 2, 0)
    overflow_record = bytes([7]) + bytes(7) + bytes(12)
    changed[extents + SECTOR:extents + SECTOR * 2] = tree_node(255, 1, (overflow_record,))
    run(changed, False, b"Ownership audit incomplete")


def run_overflow_cases(tool, folder):
    volume = fixture()
    extents = 6 * SECTOR
    cat = (6 + 16) * SECTOR
    data = (25, 29, 100, 103, 105, 107, 4700)
    resource = (37, 39, 43, 45)
    allocated = set(data + resource + (0, 1, 16, 17))
    volume[3 * SECTOR:5 * SECTOR] = bytes(2 * SECTOR)
    for block in allocated:
        volume[3 * SECTOR + block // 8] |= 0x80 >> (block % 8)
    for mdb in (PRIMARY, ALT):
        struct.pack_into(">H", volume, mdb + 34, COUNT - len(allocated))
        struct.pack_into(">I", volume, mdb + 84, 1)
        struct.pack_into(">I2H", volume, mdb + 146, 2 * SECTOR, 16, 2)

    def extents_record(blocks):
        return b"".join(struct.pack(">HH", block, 1) for block in blocks).ljust(12, b"\0")

    key = bytes([7, 0, 0, 0, 0, 2, 1, ord("A")])
    file = bytearray(102)
    file[0] = 2
    for at, val in ((20, 25), (26, 3300), (30, 7 * SECTOR), (36, 1600), (40, 4 * SECTOR)):
        struct.pack_into(">I", file, at, val)
    file[74:86] = extents_record(data[:3])
    file[86:98] = extents_record(resource[:3])
    volume[cat:cat + SECTOR] = tree_header(1, 1, 1, 1, 1, 37, 2, 0)
    volume[cat + SECTOR:cat + 2 * SECTOR] = tree_node(255, 1, (key + file,))

    def overflow(fork, owner, logical, blocks):
        return struct.pack(">BBIH", 7, fork, owner, logical) + extents_record(blocks)

    entries = [overflow(0, 25, 3, data[3:6]), overflow(0, 25, 6, data[6:]),
               overflow(255, 25, 3, resource[3:])]

    path = folder / "overflow.hfv"

    def run(records, success, needle):
        image = bytearray(volume)
        image[extents:extents + SECTOR] = tree_header(1, 1, len(records), 1, 1, 7, 2, 0)
        image[extents + SECTOR:extents + 2 * SECTOR] = tree_node(255, 1, records)
        path.write_bytes(image)
        result = subprocess.run([tool, "audit-hfs-owners", str(path)], capture_output=True)
        assert (result.returncode == 0) == success, result
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == image

    run(entries, True, b"7 data blocks, 4 resource blocks; 0 unclaimed, 0 claimed but free")
    run(entries, True, b"Matched 3 Extents Overflow records")
    good = path.read_bytes()

    def audit_index(image, wanted, span=False):
        if span:
            image=bytes(SECTOR)+image+bytes(SECTOR)
        path.write_bytes(image)
        args=["AUDITHFSEXTENTINDEX","FROM="+str(path),"START=1","SECTORS="+str(SECTORS)] if span else [
              "audit-hfs-extent-index",str(path)]
        result=subprocess.run([tool,*args],capture_output=True)
        assert wanted in result.stdout+result.stderr, result
        assert (result.returncode==0)==(wanted==b"index and key order verified"), result
        assert path.read_bytes()==image

    passed=b"index and key order verified"
    invalid=b"index or key order is invalid"
    incomplete=b"index check incomplete"
    audit_index(good,passed,True)
    reverse=bytearray(good)
    reverse[extents+SECTOR:extents+2*SECTOR]=tree_node(255,1,entries[::-1])
    audit_index(reverse,invalid)
    split=bytearray(good)
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">IHH",split,mdb+130,4*SECTOR,0,4)
        struct.pack_into(">H",split,mdb+34,COUNT-len(allocated)-2)
    split[3*SECTOR]|=0x30
    split[extents:extents+SECTOR]=tree_header(2,1,3,2,3,7,4,0)
    root,left,right=(extents+i*SECTOR for i in (1,2,3))
    split[root:root+SECTOR]=tree_node(0,2,(entries[0][:8]+struct.pack(">I",2),
                                         entries[2][:8]+struct.pack(">I",3)))
    split[left:left+SECTOR]=tree_node(255,1,entries[:2],forward=3)
    split[right:right+SECTOR]=tree_node(255,1,entries[2:],back=2)
    audit_index(split,passed)
    stale=split[:]
    stale[root+14+7]^=1
    audit_index(stale,invalid)
    if len(sys.argv)>2:
        expected_path=folder/"extent-index-expected.hfv"
        expected_path.write_bytes(split)
        subprocess.run([sys.argv[2],str(path),str(expected_path),"extent-index-candidate"],check=True)
    order_across_leaf=split[:]
    order_across_leaf[root:root+SECTOR]=tree_node(0,2,(entries[1][:8]+struct.pack(">I",2),
                                         entries[0][:8]+struct.pack(">I",3)))
    order_across_leaf[left:left+SECTOR]=tree_node(255,1,entries[1:],forward=3)
    order_across_leaf[right:right+SECTOR]=tree_node(255,1,entries[:1],back=2)
    audit_index(order_across_leaf,invalid)
    unsupported=split[:]
    for mdb in (PRIMARY,ALT):
        struct.pack_into(">H",unsupported,mdb+136,3)
    audit_index(unsupported,incomplete)

    def plan(img, target, success, needle, span=False):
        if span:
            img = bytes(11 * SECTOR) + img + bytes(SECTOR)
        path.write_bytes(img)
        argv = [tool, "plan-hfs-resize", str(path), str(target)]
        if span:
            argv = [tool, "PLANHFSRESIZE", "FROM=" + str(path), "START=11",
                    "SOURCESECTORS=" + str(SECTORS), "TARGETSECTORS=" + str(target)]
        result = subprocess.run(argv, capture_output=True)
        assert (result.returncode == 0) == success, result
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == img

    plan(good, 4709, True, b"minimum 4709 sectors, maximum 12296 sectors", span=True)
    plan(good, 4709, True, b"5000 -> 4701 allocation blocks, 4686 projected free; alternate MDB at guest sector 4707")
    plan(good, 4708, False, b"would require moving allocated blocks")
    plan(good, 7000, True, b"5000 -> 6992 allocation blocks")
    plan(good, 12296, True, b"5000 -> 12288 allocation blocks")
    plan(good, 12297, False, b"exceeds the existing bitmap area")
    plan(good, 4194304, False, b"smaller than 2 GiB")
    plan(good, 4, False, b"Invalid HFS destination size")
    bad = bytearray(good)
    # Reject a source even if the damaged bitmap's aggregate free count still matches.
    bad[3 * SECTOR + 45 // 8] &= ~(0x80 >> (45 % 8))
    bad[3 * SECTOR + 46 // 8] |= 0x80 >> (46 % 8)
    plan(bad, 4709, False, b"Source not verified for a resize preview")
    padded = good[:ALT] + bytes(8000 * SECTOR) + good[ALT:]
    plan(padded, SECTORS+8000, True, b"5000 -> 5000 allocation blocks")
    plan(padded, SECTORS+8001, False, b"exceeds the existing bitmap area")
    resized = folder / "resized.hfv"

    def write_resize(img, target, success, needle, span=False, output=None):
        if span:
            img = bytes(11 * SECTOR) + img + bytes(SECTOR)
        path.write_bytes(img)
        out = resized if output is None else output
        command = [tool, "resize-hfs", str(path), str(out), str(target)]
        if span:
            command = [tool, "RESIZEHFS", "FROM=" + str(path), "TO=" + str(out),
                       "START=11", "SOURCESECTORS=" + str(SECTORS),
                       "TARGETSECTORS=" + str(target)]
        result = subprocess.run(command, capture_output=True)
        assert (result.returncode == 0) == success, result
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == img
        assert not list(folder.glob("*.dolly-*"))

    # Relocate one data extent owned by the Extents Overflow tree.
    movable = bytearray(good)
    payload = bytes((n * 17 + 11) % 256 for n in range(SECTOR))
    old_payload = (6 + 4700) * SECTOR
    movable[old_payload:old_payload + SECTOR] = payload
    write_resize(movable, 4708, True, b"Verified new HFS image", span=True)
    actual = resized.read_bytes()
    record_offset = extents + SECTOR + 14 + len(entries[0])
    moved_block, count = struct.unpack_from(">HH", actual, record_offset + 8)
    assert moved_block < 4700 and moved_block not in allocated and count == 1
    assert actual[(6 + moved_block)*SECTOR:(7 + moved_block)*SECTOR] == payload
    assert actual[3*SECTOR + moved_block//8] & (0x80 >> (moved_block % 8))
    assert actual[PRIMARY:PRIMARY + SECTOR] == actual[-2*SECTOR:-SECTOR]
    resized.unlink()

    # Copy both forks' first runs, including the redundant legacy start fields.
    movable = bytearray(good)
    file_record = cat + SECTOR + 14 + len(key)
    for old, new, at, legacy, octet in ((25, 4800, 74, 24, b"D"), (37, 4801, 86, 34, b"R")):
        movable[3*SECTOR + old//8] &= ~(0x80 >> (old % 8))
        movable[3*SECTOR + new//8] |= 0x80 >> (new % 8)
        struct.pack_into(">H", movable, file_record + at, new)
        struct.pack_into(">H", movable, file_record + legacy, new)
        movable[(6 + new)*SECTOR:(7 + new)*SECTOR] = octet * SECTOR
    write_resize(movable, 120, True, b"Verified new HFS image")
    actual = resized.read_bytes()
    for at, legacy, octet in ((74, 24, b"D"), (86, 34, b"R")):
        moved_block, = struct.unpack_from(">H", actual, file_record + at)
        assert moved_block == struct.unpack_from(">H", actual, file_record + legacy)[0]
        assert moved_block < 112
        assert actual[(6 + moved_block)*SECTOR:(7 + moved_block)*SECTOR] == octet * SECTOR
    resized.unlink()
    # Move both metadata trees as well, including the overflow descriptor
    # pointing to the displaced user allocation. All node references must be
    # patched at their new physical addresses, not the old leaf addresses.
    movable = bytearray(good)
    for old, new, length, mdb_field in ((0, 3900, 2, 134), (16, 4400, 2, 150)):
        source_at, disk_at = (6 + old)*SECTOR, (6 + new)*SECTOR
        movable[disk_at:disk_at + length*SECTOR] = movable[source_at:source_at + length*SECTOR]
        for x in range(length):
            movable[3*SECTOR + (old+x)//8] &= ~(0x80 >> ((old+x) % 8))
            movable[3*SECTOR + (new+x)//8] |= 0x80 >> ((new+x) % 8)
        for mdb in (PRIMARY, ALT):
            struct.pack_into(">H", movable, mdb + mdb_field, new)
    movable[old_payload:old_payload + SECTOR] = payload
    write_resize(movable, 120, True, b"Verified new HFS image")
    actual = resized.read_bytes()
    tree_block, catalog_block = (struct.unpack_from(">H", actual, PRIMARY + field)[0]
                                 for field in (134, 150))
    assert tree_block + 2 <= 112 and catalog_block + 2 <= 112
    overflow_at = (7 + tree_block)*SECTOR + 14 + len(entries[0])
    moved_block, = struct.unpack_from(">H", actual, overflow_at + 8)
    assert actual[(6 + moved_block)*SECTOR:(7 + moved_block)*SECTOR] == payload
    assert actual[(6 + catalog_block)*SECTOR:(8 + catalog_block)*SECTOR] == good[cat:cat+2*SECTOR]
    assert actual[PRIMARY:PRIMARY + SECTOR] == actual[-2*SECTOR:-SECTOR]
    resized.unlink()
    write_resize(good, 22, False, b"cannot hold all allocated")
    assert not resized.exists()
    write_resize(bad, 4709, False, b"unverified HFS source")
    assert not resized.exists()
    write_resize(good, 4709, True, b"Verified new HFS image", span=True)
    actual = resized.read_bytes()
    assert len(actual) == 4709 * SECTOR
    assert actual[:2 * SECTOR] == good[:2 * SECTOR]
    assert actual[6 * SECTOR:-2 * SECTOR] == good[6 * SECTOR:4707 * SECTOR]
    assert actual[PRIMARY:PRIMARY + SECTOR] == actual[-2 * SECTOR:-SECTOR]
    assert struct.unpack_from(">H", actual, PRIMARY + 18)[0] == 4701
    assert struct.unpack_from(">H", actual, PRIMARY + 34)[0] == 4686

    write_resize(good, 7000, False, b"Existing files are protected")
    assert resized.read_bytes() == actual
    write_resize(good, 7000, False, b"Existing files are protected", output=path)
    resized.unlink()
    write_resize(good, 7000, True, b"Verified new HFS image")
    grown = resized.read_bytes()
    assert len(grown) == 7000 * SECTOR
    assert grown[6 * SECTOR:ALT] == good[6 * SECTOR:ALT]
    assert grown[ALT:-2 * SECTOR] == bytes((7000-SECTORS) * SECTOR)
    assert grown[PRIMARY:PRIMARY + SECTOR] == grown[-2 * SECTOR:-SECTOR]
    assert struct.unpack_from(">H", grown, PRIMARY + 18)[0] == 6992
    resized.unlink()
    write_resize(good, SECTORS, True, b"Verified new HFS image")
    assert resized.read_bytes() == good
    resized.unlink()
    run(entries[1:], False, b"Missing, duplicate, invalid or unused")
    run(entries + [entries[0]], False, b"Missing, duplicate, invalid or unused")
    run(entries + [overflow(0, 26, 3, (31,))], False, b"Missing, duplicate, invalid or unused")
    run([overflow(0, 25, 4, data[3:6]), *entries[1:]], False, b"Missing, duplicate, invalid or unused")
    run([*entries[:2], overflow(1, 25, 3, resource[3:])], False, b"Missing, duplicate, invalid or unused")
    run([*entries[:2], overflow(255, 25, 3, data[6:])], False, b"Multiple forks or metadata extents claim")
    run([*entries[:2], overflow(255, 25, 3, (COUNT,))], False, b"Missing, duplicate, invalid or unused")
    run(entries + [overflow(0, 5, 0, (31,))], False, b"Ownership audit incomplete")


def run_plus_header_cases(tool, folder):
    path = folder / "extended.raw"
    sectors = 64
    last = (sectors - 2) * SECTOR

    def volume(*overrides):
        header = bytearray(SECTOR)
        struct.pack_into(">2H", header, 0, 0x482B, 4)
        for offset, value in ((4, 0x100), (40, SECTOR), (44, sectors),
                              (48, 46), (32, 1), (36, 1), (80, 90),
                              (84, 80), (92, 80), (100, 90)):
            struct.pack_into(">I", header, offset, value)
        for id, first in enumerate((4, 5, 6)):
            struct.pack_into(">Q4I", header, 112 + id * 80, 512, 512, 1, first, 1)
        for offset, fmt, value in overrides:
            struct.pack_into(fmt, header, offset, value)
        image = bytearray(sectors * SECTOR)
        image[PRIMARY:PRIMARY + SECTOR] = header
        image[last:last + SECTOR] = header
        return image

    def run(image, success, needle, named=False):
        path.write_bytes(image)
        cmd = ([tool, "INSPECTHFSPLUS", "FROM=" + str(path), "START=1", "SECTORS=64"]
               if named else [tool, "inspect-hfs-plus", str(path)])
        result = subprocess.run(cmd, capture_output=True)
        assert (result.returncode == 0) == success, result
        assert needle in result.stdout + result.stderr, result
        assert path.read_bytes() == image

    good = volume()
    run(good, True, b"Classic System Folder candidate CNID: 80.")
    run(bytes(SECTOR) + good + bytes(SECTOR), True, b"Header check only", named=True)
    run(good[:-SECTOR], False, b"geometry does not match")
    run(fixture(), False, b"Expected an HFS Plus v4 volume")
    run(volume((0, ">H", 0x4858), (2, ">H", 5)), False, b"HFSX")
    run(volume((4, ">I", 0x2100)), False, b"Journaled")
    run(volume((4, ">I", 0)), False, b"not cleanly unmounted")
    run(volume((4, ">I", 0x900)), False, b"not cleanly unmounted")
    run(volume((92, ">I", 4)), False, b"reserved catalog ID")
    run(volume((92, ">I", 0)), True, b"Classic System Folder candidate CNID: 0.")
    run(volume((128, ">I", sectors)), False, b"Invalid HFS Plus metadata fork")
    run(volume((272, ">Q", 513)), False, b"Invalid HFS Plus metadata fork")
    # An OS X-only value, even if stale or malformed in one copy, cannot
    # affect the Classic result. A generic boot folder is not a fallback.
    struct.pack_into(">I", good, last + 100, 4)
    struct.pack_into(">I", good, last + 80, 91)
    run(good, True, b"Classic System Folder candidate CNID: 80.")
    struct.pack_into(">I", good, last + 92, 89)
    run(good, False, b"Classic blessing disagree")


with tempfile.TemporaryDirectory() as work:
    run_cases(sys.argv[1], pathlib.Path(work))
    run_tree_cases(sys.argv[1], pathlib.Path(work))
    run_owner_cases(sys.argv[1], pathlib.Path(work))
    run_overflow_cases(sys.argv[1], pathlib.Path(work))
    run_plus_header_cases(sys.argv[1], pathlib.Path(work))
