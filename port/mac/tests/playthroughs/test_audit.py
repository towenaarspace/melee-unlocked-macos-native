"""Offline checks of the archived timeline comparison."""
# SPDX-License-Identifier: GPL-2.0-or-later
from collections import Counter
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit


def digest(menu_rng='13', game_rng='7', move='2C', frame='2'):
    lines = ['frame,rng,p0_action,p1_action,match_frame']
    lines.extend(f'{i},{menu_rng},0,0,0' for i in range(1, audit.FRAMES - 1))
    lines.extend([f'{audit.FRAMES - 1},{game_rng},E,E,1',
                  f'{audit.FRAMES},{game_rng},{move},E,{frame}'])
    return '\n'.join(lines).encode()


class AuditTests(unittest.TestCase):
    def test_menu_rng_cannot_make_a_match_distinct(self):
        baseline = audit.history(digest(), 2)
        self.assertEqual(baseline, audit.history(digest(menu_rng='AB'), 2))
        self.assertEqual(baseline[2], Counter({(14, 14): 1, (44, 14): 1}))
        rng = audit.history(digest(game_rng='AB'), 2)
        self.assertNotEqual(baseline[0], rng[0])
        self.assertEqual(baseline[1], rng[1])
        moved = audit.history(digest(move='2D'), 2)
        self.assertNotEqual(baseline[0], moved[0])
        self.assertNotEqual(baseline[1], moved[1])

    def test_rejects_missing_and_rewound_frames(self):
        for data, frames in [(digest(), 0), (digest(), 4), (digest(frame='1'), 2),
                             (digest(frame='3'), 2), (digest()[:-4], 2)]:
            with self.subTest(frames=frames), self.assertRaises(ValueError):
                audit.history(data, frames)

    def test_comparison_needs_both_complete_matching_plans(self):
        self.assertFalse(audit.compare({}, {})['passed'])
        a = {'a': '1', 'b': '2'}
        self.assertTrue(audit.compare(a, a)['passed'])
        result = audit.compare(a, {'a': '2', 'c': '1'})
        self.assertFalse(result['passed'])
        self.assertEqual(result['unpaired'], ['b', 'c'])
        self.assertEqual(result['differing'], ['a'])


if __name__ == '__main__':
    unittest.main()
