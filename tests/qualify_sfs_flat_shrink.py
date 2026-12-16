"""Qualify the desktop flat output with pre-existing relocation QA HDFs."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

from qualify_sfs_shrink_projection import BS, seal, word


def qualify(tool, hdf):
    original = hdf.read_bytes()
    part = word(original, 28) * BS
    geometry = word(original, part + 140) * word(original, part + 148)
    start = word(original, part + 164) * geometry * BS
    length = word(original, start + 48) * BS
    image = bytearray(original[start:start + length])
    variant = image[3]
    assert image[:3] == b"SFS" and variant in (0, 2)
    for off in (0, len(image) - BS):
        struct.pack_into(">QQ", image, off + 32, 0, len(image))
        seal(image, off, variant)
    with tempfile.TemporaryDirectory() as work:
        source, output = (Path(work) / x for x in ("source.raw", "small.raw"))
        source.write_bytes(image)
        # Established QA fixture has one occupied 64-block run 7926 -> 103.
        args = [tool, "shrink-sfs-flat", source, output, "7936"]
        result = subprocess.run(args, check=True, capture_output=True)
        assert b"1 whole extents relocated" in result.stdout, result.stdout
        data = output.read_bytes()
        assert len(data) == 7936 * BS
        assert data[103 * BS:167 * BS] == image[7926 * BS:7990 * BS]
        end = len(data) - BS
        assert word(data, 44) == len(data) == word(data, end + 44)
        assert word(data, 48) == 7936 == word(data, end + 48)
        assert subprocess.run(args, capture_output=True).returncode != 0
        assert output.read_bytes() == data
        assert source.read_bytes() == image
        rejected = Path(work) / "too-small.raw"
        assert subprocess.run([tool, "SHRINKSFS", f"FROM={source}", f"TO={rejected}",
                               "TARGETSECTORS=8"], capture_output=True).returncode != 0
        assert not rejected.exists() and not list(Path(work).glob("*.dolly-*"))
        print(f"SFS/{variant}: {hashlib.sha256(data).hexdigest()} (flat clone, one extent relocated)")
    assert hdf.read_bytes() == original


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tool", type=Path)
    parser.add_argument("hdf", type=Path, nargs="+")
    args = parser.parse_args()
    for fixture in args.hdf:
        qualify(args.tool.resolve(), fixture)
