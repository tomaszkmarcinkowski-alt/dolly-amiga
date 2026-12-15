#!/usr/bin/env python3
"""Read catalog metadata and selected strings without AmigaOS or WinUAE."""

import argparse
import json
from pathlib import Path
import struct

from make_amiga_catalog import CZ, PL

LIMIT = 4 * 1024 * 1024


def read_catalog(path):
    with path.open("rb") as stream:
        data = stream.read(LIMIT + 1)
    if (len(data) < 12 or len(data) > LIMIT or data[:4] != b"FORM"
            or data[8:12] != b"CTLG" or struct.unpack_from(">I",data,4)[0] + 8 != len(data)):
        raise ValueError(f"{path.name}: not a complete bounded FORM CTLG")
    chunks = {}
    at = 12
    while at < len(data):
        if len(data) - at < 8:
            raise ValueError(f"{path.name}: incomplete chunk header")
        tag, size = struct.unpack_from(">4sI", data, at)
        at += 8
        end = at + size
        if end + (size & 1) > len(data) or tag in chunks:
            raise ValueError(f"{path.name}: duplicate or incomplete chunk")
        chunks[tag] = data[at:end]
        at = end + (size & 1)
    strings = chunks.get(b"STRS", b"")
    at = 0
    values = {}
    while at < len(strings):
        if len(strings) - at < 8:
            raise ValueError(f"{path.name}: incomplete STRS header")
        ident, size = struct.unpack_from(">II", strings, at)
        at += 8
        padded = (size + 3) & ~3
        if not size or at + padded > len(strings) or ident in values:
            raise ValueError(f"{path.name}: invalid STRS record for ID {ident}")
        # A string may contain real embedded NULs (e.g. menu shortcuts).
        # Only the final NUL within the declared length is terminator.
        entry = strings[at:at+size]
        if entry.endswith(b"\0"):
            entry = entry[:-1]
        elif size == padded:
            raise ValueError(f"{path.name}: STRS record without room for terminator")
        elif strings[at+size] != 0:
            raise ValueError(f"{path.name}: STRS record without terminator")
        values[ident] = entry
        at += padded
    lang = chunks.get(b"LANG", b"").split(b"\0", 1)[0].lower()
    cset = chunks.get(b"CSET", b"\0" * 4)
    if len(cset) < 4:
        raise ValueError(f"{path.name}: incomplete codeset")
    code = struct.unpack_from(">I",cset)[0]
    version = chunks.get(b"FVER", b"").split(b"\0", 1)[0].decode("latin-1")
    return lang, code, version, values


def decoder(language, codeset, override):
    if override is None:
        if codeset == 0:
            if language == b"polski":
                override = "amigapl"
            elif language in (b"czech", b"\xc3e\xd3tina"):
                override = "ato-e2"
            else:
                override = "latin-1"
        else:
            override = {4:"latin-1",5:"iso8859-2"}.get(codeset,"ascii")
    if override in ("amigapl", "ato-e2"):
        reverse = {value:char for char,value in (PL if override=="amigapl" else CZ).items()}
        def decode(data):
            return "".join(reverse.get(b,chr(b) if b<128 or override=="amigapl"
                                       else f"\\x{b:02x}") for b in data)
    else:
        def decode(data):
            return data.decode(override,errors="backslashreplace")
    return override,decode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", nargs="+", type=Path)
    parser.add_argument("--contains", action="append", default=[], metavar="TEXT",
                        help="include strings containing this text (repeatable, case-insensitive)")
    parser.add_argument("--id", action="append", default=[], type=int,
                        help="look up a selected numeric ID (repeatable)")
    parser.add_argument("--encoding", choices=["ascii","latin-1","iso8859-2","amigapl","ato-e2"],
                        help="override ambiguous encodings in a classic catalog")
    args = parser.parse_args()
    try:
        for path in args.catalog:
            lang,code,version,entries=read_catalog(path)
            name,decode=decoder(lang,code,args.encoding)
            matches={}
            for ident,raw in entries.items():
                value=decode(raw)
                if ident in args.id or any(k.casefold() in value.casefold() for k in args.contains):
                    matches[ident] = value
            print(json.dumps({"file":path.name,"version":version,"language":decode(lang),
                "language_hex":lang.hex(),"codeset":code,"decoded_as":name,"entries":len(entries),
                "matches":matches},ensure_ascii=False))
    except (OSError,ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
