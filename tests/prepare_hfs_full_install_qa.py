"""Re-encode a private Classic MacRoman FileDisk as HFS+ QA input.

The output is a Dolly test fixture, not an image qualified to mount in macOS.
The original is never written; executable and ROM data stay on the test host.
"""
import argparse
from collections import Counter
import hashlib
from pathlib import Path
import struct
import unicodedata

SECTOR = 512
BLOCK = 4096


def get(buf, offset, size=2):
    return int.from_bytes(buf[offset:offset+size], 'big')


def put(buf, offset, fmt, *values):
    struct.pack_into('>' + fmt, buf, offset, *values)


def sectors(n, block):
    return (n + block-1)//block


def read_classic(image):
    if len(image) < 6*SECTOR or len(image) % SECTOR:
        raise ValueError('Not a flat HFS Standard image')
    mdb = image[1024:1536]
    block, alloc, total = get(mdb, 20, 4), get(mdb, 28)*SECTOR, get(mdb, 18)
    if (mdb[:2] != b'BD' or not get(mdb, 10)&0x100 or not block or block % SECTOR
            or not total or alloc + total*block > len(image)-1024):
        raise ValueError('Invalid or unclean HFS Standard MDB')
    claimed = set()

    def fork(record, exts, size):
        out = bytearray()
        for i in range(3):
            start, n = struct.unpack_from('>HH', record, exts+4*i)
            if (not n and start) or start+n > total:
                raise ValueError('Invalid inline fork extent')
            blocks = set(range(start, start+n))
            if blocks & claimed:
                raise ValueError('Overlapping inline fork extents')
            claimed.update(blocks)
            out += image[alloc+start*block:alloc+(start+n)*block]
        if len(out) < size:
            raise ValueError('Fixture needs an extent overflow record')
        return bytes(out[:size])

    catalog = fork(mdb, 150, get(mdb, 146, 4))
    if len(catalog)<512 or get(catalog, 32)!=512 or catalog[8]!=1:
        raise ValueError('Invalid Classic catalog')
    leaf, last, prev = get(catalog, 24, 4), get(catalog, 28, 4), 0
    visited, items = set(), {}
    while leaf:
        if leaf in visited or leaf*512+512 > len(catalog):
            raise ValueError('Invalid catalog leaf link')
        visited.add(leaf)
        raw = catalog[leaf*512:leaf*512+512]
        count = get(raw, 10)
        if raw[8:10]!=b'\xff\x01' or get(raw, 4, 4)!=prev or not 1<=count<=124:
            raise ValueError('Invalid Classic catalog leaf')
        begin = get(raw, 510)
        if begin != 14:
            raise ValueError('Invalid first catalog record')
        for i in range(count):
            end = get(raw, 508-2*i)
            if not begin < end <= 512-2*(count+1):
                raise ValueError('Invalid catalog record boundary')
            k, begin = raw[begin:end], end
            if len(k)<8 or not 6<=k[0]<=37 or k[6]>31 or (k[0]+2)&~1>=len(k):
                raise ValueError('Invalid catalog key')
            r, name, parent = k[(k[0]+2)&~1:], k[7:7+k[6]], get(k, 2, 4)
            kind = r[0]
            if kind in (3, 4):
                continue
            if not name or (kind,len(r)) not in ((1,70),(2,102)):
                raise ValueError('Unsupported Classic catalog record')
            if kind == 1:
                id, dates, finder, flags = get(r,6,4), r[10:22], r[22:54], get(r,2)&1
                forks = (b'', b'')
            else:
                id, dates, finder, flags = get(r,20,4), r[44:56], r[4:20]+r[56:72], r[2]&1
                forks = (fork(r,74,get(r,26,4)), fork(r,86,get(r,36,4)))
            if id in items:
                raise ValueError('Duplicate Classic ID')
            items[id] = kind, parent, name, dates, finder, flags, forks
        prev, leaf = leaf, get(raw,0,4)
    if prev!=last or 2 not in items or not 1<len(items)<=1536:
        raise ValueError('Unsupported fixture catalog size')
    root=items[2]
    blessed=get(mdb,92,4)
    if root[:3]!=(1,1,mdb[37:37+mdb[36]]) or (blessed and
            (blessed not in items or items[blessed][0]!=1)):
        raise ValueError('Invalid volume root or Classic blessing')
    return mdb, items


