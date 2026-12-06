"""Generate disposable FFS images and check the bounded chain walker."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


BLOCKS, ROOT, MAP, MAP2, HEADER = 4608, 2304, 2305, 2306, 2307
SECTOR, CAP = 512, 4097
WORDS = struct.Struct(">128I")


def tag(image, sector, fields, checksum=5, name=b"", long_name=False):
    words = [0] * 128
    for i, v in fields.items():
        words[i] = v
    if name and long_name:
        words[82:110] = struct.unpack(">28I", (bytes([len(name)]) + name).ljust(112, b"\0"))
    elif name:
        words[108:116] = struct.unpack(">8I", (bytes([len(name)]) + name).ljust(32, b"\0"))
    words[checksum] = (-sum(words)) & 0xFFFFFFFF
    WORDS.pack_into(image, sector * SECTOR, *words)


def fixture(path, dostype, mode):
    image = bytearray(BLOCKS * SECTOR)
    struct.pack_into(">3I", image, 0, 0x444F5300 | dostype, 0, ROOT)
    size = CAP * SECTOR + (1 if mode == "over" else 0)
    name = deleted_name(dostype)
    count = (size + SECTOR - 1) // SECTOR
    exts = list(range(HEADER + 1, HEADER + 1 + (count - 1) // 72))
    refs = [b for b in range(2, BLOCKS) if b not in {ROOT, MAP, MAP2, HEADER, *exts}][:count]
    # Noncontiguous logical order exposes any accidental sorting of data.
    refs[::2] = reversed(refs[::2])
    if mode == "duplicate":
        refs[-1] = refs[0]
    occupied = {ROOT, MAP, MAP2}
    if mode == "occupied":
        occupied.add(exts[-1])
    tag(image, ROOT, {0: 2, 3: 72, 78: 0xFFFFFFFF, 79: MAP, 80: MAP2, 127: 1}, name=b"LongFFS")
    bits = [{}, {}]
    for b in range(2, BLOCKS):
        if b not in occupied:
            page, offset = divmod(b - 2, 127 * 32)
            j, bit = divmod(offset, 32)
            bits[page][j + 1] = bits[page].get(j + 1, 0) | 1 << bit
    tag(image, MAP, bits[0], checksum=0)
    tag(image, MAP2, bits[1], checksum=0)
    for i, block in enumerate([HEADER, *exts]):
        group = refs[i * 72 : (i + 1) * 72]
        link = exts[i] if i < len(exts) else (exts[0] if mode == "cycle" else 0)
        owner = ROOT if i == 0 else HEADER
        fields = {0: 16 if i else 2, 1: block, 2: len(group),
                  125: owner, 126: link, 127: 0xFFFFFFFD}
        if i == 0:
            fields.update({4: refs[0], 81: size})
        fields.update({77 - j: b for j, b in enumerate(group)})
        tag(image, block, fields, name=name if i == 0 else b"", long_name=dostype == 7)
    expected = []
    for i, b in enumerate(refs):
        data = bytes(((i * 43) ^ (i >> 3) ^ (j * 17) ^ (i >> 8)) & 255 for j in range(SECTOR))
        expected.append(data)
        image[b * SECTOR : (b + 1) * SECTOR] = data
    path.write_bytes(image)
    return b"".join(expected)[:size]


def deleted_name(dostype):
    return b"long-ffs.bin" if dostype != 7 else b"Long-name FFS recovery beyond the old one MiB limit.bin"


def check(executable, recover):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for dos in (1, 3, 5, 7):
            for mode in ("full", "over", "occupied", "cycle", "duplicate"):
                path = root / f"long-dos{dos}-{mode}.hdf"
                expected = fixture(path, dos, mode)
                before = hashlib.sha256(path.read_bytes()).digest()
                run = subprocess.run([executable, f"FROM={path}", "UNDELETE"],
                                     capture_output=True, text=True, timeout=10)
                assert run.returncode == 0, run.stderr
                assert hashlib.sha256(path.read_bytes()).digest() == before
                assert 'candidates=1' in run.stdout
                assert 'Unlinked candidate "' + deleted_name(dos).decode() + '"' in run.stdout
                count = CAP + (mode == "over") if mode in ("full", "over") else 0
                assert f"{count} data blocks" in run.stdout
                if count:
                    assert f"Data #{count}:" in run.stdout
                    reference = root / "expected.bin"
                    reference.write_bytes(expected)
                    subprocess.run([recover, str(path), str(reference)], check=True, timeout=10)
                    assert hashlib.sha256(path.read_bytes()).digest() == before
                else:
                    assert "Data #1:" not in run.stdout


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--fixtures":
        dest = Path(sys.argv[2])
        dest.mkdir(parents=True, exist_ok=True)
        for dos in (1, 3, 5, 7):
            data = fixture(dest / f"long-dos{dos}-full.hdf", dos, "full")
            if dos == 1:
                (dest / "expected-long-ffs.bin").write_bytes(data)
        fixture(dest / "long-dos1-occupied.hdf", 1, "occupied")
        fixture(dest / "long-dos1-over.hdf", 1, "over")
    else:
        check(sys.argv[1], sys.argv[2])
