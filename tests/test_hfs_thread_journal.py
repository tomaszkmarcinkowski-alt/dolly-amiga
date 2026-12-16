"""Oracle from Dolly's prior native HFTX v1 runner and synthetic volumes.

The original fixture pair uses a 1,600-sector generated Classic HFS volume,
missing a flagged file thread or a non-root directory thread. It contains
no user media. The native v1 codec generated both reference journals.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    with zipfile.ZipFile(Path(__file__).with_name("hfs_thread_journal_v1_oracle.zip")) as z:
        for fixture in ("Directory", "File"):
            names = [fixture + suffix for suffix in ("Missing.hfv", "Expected.hfv", "Restore.iff")]
            for name in names:
                (tmp / name).write_bytes(z.read(name))
            subprocess.run([sys.argv[1], *(str(tmp / name) for name in names)], check=True)
