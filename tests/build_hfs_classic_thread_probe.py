"""Build or decode a read-only Classic File Manager QA probe.

Mount exactly one disposable volume named Classic and a separate writable
HFSProbeLog FileDisk. The app creates its result only on HFSProbeLog.
"""
import argparse
import binascii
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

from build_hfs_classic_name_probe import resource_fork
from prepare_hfs_classic_name_qa import macbinary


RESULT_SIZE = 96
# Apple Inside Macintosh: Files, File Manager pp. 2-93, 2-101–104,
# 2-144–146, 2-191–193, 2-229–230. A0 holds the parameter block.
ASSEMBLY = r"""
.text
.balign 2
entry:
    lea -480(%sp),%sp
    movea.l %sp,%a2
    lea 128(%a2),%a3
    lea 384(%a2),%a4
    movea.l %a4,%a0
    moveq #23,%d0
zero_result:
    clr.l (%a0)+
    dbra %d0,zero_result
    move.l #0x44544831,(%a4)
    move.w #-32768,8(%a4)
    move.w #-32768,10(%a4)
    move.w #-32768,12(%a4)

    bsr.w clearpb
    move.l #0x08436c61,(%a3)
    move.l #0x73736963,4(%a3)
    move.b #58,8(%a3)
    move.l %a3,18(%a2)
    move.w #-1,28(%a2)
    .word 0xa207
    move.w %d0,4(%a4)
    tst.w %d0
    bne.w save_result
    move.w 22(%a2),6(%a4)
    tst.w 6(%a4)
    beq.w save_result

    /* PBGetCatInfo by directory CNID, not by path. */
    bsr.w clearpb
    clr.b (%a3)
    move.l %a3,18(%a2)
    move.w 6(%a4),22(%a2)
    move.w #-1,28(%a2)
    move.l #20,48(%a2)
    moveq #9,%d0
    .word 0xa260
    move.w %d0,8(%a4)
    tst.w %d0
    bne.s file_by_name
    move.l 48(%a2),16(%a4)
    move.l 100(%a2),20(%a4)
    lea 32(%a4),%a1
    bsr.w copy_name

file_by_name:
    /* Independent name lookup of B under directory ID 20. */
    bsr.w clearpb
    move.w #0x0142,(%a3)
    move.l %a3,18(%a2)
    move.w 6(%a4),22(%a2)
    move.l #20,48(%a2)
    moveq #9,%d0
    .word 0xa260
    move.w %d0,10(%a4)
    tst.w %d0
    bne.s file_by_id
    move.b 30(%a2),14(%a4)
    move.l 48(%a2),24(%a4)

file_by_id:
    /* The existing reference is resolved, never created or deleted. */
    bsr.w clearpb
    clr.b (%a3)
    move.l %a3,18(%a2)
    move.w 6(%a4),22(%a2)
    move.l #26,54(%a2)
    moveq #0x16,%d0
    .word 0xa260
    move.w %d0,12(%a4)
    tst.w %d0
    bne.s save_result
    move.l 48(%a2),28(%a4)
    lea 64(%a4),%a1
    bsr.w copy_name

save_result:
    bsr.w clearpb
    lea result_name(%pc),%a1
    move.l %a1,18(%a2)
    .word 0xa008
    tst.w %d0
    bne.s done
    bsr.w clearpb
    lea result_name(%pc),%a1
    move.l %a1,18(%a2)
    move.b #2,27(%a2)
    .word 0xa000
    tst.w %d0
    bne.s done
    move.l %a4,32(%a2)
    move.l #96,36(%a2)
    .word 0xa003
    .word 0xa001
done:
    lea 480(%sp),%sp
    .word 0xa9f4

clearpb:
    movea.l %a2,%a0
    moveq #31,%d0
zero_pb:
    clr.l (%a0)+
    dbra %d0,zero_pb
    movea.l %a2,%a0
    rts

copy_name:
    moveq #0,%d0
    move.b (%a3),%d0
    cmpi.w #31,%d0
    bhi.s name_too_long
    movea.l %a3,%a0
copy_name_byte:
    move.b (%a0)+,(%a1)+
    dbra %d0,copy_name_byte
name_too_long:
    rts

result_name:
    .byte 25
    .ascii "HFSProbeLog:Thread result"
.balign 2
"""


def build(prefix, output):
    with TemporaryDirectory(prefix="dolly-hfs-thread-probe-") as work:
        source, obj, raw = (Path(work) / x for x in ("probe.s", "probe.o", "probe.bin"))
        source.write_text(ASSEMBLY, encoding="ascii")
        subprocess.run([prefix + "as", "-m68000", "-o", str(obj), str(source)], check=True)
        subprocess.run([prefix + "objcopy", "-O", "binary", "-j", ".text", str(obj), str(raw)], check=True)
        code = raw.read_bytes()
    if not code or len(code) > 32767:
        raise ValueError("invalid code segment size")
    fork = resource_fork(code)
    h = bytearray(macbinary(b"Dolly Thread Probe", b""))
    h[65:73] = b"APPLDoQA"
    struct.pack_into(">I", h, 87, len(fork))
    struct.pack_into(">H", h, 124, binascii.crc_hqx(h[:124], 0))
    with output.open("xb") as stream:
        stream.write(h + fork + bytes(-len(fork) % 128))


def decode(data, expected):
    if len(data) != RESULT_SIZE or data[:4] != b"DTH1":
        raise ValueError("missing or incomplete guest result")
    volume, vref, directory, file, fid = struct.unpack_from(">5h", data, 4)
    attr = data[14]
    dir_id, dir_parent, file_id, fid_parent = struct.unpack_from(">4I", data, 16)

    def name(at):
        n = data[at]
        if n > 31:
            raise ValueError("invalid name in guest result")
        return data[at + 1:at + 1 + n]

    dir_name, fid_name = name(32), name(64)
    print(f"Volume: status={volume}, vRefNum={vref}")
    print(f"Directory lookup by CNID 20: status={directory}, id={dir_id}, parent={dir_parent}, name={dir_name!r}")
    print(f"File lookup by name B in CNID 20: status={file}, id={file_id}, attributes=0x{attr:02x}")
    print(f"Resolve file-ID reference 26: status={fid}, parent={fid_parent}, name={fid_name!r}")
    observed_directory = (directory, dir_id, dir_parent, dir_name) == (0, 20, 2, b"Folder")
    observed_file = (file, file_id, attr & 0x10) == (0, 26, 0)
    if expected == "missing-directory":
        # A failed directory lookup is interesting only once the intended
        # volume was positively identified and the guest attempted the call.
        ok = directory in (-43, -120)
    elif expected == "file-reference":
        ok = observed_directory and observed_file and (fid, fid_parent, fid_name) == (0, 20, b"B")
    else:
        ok = observed_directory and observed_file and fid == -1300
    return 0 if volume == 0 and vref != 0 and ok else 1


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    b = sub.add_parser("build")
    b.add_argument("tool_prefix")
    b.add_argument("output", type=Path)
    d = sub.add_parser("decode")
    d.add_argument("result", type=Path)
    d.add_argument("expected", choices=["file-reference", "no-file-reference", "missing-directory"])
    args = cli.parse_args()
    if args.action == "build":
        build(args.tool_prefix, args.output)
    else:
        try:
            raise SystemExit(decode(args.result.read_bytes(), args.expected))
        except (ValueError, OSError) as exc:
            cli.exit(1, f"{exc}\n")
