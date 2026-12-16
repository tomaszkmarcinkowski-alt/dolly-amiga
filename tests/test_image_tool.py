import pathlib
import struct
import subprocess
import sys
import tempfile


AMIGADOS = len(sys.argv)>2 and sys.argv[2]=="AMIGADOS"
COMMANDS = {
    "split": ("SPLIT", "FROM TO PARTSECTORS"),
    "verify": ("VERIFY", "FROM"),
    "join": ("JOIN", "FROM TO"),
    "export-apple": ("EXPORTAPPLE", "FROM TO ENTRY"),
    "import-apple": ("IMPORTAPPLE", "FROM DRIVER TO"),
    "resize-ffs": ("RESIZEFFS", "FROM TO START SOURCESECTORS TARGETSECTORS RESERVED BLOCKBYTES"),
    "resize-pfs-flat": ("RESIZEPFS", "FROM TO TARGETSECTORS"),
    "prepare-sfs-purge": ("PREPARESFS", "FROM TO START SOURCESECTORS TARGETSECTORS"),
    "check-sfs-purge": ("CHECKSFS", "FROM WORKING START SOURCESECTORS TARGETSECTORS"),
    "finish-sfs-purge": ("FINISHSFS", "FROM WORKING TO START SOURCESECTORS TARGETSECTORS DESTINATIONLBA"),
}


def named_args(args):
    verb, keys = COMMANDS[args[0]]
    keys = iter(keys.split())
    pairs = []
    position = 0
    for value in args[1:]:
        if value == "--preview":
            assert verb == "RESIZEPFS" and position == 1
            next(keys)
            position += 1
        if isinstance(value, str) and value.startswith("--"):
            pairs.append([value[2:].upper()])
        else:
            key = next(keys)
            pairs.append([key.lower(), str(value)] if position % 2 else [f"{key}={value}"])
            position += 1
    return [verb, *(token for pair in reversed(pairs) for token in pair)]


def run(tool, *args, success=True):
    invocation = named_args(args) if AMIGADOS else list(map(str, args))
    result = subprocess.run([tool, *invocation], capture_output=True)
    assert (result.returncode == 0) == success, (
        result.args, result.stdout, result.stderr
    )
    return result


