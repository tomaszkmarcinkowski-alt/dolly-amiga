"""Check the exact DOS/1 stock WinUAE Stop/Resume fixture trace."""
import sys
from pathlib import Path


def check_trace(path, expected, boundary):
    data = path.read_text(encoding="ascii").splitlines()
    writes = [(i, s) for i, s in enumerate(data) if s.startswith("ORDER W ")]
    if [s.removeprefix("ORDER W ") for _, s in writes] != expected:
        raise ValueError(f"{path}: unexpected writes: {writes}")
    for i, write in writes:
        if data[i + 1:i + 3] != ["ORDER F 1", "ORDER R " + write[8:]]:
            raise ValueError(f"{path}: write not followed by driver flush and readback: {write}")
    if not any(s.startswith(boundary) for s in data):
        raise ValueError(f"{path}: transaction did not finish")
    return data, writes


def main():
    directory = Path(sys.argv[1])
    check_trace(directory / "Stop.log",
                ["512 41425254", "576 00000002", "579 00000002"],
                "STOCK EBATCH: offline=1 closed=1 writes=3 submitted=1")
    data, writes = check_trace(directory / "Resume.log",
                               ["577 c000000b", "576 00000002", "512 444f5301"],
                               "STOCK ERESUME: offline=1 closed=1 writes=3 submitted=0")
    for start, end in zip(writes, writes[1:]):
        if "ORDER R 512 41425254" not in data[start[0] + 1:end[0]]:
            raise ValueError("ABRT not observed between Resume writes")
    print("DOS/1 stock WinUAE Stop and Resume order: PASS")


if __name__ == "__main__":
    main()
