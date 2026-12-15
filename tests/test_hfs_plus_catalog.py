"""A small synthetic HFS+ tree for Dolly's read-only conversion preflight."""
import pathlib
import struct
import subprocess
import sys
import tempfile
import unicodedata

BLOCK = 4096
BLOCKS = 20
SECTOR = 512


def write(buf, offset, fmt, *values):
    struct.pack_into('>' + fmt, buf, offset, *values)


def encoded(name):
    return name.encode('utf-16be', errors='surrogatepass')


def key(parent, name):
    n = encoded(name)
    return struct.pack('>HIH', len(n) + 6, parent, len(n) // 2) + n


def thread(kind, parent, name):
    n = encoded(name)
    return struct.pack('>HHIH', kind, 0, parent, len(n) // 2) + n


def fixture(file='Demo', sibling=None, blessed=80, parent=80, wrong_thread=False,
            hardlink=False, overflow=False, cycle=False, wrong_children=False, additional=(),
            volume='DollyQA', folder_name='System Folder', folder_id=80, file_start=81):
    names = (file,) + ((sibling,) if sibling is not None else ()) + tuple(additional)
    assert len(names) <= 5
    image = bytearray(BLOCKS * BLOCK)
    header = bytearray(SECTOR)
    write(header, 0, 'HHI', 0x482B, 4, 0x100)
    write(header, 32, 'IIIII', len(names), 1, BLOCK, BLOCKS, 10)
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
        key(1, volume) + folder(2, 1 + (parent == 2)),
        key(2, '') + thread(3, 1, volume),
        key(2, folder_name) + folder(folder_id, len(names) + wrong_children - (parent == 2)),
        key(folder_id, '') + thread(3, 2, folder_name),
        key(parent, file) + entry(file_start, 8),
        key(file_start, '') + thread(4, parent, 'Other' if wrong_thread else file),
    ]
    for i, name in enumerate(names[1:], 1):
        rows.extend([key(folder_id, name) + entry(file_start+i, 8+2*i),
                     key(file_start+i, '') + thread(4, folder_id, name)])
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


def build_ownership(*, attrs=False, sibling=None, file="Demo", additional=(), **geometry):
    image = fixture(sibling=sibling, file=file, additional=additional, **geometry)
    tree = 2*BLOCK
    image[tree+8] = 1
    write(image, tree+10, 'H', 3)
    write(image, tree+32, 'HHII', BLOCK, 10, 1, 0)
    used = {0, 1, 2, 3, 4, 8, 9, BLOCKS-1}
    used.update(range(10, 10+2*(len(additional)+(sibling is not None))))
    if attrs:
        for off in (2*SECTOR, len(image)-2*SECTOR):
            write(image, off+352, 'Q4I', BLOCK, BLOCK, 1, 5, 1)
        image[5*BLOCK:6*BLOCK] = image[tree:tree+BLOCK]
        used.add(5)
    for block in used:
        image[BLOCK+block//8] |= 0x80>>(block%8)
    for off in (2*SECTOR, len(image)-2*SECTOR):
        write(image, off+48, 'I', BLOCKS-len(used))
    return image


def large_catalog(items, names=None):
    """Bounded synthetic HFS+ tree of named empty files."""
    headers = 3
    volume = 'CatalogQA'
    root = bytearray(88)
    write(root, 0, 'HHII', 1, 0, items-1, 2)
    records = [(key(1, volume), root), (key(2, ''), thread(3, 1, volume))]
    threads = []
    for n in range(items-1):
        name = f'File{n:04d}' if names is None else names[n]
        row = bytearray(248)
        write(row, 0, 'HHII', 2, 2, 0, n+16)
        records.append((key(2, name), row))
        threads.append((key(n+16, ''), thread(4, 2, name)))
    records.extend(threads)
    groups = [records[i:i+12] for i in range(0,len(records),12)]
    indexes = [groups[i:i+64] for i in range(0,len(groups),64)]
    node_total = len(groups)+2+len(indexes)
    total = headers+node_total+2
    image = bytearray(total*BLOCK)
    for block in (*range(headers+node_total),total-1):
        image[BLOCK+block//8] |= 0x80>>(block%8)
    h = bytearray(SECTOR)
    write(h, 0, 'HHI', 0x482b, 4, 0x100)
    write(h, 32, 'IIIII', items-1, 0, BLOCK, total, 1)
    write(h, 64, 'I', items+16)
    write(h, 112, 'Q4I', BLOCK, BLOCK, 1, 1, 1)
    write(h, 192, 'Q4I', BLOCK, BLOCK, 1, 2, 1)
    write(h, 272, 'Q4I', node_total*BLOCK, BLOCK, node_total, headers, node_total)
    image[2*SECTOR:3*SECTOR] = image[-2*SECTOR:-SECTOR] = h

    def append(node, rows):
        cursor = 14
        write(image, node+10, 'H', len(rows))
        for i, row in enumerate(rows):
            write(image, node+BLOCK-2*(i+1), 'H', cursor)
            assert cursor+len(row) <= BLOCK-2*(len(rows)+1)
            image[node+cursor:node+cursor+len(row)] = row
            cursor += len(row)
        write(image, node+BLOCK-2*(len(rows)+1), 'H', cursor)

    at = 2*BLOCK
    image[at+8] = 1
    write(image, at+10, 'H', 3)
    write(image, at+32, 'HHII', BLOCK, 10, 1, 0)
    at = headers*BLOCK
    image[at+8] = 1
    write(image, at+10, 'H', 3)
    last_leaf = len(groups)+1
    write(image, at+14, 'HIIIIHHII', 3, 1, len(records), 2, last_leaf,
          BLOCK, 516, node_total, 0)
    root_index = at+BLOCK
    image[root_index+9] = 3
    append(root_index, [part[0][0][0]+struct.pack('>I', last_leaf+1+i)
                        for i,part in enumerate(indexes)])
    for i,part in enumerate(indexes):
        n = last_leaf+1+i
        index = at+n*BLOCK
        write(image, index, 'IIBB', n+1 if n+1<node_total else 0,
              n-1 if i else 0, 0, 2)
        append(index, [g[0][0]+struct.pack('>I', leaf)
                       for leaf,g in enumerate(part,2+64*i)])
    for i,group in enumerate(groups,2):
        leaf=at+i*BLOCK
        write(image, leaf, 'IIBB', i+1 if i<last_leaf else 0, i-1 if i>2 else 0, 0xff, 1)
        append(leaf, [k+r for k,r in group])
    return image


def fork_record_offset(image, name):
    node = 4*BLOCK
    for i in range(struct.unpack_from('>H', image, node+10)[0]):
        at = node + struct.unpack_from('>H', image, node+BLOCK-2*(i+1))[0]
        if struct.unpack_from('>H', image, at+6)[0] == len(name) and image[at+8:at+8+len(encoded(name))] == encoded(name):
            return at+2+struct.unpack_from('>H', image, at)[0]
    raise AssertionError(name)


def build_omissions(entries, flags=6):
    image = build_ownership(attrs=True)
    for header in (2*SECTOR, len(image)-2*SECTOR):
        write(image, header+352, 'Q4I', 2*BLOCK, 2*BLOCK, 2, 5, 2)
        write(image, header+48, 'I', BLOCKS-10)
    image[BLOCK] |= 0x02  # Block 6 extends the attributes B-tree.
    write(image, fork_record_offset(image,'Demo')+2, 'H', flags)
    write(image, 5*BLOCK+14, 'HIIIIHHII', 1, 1, len(entries), 1, 1, BLOCK, 266, 2, 0)
    leaf = 6*BLOCK
    image[leaf+8:leaf+10] = b'\xff\x01'
    write(image, leaf+10, 'H', len(entries))
    cursor = 14
    for i, (id, name, data, kind) in enumerate(entries):
        n = encoded(name)
        key = struct.pack('>HHIIH', 12+len(n), 0, id, 0, len(n)//2) + n
        value = struct.pack('>IIII', kind, 0, 0, len(data)) + data
        value += bytes(len(value)%2)
        write(image, leaf+BLOCK-2*(i+1), 'H', cursor)
        image[leaf+cursor:leaf+cursor+len(key)+len(value)] = key+value
        cursor += len(key)+len(value)
    write(image, leaf+BLOCK-2*(len(entries)+1), 'H', cursor)
    return image



def hfs_wrapper(inner):
    # Model the Classic Mac formatter's reservation of the inner image.
    start, area, count = 9, 5, len(inner)//SECTOR
    total = count + start - area + 3
    outer = bytearray((area + total + 2)*SECTOR)
    mdb = bytearray(SECTOR)
    write(mdb, 0, 'H', 0x4244)
    mdb[2:6] = inner[2*SECTOR+16:2*SECTOR+20]
    write(mdb, 10, 'H', 0x8300)
    write(mdb, 14, 'H', 3)
    write(mdb, 18, 'HI', total, SECTOR)
    write(mdb, 28, 'H', area)
    write(mdb, 124, 'HHH', 0x482b, start-area, count)
    outer[2*SECTOR:3*SECTOR] = outer[-2*SECTOR:-SECTOR] = mdb
    outer[start*SECTOR:(start+count)*SECTOR] = inner
    for i in range(start-area, start-area+count):
        outer[3*SECTOR+i//8] |= 0x80>>(i%8)
    return outer


def main(tool, dispatch=None):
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
        run(fixture(blessed=0), b'No Classic blessing could be verified', True)
        run(fixture(blessed=81), b'does not resolve to a catalog directory')
        run(fixture(blessed=85), b'does not resolve to a catalog directory')
        run(fixture(file='A'*31), b'CNID 80', True)
        run(fixture(file='A'*32), b'name exceeds 31 bytes')
        # Classic encodings differ even at the same byte; do not infer
        # MacRoman from a Latin script or from a text encoding hint.
        polish = 'ĄĆĘŁŃÓŚŹŻąćęłńóśźż'
        assert polish.encode('mac_latin2').decode('mac_latin2') == polish
        assert 'ł'.encode('mac_latin2') == b'\xb8' and b'\xb8'.decode('mac_roman') != 'ł'
        limit = 'a'*30+'ó'
        decomposed = unicodedata.normalize('NFD', limit)
        assert len(decomposed) == 32 and len(limit.encode('mac_latin2')) == 31
        nfd_polish = unicodedata.normalize('NFD', 'Zażółć gęślą jaźń')
        for name in ('é', nfd_polish, decomposed, 'A🐑'):
            run(fixture(file=name), b'requires a Classic text encoding')
        run(fixture(file='A\ud800B'), b'Invalid UTF-16')
        run(fixture(file='A\udc00'), b'Invalid UTF-16')
        run(fixture(file='A:B'), b'control character or path separator')
        run(fixture(volume='A'*28), b'volume name exceeds 27 bytes')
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

        def audit(image, needle, ok=False, cmd=None):
            run(image, needle, ok, cmd or [tool, 'audit-hfs-plus-ownership', str(path)])

        clean = build_ownership()
        audit(clean, b'8 owned, 12 free blocks', True)
        acl = bytearray(clean)
        pos = fork_record_offset(acl,'Demo')
        write(acl, pos+2, 'H', 0x000a)
        audit(acl, b'Catalog ID 81: Catalog flags indicate unsupported attributes')
        audit(bytes(SECTOR)+clean+bytes(SECTOR), b'8 owned, 12 free blocks', True,
              [tool, 'AUDITHFSPLUSOWNERSHIP', f'FROM={path}', 'START=1',
               f'SECTORS={len(clean)//SECTOR}'])
        # Ignore bits beyond the declared allocation range (last four bits).
        padding = bytearray(clean)
        padding[BLOCK+(BLOCKS-1)//8] |= 0x0F
        audit(padding, b'8 owned, 12 free blocks', True)
        active = build_ownership(attrs=True)
        audit(active, b'9 owned, 11 free blocks', True)
        write(active, 5*BLOCK+20, 'I', 1)
        audit(active, b'Extended attributes are outside')
        active = build_ownership(attrs=True)
        write(active, 5*BLOCK+32, 'H', 0)
        audit(active, b'Cannot verify an HFS Plus metadata tree')
        image = bytearray(clean)
        write(image, 2*BLOCK+20, 'I', 1)
        audit(image, b'Extent overflow or bad-block records are outside')
        image = bytearray(clean)
        image[BLOCK+1] &= ~0x40
        audit(image, b'claimed HFS Plus block is marked free')
        image = bytearray(clean)
        image[BLOCK+1] |= 0x10
        audit(image, b'allocated HFS Plus block has no supported owner')
        image = bytearray(clean)
        for header in (2*SECTOR, len(image)-2*SECTOR):
            write(image, header+48, 'I', 13)
        audit(image, b'free-block count does not match')
        image = bytearray(clean)
        pos = fork_record_offset(image,'Demo')
        write(image, pos+168+16, 'I', 8)  # Resource fork aliases its own data fork.
        audit(image, b'Catalog ID 81: Overlapping HFS Plus allocation claims')
        image = build_ownership(sibling='Second')
        pos = fork_record_offset(image,'Second')
        write(image, pos+88+16, 'I', 9)  # Cross-file sharing.
        audit(image, b'Catalog ID 82: Overlapping HFS Plus allocation claims')
        image = bytearray(clean)
        for header in (2*SECTOR, len(image)-2*SECTOR):
            write(image, header+432, 'Q4I', BLOCK, BLOCK, 1, 7, 1)
        audit(image, b'populated HFS Plus startup file')

        def review(image, needle, ok=False):
            run(image, needle, ok, [tool, 'review-hfs-plus-omissions', str(path)])

        tags = (81,'com.apple.metadata:_kMDItemUserTags',b'tags',0x10)
        comment = (81,'com.apple.metadata:kMDItemFinderComment',b'comment',0x10)
        acl = (81,'com.apple.system.Security',b'acl',0x10)
        entries = [tags, comment, acl]
        all_losses = build_omissions(entries,flags=14)
        review(all_losses, b'DollyQA:System Folder:Demo (CNID 81): Finder tags', True)
        review(all_losses, b'Finder comment, com.apple.metadata:kMDItemFinderComment, 7 bytes', True)
        review(all_losses, b'access control list, com.apple.system.Security, 3 bytes', True)
        review(all_losses, b'No omissions were approved or performed.', True)
        if dispatch:
            subprocess.run([dispatch, str(path), 'reject'], check=True)
            assert path.read_bytes() == all_losses
        audit(all_losses, b'Extended attributes are outside')
        review(clean, b'No extended attributes', True)
        review(build_omissions([tags,tags]), b'Duplicate HFS Plus attribute record')
        review(build_omissions([acl]), b'flags do not match')
        review(build_omissions([tags],flags=2), b'flags do not match')
        review(build_omissions([(82,*tags[1:])]), b'attribute has no catalog owner')
        review(build_omissions([(81,'com.apple.decmpfs',b'x',0x10)]), b'cannot omit it')
        if dispatch:
            original = path.read_bytes()
            subprocess.run([dispatch, str(path), 'reject-unsafe'], check=True)
            assert path.read_bytes() == original
        review(build_omissions([(81,'com.apple.quarantine',b'x',0x10)]), b'no verified omission rule')
        review(build_omissions([(*tags[:3],0x20)]), b'non-inline HFS Plus attribute')
        image = bytearray(all_losses)
        image[BLOCK] &= ~0x02
        review(image, b'claimed HFS Plus block is marked free')
        path.write_bytes(image)
        broken = subprocess.run([tool, 'review-hfs-plus-omissions', str(path)], capture_output=True)
        assert not broken.stdout and broken.returncode == 1, broken
        assert path.read_bytes() == image


        def plan(image, needle, ok=False, *target):
            run(image, needle, ok, [tool, 'plan-hfs-standard', str(path), *target])

        plan(clean, b'Minimum FileDisk: 1600 sectors (geometry: 13 sectors)', True)
        plan(clean, b'file forks: 2 blocks', True)
        plan(build_ownership(sibling='Second'), b'file forks: 4 blocks', True)
        plan(clean, b'alternate MDB at sector 1598', True)
        plan(clean, b'The selected target is smaller', False, '1599')
        plan(clean, b'must be smaller than 2 GiB', False, '4194304')
        # One sector of slack is unavoidable exactly at a bitmap expansion.
        plan(clean, b'4102 sectors, 512-byte allocation blocks', True, '4102')
        plan(clean, b'Bitmap: 1 sectors', True, '4102')
        plan(clean, b'Bitmap: 1 sectors', True, '4103')
        plan(clean, b'Bitmap: 2 sectors', True, '4104')
        # 65,535 allocation blocks fit at 512 B; the next sector moves
        # to 1 KiB blocks rather than wasting otherwise usable space.
        plan(clean, b'65556 sectors, 512-byte allocation blocks', True, '65556')
        plan(clean, b'65557 sectors, 1024-byte allocation blocks', True, '65557')
        plan(clean, b'4194303 sectors, 32768-byte allocation blocks', True, '4194303')
        plan(all_losses, b'Extended attributes are outside')
        run(clean, b'Target: 2048 sectors', True,
            [tool, 'PLANHFSSTANDARD', f'FROM={path}', 'TARGETSECTORS=2048'])


        # The writer creates a fresh flat Classic volume and never replaces
        # its source or an existing destination, including hard links.
        destination = pathlib.Path(work) / 'new.hfv'
        classic = bytearray(clean)
        record = fork_record_offset(classic, 'Demo')
        classic[record+3] |= 1  # Classic lock remains on the destination.
        classic[record+48:record+56] = b'APPLTEST'
        write(classic, record+12, 'II', 0xD0000001, 0xD0000002)
        write(classic, record+28, 'I', 0xD0000003)
        data, resource = bytes(range(140)), bytes(reversed(range(145)))
        classic[8*BLOCK:8*BLOCK+len(data)] = data
        classic[9*BLOCK:9*BLOCK+len(resource)] = resource

        def convert(image, needle, ok=False, *target):
            run(image, needle, ok, [tool, 'convert-hfs-standard', str(path),
                                    str(destination), *target])

        convert(classic, b'Verified new HFS Standard image', True)
        expected_flat = destination.read_bytes()
        destination.unlink()
        wrapped = hfs_wrapper(classic)
        convert(wrapped, b'Verified new HFS Standard image', True)
        assert destination.read_bytes() == expected_flat
        destination.unlink()
        for off in (2*SECTOR+124, len(wrapped)-2*SECTOR+124, 3*SECTOR, 2*SECTOR+11):
            corrupt = bytearray(wrapped)
            corrupt[off] ^= 0x08
            convert(corrupt, b'Unverified HFS wrapper')
            assert not destination.exists()
        corrupt = bytearray(wrapped)
        corrupt[9*SECTOR+len(classic)-2*SECTOR+288] ^= 0x08
        convert(corrupt, b'Primary and alternate HFS Plus layout')
        assert not destination.exists()

        # Full English 8.1 QA has 1,173 items including its volume root.
        for count in (1173, 1536):
            large = large_catalog(count)
            convert(large, b'Verified new HFS Standard image', True)
            assert struct.unpack_from('>I', destination.read_bytes(), 2*SECTOR+84)[0] == count-1
            assert path.read_bytes() == large
            destination.unlink()
        convert(large_catalog(1537), b'Catalog exceeds the initial conversion item limit')
        assert not destination.exists()

        # Check Classic order for common punctuation, with case folding
        # and underscore after Roman letters. Verify all sibling keys,
        # spanning multiple leaf nodes, without changing their spelling.
        punct = build_ownership(file='A-File', additional=('A.File', 'A0File', 'A_File', 'AAFile'))
        for i in range(5):
            punct[(8+2*i)*BLOCK:(8+2*i)*BLOCK+3] = bytes([i])*3
        convert(punct, b'Verified new HFS Standard image', True)
        def classic_order(target, parent=80):
            mdb = target[2*SECTOR:3*SECTOR]
            alloc = struct.unpack_from('>I', mdb, 20)[0]
            base = struct.unpack_from('>H', mdb, 28)[0]*SECTOR
            catalog = base + struct.unpack_from('>H', mdb, 150)[0]*alloc
            leaves = struct.unpack_from('>I', target, catalog+28)[0]
            ordered = []
            for leaf in range(1, leaves+1):
                node = target[catalog+leaf*SECTOR:catalog+(leaf+1)*SECTOR]
                for i in range(struct.unpack_from('>H', node, 10)[0]):
                    at = struct.unpack_from('>H', node, SECTOR-2*(i+1))[0]
                    if struct.unpack_from('>I', node, at+2)[0] == parent and node[at+6]:
                        ordered.append(node[at+7:at+7+node[at+6]])
            return ordered

        ordered = classic_order(destination.read_bytes())
        assert ordered == [b'A-File', b'A.File', b'A0File', b'AAFile', b'A_File'], ordered
        destination.unlink()
        convert(build_ownership(file='A+File'), b'outside the initial HFS Standard writer subset')
        assert not destination.exists()
        convert(build_ownership(file='Zażółć'), b'requires a Classic text encoding')
        assert not destination.exists()
        convert(build_ownership(file='A'*32), b'name exceeds 31 bytes')
        assert not destination.exists()
        convert(build_ownership(file='A_File', sibling='a_fILE'), b'Names collide')
        assert not destination.exists()

        def convert_ce(image, needle, ok=False):
            run(image, needle, ok, [tool, 'convert-hfs-standard', str(path),
                                    str(destination), 'MACCE'])

        artifact_name = 'OpenFolderListDF\r'
        artifact = build_ownership(file=artifact_name, parent=2)
        location = fork_record_offset(artifact, artifact_name)
        artifact[location+48:location+56] = b'FOLDMACS'
        write(artifact, location+56, 'H', 0x4000)
        artifact[location+88:location+168] = bytes(80)
        artifact[BLOCK+1] &= 0x7f
        for off in (2*SECTOR, len(artifact)-2*SECTOR):
            write(artifact, off+48, 'I', BLOCKS-7)
        sample = bytes(range(145))
        artifact[9*BLOCK:9*BLOCK+len(sample)] = sample
        convert_ce(hfs_wrapper(artifact), b'Verified new HFS Standard image', True)
        result = destination.read_bytes()
        assert b'OpenFolderListDF\r' in classic_order(result, parent=2)
        assert sample in result
        destination.unlink()
        invalid = bytearray(artifact)
        invalid[location+48] = ord('X')
        convert_ce(invalid, b'control character')
        assert not destination.exists()
        convert_ce(build_ownership(file='Arbitrary\r'), b'control character')
        assert not destination.exists()
        ce_punct = ('Q™Z', 'Q?Z', 'Q/Z', 'Q+Z', 'Q-Z')
        convert_ce(build_ownership(file=ce_punct[0], additional=ce_punct[1:]),
                   b'Verified new HFS Standard image', True)
        assert classic_order(destination.read_bytes()) == [n.encode('mac_latin2') for n in
                                                            ('Q+Z', 'Q-Z', 'Q/Z', 'Q?Z', 'Q™Z')]
        destination.unlink()

        # Guest rank: A < a-ogonek < C-acute < B < underscore.
        mixed = ('QA-_X', 'QA-BX', 'QA-ĆX', 'qa-ąx', 'QA-AX')
        prepared = tuple(unicodedata.normalize('NFD', name) for name in mixed)
        convert_ce(build_ownership(file=prepared[0], additional=prepared[1:]),
                   b'Verified new HFS Standard image', True)
        ordered = classic_order(destination.read_bytes())
        assert ordered == [n.encode('mac_latin2') for n in reversed(mixed)], ordered
        destination.unlink()
        convert_ce(build_ownership(file='QA-Zażółć', sibling='qa-zażółć'),
                   b'Names collide')
        assert not destination.exists()
        convert_ce(build_ownership(file='😀'), b'experimental Macintosh Central European subset')
        assert not destination.exists()
        convert_ce(build_ownership(file='ZA-' + 'C\u0301'*28),
                   b'Verified new HFS Standard image', True)
        assert classic_order(destination.read_bytes()) == [b'ZA-'+bytes([0x8c])*28]
        destination.unlink()
        convert_ce(build_ownership(file='ZA-' + 'C\u0301'*29),
                   b'name exceeds 31 bytes')
        assert not destination.exists()
        convert_ce(build_ownership(file='Ł', sibling='ł'),
                   b'Verified new HFS Standard image', True)
        assert classic_order(destination.read_bytes()) == [bytes([0xb8]),bytes([0xfc])]
        destination.unlink()
        ce = build_ownership(file='Ł')
        run(ce, b'destination Mac must use that encoding', True,
            [tool, 'CONVERTHFSSTANDARD', f'FROM={path}', f'TO={destination}',
             'TARGETSECTORS=2048', 'MACCE'])
        assert destination.stat().st_size == 2048*SECTOR
        if dispatch:
            subprocess.run([dispatch, str(path), str(destination), 'macce'], check=True)
        destination.unlink()
        run(ce, b'Verified new HFS Standard image', True,
            [tool, 'qa-convert-hfs-standard-macce', str(path), str(destination)])
        destination.unlink()
        rejected = subprocess.run([tool, 'convert-hfs-standard', str(path),
                                   str(destination), 'MACCE=0'], capture_output=True)
        assert rejected.returncode == 2 and b'A switch does not take a value' in rejected.stderr
        assert not destination.exists()



        # 61 keys in the measured English Mac OS 8.1 raw leaf order.
        roman_order = [bytes.fromhex(k) for k in (
            "49636F6E0D 51412D0D58 51412D2058 51412D2158 51412D2258 51412D2458 51412D2658 51412D2758 51412D2858 51412D2958 51412D2B58 51412D2C58 51412D2D58 51412D2E58 51412D2F58 51412D3058 51412D3158 51412D3258 51412D3358 51412D3458 51412D3558 51412D3658 51412D3758 51412D3858 51412D3958 51412D3F58 51412D4158 51412D4258 51412D4358 51412D8258 51412D4458 51412D4558 51412D4658 51412D4758 51412D4858 51412D4958 51412D4A58 51412D4B58 51412D4C58 51412D4D58 51412D4E58 51412D8458 51412D4F58 51412D5058 51412D5158 51412D5258 51412D5358 51412D7461696C0D 51412D5458 51412D5558 51412D5658 51412D5758 51412D5858 51412D5958 51412D5A58 51412D5F58 51412DA158 51412DA858 51412DAA58 51412DC458 51412DD158"
        ).split()]
        names = [unicodedata.normalize('NFD', k.decode('mac_roman')) for k in reversed(roman_order)]
        roman = large_catalog(len(names)+1, names)
        run(roman, b'Names use Macintosh Roman', True,
            [tool, 'CONVERTHFSSTANDARD', f'FROM={path}', f'TO={destination}', 'MACROMAN'])
        assert classic_order(destination.read_bytes(), 2) == roman_order
        assert path.read_bytes() == roman
        destination.unlink()
        roman_plugin = build_ownership(file='Icon\r', sibling='Quote/Ñ?')
        convert(roman_plugin, b'Names use Macintosh Roman', True, '1600', 'MACROMAN')
        if dispatch:
            subprocess.run([dispatch, str(path), str(destination), 'macroman'], check=True)
        destination.unlink()
        for bad, expected in ((('QA-Ç', 'qa-ç'), b'Names collide'),
                              (('QA-Ñ', 'qa-ñ'), b'Names collide'),
                              (('X\nY',), b'control character'),
                              (('X:Y',), b'path separator'),
                              (('Ł',), b'verified Macintosh Roman subset')):
            convert(large_catalog(len(bad)+1, bad), expected, False, 'MACROMAN')
            assert not destination.exists()
        convert(large_catalog(2, ('Icon\r',)), b'control character')
        assert not destination.exists()
        conflict = subprocess.run([tool, 'convert-hfs-standard', str(path),
                                   str(destination), 'MACCE', 'MACROMAN'], capture_output=True)
        assert conflict.returncode == 2 and b'not both' in conflict.stderr and not destination.exists()

        convert(all_losses, b'Extended attributes are outside')
        assert not destination.exists()
        # Older Classic volume: generic startup folder in both headers
        # and a typed System with a valid version resource, but no [3].
        from test_mac_system import resource as classic_version_resource
        legacy = build_ownership(file='System')
        for header in (2*SECTOR, len(legacy)-2*SECTOR):
            write(legacy, header+80, 'I', 80)
            write(legacy, header+92, 'I', 0)
        system = fork_record_offset(legacy, 'System')
        legacy[system+48:system+56] = b'zsysMACS'
        system_resource = classic_version_resource(0x08, 0x10)
        write(legacy, system+168, 'Q', len(system_resource))
        legacy[9*BLOCK:9*BLOCK+len(system_resource)] = system_resource
        if dispatch:
            for country, primary, alternate, hint in (
                    (42, 0, 0, 2), (2, 0, 0, 1), (255, 0, 0, 0),
                    (255, 1 << 29, 1 << 29, 2), (255, 1, 1, 1),
                    (42, 1, 1, 0), (255, 1, 1 << 29, 0),
                    (255, 1 | (1 << 29), 1 | (1 << 29), 0)):
                sample = bytearray(legacy)
                for header, bits in ((2*SECTOR, primary), (len(sample)-2*SECTOR, alternate)):
                    write(sample, header+72, 'Q', bits)
                    write(sample, header+92, 'I', 80)
                write(sample, 9*BLOCK+72, 'H', country)
                path.write_bytes(sample)
                subprocess.run([dispatch, str(path), str(hint), 'hint'], check=True)
                assert path.read_bytes() == sample
        for variant in ('valid', 'osx', 'different-headers', 'bad-resource', 'wrong-file-type'):
            sample = bytearray(legacy)
            if variant == 'osx':
                write(sample, 2*SECTOR+100, 'I', 80)  # Finder's OS X field.
            elif variant == 'different-headers':
                write(sample, len(sample)-2*SECTOR+80, 'I', 2)
            elif variant == 'bad-resource':
                write(sample, 9*BLOCK+170, 'I', 0x00ffffff)
            elif variant == 'wrong-file-type':
                sample[system+48:system+52] = b'APPL'
            convert(sample, b'Verified new HFS Standard image', True)
            target = destination.read_bytes()
            for header in (2*SECTOR, len(target)-2*SECTOR):
                assert struct.unpack_from('>I', target, header+92)[0] == (80 if variant == 'valid' else 0)
            if variant == 'valid':
                result = subprocess.run([tool, 'inspect-mac-system', str(destination)], check=True,
                                        capture_output=True)
                assert b'Mac OS 8.1' in result.stdout, result
                if dispatch:
                    subprocess.run([dispatch, str(path), str(destination)], check=True)
            destination.unlink()
        # Synthetic boot bytes, never extracted Apple code or executed.
        startup = bytearray(1024)
        write(startup, 0, 'HHH', 0x4c4b, 0x6000, 0x86)
        startup[10:17] = b'\x06System'
        startup[26:33] = b'\x06Finder'
        startup[-32:] = bytes(range(32))

        def boot_resource(major=0x08, minor=0x10, boot_id=1, duplicate=False, split=False):
            blob = bytearray(6144 if split else 2048)
            data, rmap = (4032, 5376) if split else (64, 1280)
            refs = 3 if duplicate else 2
            size = 28 + 2 + 16 + 12 * refs
            write(blob, 0, '4I', data, rmap, 12 + 4 + len(startup), size)
            blob[rmap:rmap+16] = blob[:16]
            write(blob, rmap+24, 'HHH', 28, size, 1)
            blob[rmap+30:rmap+34] = b'vers'
            write(blob, rmap+34, 'HH', 0, 18)
            blob[rmap+38:rmap+42] = b'boot'
            write(blob, rmap+42, 'HH', int(duplicate), 30)
            write(blob, rmap+46, 'HHII', 1, 0xffff, 0, 0)
            for x in range(refs-1):
                write(blob, rmap+58+12*x, 'HHII', boot_id, 0xffff, 12, 0)
            write(blob, data, 'I8B', 8, major, minor, 0x80, 0, 0, 0, 0, 0)
            write(blob, data+12, 'I', len(startup))
            blob[data+16:data+16+len(startup)] = startup
            return blob

        # Polish Mac OS 8.1's native HFS wrapper preserved FinderInfo[0]
        # only in the active inner header. Exact typed, readable payloads
        # corroborate it; the outer Classic shell is not the witness.
        for variant in ('native8.1', 'flat', 'conflict', 'osx', 'wrong-finder',
                        'wrong-creator', 'no-finder', 'duplicate-system', 'bad-boot'):
            others = ('DuplicateSystem',) if variant == 'duplicate-system' else ()
            finder = None if variant == 'no-finder' else 'Finder'
            sample = build_ownership(file='System', sibling=finder, additional=others)
            primary, alternate = 2*SECTOR, len(sample)-2*SECTOR
            write(sample, primary+80, 'I', 80)
            write(sample, alternate+80, 'I', 2 if variant == 'conflict' else 0)
            write(sample, primary+92, 'I', 0)
            write(sample, alternate+92, 'I', 0)
            if variant == 'osx':
                write(sample, primary+100, 'I', 99)
            sysrec = fork_record_offset(sample, 'System')
            sample[sysrec+48:sysrec+56] = b'zsysMACS'
            if finder:
                findrec = fork_record_offset(sample, finder)
                sample[findrec+48:findrec+56] = {
                    'wrong-finder': b'APPLMACS',
                    'wrong-creator': b'FNDRTEST',
                }.get(variant, b'FNDRMACS')
            if others:
                rec = fork_record_offset(sample, others[0])
                sample[rec+48:rec+56] = b'zsysMACS'
            system_boot_resource = boot_resource(boot_id=2 if variant == 'bad-boot' else 1)
            write(sample, sysrec+168, 'Q', len(system_boot_resource))
            sample[9*BLOCK:9*BLOCK+len(system_boot_resource)] = system_boot_resource
            blob = sample if variant == 'flat' else hfs_wrapper(sample)
            convert(blob, b'Verified new HFS Standard image', True)
            target = destination.read_bytes()
            blessed = variant == 'native8.1'
            assert target[:1024] == (startup if blessed else bytes(1024)), variant
            for header in (2*SECTOR, len(target)-2*SECTOR):
                assert struct.unpack_from('>I', target, header+92)[0] == (80 if blessed else 0), variant
            destination.unlink()

        for variant in ('valid', 'split', 'version', 'wrong-id', 'duplicate',
                        'wrong-finder-type', 'wrong-system-name', 'invalid-jump',
                        'no-blessing', 'wrong-size', 'truncated-map', 'different-finder-name'):
            sysname = 'System Renamed' if variant == 'wrong-system-name' else 'System'
            findername = 'Finder Renamed' if variant == 'different-finder-name' else 'Finder'
            sample = build_ownership(file=sysname, sibling=findername)
            sysrec = fork_record_offset(sample, sysname)
            findrec = fork_record_offset(sample, findername)
            sample[sysrec+48:sysrec+56] = b'zsysMACS'
            sample[findrec+48:findrec+56] = b'APPLMACS' if variant == 'wrong-finder-type' else b'FNDRMACS'
            size = (0 if variant == 'no-blessing' else 80)
            for header in (2*SECTOR, len(sample)-2*SECTOR):
                write(sample, header+92, 'I', size)
            rf = boot_resource(major=0x09 if variant == 'version' else 0x08,
                               boot_id=2 if variant == 'wrong-id' else 1,
                               duplicate=variant == 'duplicate', split=variant == 'split')
            if variant == 'invalid-jump':
                write(rf, 64+16+4, 'H', 2)
            if variant == 'wrong-size':
                write(rf, 64+12, 'I', 1023)
            if variant == 'truncated-map':
                write(rf, 1280+42, 'HH', 1, 30)
            write(sample, sysrec+168, 'Q', len(rf))
            if variant == 'split':
                write(sample, sysrec+168+12, '5I', 2, 9, 1, 18, 1)
                sample[9*BLOCK:10*BLOCK] = rf[:BLOCK]
                sample[18*BLOCK:18*BLOCK+len(rf)-BLOCK] = rf[BLOCK:]
                sample[BLOCK+18//8] |= 0x80 >> (18%8)
                for header in (2*SECTOR, len(sample)-2*SECTOR):
                    free = struct.unpack_from('>I', sample, header+48)[0]
                    write(sample, header+48, 'I', free-1)
            else:
                sample[9*BLOCK:9*BLOCK+len(rf)] = rf
            sample[:1024] = b'X'*1024  # Source boot sectors must never be copied.
            eligible = variant in ('valid', 'split')
            convert(sample, b'Classic boot blocks copied' if eligible else
                    b'Classic boot blocks were not copied', True)
            assert destination.read_bytes()[:1024] == (startup if eligible else bytes(1024)), variant
            assert path.read_bytes() == sample, variant
            if variant == 'valid' and dispatch:
                subprocess.run([dispatch, str(path), str(destination)], check=True)
            destination.unlink()
        if dispatch:
            # Both source forks contain distinctive bytes; the reviewed copy must
            # match the strict result from the source with no attributes at all.
            attr_source = bytearray(all_losses)
            attr_record = fork_record_offset(attr_source, 'Demo')
            attr_source[attr_record+3] |= 1
            attr_source[attr_record+48:attr_record+56] = b'APPLTEST'
            write(attr_source, attr_record+12, 'II', 0xD0000001, 0xD0000002)
            write(attr_source, attr_record+28, 'I', 0xD0000003)
            attr_source[8*BLOCK:8*BLOCK+len(data)] = data
            attr_source[9*BLOCK:9*BLOCK+len(resource)] = resource
            convert(classic, b'Preserved Classic System Folder CNID 80', True, '1600')
            expected = destination.read_bytes()
            path.write_bytes(attr_source)
            subprocess.run([dispatch, str(path), str(destination), 'approve'], check=True)
            assert path.read_bytes() == attr_source
            date_source = bytearray(attr_source)
            write(date_source, attr_record+20, 'II', 0xD0123456, 0xD09ABCDE)
            review(date_source, b'DollyQA:System Folder:Demo (CNID 81): extra timestamps, attributeModDate / accessDate, 8 bytes', True)
            subprocess.run([dispatch, str(path), str(destination), 'approve-dates'], check=True)
            assert path.read_bytes() == date_source
            assert destination.read_bytes() == expected
            bsd_source = bytearray(attr_source)
            write(bsd_source, attr_record+32, 'IIHHI', 0x1234, 0x5678, 0, 0x81A4, 0)
            review(bsd_source, b'DollyQA:System Folder:Demo (CNID 81): BSD permissions, BSD owner ID / group ID / rwx, 16 bytes', True)
            subprocess.run([dispatch, str(path), str(destination), 'approve-bsd'], check=True)
            assert path.read_bytes() == bsd_source
            assert destination.read_bytes() == expected
            destination.unlink()
        date_only = bytearray(classic)
        write(date_only, record+24, 'I', 0xD0120000)
        review(date_only, b'extra timestamps', True)
        convert(date_only, b'Unrepresentable HFS Plus timestamps')
        assert not destination.exists()
        convert(classic, b'The selected target is smaller', False, '1599')
        assert not destination.exists()
        plus_alias = bytearray(classic)
        write(plus_alias, record+56, 'H', 0x8000)
        convert(plus_alias, b'Finder alias has no supported Classic alis record')
        assert not destination.exists()

        def classic_alias_sample(folder=False):
            img = build_ownership(sibling='Shortcut')
            volume_date, object_date = 0xD000ABCD, 0xD1000001
            for header in (2*SECTOR, len(img)-2*SECTOR):
                write(img, header+16, 'I', volume_date)
            target = fork_record_offset(img, 'System Folder' if folder else 'Demo')
            write(img, target+12, 'I', object_date)
            if not folder:
                img[target+48:target+56] = b'TEXTTEST'
            alias_entry = fork_record_offset(img, 'Shortcut')
            write(img, alias_entry+56, 'H', 0x8000)
            a = bytearray(150)
            write(a, 6, 'HH', 2, int(folder))
            a[10:18] = b'\x07DollyQA'
            write(a, 38, 'IHHI', volume_date, 0x4244, 0, 2 if folder else 80)
            name = b'System Folder' if folder else b'Demo'
            a[50:51+len(name)] = bytes([len(name)]) + name
            write(a, 114, 'II', 80 if folder else 81, object_date)
            if not folder:
                a[122:130] = b'TEXTTEST'
            write(a, 130, 'HH', 2 if folder else 1, 1)
            for tag, payload in ((0, b'DollyQA' if folder else b'System Folder'),
                                 (1, b'' if folder else struct.pack('>I', 80)),
                                 (2, b'DollyQA:System Folder' + (b'' if folder else b':Demo')),
                                 (65535, b'')):
                a += struct.pack('>HH', tag, len(payload)) + payload + bytes(len(payload) % 2)
            write(a, 4, 'H', len(a))
            resource = bytearray(434)
            write(resource, 0, '4I', 16, 384, 4 + len(a), 50)
            write(resource, 16, 'I', len(a))
            resource[20:20+len(a)] = a
            resource[384:400] = resource[:16]
            write(resource, 408, 'HHHH', 28, 50, 0, 0)
            resource[414:418] = b'alis'
            write(resource, 418, 'HHHHII', 0, 10, 0, 0xFFFF, 0, 0)
            write(img, alias_entry+168, 'Q', len(resource))
            img[11*BLOCK:11*BLOCK+len(resource)] = resource
            return img, resource

        for folder in (False, True):
            alias_image, alias_resource = classic_alias_sample(folder)
            convert(alias_image, b'Verified new HFS Standard image', True, '1600', 'MACROMAN')
            out = destination.read_bytes()
            assert out.count(alias_resource) == 1
            assert classic_order(out) == [b'Demo', b'Shortcut']
            assert path.read_bytes() == alias_image
            destination.unlink()
        local_alias, alias_resource = classic_alias_sample()
        stale = bytearray(local_alias)
        write(stale, 11*BLOCK+20+130, 'H', 2)
        absolute = bytearray(local_alias)
        write(absolute, 11*BLOCK+20+130, 'HH', 65535, 65535)
        convert(absolute, b'Verified new HFS Standard image', True, '1600', 'MACROMAN')
        expected_absolute = destination.read_bytes()
        destination.unlink()
        convert(stale, b'Verified new HFS Standard image', True, '1600', 'MACROMAN')
        assert destination.read_bytes() == expected_absolute
        assert path.read_bytes() == stale
        destination.unlink()
        for change_at, fmt, value, reason in (
                (6, 'H', 3, b'no supported Classic alis record'),
                (38, 'I', 1, b'does not identify this fixed'),
                (42, 'H', 0x482b, b'does not identify this fixed'),
                (46, 'I', 2, b'target does not match'),
                (114, 'I', 82, b'target does not match'),
                (118, 'I', 0xD1000002, b'target does not match'),
                (130, 'H', 0, b'invalid relative path levels'),
                (132, 'H', 65535, b'invalid relative path levels'),
                (150, 'H', 9, b'path does not match'),
                (152, 'H', 65535, b'path does not match'),
                (alias_resource.index(b':Demo')-20+1, 'B', ord('X'), b'path does not match')):
            damaged = bytearray(local_alias)
            write(damaged, 11*BLOCK+20+change_at, fmt, value)
            convert(damaged, reason, False, '1600', 'MACROMAN')
            assert path.read_bytes() == damaged and not destination.exists()
        plus_mode = bytearray(classic)
        write(plus_mode, record+42, 'H', 0x81A4)
        convert(plus_mode, b'Unrepresentable HFS Plus BSD permissions')
        assert not destination.exists()
        bsd_folder = bytearray(classic)
        folder_record = fork_record_offset(bsd_folder, 'System Folder')
        write(bsd_folder, folder_record+32, 'IIHHI', 20, 50, 0, 0x41ED, 0)
        review(bsd_folder, b'DollyQA:System Folder (CNID 80): BSD permissions', True)
        for off, fmt, value in [(41, 'B', 0x20), (42, 'H', 0x89A4),
                                (44, 'I', 25), (42, 'H', 0x01A4)]:
            special = bytearray(plus_mode)
            write(special, record+off, fmt, value)
            review(special, b'BSD flags or special metadata')
            if dispatch:
                subprocess.run([dispatch, str(path), 'reject-unsafe'], check=True)
            assert not destination.exists()
        special = bytearray(plus_mode)
        write(special, record+42, 'H', 0xA1FF)
        review(special, b'Special file type')
        assert not destination.exists()
        destination.write_bytes(b'old')
        convert(classic, b'Existing files are protected.')
        assert destination.read_bytes() == b'old'
        destination.unlink()
        run(classic, b'Existing files are protected.', False,
            [tool, 'CONVERTHFSSTANDARD', f'FROM={path}', f'TO={path}'])
        # Pure directories may have no fork descriptors at all.
        convert(large_catalog(1), b'Verified new HFS Standard image', True, '1600')
        empty = destination.read_bytes()
        assert empty[2*SECTOR:2*SECTOR+2] == b'BD'
        destination.unlink()

        # One contiguous data fork uses 4,096 Classic allocation bits
        # on its own. The projected occupied prefix spans two bitmap
        # sectors and includes a partial byte; leave room for padding.
        cross = build_ownership()
        data_blocks = 512
        total = 10 + data_blocks + 1
        cross.extend(bytes(total*BLOCK-len(cross)))
        data_payload = b'\x92\xa5\x10\xbb'*(data_blocks*BLOCK//4)
        cross[10*BLOCK:(10+data_blocks)*BLOCK] = data_payload
        cross[BLOCK:2*BLOCK] = bytes(BLOCK)
        used_blocks = {0, 1, 2, 3, 4, 9, total-1}
        used_blocks.update(range(10, total-1))
        for b in used_blocks:
            cross[BLOCK+b//8] |= 0x80>>(b%8)
        write(cross, 2*SECTOR+44, 'II', total, total-len(used_blocks))
        cross[-2*SECTOR:-SECTOR] = cross[2*SECTOR:3*SECTOR]
        write(cross, fork_record_offset(cross,'Demo')+88, 'Q4I',
              len(data_payload), BLOCK, data_blocks, 10, data_blocks)
        convert(cross, b'Verified new HFS Standard image', True, '5000')
        big = destination.read_bytes()
        mdb = big[2*SECTOR:3*SECTOR]
        count, start, free = struct.unpack_from('>H8xH4xH', mdb, 18)
        used = count-free
        assert used > 4096 and used%8
        pool = bytearray((start-3)*SECTOR)
        for b in range(used):
            pool[b//8] |= 0x80>>(b%8)
        assert big[3*SECTOR:start*SECTOR] == pool
        assert data_payload in big
        assert path.read_bytes() == cross
        if dispatch:
            subprocess.run([dispatch, str(path), str(destination)], check=True)
        destination.unlink()

        for sectors, alloc in [(1600, 512), (66000, 1024)]:
            run(classic, b'Preserved Classic System Folder CNID 80', True,
                [tool, 'CONVERTHFSSTANDARD', f'FROM={path}', f'TO={destination}',
                 f'TARGETSECTORS={sectors}'])
            target = destination.read_bytes()
            assert len(target) == sectors*SECTOR
            mdb = target[2*SECTOR:3*SECTOR]
            assert mdb == target[-2*SECTOR:-SECTOR]
            assert mdb[:2] == b'BD'
            assert struct.unpack_from('>I', mdb, 92)[0] == 80
            assert struct.unpack_from('>I', mdb, 20)[0] == alloc
            base = struct.unpack_from('>H', mdb, 28)[0]*SECTOR
            catalog = base + struct.unpack_from('>H', mdb, 150)[0]*alloc
            leaves = struct.unpack_from('>I', target, catalog+28)[0]
            matches = []
            for leaf in range(1, leaves+1):
                node = target[catalog+leaf*SECTOR:catalog+(leaf+1)*SECTOR]
                for i in range(struct.unpack_from('>H', node, 10)[0]):
                    at = struct.unpack_from('>H', node, SECTOR-2*(i+1))[0]
                    if node[at+6:at+11] == b'\x04Demo':
                        matches.append(at)
                        r = (at + node[at] + 2) & ~1
                        assert node[r+2] & 1  # Classic lock.
                        assert node[r+4:r+12] == b'APPLTEST'
                        assert struct.unpack_from('>I', node, r+20)[0] == 81
                        assert struct.unpack_from('>III', node, r+44) == (0xD0000001, 0xD0000002, 0xD0000003)
                        for field, expected in [(74, data), (86, resource)]:
                            first, blocks = struct.unpack_from('>HH', node, r+field)
                            assert blocks == 1
                            start = base + first*alloc
                            assert target[start:start+len(expected)] == expected
            assert len(matches) == 1
            if dispatch:
                subprocess.run([dispatch, str(path), str(destination)], check=True)
            destination.unlink()
        assert list(path.parent.iterdir()) == [path], list(path.parent.iterdir())


if __name__ == '__main__':
    main(*sys.argv[1:])
