"""Generate disposable read-only WinUAE fixtures, never patch source images."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
from struct import pack_into, unpack_from

BS = 512
END = 0xFFFFFFFF
NO_MOUNT = 2
BOOTABLE = 1
CASES = (
    ("control", False, False, False),
    ("first-abrt", True, False, False),
    ("part-abrt", False, True, False),
    ("part-nomount", False, False, True),
    ("part-abrt-nomount", False, True, True),
)
TYPES = {b"DOS\5", b"DOS\7", b"SFS\0", b"SFS\2", b"PFS\3", b"PDS\3"}


def require(ok, what):
    if not ok:
        raise ValueError(what)


def get(data, at):
    return unpack_from(">I", data, at)[0]


def put(data, at, n):
    pack_into(">I", data, at, n & END)


def checksum(data, at, least):
    n = get(data, at + 4)
    require(least <= n <= BS // 4, "Invalid block checksum length")
    return sum(unpack_from(f">{n}I", data, at)) & END


def repair_checksum(data, at, least):
    put(data, at + 8, 0)
    put(data, at + 8, -checksum(data, at, least))
    require(checksum(data, at, least) == 0, "Invalid generated checksum")


def derive(raw):
    require(len(raw) >= 16 * BS and len(raw) % BS == 0, "Expected bounded raw HDF")
    require(raw[:4] == b"RDSK" and get(raw, 16) == BS
            and checksum(raw, 0, 8) == 0, "Expected valid 512-byte RDB at sector zero")
    part = get(raw, 28) * BS
    require(BS <= part <= len(raw) - BS and raw[part:part + 4] == b"PART"
            and get(raw, part + 16) == END, "Expected exactly one RDB partition")
    env = unpack_from(">17I", raw, part + 128)
    require(16 <= env[0] <= 94 and checksum(raw, part, 33 + env[0]) == 0
            and env[1] == BS // 4 and env[3] and env[5]
            and env[9] <= env[10], "Invalid partition environment")
    cyl_bytes = env[3] * env[5] * BS
    first = env[9] * cyl_bytes
    require(part + BS <= first < (env[10] + 1) * cyl_bytes <= len(raw),
            "Partition overlaps RDB or exceeds HDF")
    require(raw[part + 192:part + 196] in TYPES, "Unexpected filesystem fixture")
    ctrl = bytearray(raw)
    put(ctrl, part + 20, get(ctrl, part + 20) & ~(BOOTABLE | NO_MOUNT))
    repair_checksum(ctrl, part, 33 + env[0])
    for name, first_abrt, part_abrt, no_mount in CASES:
        case = bytearray(ctrl)
        if first_abrt:
            case[first:first + 4] = b"ABRT"
        if part_abrt:
            case[part + 192:part + 196] = b"ABRT"
        if no_mount:
            put(case, part + 20, get(case, part + 20) | NO_MOUNT)
        if part_abrt or no_mount:
            repair_checksum(case, part, 33 + env[0])
        allowed = {part} if part_abrt or no_mount else {first} if first_abrt else set()
        changed = {i for i in range(0, len(raw), BS)
                   if ctrl[i:i + BS] != case[i:i + BS]}
        require(changed == allowed and checksum(case, part, 33 + env[0]) == 0,
                "Unexpected change outside selected sector")
        yield name, case, part // BS, first // BS


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("outdir", type=Path, help="new directory for generated files")
    parser.add_argument("input", nargs="+", type=Path, help="pristine HDF fixtures")
    cli = parser.parse_args()
    require(len({x.stem for x in cli.input}) == len(cli.input), "Duplicate fixture basename")
    cli.outdir.mkdir()
    report = []
    for path in cli.input:
        raw = path.read_bytes()
        for case, image, part, first in derive(raw):
            target = cli.outdir / f"{path.stem}-{case}.hdf"
            with target.open("xb") as file:
                file.write(image)
            report.append(f"{target.stem} {sha256(image).hexdigest()} "
                          f"part_lba={part} first_lba={first}")
        require(raw == path.read_bytes(), "Source changed during fixture preparation")
    (cli.outdir / "SHA256-fixtures.txt").write_text("\n".join(report) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
