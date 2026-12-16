#!/usr/bin/env python3
"""Build and verify an Amiga LHA from an exact native build."""

import argparse
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile

from make_amiga_catalog import LANGUAGE, compile_catalog, encode, labels, messages

ROOT = Path(__file__).resolve().parents[1]
PLUGINS = ("diagnostics", "ffs", "hfs", "pfs", "rdb_recovery", "sfs")
LHA_OPTIONS = ("--system-kanji-code=latin1", "--archive-kanji-code=latin1")
README = """Dolly localization preview
=========================

Private MC68000 build. This is not the frozen APM/HFS release.
Extract to a separate drawer. Keep Dolly, Plugins and Catalogs together.

Dolly follows Preferred Languages in Prefs/Locale via the optional system
locale.library. Without an available catalog or library, Dolly uses built-in
English. Restart Dolly after changing the language. Some dynamic and plug-in
diagnostic messages remain English.

Polish defaults to AmigaPL. If your fonts use ISO-8859-2, manually copy
CatalogVariants/polski/ISO-8859-2/Dolly.catalog over Catalogs/polski/Dolly.catalog.
The default is also preserved under CatalogVariants/polski/AmigaPL.

Czech defaults to ISO-8859-2; CatalogVariants/czech/X-ATO-E2 contains two
alternates for legacy X-ATO-E2 systems. Manually copy the catalog matching the
preferred language drawer on that system. No installer is included.
"""


def catalog_paths():
    """Yield the compiler key, its host-relative path and its Amiga bytes."""
    for key, (_, language, encoding, _) in LANGUAGE.items():
        parent = "Catalogs"
        leaf = language
        if key == "polski-iso":
            parent, leaf = "CatalogVariants/polski", "ISO-8859-2"
        elif key.endswith("-e2"):
            parent = "CatalogVariants/czech/X-ATO-E2"
        yield key, f"{parent}/{leaf}/Dolly.catalog", (
            parent.encode("ascii") + b"/" + encode(leaf, encoding) + b"/Dolly.catalog")
    name = "CatalogVariants/polski/AmigaPL/Dolly.catalog"
    yield "polski", name, name.encode("ascii")


def snapshot(directory):
    return {os.fsencode(p.relative_to(directory)): p.read_bytes()
            for p in directory.rglob("*") if p.is_file()}


def package(native, output, lha, readme=None):
    if output.exists():
        raise FileExistsError(output)
    rows = messages((ROOT / "locale/messages.def").read_text(encoding="utf-8"))
    data = {}
    for key, host, guest in catalog_paths():
        stem, language, coding, cset = LANGUAGE[key]
        translations = labels((ROOT / f"locale/{stem}.tsv").read_text(encoding="utf-8"))
        expected = compile_catalog(rows, translations, language, coding, cset)
        built = (native / host).read_bytes()
        if not rows or built != expected:
            raise ValueError(f"{host}: stale or incorrect native catalog")
        if guest in data:
            raise ValueError(f"duplicate archive entry: {guest!r}")
        data[guest] = built
    for guest, host in [("Dolly", "dolly-two-window-demo")] + [
            (f"Plugins/{p}.plugin", f"Plugins/{p}.plugin") for p in PLUGINS]:
        payload = (native / host).read_bytes()
        if not payload.startswith(b"\x00\x00\x03\xf3"):
            raise ValueError(f"{host}: expected an Amiga Hunk executable")
        data[guest.encode("ascii")] = payload
    data[b"COPYING"] = (ROOT / "LICENSE").read_bytes()
    data[b"ReadMe"] = (readme.read_text(encoding="ascii") if readme else README).encode("ascii")
    with tempfile.TemporaryDirectory(prefix=".dolly-preview-", dir=output.parent) as tmp:
        work = Path(tmp)
        stage, extracted = work / "stage", work / "extracted"
        for name, payload in data.items():
            dest = os.fsencode(stage) + b"/" + name
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(dest, "wb") as target:
                target.write(payload)
            if name == b"Dolly":
                os.chmod(dest, 0o755)
        archive = work / "Dolly.lha"
        subprocess.run([lha, "a1q2", *LHA_OPTIONS, str(archive),
                        "Dolly", "Plugins", "Catalogs", "CatalogVariants", "ReadMe", "COPYING"],
                       cwd=stage, check=True)
        subprocess.run([lha, "tq2", *LHA_OPTIONS, str(archive)], cwd=work, check=True)
        extracted.mkdir()
        subprocess.run([lha, "xq2", *LHA_OPTIONS, str(archive)], cwd=extracted, check=True)
        if snapshot(extracted) != data:
            raise ValueError("archive round-trip changed file paths or contents")
        if not (extracted.joinpath("Dolly").stat().st_mode & stat.S_IXUSR):
            raise ValueError("archive lost Dolly's execute bit")
        # Exclusive copy keeps an existing archive safe even if it appeared meanwhile.
        with archive.open("rb") as source, output.open("xb") as target:
            shutil.copyfileobj(source, target)
    print(f"Verified {len(data)} files, twelve catalogs, {len(rows)} message IDs: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_build", type=Path)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--lha", default="lha", help="LHa CLI (override path)")
    parser.add_argument("--readme", type=Path, help="override the default private preview ReadMe")
    args = parser.parse_args()
    lha = shutil.which(args.lha)
    if os.name != "posix" or not lha:
        parser.error("requires a POSIX host and LHa with Latin-1 filename options")
    try:
        package(args.native_build.resolve(), args.archive.resolve(),
                os.path.abspath(lha), args.readme)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
