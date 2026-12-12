"""No emulator/tool dependencies: exercise the raw FileDisk QA verifier."""
import binascii
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
BASE = 4
CAT = BASE * SECTOR


def put(buf, at, fmt, *values):
    struct.pack_into(">" + fmt, buf, at, *values)


def fixture(suite, indexes=(9, 0, 3, 5, 1, 2, 8, 7, 4, 6)):
    rows = json.loads((suite / "manifest.json").read_text(encoding="utf-8"))["tests"]
    # Deliberately non-alphabetic order: this verifier reports stored order,
    # and must not apply its own collation to find the test files.
    image = bytearray(32 * SECTOR)
    mdb = 2 * SECTOR
    image[mdb:mdb+2] = b"BD"
    put(image, mdb+18, "HI", 24, SECTOR)
    put(image, mdb+28, "H", BASE)
    put(image, mdb+146, "IHH", 4 * SECTOR, 0, 4)
    image[CAT+8] = 1
    put(image, CAT+20, "IIIH", len(rows), 1, 3, SECTOR)
    for leaf in range(1, 4):
        subset = indexes[(leaf-1)*4:leaf*4]
        at = CAT + leaf*SECTOR
        put(image, at, "IIBBH", leaf+1 if leaf<3 else 0, leaf-1, 0xFF, 1, len(subset))
        cursor = 14
        for n, i in enumerate(subset):
            row = rows[i]
            name = bytes.fromhex(row["mac_ce_hex"])
            macbinary = (suite / row["file"]).read_bytes()
            assert macbinary[2:2+macbinary[1]] == name
            assert binascii.crc_hqx(macbinary[:124], 0) == struct.unpack_from(">H", macbinary, 124)[0]
            length = struct.unpack_from(">I", macbinary, 83)[0]
            data = macbinary[128:128+length]
            assert hashlib.sha256(data).hexdigest() == row["data_sha256"]
            block = 4+i
            dp = (BASE+block)*SECTOR
            image[dp:dp+length] = data
            put(image, at+SECTOR-2*(n+1), "H", cursor)
            k = at+cursor
            put(image, k, "BBIB", 6+len(name), 0, 2, len(name))
            image[k+7:k+7+len(name)] = name
            v = k + ((8+len(name)) & ~1)
            image[v] = 2
            put(image, v+26, "I", length)
            put(image, v+74, "HH", block, 1)
            cursor = v+102-at
        put(image, at+SECTOR-2*(len(subset)+1), "H", cursor)
    return image, [rows[i]["name"] for i in indexes]


if __name__ == "__main__":
    tool = [sys.executable, "-X", "utf8", str(Path(__file__).with_name("prepare_hfs_classic_name_qa.py"))]
    with tempfile.TemporaryDirectory() as temp:
        suite, image = Path(temp)/"suite", Path(temp)/"test.hfv"
        subprocess.run(tool + ["prepare", str(suite)], check=True)
        clean, order = fixture(suite)

        def check(data, expected, ok=False):
            image.write_bytes(data)
            r = subprocess.run(tool + ["image-check", str(suite), str(image)],
                               capture_output=True, encoding="utf-8")
            assert (r.returncode, expected in r.stdout+r.stderr) == (0 if ok else 1, True), r
            assert image.read_bytes() == data

        check(clean, "Verified 10 exact filenames and data forks over 3 catalog leaves.", True)
        check(clean, "On-disk order: " + ", ".join(order), True)
        bad = bytearray(clean)
        bad[(BASE+4)*SECTOR] ^= 1
        check(bad, "incorrect data forks: QA-A")
        bad = bytearray(clean)
        bad[CAT+SECTOR+14+7] = ord("X")
        check(bad, "missing exact root filenames: QA-Ż")
        bad = bytearray(clean)
        put(bad, CAT+SECTOR, "I", 1)
        check(bad, "invalid or excessive catalog leaf chain")
        bad = bytearray(clean)
        bad[2*SECTOR+124:2*SECTOR+126] = b"H+"
        check(bad, "expected a flat HFS Standard FileDisk")


        reference = Path(temp)/"reference.hfv"
        reference.write_bytes(clean)
        cmd = tool + ["compare-order", str(suite), str(reference), str(image)]
        image.write_bytes(clean)
        result = subprocess.run(cmd, check=True, capture_output=True, encoding="utf-8")
        assert "45 pairwise orderings" in result.stdout, result
        reordered, _ = fixture(suite, (0, 9, 3, 5, 1, 2, 8, 7, 4, 6))
        image.write_bytes(reordered)
        result = subprocess.run(cmd, capture_output=True, encoding="utf-8")
        assert result.returncode == 1 and "catalog order differs at entry 1" in result.stderr, result
        assert image.read_bytes() == reordered and reference.read_bytes() == clean
