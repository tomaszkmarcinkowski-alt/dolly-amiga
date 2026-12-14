"""Decode known log outcomes without conflating host tests with guest results."""
from contextlib import redirect_stdout
from io import StringIO
import struct

from build_hfs_classic_thread_probe import decode


def result(volume=0, vref=-3, dr=0, fr=0, fid=0, dir_id=20, dir_parent=2,
           file_id=26, fid_parent=20, dir_name=b"Folder", fid_name=b"B", attr=0):
    data = bytearray(96)
    struct.pack_into(">4s5hBx4I", data, 0, b"DTH1", volume, vref, dr, fr, fid, attr,
                     dir_id, dir_parent, file_id, fid_parent)
    for at, name in ((32, dir_name), (64, fid_name)):
        data[at] = len(name)
        data[at+1:at+1+len(name)] = name
    return data


with redirect_stdout(StringIO()):
    good = result()
    assert decode(good, "file-reference") == 0
    assert decode(good, "no-file-reference") == 1
    assert decode(result(fid=-1300, fid_parent=0, fid_name=b""), "no-file-reference") == 0
    assert decode(result(dr=-120, dir_name=b"", dir_id=0), "missing-directory") == 0
    assert decode(result(volume=-35, vref=0, dr=-32768), "missing-directory") == 1
    for wrong in (result(fid_parent=21), result(fid_name=b"X"), result(file_id=27),
                  result(dir_id=19), result(dir_parent=3), result(dir_name=b"X"),
                  result(vref=0), result(attr=0x10), result(fr=-43), result(fid=-43)):
        assert decode(wrong, "file-reference") == 1
    for bad in (good[:-1], b"DNQ1" + good[4:], good[:32] + b"\x20" + good[33:]):
        try:
            decode(bad, "file-reference")
        except ValueError:
            pass
        else:
            raise AssertionError("corrupt result accepted")
