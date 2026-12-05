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


def rdsk(total_cylinders, *, head=1, heads=4, track=4, sector=512):
    b = bytearray(SECTOR)
    b[:4] = b"RDSK"
    for i, v in ((1, 64), (4, sector), (6, 0xFFFFFFFF), (7, head),
                 (8, 0xFFFFFFFF), (9, 0xFFFFFFFF), (16, total_cylinders),
                 (17, track), (18, heads)):
        put(b, i, v)
    return checked(b, 2)


def orphan_part(low, high, variant, label=b"DH0", heads=4, track=4):
    p = bytearray(SECTOR)
    p[:4] = b"PART"
    p[36:37+len(label)] = bytes([len(label)]) + label
    for i, v in ((1, 64), (4, 0xFFFFFFFF), (32, 16), (33, 128),
                 (35, heads), (36, 1), (37, track), (38, 2), (41, low),
                 (42, high), (48, 0x444F5300+variant)):
        put(p, i, v)
    return checked(p, 2)


def write_parts(path, total, parts):
    with path.open("wb") as file:
        file.truncate(total * SECTOR)
        for start, volume_blocks in parts:
            for index, value in volume_blocks.items():
                file.seek((start + index) * SECTOR)
                file.write(value)


def command(*args, expected, mode="--survey"):
    got = subprocess.run([TOOL, mode, *map(str, args)], capture_output=True, check=False)
    assert got.returncode == expected, (got.returncode, got.stdout, got.stderr)
    return got.stdout.decode("ascii")


def check_current_and_history(path):
    def run(mode, expected):
        p = subprocess.run([TOOL, f"FROM={path}", mode], capture_output=True)
        assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
        return p.stdout.decode("ascii")

    old = volume(64, 1, b"Old Volume", [65])
    fresh = volume(192, 1, b"Quick format", [193])
    current_part = orphan_part(2, 25, 1)
    header = rdsk(32)
    write_parts(path, 512, [(96, old)])
    # Overlay only the new bootstrap/root/bitmap and partition map, as
    # a quick format and repartition can do to a previous disk image.
    with path.open("r+b") as dst:
        for index, value in [(0, header), (1, current_part), *((32+i, b) for i, b in fresh.items())]:
            dst.seek(index*SECTOR)
            dst.write(value)
    digest = hashlib.sha256(path.read_bytes()).digest()
    checked_map = run("CHECK", 0)
    assert "Current RDB: structurally consistent." in checked_map
    assert "Current PART 1: LBA 32..415" in checked_map
    history = run("HISTORY", 0)
    assert "Matches current PART 1; excluded from historical candidates. Age not established." in history
    assert "Evidence at LBA 96" in history and "Candidate footprint intersects a current PART." in history
    assert "Overwrite risk, not proof: use Disk Vet on a copy" in history
    assert "History: current=1 unlisted=1 possible overwrite=1 unclassified=0 shared start=0." in history
    assert "Recovery shortlist" not in history and hashlib.sha256(path.read_bytes()).digest() == digest

    write_parts(path, 512, [(0, {0: header, 1: orphan_part(2, 25, 0)}), (32, fresh)])
    history = run("HISTORY", 0)
    assert "Shares start with current PART 1" in history
    assert "shared start=1" in history and "No overwritten files identified" in history

    write_parts(path, 512, [(32, fresh), (96, old)])
    assert "Current RDB: not found." in run("CHECK", 5)
    assert "unclassified=2" in run("HISTORY", 0)
    damaged = bytearray(header);damaged[11] ^= 1
    write_parts(path, 512, [(0, {0: damaged, 1: current_part}), (32, fresh), (96, old)])
    assert "Current RDB: damaged or inconsistent." in run("CHECK", 6)
    assert "unclassified=2" in run("HISTORY", 0)
    damaged = bytearray(current_part);damaged[11] ^= 1
    write_parts(path, 512, [(0, {0: header, 1: damaged})])
    assert "Parser status: Checksum mismatch." in run("CHECK", 6)
    write_parts(path, 512, [(0, {0: header, 1: current_part, 4: header})])
    assert "Current RDB: ambiguous" in run("CHECK", 6)
    write_parts(path, 512, [(0, {0: rdsk(32, sector=1024), 1: current_part})])
    assert "unsupported sector size=1" in run("CHECK", 6)
    assert "not verified" in run("CHECK", 6)
    overlap = bytearray(current_part)
    put(overlap, 4, 2)
    write_parts(path, 512, [(0, {0: header, 1: checked(overlap, 2), 2: orphan_part(4, 8, 1)})])
    assert "RDB overlaps or invalid metadata locations" in run("CHECK", 6)


