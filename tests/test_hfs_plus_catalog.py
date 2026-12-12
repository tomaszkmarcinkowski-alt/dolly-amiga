"""A small synthetic HFS+ tree for Dolly's read-only conversion preflight."""
import pathlib
import struct
import subprocess
import sys
import tempfile

BLOCK = 4096
BLOCKS = 20
SECTOR = 512


def write(buf, offset, fmt, *values):
    struct.pack_into('>' + fmt, buf, offset, *values)


def encoded(name):
    return name.encode('utf-16be')


def key(parent, name):
    n = encoded(name)
    return struct.pack('>HIH', len(n) + 6, parent, len(n) // 2) + n


def thread(kind, parent, name):
    n = encoded(name)
    return struct.pack('>HHIH', kind, 0, parent, len(n) // 2) + n


def fixture(file='Demo', sibling=None, blessed=80, parent=80, wrong_thread=False,
            hardlink=False, overflow=False, cycle=False, wrong_children=False):
    image = bytearray(BLOCKS * BLOCK)
    header = bytearray(SECTOR)
    write(header, 0, 'HHI', 0x482B, 4, 0x100)
    write(header, 32, 'IIIII', 1 + (sibling is not None), 1, BLOCK, BLOCKS, 10)
    write(header, 92, 'I', blessed)
    write(header, 112, 'Q4I', BLOCK, BLOCK, 1, 1, 1)
    write(header, 192, 'Q4I', BLOCK, BLOCK, 1, 2, 1)
    write(header, 272, 'Q4I', 2 * BLOCK, 2 * BLOCK, 2, 3, 2)
    image[2*SECTOR:3*SECTOR] = header
    image[-2*SECTOR:-SECTOR] = header

    def folder(id, children):
        r = bytearray(88)
        write(r, 0, 'HHII', 1, 0, children, id)
        return r

    def entry(id, block):
        r = bytearray(248)
        write(r, 0, 'HHII', 2, 2, 0, id)
        if hardlink:
            r[48:56] = b'hlnkhfs+'
        write(r, 88, 'Q4I', 140, BLOCK, 2 if overflow else 1, block, 1)
        write(r, 168, 'Q4I', 145, BLOCK, 1, block + 1, 1)
        return r

    rows = [
        key(1, 'DollyQA') + folder(2, 1),
        key(2, '') + thread(3, 1, 'DollyQA'),
        key(2, 'System Folder') + folder(80, 1 + (sibling is not None) + wrong_children),
        key(80, '') + thread(3, 2, 'System Folder'),
        key(parent, file) + entry(81, 8),
        key(81, '') + thread(4, parent, 'Other' if wrong_thread else file),
    ]
    if sibling is not None:
        rows.extend([key(80, sibling) + entry(82, 10), key(82, '') + thread(4, 80, sibling)])
    at = 3 * BLOCK
    image[at+8] = 1
    write(image, at+10, 'H', 3)
    write(image, at+14, 'HIIIIHHII', 1, 1, len(rows), 1, 1, BLOCK, 516, 2, 0)
    at += BLOCK
    if cycle:
        write(image, at, 'I', 1)
    image[at+8:at+10] = b'\xff\x01'
    write(image, at+10, 'H', len(rows))
    cursor = 14
    for i, row in enumerate(rows):
        write(image, at+BLOCK-2*(i+1), 'H', cursor)
        image[at+cursor:at+cursor+len(row)] = row
        cursor += len(row)
    write(image, at+BLOCK-2*(len(rows)+1), 'H', cursor)
    return image


def main(tool):
    with tempfile.TemporaryDirectory() as work:
        path = pathlib.Path(work) / 'source.raw'

        def run(blob, needle, ok=False, cmd=None):
            path.write_bytes(blob)
            cmd = cmd or [tool, 'inspect-hfs-plus-catalog', str(path)]
            result = subprocess.run(cmd, capture_output=True)
            assert result.returncode == (0 if ok else 1), result
            assert needle in result.stdout + result.stderr, result
            assert path.read_bytes() == blob

        source = fixture()
        run(source, b'resource forks: 145 bytes in 1 files', True)
        run(source, b'System Folder (CNID 80)', True)
        run(fixture(blessed=0), b'No explicit Classic blessing', True)
        run(fixture(blessed=81), b'does not resolve to a catalog directory')
        run(fixture(blessed=85), b'does not resolve to a catalog directory')
        run(fixture(file='A'*31), b'CNID 80', True)
        run(fixture(file='A'*32), b'initial ASCII subset')
        run(fixture(file='\u00e9'), b'initial ASCII subset')
        run(fixture(sibling='dEmO'), b'Names collide')
        run(fixture(parent=82), b'Missing or invalid parent folder')
        run(fixture(wrong_children=True), b'child count is inconsistent')
        run(fixture(wrong_thread=True), b'item and thread do not agree')
        run(fixture(hardlink=True), b'Hard links are outside')
        run(fixture(overflow=True), b'fork is invalid or needs extent overflow')
        run(fixture(cycle=True), b'leaf chain is invalid')
        run(source[:-SECTOR], b'geometry does not match')
        framed = bytes(SECTOR) + source + bytes(SECTOR)
        run(framed, b'CNID 80', True, [tool, 'INSPECTHFSPLUSCATALOG', f'FROM={path}',
                                       'START=1', f'SECTORS={len(source)//SECTOR}'])


if __name__ == '__main__':
    main(sys.argv[1])
