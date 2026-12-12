"""Generate MacBinary II imports and compare Classic HFS filename lookups."""
import argparse
import binascii
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory


def macbinary(name, data):
    if not 0 < len(name) <= 31:
        raise ValueError("outside Classic HFS filename limit")
    h = bytearray(128)
    h[1] = len(name)
    h[2:2 + len(name)] = name
    h[65:73] = b"TEXTttxt"
    struct.pack_into(">III", h, 83, len(data), 0, 0xBED00000)
    struct.pack_into(">I", h, 95, 0xBED00000)
    h[122:124] = b"\x81\x81"
    struct.pack_into(">H", h, 124, binascii.crc_hqx(h[:124], 0))
    return h + data + bytes(-len(data) % 128)


def prepare(directory):
    directory.mkdir()
    rows = []
    for i, (upper, lower) in enumerate(zip("AĄĆĘŁŃÓŚŹŻ", "aąćęłńóśźż"), 1):
        preserved, query = "QA-" + upper, "qa-" + lower
        key, other = (s.encode("mac_latin2") for s in (preserved, query))
        payload = f"Dolly Classic filename test {i:02}\r".encode("ascii")
        filename = f"case-{i:02}.bin"
        (directory / filename).write_bytes(macbinary(key, payload))
        rows.append({"file": filename, "name": preserved, "query": query,
                     "mac_ce_hex": key.hex(), "query_hex": other.hex(),
                     "data_sha256": hashlib.sha256(payload).hexdigest()})
    volume = "Dolly-Łódź"
    manifest = {"encoding": "Mac OS Central European", "suggested_volume": volume,
                "tests": rows}
    (directory / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                                              encoding="utf-8")
    print(f"Prepared {len(rows)} MacBinary imports; no guest test has run.")


def host_check(directory, hfsutils):
    """Report a host reference, not a result for the localized Mac OS guest."""
    rows = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))["tests"]
    fmt, cp = (os.fsencode(hfsutils / name) for name in ("hformat", "hcopy"))
    with TemporaryDirectory(prefix="dolly-hfs-classic-name-") as work:
        paths = Path(work)
        hfv, extracted = paths / "control.hfv", paths / "extracted"
        hfv.write_bytes(bytes(1024 * 1024))
        env = dict(os.environ, HOME=work, LC_ALL="C")
        subprocess.run([fmt, b"-l", b"DollyNameQA", os.fsencode(hfv)],
                       env=env, check=True, stdout=subprocess.DEVNULL)
        for row in rows:
            subprocess.run([cp, b"-m", os.fsencode(directory / row["file"]), b":"], env=env, check=True)
        mismatches = []
        for i, row in enumerate(rows):
            for field in ("mac_ce_hex", "query_hex"):
                name = b":" + bytes.fromhex(row[field])
                result = subprocess.run([cp, b"-r", name, os.fsencode(extracted)],
                                        env=env, capture_output=True)
                if result.returncode:
                    if field != "query_hex" or i == 0 or b"no such file or directory" not in result.stderr:
                        raise RuntimeError(result.stderr.decode("ascii", "backslashreplace").strip())
                    mismatches.append(row["name"])
                    continue
                actual = hashlib.sha256(extracted.read_bytes()).hexdigest()
                extracted.unlink()
                if actual != row["data_sha256"]:
                    raise ValueError(f"{row['name']}: unexpected payload during {field} lookup")
        print(f"hfsutils exact names: {len(rows)}/{len(rows)}; "
              f"alternate-case names: {len(rows) - len(mismatches)}/{len(rows)}.")
        if mismatches:
            print("Alternate-case misses: " + ", ".join(mismatches))
        print("Host reference only; Mac OS 8.1 and its locale have not been tested.")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="action", required=True)
    gen = commands.add_parser("prepare")
    gen.add_argument("new_directory", type=Path)
    host = commands.add_parser("host-check")
    host.add_argument("suite", type=Path)
    host.add_argument("hfsutils_bin", type=Path)
    args = cli.parse_args()
    if args.action == "prepare":
        prepare(args.new_directory)
    else:
        host_check(args.suite.resolve(), args.hfsutils_bin.resolve())
