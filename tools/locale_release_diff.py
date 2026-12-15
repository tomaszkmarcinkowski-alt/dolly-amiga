#!/usr/bin/env python3
"""Compare catalog sources and translations between Dolly releases."""

import argparse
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", help="previous release tag or commit")
    parser.add_argument("--head", help="candidate commit, default: working tree")
    args = parser.parse_args()
    try:
        current, current_texts = load(args.head)
        if not args.base:
            print(f"Checked {len(current)} stable IDs and all catalog variants.")
            return
        if not git("rev-parse","--verify","--end-of-options",args.base+"^{commit}").strip():
            raise ValueError("invalid base")
        prior, prior_texts = load(args.base)
        occupied = {ident:key for key,(ident,_) in prior.items()}
        for key,(ident,_) in current.items():
            if (key in prior and prior[key][0] != ident) or (ident in occupied and occupied[ident] != key):
                raise ValueError(f"{key}: changed or reused catalog ID {ident}")
        print(f"Localization delta: {args.base} -> {args.head or 'working tree'}")
        print("ID\tChange\tKey\tEnglish before\tEnglish now\tChanged languages")
        total = 0
        for key in dict.fromkeys([*prior,*current]):
            old=prior.get(key)
            new=current.get(key)
            change="Added" if not old else "Removed" if not new else "English edited" if old!=new else ""
            updated=[l for l in LANGS if prior_texts[l].get(key)!=current_texts[l].get(key)]
            if not change and updated: change="Translations edited"
            if change:
                total+=1
                print(f"{(new or old)[0]}\t{change}\t{key}\t{old[1] if old else ''!r}\t"
                      f"{new[1] if new else ''!r}\t{', '.join(updated)}")
        print(f"Changed entries: {total}")
    except (ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
