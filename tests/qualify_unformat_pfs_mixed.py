"""Qualify fragmented and empty PFS/3 files on a disposable journal-free copy.

Usage: python3 tests/qualify_unformat_pfs_mixed.py BUILD QUICK PROJECTION NEW_DIR
QUICK is the archived native post-Quick Format capture from native-pair-2;
PROJECTION is its already audited two-sector reconstruction, used only
as a test oracle. No pre-format image is used. Inputs are never changed.
"""
from pathlib import Path
import struct
import subprocess
import sys

SECTOR = 512
START = 512
OLD_DATA = 898
MOVED_DATA = 1250
HALF = 24


def get(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def put(data, offset, value):
    struct.pack_into(">I", data, offset, value & 0xFFFFFFFF)


def at(sector):
    return (START + sector) * SECTOR


def changed(a, b):
    assert len(a) == len(b)
    return [i // SECTOR for i in range(0, len(a), SECTOR)
            if a[i:i + SECTOR] != b[i:i + SECTOR]]


def build_mixed(source, fault=None):
    disk = bytearray(source)
    assert len(disk) == 8650752 and disk[at(0):at(0) + 4] == b"PFS\x01"
    assert disk[at(26):at(26) + 2] == b"AB" and disk[at(34):at(34) + 2] == b"DB"
    assert disk[at(36):at(36) + 2] == b"BM" and get(disk, at(38) + 12) == 36
    nodes = at(26) + 16
    assert struct.unpack_from(">3I", disk, nodes + 7 * 12) == (48, OLD_DATA, 0)
    assert not any(disk[nodes + 8 * 12:nodes + 10 * 12])
    struct.pack_into(">3I", disk, nodes + 7 * 12, HALF, OLD_DATA, 8)
    struct.pack_into(">3I", disk, nodes + 8 * 12, HALF,
                     OLD_DATA if fault == "overlap" else MOVED_DATA, 0)
    # Native empty anode marker; no ownership of any data block.
    struct.pack_into(">3I", disk, nodes + 9 * 12, 0, 0xFFFFFFFF,
                     8 if fault == "empty-chain" else 0)

    entry = at(34) + 20
    length = disk[entry]
    assert length == 28 and disk[entry + 18:entry + 25] == b"Ref.bin"
    assert not any(disk[entry + length:entry + 2 * length + 1])
    empty = bytearray(disk[entry:entry + length])
    put(empty, 2, 7 if fault == "shared-owner" else 9)
    put(empty, 6, 0)
    empty[18:25] = b"ZeroBin"  # Same entry width and native access metadata.
    disk[entry + length:entry + 2 * length] = empty

    # Page 0 covers both ranges; move their historical used bits with the data.
    for i in range(HALF):
        old = OLD_DATA + HALF + i
        new = MOVED_DATA + i
        byte_old, byte_new = at(36) + 12 + (old - OLD_DATA) // 8, at(36) + 12 + (new - OLD_DATA) // 8
        mask_old, mask_new = 128 >> ((old - OLD_DATA) % 8), 128 >> ((new - OLD_DATA) % 8)
        assert not disk[byte_old] & mask_old and disk[byte_new] & mask_new
        if fault != "stale-bitmap":
            disk[byte_old] |= mask_old
            disk[byte_new] &= ~mask_new
        disk[at(new):at(new + 1)] = disk[at(old):at(old + 1)]
    return disk


def check(argv, passed=True):
    r = subprocess.run(argv, capture_output=True, text=True)
    assert (r.returncode == 0) == passed, (argv, r.stdout, r.stderr)
    return r.stdout


def main():
    build, quick, projection, out = map(Path, sys.argv[1:])
    original, projected = quick.read_bytes(), projection.read_bytes()
    assert changed(original, projected) == [514, 515]
    out.mkdir()
    cli = build / "dolly-unformat-pfs"
    live = out / "mixed-quick.hdf"
    expected = out / "mixed-expected.hdf"
    fixture = build_mixed(original)
    oracle = build_mixed(projected)
    assert changed(fixture, oracle) == [514, 515]
    live.write_bytes(fixture)
    expected.write_bytes(oracle)
    assert "matching 1, corroborated tree entries 3" in check([cli, "--survey", live, "1"])
    check([cli, "--verify-candidate", live, "1"])
    result = check([build / "test-unformat-reference-txn", "--local-pfs-mixed-review", live, expected])
    assert "Apply and 3 cold Stop, Resume and Undo cases verified" in result
    for fault in ("overlap", "empty-chain", "shared-owner", "stale-bitmap"):
        path = out / f"{fault}.hdf"
        invalid = build_mixed(original, fault)
        path.write_bytes(invalid)
        check([cli, "--verify-candidate", path, "1"], False)
        assert path.read_bytes() == invalid
    preview = check([build / "test-unformat-pfs", "--preview-omit", live, expected])
    assert "empty or fragmented file omitted" in preview
    check([build / "test-unformat-reference-txn", "--pfs-omit-last", quick])
    for fragment, switch in ((False, "empty"), (True, "fragmented")):
        subset = bytearray(oracle)
        node = 7 if fragment else 9
        ab = at(26) + 16 + 12 * node
        ab_count = 24 if fragment else 12
        subset[ab:ab + ab_count] = bytes(ab_count)
        db = at(34) + 20
        if fragment:
            subset[db:db + 28] = subset[db + 28:db + 56]
        subset[db + 28:db + 56] = bytes(28)
        if fragment:
            free = at(2) + 17 * 4
            put(subset, free, get(subset, free) + 48)
            for start in (OLD_DATA, MOVED_DATA):
                for block in range(start, start + HALF):
                    bit = block - OLD_DATA
                    subset[at(36) + 12 + bit // 8] |= 128 >> (bit % 8)
        assert changed(fixture, subset) == ([514, 515, 538, 546, 548] if fragment else [514, 515, 538, 546])
        subset_path = out / f"omit-{switch}-expected.hdf"
        subset_path.write_bytes(subset)
        result = check([build / "test-unformat-reference-txn", f"--pfs-omit-{switch}", live, subset_path])
        assert f"Apply and {6 if fragment else 5} cold Stop, Resume and Undo cases verified" in result
    # Add an independent third regular file with a canonical empty head.
    # Both excluded entries share its directory and anode pages.
    third_quick, third_full = bytearray(fixture), bytearray(oracle)
    for data in (third_quick, third_full):
        ab = at(26) + 16 + 10 * 12
        assert not any(data[ab:ab + 12])
        struct.pack_into(">3I", data, ab, 0, 0xFFFFFFFF, 0)
        db = at(34) + 20
        entry = bytearray(data[db + 28:db + 56])
        assert entry[18:25] == b"ZeroBin" and not any(data[db + 56:db + 85])
        put(entry, 2, 10)
        entry[18:25] = b"KeepBin"
        data[db + 56:db + 84] = entry
    retained = third_full
    ab = at(26) + 16 + 7 * 12
    retained[ab:ab + 36] = bytes(36)
    db = at(34) + 20
    retained[db:db + 28] = retained[db + 56:db + 84]
    retained[db + 28:db + 84] = bytes(56)
    free = at(2) + 17 * 4
    put(retained, free, get(retained, free) + 48)
    for start in (OLD_DATA, MOVED_DATA):
        for block in range(start, start + HALF):
            bit = block - OLD_DATA
            retained[at(36) + 12 + bit // 8] |= 128 >> (bit % 8)
    assert changed(third_quick, retained) == [514, 515, 538, 546, 548]
    three_path, retained_path = out / "three-quick.hdf", out / "omit-two-expected.hdf"
    three_path.write_bytes(third_quick)
    retained_path.write_bytes(retained)
    multi = check([build / "test-unformat-pfs", "--preview-omit-many", three_path, retained_path])
    pair = check([build / "test-unformat-reference-txn", "--pfs-omit-pair", three_path, retained_path])
    assert "Apply and 6 cold Stop, Resume and Undo cases verified" in pair
    print(pair.strip())
    assert "either order" in multi and three_path.read_bytes() == third_quick
    print(multi.strip())
    assert live.read_bytes() == fixture and expected.read_bytes() == oracle
    assert quick.read_bytes() == original and projection.read_bytes() == projected
    print("PFS/3: fragmented Ref.bin and empty ZeroBin, two metadata sectors; four contradictions refused; both selective recipes passed Apply, Stop, Resume and Undo.")


if __name__ == "__main__":
    main()
