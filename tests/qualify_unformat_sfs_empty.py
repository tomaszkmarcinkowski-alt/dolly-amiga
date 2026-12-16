"""QA: add an empty entry to archived SFS/0 and SFS/2 Quick Format copies.

Usage: python3 tests/qualify_unformat_sfs_empty.py BUILD ARCHIVES NEW_OUTPUT
ARCHIVES contains DOS0/quick.hdf and DOS2/quick.hdf. Never consumes an
older volume image. The output directory must not exist.
"""
from pathlib import Path
import struct
import subprocess
import sys

SECTOR = 512
FRAGMENT_DATA = 496
EMPTY_ID = 21
NAME = b"Empty.bin"


def get(data, at):
    return struct.unpack_from(">I", data, at)[0]


def put(data, at, n):
    struct.pack_into(">I", data, at, n & 0xFFFFFFFF)


def seal(data, variant):
    put(data, 4, 0)
    put(data, 4, -(sum(struct.unpack(">128I", data)) + (2 if variant else 1)))


def unpack(encoded, base):
    data, mask = bytearray(base), [0] * 128
    word = at = 0
    while at < len(encoded):
        code = encoded[at]
        at += 1
        n = (code & 63) + 1
        kind = code >> 6
        start, end = 4 * word, 4 * (word + n)
        assert end <= SECTOR
        if kind == 3:
            data[start:end] = encoded[at:at + n * 4]
            at += n * 4
        elif kind != 1:
            data[start:end] = bytes([255 if kind == 2 else 0]) * (n * 4)
        mask[word:word + n] = [kind != 1] * n
        word += n
    assert at == len(encoded) and word == 128 and len(data) == SECTOR
    return data, mask


def pack(data, mask):
    words = [data[i:i + 4] for i in range(0, SECTOR, 4)]
    kinds = [1 if not mask[i] else 0 if w == bytes(4) else 2 if w == b"\xff" * 4 else 3
             for i, w in enumerate(words)]
    result = bytearray()
    at = 0
    while at < 128:
        end = at + 1
        while end < min(128, at + 64) and kinds[end] == kinds[at]:
            end += 1
        result.append(kinds[at] * 64 + end - at - 1)
        if kinds[at] == 3:
            result.extend(b"".join(words[at:end]))
        at = end
    return result


