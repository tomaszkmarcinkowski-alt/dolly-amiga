"""Run the bounded read-only PFS patch test on the generated compact fixture."""
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    test, fixture = sys.argv[1:]
    with tempfile.TemporaryDirectory() as tmp:
        current, reference = (Path(tmp) / name for name in ("live.hdf", "old.hdf"))
        subprocess.run([fixture, current, reference], check=True)
        subprocess.run([test, current, reference], check=True)


if __name__ == "__main__":
    main()