def make_plus(image):
    mdb, items = read_classic(image)
    children = Counter(item[1] for item in items.values())
    forks, rows = [], []
    rel_block = 0

    def name_key(parent, name):
        return struct.pack('>HIH', len(name)+6, parent, len(name)//2) + name

    def append(key_order, record):
        rows.append((key_order, record))

    for id, (kind, parent, classic, dates, finder, flags, contents) in items.items():
        name = unicodedata.normalize('NFD', classic.decode('mac_roman'))
        encoded = name.encode('utf-16be')
        if len(encoded)>510:
            raise ValueError('Name cannot be encoded for QA')
        rec = bytearray(88 if kind==1 else 248)
        put(rec,0,'HHII',kind,flags | (2 if kind==2 else 0),children[id] if kind==1 else 0,id)
        rec[12:20], rec[28:32], rec[48:80] = dates[:8], dates[8:], finder
        for offset, payload in zip((88,168),contents):
            if payload:
                n=sectors(len(payload),BLOCK)
                put(rec,offset,'Q4I',len(payload),BLOCK,n,rel_block,n)
                forks.append((rec,offset+16,rel_block,payload))
                rel_block+=n
        append((parent,name.casefold()),(name_key(parent,encoded),rec))
        thread = struct.pack('>HHIH',kind+2,0,parent,len(encoded)//2)+encoded
        append((id,''),(name_key(id,b''),thread))
    groups=[]
    for _, (key, rec) in sorted(rows,key=lambda x:x[0]):
        length=len(key)+len(rec)
        if not groups or cursor+length>BLOCK-2*(len(groups[-1])+2):
            groups.append([])
            cursor=14
        groups[-1].append((key,rec))
        cursor+=length
    catblocks=1+len(groups)
    mapblocks=1
    while True:
        cat_start=2+mapblocks
        payload_start=cat_start+catblocks
        used=payload_start+rel_block
        total=used+8
        prospective=sectors(sectors(total,8),BLOCK)
        if prospective==mapblocks:
            break
        mapblocks=prospective
    target=bytearray(total*BLOCK)
    for rec, offset, rel, payload in forks:
        block=payload_start+rel
        put(rec,offset,'I',block)
        target[block*BLOCK:block*BLOCK+len(payload)]=payload
    header=bytearray(SECTOR)
    files=sum(item[0]==2 for item in items.values())
    put(header,0,'HHI',0x482b,4,0x100)
    header[16:24],header[24:28]=mdb[2:10],mdb[64:68]
    put(header,32,'IIIII',files,len(items)-files-1,BLOCK,total,total-used-1)
    put(header,64,'I',max(items)+1)
    put(header,72,'Q',1)  # Macintosh Roman.
    put(header,92,'I',get(mdb,92,4))
    put(header,112,'Q4I',sectors(total,8),BLOCK,mapblocks,1,mapblocks)
    put(header,192,'Q4I',BLOCK,BLOCK,1,1+mapblocks,1)
    put(header,272,'Q4I',catblocks*BLOCK,BLOCK,catblocks,cat_start,catblocks)
    target[1024:1536]=target[-1024:-512]=header
    for b in (*range(used),total-1):
        target[BLOCK+b//8]|=0x80>>(b%8)
    at=(1+mapblocks)*BLOCK
    target[at+8]=1
    put(target,at+10,'H',3)
    put(target,at+32,'HHII',BLOCK,10,1,0)
    at=cat_start*BLOCK
    target[at+8]=1
    put(target,at+10,'H',3)
    put(target,at+14,'HIIIIHHII',1,1,len(rows),1,len(groups),BLOCK,516,catblocks,0)
    # Dolly audits the complete leaf chain independently of the source
    # index. This deliberately does not pretend to model HFS+ collation.
    for i, group in enumerate(groups,1):
        at=(cat_start+i)*BLOCK
        put(target,at,'IIBBH',i+1 if i<len(groups) else 0,i-1,255,1,len(group))
        cursor=14
        for n,(key,rec) in enumerate(group):
            row=key+rec
            put(target,at+BLOCK-2*(n+1),'H',cursor)
            target[at+cursor:at+cursor+len(row)]=row
            cursor+=len(row)
        put(target,at+BLOCK-2*(len(group)+1),'H',cursor)
    return target, files, len(items)-files


def relative_hint_offset(resource):
    data, mapping, data_size, map_size = struct.unpack_from('>4I',resource)
    if data+data_size>len(resource) or mapping+map_size>len(resource) or map_size<30:
        raise ValueError('Invalid alias resource fork')
    types = mapping+get(resource,mapping+24)
    names = mapping+get(resource,mapping+26)
    count = get(resource,types)+1
    if not mapping+28<=types or types+2+8*count>names or names>mapping+map_size:
        raise ValueError('Invalid alias resource type list')
    matches=[]
    for i in range(count):
        pos=types+2+i*8
        if resource[pos:pos+4]!=b'alis':
            continue
        refs, first=get(resource,pos+4)+1,types+get(resource,pos+6)
        if first<types+2+8*count or first+12*refs>names:
            raise ValueError('Invalid alias resource reference list')
        for j in range(refs):
            ref=first+12*j
            if get(resource,ref):
                continue
            at=data+get(resource,ref+5,3)
            if at+4>data+data_size:
                raise ValueError('Truncated alias resource length')
            length=get(resource,at,4)
            if length<154 or at+4+length>data+data_size or get(resource,at+10)!=2:
                raise ValueError('Invalid Classic alias record')
            matches.append(at+4+130)
    if len(matches)!=1:
        raise ValueError('No unique alis resource 0')
    return matches[0]


def verify_classic(source, result):
    original, expected=read_classic(source)
    projected, found=read_classic(result)
    if expected.keys()!=found.keys() or original[2:10]!=projected[2:10] or original[92:96]!=projected[92:96]:
        raise ValueError('Conversion changed CNIDs, volume dates or Classic blessing')
    normalized=0
    for id,(a,b) in ((id,(expected[id],found[id])) for id in expected):
        if a[:6]!=b[:6] or a[6][0]!=b[6][0]:
            raise ValueError(f'Catalog metadata or data fork differs for CNID {id}')
        old,new=a[6][1],b[6][1]
        if old!=new:
            # One qualified relative-hint edit may affect four bytes of
            # an alias only. The caller also runs Dolly's owner audit.
            if a[0]!=2 or not (get(a[4],8)&0x8000):
                raise ValueError(f'Resource fork differs for CNID {id}')
            off=relative_hint_offset(old)
            if new!=old[:off]+b'\xff'*4+old[off+4:]:
                raise ValueError(f'Unexpected alias resource change for CNID {id}')
            normalized+=1
    if source[:1024]!=result[:1024]:
        raise ValueError('Boot blocks did not match the installed control')
    return len(expected), normalized


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['prepare','verify'])
    parser.add_argument('classic',type=Path)
    parser.add_argument('other',type=Path)
    args=parser.parse_args()
    source=args.classic.read_bytes()
    source_hash=hashlib.sha256(source).hexdigest()
    if args.action=='prepare':
        blob,files,folders=make_plus(source)
        with args.other.open('xb') as f:
            f.write(blob)
        print(f'HFS+ QA input: {files} files, {folders} folders including root, {len(blob)} bytes')
        print('Fixture SHA256:',hashlib.sha256(blob).hexdigest())
    else:
        items,aliases=verify_classic(source,args.other.read_bytes())
        print(f'Verified {items} catalog items and both forks; {aliases} alias hints cleared')
    if hashlib.sha256(args.classic.read_bytes()).hexdigest()!=source_hash:
        raise ValueError('Source changed')
    print('Source SHA256:',source_hash)


if __name__=='__main__':
    main()
