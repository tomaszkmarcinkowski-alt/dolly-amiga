"""Run the production PFS/3 plugin over a dedicated synthetic volume."""

from pathlib import Path
import subprocess
import sys
import tempfile


def main(make_fixture, plugin_test):
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / "source.raw"
        subprocess.run([make_fixture, "--write-pfs-relocation-fixture", source],
                       check=True, timeout=30)
        before = source.read_bytes()
        subprocess.run([plugin_test, source], check=True, timeout=45)
        assert source.read_bytes() == before


if __name__ == "__main__":
    main(*sys.argv[1:])
