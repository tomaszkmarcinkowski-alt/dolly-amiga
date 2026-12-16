#!/usr/bin/env python3
"""Compare disposable Clone & Resize QA artifacts without writing to images."""

import argparse
import hashlib
import pathlib


def compare(actual, expected, length, label):
    digest = hashlib.sha256()
    remaining = length
    while remaining:
        size = min(remaining, 1024 * 1024)
        after = actual.read(size)
        before = expected.read(size)
        if len(after) != size or len(before) != size:
            raise ValueError(f"{label}: short read at byte {length - remaining}")
        if after != before:
            first = next(i for i, (a, b) in enumerate(zip(after, before)) if a != b)
            raise ValueError(f"{label}: difference at region byte {length - remaining + first}")
        digest.update(after)
        remaining -= size
    print(f"{label}: {length} identical bytes (SHA-256 {digest.hexdigest()})")


def verify(args):
    with (
        args.source_before.open("rb") as source_before,
        args.source_after.open("rb") as source_after,
        args.target_before.open("rb") as target_before,
        args.target_after.open("rb") as target_after,
    ):
        source_size = source_before.seek(0, 2)
        target_size = target_before.seek(0, 2)
        if source_size != source_after.seek(0, 2) or target_size != target_after.seek(0, 2):
            raise ValueError("whole image length changed")
        for f in (source_before, source_after, target_before, target_after):
            f.seek(0)
        compare(source_after, source_before, source_size, "Whole source")

        if args.volume is None:
            compare(target_after, target_before, target_size, "Whole target after Cancel")
            return

        start = args.start_lba * args.sector_bytes
        if start >= target_size:
            raise ValueError("partition start outside target")
        with args.volume.open("rb") as volume:
            length = volume.seek(0, 2)
            volume.seek(0)
            if not length or length % args.sector_bytes or length > target_size - start:
                raise ValueError("partition oracle must be nonempty, sector-aligned and inside target")
            compare(target_after, target_before, start, "Before partition (includes partition map)")
            compare(target_after, volume, length, "Written partition versus oracle")
            target_before.seek(start + length)
            compare(target_after, target_before, target_size - start - length, "After partition")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source_before", "source_after", "target_before", "target_after"):
        parser.add_argument(name, type=pathlib.Path)
    parser.add_argument("--volume", type=pathlib.Path, help="exact partition oracle; omit for Cancel")
    parser.add_argument("--start-lba", type=int, help="target partition start (required with --volume)")
    parser.add_argument("--sector-bytes", type=int, default=512)
    args = parser.parse_args()
    if args.sector_bytes <= 0 or (
        args.volume is not None and (args.start_lba is None or args.start_lba < 0)
    ) or (args.volume is None and args.start_lba is not None):
        parser.error("use positive sector size and supply --start-lba only with --volume")
    try:
        verify(args)
    except (OSError, ValueError) as error:
        parser.exit(1, f"FAIL: {error}\n")


if __name__ == "__main__":
    main()
