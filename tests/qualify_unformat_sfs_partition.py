"""Run guarded SFS Unformat on native Quick Format data with a second PART.

The executable writes to a host memory mock, never to the supplied HDFs.
The generated neighbor contains an unchanged canary, not a mounted filesystem.
"""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from qualify_unformat_sfs_native import CASES, DIFFS, NAMES

SECTOR = 512
END = 0xFFFFFFFF


def get(data, off):
    return struct.unpack_from(">I", data, off)[0]


def put(data, off, value):
    struct.pack_into(">I", data, off, value & END)


def checksum(data, off):
    words = get(data, off + 4)
    assert 8 <= words <= 128
    put(data, off + 8, 0)
    put(data, off + 8, -sum(struct.unpack_from(f">{words}I", data, off)))


def with_neighbor(raw):
    target = get(raw, 28) * SECTOR
    neighbor = get(raw, 132) * SECTOR
    assert raw[:4] == b"RDSK" and raw[target:target + 4] == b"PART"
    assert get(raw, target + 16) == END and neighbor > target
    assert not any(raw[neighbor:neighbor + SECTOR])
    cylinder = get(raw, target + 140) * get(raw, target + 148) * SECTOR
    cylinders = len(raw) // cylinder
    assert cylinder > SECTOR and cylinders * cylinder == len(raw)
    assert get(raw, target + 168) == cylinders - 1
    disk = bytearray(raw)
    disk.extend(bytes(cylinder))
    disk[len(raw):len(raw) + 8] = b"CANARY\r\n"
    disk[neighbor:neighbor + SECTOR] = disk[target:target + SECTOR]
    disk[neighbor + 36:neighbor + 68] = b"\x08Neighbor" + bytes(23)
    put(disk, neighbor + 16, target // SECTOR)
    put(disk, neighbor + 164, cylinders)
    put(disk, neighbor + 168, cylinders)
    disk[neighbor + 192:neighbor + 196] = b"DOS\x01"
    checksum(disk, neighbor)
    put(disk, 28, neighbor // SECTOR)
    put(disk, 64, cylinders + 1)
    put(disk, 140, cylinders)
    checksum(disk, 0)
    return disk


def main():
    test, source = map(lambda s: Path(s).resolve(), sys.argv[1:])
    for tag in CASES:
        files = [source / tag / n for n in NAMES[:2]]
        before, quick = [p.read_bytes() for p in files]
        assert [hashlib.sha256(b).hexdigest() for b in (before, quick)] == list(CASES[tag][:2])
        old, current = [with_neighbor(b) for b in (before, quick)]
        assert [off // SECTOR for off in range(0, len(old), SECTOR)
                if old[off:off + SECTOR] != current[off:off + SECTOR]] == DIFFS
        with tempfile.TemporaryDirectory(prefix=f"dolly-{tag}-part2-") as tmp:
            root = Path(tmp)
            (root / "quick.hdf").write_bytes(current)
            (root / "before.hdf").write_bytes(old)
            subprocess.run([test, root / "quick.hdf", root / "before.hdf", "2"], check=True)
            assert (root / "quick.hdf").read_bytes() == current
            assert (root / "before.hdf").read_bytes() == old
        assert [p.read_bytes() for p in files] == [before, quick]
        print(f"{tag}: PART #2 guarded in-memory Apply, cold Resume and Undo; PART #1 unchanged.", flush=True)


if __name__ == "__main__":
    main()
