"""Generate clean, deliberately damaged and control FileDisks for guest QA."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

from test_hfs_plus_catalog import BLOCK, build_ownership

SECTOR = 512
MDB = 2 * SECTOR
FILE_ID = 26
DIRECTORY_ID = 20
DATA = bytes(range(140))
RESOURCE = bytes(reversed(range(145)))


def u16(data, at):
    return struct.unpack_from(">H", data, at)[0]


def u32(data, at):
    return struct.unpack_from(">I", data, at)[0]


def catalog(data):
    """The canonical writer must have created the expected inline tree."""
    blk = u32(data, MDB+20)
    start = u16(data, MDB+28) * SECTOR
    header = start + u16(data, MDB+150) * blk
    layout = (u16(data,header+14),u32(data,header+16),u32(data,header+24),
              u32(data,header+28),u32(data,MDB+146))
    if layout!=(2,3,1,2,4*SECTOR) or u16(data,MDB+152)*blk<4*SECTOR:
        raise ValueError(f"unexpected Classic HFS test catalog layout: {layout}")
    return header


def read_leaf(data, at):
    count=u16(data,at+10)
    slots=[u16(data,at+510-2*i) for i in range(count+1)]
    if not all(a<b for a,b in zip(slots,slots[1:])):
        raise ValueError("inconsistent Classic HFS leaf records")
    return [bytearray(data[at+a:at+b]) for a,b in zip(slots,slots[1:])]


def write_leaf(data, at, rows):
    data[at+14:at+SECTOR] = bytes(SECTOR-14)
    struct.pack_into(">H", data, at+10, len(rows))
    cursor = 14
    for i, row in enumerate(rows):
        if cursor+len(row)>SECTOR-2*(len(rows)+1):
            raise ValueError("new leaf exceeds the original node capacity")
        struct.pack_into(">H", data, at+510-2*i, cursor)
        data[at+cursor:at+cursor+len(row)] = row
        cursor += len(row)
    struct.pack_into(">H", data, at+510-2*len(rows), cursor)


def rebalance(source):
    """Put the folder thread in an interior slot, not on an index boundary."""
    out=bytearray(source)
    header=catalog(out)
    left,right=header+SECTOR,header+2*SECTOR
    a,b=read_leaf(out,left),read_leaf(out,right)
    if len(a)!=3 or len(b)!=3 or tag(a[-1])!=(1,2) or tag(b[0])!=(3,DIRECTORY_ID):
        raise ValueError("unexpected fixture leaf boundary")
    first = a.pop()
    b.insert(0, first)
    write_leaf(out,left,a)
    write_leaf(out,right,b)
    root=header+3*SECTOR
    offset=root+u16(out,root+508)
    if out[offset]!=37 or u32(out,offset+38)!=2:
        raise ValueError("unexpected fixed-width separator")
    out[offset+1:offset+38]=first[1:1+first[0]].ljust(37,b"\0")
    return out


def tag(row):
    return (row[(row[0]+2)&~1], u32(row,2))


def remove_thread(source, target, clear_flag=False):
    header=catalog(source)
    left,right=header+SECTOR,header+2*SECTOR
    rows=read_leaf(source,right)
    count=len(rows)+len(read_leaf(source,left))
    if u32(source,header+20)!=count or sum(tag(row)==target for row in rows)!=1:
        raise ValueError("expected exactly one matching fixture thread")
    rows = [row for row in rows if tag(row)!=target]
    if clear_flag:
        file_records = [row for row in rows if row[(row[0]+2)&~1]==2 and
                        u32(row,((row[0]+2)&~1)+20)==FILE_ID]
        if len(file_records)!=1:
            raise ValueError("missing fixture file")
        row=file_records[0]
        row[((row[0]+2)&~1)+2] &= ~2
    output=bytearray(source)
    write_leaf(output,right,rows)
    struct.pack_into(">I", output, header+20, count-1)
    return output


def fragment_catalog(source):
    """Split the four Catalog nodes; the last uses Extents Overflow."""
    out=bytearray(source)
    header=catalog(out)
    bitmap=u16(out,MDB+14)*SECTOR
    allocation=u16(out,MDB+28)*SECTOR
    if header!=allocation or u32(out,MDB+20)!=SECTOR or u32(out,MDB+130)!=SECTOR:
        raise ValueError("unexpected fragmented Catalog fixture geometry")

    def mark(i, used, expected):
        byte, mask=bitmap+i//8,0x80>>(i%8)
        if bool(out[byte]&mask)!=expected:
            raise ValueError("unexpected fragmented Catalog fixture allocation")
        out[byte]=out[byte]|mask if used else out[byte]&~mask

    leaf_a, leaf_b, index, ext_leaf=16,18,20,22
    for i, block in enumerate((leaf_a,leaf_b,index),1):
        mark(i,False,True)
        mark(block,True,False)
        old, new=header+i*SECTOR,allocation+block*SECTOR
        out[new:new+SECTOR]=out[old:old+SECTOR]
        out[old:old+SECTOR]=bytes(SECTOR)
    mark(ext_leaf,True,False)
    ext_block=u16(out,MDB+134)
    ext_header=allocation+ext_block*SECTOR
    for mdb in (MDB,len(out)-2*SECTOR):
        struct.pack_into(">IHHHH",out,mdb+130,2*SECTOR,ext_block,1,ext_leaf,1)
        struct.pack_into(">HHHHHH",out,mdb+150,0,1,leaf_a,1,leaf_b,1)
        struct.pack_into(">H",out,mdb+34,u16(out,mdb+34)-1)
    struct.pack_into(">HIIIIHHII",out,ext_header+14,1,1,1,1,1,SECTOR,7,2,0)
    out[ext_header+248]=0xc0
    at=allocation+ext_leaf*SECTOR
    out[at:at+SECTOR]=bytes(SECTOR)
    out[at+8:at+12]=bytes((255,1,0,1))
    # Data fork of Catalog (CNID 4): its fourth block is at index.
    struct.pack_into(">BBIHHH",out,at+14,7,0,4,3,index,1)
    struct.pack_into(">HH",out,at+508,34,14)
    return out, ext_header, at, allocation+index*SECTOR


def extend_catalog_map(source):
    """Make one real linked map node while retaining the complete Catalog."""
    out = bytearray(source)
    old_header = catalog(out)
    bitmap = u16(out,MDB+14)*SECTOR
    allocation = u16(out,MDB+28)*SECTOR
    old_start = u16(out,MDB+150)
    new_start, map_node = 32, 2048
    nodes = map_node+1
    if u32(out,MDB+20)!=SECTOR or new_start+nodes>u16(out,MDB+18):
        raise ValueError("unexpected chained-map allocation geometry")

    def mark(i, used, expected):
        byte, mask = bitmap+i//8, 0x80>>(i%8)
        if bool(out[byte]&mask) != expected:
            raise ValueError("unexpected chained-map candidate allocation")
        out[byte] = out[byte]|mask if used else out[byte]&~mask

    for n in range(old_start,old_start+4):
        mark(n,False,True)
    for n in range(new_start,new_start+nodes):
        mark(n,True,False)
    header = allocation+new_start*SECTOR
    out[header:header+4*SECTOR] = out[old_header:old_header+4*SECTOR]
    out[old_header:old_header+4*SECTOR] = bytes(4*SECTOR)
    for mdb in (MDB,len(out)-2*SECTOR):
        struct.pack_into(">IHH",out,mdb+146,nodes*SECTOR,new_start,nodes)
        struct.pack_into(">H",out,mdb+34,u16(out,mdb+34)+4-nodes)
    struct.pack_into(">I",out,header,map_node)
    struct.pack_into(">II",out,header+36,nodes,nodes-5)  # 4 tree nodes, 1 map node.
    linked = header+map_node*SECTOR
    out[linked:linked+SECTOR] = bytes(SECTOR)
    out[linked+8] = 2
    struct.pack_into(">H",out,linked+10,1)
    struct.pack_into(">HH",out,linked+508,506,14)
    out[linked+14] = 0x80
    return out, header, linked


def prepare(tool, out):
    out.mkdir()
    plus = build_ownership(file="B", volume="Classic", folder_name="Folder", folder_id=DIRECTORY_ID,
                           parent=DIRECTORY_ID, file_start=FILE_ID, blessed=0)
    plus[8*BLOCK:8*BLOCK+len(DATA)] = DATA
    plus[9*BLOCK:9*BLOCK+len(RESOURCE)] = RESOURCE
    with TemporaryDirectory(prefix="dolly-hfs-plus-fixture-") as work:
        source = Path(work)/"FixturePlus.hfv"
        source.write_bytes(plus)
        clean_path = out/"NativeThreadExpected.hfv"
        subprocess.run([tool,"convert-hfs-standard",str(source),str(clean_path),"1600"],check=True)
        wide = Path(work)/"Wide.hfv"
        subprocess.run([tool,"convert-hfs-standard",str(source),str(wide),"5000"],check=True)
        chained, ch_header, map_node = extend_catalog_map(wide.read_bytes())
    clean = rebalance(clean_path.read_bytes())
    clean_path.write_bytes(clean)
    optional = remove_thread(clean, (4,FILE_ID), True)
    variants = {"NativeFileThreadMissing.hfv": remove_thread(clean,(4,FILE_ID)),
                "NativeFileThreadOptional.hfv": optional,
                "NativeDirectoryThreadMissing.hfv": remove_thread(optional,(3,DIRECTORY_ID))}
    header = catalog(clean)
    index_bad = bytearray(clean)
    index = header+3*SECTOR
    separator = index+u16(clean,index+508)
    if clean[separator:separator+13] != b"\x25\0\0\0\0\x02\x06Folder":
        raise ValueError("unexpected Classic HFS Catalog index key")
    index_bad[separator+12] = ord("s")
    variants["NativeCatalogIndexBad.hfv"] = index_bad
    left, right = header+SECTOR, header+2*SECTOR
    folder_key = right+u16(clean,right+510)
    if tag(clean[folder_key:folder_key+64]) != (1,2):
        raise ValueError("unexpected first record in right leaf")
    valence = folder_key+((clean[folder_key]+2)&~1)+4
    map_start = header+u16(clean,header+506)
    if (u16(clean,valence),u32(clean,header+20),u32(clean,left),
        u32(clean,right+4),clean[map_start]) != (1,6,2,1,0xf0):
        raise ValueError("unexpected clean Catalog metadata")
    for name, fields in (
        ("FirstLeafBad", (("I",header+24,0),)),
        ("LastLeafBad", (("I",header+28,0),)),
        ("CatalogValenceBad", (("H",valence,0),)),
        ("CatalogLeafCountBad", (("I",header+20,5),)),
        ("CatalogForwardBad", (("I",left,0),)),
        ("CatalogBackwardBad", (("I",right+4,0),)),
        ("CatalogNodeMapBad", (("B",map_start,0xd0),)),
        ("CatalogTwoLinksBad", (("I",left,0),("I",right+4,0))),
    ):
        damaged=bytearray(clean)
        for fmt, offset, value in fields:
            struct.pack_into(">"+fmt,damaged,offset,value)
        variants[f"Native{name}.hfv"]=damaged
    broken = bytearray(chained)
    broken[map_node+14] = 0
    two_sections = bytearray(broken)
    two_sections[ch_header+248] &= ~0x20
    variants["NativeChainMapExpected.hfv"] = chained
    variants["NativeChainMapMissing.hfv"] = broken
    variants["NativeChainMapTwoSectorsBad.hfv"] = two_sections
    fragmented, ext_header, mapping, index = fragment_catalog(clean)
    variants["NativeFragmentedCatalogExpected.hfv"] = fragmented
    for label,field,value in (("LeafCount",20,5),("FirstLeaf",24,0),("LastLeaf",28,0)):
        damaged = bytearray(fragmented)
        struct.pack_into(">I",damaged,header+field,value)
        variants[f"NativeFragmentedCatalog{label}Bad.hfv"] = damaged
    damaged = bytearray(damaged)
    struct.pack_into(">I",damaged,ext_header+20,0)
    variants["NativeFragmentedCatalogTwoTreesBad.hfv"] = damaged
    # Give the first two wrong mappings a perfectly valid look-alike index
    # node. Only checking the B-tree would let them pass.
    damaged = variants["NativeFragmentedCatalogLeafCountBad.hfv"]
    allocation = u16(damaged,MDB+28)*SECTOR
    bitmap = u16(damaged,MDB+14)*SECTOR
    for label, block, used in (("FreeBlock",24,False),("FileBlock",5,True)):
        at = allocation+block*SECTOR
        if bool(damaged[bitmap+block//8] & (0x80>>(block%8))) != used:
            raise ValueError("unexpected false mapping fixture allocation")
        wrong = bytearray(damaged)
        wrong[at:at+SECTOR] = damaged[index:index+SECTOR]
        struct.pack_into(">H",wrong,mapping+22,block)
        variants[f"NativeFragmentedCatalog{label}Bad.hfv"] = wrong
    wrong = bytearray(damaged)
    struct.pack_into(">H",wrong,mapping+20,2)
    variants["NativeFragmentedCatalogLogicalBlockBad.hfv"] = wrong
    for name,data in variants.items():
        (out/name).write_bytes(data)
    for image in sorted(out.glob("*.hfv")):
        print(hashlib.sha256(image.read_bytes()).hexdigest(), image.name)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("dolly_image")
    cli.add_argument("directory",type=Path)
    args=cli.parse_args()
    prepare(args.dolly_image,args.directory)
