"""Duplicate the clean selective DOS/1 fixture into a two-volume QA image."""
from pathlib import Path
import struct
import sys

BS=512
source,target=map(Path,sys.argv[1:3])
same_label=sys.argv[3:]==["--same-label"]
assert not sys.argv[3:] or same_label
b=bytearray(source.read_bytes())
def at(i): return i*BS
def get(i,o): return struct.unpack_from(">I",b,at(i)+o)[0]
def put(i,o,v): struct.pack_into(">I",b,at(i)+o,v)
def checksum(i,o,count):
    put(i,o,0)
    put(i,o,-sum(get(i,j*4) for j in range(count))&0xffffffff)
def name(i,o,label):
    b[at(i)+o:at(i)+o+32]=bytes([len(label)])+label.ljust(31,b'\0')
assert len(b)==272*BS and b[:4]==b"RDSK"
assert [get(i,164) for i in [1,2]]==[1,9] and [get(i,168) for i in [1,2]]==[8,16]
assert [get(i,192) for i in [1,2]]==[0x444f5301]*2
assert get(80,508)==1
b[at(144):at(272)]=b[at(16):at(144)]
name(1,36,b"QAOFF")
name(2,36,b"QANEXT")
checksum(1,8,64)
checksum(2,8,64)
if same_label:
    label=b[at(80)+433:at(80)+433+b[at(80)+432]]
    name(208,432,label)
    # Keep DOS volume identity distinct even with the same label.
    put(208,484,get(80,484)+1)
else:
    name(208,432,b"Sibling")
checksum(208,20,128)
with target.open("xb") as f:
    f.write(b)
