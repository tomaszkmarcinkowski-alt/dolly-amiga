#!/usr/bin/env python3
"""Append reviewed GUI batches to the stable ID list and language TSVs."""
import argparse
import json
from pathlib import Path
import re

LANGS = ("polski", "czech", "deutsch", "suomi", "svenska", "français", "italiano")
SPECIAL = re.compile(r'\\([ntr"\\])')
UNESCAPE = {"n":"\n", "r":"\r", "t":"\t", '"':'"', "\\":"\\"}
DIRECTIVE = re.compile(r"%(?:%|[-+ #0]*(?:\*|[0-9]*)(?:\.(?:\*|[0-9]*))?"
                       r"(?:hh|ll|[hljztL])?[diouxXfFeEgGaAcsp])")


def decode(value):
    return SPECIAL.sub(lambda match: UNESCAPE[match[1]], value)


def escape(value):
    escaped = value.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")
    return re.sub(r" +$", lambda m: r"\s" * len(m[0]), escaped)


def merge(root, batches):
    file = root / "messages.def"
    original = file.read_text(encoding="utf-8")
    keys = list(re.findall(r"^DOLLY_MESSAGE\(\d+, (\w+),", original, re.M))
    tables = [root / (lang + ".tsv") for lang in LANGS]
    rows = [table.read_text(encoding="utf-8").splitlines() for table in tables]
    for table, content in zip(tables, rows):
        if [line.split("\t",1)[0] for line in content] != keys:
            raise ValueError(f"{table.name}: out of sync with messages.def")
    additions = []
    for batch in batches:
        for i, line in enumerate(batch.read_text(encoding="utf-8").splitlines(), 1):
            if not line or line.startswith("#"):
                continue
            fields = line.split("\t")
            if len(fields) != 9:
                raise ValueError(f"{batch}:{i}: expected nine TSV fields, found {len(fields)}")
            key, fallback, *translations = map(decode, fields)
            if key in keys:
                raise ValueError(f"{batch}:{i}: existing key {key}")
            if not re.fullmatch(r"[A-Z][A-Z_0-9]*", key) or not fallback or not fallback.isascii():
                raise ValueError(f"{batch}:{i}: invalid key or English fallback")
            expected = DIRECTIVE.findall(fallback)
            for lang, value in zip(LANGS, translations):
                if not value or DIRECTIVE.findall(value) != expected:
                    raise ValueError(f"{batch}:{i}: empty translation or format disagreement in {lang}")
            keys.append(key)
            additions.append(f"DOLLY_MESSAGE({len(keys)}, {key}, {json.dumps(fallback)})")
            for target, value in zip(rows, translations):
                target.append(f"{key}\t{escape(value)}")
    if not additions:
        raise ValueError("no catalog additions")
    file.write_text(original.rstrip("\n")+"\n"+"\n".join(additions)+"\n", encoding="utf-8")
    for table, content in zip(tables, rows):
        table.write_text("\n".join(content)+"\n",encoding="utf-8")
    return len(additions)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--locale", type=Path, default=Path("locale"))
    p.add_argument("batches", nargs="+", type=Path)
    args = p.parse_args()
    print(f"Appended {merge(args.locale, args.batches)} messages.")
