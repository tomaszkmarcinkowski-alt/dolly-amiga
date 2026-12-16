"""Exercise a mutable host anchor with real file transactions/new processes."""
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile

import maintenance_anchor_qa as qa

DOMAIN = b"Dolly-QA-anchor!"
GEN1 = b"1" * 32
GEN2 = b"2" * 32
GEN3_A = b"A" * 32
GEN3_B = b"B" * 32


def spawn(*argv):
    return subprocess.Popen([sys.executable, "-B", __file__, *map(str, argv)],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)


def probe(*argv, expected=0):
    proc = spawn(*argv)
    out, err = proc.communicate(timeout=15)
    assert proc.returncode == expected, (argv, proc.returncode, out, err)
    return out.strip()


def child(mode, path, *args):
    with qa.open_existing(path) as db:
        if mode == "read":
            generation, tag = qa.read_anchor(db, DOMAIN)
            print(f"{generation}:{tag.hex()}")
            return 0
        operation, old, old_tag, new, new_tag = args
        def fail(phase):
            if phase == operation:
                os._exit(47)
        accepted = qa.advance(db, DOMAIN, (int(old), bytes.fromhex(old_tag)),
                              (int(new), bytes.fromhex(new_tag)), fail)
        return 0 if accepted else 3


def main():
    with tempfile.TemporaryDirectory(prefix="dolly-anchor-qa-") as root:
        outer = Path(root) / "outside-image-set"
        outer.mkdir()
        images = Path(root) / "disposable-emulator-images"
        images.mkdir()
        dbpath = outer / "authority.sqlite"
        probe("read", dbpath, expected=2)
        assert not dbpath.exists()
        with sqlite3.connect(dbpath) as provision:
            provision.execute(qa.SCHEMA)
            provision.execute("INSERT INTO anchor VALUES(?,?,?)",
                              (DOMAIN, (1).to_bytes(8, "big"), GEN1))
        provision.close()

        # Mirrors are transport fixtures, not HMAC evidence; the driver
        # integration and actual image format are deliberately not exercised.
        mirrors = images / "two-records"
        mirrors.write_bytes(GEN1 * 2)
        snapshot = images / "before"
        shutil.copyfile(mirrors, snapshot)
        assert probe("read", dbpath) == f"1:{GEN1.hex()}"
        rejected = ["cas", dbpath, "none", 1, GEN2.hex(), 2, GEN3_A.hex()]
        probe(*rejected, expected=3)  # generation alone is insufficient
        probe("cas", dbpath, "before_commit", 1, GEN1.hex(), 2, GEN2.hex(), expected=47)
        assert probe("read", dbpath) == f"1:{GEN1.hex()}"
        mirrors.write_bytes(GEN2 * 2)
        probe("cas", dbpath, "after_commit", 1, GEN1.hex(), 2, GEN2.hex(), expected=47)
        assert probe("read", dbpath) == f"2:{GEN2.hex()}"
        shutil.copyfile(snapshot, mirrors)
        assert mirrors.read_bytes() != bytes.fromhex(probe("read", dbpath).split(":")[1]) * 2
        probe("cas", dbpath, "none", 1, GEN1.hex(), 2, GEN2.hex(), expected=3)

        readers = [spawn("cas", dbpath, "none", 2, GEN2.hex(), 3, tag.hex())
                   for tag in (GEN3_A, GEN3_B)]
        for proc in readers:
            proc.communicate(timeout=15)
        assert sorted(proc.returncode for proc in readers) == [0, 3]
        winner = (GEN3_A, GEN3_B)[[proc.returncode for proc in readers].index(0)]
        assert probe("read", dbpath) == f"3:{winner.hex()}"
        with qa.open_existing(dbpath) as db:
            try:
                qa.read_anchor(db, b"wrong-domain!!!!")
            except ValueError:
                pass
            else:
                raise AssertionError("unknown domain accepted")
        db.close()
        dbpath.write_bytes(b"corrupt")
        probe("read", dbpath, expected=2)


if __name__ == "__main__":
    if len(sys.argv) > 1:
        try:
            sys.exit(child(sys.argv[1], Path(sys.argv[2]), *sys.argv[3:]))
        except (OSError, sqlite3.Error, ValueError):
            sys.exit(2)
    main()
