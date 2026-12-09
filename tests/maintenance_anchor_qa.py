"""Private host fixture for an anchor outside the emulator's image set.

No guest transport, installation, or cryptographic authority is provided.
Only the parent fixture provisions the database. Guest inputs must not be
routed directly here in a deployment.
"""
import sqlite3

SCHEMA = """CREATE TABLE anchor (
    domain BLOB PRIMARY KEY NOT NULL CHECK(length(domain)=16),
    generation BLOB NOT NULL CHECK(length(generation)=8),
    tag BLOB NOT NULL CHECK(length(tag)=32)
) WITHOUT ROWID"""
MAX_GENERATION = (1 << 64) - 1


def open_existing(path):
    # rw (not r or rwc) allows recovery of interrupted SQLite transactions
    # without creating an empty store when the independent authority is absent.
    db = sqlite3.connect(path.resolve(strict=True).as_uri() + "?mode=rw",
                         uri=True, isolation_level=None, timeout=4)
    try:
        if db.execute("PRAGMA journal_mode").fetchone() != ("delete",):
            raise ValueError("unexpected journal mode")
        db.execute("PRAGMA synchronous=EXTRA")
        if db.execute("PRAGMA synchronous").fetchone() != (3,):
            raise ValueError("EXTRA sync unavailable")
    except BaseException:
        db.close()
        raise
    return db


def _check_domain(domain):
    if not isinstance(domain, bytes) or len(domain) != 16 or not any(domain):
        raise ValueError("invalid anchor domain")


def _generation_bytes(generation):
    if type(generation) is not int or not 1 <= generation <= MAX_GENERATION:
        raise ValueError("invalid generation")
    return generation.to_bytes(8, "big")


def _check_tag(tag):
    if not isinstance(tag, bytes) or len(tag) != 32 or not any(tag):
        raise ValueError("invalid anchor tag")


def read_anchor(db, domain):
    _check_domain(domain)
    row = db.execute("SELECT generation,tag FROM anchor WHERE domain=?", (domain,)).fetchone()
    if row is None:
        raise ValueError("missing anchor")
    generation, tag = row
    if not isinstance(generation, bytes) or len(generation) != 8:
        raise ValueError("corrupt generation")
    value = int.from_bytes(generation, "big")
    _generation_bytes(value)
    _check_tag(tag)
    return value, tag


def advance(db, domain, old, new, fault=None):
    """Single exact CAS. Never retry internally or turn missing into empty."""
    _check_domain(domain)
    old_generation, old_tag = old
    new_generation, new_tag = new
    prior, next_gen = _generation_bytes(old_generation), _generation_bytes(new_generation)
    _check_tag(old_tag)
    _check_tag(new_tag)
    if new_generation != old_generation + 1 or old_tag == new_tag:
        raise ValueError("invalid transition")
    db.execute("BEGIN IMMEDIATE")
    try:
        rows = db.execute("""UPDATE anchor SET generation=?,tag=?
                             WHERE domain=? AND generation=? AND tag=?""",
                          (next_gen, new_tag, domain, prior, old_tag)).rowcount
        if rows != 1:
            db.execute("ROLLBACK")
            return False
        if fault is not None:
            fault("before_commit")
        db.execute("COMMIT")
    except BaseException:
        if db.in_transaction:
            db.execute("ROLLBACK")
        raise
    if fault is not None:
        fault("after_commit")
    return True
