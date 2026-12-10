"""Run host reference-assisted Unformat on prior WinUAE SFS snapshots."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


CASES = {
    "sfs0": ("05717542743a8f3b1d760f4f27a5a0a6ef1df97d15bcf860bd03b65b1ab148d5",
             "c95ae68bf828d6a94a9b334beac4d6641b5aed097abc59bc0eb6af78acb45483",
             "49f481ad80e0988d9fa69ef5e3cb6f10bef9152bd34af4f66af61cbb2d1dbe12"),
    "sfs2": ("5a77859aeaf9ddc0f483c26737e0d46c266c62ef8255c819fb1cc309c3cb631a",
             "0bd8eb8a150093b7371805a76fe366345c3cde1338bda044670cd7fe4b23485f",
             "2a057c3fe0922779561f18075e3287ce8cc855c1c59d9c7ae1a4311d479abcfd"),
}
NAMES = ("01-native-before.hdf", "02-native-quick.hdf", "03-native-after-write.hdf")
DIFFS = [512, 514, 515, 516, 518, 519, 520, 546, 16383]


def run(exe, args, success=True):
    p = subprocess.run([exe, *args], capture_output=True, text=True, timeout=60)
    if bool(p.returncode == 0) != success:
        raise AssertionError((p.args, p.returncode, p.stdout, p.stderr))
    return p.stdout


def restore(exe, current, previous, dest, success=True):
    return run(exe, ("--restore-from-trusted-reference", current, previous, dest),
               success)


def variant(exe, src, tag, scratch):
    files = [src / tag / n for n in NAMES]
    old, quick, reused = [p.read_bytes() for p in files]
    assert (digest(old), digest(quick), digest(reused)) == CASES[tag]
    assert [i // 512 for i in range(0, len(old), 512)
            if old[i:i + 512] != quick[i:i + 512]] == DIFFS
    before, formatted, after = files
    out = scratch / "Recovered.hdf"
    projection = run(exe, ("--verify-projection", formatted))
    assert "partial projection passed Disk Vet: 8 files. No writes." in projection
    assert sorted(line.strip() for line in projection.splitlines()
                  if line.startswith("  ")) == [
        f"OldTree/Ref{i:02}.bin (32768 bytes)" for i in range(8)]
    assert "Later writes may overwrite recoverable data." in projection
    assert formatted.read_bytes() == quick
    run(exe, ("--verify-projection", before), success=False)
    run(exe, ("--verify-projection", after), success=False)
    report = run(exe, ("--survey", formatted))
    assert "2 detached TRST fragments at relative block 3780; 9 framed operations." in report
    assert [int(line.split()[1].rstrip(":")) for line in report.splitlines()
            if line.startswith("  Block ")] == [2, 3, 4, 6, 7, 8, 9, 10, 34]
    assert report.count("metadata check failed") == 7
    assert [int(line.split()[1].rstrip(":")) for line in report.splitlines()
            if "identical to surviving metadata" in line] == [9, 10]
    # The independent pre-format image is a QA oracle only: the two
    # zero-based records match entire blocks that survived Quick Format.
    for block in (9, 10):
        at = (512 + block) * 512
        assert quick[at:at+512] == old[at:at+512]
    assert "Corroborated historical first extents: 8." in report
    links = [line.split() for line in report.splitlines() if line.startswith("  Object ")]
    assert [(int(x[1]), int(x[4].rstrip(":")), int(x[7]), int(x[9])) for x in links] == [
        (i, 10, 3268 + (i - 6)*64, 64) for i in range(6, 14)]
    assert report.count("explicit terminal link") == (4 if tag == "sfs0" else 0)
    listed = [line.split()[-1].rstrip(".") for line in report.splitlines()
              if "Current payload SHA-256:" in line]
    assert listed == [digest(old[(512+3268+i*64)*512:(512+3268+(i+1)*64)*512])
                      for i in range(8)]
    assert "Historical evidence only" in report
    run(exe, ("--survey", before), success=False)
    run(exe, ("--survey", after), success=False)
    assert "9 rooted metadata sectors" in run(exe, ("--probe", formatted, before))
    assert "Verified new HDF" in restore(exe, formatted, before, out)
    assert out.read_bytes() == old
    # Refusals must leave no output and no scratch file.
    absent = scratch / "refused.hdf"
    restore(exe, after, before, absent, success=False)
    restore(exe, formatted, formatted, absent, success=False)
    restore(exe, formatted, src / ("sfs2" if tag == "sfs0" else "sfs0") / NAMES[0],
            absent, success=False)
    assert not absent.exists()
    # Existing paths, including alias and dangling symlink, must not be overwritten.
    restore(exe, formatted, before, out, success=False)
    assert out.read_bytes() == old
    link = scratch / "alias.hdf"
    link.hardlink_to(out)
    restore(exe, formatted, before, link, success=False)
    assert link.read_bytes() == old
    dangling = scratch / "dangling.hdf"
    dangling.symlink_to(scratch / "nonexistent.hdf")
    restore(exe, formatted, before, dangling, success=False)
    assert dangling.is_symlink() and not dangling.exists()

    altered = scratch / "mutation.hdf"
    for sector in (300, 2100, 16382):
        mutated = bytearray(quick)
        mutated[sector * 512 + 17] ^= 0x80
        altered.write_bytes(mutated)
        restore(exe, altered, before, absent, success=False)
        assert not absent.exists() and altered.read_bytes() == mutated
    # Change clean TROK to a checksum-valid transaction-in-progress marker.
    tx = bytearray(quick)
    at = 517 * 512
    tx[at:at+4] = b"TRFA"
    struct.pack_into(">I", tx, at + 4, 0)
    bias = 1 if tag == "sfs0" else 2
    struct.pack_into(">I", tx, at + 4, (-bias - sum(struct.unpack_from(">128I", tx, at)))
                     & 0xFFFFFFFF)
    altered.write_bytes(tx)
    restore(exe, altered, before, absent, success=False)
    assert not absent.exists() and altered.read_bytes() == tx
    run(exe, ("--survey", altered), success=False)  # Pending TRFA.
    # Mutations may retain valid block checksums yet not form one stream.
    first, second = (512 + 3780) * 512, (512 + 3781) * 512

    def seal(image, sector):
        struct.pack_into(">I", image, sector + 4, 0)
        struct.pack_into(">I", image, sector + 4,
                         (-bias - sum(struct.unpack_from(">128I", image, sector))) & 0xFFFFFFFF)

    cases = (
        (second, 12, ">I", 3780),     # Cycle.
        (first, 12, ">I", 3782),      # Missing next block.
        (first, 16, ">H", 0xFFFF),    # Encoded record overruns stream.
        (first, 18, ">I", 15872),     # Target outside partition.
        (first, 22, ">B", 2),         # Unsupported delete operation.
        (first, 40, ">I", 2),         # Duplicate target (second record).
        (second, 511, ">B", 1),      # Garbage after the zero terminator.
    )
    for sector, offset, fmt, value in cases:
        damaged = bytearray(quick)
        struct.pack_into(fmt, damaged, sector + offset, value)
        seal(damaged, sector)
        altered.write_bytes(damaged)
        run(exe, ("--survey", altered), success=False)
        assert altered.read_bytes() == damaged
    # Keep a valid journal fragment and correct record framing, but
    # damage a run and then a literal in the independent HTAB record.
    # This is the first run byte of the operation for relative block 9.
    htab_run = first + 16 + 404 + (18 if tag == "sfs2" else 0) + 7
    assert quick[htab_run] == 0xC3 and quick[htab_run+1:htab_run+5] == b"HTAB"
    for offset, what in ((0, "unsupported encoding"), (1, "metadata check failed")):
        damaged = bytearray(quick)
        damaged[htab_run+offset] ^= 0x80 if offset == 0 else 0x01
        seal(damaged, first)
        altered.write_bytes(damaged)
        result = run(exe, ("--survey", altered))
        assert any(line.startswith("  Block 9:") and what in line for line in result.splitlines())
        assert any(line.startswith("  Block 10:") and "identical to surviving metadata" in line
                   for line in result.splitlines())
        assert "Corroborated historical first extents: 0." in result
        assert altered.read_bytes() == damaged

    def change_journal_literal(block, decoded_offset, value):
        # Translate a known literal byte into its offset in the two
        # on-disk fragments. Reseal TRST to isolate the semantic conflict.
        stream = quick[first+16:first+512] + quick[second+16:second+512]
        record = 0
        while record < len(stream):
            n, dest = struct.unpack_from(">HI", stream, record)
            if not n:
                break
            if dest == block:
                i, written = record+7, 0
                while i < record+7+n:
                    control = stream[i]
                    i += 1
                    span = 4*((control & 63)+1)
                    if control >= 192:
                        if written <= decoded_offset < written+span:
                            pos = i + decoded_offset - written
                            page = first if pos < 496 else second
                            damaged = bytearray(quick)
                            damaged[page+16+pos%496] = value
                            seal(damaged, page)
                            altered.write_bytes(damaged)
                            rc = run(exe, ("--survey", altered))
                            assert altered.read_bytes() == damaged
                            return rc
                        i += span
                    written += span
            record += 7 + (n | 1)
        raise AssertionError((block, decoded_offset))

    report_owner = change_journal_literal(7, 20+10*(6-1)+3, 11)
    assert "Corroborated historical first extents: 7." in report_owner
    assert "  Object 6 " not in report_owner and "  Object 7 " in report_owner
    run(exe, ("--verify-projection", altered), success=False)
    extent_stride = 14 if tag == "sfs0" else 16
    report_duplicate = change_journal_literal(6, 16+extent_stride*2+8+3, 7)
    assert "Corroborated historical first extents: 6." in report_duplicate
    assert "  Object 6 " not in report_duplicate and "  Object 7 " not in report_duplicate
    run(exe, ("--verify-projection", altered), success=False)

    # In isolation the changed letter is still a valid name, and the
    # journal fragment is resealed. The independently stored name hash
    # must keep the projection from exposing an unreachable directory.
    parent_char = 163 if tag == "sfs0" else 171
    change_journal_literal(8, parent_char, ord("Z"))
    run(exe, ("--verify-projection", altered), success=False)
    # All eight first ranges lie inside a literal zero run of the
    # historical bitmap. Neither a free bit nor an inherited bit may
    # authorize even the diagnostic reading of that payload range.
    run_offset = (796 if tag == "sfs0" else 806)-496
    at = second+16+run_offset
    assert quick[at] == 0x2e
    for mode in (0x40, 0x80):
        damaged = bytearray(quick)
        damaged[at] |= mode
        seal(damaged, second)
        altered.write_bytes(damaged)
        result = run(exe, ("--survey", altered))
        assert "Corroborated historical first extents: 8." in result
        assert result.count("allocation not corroborated; payload not read") == 8
        assert "Current payload SHA-256" not in result and altered.read_bytes() == damaged
        run(exe, ("--verify-projection", altered), success=False)

    # Metadata corroboration is deliberately not a claim that the
    # current bytes still equal the original file contents.
    damaged = bytearray(quick)
    damaged[(512+3268)*512] ^= 0xFF
    altered.write_bytes(damaged)
    result = run(exe, ("--survey", altered))
    observed = [line.split()[-1].rstrip(".") for line in result.splitlines()
                if "Current payload SHA-256:" in line]
    assert len(observed) == 8 and observed[0] != listed[0] and observed[1:] == listed[1:]
    assert altered.read_bytes() == damaged
    ambiguous = bytearray(quick)
    third = (512 + 3782)*512
    ambiguous[third:third+512] = quick[second:second+512]
    struct.pack_into(">I", ambiguous, third+8, 3782)
    seal(ambiguous, third)
    altered.write_bytes(ambiguous)
    run(exe, ("--survey", altered), success=False)
    assert altered.read_bytes() == ambiguous
    assert not list(scratch.glob("*.dolly-part-*"))
    assert [digest(p.read_bytes()) for p in files] == list(CASES[tag])
    print(f"{tag}: 9 patches, exact new image, both assisted and journal-survey refusals, all sources unchanged")


if __name__ == "__main__":
    exe, source = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix="sfs-assisted-unformat-") as work:
        for t in CASES:
            p = Path(work) / t
            p.mkdir()
            variant(Path(exe).resolve(), Path(source).resolve(), t, p)
