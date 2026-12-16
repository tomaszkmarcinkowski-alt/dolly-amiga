"""Check the exact DOS/1 stock WinUAE Stop/Resume fixture trace."""
import sys
from pathlib import Path


def check_trace(path, expected, boundary, terminal_readback_only=False):
    data = path.read_text(encoding="ascii").splitlines()
    writes = [(i, s) for i, s in enumerate(data) if s.startswith("ORDER W ")]
    if [s.removeprefix("ORDER W ") for _, s in writes] != expected:
        raise ValueError(f"{path}: unexpected writes: {writes}")
    for i, write in writes:
        readback = "ORDER R " + write[8:]
        # Keep older captured logs reproducible; new terminal writes have
        # only the explicit readback, not a transaction-level barrier.
        if terminal_readback_only and i == writes[-1][0] and data[i + 1:i + 2] == [readback]:
            continue
        if data[i + 1:i + 3] != ["ORDER F 1", readback]:
            raise ValueError(f"{path}: write not followed by driver flush and readback: {write}")
    if not any(s.startswith(boundary) for s in data):
        raise ValueError(f"{path}: transaction did not finish")
    return data, writes


def check_mounted(root):
    boot = root / "Boot"
    data, writes = check_trace(boot / "Mounted-Stop.log",
                               ["512 41425254", "576 00000002", "579 00000002"],
                               "STOCK EBATCH: offline=1 closed=1 writes=3 submitted=1")
    if not (data.index("INHIBIT initial 1: CURRENT:") <
            data.index("INHIBIT acquired=1 hidden=1 error=0") < writes[0][0] and
            writes[-1][0] < data.index("INHIBIT released=1") <
            data.index("INHIBIT publication=0")):
        raise ValueError("unexpected Inhibit/Stop order")
    before = (root / "Source/quick.hdf").read_bytes()
    after = (root / "Scratch/transaction.hdf").read_bytes()
    changed = [i // 512 for i in range(0, len(before), 512)
               if before[i:i + 512] != after[i:i + 512]]
    if changed != [512, 576, 579] or after != (root / "ExpectedStopped.hdf").read_bytes():
        raise ValueError("unexpected stopped HDF")
    if (root / "Export/resume.iff").read_bytes() != (root / "Approval/approved.iff").read_bytes():
        raise ValueError("unexpected restore file")
    sibling = (boot / "Mounted-SiblingBefore.txt").read_bytes()
    if not sibling or sibling != (boot / "Mounted-SiblingAfter.txt").read_bytes() \
            or sibling != (boot / "Cold-Sibling.txt").read_bytes():
        raise ValueError("sibling listing differs")
    cold = (boot / "Cold-Info.txt").read_text(encoding="ascii")
    if "1         Invalid/unknown" not in cold or "Sibling [Mounted]" not in cold \
            or "CURRENT [Mounted]" in cold:
        raise ValueError("unexpected cold mount state")
    print("DOS/1 stock WinUAE mounted Stop and cold ABRT: PASS")


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--mounted":
        check_mounted(Path(sys.argv[2]))
        return
    directory = Path(sys.argv[1])
    check_trace(directory / "Stop.log",
                ["512 41425254", "576 00000002", "579 00000002"],
                "STOCK EBATCH: offline=1 closed=1 writes=3 submitted=1")
    data, writes = check_trace(directory / "Resume.log",
                               ["577 c000000b", "576 00000002", "512 444f5301"],
                               "STOCK ERESUME: offline=1 closed=1 writes=3 submitted=0",
                               terminal_readback_only=True)
    for start, end in zip(writes, writes[1:]):
        if "ORDER R 512 41425254" not in data[start[0] + 1:end[0]]:
            raise ValueError("ABRT not observed between Resume writes")
    print("DOS/1 stock WinUAE Stop and Resume order: PASS")


if __name__ == "__main__":
    main()
