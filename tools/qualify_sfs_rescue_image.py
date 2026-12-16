#!/usr/bin/env python3
"""Feasibility test: guarded SFS export -> new DOS/1 RDB HDF using amitools."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys


SECTOR = 512
SOURCE_START = 512
SOURCE_BLOCKS = 15872
NAME = "Marker.bin.unverified"


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(argv, log, *, success=True, evidence=None):
    command = [str(x) for x in argv]
    res = subprocess.run(command, capture_output=True, text=True, timeout=60)
    content = res.stdout + res.stderr
    log.write_text(content)
    if (res.returncode == 0) != success or (evidence and evidence not in content):
        raise SystemExit(f"Unexpected result for {command}: see {log}")


def rootless_fixture(source):
    image = source.read_bytes()
    # Fixtures are the known 8 MiB RDB images from the existing rootless QA.
    # The assertions below intentionally reject unrelated inputs.
    if len(image) != (SOURCE_START + SOURCE_BLOCKS) * SECTOR or image[:4] != b"RDSK":
        raise SystemExit(f"Unexpected test geometry: {source}")
    for block in (0, SOURCE_BLOCKS - 1):
        off = (SOURCE_START + block) * SECTOR
        if any(image[off : off + SECTOR]):
            raise SystemExit(f"Endpoint root was not erased in {source}")
    return image


def mutation(original, target, variant, case):
    image = bytearray(original)
    block = 34 if case == "conflict" else 120
    off = (SOURCE_START + block) * SECTOR
    page = bytearray(image[off : off + SECTOR])
    if case == "conflict":
        # The verified marker's first allocated data block is 38.
        if page[:4] != b"BTMP" or page[12 + 38 // 8] & (128 >> (38 % 8)):
            raise SystemExit("Unexpected allocation page in conflict fixture")
        page[12 + 38 // 8] |= 128 >> (38 % 8)
    else:
        # A second valid-looking object-index root is competing evidence.
        # This occupies a known free test block but does not touch the live index.
        map_offset = (SOURCE_START + 34) * SECTOR
        if any(page) or not image[map_offset + 12 + block // 8] & (128 >> (block % 8)):
            raise SystemExit("Expected an empty, free sector for the competing index")
        begin = (SOURCE_START + 7) * SECTOR
        page = bytearray(image[begin : begin + SECTOR])
        if page[:4] != b"NDC " or struct.unpack_from(">I", page, 12)[0] != 1:
            raise SystemExit("Expected the fixture's leftmost object-index anchor")
        struct.pack_into(">I", page, 8, block)
    struct.pack_into(">I", page, 4, 0)
    checksum = (-sum(struct.unpack(">128I", page)) - (2 if variant == 2 else 1)) & 0xFFFFFFFF
    struct.pack_into(">I", page, 4, checksum)
    image[off : off + SECTOR] = page
    target.write_bytes(image)
    target.chmod(0o444)


def qualification(vet, source, reference, variant, outdir):
    outdir.mkdir()
    rdbtool = [sys.executable, "-m", "amitools.tools.rdbtool"]
    xdftool = [sys.executable, "-m", "amitools.tools.xdftool"]
    original = rootless_fixture(source)
    before = hashlib.sha256(original).hexdigest()

    def export(image, target, *, success=True, evidence=None, log):
        run([vet, f"FROM={image}", "SFSEXPORT", "PARTITION=1", "CONTAINER=8",
             "NAME=Marker.bin", f"TO={target}"], log, success=success, evidence=evidence)

    payload = outdir / NAME
    export(source, payload, evidence="Exported UNVERIFIED", log=outdir / "export.log")
    if payload.read_bytes() != reference.read_bytes():
        raise SystemExit("Recovered source payload did not match the independent reference")

    refused = {}
    for case, evidence in (
        ("conflict", "bitmap marks indexed file data as free"),
        ("ambiguous", "competing or conflicting object index anchors"),
    ):
        negative = outdir / f"{case}.hdf"
        mutation(original, negative, variant, case)
        negative_hash = sha(negative)
        rejected = outdir / f"{case}.unverified"
        log = outdir / f"{case}.log"
        export(negative, rejected, success=False, evidence=evidence, log=log)
        if rejected.exists() or rejected.with_suffix(".unverified.partial").exists():
            raise SystemExit(f"Refusal unexpectedly left an output for {case}")
        if sha(negative) != negative_hash:
            raise SystemExit(f"Refusal unexpectedly modified {negative}")
        refused[case] = negative_hash
        negative.unlink()

    image = outdir / f"SFS{variant}-rescue-DOS1.hdf"
    run(rdbtool + [image, "create", "chs=128,4,32", "+", "init", "rdb_cyls=4",
                   "+", "add", "start=4", "end=127", f"name=Rescue{variant}", "dostype=DOS1"],
        outdir / "rdb.log", evidence="(4, 127) DOS1")
    run(xdftool + [image, "format", f"SFS{variant}Rescue", "DOS1", "+",
                   "makedir", "Recovered", "+", "write", payload, f"Recovered/{NAME}"],
        outdir / "write.log")
    image_hash = sha(image)
    reread = outdir / "reread.unverified"
    run(xdftool + ["-r", image, "open", "part=0", "+", "read", f"Recovered/{NAME}", reread,
                   "+", "fsck"], outdir / "reread.log", evidence="Filesystem is clean")
    if reread.read_bytes() != reference.read_bytes():
        raise SystemExit("Fresh HDF readback did not match the independent reference")
    if sha(source) != before or sha(image) != image_hash:
        raise SystemExit("A read-only check unexpectedly changed its input")
    return {"source_before_and_after_sha256": before, "output_hdf_sha256": image_hash,
            "payload_bytes": reread.stat().st_size, "payload_sha256": sha(reread),
            "refused_sources_sha256": refused}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vet", type=Path, help="host dolly-vet binary")
    parser.add_argument("fixtures", type=Path, help="directory with the existing SFS0/SFS2-rootless.hdf fixtures")
    parser.add_argument("reference0", type=Path, help="known original Marker.bin from the SFS/0 fixture")
    parser.add_argument("reference2", type=Path, help="known original Marker.bin from the SFS/2 fixture")
    parser.add_argument("output", type=Path, help="new directory for generated test images and logs")
    args = parser.parse_args()
    args.output.mkdir()
    results = {}
    for variant, reference in ((0, args.reference0), (2, args.reference2)):
        results[f"SFS/{variant}"] = qualification(
            args.vet.resolve(), args.fixtures / f"SFS{variant}-rootless.hdf", reference,
            variant, args.output / f"sfs{variant}",
        )
    evidence = json.dumps(results, indent=2) + "\n"
    (args.output / "summary.json").write_text(evidence)
    print(evidence, end="")


if __name__ == "__main__":
    main()
