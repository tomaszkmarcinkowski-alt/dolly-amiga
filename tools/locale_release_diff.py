#!/usr/bin/env python3
"""Compare catalog sources and translations between Dolly releases."""

import argparse
import csv
from pathlib import Path
import subprocess

from make_amiga_catalog import LANGUAGE, compile_catalog, labels, messages

LANGS = ("polski", "czech", "deutsch", "suomi", "svenska", "français", "italiano")


def git(*args):
    return subprocess.run(["git", *args], check=True, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE).stdout.decode("utf-8")


def load(ref):
    def read(name):
        pathname = "locale/" + name
        return git("show", f"{ref}:{pathname}") if ref else Path(pathname).read_text(encoding="utf-8")
    if ref and not git("ls-tree", "-r", "--name-only", ref, "--", "locale/messages.def").strip():
        return {}, {lang:{} for lang in LANGS}
    rows = messages(read("messages.def"))
    if not rows:
        raise ValueError("the message list is empty")
    keys = [key for _,key,_ in rows]
    texts = {lang:labels(read(lang+".tsv")) for lang in LANGS}
    for lang in LANGS:
        if list(texts[lang]) != keys or not all(texts[lang].values()):
            raise ValueError(f"{lang}: entries differ from the English key list or are blank")
    for stem, language, encoding, codeset in LANGUAGE.values():
        compile_catalog(rows,texts[stem],language,encoding,codeset)
    return {key:(ident,english) for ident,key,english in rows}, texts


def compare(prior, prior_texts, current, current_texts):
    occupied = {ident:key for key,(ident,_) in prior.items()}
    for key,(ident,_) in current.items():
        if (key in prior and prior[key][0] != ident) or (ident in occupied and occupied[ident] != key):
            raise ValueError(f"{key}: changed or reused catalog ID {ident}")
    for key in dict.fromkeys([*current, *prior]):
        old, new = prior.get(key), current.get(key)
        change = "Added" if not old else "Removed" if not new else "English edited" if old != new else ""
        updated = [lang for lang in LANGS if prior_texts[lang].get(key) != current_texts[lang].get(key)]
        if not change and updated:
            change = "Translations edited"
        yield key, old, new, change, updated


def write_review(path, rows, current_texts):
    # BOM lets classic Windows spreadsheet import recognize UTF-8. Quoted cells
    # preserve embedded tabs, line breaks, printf directives and accelerators.
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t")
        writer.writerow(["ID", "Klucz", "Zmiana", "Angielski przed", "Angielski teraz", "Polski",
                         "Czeski", "Niemiecki", "Fiński", "Szwedzki", "Francuski", "Włoski"])
        kinds = {"Added":"Nowy", "Removed":"Usunięty", "English edited":"Zmieniono angielski",
                 "Translations edited":"Zmieniono tłumaczenia", "":""}
        for key, old, new, change, _ in rows:
            writer.writerow([(new or old)[0], key, kinds[change], old[1] if old else "",
                             new[1] if new else "", *(current_texts[lang].get(key, "") for lang in LANGS)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", help="previous release tag or commit")
    parser.add_argument("--head", help="candidate commit, default: working tree")
    parser.add_argument("--review-tsv", type=Path, help="export all current labels and their translations; include removed IDs")
    args = parser.parse_args()
    try:
        current, current_texts = load(args.head)
        if not args.base:
            print(f"Checked {len(current)} stable IDs and all catalog variants.")
            if args.review_tsv:
                write_review(args.review_tsv,
                             [(key, None, new, "", []) for key, new in current.items()], current_texts)
            return
        if not git("rev-parse","--verify","--end-of-options",args.base+"^{commit}").strip():
            raise ValueError("invalid base")
        prior, prior_texts = load(args.base)
        rows = list(compare(prior, prior_texts, current, current_texts))
        if args.review_tsv:
            write_review(args.review_tsv, rows, current_texts)
        print(f"Localization delta: {args.base} -> {args.head or 'working tree'}")
        print("ID\tChange\tKey\tEnglish before\tEnglish now\tChanged languages")
        total = 0
        for key, old, new, change, updated in rows:
            if change:
                total += 1
                print(f"{(new or old)[0]}\t{change}\t{key}\t{old[1] if old else ''!r}\t"
                      f"{new[1] if new else ''!r}\t{', '.join(updated)}")
        print(f"Changed entries: {total}")
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
