"""Exercise the actual no-clobber HDF destination from the POSIX CLI."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile


def sha(path):
    return hashlib.sha256(path.read_bytes()).digest()


def run(argv, ok):
    result = subprocess.run(argv, capture_output=True, text=True, check=False)
    assert (result.returncode == 0) == ok, (argv, result)
    return result.stdout + result.stderr


def main():
    cli, fixture = sys.argv[1:]
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        current, reference, output = (base / name for name in ("live.hdf", "old.hdf", "new.hdf"))
        run([fixture, current, reference], True)
        before = sha(current), sha(reference)
        run([cli, "--survey", current], False)
        run([cli, "--survey", reference, "1"], False)
        survey = run([cli, "--survey", current, "1"], True)
        assert "detached roots 0, indexed roots 0" in survey
        assert "no image written" in survey
        run([cli, "--probe", current, reference], False)
        text = run([cli, "--probe", current, reference, "1"], True)
        assert "no image written" in text
        cmd = [cli, "--restore-from-trusted-reference", current, reference]
        run([*cmd, current, "1"], False)
        alias = base / "alias.hdf"
        alias.hardlink_to(current)
        run([cli, "--probe", current, alias, "1"], False)
        output.write_bytes(b"keep existing output")
        run([*cmd, output, "1"], False)
        assert output.read_bytes() == b"keep existing output"
        output.unlink()
        damaged = base / "wrong-neighbor.hdf"
        wrong = bytearray(reference.read_bytes())
        wrong[-1] ^= 0x80
        damaged.write_bytes(wrong)
        run([cli, "--restore-from-trusted-reference", current, damaged, output, "1"], False)
        assert not output.exists()
        text = run([*cmd, output, "1"], True)
        assert "Verified new HDF" in text
        assert output.read_bytes() == reference.read_bytes()
        assert (sha(current), sha(reference)) == before
        assert not list(base.glob("*.dolly-part-*"))


if __name__ == "__main__":
    main()
