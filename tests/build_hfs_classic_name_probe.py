"""Build the read-only filename probe as a Classic 68k MacBinary II app.

The application creates one new result file on DollyNameQA. It never writes
to a sample or to the startup disk. A native run is needed to qualify it.
"""
import argparse
import binascii
import hashlib
import json
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

from prepare_hfs_classic_name_qa import macbinary


def assembly(rows):
    lines = [".text", ".balign 2", "entry:", "lea -160(%sp),%sp",
             "movea.l %sp,%a2", "lea 64(%a2),%a3",
             "move.l #0x444e5131,96(%a2)", "lea 100(%a2),%a4"]
    for i, row in enumerate(rows, 1):
        for suffix, field in enumerate(("mac_ce_hex", "query_hex")):
            lines += [f"lea name{i}_{suffix}(%pc),%a1", f"lea payload{i}(%pc),%a0",
                      "bsr.w probe", "move.w %d0,(%a4)+"]
    lines += """
    bsr.w clearpb
    lea resultname(%pc),%a1
    move.l %a1,18(%a2)
    .word 0xa008
    tst.w %d0
    bne.w done
    bsr.w clearpb
    lea resultname(%pc),%a1
    move.l %a1,18(%a2)
    move.b #2,27(%a2)
    .word 0xa000
    tst.w %d0
    bne.w done
    lea 96(%a2),%a1
    move.l %a1,32(%a2)
    move.l #44,36(%a2)
    .word 0xa003
    .word 0xa001
done:
    lea 160(%sp),%sp
    .word 0xa9f4

probe:
    move.l %a0,-(%sp)
    move.l %a1,-(%sp)
    bsr.w clearpb
    move.l (%sp)+,18(%a2)
    move.b #1,27(%a2)
    .word 0xa000
    tst.w %d0
    bne.s probe_done
    move.l %a3,32(%a2)
    move.l #31,36(%a2)
    .word 0xa002
    move.w %d0,-(%sp)
    .word 0xa001
    move.w (%sp)+,%d0
    tst.w %d0
    bne.s probe_done
    cmpi.l #31,40(%a2)
    bne.s mismatch
    movea.l (%sp),%a0
    movea.l %a3,%a1
    moveq #30,%d1
compare:
    cmpm.b (%a0)+,(%a1)+
    dbne %d1,compare
    bne.s mismatch
    moveq #0,%d0
    bra.s probe_done
mismatch:
    move.w #-30000,%d0
probe_done:
    addq.l #4,%sp
    rts
clearpb:
    movea.l %a2,%a0
    moveq #15,%d0
clearword:
    clr.l (%a0)+
    dbra %d0,clearword
    movea.l %a2,%a0
    rts
""".strip().splitlines()

    def record(label, data):
        lines.extend([label + ":", "    .byte " + ",".join(str(b) for b in data)])

    def pascal(label, data):
        record(label, bytes([len(data)]) + data)

    for i, row in enumerate(rows, 1):
        for suffix, field in enumerate(("mac_ce_hex", "query_hex")):
            pascal(f"name{i}_{suffix}", b"DollyNameQA:" + bytes.fromhex(row[field]))
        value = f"Dolly Classic filename test {i:02}\r".encode("ascii")
        if len(value) != 31 or hashlib.sha256(value).hexdigest() != row["data_sha256"]:
            raise ValueError(f"unexpected payload in manifest row {i}")
        record(f"payload{i}", value)
    pascal("resultname", b"DollyNameQA:Name probe results")
    return "\n".join(lines) + "\n"


def resource_fork(code):
    # Classic Segment Manager: A5 world, then one _LoadSeg jump-table entry.
    code0 = struct.pack(">IIIIHHHH", 40, 0, 8, 32, 0, 0x3F3C, 1, 0xA9F0)
    code1 = struct.pack(">HH", 0, 1) + code
    data = struct.pack(">I", len(code0)) + code0 + struct.pack(">I", len(code1)) + code1
    types = struct.pack(">H4sHH", 0, b"CODE", 1, 10)
    for i, offset in enumerate((0, len(code0) + 4)):
        types += struct.pack(">HhII", i, -1, offset, 0)
    header = struct.pack(">IIII", 256, 256 + len(data), len(data), 28 + len(types))
    resmap = header + struct.pack(">IHHHH", 0, 0, 0, 28, 28 + len(types)) + types
    return header.ljust(256, b"\0") + data + resmap


def build(manifest, prefix, output):
    rows = json.loads(manifest.read_text(encoding="utf-8"))["tests"]
    if len(rows) != 10:
        raise ValueError("the result format requires ten samples")
    with TemporaryDirectory(prefix="dolly-classic-probe-") as work:
        source, obj, raw = (Path(work) / x for x in ("probe.s", "probe.o", "probe.bin"))
        source.write_text(assembly(rows), encoding="ascii")
        subprocess.run([prefix + "as", "-m68000", "-o", str(obj), str(source)], check=True)
        subprocess.run([prefix + "objcopy", "-O", "binary", "-j", ".text", str(obj), str(raw)], check=True)
        code = raw.read_bytes()
    if not code or len(code) > 32767:
        raise ValueError("invalid code segment size")
    fork = resource_fork(code)
    h = bytearray(macbinary(b"Dolly Name Probe", b""))
    h[65:73] = b"APPLDoQA"
    struct.pack_into(">I", h, 87, len(fork))
    struct.pack_into(">H", h, 124, binascii.crc_hqx(h[:124], 0))
    with output.open("xb") as stream:
        stream.write(h + fork + bytes(-len(fork) % 128))


def decode(path):
    data = path.read_bytes()
    if len(data) != 44 or data[:4] != b"DNQ1":
        raise ValueError("missing or incomplete guest result")
    results = struct.unpack(">20h", data[4:])
    for name, exact, alternate in zip("AĄĆĘŁŃÓŚŹŻ", results[::2], results[1::2]):
        print(f"{name}: exact={exact}, alternate-case={alternate}")
    print("0 = expected payload; -30000 = payload mismatch; otherwise Mac OS status")
    return 0 if all(x == 0 for x in results) else 1


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    b = sub.add_parser("build")
    b.add_argument("manifest", type=Path)
    b.add_argument("tool_prefix")
    b.add_argument("output", type=Path)
    d = sub.add_parser("decode")
    d.add_argument("result", type=Path)
    args = cli.parse_args()
    if args.action == "build":
        build(args.manifest, args.tool_prefix, args.output)
    else:
        raise SystemExit(decode(args.result))
