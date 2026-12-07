"""Optional end-to-end check with the WinUAE SFS/2 quick-format QA fixtures.

Input directory: chain-map-free.hdf, chain-map-used.hdf and
old-nested-readback.bin. The HDFs are controlled copies, not raw captures.
"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


HASHES = {
    "chain-map-free.hdf": "a6181b9d138fa85839921eaac0924f81d4b9bc0b566638d3c2d04b690d6c2d4a",
    "chain-map-used.hdf": "2981a4e12c7a2ba93c7cd0de19487f3146deda677626b62c16bc8bee3e4b7694",
    "old-nested-readback.bin": "46c24654ed1ec8ad1fd8021f57bfa7680abef1c1e068959111b81c1fe45f4bbb",
    "native-no-leaf.hdf": "a2f25c1941b6d6fa8e73b072575d04ade8a24642b4f46e12bd6ef033c8172f1d",
}


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def verify_hash(path):
    check(
        hashlib.sha256(path.read_bytes()).hexdigest() == HASHES[path.name],
        f"Unexpected SHA-256 for {path.name}",
    )


def export(command, source, tag, output, ref):
    target = output / f"{tag}-{ref}.unverified"
    p = subprocess.run(
        [str(command), f"FROM={source}", "SFSEXPORT", "PARTITION=1",
         "CONTAINER=10", f"NAME={ref}", f"TO={target}"],
        capture_output=True, encoding="utf-8", errors="replace", timeout=60,
    )
    (output / f"{tag}-{ref}.log").write_text(p.stdout + p.stderr, encoding="utf-8")
    check(not target.with_name(target.name + ".partial").exists(), "Leaked partial file")
    return p, target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dolly_vet", type=Path)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("output_parent", type=Path)
    args = parser.parse_args()
    command = args.dolly_vet.resolve(strict=True)
    fixtures = args.fixtures.resolve(strict=True)
    free = fixtures / "chain-map-free.hdf"
    used = fixtures / "chain-map-used.hdf"
    original = fixtures / "old-nested-readback.bin"
    for path in (free, used, original):
        verify_hash(path)

    reference = original.read_bytes()
    check(len(reference) == 32768, "Wrong Amiga readback length")
    check(reference == hashlib.shake_256(b"Dolly Native SFS old subtree").digest(len(reference)),
          "Amiga readback does not match the seeded input")
    output = Path(tempfile.mkdtemp(prefix="sfs-qualification-", dir=args.output_parent))
    print(f"Test output directory: {output}")

    native = output / "native-no-leaf.hdf"
    candidate = bytearray(free.read_bytes())
    # Remove the deliberately inserted leaf to recover the exact preexisting
    # native snapshot with zeroed roots; do not alter any input fixture.
    offset = (512 + 33) * 512
    check(candidate[offset:offset+4] == b"BNDC", "Wrong detached leaf location")
    candidate[offset:offset+512] = bytes(512)
    native.write_bytes(candidate)
    verify_hash(native)
    for i in range(8):
        ref = f"Ref{i:02}.bin"
        good, result = export(command, free, "free", output, ref)
        check(good.returncode == 0 and "Exported UNVERIFIED" in good.stdout, good.stdout + good.stderr)
        check(result.read_bytes() == reference, f"{ref}: byte mismatch against Amiga readback")
        for blocked, tag in [(used, "allocated"), (native, "missing-chain")]:
            refused, result = export(command, blocked, tag, output, ref)
            check(
                refused.returncode == 5 and "No export:" in refused.stderr and not result.exists(),
                refused.stdout + refused.stderr,
            )
        print(f"{ref}: 32768 matching bytes; reallocated and missing-chain copies refused")
    for path in (free, used, native, original):
        verify_hash(path)
    print("PASS: 262144 matching bytes, 16 refusals, all source hashes unchanged.")


if __name__ == "__main__":
    main()
