"""Exercise the guarded SFS export through the host CLI."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile


def sha(path):
    return hashlib.sha256(path.read_bytes()).digest()


def run(vet, image, target, *, part=2, name="Two", block=10):
    return subprocess.run(
        [vet, f"FROM={image}", "SFSEXPORT", f"PARTITION={part}",
         f"CONTAINER={block}", f"NAME={name}", f"TO={target}"],
        capture_output=True, text=True, timeout=30
    )


def main(vet, fixtures):
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        prefix = path / "case"
        subprocess.run([fixtures, "--write-sfs-export-fixtures", str(prefix)],
                       check=True, timeout=30)
        for variant in (0, 2):
            free = path / f"case-sfs{variant}-free.hdf"
            used = path / f"case-sfs{variant}-used.hdf"
            hashes = sha(free), sha(used)
            target = path / f"Two-{variant}.unverified"
            partial = target.with_name(target.name + ".partial")
            result = run(vet, free, target)
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert "Exported UNVERIFIED" in result.stdout
            assert target.read_bytes() == bytes([0x62]) * 512 + bytes([0x60]) * 265
            assert not partial.exists()
            target.write_bytes(b"do not replace")
            assert run(vet, free, target).returncode != 0
            assert target.read_bytes() == b"do not replace" and not partial.exists()
            target.unlink()
            partial.write_bytes(b"existing provisional file")
            assert run(vet, free, target).returncode != 0
            assert partial.read_bytes() == b"existing provisional file" and not target.exists()
            partial.unlink()
            for image, options in [
                (used, {}), (free, {"part": 1}), (free, {"name": "two"}),
                (free, {"name": "../Two"}), (free, {"block": 11}),
            ]:
                verdict = run(vet, image, target, **options)
                assert verdict.returncode != 0, (verdict.stdout, verdict.stderr)
                assert not target.exists() and not partial.exists()
            assert run(vet, free, target.with_suffix(".bin")).returncode != 0
            assert hashes == (sha(free), sha(used))

            linked = path / f"case-sfs{variant}-linked.hdf"
            linked_hash = sha(linked)
            result = run(vet, linked, target, block=9, name="One")
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert target.read_bytes() == bytes([0x51]) * 503
            target.unlink()
            assert run(vet, linked, target, block=10, name="One").returncode != 0
            assert not target.exists() and not partial.exists()
            assert sha(linked) == linked_hash



if __name__ == "__main__":
    main(*sys.argv[1:])
