"""Relocate known disposable fixtures for stock-controller WinUAE QA."""
import hashlib
from pathlib import Path
import struct
import sys

SECTOR = 512
OLD_FIRST = 16
FIRST = 512
TOTAL = 1008
MARKER = b"DOLLY-WINUAE-STOCK-TEST-ONLY-08b96e5a89\0"
KNOWN = {
    "quick.hdf": "5c3e17157b7b3e0314a6de775fb3cc1353d08dd44f955a705114735c2d3cedb7",
    "expected.hdf": "c71845fc846a8242eb881c19aaf324e084764f17b06e8118a1da8801758b6311",
    "stopped.hdf": "7c44a059a1ed6fd425aad9624dc2efd0c436b2d5a569ce995c6d92c43ba2a7c6",
}


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def patch(blob, sector, fields):
    at = sector * SECTOR
    words = list(struct.unpack_from(">128I", blob, at))
    assert words[1] == 64 and sum(words[:64]) % 2**32 == 0
    for i, value in fields.items():
        words[i] = value
    words[2] = 0
    words[2] = -sum(words[:64]) % 2**32
    struct.pack_into(">128I", blob, at, *words)


def relocate(raw):
    assert len(raw) == 272 * SECTOR
    assert raw[:4] == b"RDSK"
    assert all(raw[i * SECTOR : i * SECTOR + 4] == b"PART" for i in [1, 2])
    blob = bytearray(TOTAL * SECTOR)
    blob[: OLD_FIRST * SECTOR] = raw[: OLD_FIRST * SECTOR]
    blob[FIRST * SECTOR : (FIRST + 256) * SECTOR] = raw[OLD_FIRST * SECTOR :]
    patch(blob, 0, {16: TOTAL // 16, 34: FIRST // 16, 35: TOTAL // 16 - 1})
    patch(blob, 1, {5: 2, 41: 32, 42: 39})
    patch(blob, 2, {5: 2, 41: 40, 42: 47})
    assert not any(blob[15 * SECTOR : 16 * SECTOR])
    blob[15 * SECTOR : 15 * SECTOR + len(MARKER)] = MARKER
    return blob


def main():
    source, stopped, destination = map(Path, sys.argv[1:])
    images = {
        "quick.hdf": (source / "quick.hdf").read_bytes(),
        "expected.hdf": (source / "expected.hdf").read_bytes(),
        "stopped.hdf": stopped.read_bytes(),
    }
    restored = {name: relocate(raw) for name, raw in images.items() if digest(raw) == KNOWN[name]}
    if len(restored) != len(KNOWN):
        raise SystemExit("Incorrect WinUAE fixture: " + repr({k: digest(v) for k, v in images.items()}))
    reference = (source / "reference.hdf").read_bytes()
    assert len(reference) == 128 * SECTOR and reference[:4] == b"DOS\x01"
    destination.mkdir(parents=True, exist_ok=True)
    for name, raw in {**restored, "reference.hdf": reference}.items():
        with (destination / name).open("xb") as file:
            file.write(raw)
        print(name, digest(raw))


if __name__ == "__main__":
    main()
