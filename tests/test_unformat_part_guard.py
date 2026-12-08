"""Fault injection for the host-only PART guard, never a physical drive test."""
import argparse
from dataclasses import replace
from pathlib import Path
import unittest

from prepare_unformat_abrt_mount import BS, END, put, repair_checksum
from unformat_part_guard_model import Refuse, digest, inspect, prepare, run

IDENTITY = bytes(range(1, 33))
PART = BS
PAYLOAD = (8 * BS, 10 * BS, 14 * BS)
TEST_PAIR = None


class PowerLoss(Exception):
    pass


class Device:
    def __init__(self, data):
        self.data = bytearray(data)
        self.identity = IDENTITY
        self.lock = True
        self.attempts = []
        self.failure = None
        self.flushing = 0

    def snapshot(self):
        return bytes(self.data)

    def held(self, identity, capacity):
        return self.lock and self.identity == identity and len(self.data) == capacity

    def read(self, at):
        return bytes(self.data[at:at + BS])

    def write(self, at, payload):
        self.attempts.append(at)
        event = (len(self.attempts), self.failure)
        if self.failure:
            fail_at, kind = self.failure
            if len(self.attempts) == fail_at:
                if kind == 'before':
                    raise PowerLoss(event)
                if kind == 'torn':
                    # Corrupt the full sector state, including cases where
                    # the prepared change touched only the first few bytes.
                    self.data[at:at + 96] = payload[:96]
                    self.data[at + 250] ^= 0x80
                    raise PowerLoss(event)
                if kind == 'lock':
                    self.lock = False
        self.data[at:at + BS] = payload
        if self.failure == (len(self.attempts), 'after'):
            raise PowerLoss(event)

    def flush(self):
        self.flushing += 1
        if self.failure == (len(self.attempts), 'flush'):
            raise PowerLoss(self.failure)


class Store:
    def __init__(self, plan, ok=True):
        self.approved = digest(plan.packet())
        self.receipt = None
        self.ok = ok

    def persist_approved(self, packet):
        if not self.ok or self.approved != digest(packet):
            return False
        self.receipt = self.approved
        return True

    def authenticate(self, packet):
        return bool(self.ok and self.receipt == digest(packet))


def fixture():
    image = bytearray(BS * 16)
    image[0:4] = b'RDSK'
    for field, val in ((4, 64), (16, BS), (24, END), (28, 1), (32, END)):
        put(image, field, val)
    repair_checksum(image, 0, 39)
    image[PART:PART + 4] = b'PART'
    for field, val in ((4, 64), (16, END), (20, 1), (128, 16), (132, 128),
                       (140, 2), (148, 4), (164, 1), (168, 1)):
        put(image, PART + field, val)
    image[PART + 192:PART + 196] = b'DOS\5'
    repair_checksum(image, PART, 49)
    final = bytearray(image)
    for i, at in enumerate(PAYLOAD):
        image[at:at + BS] = bytes([50+i]) * BS
        final[at:at + BS] = bytes([80+i]) * BS
    return bytes(image), bytes(final), PAYLOAD


