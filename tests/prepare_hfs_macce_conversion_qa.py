"""Generate a disposable HFS+ conversion input with the 68k probe already on it."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import unicodedata

from build_hfs_classic_name_probe import build
from prepare_hfs_classic_name_qa import image_check, prepare
from test_hfs_plus_catalog import key, thread, write

BLOCK = 4096
VOLUME = "DollyNameQA"


def make_input(suite, probe):
    rows = json.loads((suite / "manifest.json").read_text(encoding="utf-8"))["tests"]
    files = []
    for row in rows:
        mb = (suite / row["file"]).read_bytes()
        n = struct.unpack_from(">I", mb, 83)[0]
        payload = mb[128:128+n]
        if hashlib.sha256(payload).hexdigest() != row["data_sha256"]:
            raise ValueError("fixture payload changed")
        files.append((unicodedata.normalize("NFD", row["name"]), b"TEXTttxt", payload, b""))
    app = probe.read_bytes()
    rs = struct.unpack_from(">I", app, 87)[0]
    if app[65:73] != b"APPLDoQA" or not 0 < rs <= len(app)-128:
        raise ValueError("unexpected MacBinary app")
    files.append(("Dolly Name Probe", b"APPLDoQA", b"", app[128:128+rs]))
    files.sort(key=lambda f: f[0].casefold())

    # Contiguous one-extent source forks, allocated after the catalog.
    # This fixture is intended for Dolly's bounded leaf-chain reader.
    leaf_count = 2+(len(files)+9)//10
    first_data = 4+leaf_count
    next_block = first_data
    forks = []
    records = []
    root = bytearray(88)
    write(root, 0, "HHII", 1, 0, len(files), 2)
    records += [key(1, VOLUME) + root, key(2, "") + thread(3, 1, VOLUME)]
    threads = []
    for i, (name, finder, data, resource) in enumerate(files, 16):
        rec = bytearray(248)
        write(rec, 0, "HHII", 2, 2, 0, i)
        rec[48:56] = finder
        for position, payload in ((88, data), (168, resource)):
            if payload:
                blocks = (len(payload)+BLOCK-1)//BLOCK
                write(rec, position, "Q4I", len(payload), BLOCK, blocks, next_block, blocks)
                forks.append((next_block, payload))
                next_block += blocks
        records.append(key(2, name) + rec)
        threads.append(key(i, "") + thread(4, 2, name))
    split = [records[:2]] + [records[i:i+10] for i in range(2,len(records),10)] + [threads]
    assert len(split) == leaf_count
    totals = next_block+4
    image = bytearray(totals*BLOCK)
    header = bytearray(512)
    write(header, 0, "HHI", 0x482b, 4, 0x100)
    write(header, 32, "IIIII", len(files), 0, BLOCK, totals, 3)
    write(header, 112, "Q4I", BLOCK, BLOCK, 1, 1, 1)
    write(header, 192, "Q4I", BLOCK, BLOCK, 1, 2, 1)
    write(header, 272, "Q4I", (1+leaf_count)*BLOCK, BLOCK, 1+leaf_count, 3, 1+leaf_count)
    image[1024:1536] = image[-1024:-512] = header
    for b in (*range(next_block), totals-1):
        image[BLOCK+b//8] |= 0x80>>(b%8)
    image[2*BLOCK+8] = image[3*BLOCK+8] = 1
    write(image, 2*BLOCK+10, "H", 3)
    write(image, 2*BLOCK+32, "HHII", BLOCK, 10, 1, 0)
    write(image, 3*BLOCK+10, "H", 3)
    write(image, 3*BLOCK+14, "HIIIIHHII", 1, 1, len(records)+len(threads), 1, leaf_count,
          BLOCK, 516, 1+leaf_count, 0)
    for i, group in enumerate(split, 1):
        at = (3+i)*BLOCK
        write(image, at, "IIBBH", i+1 if i<leaf_count else 0, i-1, 0xff, 1, len(group))
        cursor = 14
        for j, r in enumerate(group):
            write(image, at+BLOCK-2*(j+1), "H", cursor)
            assert cursor+len(r) <= BLOCK-2*(len(group)+1)
            image[at+cursor:at+cursor+len(r)] = r
            cursor += len(r)
        write(image, at+BLOCK-2*(len(group)+1), "H", cursor)
    for block, payload in forks:
        image[block*BLOCK:block*BLOCK+len(payload)] = payload
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("image_tool")
    parser.add_argument("m68k_tool_prefix")
    a = parser.parse_args()
    a.output.mkdir()
    suite = a.output/"suite"
    prepare(suite, mixed=True)
    probe = a.output/"probe.bin"
    build(suite/"manifest.json", a.m68k_tool_prefix, probe)
    src, dst = a.output/"source-plus.hfv", a.output/"dolly-macce.hfv"
    src.write_bytes(make_input(suite, probe))
    before = hashlib.sha256(src.read_bytes()).digest()
    subprocess.run([a.image_tool, "qa-convert-hfs-standard-macce", str(src), str(dst), "2048"], check=True)
    subprocess.run([a.image_tool, "audit-hfs-owners", str(dst)], check=True)
    image_check(suite, dst)
    if before != hashlib.sha256(src.read_bytes()).digest():
        raise ValueError("HFS+ source changed")


if __name__ == "__main__":
    main()