def main():
    with tempfile.TemporaryDirectory() as work:
        check_current_and_history(Path(work) / "repartitioned.hdf")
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

        path = Path(work) / "surviving-part.hdf"
        filesystem = (32, volume(64, 1, b"Data", [65]))
        part = orphan_part(2, 9, 1)
        write_parts(path, 256, [(0, {1: part}), filesystem])
        digest = hashlib.sha256(path.read_bytes()).digest()
        out = command(path, expected=0)
        assert "Surviving PART at LBA 1 corroborates 2..9 cylinders" in out
        assert "PART extent: LBA 32..159 (128 sectors; evidence, not proof)." in out
        assert "surviving PART suggests 128 sectors" in out
        assert "matches=1 conflicts=0" in out
        focused = command(path, 32, 1, expected=0)
        assert "PART extent:" not in focused
        assert hashlib.sha256(path.read_bytes()).digest() == digest

        # A duplicate with the same geometry is not contradictory; a
        # different length or DosType for the same start is.
        write_parts(path, 256, [(0, {1: part, 2: part}), filesystem])
        assert "matches=1 conflicts=0" in command(path, expected=0)
        for changed in (orphan_part(2, 8, 1), orphan_part(2, 9, 0),
                        orphan_part(2, 4, 1), orphan_part(2, 9, 1, b"Other")):
            write_parts(path, 256, [(0, {1: part, 2: changed}), filesystem])
            out = command(path, expected=0)
            assert "Conflicting PART evidence at LBA 2" in out
            assert "matches=0 conflicts=1" in out and "shortlist=0" in out
        damaged_part = bytearray(part)
        damaged_part[100] ^= 1
        too_short = bytearray(part)
        put(too_short, 1, 32)  # Semantically truncated, but checksum-adjusted.
        put(too_short, 2, 0)
        put(too_short, 2, (-sum(struct.unpack(">32I", too_short[:128]))) & 0xFFFFFFFF)
        write_parts(path, 256, [(0, {1: damaged_part, 2: too_short,
                                   3: orphan_part(2, 50, 1),
                                   4: orphan_part(2, 9, 1, heads=0xFFFFFFFF, track=0xFFFFFFFF)}),
                                filesystem])
        assert "matches=0 conflicts=0" in command(path, expected=0)

        # A PART-looking sector after the first filesystem start is not
        # evidence for another volume later in the same disk.
        write_parts(path, 512, [filesystem, (180, {0: orphan_part(16, 23, 1)}),
                                (256, volume(64, 1, b"Second", [65]))])
        assert "matches=0 conflicts=0" in command(path, expected=0)

        path = Path(work) / "plan.hdf"
        adjacent = (160, volume(64, 1, b"Another", [65]))
        second = orphan_part(10, 17, 1, b"DH1")
        write_parts(path, 320, [(0, {1: part, 2: second}), filesystem, adjacent])
        digest = hashlib.sha256(path.read_bytes()).digest()
        out = command(path, expected=0, mode="--plan")
        assert "shortlist=0" in out  # broad scan ranges appeared to overlap
        assert "Common PART geometry: 4 heads x 4 blocks/track; image implies 20 cylinders" in out
        assert "Partition 1: LBA 32..159 (128 sectors)" in out
        assert "Partition 2: LBA 160..287 (128 sectors)" in out
        assert "14 blank of 16 prefix sectors; requires 3" in out
        assert "Proposed RDSK sector: LBA 0." in out
        assert "Proposed new PART 1 sector: LBA 3." in out
        assert "Proposed new PART 2 sector: LBA 4." in out
        assert "BootBlocks=not recorded, Baud=not recorded, Control=not recorded" in out
        assert "Not established by this plan: filesystem driver records" in out
        assert hashlib.sha256(path.read_bytes()).digest() == digest
        command(path, 0, expected=20, mode="--plan")

        # Read all declared values, distinguishing absent extension words
        # from explicit zero and printing BootPri as a signed LONG.
        configured = bytearray(part)
        for word_index, value in ((3, 7), (5, 7), (8, 0x12), (32, 19), (40, 1),
                                  (43, 32), (44, 2), (45, 0x1FE00), (46, 0x00FFFFFE),
                                  (47, 0xFFFFFFFB), (49, 9600), (50, 0x1234)):
            put(configured, word_index, value)
        checked(configured, 2)
        write_parts(path, 320, [(0, {1: configured}), filesystem])
        digest = hashlib.sha256(path.read_bytes()).digest()
        out = command(path, expected=0, mode="--plan")
        assert "Bootable=yes, Automount=no, BootPri=-5" in out
        assert "Flags=0x00000007, HostID=7, DevFlags=0x00000012" in out
        assert "MaxTransfer=0x0001FE00" in out and "Mask=0x00FFFFFE" in out
        assert "Buffers=32, BufMemType=0x00000002, Interleave=1" in out
        assert "BootBlocks=0, Baud=9600, Control=0x00001234" in out
        assert "Additional PART flag bits are not interpreted" in out
        assert hashlib.sha256(path.read_bytes()).digest() == digest

        minimum = bytearray(configured)
        put(minimum, 47, 0x80000000)
        write_parts(path, 320, [(0, {1: checked(minimum, 2)}), filesystem])
        assert "BootPri=-2147483648" in command(path, expected=0, mode="--plan")

        # A redundant PART may live at another LBA and have a different
        # old Next link; agreement is about settings, not chain position.
        moved = bytearray(configured)
        put(moved, 4, 9)
        write_parts(path, 320, [(0, {1: configured, 2: checked(moved, 2)}), filesystem])
        assert "BootPri=-5" in command(path, expected=0, mode="--plan")

        for idx, value in ((3, 6), (5, 1), (8, 0), (32, 16), (43, 64),
                           (45, 0x1FFFE), (46, 0xFFFFFFFE), (47, 3), (51, 2)):
            changed = bytearray(configured)
            put(changed, idx, value)
            write_parts(path, 320, [(0, {1: configured, 2: checked(changed, 2)}), filesystem])
            out = command(path, expected=6, mode="--plan")
            assert "PART settings conflict: LBA 1 and LBA 2" in out
            assert "Conflicting PART settings need review for 1 partition(s)" in out
            assert "Preserved PART values" not in out and "Proposed RDSK" not in out

        extended = bytearray(configured)
        put(extended, 32, 21)
        put(extended, 53, 7)
        checked(extended, 2)
        write_parts(path, 320, [(0, {1: extended}), filesystem])
        assert "Additional checksummed DosEnvec fields are not interpreted" in command(path, expected=0, mode="--plan")
        changed = bytearray(extended)
        put(changed, 53, 8)
        write_parts(path, 320, [(0, {1: extended, 2: checked(changed, 2)}), filesystem])
        assert "PART settings conflict" in command(path, expected=6, mode="--plan")


        unsupported = orphan_part(18, 19, 0, b"DH2")
        put(unsupported, 33, 256)
        checked(unsupported, 2)
        # Occupied sectors are never chosen, even if they are not recognized.
        occupied = b"KEEP" + bytes(SECTOR-4)
        write_parts(path, 320, [(0, {0: occupied, 1: part, 2: second, 4: occupied}),
                                filesystem, adjacent])
        planned = command(path, expected=0, mode="--plan")
        assert "Proposed RDSK sector: LBA 3." in planned
        assert "Proposed new PART 1 sector: LBA 5." in planned
        assert "Proposed new PART 2 sector: LBA 6." in planned

        # Known foreign/auxiliary headers stay intact; no layout is
        # emitted as writable merely because other sectors are zero.
        mbr = bytearray(SECTOR)
        mbr[450] = 0xEE
        struct.pack_into("<II", mbr, 454, 1, 319)
        mbr[510:512] = b"\x55\xaa"
        for refresh, message in (
            ({3: b"RDSK" + bytes(SECTOR-4)}, "existing RDSK signature"),
            ({0: mbr}, "possible MBR/GPT map"),
            ({1: b"EFI PART" + bytes(SECTOR-8), 3: part}, "possible MBR/GPT map"),
            ({3: b"FSHD" + bytes(SECTOR-4)}, "FSHD/LSEG/BADB metadata"),
            ({3: b"LSEG" + bytes(SECTOR-4)}, "FSHD/LSEG/BADB metadata"),
            ({3: b"BADB" + bytes(SECTOR-4)}, "FSHD/LSEG/BADB metadata"),
        ):
            write_parts(path, 320, [(0, {1: part, 2: second, **refresh}), filesystem, adjacent])
            out = command(path, expected=6, mode="--plan")
            assert "Placement BLOCKED" in out and message in out and "Proposed RDSK" not in out
        used = {i: occupied for i in range(1, 16)}
        used.update({1: part, 2: second})
        write_parts(path, 320, [(0, used), filesystem, adjacent])
        out = command(path, expected=6, mode="--plan")
        assert "1 blank of 16" in out and "Not enough zero-filled sectors" in out

        used = {i: occupied for i in range(16)}
        used[1] = orphan_part(1, 4, 1, track=8)
        write_parts(path, 320, [(0, used), filesystem])
        out = command(path, expected=6, mode="--plan")
        assert "16 blank of 32" in out and "No blank RDSK slot within the first 16" in out

        for cases, message in (
            ({1: part}, "without a safe exact extent"),
            ({1: part, 2: second, 3: unsupported}, "PART descriptors with unsupported geometry"),
            ({1: part, 2: orphan_part(10, 17, 1, b"DH1", heads=8, track=2)}, "PART geometry disagrees"),
            ({1: orphan_part(2, 13, 1), 2: second}, "Exact PART extents overlap"),
            ({1: part, 2: second, 3: orphan_part(18, 19, 0, b"DH2")},
             "Surviving PART descriptors without a supported filesystem match"),
            ({1: part, 2: second, 3: orphan_part(10, 16, 1, b"DH1")}, "without a safe exact extent"),
        ):
            write_parts(path, 320, [(0, cases), filesystem, adjacent])
            out = command(path, expected=6, mode="--plan")
            assert "BLOCKED. No partition rows proposed." in out and message in out, out
            assert "Partition 1:" not in out
        write_parts(path, 321, [(0, {1: part, 2: second}), filesystem, adjacent])
        assert "whole cylinders" in command(path, expected=6, mode="--plan")
        with path.open("ab") as file:
            file.write(b"x")
        out = command(path, expected=6, mode="--plan")
        assert "Requires a complete whole-image survey" in out and "Partition 1:" not in out

        path = Path(work) / "embedded.hdf"
        outer_start, inner_start = 32, 220
        root, file_header = 6000, 6050
        outer = volume(root, 1, b"Outer", [6001, 6002, 6003])
        # FFS file with a contiguous 32-sector ADF payload, including a
        # DosType, its own root and bitmap. It is not a second partition.
        inner = volume(16, 0, b"Image inside a file", [17])
        for i in range(32):
            outer[inner_start+i] = inner.get(i, bytes(SECTOR))
        entry = bytearray(SECTOR)
        for i, v in ((0, 2), (1, file_header), (2, 32), (4, inner_start),
                     (81, 32*SECTOR), (125, root), (127, 0xFFFFFFFD)):
            put(entry, i, v)
        for i in range(32):
            put(entry, 77-i, inner_start+i)
        name = b"nested.adf"
        entry[432:433+len(name)] = bytes([len(name)]) + name
        outer[file_header] = checked(entry, 5)
        bucket = len(name)
        for char in name.upper():
            bucket = (bucket*13 + char) & 0x7FF
        put(outer[root], 6+bucket%72, file_header)
        checked(outer[root], 5)
        separate = (16000, volume(64, 1, b"Separate", [65]))
        write_parts(path, 21000, [(outer_start, outer), separate])
        embedded_result = command(path, expected=0)
        assert "Relationships: contained=1 starts_inside=0 possible_overlap=0 shortlist=2" in embedded_result
        shortlist = embedded_result.split("Recovery shortlist", 1)[1]
        assert "Start LBA=32," in shortlist and "Start LBA=16000," in shortlist
        assert "Start LBA=252," not in shortlist
        assert "Sector range: 252..269 (last sector could be 4317)" in embedded_result

        write_parts(path, 21008, [(0, {1: orphan_part(2, 751, 1),
                                       2: orphan_part(1000, 1007, 1, b"DH1")}),
                                  (outer_start, outer), separate])
        planned = command(path, expected=0, mode="--plan")
        assert "Fully contained by candidate at LBA 32" in planned
        plan = planned.split("Reconstruction plan (read-only", 1)[1]
        assert "Partition 1: LBA 32..12031" in plan and "Partition 2: LBA 16000..16127" in plan
        assert "252.." not in plan and "Partition 3:" not in plan

        write_parts(path, 21000, [(outer_start, outer),
                                  (8000, volume(40, 5, b"Start inside", [41])),
                                  (9000, volume(48, 7, b"Uncertain", [49])),
                                  separate])
        digest = hashlib.sha256(path.read_bytes()).digest()
        out = command(path, expected=0)
        assert out.count("Candidate:") == 5, out
        assert 'start LBA=252 byte=129024 DOS/0 root=16 bitmap_pages=1 volume="Image inside a file"' in out
        assert "Fully contained by candidate at LBA 32; exclude from recovery plan." in out
        assert "Start inside candidate at LBA 32, end uncertain" in out
        assert "Possible overlap with candidate at LBA 32" in out
        assert out.count("No earlier supported candidate overlaps this start.") == 2, out
        assert "Relationships: contained=1 starts_inside=1 possible_overlap=1 shortlist=1" in out
        shortlist = out.split("Recovery shortlist", 1)[1]
        assert "Start LBA=16000," in shortlist and shortlist.count("Start LBA=")==1
        named = subprocess.run([TOOL, "from", str(path), "SuRVeY",
                                "FIRSTLBA=252", "SECTORS", "1"], capture_output=True)
        assert named.returncode == 0 and b"Scanned=1 DosType hits=1 candidates=1" in named.stdout
        plan = subprocess.run([TOOL, f"FROM={path}", "PLAN"], capture_output=True)
        assert plan.returncode == 6 and b"BLOCKED" in plan.stdout
        bad_mode = subprocess.run([TOOL, f"FROM={path}", "PLAN", "SURVEY"], capture_output=True)
        assert bad_mode.returncode == 20 and b"Incompatible arguments" in bad_mode.stderr
        template = subprocess.run([TOOL, "?"], capture_output=True)
        assert template.returncode == 0 and b"FROM/A" in template.stdout and b"PLAN/S" in template.stdout
        partial = command(path, outer_start + inner_start, 1, expected=0)
        assert "Relationships not reconciled." in partial
        assert "exclude from recovery plan." not in partial
        assert "Recovery shortlist" not in partial
        assert "No earlier supported candidate" not in partial
        assert hashlib.sha256(path.read_bytes()).digest() == digest

        path = Path(work) / "adjacent.hdf"
        write_parts(path, 4240, [(0, volume(64, 1, b"First", [65])),
                                 (4066, volume(64, 1, b"Adjacent", [65]))])
        out = command(path, expected=0)
        assert "Relationships: contained=0 starts_inside=0 possible_overlap=0 shortlist=2" in out

        path = Path(work) / "candidate-limit.hdf"
        small = volume(2, 1, b"Repeated", [3])
        write_parts(path, 4*1025, [(i*4, small) for i in range(1025)])
        capped = command(path, expected=10)
        assert "candidates=1024" in capped and "Relationships not reconciled" in capped
        assert "Recovery shortlist" not in capped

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
