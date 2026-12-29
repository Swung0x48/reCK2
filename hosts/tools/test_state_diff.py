"""Focused checks for the 64-bit particle snapshot comparison."""
import struct
import unittest
from types import SimpleNamespace

from state_diff import diff


def snapshot(age, draws=0, few_inputs=0, interactors=0, deflectors=0):
    emitter = bytearray(336)
    struct.pack_into('<II', emitter, 252, interactors, deflectors)
    struct.pack_into('<hBB', emitter, 328, draws, age, few_inputs)
    # No pool, live or free head, or impacts.
    data = struct.pack('<I', len(emitter)) + emitter + struct.pack('<iiii', -1, -1, -1, 0)
    return {'particles': struct.pack('<II', 1, len(data)) + data}


def run(unseen):
    return SimpleNamespace(unseen=unseen, names={1: 'emitter'}, path='states', frame=1)


class ParticlePolicy(unittest.TestCase):
    def test_compare_only_after_checking_policy(self):
        pair = run(False), run(True)
        self.assertFalse(diff(snapshot(0), snapshot(1), pair))
        for before, after in [(0, 0), (1, 1), (0, 2)]:
            with self.assertRaisesRegex(ValueError, 'm_AgeOnly'):
                diff(snapshot(before), snapshot(after), pair)
        with self.assertRaisesRegex(ValueError, 'm_AgeOnly'):
            diff(snapshot(0), snapshot(1), (run(False), run(False)))

    def test_interaction_requires_full_simulation(self):
        for mask in ['interactors', 'deflectors']:
            full = snapshot(0, **{mask: 1})
            pair = run(False), run(True)
            self.assertFalse(diff(full, full, pair))
            with self.assertRaisesRegex(ValueError, 'm_AgeOnly'):
                diff(full, snapshot(1, **{mask: 1}), pair)

    def test_neighboring_bytes_and_raw_comparisons(self):
        for other in [snapshot(1, draws=1), snapshot(1, draws=256), snapshot(1, few_inputs=1)]:
            self.assertTrue(diff(snapshot(0), other, (run(False), run(True))))
        self.assertTrue(diff(snapshot(0), snapshot(1), (run(None), run(None))))


if __name__ == '__main__':
    unittest.main()
