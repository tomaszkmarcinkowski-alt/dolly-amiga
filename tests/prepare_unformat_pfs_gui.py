"""Verify and stage disposable PFS/3 native Quick Format fixtures."""
import argparse
import hashlib
from pathlib import Path

SHA256 = (
    "80598f8af6be3938b0b2c4a74e3ce79bf146757750253c29ca0195660afe95ec",
    "785ca4cb8c980fb684e3233c9b3de79d3113a20a6a5ac3f91b0e7a896d02a0b0",
    "fdb24468d1fd7c7c5b379654ce99f34d74a162b6b1c4d12f917bce29ea4be10b",
)
SECTOR = 512
BOOT = 512 * SECTOR
SIZE = 8650752


def changed(a, b):
    return [i for i in range(len(a) // SECTOR)
            if a[i * SECTOR:(i + 1) * SECTOR] != b[i * SECTOR:(i + 1) * SECTOR]]


def prepare(quick, reference, settled):
    if any(len(x) != SIZE for x in (quick, reference, settled)):
        raise ValueError("Unexpected image size")
    if tuple(hashlib.sha256(x).hexdigest() for x in (quick, reference, settled)) != SHA256:
        raise ValueError("Unexpected fixture digest")
    if any(x[BOOT:BOOT + 4] != b"PFS\x01" or x[704:708] != b"PFS\x03"
           for x in (quick, reference, settled)):
        raise ValueError("Unexpected RDB or boot DosType")
    if changed(quick, settled) != [514, 515, 538]:
        raise ValueError("Unexpected PFS handler write set")
    if changed(settled, reference) != [514, 515, 516, 530, 532, 534, 536, 538, 554]:
        raise ValueError("Unexpected Unformat write set")
    return quick, reference, settled


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("quick", "reference", "settled", "directory"):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    outputs = prepare(*(path.read_bytes() for path in (args.quick, args.reference, args.settled)))
    args.directory.mkdir()
    for name, result in zip(("quick.hdf", "reference.hdf", "settled.hdf"), outputs):
        with (args.directory / name).open("xb") as f:
            f.write(result)
