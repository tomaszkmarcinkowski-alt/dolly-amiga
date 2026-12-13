"""Generate MacBinary II imports and compare Classic HFS filename lookups."""
import argparse
import binascii
import hashlib
import json
import os
from pathlib import Path
import struct
import string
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


def prepare(directory, mixed=False, roman=False):
    directory.mkdir()
    rows = []
    alphabet = "AĄĆĘŁŃÓŚŹŻ"
    if mixed:
        alphabet = string.ascii_uppercase + string.digits + " -._" + alphabet[1:]
    encoding = "mac_roman" if roman else "mac_latin2"
    if roman:
        # Exact additional repertoire found on the full English 8.1 QA
        # volume. Keep CR internal here; the extra cases exercise real suffixes.
        alphabet = string.ascii_uppercase + string.digits + " -._" + (
            '\r!"$&\'()+,/?ÇÑ°®™ƒ—')
    suffix = "X" if (mixed or roman) else ""
    for i, upper in enumerate(alphabet, 1):
        preserved, query = "QA-" + upper + suffix, "qa-" + (upper+suffix).lower()
        key, other = (s.encode(encoding) for s in (preserved, query))
        payload = f"Dolly Classic filename test {i:02}\r".encode("ascii")
        filename = f"case-{i:02}.bin"
        (directory / filename).write_bytes(macbinary(key, payload))
        rows.append({"file": filename, "name": preserved, "query": query,
                     "mac_ce_hex": key.hex(), "query_hex": other.hex(),
                     "data_sha256": hashlib.sha256(payload).hexdigest()})
    if roman:
        for role, name in (("canonical-icon", "Icon\r"),
                           ("trailing-cr", "QA-tail\r")):
            key, other = (s.encode(encoding) for s in (name, name.lower()))
            payload = f"Dolly Classic filename test {len(rows)+1:02}\r".encode("ascii")
            filename = role + ".bin"
            (directory / filename).write_bytes(macbinary(key, payload))
            rows.append({"file": filename, "name": name, "query": name.lower(),
                         "mac_ce_hex": key.hex(), "query_hex": other.hex(),
                         "data_sha256": hashlib.sha256(payload).hexdigest()})
    volume = "DollyNameQA" if roman else "Dolly-Łódź"
    manifest = {"encoding": "Macintosh Roman" if roman else "Mac OS Central European",
                "python_codec": encoding, "suggested_volume": volume,
                "tests": rows}
    (directory / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                                              encoding="utf-8")
    print(f"Prepared {len(rows)} MacBinary imports; no guest test has run.")


def host_check(directory, hfsutils):
    """Report a host reference, not a result for the localized Mac OS guest."""
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    rows = manifest["tests"]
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
        if manifest.get("python_codec") == "mac_roman":
            # hcopy interprets '?' as a wildcard. Read stored name bytes and
            # forks directly instead of confusing shell matching with HFS lookup.
            image_check(directory, hfv)
            return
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


def u16(data, at):
    return struct.unpack_from(">H", data, at)[0]


def u32(data, at):
    return struct.unpack_from(">I", data, at)[0]


def root_files(image, wanted):
    """Read the real leaf order, without using a host filename comparator."""
    sector = 512
    mdb = image[2*sector:3*sector]
    if len(mdb) != sector or mdb[:2] != b"BD" or u16(mdb, 124) == 0x482b:
        raise ValueError("expected a flat HFS Standard FileDisk")
    blocks, block_bytes, base = u16(mdb, 18), u32(mdb, 20), u16(mdb, 28)*sector
    if not blocks or not block_bytes or block_bytes % sector or base < 3*sector or (
            base + blocks*block_bytes > len(image) - 2*sector):
        raise ValueError("invalid HFS allocation area")

    def inline_fork(record, off, size):
        if size > len(image):
            raise ValueError("fork exceeds the image")
        chunks = bytearray()
        remaining = size
        for i in range(3):
            start, count = struct.unpack_from(">HH", record, off + 4*i)
            if not count:
                if start:
                    raise ValueError("zero-length extent with a nonzero start")
                continue
            if start + count > blocks:
                raise ValueError("extent outside the HFS allocation area")
            offset = base + start*block_bytes
            length = min(count*block_bytes, remaining)
            chunks.extend(image[offset:offset+length])
            remaining -= length
        if remaining:
            raise ValueError("QA verifier requires inline extents")
        return chunks

    catalog = inline_fork(mdb, 150, u32(mdb, 146))
    if (len(catalog) < sector or len(catalog) % sector or catalog[8] != 1
            or u16(catalog, 32) != sector):
        raise ValueError("expected a Classic catalog with 512-byte nodes")
    node_id, last = u32(catalog, 24), u32(catalog, 28)
    total_records = u32(catalog, 20)
    visited, found = set(), {}
    previous = seen_records = 0
    while node_id:
        if node_id in visited or node_id >= len(catalog)//sector or len(visited) >= 4096:
            raise ValueError("invalid or excessive catalog leaf chain")
        visited.add(node_id)
        node = catalog[node_id*sector:(node_id+1)*sector]
        records = u16(node, 10)
        if node[8:10] != b"\xff\x01" or u32(node, 4) != previous or not 1 <= records <= 124:
            raise ValueError("invalid catalog leaf")
        offsets = [u16(node, sector-2*(i+1)) for i in range(records+1)]
        if (offsets[0] < 14 or offsets[-1] > sector-2*(records+1)
                or any(a >= b for a, b in zip(offsets, offsets[1:]))):
            raise ValueError("invalid catalog record offsets")
        for a, b in zip(offsets, offsets[1:]):
            if b-a < 8:
                raise ValueError("truncated catalog record")
            key_size, name_len = node[a], node[a+6]
            offset = a + ((key_size+2) & ~1)
            if (name_len > 31 or key_size not in (6+name_len, (6+name_len) | 1)
                    or offset >= b or a+7+name_len > offset):
                raise ValueError("malformed catalog key")
            if node[offset] != 2 or u32(node, a+2) != 2:  # file at volume root
                continue
            name = bytes(node[a+7:a+7+name_len])
            if name not in wanted:
                continue
            if name in found or b-offset != 102:
                raise ValueError("duplicate or malformed QA file")
            data = inline_fork(node[offset:b], 74, u32(node, offset+26))
            found[name] = hashlib.sha256(data).hexdigest()
        seen_records += records
        previous, node_id = node_id, u32(node, 0)
    if previous != last or seen_records != total_records:
        raise ValueError("catalog leaf chain totals disagree")
    return found, len(visited)


