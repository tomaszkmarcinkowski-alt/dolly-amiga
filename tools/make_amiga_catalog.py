#!/usr/bin/env python3
"""Build a native FORM CTLG catalog, with optional CatComp .cd/.ct export."""

import argparse
import json
from pathlib import Path
import re
import struct

VERSION = "$VER: Dolly.catalog 1.0 (15.12.2026)"
LINE = re.compile(r'^DOLLY_MESSAGE\((\d+), ([A-Z][A-Z_0-9]*), ("(?:[^"\\]|\\.)*")\)$')

# Classic language tables. AmigaPL follows libcodesets' AmigaPL table.
PL = dict(zip("ąćęłńóśźżĄĆĘŁŃÓŚŹŻ",
              bytes.fromhex("e2 ea eb ee ef f3 f4 fa fb c2 ca cb ce cf d3 d4 da db")))
# Legacy Czech X-ATO-E2 byte pairs corroborated against the original
# ShapeShifter Czech .ct. AmigaOS 3.2.2 Czech uses ISO-8859-2 instead.
CZ = dict(zip("áčďěíňóřšťůéýžÁČĎĚÍŇÓŘŠŤŮÉÝŽ",
              bytes.fromhex("c1 c3 c4 c5 c9 ce cf d2 d3 d4 ca d7 d9 da e1 e3 e4 e5 e9 ee ef f2 f3 f4 ea f7 f9 fa")))
LANGUAGE = {
    "polski": ("polski", "polski", PL, 0),
    "polski-iso": ("polski", "polski", "iso8859_2", 5),
    "czech": ("czech", "czech", "iso8859_2", 5),
    "čeština": ("czech", "čeština", "iso8859_2", 5),
    "czech-e2": ("czech", "czech", CZ, 0),
    "čeština-e2": ("czech", "čeština", CZ, 0),
    **{lang: (lang, lang, "iso8859_1", 4)
       for lang in ("deutsch", "suomi", "svenska", "français", "italiano")},
}


def encode(text, encoding):
    if isinstance(encoding, str):
        return text.encode(encoding)
    return bytes(encoding[c] if c in encoding else c.encode("ascii")[0] for c in text)


def chunk(tag, payload):
    return tag + struct.pack(">I", len(payload)) + payload + bytes(len(payload) & 1)


def labels(text):
    rows = {}
    for line_no, line in enumerate(text.splitlines(), start=1):
        key, sep, value = line.partition("\t")
        if not sep or key in rows or "\t" in value:
            raise ValueError(f"line {line_no}: expected a unique key and a tab")
        rows[key] = re.sub(r'\\([nts\\])', lambda m: {"n":"\n","t":"\t","s":" ","\\":"\\"}[m[1]], value)
    return rows


def messages(source):
    rows, seen = [], set()
    for line_no, line in enumerate(source.splitlines(), start=1):
        if not line.startswith("DOLLY_MESSAGE"):
            continue
        match = LINE.fullmatch(line)
        if not match:
            raise ValueError(f"line {line_no}: malformed message definition")
        number, symbol, english = match.groups()
        ident = int(number)
        if ident != len(rows) + 1 or symbol in seen:
            raise ValueError(f"line {line_no}: IDs must be sequential and symbols unique")
        seen.add(symbol)
        fallback = json.loads(english)
        if not fallback or not fallback.isascii():
            raise ValueError(f"line {line_no}: English fallback must be nonempty ASCII")
        rows.append((ident, symbol, fallback))
    return rows


def compile_catalog(rows, translations, language, encoding, codeset):
    entries = []
    unknown = translations.keys() - {symbol for _, symbol, _ in rows}
    if unknown:
        raise ValueError(f"unknown message IDs: {', '.join(sorted(unknown))}")
    for ident, symbol, fallback in rows:
        translation = translations.get(symbol, "")
        if any((ord(ch) < 32 and ch not in "\n\t") or ord(ch) == 127 for ch in fallback + translation):
            raise ValueError(f"{symbol}: invalid plain label")
        if not translation or translation == fallback:
            continue  # locale.library will use built-in English for this ID.
        try:
            encoded = encode(translation, encoding)
        except UnicodeEncodeError as exc:
            raise ValueError(f"{symbol}: unsupported character in {language}") from exc
        # STRS records have a mandatory NUL and round up to a longword.
        # The stored length counts NUL only if needed to advance the record.
        length = len(encoded) + (len(encoded) % 4 == 0)
        entries.append(struct.pack(">II", ident, length) + encoded + bytes(4 - len(encoded) % 4))
    if not entries:
        raise ValueError("the catalog contains no translations")
    form = (b"CTLG" + chunk(b"FVER", VERSION.encode("ascii") + b"\x00")
            + chunk(b"LANG", encode(language, encoding) + b"\x00")
            + chunk(b"CSET", struct.pack(">I", codeset) + bytes(28))
            + chunk(b"STRS", b"".join(entries)))
    return chunk(b"FORM", form)


def export_catcomp(directory, rows, translations, language, encoding, codeset):
    directory.mkdir(parents=True, exist_ok=True)
    escape = lambda value: value.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")
    descriptor = "".join(f"{key} ({ident}//)\n{escape(value)}\n" for ident, key, value in rows)
    ct = [f"## version {VERSION}", f"## language {language}", f"## codeset {codeset}"]
    for _, key, _ in rows:
        ct += [key, escape(translations.get(key, ""))]
    (directory / "Dolly.cd").write_bytes(descriptor.encode("ascii"))
    (directory / "Dolly.ct").write_bytes(encode("\n".join(ct) + "\n", encoding))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--language", choices=LANGUAGE, default="polski")
    parser.add_argument("--translation", type=Path)
    parser.add_argument("--catcomp-dir", type=Path)
    args = parser.parse_args()
    file_stem, language, encoding, codeset = LANGUAGE[args.language]
    translation = args.translation or args.source.with_name(file_stem + ".tsv")
    try:
        rows = messages(args.source.read_text(encoding="utf-8"))
        translations = labels(translation.read_text(encoding="utf-8"))
        catalog = compile_catalog(rows, translations, language, encoding, codeset)
        if args.catcomp_dir:
            export_catcomp(args.catcomp_dir, rows, translations, language, encoding, codeset)
    except ValueError as exc:
        parser.error(str(exc))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(catalog)


if __name__ == "__main__":
    main()