def make_fixture(raw, variant, fault=None):
    partition = get(raw, 28) * SECTOR
    assert raw[:4] == b"RDSK" and raw[partition:partition + 4] == b"PART"
    start = get(raw, partition + 164) * get(raw, partition + 140) * get(raw, partition + 148)
    last = (get(raw, partition + 168) + 1) * get(raw, partition + 140) * get(raw, partition + 148)

    def sector(n):
        return raw[(start + n) * SECTOR:(start + n + 1) * SECTOR]

    assert sector(0)[:4] == b"SFS" + bytes([variant])
    fragments = {n: sector(n) for n in range(last - start) if sector(n)[:4] == b"TRST"}
    assert len(fragments) == 2
    tail = next(n for n, data in fragments.items() if not get(data, 12))
    head = next(n for n, data in fragments.items() if get(data, 12) == tail)
    stream = fragments[head][16:] + fragments[tail][16:]
    ops = {}
    at = 0
    while any(stream[at:]):
        n, target, flags = struct.unpack_from(">HIB", stream, at)
        assert n and target not in ops and flags in (0, 1)
        encoded = stream[at + 7:at + 7 + n]
        ops[target] = (flags, encoded)
        at += 7 + (n | 1)
    assert list(ops) == [2, 3, 4, 6, 7, 8, 9, 10, 34]
    assert ops[9][0] == ops[10][0] == 1

    directory = bytearray(sector(10))
    table = bytearray(sector(9))
    assert directory[:4] == b"OBJC" and table[:4] == b"HTAB"
    assert unpack(ops[10][1], bytes(SECTOR))[0] == directory
    assert unpack(ops[9][1], bytes(SECTOR))[0] == table
    name_offset = 27 if variant else 25
    at = 24
    ids = []
    while get(directory, at + 4):
        ids.append(get(directory, at + 4))
        end = directory.index(0, at + name_offset)
        comment = directory.index(0, end + 1)
        at = (comment + 2) & ~1
    assert ids == list(range(6, 14)) and not any(directory[at:])
    put(directory, at + 4, EMPTY_ID)
    put(directory, at + 8, get(directory, 32))  # Same AmigaDOS protection as the native Ref files.
    if fault == "residual-key":
        put(directory, at + 12, 3268)
    directory[at + name_offset:at + name_offset + len(NAME)] = NAME
    seal(directory, variant)

    h = len(NAME)
    for c in NAME if sector(0)[20] & 128 else NAME.upper():
        h = (h * 13 + c) & 65535
    bucket = 16 + 4 * (h % 124)
    assert not get(table, bucket)
    put(table, bucket, EMPTY_ID)
    seal(table, variant)
    index, index_mask = unpack(ops[7][1], sector(7))
    slot = 20 + 10 * (EMPTY_ID - 1)
    assert not any(index[slot:slot + 10])
    put(index, slot, 10 if fault != "wrong-container" else 11)
    struct.pack_into(">H", index, slot + 8, h)
    for n in range(slot // 4, (slot + 9) // 4 + 1):
        index_mask[n] = 1
    ops[7] = (0, pack(index, index_mask))
    ops[9] = (1, pack(table, [1] * 128))
    ops[10] = (1, pack(directory, [1] * 128))
    if fault == "extent-owner":
        extent, extent_mask = unpack(ops[6][1], sector(6))
        count = struct.unpack_from(">H", extent, 12)[0]
        stride = 16 if variant else 14
        assert extent[15] == stride
        at = 16 + count * stride
        assert not any(extent[at:at + stride])
        struct.pack_into(">H", extent, 12, count + 1)
        struct.pack_into(">III", extent, at, 4000, 0, 0x80000000 | EMPTY_ID)
        struct.pack_into(">I" if variant else ">H", extent, at + 12, 1)
        for n in range(at // 4, (at + stride - 1) // 4 + 1):
            extent_mask[n] = 1
        ops[6] = (0, pack(extent, extent_mask))

    stream = bytearray()
    for target, (flags, encoded) in sorted(ops.items()):
        stream.extend(struct.pack(">HIB", len(encoded), target, flags))
        stream.extend(encoded)
        if not len(encoded) & 1:
            stream.append(0)
    assert len(stream) <= 2 * FRAGMENT_DATA
    stream.extend(bytes(2 * FRAGMENT_DATA - len(stream)))
    disk = bytearray(raw)
    for n, data in [(9, table), (10, directory)]:
        off = (start + n) * SECTOR
        disk[off:off + SECTOR] = data
    for i, n in enumerate((head, tail)):
        frag = bytearray(sector(n))
        frag[16:] = stream[i * FRAGMENT_DATA:(i + 1) * FRAGMENT_DATA]
        seal(frag, variant)
        off = (start + n) * SECTOR
        disk[off:off + SECTOR] = frag
    return disk, start


def selective_oracle(projection, start, variant, names):
    # Independently remove the other files from the whole-tree oracle.
    out = bytearray(projection)
    pages = {n: out[(start + n) * SECTOR:(start + n + 1) * SECTOR]
             for n in (3, 6, 7, 9, 10, 34)}
    root, extent, index, table, directory, bitmap = (pages[n] for n in (3, 6, 7, 9, 10, 34))
    name_off, span = (27, 16) if variant else (25, 14)
    kept, records = set(), bytearray()
    at = 24
    while get(directory, at + 4):
        obj = get(directory, at + 4)
        end = directory.index(0, at + name_off)
        comment = directory.index(0, end + 1)
        next_at = (comment + 2) & ~1
        if bytes(directory[at + name_off:end]) in names:
            kept.add(obj)
            records.extend(directory[at:next_at])
        else:
            slot = 20 + 10 * (obj - 1)
            h = struct.unpack_from(">H", index, slot + 8)[0]
            bucket = 16 + 4 * (h % 124)
            assert get(table, bucket) == obj
            put(table, bucket, 0)
            index[slot:slot + 10] = bytes(10)
        at = next_at
    assert len(kept) == len(names)
    directory[24:] = records + bytes(SECTOR - 24 - len(records))
    runs, freed = bytearray(), 0
    count = struct.unpack_from(">H", extent, 12)[0]
    for i in range(count):
        at = 16 + span * i
        begin, _, owner = struct.unpack_from(">III", extent, at)
        obj = owner ^ 0x80000000
        if obj in kept:
            runs.extend(extent[at:at + span])
        else:
            n = struct.unpack_from(">I" if variant else ">H", extent, at + 12)[0]
            freed += n
            for b in range(begin, begin + n):
                assert not bitmap[12 + b // 8] & (128 >> (b % 8))
                bitmap[12 + b // 8] |= 128 >> (b % 8)
    extent[16:] = runs + bytes(SECTOR - 16 - len(runs))
    struct.pack_into(">H", extent, 12, len(runs) // span)
    put(root, SECTOR - 28, get(root, SECTOR - 28) + freed)
    for n, data in pages.items():
        seal(data, variant)
        off = (start + n) * SECTOR
        out[off:off + SECTOR] = data
    return out


def run(cmd, ok=True):
    done = subprocess.run(cmd, capture_output=True, text=True)
    assert (done.returncode == 0) == ok, (cmd, done.stdout, done.stderr)
    return done.stdout


def main():
    build, archives, out = map(Path, sys.argv[1:])
    out.mkdir()
    cli = build / "dolly-unformat-sfs"
    stage = build / "dolly-sfs-projection-qa"
    transaction = build / "test-unformat-reference-txn"
    for variant in (0, 2):
        archived = archives / f"DOS{variant}" / "quick.hdf"
        original = archived.read_bytes()
        fixture, start = make_fixture(original, variant)
        current = out / f"SFS{variant}-quick.hdf"
        current.write_bytes(fixture)
        info = run([cli, "--survey", current])
        assert "Corroborated historical first extents: 8." in info
        assert info.count("Current payload SHA-256:") == 8
        assert "corroborated empty file; no payload." in info
        info = run([cli, "--verify-projection", current])
        assert "9 files" in info and "OldTree/Empty.bin (0 bytes)" in info
        assert info.count("(32768 bytes)") == 8
        expected = out / f"SFS{variant}-expected.hdf"
        run([stage, "--stage-projection-qa", current, expected])
        projection = expected.read_bytes()
        changed = [i - start for i in range(len(fixture) // SECTOR)
                   if projection[i * SECTOR:(i + 1) * SECTOR] != fixture[i * SECTOR:(i + 1) * SECTOR]]
        assert changed == [2, 3, 4, 6, 7, 8, 34], changed
        assert struct.unpack_from(">H", projection, (start + 6) * SECTOR + 12)[0] == 8
        for fault in ("residual-key", "wrong-container", "extent-owner"):
            invalid, _ = make_fixture(original, variant, fault)
            check = out / f"SFS{variant}-{fault}.hdf"
            check.write_bytes(invalid)
            assert "corroborated empty file" not in run([cli, "--survey", check])
            run([cli, "--verify-projection", check], ok=False)
            assert check.read_bytes() == invalid
        outcome = run([transaction, "--local-sfs-empty", current, expected])
        assert "Apply and 8 cold Stop, Resume and Undo cases verified" in outcome
        for name, retained, changed_sectors in (
            ("mixed", {b"Ref00.bin", b"Empty.bin"}, [2, 3, 4, 6, 7, 8, 9, 10, 34]),
            ("empty", {b"Empty.bin"}, [2, 4, 7, 8, 9, 10]),
        ):
            selective = selective_oracle(projection, start, variant, retained)
            changed = [i - start for i in range(len(fixture) // SECTOR)
                       if selective[i * SECTOR:(i + 1) * SECTOR] != fixture[i * SECTOR:(i + 1) * SECTOR]]
            assert changed == changed_sectors, changed
            subset = out / f"SFS{variant}-{name}-selection.hdf"
            subset.write_bytes(selective)
            result = run([transaction, f"--sfs-select-{name}", current, subset])
            assert "matches independent oracle" in result and subset.read_bytes() == selective
            assert f"Apply and {len(changed_sectors) + 1} cold Stop, Resume and Undo cases verified" in result
            print(f"SFS/{variant} {name} selection: {len(changed_sectors)} metadata sectors; exact Apply, Resume and Undo.")
        assert current.read_bytes() == fixture and expected.read_bytes() == projection
        assert archived.read_bytes() == original
        print(f"SFS/{variant}: 8 data files + 1 empty, 8 Resume/Undo boundaries; 3 contradictions refused.")


if __name__ == "__main__":
    main()
