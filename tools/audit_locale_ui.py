#!/usr/bin/env python3
"""Find still-literal arguments at known native Dolly presentation sinks.

This is a deliberately bounded audit, not a proof of localization coverage:
it does not resolve variables, plugin messages, printf templates or macros.
"""
import argparse
import csv
import json
from pathlib import Path
import re
import sys

TOKENS = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:[^"\\]|\\.)*"|'
                    r"'(?:[^'\\]|\\.)*'|[a-zA-Z_]\w*|[(),{}\[\]]|\S")
SINKS = {
    "dolly_amiga_easy_request": ("", "Tytuł", "Komunikat", "Przycisk", "Przycisk", "Przycisk"),
    "dolly_warnings_blocked": ("", "Tytuł", "Powód blokady"),
    "dolly_warnings_note": ("", "Tytuł", "Pozycja", "Wynik", "Szczegóły", "Etykieta", "Komunikat"),
    "dolly_amiga_dialog_button": ("", "", "", "", "", "", "", "Przycisk"),
    "show_analysis_status": ("Stan",),
}
IGNORED = {"", "Dolly", "OK", "?", "-", "RDB...", "IFF DOLY"}


def audit(path):
    source = path.read_text(encoding="utf-8")
    tokens = [m for m in TOKENS.finditer(source) if not m[0].startswith(("/*", "//"))]
    for i, token in enumerate(tokens[:-1]):
        name = token[0]
        if name not in SINKS or tokens[i+1][0] != "(":
            continue
        level = 0
        args = [[]]
        for piece in tokens[i+2:]:
            value = piece[0]
            if value == ")" and not level:
                break
            if value == "," and not level:
                args.append([])
                continue
            if value in ("(", "{", "["):
                level += 1
            if value in (")", "}", "]"):
                level -= 1
            args[-1].append(piece)
        for role, arg in zip(SINKS[name], args):
            if not role or not arg or not all(part[0].startswith('"') for part in arg):
                continue
            try:
                entry = "".join(json.loads(part[0]) for part in arg)
            except ValueError:
                continue
            if entry not in IGNORED:
                yield (source.count("\n", 0, arg[0].start())+1, name, role, entry,
                       arg[0].start(), arg[-1].end())


def candidates(root, direct):
    """Report likely prose for manual review, not confirmed GUI positions."""
    from make_amiga_catalog import messages
    known = {value for _, _, value in messages(
        (root / "locale/messages.def").read_text(encoding="utf-8"))}
    groups = {}
    paths = sorted((root / "amiga").glob("*.c"))
    paths += sorted((root / "src").glob("dolly_*.c"))
    for path in paths:
        if path.stem.endswith(("_qa", "_probe", "_smoke", "_cli", "_bench")):
            continue
        text = path.read_text(encoding="utf-8")
        for t in TOKENS.finditer(text):
            if not t[0].startswith('"'):
                continue
            try:
                entry = json.loads(t[0])
            except ValueError:
                continue
            if (not entry or entry in known or entry in direct or len(entry)<8 or
                len(re.findall(r"[a-zA-Z]+",entry))<2 or
                not re.search(r"[a-z][a-z]+ ",entry) or
                entry.startswith(("%", "$VER:", "Usage:", "#"))):
                continue
            where = (str(path.relative_to(root)),text.count("\n",0,t.start())+1)
            first, count = groups.get(entry,(where,0))
            groups[entry] = (first,count+1)
    for entry, (where,count) in groups.items():
        yield (where[0],where[1],count,entry)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--candidates", action="store_true")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
    rows=[]
    for path in sorted((args.root / "amiga").glob("*.c")):
        if path.stem.endswith(("_qa", "_probe", "_smoke")) or "_plugin" in path.stem:
            continue
        for line, name, role, entry, _, _ in audit(path):
            rows.append([str(path.relative_to(args.root)),line,name,role,entry])
    if args.candidates:
        writer.writerow(["Plik", "Wiersz", "Wystąpienia", "Tekst do sprawdzenia"])
        writer.writerows(candidates(args.root,{row[-1] for row in rows}))
    else:
        writer.writerow(["Plik", "Wiersz", "Okno / funkcja", "Użycie", "Angielski (do przeniesienia)"])
        writer.writerows(rows)


if __name__ == "__main__":
    main()
