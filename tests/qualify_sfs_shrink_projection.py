"""Host proof with a disposable derivative of a native SFS/0 or SFS/2 HDF.

The native input remains untouched. Move one single-extent file to the tail
of a temporary copy, then ask the private read-only runner to shrink an
in-memory view and byte-compare all logical file payloads.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile


BS, COVERAGE, CUTOFF = 512, (512 - 12) * 8, 8000


def word(buf, offset):
    return struct.unpack_from(">I", buf, offset)[0]


def put(buf, offset, value):
    struct.pack_into(">I", buf, offset, value)


def seal(buf, offset, variant):
    put(buf, offset + 4, 0)
    words = struct.unpack_from(">128I", buf, offset)
    put(buf, offset + 4, (-sum(words) - (2 if variant == 2 else 1)) & 0xFFFFFFFF)


def branch_fixture(image, start, tree, count, stride, variant, deeper=False):
    """Add two direct leaves using pre-reserved, independently free ADMC slots."""
    admin = start + word(image, start + 100) * BS
    assert image[admin:admin + 4] == b"ADMC"
    chosen = []
    slots = 4 if deeper else 2
    for off in range(admin + 24, admin + BS, 8):
        base, occupied = struct.unpack_from(">2I", image, off)
        if not base:
            continue
        for bit in range(32):
            mask = 1 << (31 - bit)
            if occupied & mask:
                continue
            chosen.append(base + bit)
            occupied |= mask
            put(image, off + 4, occupied)
            if len(chosen) == slots:
                break
        if len(chosen) == slots:
            break
    assert len(chosen) == slots and count >= 2
    seal(image, admin, variant)
    records = bytes(image[tree + 16:tree + 16 + count * stride])
    image[tree + 12:tree + BS] = bytes(BS - 12)
    struct.pack_into(">HBB", image, tree + 12, 2, 0, 8)
    sizes = count // 2, count - count // 2
    pos = 0
    for i, (block, entries) in enumerate(zip(chosen[:2], sizes)):
        off = start + block * BS
        image[off:off + BS] = bytes(BS)
        image[off:off + 4] = b"BNDC"
        put(image, off + 8, block)
        struct.pack_into(">HBB", image, off + 12, entries, 1, stride)
        group = records[pos:pos + entries * stride]
        image[off + 16:off + 16 + len(group)] = group
        seal(image, off, variant)
        key = word(group, 0) if i else 0
        if deeper:
            branch = chosen[2 + i]
            node = start + branch * BS
            image[node:node + BS] = bytes(BS)
            image[node:node + 4] = b"BNDC"
            put(image, node + 8, branch)
            struct.pack_into(">HBBII", image, node + 12, 1, 0, 8, key, block)
            seal(image, node, variant)
            block = branch
        struct.pack_into(">2I", image, tree + 16 + i * 8, key, block)
        pos += len(group)
    seal(image, tree, variant)
    return chosen[:2]


def derive(original, branched, cutoff=CUTOFF, deeper=False):
    image = bytearray(original)
    assert image[:4] == b"RDSK"
    part = word(image, 28) * BS
    assert image[part:part + 4] == b"PART"
    start = word(image, part + 164) * word(image, part + 140) * word(image, part + 148) * BS
    variant = word(image, start) & 255
    assert variant in (0, 2)
    assert word(image, start + 48) > cutoff + 64
    bitmap, root_obj, extent = (word(image, start + p) for p in (96, 104, 108))
    tree = start + extent * BS
    stride = 16 if variant == 2 else 14
    assert image[tree + 14:tree + 16] == bytes((1, stride))
    count = int.from_bytes(image[tree + 12:tree + 14], "big")
    record = tree + 16 + (count - 1) * stride
    old, following, owner = struct.unpack_from(">3I", image, record)
    length = int.from_bytes(image[record + 12:record + stride], "big")
    assert following == 0 and owner & 0x80000000 and 16 < length <= 128 and old + length < cutoff
    ident = owner & 0x7FFFFFFF
    todo = [word(image, start + root_obj * BS + 40)]
    seen, name = set(), None
    while todo:
        head = todo.pop()
        if not head:
            continue
        assert head not in seen
        seen.add(head)
        block = start + head * BS
        assert image[block:block + 4] == b"OBJC"
        offset = block + 24
        while offset + 30 < block + BS and word(image, offset + 4):
            names = offset + (27 if variant == 2 else 25)
            end = image.index(0, names, block + BS)
            comment = image.index(0, end + 1, block + BS)
            if image[names - 1] & 128:
                todo.append(word(image, offset + 16))
            elif word(image, offset + 4) == ident:
                assert name is None and word(image, offset + 12) == old
                name = image[names:end].decode("latin1")
                put(image, offset + 12, cutoff - 10)
                seal(image, block, variant)
            offset = (comment + 2) & ~1
        todo.append(word(image, block + 16))
    assert name
    new = cutoff - 10
    touched = set()
    for first, expect_free in ((old, False), (new, True)):
        for b in range(first, first + length):
            page = start + (bitmap + b // COVERAGE) * BS
            off, bit = divmod(b % COVERAGE, 8)
            mask = 128 >> bit
            assert bool(image[page + 12 + off] & mask) == expect_free
            image[page + 12 + off] ^= mask
            touched.add(page)
    for page in touched:
        seal(image, page, variant)
    begin, end = start + old * BS, start + (old + length) * BS
    payload = image[begin:end]
    assert len(set(payload)) > 1, "The fixture payload must be identifiable"
    image[start + new * BS:start + (new + length) * BS] = payload
    put(image, record, new)  # Highest physical key remains last in the leaf.
    seal(image, tree, variant)
    leaves = branch_fixture(image, start, tree, count, stride, variant, deeper) if branched or deeper else []
    return image, name, ident, new, length, hashlib.sha256(payload).hexdigest(), leaves


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("native_hdf", type=Path)
    parser.add_argument("--branched", action="store_true")
    parser.add_argument("--deeper", action="store_true", help="create a three-level extent tree")
    args = parser.parse_args()
    original = args.native_hdf.read_bytes()
    source_digest = hashlib.sha256(original).hexdigest()
    clone, name, ident, new, length, payload_digest, leaves = derive(original, args.branched, deeper=args.deeper)
    if leaves:
        print(f"Fixed branch leaf blocks: {leaves}.", flush=True)
    with tempfile.TemporaryDirectory() as folder:
        hdf = Path(folder) / "tail-fixture.hdf"
        hdf.write_bytes(clone)
        print(f"{name} (object {ident}): {length} blocks at {new}, SHA-256 {payload_digest}.", flush=True)
        proof = subprocess.run([args.runner.resolve(), "--sfs-shrink-proof", hdf, str(CUTOFF)],
                               check=True, capture_output=True, text=True)
        print(proof.stdout, end="")
        assert f"Object {ident}: payload at {new} ->" in proof.stdout
        assert "1 moved extents, 8000 blocks" in proof.stdout
        assert ("leaves=2" if leaves else "leaves=1") in proof.stdout
        assert hdf.read_bytes() == clone
    assert args.native_hdf.read_bytes() == original
    print(f"Native input and derived HDF unchanged; original SHA-256 {source_digest}.")


if __name__ == "__main__":
    main()
