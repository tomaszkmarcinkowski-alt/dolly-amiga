"""Independent DOS/4–7 Alpha 13 qualification (requires amitools xdftool).

Usage: python3 tests/test_ffs_relocation_xdftool.py DOLLY-IMAGE XDFTOOL
"""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def run(*args, ok=True):
    p = subprocess.run([str(x) for x in args], capture_output=True, check=False)
    assert (p.returncode == 0) == ok, (args, p.stdout, p.stderr)
    return p.stdout


def patch_tail(path, dos):
    src = bytearray(path.read_bytes())

    def words(b):
        return list(struct.unpack_from(">128I", src, b * 512))

    def rewrite(b, off, val, check=5):
        struct.pack_into(">I", src, b * 512 + off * 4, val)
        struct.pack_into(">I", src, b * 512 + check * 4, 0)
        struct.pack_into(">I", src, b * 512 + check * 4, -sum(words(b)) & 0xFFFFFFFF)

    root = words(0)[2] or 880
    bitmap = words(root)[79]
    offset = 328 if dos >= 6 else 432

    def name(b):
        i = b * 512 + offset
        return src[i + 1:i + 1 + src[i]]

    # Follow the independent writer's real hash buckets, including siblings.
    entries = []
    for b in words(root)[6:78]:
        while b:
            entries.append(b)
            b = words(b)[124]
    file = next(b for b in entries if name(b) == b"payload.bin")
    extension = words(file)[126]
    refs = [(owner, 77 - j, b) for owner in (file, extension)
            for j, b in enumerate(reversed(words(owner)[6:78])) if b]
    ends = {0, 1, 71, 72, 73, len(refs) - 1}
    mapped = {b: 1600 + i for i, (_, _, b) in enumerate(refs) if i in ends}
    for old, new in mapped.items():
        src[new * 512:(new + 1) * 512] = src[old * 512:(old + 1) * 512]
        src[old * 512:(old + 1) * 512] = bytes(512)
    for i, (owner, slot, old) in enumerate(refs):
        if old in mapped:
            rewrite(owner, slot, mapped[old])
            if not i and words(file)[4]:
                rewrite(file, 4, mapped[old])
            for block, free in ((old, True), (mapped[old], False)):
                bit = block - 2
                word, mask = 1 + bit // 32, 1 << (bit % 32)
                prior = words(bitmap)[word]
                assert bool(prior & mask) != free
                rewrite(bitmap, word, prior | mask if free else prior & ~mask, 0)
        if not dos & 1 and i + 1 < len(refs) and refs[i + 1][2] in mapped:
            rewrite(mapped.get(old, old), 4, mapped[refs[i + 1][2]])
    # Put the checked list-extension header beyond the target too; it
    # carries relocated and unchanged payload pointers in the same list.
    tail_extension = 1740
    src[tail_extension * 512:(tail_extension + 1) * 512] = src[extension * 512:(extension + 1) * 512]
    src[extension * 512:(extension + 1) * 512] = bytes(512)
    rewrite(tail_extension, 1, tail_extension)
    rewrite(file, 126, tail_extension)
    for block, free in ((extension, True), (tail_extension, False)):
        bit = block - 2
        word, mask = 1 + bit // 32, 1 << (bit % 32)
        prior = words(bitmap)[word]
        assert bool(prior & mask) != free
        rewrite(bitmap, word, prior | mask if free else prior & ~mask, 0)
    if dos >= 6:
        # Move the long-name file header as well. This one has an external
        # comment, whose checked owner has to follow the relocated header.
        long_file = next(b for b in entries if len(name(b)) > 30)
        tail_header = 1730
        src[tail_header * 512:(tail_header + 1) * 512] = src[long_file * 512:(long_file + 1) * 512]
        comment = words(long_file)[110]
        assert comment and comment < 1408
        src[long_file * 512:(long_file + 1) * 512] = bytes(512)
        rewrite(tail_header, 1, tail_header)
        rewrite(comment, 2, tail_header)
        for word_no, b in enumerate(words(root)[6:78], 6):
            owner=root
            while b and b!=long_file:
                owner=b
                word_no=124
                b=words(b)[124]
            if b==long_file:
                rewrite(owner,word_no,tail_header)
                break
        else:
            raise AssertionError("independent long file header not linked")
        if not dos&1:
            block = words(tail_header)[77]
            rewrite(block,1,tail_header)
        for block, free in ((long_file, True), (tail_header, False)):
            bit = block - 2
            word, mask = 1 + bit // 32, 1 << (bit % 32)
            prior = words(bitmap)[word]
            assert bool(prior & mask) != free
            rewrite(bitmap, word, prior | mask if free else prior & ~mask, 0)
    else:
        # Cached variants contain a separate, validated record linking to
        # the file header. Update the independent fixture's record before
        # Dolly is asked to relocate the header and its reverse references.
        tail_header = 1730
        src[tail_header * 512:(tail_header + 1) * 512] = src[file * 512:(file + 1) * 512]
        src[file * 512:(file + 1) * 512] = bytes(512)
        rewrite(tail_header, 1, tail_header)
        root_slot = next(i for i, b in enumerate(words(root)) if 6 <= i < 78 and b == file)
        rewrite(root, root_slot, tail_header)
        cache = words(root)[126]
        assert words(cache)[6] == file and words(cache)[3] == 1
        rewrite(cache,6,tail_header)
        rewrite(tail_extension,125,tail_header)
        if not dos&1:
            for _, _, b in refs:
                rewrite(mapped.get(b,b),1,tail_header)
        for block, free in ((file, True), (tail_header, False)):
            bit = block - 2
            word, mask = 1 + bit // 32, 1 << (bit % 32)
            prior = words(bitmap)[word]
            assert bool(prior & mask) != free
            rewrite(bitmap, word, prior | mask if free else prior & ~mask, 0)
    if dos >= 6:
        owner, owner_slot = tail_header, 110
    else:
        owner, owner_slot = root, 126
    special=words(owner)[owner_slot]
    assert special and special<1408
    tail_special=1735
    src[tail_special*512:(tail_special+1)*512]=src[special*512:(special+1)*512]
    src[special*512:(special+1)*512]=bytes(512)
    rewrite(tail_special,1,tail_special)
    rewrite(owner,owner_slot,tail_special)
    for block,free in ((special,True),(tail_special,False)):
        bit=block-2
        word,mask=1+bit//32,1<<(bit%32)
        prior=words(bitmap)[word]
        assert bool(prior&mask)!=free
        rewrite(bitmap,word,prior|mask if free else prior&~mask,0)
    bad = bytearray(src)
    # Deliberately damage the checksum of live cache or comment data.
    bad[tail_special*512+20]^=1
    return bytes(src), bytes(bad)