def test_prepare_sfs_purge(tool, folder):
    start, sectors = 4, 32
    source = folder / "sfs-source.hdf"
    working = folder / "sfs-working.hdf"
    image = bytearray((start + sectors + 2) * 512)
    image[:4] = b"RDSK"

    def offset(number):
        return (start + number) * 512

    def put(number, at, value):
        struct.pack_into(">I", image, offset(number) + at, value)

    def seal(number, tag):
        at = offset(number)
        image[at:at + 4] = tag
        put(number, 4, 0)
        put(number, 8, number)
        put(number, 4, (-2 - sum(struct.unpack_from(">128I", image, at))) & 0xffffffff)

    for number in (0, sectors - 1):
        image[offset(number) + 13] = 4
        image[offset(number) + 20] = 64
        for at, value in ((36, start * 512), (44, (start + sectors) * 512),
                          (48, sectors), (52, 512), (96, 7), (100, 2),
                          (104, 3), (108, 6), (112, 1)):
            put(number, at, value)
        seal(number, b"SFS\x02")

    allocated = {0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 12, 24, 25, 31}
    for number in set(range(sectors)) - allocated:
        image[offset(7) + 12 + number // 8] |= 128 >> (number % 8)
    seal(7, b"BTMP")
    seal(5, b"TROK")
    for number, parent, node, data, size, name, flags in (
        (3, 0, 1, 10, 8, b"Volume", 128),
        (8, 1, 2, 0, 9, b".recycled", 128),
        (9, 2, 4, 24, 0, b"Deleted", 0),
    ):
        for at, value in ((12, parent), (28, node), (36, data), (40, size)):
            put(number, at, value)
        base = offset(number)
        image[base + 50] = flags
        image[base + 51:base + 51 + len(name)] = name
    image[offset(9) + 44] = 4  # 1024-byte SFS/2 file size
    for at, value in ((476, 2), (480, 1), (484, sectors - len(allocated))):
        put(3, at, value)
    for number in (3, 8, 9):
        seal(number, b"OBJC")
    for at, value in ((12, 1), (16, 1), (20, 3), (30, 8), (50, 9)):
        put(1, at, value)
    seal(1, b"NDC ")
    image[offset(6) + 13:offset(6) + 16] = bytes((2, 1, 16))
    struct.pack_into(">8I", image, offset(6) + 16, 12, 0, 0x80000005, 1, 24, 0, 0x80000004, 2)
    seal(6, b"BNDC")
    image[offset(2) + 20] = 32
    put(2, 24, 2)
    retained_admin = 0xf2000000 | (1 << (31 - (10 - 2)))
    deleted_admin = 1 << (31 - (9 - 2))
    put(2, 28, retained_admin | deleted_admin)
    seal(2, b"ADMC")
    seal(10, b"HTAB")
    image[offset(12):offset(12) + 512] = bytes(range(256)) * 2
    source.write_bytes(image)

    result = run(tool, "prepare-sfs-purge", source, working, start, sectors, 20)
    assert b"Verified working image" in result.stdout
    assert b'Recycle file "Deleted": 1024 bytes, 2 allocated blocks, 2 at or beyond the new end root.' in result.stdout
    assert working.read_bytes() == image
    flat = folder / "sfs-flat.hdf"
    result = run(tool, "prepare-sfs-purge", source, flat, start, sectors, 20, "--flat")
    assert b"Verified flat partition working image" in result.stdout
    untouched_flat = flat.read_bytes()
    assert len(untouched_flat) == sectors * 512
    assert untouched_flat[512:-512] == image[offset(1):offset(sectors - 1)]
    for root in (untouched_flat[:512], untouched_flat[-512:]):
        assert struct.unpack_from(">QQ", root, 32) == (0, sectors * 512)
    run(tool, "check-sfs-purge", source, flat, start, sectors, 20, success=False)
    partial = folder / "sfs-split-extent.hdf"
    result = run(tool, "prepare-sfs-purge", source, partial, start, sectors, 26)
    assert b'Recycle file "Deleted": 1024 bytes, 2 allocated blocks, 1 at or beyond the new end root.' in result.stdout
    assert partial.read_bytes() == image
    for output in (working, source):
        run(tool, "prepare-sfs-purge", source, output, start, sectors, 20, success=False)
        assert output.read_bytes() == image
    invalid = folder / "sfs-not-needed.hdf"
    for target in (13, 27):
        result = run(tool, "prepare-sfs-purge", source, invalid, start, sectors, target, success=False)
        assert b"Recycle file " not in result.stdout and not invalid.exists()
    image[offset(9) + 51] = 27  # A structurally valid string containing a terminal escape.
    seal(9, b"OBJC")
    bad_name = folder / "sfs-bad-name.hdf"
    bad_name.write_bytes(image)
    result = run(tool, "prepare-sfs-purge", bad_name, invalid, start, sectors, 20, success=False)
    assert b"Cannot verify every recycle-bin file" in result.stderr
    assert b"Recycle file " not in result.stdout and not invalid.exists()
    image[offset(9) + 51] = ord("D")
    seal(9, b"OBJC")
    seal(5, b"TRST")
    dirty = folder / "sfs-dirty.hdf"
    dirty.write_bytes(image)
    run(tool, "prepare-sfs-purge", dirty, invalid, start, sectors, 20, success=False)
    assert not invalid.exists() and dirty.read_bytes() == image

    seal(5, b"TROK")
    put(2, 28, retained_admin)
    seal(2, b"ADMC")
    put(3, 476, 0)
    put(3, 480, 0)
    put(3, 484, sectors - len(allocated) + 2)
    seal(3, b"OBJC")
    put(8, 40, 0)
    seal(8, b"OBJC")
    put(1, 50, 0)
    seal(1, b"NDC ")
    image[offset(6) + 13] = 1
    seal(6, b"BNDC")
    for number in (24, 25):
        image[offset(7) + 12 + number // 8] |= 128 >> (number % 8)
    seal(7, b"BTMP")
    working.write_bytes(image)
    original_source = source.read_bytes()
    result = run(tool, "check-sfs-purge", source, working, start, sectors, 20)
    assert b"2 blocks freed" in result.stdout
    assert working.read_bytes() == image
    for block, field, replacement, tag, reason in (
        (2, 28, retained_admin & ~(1 << (31 - (10 - 2))), b"ADMC", b"administrative allocations"),
        (10, 16, 3, b"HTAB", b"live root hash table"),
        (8, 32, 37, b"OBJC", b"unrelated root directory field"),
    ):
        original_field = struct.unpack_from(">I", image, offset(block) + field)[0]
        put(block, field, replacement)
        seal(block, tag)
        working.write_bytes(image)
        error = run(tool, "check-sfs-purge", source, working, start, sectors, 20, success=False)
        assert reason in error.stderr and working.read_bytes() == image
        put(block, field, original_field)
        seal(block, tag)
    working.write_bytes(image)
    finished = folder / "sfs-smaller.raw"
    destination_lba = 4096
    result = run(tool, "finish-sfs-purge", source, working, finished, start, sectors, 20, destination_lba)
    assert b"20 sectors, start LBA 4096" in result.stdout
    shrunk = finished.read_bytes()
    assert len(shrunk) == 20 * 512
    assert shrunk[12 * 512:13 * 512] == image[offset(12):offset(13)]
    for number in (0, 19):
        root = shrunk[number * 512:(number + 1) * 512]
        assert root[:4] == b"SFS\x02"
        assert struct.unpack_from(">I", root, 8)[0] == number
        assert struct.unpack_from(">QQI", root, 32) == (4096 * 512, (4096 + 20) * 512, 20)
        assert (sum(struct.unpack(">128I", root)) + 2) & 0xffffffff == 0
    purged_flat = untouched_flat[:512] + image[offset(1):offset(sectors - 1)] + untouched_flat[-512:]
    flat.write_bytes(purged_flat)
    result = run(tool, "check-sfs-purge", source, flat, start, sectors, 20)
    assert b"2 blocks freed" in result.stdout
    flat_finished = folder / "sfs-flat-smaller.raw"
    run(tool, "finish-sfs-purge", source, flat, flat_finished, start, sectors, 20, destination_lba)
    assert flat_finished.read_bytes() == shrunk
    assert flat.read_bytes() == purged_flat
    changed_root = bytearray(purged_flat)
    end_root = (sectors - 1) * 512
    changed_root[end_root + 15] ^= 1
    struct.pack_into(">I", changed_root, end_root + 4, 0)
    checksum = (-2 - sum(struct.unpack_from(">128I", changed_root, end_root))) & 0xffffffff
    struct.pack_into(">I", changed_root, end_root + 4, checksum)
    flat.write_bytes(changed_root)
    result = run(tool, "check-sfs-purge", source, flat, start, sectors, 20, success=False)
    assert b"changed a volume root" in result.stderr
    flat.write_bytes(image[offset(0):offset(sectors)])
    result = run(tool, "check-sfs-purge", source, flat, start, sectors, 20, success=False)
    assert b"absolute positions disagree" in result.stderr
    for output in (finished, source, working):
        run(tool, "finish-sfs-purge", source, working, output, start, sectors, 20, destination_lba,
            success=False)
    assert finished.read_bytes() == shrunk

    for byte in (1, (start + sectors) * 512):
        image[byte] ^= 1
        working.write_bytes(image)
        result = run(tool, "check-sfs-purge", source, working, start, sectors, 20, success=False)
        assert f"at LBA {byte // 512} (byte {byte})".encode() in result.stderr
        assert working.read_bytes() == image
        result = run(tool, "finish-sfs-purge", source, working, invalid, start, sectors, 20, destination_lba,
                     success=False)
        assert f"at LBA {byte // 512} (byte {byte})".encode() in result.stderr
        assert not invalid.exists()
        image[byte] ^= 1
    for payload in (image[:-512], image + bytes(512)):
        working.write_bytes(payload)
        result = run(tool, "check-sfs-purge", source, working, start, sectors, 20, success=False)
        assert b"different lengths" in result.stderr
        assert working.read_bytes() == payload
    assert source.read_bytes() == original_source


def test_ffs_resize(tool, folder):
    def block(words, checksum):
        words[checksum] = -sum(words) & 0xffffffff
        return struct.pack(">128I", *words)

    sectors, old_root, child, bitmap = 200, 100, 16, 3
    source = folder / "ffs-source.raw"
    content = bytearray(sectors * 512)
    struct.pack_into(">3I", content, 0, 0x444f5303, 0, old_root)

    root_words = [0] * 128
    root_words[0], root_words[3], root_words[6] = 2, 72, child
    root_words[78], root_words[79], root_words[127] = 0xffffffff, bitmap, 1
    content[old_root * 512:(old_root + 1) * 512] = block(root_words, 5)

    child_words = [0] * 128
    child_words[0], child_words[1], child_words[125], child_words[127] = 2, child, old_root, 2
    content[child * 512:(child + 1) * 512] = block(child_words, 5)

    bitmap_words = [0] * 128
    for sector in range(2, sectors):
        if sector not in (old_root, child, bitmap):
            offset = sector - 2
            bitmap_words[1 + offset // 32] |= 1 << (offset % 32)
    content[bitmap * 512:(bitmap + 1) * 512] = block(bitmap_words, 0)
    source.write_bytes(content)

    for target in (150, 12000):
        destination = folder / f"resized-{target}.raw"
        run(tool, "resize-ffs", source, destination, 0, sectors, target)
        resized = destination.read_bytes()
        new_root = (target + 1) // 2
        assert len(resized) == target * 512
        assert struct.unpack_from(">I", resized, 8)[0] == new_root
        assert struct.unpack_from(">I", resized, child * 512 + 125 * 4)[0] == new_root
        old_bit = old_root - 2
        word, = struct.unpack_from(">I", resized, bitmap * 512 + (1 + old_bit // 32) * 4)
        assert word & (1 << (old_bit % 32))
        run(tool, "resize-ffs", source, destination, 0, sectors, target, success=False)
        assert destination.read_bytes() == resized
        assert source.read_bytes() == content

    content[512 + 13] = 1
    source.write_bytes(content)
    rejected = folder / "unsupported-boot.raw"
    run(tool, "resize-ffs", source, rejected, 0, sectors, 150, success=False)
    run(tool, "resize-ffs", source, rejected, 0, sectors, 150, 2, 513, success=False)
    assert not rejected.exists()


def make_relocation_fixture(dos, extension=36, root_data=False, file=35, predecessor=False):
    sectors, root, bitmap = 1760, 880, 881
    target = 704
    far = {0, 1, 71, 72, 73, 99}
    refs = [1000 + i if i in far and not root_data else 100 + i for i in range(100)]
    if root_data:
        refs[0] = (target + 1) // 2
    body = 512 if dos & 1 else 488
    raw = bytes((i * 13 + i // 127) % 256 for i in range(99 * body + 137))
    content = bytearray(sectors * 512)

    def store(loc, words, check, payload=b"", name=b""):
        b = bytearray(struct.pack(">128I", *words))
        if payload:
            b[24:24 + len(payload)] = payload
        if name:
            b[432] = len(name)
            b[433:433 + len(name)] = name
        struct.pack_into(">I", b, check * 4, 0)
        struct.pack_into(">I", b, check * 4, -sum(struct.unpack(">128I", b)) & 0xFFFFFFFF)
        content[loc * 512:(loc + 1) * 512] = b

    name = b"payload.bin"
    def hash_name(value):
        h = len(value)
        for c in value.upper():
            h = (h * 13 + c) & 0x7ff
        return h % 72
    h = hash_name(name)
    sibling = 1745 if predecessor==2 else 37
    if predecessor:
        sibling_name = next(f"sibling{i}".encode() for i in range(1000)
                            if hash_name(f"sibling{i}".encode()) == h)
        w = [0] * 128
        w[0], w[1], w[124], w[125], w[127] = 2, sibling, file, root, 0xfffffffd
        store(sibling, w, 5, name=sibling_name)
    struct.pack_into(">3I", content, 0, 0x444f5300 | dos, 0, root)
    w = [0] * 128
    w[0], w[3], w[6 + h], w[78], w[79], w[127] = 2, 72, sibling if predecessor else file, 0xffffffff, bitmap, 1
    store(root, w, 5, name=b"ShrinkQA")
    w = [0] * 128
    w[0], w[1], w[2], w[4], w[81], w[125], w[126], w[127] = (
        2, file, 72, refs[0], len(raw), root, extension, 0xfffffffd)
    for j in range(72):
        w[77 - j] = refs[j]
    store(file, w, 5, name=name)
    w = [0] * 128
    w[0], w[1], w[2], w[125], w[127] = 16, extension, 28, file, 0xfffffffd
    for j in range(28):
        w[77 - j] = refs[72 + j]
    store(extension, w, 5)
    for i, b in enumerate(refs):
        data = raw[i * body:(i + 1) * body]
        if dos & 1:
            content[b * 512:b * 512 + len(data)] = data
        else:
            w = [0] * 128
            w[:5] = [8, file, i + 1, len(data), refs[i + 1] if i + 1 < len(refs) else 0]
            store(b, w, 5, payload=data)
    w = [0] * 128
    used = {root, bitmap, file, extension, *refs}
    if predecessor:
        used.add(sibling)
    for b in range(2, sectors):
        if b not in used:
            bit = b - 2
            w[1 + bit // 32] |= 1 << (bit % 32)
    store(bitmap, w, 0)
    return bytes(content), raw, refs, target


def test_ffs_relocation(tool, folder):
    for case in range(8):
        dos, extension = case % 4, (1740 if case>=4 else 36)
        content, raw, original_refs, target = make_relocation_fixture(dos, extension)
        # Selected volume embedded at a nonzero offset in a larger source.
        prefix, suffix = b"L" * 2048, b"R" * 1536
        source = folder / f"reloc-source-{case}.raw"
        destination = folder / f"reloc-destination-{case}.hdf"
        source.write_bytes(prefix + content + suffix)
        ok = run(tool, "resize-ffs", source, destination, 4, 1760, target)
        assert b"Relocated 6 verified file data blocks" in ok.stdout
        assert (b"Relocated 1 verified file-list extensions" in ok.stdout) == (extension>target)
        assert source.read_bytes() == prefix + content + suffix
        image = destination.read_bytes()
        assert len(image) == target * 512

        def words(loc):
            return struct.unpack_from(">128I", image, loc * 512)

        f = words(35)
        assert 2 <= f[126] < target
        e = words(f[126])
        new_refs = [f[77 - i] for i in range(72)] + [e[77 - i] for i in range(28)]
        assert all(2 <= b < target for b in new_refs) and len(set(new_refs)) == 100
        assert all(a == b for a, b in zip(original_refs, new_refs) if a < target)
        assert f[4] == new_refs[0] and e[1] == f[126] and e[125] == 35
        assert sum(f) % 2**32 == sum(e) % 2**32 == 0
        actual = bytearray()
        for i, b in enumerate(new_refs):
            if dos & 1:
                actual.extend(image[b * 512:(b + 1) * 512])
            else:
                block = words(b)
                assert block[:3] == (8, 35, i + 1)
                assert block[4] == (new_refs[i + 1] if i + 1 < 100 else 0)
                assert sum(block) % 2**32 == 0
                actual.extend(image[b * 512 + 24:b * 512 + 24 + block[3]])
        assert actual[:len(raw)] == raw
        run(tool, "resize-ffs", source, destination, 4, 1760, target, success=False)
        assert destination.read_bytes() == image
        # Corrupt extension pointer metadata, then also try a target too small.
        bad = bytearray(content)
        bad[extension * 512 + 77 * 4] ^= 0x01
        source.write_bytes(prefix + bad + suffix)
        refused = folder / f"reloc-refused-{case}.hdf"
        run(tool, "resize-ffs", source, refused, 4, 1760, target, success=False)
        assert not refused.exists() and source.read_bytes() == prefix + bad + suffix
        duplicate = bytearray(content)
        extension_words = list(struct.unpack_from(">128I", duplicate, extension * 512))
        extension_words[77] = extension_words[76]
        extension_words[5] = 0
        extension_words[5] = -sum(extension_words) & 0xFFFFFFFF
        struct.pack_into(">128I", duplicate, extension * 512, *extension_words)
        source.write_bytes(prefix + duplicate + suffix)
        run(tool, "resize-ffs", source, refused, 4, 1760, target, success=False)
        assert not refused.exists() and source.read_bytes() == prefix + duplicate + suffix
        misplaced=bytearray(content)
        root=list(struct.unpack_from(">128I", misplaced,880*512))
        bucket=next(i for i in range(6,78) if root[i])
        next_bucket=6+((bucket-5)%72)
        root[next_bucket],root[bucket]=root[bucket],0
        root[5]=0
        root[5]=-sum(root)&0xffffffff
        struct.pack_into(">128I",misplaced,880*512,*root)
        source.write_bytes(prefix+misplaced+suffix)
        run(tool,"resize-ffs",source,refused,4,1760,target,success=False)
        assert not refused.exists() and source.read_bytes()==prefix+misplaced+suffix
        source.write_bytes(prefix + content + suffix)
        run(tool, "resize-ffs", source, refused, 4, 1760, 82, success=False)
        assert not refused.exists() and source.read_bytes() == prefix + content + suffix


def test_ffs_relocation_root_collision(tool, folder):
    for dos in range(4):
        for kind in ("data", "list"):
            # The input keeps all payload below the boundary. The
            # 704-sector clone proposes root 352 for the data case;
            # 702 sectors proposes root 351 for the list case.
            ext = 36 if kind == "data" else 351
            data, raw, _, target = make_relocation_fixture(dos, ext, root_data=True)
            if kind == "list":
                target -= 2
            src = folder / f"root-collision-{dos}-{kind}.hdf"
            dest = folder / f"root-clone-{dos}-{kind}.hdf"
            src.write_bytes(data)
            result = run(tool, "resize-ffs", src, dest, 0, 1760, target)
            if kind == "data":
                assert b"Relocated 1 verified file data blocks" in result.stdout
            else:
                assert b"Relocated 1 verified file-list extensions" in result.stdout
            image=dest.read_bytes()
            f=struct.unpack_from(">128I", image,35*512)
            e=struct.unpack_from(">128I", image,f[126]*512)
            actual=bytearray()
            for b in [f[77-i] for i in range(72)]+[e[77-i] for i in range(28)]:
                if dos&1:
                    actual.extend(image[b*512:(b+1)*512])
                else:
                    n,=struct.unpack_from(">I",image,b*512+12)
                    actual.extend(image[b*512+24:b*512+24+n])
            assert actual[:len(raw)] == raw and src.read_bytes() == data


def test_ffs_relocation_file_header(tool, folder):
    for dos in range(4):
        for predecessor in (0, 1, 2):
            data, raw, _, target = make_relocation_fixture(dos, 1740, file=1750,
                                                            predecessor=predecessor)
            source = folder / f"header-{dos}-{int(predecessor)}.hdf"
            dest = folder / f"header-clone-{dos}-{int(predecessor)}.hdf"
            source.write_bytes(data)
            result = run(tool, "resize-ffs", source, dest, 0, 1760, target)
            hdrs = 2 if predecessor==2 else 1
            assert f"Relocated {hdrs} verified file headers".encode() in result.stdout
            written = dest.read_bytes()

            def get(block):
                return struct.unpack_from(">128I", written, block*512)

            root = (target+1)//2
            incoming = next(b for b in get(root)[6:78] if b)
            assert (incoming == 37) == (predecessor==1)
            new_header = get(incoming)[124] if predecessor else incoming
            f = get(new_header)
            assert f[1] == new_header and f[125] == root
            ext = get(f[126])
            assert ext[125] == new_header and ext[1] == f[126]
            actual = bytearray()
            for b in [f[77-i] for i in range(72)]+[ext[77-i] for i in range(28)]:
                if dos&1:
                    actual.extend(written[b*512:(b+1)*512])
                else:
                    block=get(b)
                    assert sum(block) % 2**32 == 0 and block[1] == new_header
                    actual.extend(written[b*512+24:b*512+24+block[3]])
            assert actual[:len(raw)] == raw and source.read_bytes() == data


def test_apple_export(tool, folder):
    sector = 512

    def entry(index, name, kind, start, length, data_start=0, data_length=None):
        at = index * sector
        content[at:at + sector] = bytes(sector)
        struct.pack_into(">HHIII32s32sII", content, at, 0x504d, 0, 4, start,
                         length, name, kind, data_start,
                         length if data_length is None else data_length)

    content = bytearray(32 * sector)
    struct.pack_into(">HHI8xHIHH", content, 0, 0x4552, sector, 30, 1, 5, 1, 1)
    entry(1, b"Apple", b"Apple_partition_map", 1, 4)
    entry(2, b"Driver", b"Apple_Driver43", 5, 1)
    entry(3, b"System", b"Apple_HFS", 6, 10, 1, 8)
    entry(4, b"Data", b"Apple_HFS", 16, 14)
    content[5 * sector:7 * sector] = b"D" * (2 * sector)
    content[30 * sector:] = b"T" * (2 * sector)
    struct.pack_into(">HH", content, 9 * sector, 0x482b, 4)
    struct.pack_into(">II", content, 9 * sector + 40, sector, 8)
    struct.pack_into(">HH", content, 18 * sector, 0x4858, 5)
    struct.pack_into(">II", content, 18 * sector + 40, sector, 14)
    source, selected, whole = (folder / name for name in ("apple.hda", "volume.hfv", "whole.hda"))
    source.write_bytes(content)

    result = run(tool, "export-apple", source, selected, success=False)
    assert b"3  System  HFS Plus" in result.stderr and b"4  Data  HFSX" in result.stderr
    assert not selected.exists()
    run(tool, "export-apple", source, selected, 2, success=False)
    assert not selected.exists()
    run(tool, "export-apple", source, selected, 3)
    assert selected.read_bytes() == content[7 * sector:15 * sector]
    run(tool, "export-apple", source, selected, 4, success=False)
    assert selected.read_bytes() == content[7 * sector:15 * sector]
    run(tool, "export-apple", source, whole, "--whole")
    assert whole.read_bytes() == source.read_bytes() == content

    single_disk, auto = (folder / name for name in ("single.hda", "auto.hfv"))
    entry(4, b"Free", b"Apple_Free", 16, 14)
    single_disk.write_bytes(content)
    run(tool, "export-apple", single_disk, auto)
    assert auto.read_bytes() == content[7 * sector:15 * sector]

    broken = folder / "broken.hda"
    struct.pack_into(">I", content, 4 * sector + 8, 15)
    broken.write_bytes(content)
    rejected = folder / "unsafe.hfv"
    run(tool, "export-apple", broken, rejected, 3, success=False)
    assert not rejected.exists()


def test_apple_import(tool, folder):
    sector = 512
    volume = bytearray(9 * sector)
    volume[0:4] = b"boot"
    struct.pack_into(">HH", volume, 2 * sector, 0x482b, 4)
    struct.pack_into(">II", volume, 2 * sector + 40, sector, 9)
    volume[-8:] = b"sentinel"
    template = bytearray(16 * sector)
    struct.pack_into(">HHI8xHIHH", template, 0, 0x4552, sector, 16, 1, 8, 2, 1)
    for index, (kind, start, length) in enumerate((
        (b"Apple_partition_map", 1, 5), (b"Apple_Driver43", 8, 2), (b"Apple_HFS", 12, 4)
    ), 1):
        struct.pack_into(">HHIII32s32sII", template, index * sector, 0x504d, 0,
                         3, start, length, b"Template", kind, 0, length)
    template[4 * sector:8 * sector] = b"G" * (4 * sector)
    template[8 * sector:10 * sector] = b"D" * (2 * sector)
    template[10 * sector:12 * sector] = b"G" * (2 * sector)
    template[12 * sector:] = b"V" * (4 * sector)
    source, donor, output, exported = (folder / name for name in (
        "import.hfv", "driver.hda", "generated.hda", "generated.hfv"))
    source.write_bytes(volume)
    donor.write_bytes(template)

    run(tool, "import-apple", source, donor, output)
    disk = output.read_bytes()
    assert len(disk) == 21 * sector
    assert struct.unpack_from(">I", disk, 4)[0] == 21
    assert struct.unpack_from(">I", disk, 3 * sector + 12)[0] == 9
    assert struct.unpack_from(">I", disk, 3 * sector + 84)[0] == 9
    assert disk[8 * sector:10 * sector] == template[8 * sector:10 * sector]
    assert disk[4 * sector:8 * sector] == bytes(4 * sector)
    assert disk[10 * sector:12 * sector] == bytes(2 * sector)
    assert disk[12 * sector:] == volume
    assert source.read_bytes() == volume and donor.read_bytes() == template
    run(tool, "export-apple", output, exported)
    assert exported.read_bytes() == volume
    run(tool, "import-apple", source, donor, output, success=False)
    assert output.read_bytes() == disk

    # A hybrid template is not a pure APM driver donor. Never create
    # an output or change either input when the layout is ambiguous.
    hybrid, hybrid_output = (folder / name for name in (
        "hybrid-driver.hda", "hybrid-output.hda"))
    for offset, marker in ((510, b"\x55\xaa"), (4 * sector, b"RDSK")):
        mixed = bytearray(template)
        mixed[offset:offset + len(marker)] = marker
        hybrid.write_bytes(mixed)
        result = run(tool, "import-apple", source, hybrid, hybrid_output, success=False)
        assert b"hybrid" in result.stderr.lower()
        assert not hybrid_output.exists()
        assert hybrid.read_bytes() == mixed and source.read_bytes() == volume

    invalid = folder / "invalid-driver.hda"
    rejected = folder / "rejected.hda"
    struct.pack_into(">I", template, 18, 12)
    invalid.write_bytes(template)
    run(tool, "import-apple", source, invalid, rejected, success=False)
    assert not rejected.exists()
    run(tool, "import-apple", output, donor, rejected, success=False)
    assert not rejected.exists()


def test_flat_pfs_resize(tool, folder):
    source = folder / "flat-pfs.raw"
    output = folder / "resized-pfs.raw"
    image = bytearray(32 * 512)
    root = 2 * 512
    extension = 8 * 512
    image[:4] = image[root:root + 4] = b"PFS\x01"
    for offset, value in {
        4: 4096 | 32 | 16, 52: 17, 56: 2, 60: 1,
        64: (1024 << 16) | 2, 68: 14, 84: 32, 88: 8, 96: 4,
    }.items():
        struct.pack_into(">I", image, root + offset, value)
    image[3 * 512:3 * 512 + 2] = b"BM"
    image[3 * 512 + 12] = 1
    image[4 * 512:4 * 512 + 2] = b"MI"
    struct.pack_into(">I", image, 4 * 512 + 12, 6)
    image[6 * 512:6 * 512 + 2] = b"BM"
    image[6 * 512 + 12:8 * 512] = b"\xff" * (1024 - 12)
    image[extension:extension + 2] = b"EX"
    struct.pack_into(">11I", image, extension + 272, 10, 128, 0, 2, 1, 4, 2, 0, 0, 0, 3)
    source.write_bytes(image)
    before = set(folder.iterdir())
    preview = run(tool, "resize-pfs-flat", source, "--preview", 40)
    assert b"32 -> 40 sectors" in preview.stdout and b"HighCyl: 3 -> 4" in preview.stdout
    assert set(folder.iterdir()) == before and source.read_bytes() == image
    run(tool, "resize-pfs-flat", source, "--preview", 39, success=False)
    result = run(tool, "resize-pfs-flat", source, output, 23, success=False)
    assert b"whole number of cylinders" in result.stderr and not output.exists()
    run(tool, "resize-pfs-flat", source, output, 24)
    written = output.read_bytes()
    assert len(written) == 24 * 512 and source.read_bytes() == image
    assert struct.unpack_from(">I", written, root + 84)[0] == 24
    assert struct.unpack_from(">I", written, extension + 312)[0] == 2
    run(tool, "resize-pfs-flat", source, output, 24, success=False)
    assert output.read_bytes() == written
    grown = folder / "grown-pfs.raw"
    run(tool, "resize-pfs-flat", source, grown, 40)
    written = grown.read_bytes()
    assert len(written) == 40 * 512 and source.read_bytes() == image
    assert struct.unpack_from(">I", written, root + 84)[0] == 40
    assert struct.unpack_from(">I", written, extension + 312)[0] == 4
    assert written[32 * 512:] == bytes(8 * 512)


def main(tool):
    with tempfile.TemporaryDirectory() as temp:
        root = pathlib.Path(temp)
        test_ffs_resize(tool, root)
        test_ffs_relocation(tool, root)
        test_ffs_relocation_root_collision(tool, root)
        test_ffs_relocation_file_header(tool, root)
        test_flat_pfs_resize(tool, root)
        test_prepare_sfs_purge(tool, root)
        test_apple_export(tool, root)
        test_apple_import(tool, root)
        if AMIGADOS:
            help_run = subprocess.run([tool, "sPLiT", "?"], capture_output=True, check=True)
            assert b"FROM/A,TO/A,PARTSECTORS/N,FAST/S" in help_run.stdout
            output = root / "Must not exist"
            for invalid in (
                ["SPLIT", "FROM=disk.raw", "FROM=other.raw", f"TO={output}"],
                ["SPLIT", "FROM", "TO", str(output)],
                ["SPLIT", "FROM=disk.raw", f"TO={output}", "FAST=1"],
                ["RESIZEPFS", "FROM=disk.raw", f"TO={output}", "TARGETSECTORS=40", "PREVIEW"],
                ["EXPORTAPPLE", "FROM=disk.raw", f"TO={output}", "WHOLE", "ENTRY=1"],
            ):
                p = subprocess.run([tool, *invalid], capture_output=True)
                assert p.returncode == 2 and b"Template:" in p.stderr and not output.exists()
        source = root / "disk.raw"
        payload = b"".join(bytes([i]) * 512 for i in range(9))
        source.write_bytes(payload)
        parts = root / "parts"
        run(tool, "split", source, parts, 4)
        assert sorted(f.name for f in parts.iterdir()) == [
            "disk.001", "disk.002", "disk.dly"
        ]
        first = parts / "disk.dly"
        later = parts / "disk.001"
        run(tool, "verify", first)
        run(tool, "verify", later, success=False)
        joined = root / "joined.raw"
        run(tool, "join", first, joined)
        assert joined.read_bytes() == payload
        run(tool, "join", first, joined, success=False)
        assert joined.read_bytes() == payload
        run(tool, "split", source, parts, 4, success=False)

        second_set = root / "other"
        run(tool, "split", source, second_set, 4)
        original = later.read_bytes()
        later.write_bytes((second_set / later.name).read_bytes())
        run(tool, "verify", first, success=False)
        later.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        failed = root / "failed.raw"
        run(tool, "join", first, failed, success=False)
        assert not failed.exists()
        later.unlink()
        run(tool, "verify", first, success=False)

        single = root / "single"
        run(tool, "split", source, single)
        run(tool, "verify", single / first.name)
        standalone = root / "standalone.raw"
        run(tool, "join", single / first.name, standalone)
        assert standalone.read_bytes() == payload

        fast = root / "fast"
        run(tool, "split", source, fast, "--fast", 4)
        assert sum(f.stat().st_size for f in fast.iterdir()) < len(payload)
        for part in fast.iterdir():
            assert int.from_bytes(part.read_bytes()[20:24], "big") == 2
        run(tool, "verify", fast / first.name)
        expanded = root / "expanded.raw"
        run(tool, "join", fast / first.name, expanded)
        assert expanded.read_bytes() == payload
        run(tool, "split", source, root / "invalid", 4, "--unknown", success=False)


        sparse_source = root / "sparse.raw"
        sparse_payload = bytes(16384) + b"!" * 16384 + bytes(33280)
        sparse_source.write_bytes(sparse_payload)
        sparse_parts = root / "sparse-parts"
        run(tool, "split", sparse_source, sparse_parts, 32, "--fast")
        sparse_output = root / "sparse-joined.raw"
        run(tool, "join", sparse_parts / "sparse.dly", sparse_output, "--sparse")
        assert sparse_output.read_bytes() == sparse_payload
        zero_source = root / "zero.raw"
        zero_source.write_bytes(bytes(512))
        zero_dir = root / "zero"
        run(tool, "split", zero_source, zero_dir, "--fast")
        zero_output = root / "zero-out.raw"
        run(tool, "join", zero_dir / "zero.dly", zero_output, "--sparse")
        assert zero_output.read_bytes() == bytes(512)


if __name__ == "__main__":
    main(sys.argv[1])
