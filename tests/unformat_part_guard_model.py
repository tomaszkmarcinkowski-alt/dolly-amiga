"""Host-only model for an authenticated PART guard. No real-device adapter."""
from dataclasses import dataclass
from hashlib import sha256
from struct import pack, unpack_from

from prepare_unformat_abrt_mount import (
    BOOTABLE, BS, END, NO_MOUNT, TYPES, checksum, get, put, repair_checksum,
)


class Refuse(Exception):
    """State or authority does not permit the requested transition."""


def need(ok, reason):
    if not ok:
        raise Refuse(reason)


def digest(data):
    return sha256(data).digest()


def part_at(data):
    # This first model intentionally admits only a validated single-partition
    # whole-disk RDB at LBA 0 with 512-byte physical sectors.
    need(len(data) >= 16 * BS and len(data) % BS == 0, "Disk capacity")
    need(data[:4] == b"RDSK" and get(data, 16) == BS
         and 39 <= get(data, 4) <= BS // 4 and checksum(data, 0, 39) == 0, "RDB")
    part = get(data, 28) * BS
    need(BS <= part <= len(data) - BS and data[part:part + 4] == b"PART"
         and get(data, part + 16) == END, "Single PART")
    env = unpack_from(">17I", data, part + 128)
    need(16 <= env[0] <= 94 and 33 + env[0] <= get(data, part + 4) <= BS // 4
         and checksum(data, part, 33 + env[0]) == 0, "PART checksum")
    need(env[1] == BS // 4 and env[3] and env[5] and env[9] <= env[10]
         and bytes(data[part + 192:part + 196]) in TYPES, "PART layout")
    cylinder = env[3] * env[5] * BS
    start, stop = env[9] * cylinder, (env[10] + 1) * cylinder
    need(part + BS <= start < stop <= len(data), "PART extent")
    return part, start, stop, 33 + env[0]


def guarded_part(original, summed):
    guarded = bytearray(original)
    put(guarded, 20, (get(guarded, 20) | NO_MOUNT) & ~BOOTABLE)
    guarded[192:196] = b"ABRT"
    repair_checksum(guarded, 0, summed)
    return bytes(guarded)


@dataclass(frozen=True)
class Plan:
    media_id: bytes
    capacity: int
    part: int
    original: bytes
    guarded: bytes
    initial_hash: bytes
    final_hash: bytes
    patches: tuple

    def packet(self):
        # The approval callback receives the exact canonical bytes; callers
        # must not authenticate an untrusted hash saved alongside the packet.
        return (b'DUG1' + self.media_id + pack('>QQI', self.capacity, self.part,
                                              len(self.patches)) +
                self.original + self.guarded + self.initial_hash + self.final_hash +
                b''.join(pack('>Q', at) + old + new for at, old, new in self.patches))


def prepare(initial, final, media_id, approved_order):
    """Read-only; exact vetted plan, not a way to infer repair offsets."""
    initial, final, media_id = bytes(initial), bytes(final), bytes(media_id)
    need(len(media_id) == 32 and any(media_id), "Stable medium identity")
    part, start, stop, summed = part_at(initial)
    need(len(initial) == len(final) and part_at(final) == (part, start, stop, summed),
         "Stable extent")
    order = tuple(approved_order)
    need(0 < len(order) <= 64 and len(set(order)) == len(order)
         and all(start <= at < stop and at % BS == 0 for at in order), "Patch scope")
    # Prove no change outside the explicitly approved sector list.
    normalized = bytearray(final)
    patches = []
    for at in order:
        old, new = initial[at:at + BS], final[at:at + BS]
        need(old != new, "No-op patch")
        normalized[at:at + BS] = old
        patches.append((at, old, new))
    need(normalized == initial, "Unrelated change")
    original = initial[part:part + BS]
    return Plan(media_id, len(initial), part, original, guarded_part(original, summed),
                digest(initial), digest(final), tuple(patches))


def validate_packet_shape(plan):
    need(type(plan.capacity) is int and 16 * BS <= plan.capacity < 1 << 64
         and plan.capacity % BS == 0 and type(plan.part) is int
         and BS <= plan.part <= plan.capacity - BS and plan.part % BS == 0,
         "Invalid packet geometry")
    for data, size in ((plan.media_id, 32), (plan.original, BS), (plan.guarded, BS),
                       (plan.initial_hash, 32), (plan.final_hash, 32)):
        need(type(data) is bytes and len(data) == size, "Invalid packet field")
    need(any(plan.media_id) and type(plan.patches) is tuple
         and 0 < len(plan.patches) <= 64, "Invalid patch list")
    seen = set()
    for item in plan.patches:
        need(type(item) is tuple and len(item) == 3, "Invalid patch record")
        at, old, new = item
        need(type(at) is int and BS <= at <= plan.capacity - BS
             and at % BS == 0 and at != plan.part and at not in seen,
             "Invalid patch offset")
        need(type(old) is bytes and type(new) is bytes
             and len(old) == len(new) == BS and old != new, "Invalid patch bytes")
        seen.add(at)



def inspect(device, plan):
    """Verify a coherent prefix in a view overlaying the approved original PART."""
    need(device.held(plan.media_id, plan.capacity), "Exclusive access lost")
    data = bytearray(device.snapshot())
    need(len(data) == plan.capacity and device.held(plan.media_id, plan.capacity),
         "Capacity/lock changed")
    current = bytes(data[plan.part:plan.part + BS])
    need(current in (plan.original, plan.guarded), "Unknown or torn PART")
    data[plan.part:plan.part + BS] = plan.original
    part, start, stop, summed = part_at(data)
    need(part == plan.part and plan.guarded == guarded_part(plan.original, summed),
         "PART relocated or guard does not match the approved descriptor")
    prefix = 0
    saw_old = False
    for at, old, new in plan.patches:
        need(start <= at < stop and at % BS == 0, "Patch scope")
        actual = bytes(data[at:at + BS])
        if actual == old:
            saw_old = True
        else:
            need(actual == new and not saw_old, "Unknown or out-of-order sector")
            prefix += 1
        data[at:at + BS] = old
    need(digest(data) == plan.initial_hash, "Changed unrelated sector")
    for at, _, new in plan.patches:
        data[at:at + BS] = new
    need(digest(data) == plan.final_hash, "Invalid projected terminal state")
    return current == plan.guarded, prefix


def run(device, store, plan, mode, audit):
    """An ordered, mock sector transaction. Never mounts or opens a device.

    Store owns the exact approval and independent durable receipt. The
    device contract requires an already-held, enforceable lock. Audit sees
    the logical terminal disk, not a newly mounted volume.
    """
    need(mode in ('apply', 'resume', 'undo'), "Mode")
    validate_packet_shape(plan)
    packet = plan.packet()
    if mode != 'apply':
        need(store.authenticate(packet), "No trusted transaction receipt")
    guarded, prefix = inspect(device, plan)
    goal = 0 if mode == 'undo' else len(plan.patches)

    def verify(g, n):
        if not device.held(plan.media_id, plan.capacity):
            raise Refuse("Exclusive access lost")
        logical = bytearray(device.snapshot())
        logical[plan.part:plan.part + BS] = plan.original
        expected = plan.initial_hash if mode == 'undo' else plan.final_hash
        need(n == goal and digest(logical) == expected
             and audit(bytes(logical), mode) and inspect(device, plan) == (g, n),
             "Terminal audit failed")

    def write(at, before, after, guard_required):
        need(device.held(plan.media_id, plan.capacity), "Exclusive access lost")
        need(device.read(plan.part) == (plan.guarded if guard_required else plan.original)
             and device.read(at) == before
             and device.held(plan.media_id, plan.capacity), "Write precondition changed")
        device.write(at, after)
        need(device.held(plan.media_id, plan.capacity), "Exclusive access lost")
        device.flush()
        need(device.held(plan.media_id, plan.capacity) and device.read(at) == after,
             "Sector readback failed")

    if mode == 'apply':
        need(not guarded and prefix == 0, "Use the existing recovery receipt")
        need(store.persist_approved(packet) and store.authenticate(packet),
             "Approval not durably recorded")
        need(inspect(device, plan) == (False, 0), "State changed during persistence")
    elif not guarded:
        # A prior final PART write may have persisted even when the caller
        # saw a failure. Do not write anything until an exact state is proved.
        if prefix == goal:
            verify(False, prefix)
            return
        raise Refuse("Unexpected unguarded state; reapprove Apply if still at the original")

    if not guarded:
        write(plan.part, plan.original, plan.guarded, False)
        need(inspect(device, plan) == (True, 0), "Guard not durable")
    indices = range(prefix - 1, -1, -1) if mode == 'undo' else range(prefix, goal)
    for index in indices:
        at, old, new = plan.patches[index]
        write(at, new if mode == 'undo' else old, old if mode == 'undo' else new, True)
    verify(True, goal)
    write(plan.part, plan.guarded, plan.original, True)
    need(inspect(device, plan) == (False, goal), "Final verification failed")