def nested_fixture(path,dos):
    src=bytearray(path.read_bytes())
    def words(b):
        return list(struct.unpack_from(">128I",src,b*512))
    def rewrite(b,off,val,check=5):
        struct.pack_into(">I",src,b*512+off*4,val)
        struct.pack_into(">I",src,b*512+check*4,0)
        struct.pack_into(">I",src,b*512+check*4,-sum(words(b))&0xFFFFFFFF)
    root=words(0)[2] or 880
    bitmap=words(root)[79]
    root_slot,directory=next((i,b) for i,b in enumerate(words(root)) if 6<=i<78 and b)
    child_slot,child=next((i,b) for i,b in enumerate(words(directory)) if 6<=i<78 and b)
    ndir,nchild=1710,1711
    for old,new in ((directory,ndir),(child,nchild)):
        src[new*512:(new+1)*512]=src[old*512:(old+1)*512]
        src[old*512:(old+1)*512]=bytes(512)
        rewrite(new,1,new)
        for block,free in ((old,True),(new,False)):
            bit=block-2
            word,mask=1+bit//32,1<<(bit%32)
            prior=words(bitmap)[word]
            assert bool(prior&mask)!=free
            rewrite(bitmap,word,prior|mask if free else prior&~mask,0)
    rewrite(root,root_slot,ndir)
    rewrite(ndir,child_slot,nchild)
    rewrite(nchild,125,ndir)
    if not dos&1:
        assert words(nchild)[2]==1
        rewrite(words(nchild)[77],1,nchild)
    if dos in (4,5):
        root_cache,nested_cache=words(root)[126],words(ndir)[126]
        assert words(root_cache)[3]==words(nested_cache)[3]==1
        rewrite(root_cache,6,ndir)
        rewrite(nested_cache,2,ndir)
        rewrite(nested_cache,6,nchild)
        for old,new,owner in ((root_cache,1720,root),(nested_cache,1721,ndir)):
            src[new*512:(new+1)*512]=src[old*512:(old+1)*512]
            src[old*512:(old+1)*512]=bytes(512)
            rewrite(new,1,new)
            rewrite(owner,126,new)
            for block,free in ((old,True),(new,False)):
                bit=block-2
                word,mask=1+bit//32,1<<(bit%32)
                prior=words(bitmap)[word]
                assert bool(prior&mask)!=free
                rewrite(bitmap,word,prior|mask if free else prior&~mask,0)

    return bytes(src)


