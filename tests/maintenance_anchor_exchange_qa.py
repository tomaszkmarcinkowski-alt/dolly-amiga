"""Private on-disk exchange host, bounded to one serialized QA boot.

The SQLite database and log stay outside the Amiga-visible mailbox.
Provisioning and session creation are explicit harness actions.
"""
from hashlib import sha256
import hmac
from pathlib import Path
import secrets
import sqlite3
import sys
import time

import maintenance_anchor_qa as qa

DOMAIN = b"Dolly-QA-anchor!"
REQUEST = b"DQREQ001"
RESPONSE = b"DQRES001"
VALID_STATES = (b"empty", b"active")
SIZE = 80


def tag(generation, state):
    return sha256(b"Dolly Exec proof v1:272x512:16+128:" + generation.to_bytes(8, "big") + state).digest()


def provision(path):
    if path.exists():
        raise ValueError("will not re-provision")
    db = sqlite3.connect(path)
    try:
        db.execute(qa.SCHEMA)
        db.execute("INSERT INTO anchor VALUES(?,?,?)",
                   (DOMAIN, (1).to_bytes(8, "big"), tag(1, VALID_STATES[0])))
        db.commit()
    finally:
        db.close()


def prepare(mailbox):
    (mailbox / "session.bin").write_bytes(secrets.token_bytes(64))


def response(db, key, nonce, seq, packet, deny=-1):
    if len(packet) != SIZE or packet[:8] != REQUEST or packet[8:40] != nonce:
        return None
    if packet[40:44] != seq.to_bytes(4, "big") or packet[45:48] != bytes(3):
        return None
    if not hmac.compare_digest(packet[48:], hmac.digest(key,packet[:48],"sha256")):
        return None
    state = code = 0
    operation = packet[44]
    try:
        generation, current = qa.read_anchor(db, DOMAIN)
        state = next((i for i,desc in enumerate(VALID_STATES,1)
                      if hmac.compare_digest(current,tag(generation,desc))), 0)
        if state and operation != deny:
            if operation == 0:
                code = state
            elif (state,operation) in ((1,1),(2,2)):
                other = 3 - state
                next_tag = tag(generation+1,VALID_STATES[other-1])
                if qa.advance(db,DOMAIN,(generation,current),(generation+1,next_tag)):
                    code = other
    except (sqlite3.Error, ValueError, OverflowError):
        code = 0
    body = RESPONSE + packet[8:45] + bytes((code,0,0))
    return body+hmac.digest(key,body,"sha256")


def serve(path, mailbox, logpath, deny=-1, seconds=100):
    if path.resolve().is_relative_to(mailbox.resolve()) or logpath.resolve().is_relative_to(mailbox.resolve()):
        raise ValueError("database and audit log must be independent of mailbox")
    material = (mailbox / "session.bin").read_bytes()
    if len(material)!=64:
        raise ValueError("invalid test session")
    nonce,key = material[:32],material[32:]
    seq=1
    end=time.monotonic()+seconds
    ready=logpath.with_suffix(".ready")
    db = qa.open_existing(path)
    try:
        with logpath.open("x", encoding="ascii", buffering=1) as log:
            ready.touch(exist_ok=False)
            while seq<=128 and time.monotonic()<end:
                want = mailbox / f"req-{seq:03}.bin"
                if not want.is_file():
                    time.sleep(.025)
                    continue
                with want.open("rb") as req:
                    packet=req.read(SIZE+1)
                result=response(db,key,nonce,seq,packet,deny)
                if result is None:
                    log.write(f"{seq} malformed\n")
                    break
                out=mailbox/f"res-{seq:03}.bin"
                temp=out.with_suffix(".tmp")
                with temp.open("xb") as staging:
                    staging.write(result)
                if out.exists():
                    raise ValueError("duplicate response")
                temp.rename(out)
                log.write(f"{seq} op={packet[44]} state={result[45]}\n")
                seq+=1
    finally:
        db.close()


if __name__=="__main__":
    action,*args=sys.argv[1:]
    if action=="provision":
        provision(Path(args[0]))
    elif action=="prepare":
        prepare(Path(args[0]))
    elif action=="read":
        with qa.open_existing(Path(args[0])) as db:
            gen,value=qa.read_anchor(db,DOMAIN)
            print(gen,next((s.decode() for s in VALID_STATES if tag(gen,s)==value),"bad"))
    elif action=="serve":
        serve(*map(Path,args[:3]),*map(int,args[3:]))
    else:
        sys.exit(2)
