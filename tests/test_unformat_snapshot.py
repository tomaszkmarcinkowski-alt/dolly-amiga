"""Metadata-only OFS/FFS snapshot replay through the public host CLI."""
import pathlib
import struct
import subprocess
import sys
import tempfile

SECTOR = 512
ROOT, MAP, DIR, FILE, PAYLOAD = range(64, 69)
SIGNATURE = b'Dolly snapshot embedded-payload sentinel: never serialize me'


def fixture(variant, quick):
    sectors = [bytearray(SECTOR) for _ in range(128)]

    def put(block, index, value):
        struct.pack_into('>I', sectors[block], index * 4, value)

    def set_words(block, values):
        for index, value in values.items():
            put(block, index, value)

    def checksum(block, index):
        put(block, index, 0)
        put(block, index, (-sum(struct.unpack('>128I', sectors[block]))) & 0xFFFFFFFF)

    # Amiga directory hash for one character is (13 + uppercase) mod 72.
    d_name, d_upper = (0xe9, 0xc9) if variant >= 2 else (ord('d'), ord('D'))
    d_bucket = (13 + d_upper) % 72
    f_bucket = (13 + ord('F')) % 72
    set_words(0, {0: 0x444F5300 + variant, 2: ROOT})
    set_words(ROOT, {0: 2, 3: 72, 6 + d_bucket: 0 if quick else DIR,
                     78: 0xFFFFFFFF, 79: MAP, 127: 1})
    checksum(ROOT, 5)
    allocated = set(range(ROOT, MAP + 1 if quick else PAYLOAD + 1))
    for block in range(2, 128):
        if block not in allocated:
            i, bit = divmod(block - 2, 32)
            old, = struct.unpack_from('>I', sectors[MAP], (i + 1) * 4)
            put(MAP, i + 1, old | (1 << bit))
    checksum(MAP, 0)
    set_words(DIR, {0: 2, 1: DIR, 6 + f_bucket: FILE, 125: ROOT, 127: 2})
    sectors[DIR][432:434] = bytes((1, d_name))
    checksum(DIR, 5)
    set_words(FILE, {0: 2, 1: FILE, 2: 1, 4: PAYLOAD, 77: PAYLOAD, 81: len(SIGNATURE),
                     125: DIR, 127: 0xFFFFFFFD})
    sectors[FILE][432:434] = b'\x01f'
    checksum(FILE, 5)
    if variant % 2 == 0:
        set_words(PAYLOAD, {0: 8, 1: FILE, 2: 1, 3: len(SIGNATURE)})
        sectors[PAYLOAD][24:24 + len(SIGNATURE)] = SIGNATURE
        checksum(PAYLOAD, 5)
    else:
        sectors[PAYLOAD][:len(SIGNATURE)] = SIGNATURE
    return b''.join(sectors)


def run(success, *args):
    result = subprocess.run([sys.argv[1], *map(str, args)], capture_output=True, text=True)
    assert (result.returncode == 0) == success, (args, result.stderr, result.stdout)
    return result.stdout


with tempfile.TemporaryDirectory() as temporary:
    directory = pathlib.Path(temporary)
    for variant in range(4):
        template = lambda slug: directory / f'dos{variant}-{slug}'
        old, quick, snap, restored = (template(x) for x in ('old', 'quick', 'snap', 'restored'))
        original, formatted = fixture(variant, False), fixture(variant, True)
        old.write_bytes(original)
        quick.write_bytes(formatted)
        run(True, 'backup-unformat', old, snap)
        saved = snap.read_bytes()
        assert saved.startswith(b'DUMB') and len(saved) < 2048 and SIGNATURE not in saved
        run(False, 'backup-unformat', old, snap)
        assert snap.read_bytes() == saved
        assert 'Preview only' in run(True, 'unformat-from-snapshot', quick, snap)
        assert not restored.exists()
        run(True, 'unformat-from-snapshot', quick, snap, restored)
        assert restored.read_bytes() == original and quick.read_bytes() == formatted
        if len(sys.argv) > 2:
            changed_free = bytearray(original)
            changed_free[-1] ^= 1
            changed = template('changed-free')
            changed.write_bytes(changed_free)
            subprocess.run([sys.argv[2], str(restored), str(changed)], check=True)
        run(False, 'unformat-from-snapshot', quick, snap, restored)
        assert restored.read_bytes() == original
        # Reject a nonempty volume or new bytes in a formerly owned extent.
        refuses = template('refused')
        run(False, 'unformat-from-snapshot', old, snap, refuses)
        damaged = bytearray(formatted)
        damaged[PAYLOAD * SECTOR + (24 if variant % 2 == 0 else 0)] ^= 1
        if variant % 2 == 0:
            # Keep OFS metadata/checksum valid so the digest is what refuses.
            start = PAYLOAD * SECTOR
            struct.pack_into('>I', damaged, start + 20, 0)
            total = sum(struct.unpack_from('>128I', damaged, start))
            struct.pack_into('>I', damaged, start + 20, (-total) & 0xFFFFFFFF)
        quick.write_bytes(damaged)
        run(False, 'unformat-from-snapshot', quick, snap, refuses)
        assert not refuses.exists() and quick.read_bytes() == damaged
        different_boot = bytearray(formatted)
        different_boot[512 + 17] ^= 1
        quick.write_bytes(different_boot)
        run(False, 'unformat-from-snapshot', quick, snap, refuses)
        quick.write_bytes(formatted)
        for tampered in (saved[:-1], saved[:64] + b'x' + saved[65:]):
            snap.write_bytes(tampered)
            run(False, 'unformat-from-snapshot', quick, snap, refuses)
        assert not refuses.exists() and old.read_bytes() == original