def test_nested(tool,xdf,folder):
    payload=folder/"child.bin"
    payload.write_bytes(b"Nested data must survive directory+child relocation.\n")
    for dos in range(8):
        base,source=[folder/f"Nested{dos}-{part}.adf" for part in ("base","source")]
        clone=folder/f"Nested{dos}-clone.hdf"
        before,after=[folder/f"Nested{dos}-{part}" for part in ("before","after")]
        run(xdf,base,"format","NestedQA",f"DOS{dos}","+","makedir","Nested",
            "+","write",payload,"Nested")
        original=nested_fixture(base,dos)
        source.write_bytes(original)
        run(xdf,"-r",source,"read","Nested/child.bin",before)
        report=run(tool,"resize-ffs",source,clone,0,1760,1408)
        assert b"Relocated 1 verified directory headers" in report
        assert b"Relocated 1 verified file headers" in report
        if dos in (4,5):
            assert b"Relocated 2 verified cache/comment blocks" in report
        run(xdf,"-r",clone,"open","chs=64,2,11","+","read","Nested/child.bin",after)
        assert before.read_bytes()==after.read_bytes()==payload.read_bytes()
        assert source.read_bytes()==original
        print(f"DOS/{dos}: moved parent directory and child file, xdftool verified nested contents.")

def test_chained_cache(tool,xdf,folder):
    payload=folder/"chain.bin"; payload.write_bytes(b"Unchanged cache-chain file payload.")
    for dos in (4,5):
        base,source=[folder/f"Chain{dos}-{part}.adf" for part in ("base","source")]
        clone=folder/f"Chain{dos}-clone.hdf"
        args=[xdf,base,"format","ChainQA",f"DOS{dos}"]
        for j in range(37):
            args.extend(("+","write",payload,f"cached-entry-{j:02d}-full-name"))
        run(*args)
        src=bytearray(base.read_bytes())

        def words(image,b):
            return list(struct.unpack_from(">128I",image,b*512))

        def rewrite(b,off,val,check=5):
            struct.pack_into(">I",src,b*512+off*4,val)
            struct.pack_into(">I",src,b*512+check*4,0)
            struct.pack_into(">I",src,b*512+check*4,-sum(words(src,b))&0xffffffff)

        root=words(src,0)[2] or 880
        bitmap=words(src,root)[79]
        head=words(src,root)[126]
        second=words(src,head)[4]
        assert second and words(src,second)[4]
        for old,new in ((head,1714),(second,1715)):
            src[new*512:(new+1)*512]=src[old*512:(old+1)*512]
            src[old*512:(old+1)*512]=bytes(512)
            rewrite(new,1,new)
            for block,free in ((old,True),(new,False)):
                bit=block-2
                word,mask=1+bit//32,1<<(bit%32)
                prior=words(src,bitmap)[word]
                assert bool(prior&mask)!=free
                rewrite(bitmap,word,prior|mask if free else prior&~mask,0)
        rewrite(root,126,1714)
        rewrite(1714,4,1715)
        source.write_bytes(src)
        report=run(tool,"resize-ffs",source,clone,0,1760,1408)
        assert b"Relocated 2 verified cache/comment blocks" in report
        small=clone.read_bytes()
        new_root=words(small,0)[2]; block=words(small,new_root)[126]
        for old in (1714,1715):
            assert 2<=block<1408 and block!=old
            original=words(src,old)
            moved=words(small,block)
            assert moved[0]==33 and moved[1]==block and moved[2]==new_root
            assert moved[3]==original[3] and moved[6:]==original[6:]
            assert sum(moved) % 2**32 == 0
            block=moved[4]
        recovered=folder/f"Chain{dos}-after"
        run(xdf,"-r",clone,"open","chs=64,2,11","+","read",
            "cached-entry-36-full-name",recovered)
        assert recovered.read_bytes()==payload.read_bytes() and source.read_bytes()==src
        print(f"DOS/{dos}: moved two chained cache pages and preserved their records and links.")

