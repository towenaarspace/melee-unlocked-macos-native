"""Synthetic plan, isolation and negative tests. Does not launch any game."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cases
import run


def fixture():
    case = cases.make_case(32)
    length = 282
    rows = [dict(frame=i+1, match_frame=0, scene_major=0, scene=0) for i in range(cases.FRAMES-length)]
    for index, scene in enumerate(((1, 0), (2, 0), (2, 1)), -3):
        rows[index].update(scene_major=scene[0], scene=scene[1])
    pre, post, match = {}, {}, {}
    for n in range(-123, length+1):
        pre[n], post[n] = {}, {}
        if n < 1:
            continue
        row = dict(frame=len(rows)+1, scene_major=2, scene=2, match_frame=n)
        for p in range(6):
            prefix = f'p{p}_'
            row[prefix+'present'] = int(p < 2)
            if p >= 2:
                continue
            bits = dict(x='3f800000', y='00000000', facing='3f800000', percent='00000000')
            state = ({13: 44, 146: 24, 160: 65}, {25: 39, 158: 24, 172: 69})[p].get(n, 14)
            post[n][p, 0] = dict(state=state, stocks=3, x=1, y=0, facing=1, percent=0, shield=60,
                                 _float_bits=bits)
            for field, value in [('stocks', 3), ('action', state), ('pos_x', 0x3f800000), ('pos_y', 0),
                                 ('percent', 0), ('facing', 0x3f800000)]:
                row[prefix+field] = value
            pad = dict(buttons=0, jx=0, jy=0, cx=0, cy=0, trig=0)
            if not p and (13 <= n < 16 or 160 <= n < 164):
                pad['buttons'] = 0x100
            if p and 25 <= n < 37:
                pad['jy'] = -1
            if 146 + 12*p <= n < 154 + 12*p:
                pad['buttons'] = 0x800
            if p and 172 <= n < 176:
                pad['cy'] = -1
            pre[n][p, 0] = pad
        rows.append(row)
        match[n] = row
    return case, rows, match, post, pre


class PlaythroughTests(unittest.TestCase):
    def test_plan_and_replayable_ids(self):
        plan = [cases.make_case(i) for i in range(cases.COUNT)]
        self.assertEqual(len(plan), 2048)
        for field in ('script', 'identifier', 'events', 'rng'):
            self.assertEqual(len({getattr(item, field) for item in plan}), len(plan))
        for item in plan:
            self.assertEqual(cases.from_identifier(item.identifier), item)
        smoke = [plan[i] for i in cases.SMOKE]
        self.assertEqual({item.route for item in smoke}, set(cases.ROUTES))
        self.assertEqual({move for item in smoke for move in item.moves}, set(cases.MOVES))
        self.assertEqual(len({(c.route, c.moves, c.variant) for c in plan}), len(plan))
        with self.assertRaises(ValueError):
            cases.from_identifier(plan[0].identifier + 'x')

    def test_both_port_recordings_required(self):
        case, rows, match, post, pre = fixture()
        result = cases.check_gameplay(case, rows, match, post, pre)
        self.assertEqual(result['verified_player_frames'], 564)
        del post[20][1, 0]
        with self.assertRaisesRegex(ValueError, 'player coverage'):
            cases.check_gameplay(case, rows, match, post, pre)

    def test_rejects_truncation_empty_matches_and_skipped_frames(self):
        case, rows, match, post, pre = fixture()
        with self.assertRaisesRegex(ValueError, 'retraces'):
            cases.check_gameplay(case, rows[:-1], match, post, pre)
        with self.assertRaisesRegex(ValueError, 'final gameplay'):
            cases.check_gameplay(case, rows, {}, post, pre)
        with self.assertRaisesRegex(ValueError, 'replay timeline'):
            cases.check_gameplay(case, rows, match, post, {})
        match[20]['match_frame'] -= 1
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            cases.check_gameplay(case, rows, match, post, pre)

    def test_rejects_frozen_actions_wrong_input_and_corrupt_state(self):
        case, rows, match, post, pre = fixture()
        match[13]['p0_action'] = 14
        with self.assertRaisesRegex(ValueError, 'expected action'):
            cases.check_gameplay(case, rows, match, post, pre)
        match[13]['p0_action'] = 44
        pre[35][1, 0]['jy'] = 0
        with self.assertRaisesRegex(ValueError, 'p2 sy=-80'):
            cases.check_gameplay(case, rows, match, post, pre)
        pre[35][1, 0]['jy'] = -1
        post[100][0, 0]['x'] = float('nan')
        with self.assertRaisesRegex(ValueError, 'non-finite'):
            cases.check_gameplay(case, rows, match, post, pre)
        post[100][0, 0]['x'] = 1
        match[100]['p0_pos_x'] += 1
        with self.assertRaisesRegex(ValueError, 'digest differs'):
            cases.check_gameplay(case, rows, match, post, pre)

    def test_duplicate_gameplay_is_not_counted_as_distinct(self):
        base = dict(passed=True, route='fixture', moves=['jab', 'dash'], stage=1,
                    fighters=[1, 2], verified_player_frames=564, state_sha256='same')
        rows = [dict(base, id=i, input_sha256=i, digest_sha256=i) for i in ('A', 'B')]
        result = run.summarize(rows, 2)
        self.assertFalse(result['passed'])
        self.assertEqual(result['duplicates'], {'state_sha256': [['A', 'B']]})
        rows[1]['state_sha256'] = 'different'
        self.assertTrue(run.summarize(rows, 2)['passed'])
        self.assertFalse(run.summarize(rows, 3)['passed'])
        self.assertFalse(run.summarize([], 0)['passed'])

    def test_rejects_wrong_buttons_nonzero_neutral_and_partial_trigger(self):
        released = dict(jx=0, jy=0, cx=0, cy=0, buttons=0, trig=0)
        cases.check_input('L sx=-80', dict(released, buttons=0x40, trig=1, jx=-1), 10, 0)
        for command, pad in [('Y', dict(released, buttons=0x400)),
                             ('', dict(released, jy=0.5)),
                             ('R', dict(released, buttons=0x20, trig=0.4))]:
            with self.subTest(command=command), self.assertRaises(ValueError):
                cases.check_input(command, pad, 10, 1)

    def test_unique_seed_is_not_enough_to_call_two_scripts_different(self):
        a = cases.make_case(42, seed=1)
        b = cases.make_case(42, seed=2)
        self.assertNotEqual(a.identifier, b.identifier)
        with self.assertRaisesRegex(ValueError, 'duplicate events'):
            run.plan(run.argparse.Namespace(case=[a.identifier, b.identifier]))

    def test_fresh_profiles_no_real_process_and_evidence_integrity(self):
        homes = set()

        def mock_run(args, work, env, timeout):
            self.assertEqual(Path(env['HOME']), work/'home')
            self.assertNotIn(env['HOME'], homes)
            homes.add(env['HOME'])
            self.assertIn('--headless', args)
            self.assertIn('--vanilla-only', args)
            self.assertNotIn('--allow-matchmaking', args)
            self.assertEqual(env['PATH'].split(':')[0], str(work/'bin'))
            self.assertTrue((work/'bin/curl').is_file())
            self.assertNotIn('YOUGAME_STDIO', env)
            self.assertEqual(args[args.index('--volume')+1], '0')
            return 0

        with tempfile.TemporaryDirectory() as tmp, patch.object(run.check, 'checked_run', mock_run), \
                patch.object(run, 'verify', return_value={}):
            out = Path(tmp)
            (out/'profiles').mkdir()
            (out/'results').mkdir()
            for i in (1, 2, 1):
                row = run.run_case(out, cases.make_case(i))
                self.assertTrue(row['passed'])
            self.assertEqual(len(homes), 2)
            self.assertFalse(list((out/'profiles').iterdir()))
            evidence = out/'results'/(row['id']+'.zip')
            with ZipFile(evidence) as archive:
                self.assertIn('inputs.txt', archive.namelist())
            evidence.write_bytes(b'invalid')
            with self.assertRaisesRegex(ValueError, 'changed evidence'):
                run.run_case(out, cases.make_case(1))


if __name__ == '__main__':
    unittest.main()
