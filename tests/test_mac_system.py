"""Synthetic blessed HFS/HFS+ sources and resource forks for read-only preflight."""
import os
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


def classic_inventory(major=0x08, minor_patch=0x10, two=False):
    data = fixture(False, major, minor_patch)
    def key(parent, name=b''):
        k = bytes([6 + len(name), 0]) + struct.pack('>I', parent) + bytes([len(name)]) + name
        return k + bytes(len(k) % 2)
    def directory(parent, name, ident, children):
        r = bytearray(70)
        r[0] = 1
        pack(r, 'HI', 4, children, ident)
        return key(parent, name) + r
    def file(name, ident, filetype, block, parent=80):
        r = bytearray(102)
        r[0] = 2
        r[4:8] = filetype
        pack(r, 'I', 20, ident)
        pack(r, 'II', 36, 256, SECTOR)
        pack(r, 'HH', 86, block, 1)
        return key(parent, name) + r
    for mdb in (HEADER, ALT):
        pack(data, 'I', mdb + 30, 96 if two else 86)
        pack(data, 'H', mdb + 34, 47 if two else 51)
        data[mdb + 36:mdb + 42] = b'\5Proof'
        pack(data, 'HIII', mdb + 82, 2 if two else 1, 4 if two else 2, 2 if two else 1, 80 if two else 0)
        pack(data, 'IHH', mdb + 130, 512, 1, 1)
        if two:
            pack(data, 'IHH', mdb + 146, 2048, 2, 4)
    for block in (1, 2, 3, 8, 9) + ((4, 5, 10, 11) if two else ()):
        data[3 * SECTOR + block // 8] |= 0x80 >> (block % 8)
    ext = 5 * SECTOR
    data[ext + 8] = 1
    pack(data, 'H', ext + 10, 3)
    pack(data, 'HIIIIHHII', ext + 14, 0, 0, 0, 0, 0, 512, 7, 1, 0)
    pack(data, '4H', ext + 504, 502, 248, 120, 14)
    cat = 6 * SECTOR
    pack(data, '4H', cat + 504, 502, 248, 120, 14)
    leaf = 7 * SECTOR
    thread = bytearray(46)
    thread[0] = 3
    pack(thread, 'I', 10, 1)
    thread[14:20] = b'\5Proof'
    records = (directory(1, b'Proof', 2, 2 if two else 1), key(2) + thread,
               directory(2, b'Mac OS', 80, 2), file(b'Finder', 82, b'FNDR', 9),
               file(b'System', 84, b'zsys', 8))

    def node(off, kind, depth, rows, forward=0, back=0):
        data[off:off+SECTOR] = bytes(SECTOR)
        pack(data, 'IIBBH', off, forward, back, kind, depth, len(rows))
        at = 14
        for i, record in enumerate(rows):
            pack(data, 'H', off + 510 - i * 2, at)
            data[off + at:off + at + len(record)] = record
            at += len(record)
        pack(data, 'H', off + 510 - len(rows)*2, at)
        assert at<=SECTOR-2*(len(rows)+1)
    if two:
        other = (directory(2,b'Older Mac',90,2),file(b'Finder',91,b'FNDR',11,90),
                 file(b'System',92,b'zsys',10,90))
        pack(data, 'HIIIIHHII', cat+14, 2, 1, len(records)+len(other), 2, 3, 512, 37, 4, 0)
        index = tuple(bytes([37])+bytes(37)+struct.pack('>I',child) for child in (2,3))
        node(leaf, 0, 2, index)
        node(leaf+SECTOR, 255, 1, (*records[:3],other[0],records[3]), forward=3)
        node(leaf+2*SECTOR, 255, 1, (records[4],*other[1:]), back=2)
        data[14*SECTOR:14*SECTOR+256]=resource(0x07,0x53)
    else:
        pack(data, 'I', cat + 20, len(records))
        node(leaf, 255, 1, records)
    return data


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

        original = classic_inventory()
        path.write_bytes(original)
        def invoke(*args, expected=0):
            r = subprocess.run([tool, *map(str,args)], capture_output=True)
            assert r.returncode==expected, r
            return r.stdout
        assert b'80 Proof:Mac OS | Mac OS 8.1.0' in invoke('list-hfs-system-folders',path)
        invoke('bless-hfs-system-folder',path,82,expected=1)
        assert path.read_bytes()==original
        if os.name == 'posix':
            import fcntl
            with path.open('rb') as guard:
                fcntl.flock(guard, fcntl.LOCK_SH)
                invoke('bless-hfs-system-folder',path,80,expected=1)
                assert path.read_bytes()==original
        invoke('bless-hfs-system-folder',path,80)
        expect=original[:]
        pack(expect, 'I', HEADER+92, 80)
        assert path.read_bytes()==expect
        assert b'* 80 Proof:Mac OS' in invoke('list-hfs-system-folders',path)
        invoke('bless-hfs-system-folder',path,80,expected=1)
        assert path.read_bytes()==expect
        for bad in (classic_inventory(0x08,0x50), original.replace(b'FNDR',b'APPL',1)):
            path.write_bytes(bad)
            invoke('bless-hfs-system-folder',path,80,expected=1)
            assert path.read_bytes()==bad
        absent=path.with_name('absent.hfv')
        invoke('bless-hfs-system-folder',absent,80,expected=1)
        assert not absent.exists()
        dual=classic_inventory(two=True)
        path.write_bytes(dual)
        found=invoke('list-hfs-system-folders',path)
        assert b'* 80 Proof:Mac OS | Mac OS 8.1.0' in found
        assert b'90 Proof:Older Mac | Mac OS 7.5.3' in found
        invoke('bless-hfs-system-folder',path,90)
        expect=dual[:]
        pack(expect,'I',HEADER+92,90)
        assert path.read_bytes()==expect
        assert b'Mac OS 7.5.3' in invoke('inspect-mac-system',path)
        assert list(path.parent.iterdir())==[path]
        for plus in (False, True):
            run(fixture(plus, 0x08, 0x10), b'Mac OS 8.1: within')
            run(fixture(plus, 0x08, 0x50), b'Mac OS 8.5: will not boot')
            run(fixture(plus, 0x09, 0x22), b'Mac OS 9.2.2: will not boot')
            run(fixture(plus, 0x08, 0x11), b'Mac OS 8.1.1: will not boot')
            source = fixture(plus, 0x07, 0x53)
            run(source, b'Mac OS 7.5.3: within')
            run(bytes(SECTOR) + source + bytes(SECTOR), b'Mac OS 7.5.3', args=('1', '64'))
            pack(source, 'I', ALT + 92, 81)
            if plus:
                run(source, b'could not be verified', False)
            else:
                run(source, b'Mac OS 7.5.3: within')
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
