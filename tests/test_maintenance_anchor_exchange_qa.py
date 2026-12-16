"""Cross-process test of the actual QA mailbox; no device access."""
import hmac
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import maintenance_anchor_exchange_qa as x
import maintenance_anchor_qa as qa


def wait_file(path):
    until=time.monotonic()+10
    while not path.exists():
        if time.monotonic()>=until:
            raise TimeoutError(path.name)
        time.sleep(.025)


def request(secret, seq, operation):
    p=x.REQUEST+secret[:32]+seq.to_bytes(4,"big")+bytes((operation,0,0,0))
    return p+hmac.digest(secret[32:],p,"sha256")


def write_file(path,data):
    staging=path.with_suffix(".tmp")
    staging.write_bytes(data)
    staging.rename(path)


def exercise(root, db, label, operations, previous=None, deny=-1):
    m=root/label
    m.mkdir()
    x.prepare(m)
    material=(m/"session.bin").read_bytes()
    log=root/(label+".log")
    worker=subprocess.Popen([sys.executable,"-B",x.__file__,"serve",
                             str(db),str(m),str(log),str(deny),"15"])
    try:
        wait_file(log.with_suffix(".ready"))
        for seq,(operation,code) in enumerate(operations,1):
            sent=previous if previous is not None else request(material,seq,operation)
            write_file(m/f"req-{seq:03}.bin",sent)
            ans=m/f"res-{seq:03}.bin"
            if previous is not None:
                assert worker.wait(timeout=10)==0
                assert not ans.exists()
                assert "malformed" in log.read_text(encoding="ascii")
                break
            wait_file(ans)
            packet=ans.read_bytes()
            assert packet[:48]==x.RESPONSE+sent[8:45]+bytes((code,0,0))
            assert hmac.compare_digest(packet[48:],hmac.digest(material[32:],packet[:48],"sha256"))
    finally:
        if worker.poll() is None:
            worker.terminate()
            worker.wait(timeout=5)
    return request(material,1,1)


with tempfile.TemporaryDirectory(prefix="dolly-exec-exchange-qa-") as tmp:
    root=Path(tmp)
    db=root/"authority.sqlite"
    x.provision(db)
    old=exercise(root,db,"first",[(0,1),(1,2),(0,2)])
    exercise(root,db,"replay",[(1,0)],previous=old)
    exercise(root,db,"deny-clear",[(0,2),(2,0),(0,2)],deny=2)
    exercise(root,db,"finish",[(0,2),(2,1),(0,1)])
    with qa.open_existing(db) as h:
        assert qa.read_anchor(h,x.DOMAIN)==(3,x.tag(3,b"empty"))
    h.close()
