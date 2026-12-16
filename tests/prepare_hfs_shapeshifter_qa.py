"""Build disposable RDB and exact host reference images for emulator QA."""
import hashlib
import json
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


def destination(size, disk_cylinders=DISK_CYLINDERS):
    edge = FIRST_CYLINDER + size // CYLINDER
    if (size % CYLINDER or size <= 0 or not edge + 8 < disk_cylinders <= 16383):
        raise ValueError("target must fit whole 32-sector cylinders before the neighbor")
    disk = bytearray(disk_cylinders * CYLINDER * SECTOR)
    rdb = bytearray(SECTOR)
    rdb[:4] = b"RDSK"
    for offset, value in ((16, SECTOR), (24, 0xFFFFFFFF), (28, 1),
                          (32, 0xFFFFFFFF), (36, 0xFFFFFFFF),
                          (64, disk_cylinders), (68, CYLINDER), (72, 1),
                          (128, 0), (132, 31), (136, 1),
                          (140, disk_cylinders - 1), (144, CYLINDER), (152, 2)):
        be32(rdb, offset, value)
    seal(rdb)
    disk[:SECTOR] = rdb
    disk[SECTOR:2 * SECTOR] = part(2, FIRST_CYLINDER, edge - 1, b"HFSTEST")
    disk[2 * SECTOR:3 * SECTOR] = part(0xFFFFFFFF, edge, edge + 7, b"NEIGHBOR")
    start = FIRST_CYLINDER * CYLINDER * SECTOR
    end = edge * CYLINDER * SECTOR
    disk[start:start + 16] = b"DOLLY-QA-TARGET!"
    disk[end:end + 8 * CYLINDER * SECTOR] = b"\xa5" * (8 * CYLINDER * SECTOR)
    return disk, start, end


def digest(data):
    return hashlib.sha256(data).hexdigest()


def prepare(tool, source, output, size):
    disk, start, end = destination(size)
    output.mkdir()
    flat = output / "source.hfv"
    flat.write_bytes(source.read_bytes())
    expected = output / "expected.hfv"
    subprocess.run([tool, "resize-hfs", str(flat), str(expected), str(size)], check=True)
    (output / "empty.hdf").write_bytes(disk)
    disk[start:end] = expected.read_bytes()
    (output / "expected.hdf.sha256").write_text(digest(disk) + "\n", encoding="ascii")
    print(f"Disposable partition: LBA {start // SECTOR} through {end // SECTOR - 1}.")


def prepare_conversion(tool, output):
    # Reuse the host-dispatch fixture structure, with nonzero fork data.
    from test_hfs_plus_catalog import BLOCK, build_ownership, build_omissions, fork_record_offset, write
    tags = (81, "com.apple.metadata:_kMDItemUserTags", b"tags", 0x10)
    comment = (81, "com.apple.metadata:kMDItemFinderComment", b"comment", 0x10)
    acl = (81, "com.apple.system.Security", b"acl", 0x10)
    compressed = (81, "com.apple.decmpfs", b"payload", 0x10)
    samples = {"strict.hfv": build_ownership(),
               "review.hfv": build_omissions([tags, comment, acl], flags=14),
               "dates.hfv": build_ownership(),
               "permissions.hfv": build_ownership(),
               "payload.hfv": build_omissions([compressed])}
    disk, start, end = destination(1600)
    output.mkdir()
    for name, image in samples.items():
        record = fork_record_offset(image, "Demo")
        image[record+3] |= 1  # Classic lock remains on conversion.
        image[record+48:record+56] = b"APPLTEST"
        write(image, record+12, "II", 0xD0000001, 0xD0000002)
        write(image, record+28, "I", 0xD0000003)
        if name == "dates.hfv":
            write(image, record+20, "II", 0xD0123456, 0xD09ABCDE)
        if name == "permissions.hfv":
            write(image, record+32, "IIHHI", 0x1234, 0x5678, 0, 0x81A4, 0)
        image[8*BLOCK:8*BLOCK+140] = bytes(range(140))
        image[9*BLOCK:9*BLOCK+145] = bytes(reversed(range(145)))
        (output / name).write_bytes(image)

    expected = output / "expected.hfv"
    subprocess.run([tool, "convert-hfs-standard", str(output / "strict.hfv"),
                    str(expected), "1600"], check=True)
    subprocess.run([tool, "audit-hfs-owners", str(expected)], check=True)
    expected_data = expected.read_bytes()
    if len(expected_data) != end - start:
        raise ValueError("unexpected converted partition length")
    (output / "empty.hdf").write_bytes(disk)
    manifest = {"start": start, "end": end, "disk_bytes": len(disk),
                "prefix": digest(disk[:start]), "suffix": digest(disk[end:]),
                "unchanged": digest(disk), "converted": digest(expected_data),
                "sources": {name: digest(image) for name, image in samples.items()}}
    for name, image in samples.items():
        if len(image) <= end - start:
            # Raw Continue writes only the source extent, leaving partition tail alone.
            manifest["raw:" + name] = digest(image + disk[start + len(image):end])
    (output / "verify.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="ascii")
    print(f"Use a FRESH copy of empty.hdf for every trial. Target: HFSTEST/LBA "
          f"{start // SECTOR}–{end // SECTOR - 1}, not NEIGHBOR.")


def verify_conversion(suite, disk_path, mode):
    manifest = json.loads((suite / "verify.json").read_text(encoding="ascii"))
    for name, expected in manifest["sources"].items():
        if digest((suite / name).read_bytes()) != expected:
            raise SystemExit(f"Source changed: {name}")
    actual = disk_path.read_bytes()
    start, end = manifest["start"], manifest["end"]
    if len(actual) != manifest["disk_bytes"]:
        raise SystemExit("Incorrect destination disk length")
    if digest(actual[:start]) != manifest["prefix"] or digest(actual[end:]) != manifest["suffix"]:
        raise SystemExit("Destination changed outside HFSTEST (RDB or surrounding sectors)")
    if mode == "unchanged":
        matches = digest(actual) == manifest[mode]
    elif mode == "converted" or (mode.startswith("raw:") and mode in manifest):
        matches = digest(actual[start:end]) == manifest[mode]
    else:
        raise SystemExit(f"No such verification mode: {mode}")
    if not matches:
        raise SystemExit(f"Destination bytes do not match {mode}")
    print(f"Verified {mode}; all FileDisks, the RDB and surrounding sectors are unchanged.")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "conversion":
        prepare_conversion(sys.argv[2], pathlib.Path(sys.argv[3]))
    elif len(sys.argv) == 5 and sys.argv[1] == "verify":
        verify_conversion(pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), sys.argv[4])
    elif len(sys.argv) == 5:
        prepare(sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), int(sys.argv[4]))
    else:
        raise SystemExit("usage: prepare_hfs_shapeshifter_qa.py DOLLY_IMAGE FILEDISK NEW_DIR TARGET_SECTORS"
                         "\n       prepare_hfs_shapeshifter_qa.py conversion DOLLY_IMAGE NEW_DIR"
                         "\n       prepare_hfs_shapeshifter_qa.py verify SUITE RESULT.hdf "
                         "{unchanged|converted|raw:FILE}")