def test_larger_blocks(tool, xdf, folder, payload, long_file, comment):
    for dos in range(4, 8):
        for size in (1024, 2048, 4096):
            stem = f"larger-{dos}-{size}"
            source, clone = (folder / f"{stem}-{kind}.hdf" for kind in ("from", "to"))
            picked = long_file if dos >= 6 else payload
            run(xdf, source, "create", "chs=400,1,1", f"bs={size}",
                "+", "format", "LargeQA", f"DOS{dos}", "+", "write", picked)
            if dos >= 6:
                run(xdf, source, "open", "chs=400,1,1", f"bs={size}",
                    "+", "comment", picked.name, comment)
            before = sha256(source.read_bytes()).digest()
            output = run(tool, "RESIZEFFS", f"FROM={source}", f"TO={clone}",
                         "START=0", f"SOURCESECTORS={400 * size // 512}",
                         f"TARGETSECTORS={160 * size // 512}", f"BLOCKBYTES={size}")
            assert b"verified file data blocks" in output and b"verified file headers" in output
            assert b"verified cache/comment blocks" in output
            readback = folder / f"{stem}-readback"
            run(xdf, "-r", clone, "open", "chs=160,1,1", f"bs={size}",
                "+", "read", picked.name, readback)
            assert readback.read_bytes() == picked.read_bytes()
            if dos >= 6:
                assert comment.encode() in run(xdf, "-r", clone, "open", "chs=160,1,1",
                                               f"bs={size}", "+", "list")
            assert sha256(source.read_bytes()).digest() == before
            print(f"DOS/{dos} {size} bytes: independently formatted and read; source unchanged.")


def main(tool, xdf):
    with tempfile.TemporaryDirectory(prefix="dolly-relocation-xdftool-") as tmp:
        folder = Path(tmp)
        payload = folder / "payload.bin"
        payload.write_bytes(bytes((i * 13 + i // 127) % 256 for i in range(50000)))
        long_file = folder / ("relocation-test-with-a-long-file-name-" + "q" * 55)
        long_file.write_bytes(b"second file with long name\n")
        comment = "External long-name comment verifying preservation"
        for dos in range(4, 8):
            base, source, broken = [folder / f"DOS{dos}-{part}.adf"
                                    for part in ("base", "source", "broken")]
            clone, refused = [folder / f"DOS{dos}-{part}.hdf" for part in ("clone", "refused")]
            run(xdf, base, "format", "RelocationQA", f"DOS{dos}")
            run(xdf, base, "write", payload)
            if dos >= 6:
                run(xdf, base, "write", long_file)
                run(xdf, base, "comment", long_file.name, comment)
            good, bad = patch_tail(base, dos)
            source.write_bytes(good)
            broken.write_bytes(bad)
            before, after = folder / f"DOS{dos}-before", folder / f"DOS{dos}-after"
            run(xdf, "-r", source, "read", payload.name, before)
            report = run(tool, "resize-ffs", source, clone, 0, 1760, 1408)
            assert b"Relocated 6 verified file data blocks" in report
            assert b"Relocated 1 verified file-list extensions" in report
            run(xdf, "-r", clone, "open", "chs=64,2,11", "+", "read", payload.name, after)
            assert before.read_bytes() == after.read_bytes() == payload.read_bytes()
            assert b"Relocated 1 verified file headers" in report
            assert b"Relocated 1 verified cache/comment blocks" in report
            if dos >= 6:
                recovered = folder / f"DOS{dos}-long"
                run(xdf, "-r", clone, "open", "chs=64,2,11", "+", "read",
                    long_file.name, recovered)
                assert recovered.read_bytes() == long_file.read_bytes()
                assert comment.encode() in run(xdf, "-r", clone, "open", "chs=64,2,11", "+", "list")
            run(tool, "resize-ffs", broken, refused, 0, 1760, 1408, ok=False)
            assert not refused.exists()
            assert source.read_bytes() == good and broken.read_bytes() == bad
            print(f"DOS/{dos}: 6 payload blocks, 1 list block and 1 header moved; xdftool byte comparison passed; "
                  f"source SHA-256 {sha256(good).hexdigest()}")

        test_nested(tool,xdf,folder)
        test_chained_cache(tool,xdf,folder)
        test_larger_blocks(tool,xdf,folder,payload,long_file,comment)


if __name__ == "__main__":
    main(*(Path(x).resolve() for x in sys.argv[1:]))
