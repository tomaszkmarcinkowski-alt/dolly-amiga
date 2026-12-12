"""Synthetic blessed HFS/HFS+ sources and resource forks for read-only preflight."""
import pathlib
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
SECTORS = 64
HEADER = 2 * SECTOR
ALT = (SECTORS - 2) * SECTOR


def pack(data, fmt, offset, *fields):
    struct.pack_into('>' + fmt, data, offset, *fields)


def resource(major, minor_patch):
    blob = bytearray(256)
    pack(blob, '4I', 0, 64, 128, 12, 50)
    blob[128:144] = blob[:16]
    pack(blob, 'HHHH', 152, 28, 50, 0, 0)
    blob[158:162] = b'vers'
    pack(blob, 'HHHHII', 162, 0, 10, 1, 0xFFFF, 0, 0)
    pack(blob, 'I8B', 64, 8, major, minor_patch, 0x80, 0, 0, 0, 0, 0)
    return blob


def fixture(plus, major, minor_patch):
    p = bytearray(SECTORS * SECTOR)
    h = bytearray(SECTOR)
    if plus:
        pack(h, 'HHI', 0, 0x482B, 4, 0x100)
        pack(h, 'III', 40, SECTOR, SECTORS, 45)
        pack(h, 'Q4I', 272, 1024, 1024, 2, 6, 2)
    else:
        pack(h, 'H', 0, 0x4244)
        pack(h, 'HHH', 10, 0x100, 0, 3)
        pack(h, 'HIIH', 18, 56, SECTOR, SECTOR, 4)
        pack(h, 'IHH', 146, 1024, 2, 2)
    pack(h, 'I', 92, 80)
    for off in (HEADER, ALT):
        p[off:off + SECTOR] = h
    tree = 6 * SECTOR
    p[tree + 8] = 1
    pack(p, 'H', tree + 10, 3)
    pack(p, 'HIIIIHHII', tree + 14, 1, 1, 2, 1, 1, 512, 255 if plus else 37, 2, 0)
    leaf = tree + SECTOR
    p[leaf + 8:leaf + 10] = b'\xff\x01'
    pack(p, 'H', leaf + 10, 2)

    def cat_key(parent, name):
        if plus:
            return struct.pack('>HIH', 6 + 2 * len(name), parent, len(name)) + name.encode('utf-16be')
        fields = struct.pack('>BIB', 0, parent, len(name)) + name.encode('ascii')
        raw = bytes([len(fields)]) + fields
        return raw + b'\0' * (len(raw) % 2)

    folder = bytearray(88 if plus else 70)
    file = bytearray(248 if plus else 102)
    if plus:
        pack(folder, 'H', 0, 1)
        pack(folder, 'I', 8, 80)
        pack(file, 'H', 0, 2)
        file[48:52] = b'zsys'
        pack(file, 'Q4I', 168, 256, SECTOR, 1, 12, 1)
    else:
        folder[0] = 1
        pack(folder, 'I', 6, 80)
        file[0] = 2
        file[4:8] = b'zsys'
        pack(file, 'II', 36, 256, SECTOR)
        pack(file, 'HH', 86, 8, 1)
    at = 14
    for i, row in enumerate((cat_key(2, 'System Folder') + folder, cat_key(80, 'System') + file)):
        pack(p, 'H', leaf + SECTOR - 2 * (i + 1), at)
        p[leaf + at:leaf + at + len(row)] = row
        at += len(row)
    pack(p, 'H', leaf + SECTOR - 6, at)
    p[12 * SECTOR:12 * SECTOR + 256] = resource(major, minor_patch)
    return p


def wrapped(inner):
    start = 6
    p = bytearray((SECTORS + 12) * SECTOR)
    pack(p, 'H', HEADER, 0x4244)
    pack(p, 'H', HEADER + 14, 3)
    pack(p, 'HI', HEADER + 18, SECTORS + 2, SECTOR)
    pack(p, 'H', HEADER + 28, 4)
    pack(p, 'HHH', HEADER + 124, 0x482B, start - 4, SECTORS)
    p[start * SECTOR:start * SECTOR + len(inner)] = inner
    return p


def apm(*volumes):
    first = len(volumes) + 2
    p = bytearray((first + len(volumes) * SECTORS) * SECTOR)
    pack(p, 'HHI', 0, 0x4552, SECTOR, len(p) // SECTOR)

    def entry(slot, start, count, label):
        at = slot * SECTOR
        pack(p, 'H', at, 0x504D)
        pack(p, 'III', at + 4, len(volumes) + 1, start, count)
        pack(p, 'II', at + 80, 0, count)
        p[at + 48:at + 48 + len(label)] = label

    entry(1, 1, len(volumes) + 1, b'Apple_partition_map')
    for i, v in enumerate(volumes):
        pos = first + i * SECTORS
        entry(i + 2, pos, SECTORS, b'Apple_HFS')
        p[pos * SECTOR:(pos + SECTORS) * SECTOR] = v
    return p


def main(tool):
    with tempfile.TemporaryDirectory() as work:
        path = pathlib.Path(work) / 'source.raw'

        def run(blob, needle, ok=True, args=()):
            path.write_bytes(blob)
            cmd = subprocess.run([tool, 'inspect-mac-system', str(path), *args], capture_output=True)
            assert cmd.returncode == (0 if ok else 1), cmd
            assert needle in cmd.stdout, cmd
            assert path.read_bytes() == blob

        for plus in (False, True):
            run(fixture(plus, 0x08, 0x10), b'Mac OS 8.1: within')
            run(fixture(plus, 0x08, 0x50), b'Mac OS 8.5: will not boot')
            run(fixture(plus, 0x09, 0x22), b'Mac OS 9.2.2: will not boot')
            run(fixture(plus, 0x08, 0x11), b'Mac OS 8.1.1: will not boot')
            source = fixture(plus, 0x07, 0x53)
            run(source, b'Mac OS 7.5.3: within')
            run(bytes(SECTOR) + source + bytes(SECTOR), b'Mac OS 7.5.3', args=('1', '64'))
            pack(source, 'I', ALT + 92, 81)
            run(source, b'could not be verified', False)
            pack(source, 'I', ALT + 92, 0)
            pack(source, 'I', HEADER + 92, 0)
            run(source, b'No blessed Classic System Folder', False)
            source = fixture(plus, 0x08, 0x50)
            pack(source, 'H', 12 * SECTOR + 166, 2)  # Only vers ID 2.
            run(source, b'could not be verified', False)
            source = fixture(plus, 0x08, 0x50)
            pack(source, 'I', 12 * SECTOR + 170, 0xffffff)  # Invalid resource offset.
            run(source, b'could not be verified', False)
            source = fixture(plus, 0x08, 0x50)
            pack(source, 'I', 7 * SECTOR, 1)  # Leaf cycle.
            run(source, b'could not be verified', False)
        run(wrapped(fixture(True, 0x08, 0x50)), b'Mac OS 8.5: will not boot')
        run(apm(fixture(False, 0x08, 0x10), fixture(True, 0x09, 0x22)), b'Mac OS 9.2.2: will not boot')


if __name__ == '__main__':
    main(sys.argv[1])
