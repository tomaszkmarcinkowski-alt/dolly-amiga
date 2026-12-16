"""Generate disposable full-RDB test pairs from clean native SFS HDFs."""
import argparse
import hashlib
from pathlib import Path
import struct

from qualify_sfs_shrink_projection import BS, derive, put, word


def seal_rdb_block(image, part):
    words = word(image, part + 4)
    assert 52 <= words <= 128
    put(image, part + 8, 0)
    put(image, part + 8, -sum(struct.unpack_from(f">{words}I", image, part)) & 0xFFFFFFFF)


def name_part(image, part, name):
    assert len(name) <= 31
    image[part + 36:part + 68] = (bytes((len(name),)) + name).ljust(32, b"\x00")
    put(image, part + 20, 2)  # PBFF_NOMOUNT: no source or target automount
    seal_rdb_block(image, part)


def pair(path, output, branched, neighbor, deeper=False):
    original = path.read_bytes()
    assert original[:4] == b"RDSK"
    part = word(original, 28) * BS
    assert original[part:part + 4] == b"PART" and word(original, part + 16) == 0xFFFFFFFF
    stride = word(original, part + 140) * word(original, part + 148)
    low, high = (word(original, part + n) for n in (164, 168))
    start = low * stride
    span = (high - low + 1) * stride
    cutoff = (8000 // stride) * stride
    assert 7000 <= cutoff < span - 64
    variant = word(original, start * BS) & 255
    assert variant in (0, 2) and word(original, part + 192) == 0x53465300 + variant
    image, fn, _, tail, blocks, digest, leaves = derive(original, branched, cutoff, deeper)
    source_name = f"SF{variant}SRC".encode()
    target_name = f"SF{variant}TGT".encode()
    name_part(image, part, source_name)
    target = bytearray(original)
    target[start * BS:] = b"\xc5" * (len(target) - start * BS) # target and outside sentinel
    put(target, part + 168, low + (cutoff // stride) - 1)
    if neighbor:
        last_used = word(target, 152)
        new_part = last_used + 1
        neighbor_at = new_part * BS
        assert new_part <= word(target, 132) < start
        assert not any(target[neighbor_at:neighbor_at + BS])
        target[neighbor_at:neighbor_at + BS] = target[part:part + BS]
        put(target, neighbor_at + 164, low + cutoff // stride)
        put(target, neighbor_at + 168, low + cutoff // stride)
        put(target, neighbor_at + 192, 0x444F5301)  # recognizable DOS/1 PART, sentinel payload
        name_part(target, neighbor_at, b"GUARD")
        put(target, part + 16, new_part)
        put(target, 152, new_part)
        seal_rdb_block(target, 0)
    name_part(target, part, target_name)
    for name, blob in ((source_name, image), (target_name, target)):
        dest = output / (name.decode() + ".hdf")
        with dest.open("xb") as f:
            f.write(blob)
        print(dest.name, hashlib.sha256(blob).hexdigest())
    print(f"SFS/{variant}: selected LBA {start}, {span} -> {cutoff} blocks. "
          f"{fn} at {tail}, {blocks} blocks, SHA-256 {digest}. Leaves: {leaves or 'flat'}.")
    assert path.read_bytes() == original


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("hdf", nargs="+", type=Path)
    parser.add_argument("--branched", action="store_true")
    parser.add_argument("--neighbor", action="store_true",
                        help="include an offline sentinel PART immediately after the destination")
    parser.add_argument("--deeper", action="store_true", help="create a three-level extent tree")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for path in args.hdf:
        pair(path, args.output, args.branched, args.neighbor, args.deeper)