class GuardTests(unittest.TestCase):
    def setUp(self):
        self.initial, self.final, self.offsets = fixture()
        self.plan = prepare(self.initial, self.final, IDENTITY, self.offsets)

    def audit(self, image, mode):
        return image == (self.initial if mode == 'undo' else self.final)

    def active(self, count):
        d = Device(self.initial)
        d.data[PART:PART + BS] = self.plan.guarded
        for at, _, after in self.plan.patches[:count]:
            d.data[at:at + BS] = after
        s = Store(self.plan)
        s.persist_approved(self.plan.packet())
        return d, s

    def switchoff(self, device):
        # Cold reopen must reestablish a lock on the same returned identity.
        return Device(device.snapshot())

    def check_recovery(self, device, store, mode):
        cold = self.switchoff(device)
        run(cold, store, self.plan, mode, self.audit)
        self.assertEqual(self.initial if mode == 'undo' else self.final, cold.snapshot())
        self.assertEqual(cold.flushing, len(cold.attempts))

    def test_orders_and_audit(self):
        self.assertNotEqual(self.plan.original, self.plan.guarded)
        for action in ('apply', 'resume', 'undo'):
            with self.subTest(action=action):
                if action == 'apply':
                    d, s = Device(self.initial), Store(self.plan)
                    expected = [PART, *self.offsets, PART]
                elif action == 'resume':
                    d, s = self.active(1)
                    expected = [*self.offsets[1:], PART]
                else:
                    d, s = self.active(len(self.offsets))
                    expected = [*reversed(self.offsets), PART]
                audited = []
                def audit(data, mode):
                    audited.append(len(d.attempts))
                    self.assertEqual(d.read(PART), self.plan.guarded)
                    return self.audit(data, mode)
                run(d, s, self.plan, action, audit)
                self.assertEqual(expected, d.attempts)
                self.assertEqual([len(expected)-1], audited)

    def test_interruption_each_apply_write_and_flush(self):
        for kind in ('before', 'after', 'flush', 'torn', 'lock'):
            for step in range(1, len(self.offsets) + 3):
                with self.subTest(kind=kind, step=step):
                    d, s = Device(self.initial), Store(self.plan)
                    d.failure = step, kind
                    with self.assertRaises((PowerLoss, Refuse)):
                        run(d, s, self.plan, 'apply', self.audit)
                    self.assertEqual(step, len(d.attempts))
                    if kind == 'torn':
                        cold = self.switchoff(d)
                        for action in ('apply', 'resume', 'undo'):
                            with self.assertRaises(Refuse):
                                run(cold, s, self.plan, action, self.audit)
                        self.assertEqual([], cold.attempts)
                    elif step == 1 and kind == 'before':
                        self.assertEqual(self.initial, d.snapshot())
                        with self.assertRaises(Refuse):
                            run(self.switchoff(d), s, self.plan, 'resume', self.audit)
                        self.check_recovery(d, s, 'apply')
                    else:
                        self.check_recovery(d, s, 'resume')

    def test_interruption_each_undo_write_and_flush(self):
        for kind in ('before', 'after', 'flush', 'torn', 'lock'):
            for step in range(1, len(self.offsets) + 2):
                with self.subTest(kind=kind, step=step):
                    d, s = self.active(len(self.offsets))
                    d.failure = step, kind
                    with self.assertRaises((PowerLoss, Refuse)):
                        run(d, s, self.plan, 'undo', self.audit)
                    self.assertEqual(step, len(d.attempts))
                    if kind == 'torn':
                        cold = self.switchoff(d)
                        with self.assertRaises(Refuse):
                            run(cold, s, self.plan, 'undo', self.audit)
                        self.assertEqual([], cold.attempts)
                    else:
                        self.check_recovery(d, s, 'undo')

    def test_refusals(self):
        for case in ('no approval', 'no receipt', 'wrong medium', 'no lock',
                     'tampered packet', 'stale PART', 'stray write', 'bad prefix',
                     'unguarded mixed', 'unguarded final undo'):
            with self.subTest(case=case):
                d, s = self.active(1)
                plan = self.plan
                action = 'resume'
                if case == 'no approval':
                    d, s, action = Device(self.initial), Store(plan, ok=False), 'apply'
                if case == 'no receipt':
                    s.receipt = None
                if case == 'wrong medium':
                    d.identity = b'z' * 32
                if case == 'no lock':
                    d.lock = False
                if case == 'tampered packet':
                    plan = replace(plan, final_hash=b'z' * 32)
                if case == 'stale PART':
                    d.data[PART + 200] ^= 1
                if case == 'stray write':
                    d.data[9 * BS + 20] ^= 1
                if case == 'bad prefix':
                    at, old, _ = plan.patches[0]
                    d.data[at:at + BS] = old
                    at, _, new = plan.patches[1]
                    d.data[at:at + BS] = new
                if case == 'unguarded mixed':
                    d.data[PART:PART + BS] = plan.original
                if case == 'unguarded final undo':
                    d, action = Device(self.final), 'undo'
                before = d.snapshot()
                with self.assertRaises(Refuse):
                    run(d, s, plan, action, self.audit)
                self.assertEqual(before, d.snapshot())
                self.assertEqual([], d.attempts)

    def test_audit_failure_never_unhides(self):
        d, s = Device(self.initial), Store(self.plan)
        with self.assertRaises(Refuse):
            run(d, s, self.plan, 'apply', lambda *args: False)
        self.assertEqual((True, len(self.offsets)), inspect(d, self.plan))
        self.assertEqual([PART, *self.offsets], d.attempts)
        self.check_recovery(d, s, 'undo')

    def test_changed_during_receipt_cannot_arm(self):
        d = Device(self.initial)
        class MutatingStore(Store):
            def persist_approved(self, packet):
                ok = super().persist_approved(packet)
                d.data[9 * BS + 20] ^= 1
                return ok
        with self.assertRaises(Refuse):
            run(d, MutatingStore(self.plan), self.plan, 'apply', self.audit)
        self.assertEqual([], d.attempts)
        self.assertEqual(self.plan.original, d.read(PART))

    def test_unreliable_guard_readback_stops_before_payload(self):
        class LostGuardWrite(Device):
            def write(self, at, payload):
                self.attempts.append(at)
        d = LostGuardWrite(self.initial)
        s = Store(self.plan)
        with self.assertRaises(Refuse):
            run(d, s, self.plan, 'apply', self.audit)
        self.assertEqual([PART], d.attempts)
        self.assertEqual(self.initial, d.snapshot())

    def test_authorized_but_invalid_plan_does_not_confer_write_authority(self):
        for plan in (replace(self.plan, guarded=self.plan.original),
                     replace(self.plan, final_hash=b'z' * 32),
                     replace(self.plan, patches=self.plan.patches * 2)):
            d, s = Device(self.initial), Store(plan)
            with self.assertRaises(Refuse):
                run(d, s, plan, 'apply', self.audit)
            self.assertEqual([], d.attempts)
            self.assertEqual(self.initial, d.snapshot())

    def test_scope_and_invalid_order(self):
        for offsets in ((), (PART,), (self.offsets[0],) * 2, self.offsets[:-1]):
            with self.subTest(offsets=offsets):
                with self.assertRaises(Refuse):
                    prepare(self.initial, self.final, IDENTITY, offsets)

    def test_archived_native_pair(self):
        if not TEST_PAIR:
            self.skipTest("Optional private disposable fixture")
        initial, final = (p.read_bytes() for p in TEST_PAIR)
        # Equality to independently retained whole-disk snapshots is just
        # the outer guard test; native FS ordering belongs to its own engine.
        patch_order = [i for i in range(0, len(initial), BS)
                       if initial[i:i+BS] != final[i:i+BS]]
        plan = prepare(initial, final, IDENTITY, patch_order)
        d, store = Device(initial), Store(plan)
        d.failure = (3, 'after')
        audit = lambda image, mode: image == (initial if mode == 'undo' else final)
        with self.assertRaises(PowerLoss):
            run(d, store, plan, 'apply', audit)
        for mode, target in (('resume', final), ('undo', initial)):
            cold = self.switchoff(d)
            run(cold, store, plan, mode, audit)
            self.assertEqual(target, cold.snapshot())


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--pair', nargs=2, type=Path)
    args = parser.parse_args()
    TEST_PAIR = args.pair
    unittest.main(argv=[__file__], verbosity=2)