def read_image(path):
    limit = 16 * 1024 * 1024
    if not path.is_file():
        raise ValueError("expected a regular, disposable FileDisk image")
    with path.open("rb") as stream:
        image = stream.read(limit+1)
    if len(image) > limit:
        raise ValueError("name QA image exceeds 16 MiB")
    return image


def image_check(directory, path):
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    rows = manifest["tests"]
    expected = {bytes.fromhex(r["mac_ce_hex"]): r for r in rows}
    variants = {bytes.fromhex(r["query_hex"]): r for r in rows}
    image = read_image(path)
    found, leaves = root_files(image, expected.keys() | variants.keys())
    missing = expected.keys() - found.keys()
    if missing:
        names = ", ".join(expected[n]["name"] for n in sorted(missing))
        raise ValueError("missing exact root filenames: " + names)
    wrong = [r["name"] for n, r in expected.items() if found[n] != r["data_sha256"]]
    if wrong:
        raise ValueError("incorrect data forks: " + ", ".join(wrong))
    print(f"Verified {len(expected)} exact filenames and data forks over {leaves} catalog leaves.")
    print("On-disk order: " + ", ".join(n.decode(manifest.get("python_codec", "mac_latin2")).replace("\r", "\\r") for n in found))
    print("Case variants stored alongside originals: " +
          (", ".join(r["query"] for n, r in variants.items() if n in found) or "none"))
    print("Read-only verification; native case lookup and guest boot are not established.")


def compare_order(directory, reference, candidate):
    """Compare stored catalog order, without applying a host comparator."""
    rows = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))["tests"]
    exact = {bytes.fromhex(r["mac_ce_hex"]) for r in rows}
    keys = exact | {bytes.fromhex(r["query_hex"]) for r in rows}
    first = tuple(root_files(read_image(reference), keys)[0])
    second = tuple(root_files(read_image(candidate), keys)[0])
    if not exact <= set(first) or set(first) != set(second):
        raise ValueError("the two catalogs do not contain the same complete QA name set")
    if first != second:
        for i, (a, b) in enumerate(zip(first, second), 1):
            if a != b:
                raise ValueError(f"catalog order differs at entry {i}: "
                                 f"{a.hex()} vs {b.hex()}")
    print(f"Identical catalog order for {len(first)} names "
          f"({len(first)*(len(first)-1)//2} pairwise orderings).")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="action", required=True)
    gen = commands.add_parser("prepare")
    gen.add_argument("new_directory", type=Path)
    mode = gen.add_mutually_exclusive_group()
    mode.add_argument("--mixed-order", action="store_true")
    mode.add_argument("--roman-english-81", action="store_true")
    host = commands.add_parser("host-check")
    host.add_argument("suite", type=Path)
    host.add_argument("hfsutils_bin", type=Path)
    image = commands.add_parser("image-check")
    image.add_argument("suite", type=Path)
    image.add_argument("filedisk", type=Path)
    order = commands.add_parser("compare-order")
    order.add_argument("suite", type=Path)
    order.add_argument("reference", type=Path)
    order.add_argument("candidate", type=Path)
    args = cli.parse_args()
    if args.action == "prepare":
        prepare(args.new_directory, args.mixed_order, args.roman_english_81)
    elif args.action == "host-check":
        host_check(args.suite.resolve(), args.hfsutils_bin.resolve())
    else:
        try:
            if args.action == "image-check":
                image_check(args.suite, args.filedisk)
            else:
                compare_order(args.suite, args.reference, args.candidate)
        except (ValueError, struct.error) as error:
            raise SystemExit(str(error)) from None
