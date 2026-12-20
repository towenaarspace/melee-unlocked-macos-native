#!/usr/bin/env python3
"""Offline parser checks. Uses generated numeric event streams and starts no games."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from result import SEATS, check_rounds, compare, replay, summarize
from cases import script
from audit import compare_traces, direct_results, inspect_party, totals, trace


def stream(last=3, winner=1, mutation=None, replaced=None, setup=0, camera_mask=0, x=0.0,
           item=None, stage=None, timing=0, rollback=False, code=1):
    sizes = {0x36: 828, 0x37: 66, 0x38: 92, 0x39: 6, 0x3a: 12, 0x3b: 44, 0x3c: 8,
             0x3f: 9, 0x40: 5, 0x41: 8, 0x10: 516}
    raw = bytearray([0x35, 1+3*len(sizes)])
    for descriptor in sizes.items():
        raw.extend(struct.pack('>BH', *descriptor))
    start = bytearray(829)
    start[:4] = b'\x36\x03\x14\x00'
    start[0x13d] = setup
    start[0x2be:0x2c1] = b'yg-'
    raw.extend(start)
    raw.extend(bytes([0x10, code])+bytes(515))
    for f in range(-123, last+1):
        if rollback and f == 2:
            raw.extend(struct.pack('>BiII', 0x3a, f, setup, f+123))
            raw.extend(struct.pack('>Bi', 0x3b, f)+bytes(40))
            raw.extend(struct.pack('>Bii', 0x3c, f, f-1))
        raw.extend(struct.pack('>BiII', 0x3a, f, setup, f+123))
        for cmd in (0x37, 0x38):
            for seat in range(2):
                event = bytearray(1+sizes[cmd])
                struct.pack_into('>BiBB', event, 0, cmd, f, seat, 0)
                if cmd == 0x37 and f >= 0:
                    event[0x3b] = 127
                if replaced and replaced == (f, cmd, seat):
                    previous = bytearray(event)
                    previous[0x19] ^= 1
                    raw.extend(previous)
                if mutation and mutation == (f, cmd, seat):
                    event[0x3b] ^= 1
                if f == 2 and cmd == 0x38 and seat == 0:
                    event[0x2a] ^= camera_mask
                    struct.pack_into('>f', event, 0x0a, x)
                raw.extend(event)
        if f == 2 and item is not None:
            for value in (item, 0):
                raw.extend(struct.pack('>BiB', 0x3b, f, value)+bytes(39))
        if f == 2 and stage is not None:
            for kind in (0x3f, 0x40, 0x41):
                raw.extend(struct.pack('>BiB', kind, f, stage)+bytes(sizes[kind]-5))
        raw.extend(struct.pack('>Bii', 0x3c, f, f-timing if f == 2 else f))
    if winner:
        raw.extend([0x39, 2, 255, winner-1, 2-winner, 255, 255])
    return b'{U\x03raw[$U#l' + struct.pack('>I', len(raw)) + raw


class ReplayTests(unittest.TestCase):
    def setUp(self):
        home = tempfile.TemporaryDirectory()
        self.addCleanup(home.cleanup)
        self.home = Path(home.name)
        self.paths = []
        for seat, name in enumerate(SEATS):
            profile = self.home/name
            replays = profile/'replays'
            replays.mkdir(parents=True)
            (profile/'inputs.txt').write_text(script(0, seat))
            (profile/'host.log').write_text(
                'transport the YouGame room relay\nslippi: online game starts\n'
                'checksums agree through frame 116 (40 compared, 0 mismatched)\n'
                'arena: my game A0 ended (winner user-MapleMac)\ngame returned 0\n')
            self.paths.append(replays/'game.slp')
            self.paths[-1].write_bytes(stream())

    def test_one_finished_game(self):
        result = summarize(self.home, 0)
        self.assertEqual(result['completed_games'], 1)
        self.assertEqual(result['games'][0]['common_frames'], 127)
        with self.assertRaises(ValueError):
            summarize(self.home, 0, True)

    def test_requested_rounds_and_clean_return(self):
        row = summarize(self.home, 0)
        with self.assertRaisesRegex(ValueError, 'Unverified return'):
            check_rounds(self.home, row, 1)
        row.update(party_intact=True, children_reaped=True)
        for user in SEATS:
            profile = self.home/user
            (profile/'returned').touch()
            (profile/'checked').touch()
            log = profile/'host.log'
            log.write_text(log.read_text() + 'online: match over at frame 136\n')
        with self.assertRaisesRegex(ValueError, 'Missing room exit'):
            check_rounds(self.home, row, 1)
        log.write_text(log.read_text() + 'test: leaving the room as the panel does\n')
        check_rounds(self.home, row, 1)
        with self.assertRaisesRegex(ValueError, 'Missing complete'):
            check_rounds(self.home, row, 2)
        log.write_text(log.read_text() + 'online: disconnected at frame 100\n')
        with self.assertRaisesRegex(ValueError, 'interrupted'):
            check_rounds(self.home, row, 1)

    def test_one_record_per_resolved_frame(self):
        self.paths[1].write_bytes(stream(replaced=(-40, 0x37, 1)))
        self.assertEqual(compare(*self.paths, True)['differing_frames'], 0)

    def test_stage_and_item_events(self):
        for path in self.paths:
            path.write_bytes(stream(item=1, stage=2))
        g = compare(*self.paths, True)
        self.assertEqual((g['item_events'], g['stage_events']), (2, 3))
        for change in (dict(item=2, stage=2), dict(item=1, stage=1), dict(item=1, stage=2, code=3)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.paths[0].write_bytes(stream(**change))
                compare(*self.paths, True, diagnose=True)

    def test_resolved_bookends(self):
        self.paths[1].write_bytes(stream(timing=1, rollback=True))
        g = compare(*self.paths, True)
        self.assertEqual(g['item_events'], 0)
        self.assertEqual(g['rollback_frames'], [0, 1])
        self.assertEqual(g['finalization_timing_differences'], 1)
        self.paths[0].write_bytes(stream(timing=-1))
        with self.assertRaisesRegex(ValueError, 'finalization'):
            compare(*self.paths, True)

    def test_strict_input_and_state_comparison(self):
        for change in ((-123, 0x37, 0), (-122, 0x37, 1), (2, 0x38, 1)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.paths[1].write_bytes(stream(mutation=change))
                compare(*self.paths, True)

    def test_queued_menu_classification(self):
        self.paths[1].write_bytes(stream(mutation=(-123, 0x37, 0)))
        result = compare(*self.paths, True, diagnose=True)
        self.assertEqual(result['differing_frames'], 1)
        self.assertTrue(result['queued_menu_difference'])
        for change in ((-123, 0x38, 0), (-123, 0x37, 1), (-122, 0x37, 0)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.paths[1].write_bytes(stream(mutation=change))
                compare(*self.paths, True, diagnose=True)

    def test_draw_flag_diagnostics(self):
        baseline = compare(*self.paths, True)['trajectory_sha256']
        self.paths[1].write_bytes(stream(camera_mask=0x80))
        with self.assertRaises(ValueError):
            compare(*self.paths, True)
        row = compare(*self.paths, True, diagnose=True)
        self.assertEqual(row['camera_frames'], [2])
        self.assertEqual(row['trajectory_sha256'], baseline)
        self.paths[1].write_bytes(stream(camera_mask=0x81))
        with self.assertRaises(ValueError):
            compare(*self.paths, True, diagnose=True)

    def test_actual_controls_define_uniqueness(self):
        observed = compare(*self.paths, True)['controls_sha256']
        for path in self.paths:
            path.write_bytes(stream(setup=82))
        self.assertEqual(compare(*self.paths, True)['controls_sha256'], observed)
        for path in self.paths:
            path.write_bytes(stream(mutation=(1, 0x37, 1)))
        self.assertNotEqual(compare(*self.paths, True)['controls_sha256'], observed)

    def test_visible_play_ignores_display_flags_and_fractional_drift(self):
        observed = compare(*self.paths, True)['play_sha256']
        for path in self.paths:
            path.write_bytes(stream(camera_mask=0x80, x=0.1))
        self.assertEqual(compare(*self.paths, True)['play_sha256'], observed)
        for path in self.paths:
            path.write_bytes(stream(x=1.0))
        self.assertNotEqual(compare(*self.paths, True)['play_sha256'], observed)

    def test_incomplete_recording(self):
        self.paths[1].write_bytes(stream(last=1, winner=None))
        with self.assertRaises(ValueError):
            compare(*self.paths, True)
        bounded = compare(*self.paths, False)
        self.assertEqual(bounded['common_frames'], 125)
        self.assertFalse(bounded['completed'])

    def test_mismatched_result(self):
        self.paths[1].write_bytes(stream(winner=2))
        with self.assertRaises(ValueError):
            summarize(self.home, 0)
        self.paths[0].write_bytes(stream(winner=2))
        with self.assertRaisesRegex(ValueError, 'Arena and replay'):
            summarize(self.home, 0)

    def test_one_sided_extra_round(self):
        log = self.home/SEATS[0]/'host.log'
        log.write_text(log.read_text().replace('game returned 0', 'slippi: online game starts\ngame returned 0'))
        (self.paths[0].parent/'tail.slp').write_bytes(stream(last=-95, winner=None))
        row = summarize(self.home, 0)
        self.assertEqual(row['completed_games'], 1)
        self.assertEqual(row['games_started'], [2, 1])
        self.assertEqual(row['games_recorded'], [2, 1])
        self.assertEqual(row['unfinished_rounds'], 1)

    def test_bad_stream(self):
        for data in (stream()[:24], stream().replace(b'yg-', b'xx-'), stream()[:-1]):
            with self.subTest(length=len(data)), self.assertRaises(ValueError):
                self.paths[1].write_bytes(data)
                replay(self.paths[1])

    def test_network_disagreement(self):
        log = self.home/SEATS[0]/'host.log'
        baseline = log.read_text()
        log.write_text(baseline + 'online: desync risk at frame 12\n')
        with self.assertRaisesRegex(ValueError, 'Live game disagreement'):
            summarize(self.home, 0)
        log.write_text(baseline)
        log.write_text(log.read_text().replace('0 mismatched', '1 mismatched'))
        with self.assertRaises(ValueError):
            summarize(self.home, 0)

    def test_resolved_trace(self):
        log = ('state f 0 sum 0\npads f 1 run conf 1 local 0: 0000\n'
               'pads f 2 run conf 0 local 0: 1111\nstate f 1 sum 1\nstate f 2 sum 2\n'
               'pads f 2 resim conf 1 local 0: 2222\nstate f 2 sum 3\n')
        actual = trace(log)
        self.assertEqual(actual['predictions'], 1)
        self.assertEqual(actual['resimulated'], 1)
        self.assertEqual(actual['grouped'], {2})
        self.assertEqual(actual['states'][2], 'sum 3')
        self.assertEqual(actual['applied'][2], '2222')
        self.assertEqual(actual['confirmed'][2], '2222')
        with self.assertRaises(ValueError):
            trace(log.replace('f 1 run conf 1', 'f 1 run conf 0'))

    def test_unique_games_exclude_duplicates_and_partial_runs(self):
        row = summarize(self.home, 0)
        row['network_gameplay_agreement'] = True
        game = row['games'][0]
        game.update(common_confirmed=100, common_applied=123)
        row['games'].append(dict(game, completed=False, trajectory_sha256='cutoff'))
        report = totals([row, row])
        self.assertEqual(report['unique_first_controls'], 1)
        self.assertEqual(report['unique_completed_trajectories'], 1)
        self.assertEqual(report['unique_completed_play'], 1)
        self.assertEqual(report['completed_games'], 2)
        self.assertEqual(report['games_with_damage'], 0)
        self.assertEqual(report['confirmed_pads'], 200)

    def test_second_launch_keeps_its_own_evidence(self):
        runs = [summarize(self.home, 0), summarize(self.home, 0)]
        for index, item in enumerate(runs):
            item.update(strict_trace_equality=True, strict_replay_equality=index == 0,
                        network_gameplay_agreement=True)
            item['games'][0].update(common_confirmed=40, common_applied=80, differing_frames=index)
        receipt = dict(party_handoff=True, private_tickets=5, arena_launches=2, renewals=1,
                       public_tickets=0, party_intact=True, children_reaped=True)
        with patch('audit.inspect', side_effect=runs) as verify:
            row = inspect_party(self.home, 0, False, receipt)
        self.assertEqual([args[0][0] for args in verify.call_args_list], [self.home, self.home/'again'])
        self.assertFalse(row['strict_replay_equality'])
        report = totals([row])
        self.assertEqual(report['verified_restarts'], 1)
        self.assertEqual(report['restarted_games'], 1)
        self.assertEqual(report['completed_games'], 2)
        self.assertEqual(report['exact_completed_replays'], 1)
        self.assertEqual(report['unique_completed_play'], 1)
        for bad in (dict(private_tickets=4), dict(public_tickets=1), dict(arena_launches=3)):
            with self.subTest(change=bad), self.assertRaisesRegex(ValueError, 'Private party'):
                inspect_party(self.home, 0, False, dict(receipt, **bad))


class TraceBoundaries(unittest.TestCase):
    def setUp(self):
        self.game = dict(completed=True, common_frames=4)
        self.logs = ['online: match over at frame 5\nchecksums agree through frame 6',
                     'online: match over at frame 5\nchecksums agree through frame 7']
        self.traces = [dict(applied={f: 0 for f in range(1, 10)}, confirmed={1: 0, 3: 0, 8: 0},
                            states={f: 0 for f in range(10)}) for _ in range(2)]

    def check(self):
        compare_traces(self.game, self.logs, self.traces)

    def test_require_live_equality(self):
        for field, frame in [('confirmed', 3), ('applied', 5), ('states', 7)]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'Live trace'):
                self.traces[0][field][frame] = 1
                self.check()
            self.traces[0][field][frame] = 0
        del self.traces[0]['applied'][4]
        with self.assertRaisesRegex(ValueError, 'Missing live trace'):
            self.check()

    def test_independent_completion_boundary(self):
        self.check()
        self.assertTrue(self.game['strict_trace_equality'])
        self.assertEqual(self.game['trace_through'], 7)
        self.assertEqual(self.game['common_applied'], 7)
        self.traces[0]['confirmed'][8] = 1
        self.check()
        self.assertFalse(self.game['strict_trace_equality'])
        self.assertEqual(self.game['trailing_trace_differences']['confirmed'],
                         dict(count=1, first=8, last=8, phase='after_result'))
        self.logs[1] = self.logs[1].replace('frame 5', 'frame 4')
        with self.assertRaisesRegex(ValueError, 'match-over'):
            self.check()

    def test_direct_result_corroborates_both_peers(self):
        self.check()
        completed = ('netplay summary: mode direct frames 5 secs 0.1 ping p50 10 p95 11 max 12 '
                     'rollbacks 1 max-rollback 2 stalls 3 held-up 0 fell-behind 0 desyncs 0 result completed')
        reports = direct_results(self.game, [completed, completed])
        self.assertEqual(reports[0]['stalls'], 3)
        for bad in ('', completed.replace('direct', 'unranked'), completed.replace('frames 5', 'frames 4'),
                    completed.replace('desyncs 0', 'desyncs 1'), completed.replace('completed', 'disconnected')):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                direct_results(self.game, [completed, bad])
        self.game.update(completed=False, disconnected_at=[[], [5]])
        interrupted = completed.replace('completed', 'disconnected')
        self.assertEqual(direct_results(self.game, ['', interrupted])[1]['outcome'], 'disconnected')

    def test_explicit_disconnect_required(self):
        self.game['completed'] = False
        self.logs = ['checksums agree through frame 3', 'online: match over at frame 9']
        self.traces[0]['states'][5] = 1
        with self.assertRaisesRegex(ValueError, 'before disconnect'):
            self.check()
        self.logs[1] += '\nonline: disconnected at frame 5'
        with self.assertRaisesRegex(ValueError, 'before disconnect'):
            self.check()
        self.logs[1] = self.logs[1].replace('at frame 5', 'at frame 4')
        self.check()
        self.assertEqual(self.game['trailing_trace_differences']['states']['phase'], 'after_disconnect')
        self.assertEqual(self.game['trace_through'], 3)


if __name__ == '__main__':
    unittest.main()
