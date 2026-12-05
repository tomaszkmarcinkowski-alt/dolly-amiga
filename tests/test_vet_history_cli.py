"""Model a metadata-only format followed by reuse of one old data block."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

BLOCK = 512
ROOT = 64
OLD_HDR = 80
LIVE_HDR = 67
OLD_MAP = 66
NEW_MAP = 65
OLD_DATA = (65, 68, 84, 85)
LIVE_DATA = (68,)
COUNT = 128
WORDS = struct.Struct(">128I")


def put(image, index, entries, checksum=5, name=None):
    words = [0] * 128
    for at, val in entries.items():
        words[at] = val
    if name:
        field = (bytes([len(name)]) + name).ljust(32, b"\0")
        words[108:116] = struct.unpack(">8I", field)
    words[checksum] = (-sum(words)) & 0xFFFFFFFF
    WORDS.pack_into(image, index * BLOCK, *words)


def root_and_map(image, map_block, header, allocated):
    put(image, ROOT, {0: 2, 3: 72, 6: header, 78: 0xFFFFFFFF, 79: map_block, 127: 1})
    bits = {}
    for sector in range(2, COUNT):
        if sector not in allocated:
            i = 1 + (sector - 2) // 32
            bits[i] = bits.get(i, 0) | 1 << ((sector - 2) % 32)
    put(image, map_block, bits, checksum=0)


def file_header(image, header, name, pointers):
    fields = {0: 2, 1: header, 2: len(pointers), 4: pointers[0],
              81: len(pointers) * BLOCK, 125: ROOT, 127: 0xFFFFFFFD}
    fields.update({77 - i: p for i, p in enumerate(pointers)})
    put(image, header, fields, name=name)


def read_cmd(executable, image, mode="UNDELETE"):
    before = hashlib.sha256(image.read_bytes()).digest()
    p = subprocess.run([executable, f"FROM={image}", mode], capture_output=True,
                       text=True, timeout=15)
    assert hashlib.sha256(image.read_bytes()).digest() == before
    return p


def main():
    before = bytearray(COUNT * BLOCK)
    struct.pack_into(">3I", before, 0, 0x444F5301, 0, ROOT)
    file_header(before, OLD_HDR, b"old-file", OLD_DATA)
    for sector in OLD_DATA:
        before[sector * BLOCK:(sector + 1) * BLOCK] = bytes([sector]) * BLOCK
    root_and_map(before, OLD_MAP, OLD_HDR, {ROOT, OLD_MAP, OLD_HDR, *OLD_DATA})
    after = before.copy()
    file_header(after, LIVE_HDR, b"current-file", LIVE_DATA)
    after[68 * BLOCK:69 * BLOCK] = b"R" * BLOCK
    root_and_map(after, NEW_MAP, LIVE_HDR, {ROOT, NEW_MAP, LIVE_HDR, 68, 85})
    assert before[OLD_HDR * BLOCK:(OLD_HDR + 1) * BLOCK] == after[OLD_HDR * BLOCK:(OLD_HDR + 1) * BLOCK]
    assert before[NEW_MAP * BLOCK:(NEW_MAP + 1) * BLOCK] != after[NEW_MAP * BLOCK:(NEW_MAP + 1) * BLOCK]
    assert before[84 * BLOCK:85 * BLOCK] == after[84 * BLOCK:85 * BLOCK]
    with tempfile.TemporaryDirectory() as d:
        path = Path(d)
        old = path / "before format.adf"
        new = path / "after format.adf"
        old.write_bytes(before)
        new.write_bytes(after)
        old_run = read_cmd(sys.argv[1], old)
        new_run = read_cmd(sys.argv[1], new)
        assert old_run.returncode == 0 and "candidates=0" in old_run.stdout, old_run
        assert new_run.returncode == 0 and "candidates=1" in new_run.stdout, new_run
        assert 'Unlinked candidate "old-file": header 80' in new_run.stdout, new_run
        assert ("Current metadata: 1; current file data: 1; allocated without known owner: 1; "
                "free: 1 (OFS structure matches: 0)") in new_run.stdout, new_run
        for entry in ("Data #1: volume block 65 = current metadata",
                      "Data #2: volume block 68 = current file data",
                      "Data #3: volume block 84 = free, content unverified",
                      "Data #4: volume block 85 = allocated, no verified owner"):
            assert entry in new_run.stdout, new_run
        assert "Historical payload bytes are not verified." in new_run.stdout
        assert "Undelete results (inferred paths; nothing written):\nold-file (2048 bytes; block 80)" in new_run.stdout
        legacy = read_cmd(sys.argv[1], new, "HISTORY")
        assert legacy.returncode == 0 and legacy.stdout == new_run.stdout
        print(new_run.stdout, end="")


if __name__ == "__main__":
    main()
