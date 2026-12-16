"""Build the read-only filename probe as a Classic 68k MacBinary II app.

Both modes use only DollyNameQA. The host-corpus mode reads the samples.
The native-corpus mode creates samples on a separate fresh test volume.
Neither mode overwrites an existing file or writes to the startup disk.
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


def assembly(rows, native=False):
    count = len(rows)
    result_size = 4 + (8 if native else 4) * count
    frame = 96 + result_size
    lines = [".text", ".balign 2", "entry:", f"lea -{frame}(%sp),%sp",
             "movea.l %sp,%a2", "lea 64(%a2),%a3",
             f"move.l #0x444e513{2 if native else 1},96(%a2)", "lea 100(%a2),%a4"]
    # Create all capital spellings before looking up any alternate spelling.
    if native:
        for i in range(1, len(rows) + 1):
            lines += [f"lea name{i}_0(%pc),%a1", f"lea payload{i}(%pc),%a0",
                      "bsr.w create_sample", "move.w %d0,(%a4)+"]
    for i, row in enumerate(rows, 1):
        for suffix, field in enumerate(("mac_ce_hex", "query_hex")):
            lines += [f"lea name{i}_{suffix}(%pc),%a1", f"lea payload{i}(%pc),%a0",
                      "bsr.w probe", "move.w %d0,(%a4)+"]
    if native:
        # A separate create without writing tests whether the File Manager
        # treats the lowercase spelling as a duplicate or a distinct name.
        for i in range(1, len(rows) + 1):
            lines += [f"lea name{i}_1(%pc),%a1", "bsr.w create_only",
                      "move.w %d0,(%a4)+"]
    lines += f"""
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
    move.l #{result_size},36(%a2)
    .word 0xa003
    .word 0xa001
done:
    lea {frame}(%sp),%sp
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

    if native:
        lines += """
create_only:
    move.l %a1,-(%sp)
    bsr.w clearpb
    move.l (%sp)+,18(%a2)
    .word 0xa008
    rts
create_sample:
    movem.l %a0-%a1,-(%sp)
    bsr.w create_only
    tst.w %d0
    bne.s create_done
    bsr.w clearpb
    move.l 4(%sp),18(%a2)
    move.b #2,27(%a2)
    .word 0xa000
    tst.w %d0
    bne.s create_done
    move.l (%sp),32(%a2)
    move.l #31,36(%a2)
    .word 0xa003
    tst.w %d0
    bne.s save_write_status
    cmpi.l #31,40(%a2)
    beq.s save_write_status
    move.w #-30000,%d0
save_write_status:
    move.w %d0,-(%sp)
    .word 0xa001
    move.w (%sp)+,%d1
    tst.w %d1
    beq.s create_done
    move.w %d1,%d0
create_done:
    addq.l #8,%sp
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


def build(manifest, prefix, output, native=False):
    rows = json.loads(manifest.read_text(encoding="utf-8"))["tests"]
    if not 1 <= len(rows) <= 64:
        raise ValueError("the probe requires 1–64 samples")
    with TemporaryDirectory(prefix="dolly-classic-probe-") as work:
        source, obj, raw = (Path(work) / x for x in ("probe.s", "probe.o", "probe.bin"))
        source.write_text(assembly(rows, native), encoding="ascii")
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


def decode(path, manifest=None):
    data = path.read_bytes()
    names = (["A", "Ą", "Ć", "Ę", "Ł", "Ń", "Ó", "Ś", "Ź", "Ż"] if manifest is None
             else [r["name"] for r in json.loads(manifest.read_text(encoding="utf-8"))["tests"]])
    n = len(names)
    native = len(data) == 4 + 8*n and data[:4] == b"DNQ2"
    if not native and (len(data) != 4 + 4*n or data[:4] != b"DNQ1"):
        raise ValueError("missing or incomplete guest result")
    results = struct.unpack(f">{(4 if native else 2)*n}h", data[4:])
    attempts = results[n:3*n] if native else results
    for i, (name, exact, alternate) in enumerate(zip(names, attempts[::2], attempts[1::2])):
        suffix = f", create={results[i]}, create lowercase={results[3*n+i]}" if native else ""
        print(f"{name}: exact={exact}, alternate-case={alternate}{suffix}")
    print("0 = expected payload; -30000 = payload mismatch; otherwise Mac OS status")
    success = all(x == 0 for x in attempts)
    if native:
        success = (success and all(x == 0 for x in results[:n])
                   and all(x == -48 for x in results[3*n:]))
    return 0 if success else 1


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    b = sub.add_parser("build")
    b.add_argument("manifest", type=Path)
    b.add_argument("tool_prefix")
    b.add_argument("output", type=Path)
    b.add_argument("--native-create", action="store_true")
    d = sub.add_parser("decode")
    d.add_argument("result", type=Path)
    d.add_argument("--manifest", type=Path)
    args = cli.parse_args()
    if args.action == "build":
        build(args.manifest, args.tool_prefix, args.output, args.native_create)
    else:
        raise SystemExit(decode(args.result, args.manifest))
