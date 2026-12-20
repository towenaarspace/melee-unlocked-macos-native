"""Isolated synthetic tests for port/mac/pacing_report.py."""
# SPDX-License-Identifier: GPL-2.0-or-later
import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import pacing_report


PRESENT = ('presentation', 'simulation', 'source_retrace', 'source_scene_major',
           'source_scene_minor', 'source_match_frame', 'interval_ms', 'phase', 'source_age_ms')
SIM = ('retrace', 'scene_major', 'scene_minor', 'match_frame', 'sim_ms')


class PacingTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.rows = []

    def write(self, filename, fields, rows):
        with (self.work/filename).open('w', newline='') as file:
            writer = csv.writer(file)
            writer.writerow(fields)
            writer.writerows(rows)

    def add(self, frame, ms, phase=0, age=1, *, sim=None, retrace=None, scene=(2, 2), number=None):
        self.rows.append((number if number is not None else len(self.rows) + 1,
                          sim if sim is not None else frame + 200,
                          retrace if retrace is not None else frame + 300,
                          *scene, frame, ms, phase, age))

    def report(self, starts=(), **options):
        self.write('present.csv', PRESENT, self.rows)
        data = pacing_report.analyze(self.work, starts, **options)
        json.dumps(data, allow_nan=False)
        return data

    def test_repeated_presentations_hide_a_slow_new_source(self):
        self.add(426, 0)
        for ms in [3.780, 4.229, 6.495]:
            self.add(426, ms, 0.5, 16.666)
        for ms in [5.952, 4.379, 4.884]:
            self.add(426, ms, 1, 16.667)
        self.add(427, 7.156)
        match = self.report()['match']
        self.assertEqual(match['interval']['max_ms'], 7.156)
        self.assertEqual(match['interval']['over_threshold'], 0)
        self.assertEqual(match['source_gap']['max_ms'], 36.875)
        self.assertEqual(match['source_gap']['over_threshold'], 1)
        self.assertEqual(match['source_gap']['worst']['from_frame'], 426)
        self.assertEqual(match['source_gap']['worst']['frame'], 427)
        self.assertEqual(match['aged_repeats'], 3)
        self.assertEqual(match['phase_one_repeats'], 3)
        self.assertEqual(match['max_phase_one_run'], 3)
        self.assertEqual(match['max_phase_one_hold_ms'], 9.263)
        self.assertEqual(match['last_drift_ms'], 20.208)

    def test_threshold_is_strict_even_after_many_repeats(self):
        self.add(1, 0)
        for _ in range(329):
            self.add(1, 0.1)
        self.add(2, 0.1)
        self.add(3, 33.001)
        match = self.report()['match']
        self.assertEqual(match['source_gap']['p50_ms'], 33)
        self.assertEqual(match['source_gap']['over_threshold'], 1)
        self.assertEqual(self.report(threshold_ms=33.001)['match']['source_gap']['over_threshold'], 0)

    def test_motion_tracks_repeats_and_skips_without_resetting_at_a_new_source(self):
        self.add(100, 0, .75)
        self.add(101, 8.333, .25)
        self.add(101, 8.333, .75)
        self.add(103, 25, .25)
        motion = self.report()['match']['motion']
        self.assertEqual(motion['absolute_error']['count'], 3)
        self.assertEqual(motion['absolute_error']['max_ms'], 0)
        self.assertEqual(motion['error_over_one_tick'], 0)
        self.assertEqual(motion['stationary'], 0)
        self.assertEqual(motion['backwards'], 0)

    def test_motion_error_without_any_long_interval_or_source_gap(self):
        self.add(1, 0, 0)
        self.add(1, 22, .24)
        self.add(2, 4, .56)
        match = self.report()['match']
        self.assertEqual(match['interval']['over_threshold'], 0)
        self.assertEqual(match['source_gap']['over_threshold'], 0)
        motion = match['motion']
        self.assertEqual(motion['error_over_one_tick'], 2)
        self.assertEqual(motion['absolute_error']['p50_ms'], 18)
        self.assertEqual(motion['absolute_error']['worst']['signed_error_ms'], -18)
        self.assertEqual(motion['absolute_error']['worst']['represented_ms'], 4)
        self.assertEqual(motion['absolute_error']['worst']['interval_ms'], 22)

    def test_motion_holds_rewinds_and_exact_one_tick_boundary(self):
        self.add(100, 0)
        self.add(101, 1, .06)  # one tick plus 1 ms
        self.add(101, 3, .06)
        self.add(101, 2, 0)
        self.add(102, 1, .060001)
        self.add(102, 16, 1)
        self.add(103, 1, 0)
        motion = self.report()['match']['motion']
        self.assertEqual(motion['stationary'], 2)
        self.assertEqual(motion['backwards'], 1)
        self.assertEqual(motion['error_over_one_tick'], 1)
        self.assertEqual(motion['absolute_error']['max_ms'], 16.667)

    def test_motion_excludes_window_edges_pauses_replay_breaks_and_menus(self):
        self.add(0, 0)
        self.add(1, 100)
        self.add(2, 90)
        self.add(3, 16.667)
        self.add(3, 100, sim=204, retrace=304)
        self.add(4, 100, sim=205, retrace=305)
        self.add(2, 100)
        self.add(3, 16.667)
        self.add(5, 110)
        result = self.report([2], window_frames=3)
        window = result['windows'][0]['motion']
        self.assertEqual(window['absolute_error']['count'], 2)
        self.assertEqual(window['absolute_error']['max_ms'], 0)
        self.assertEqual(result['match']['motion']['absolute_error']['count'], 4)
        self.assertEqual(result['match']['motion']['error_over_one_tick'], 2)
        self.assertNotIn('motion', self.report(paced=False)['match'])

    def test_menu_and_postmatch_retraces_are_excluded(self):
        self.add(0, 0)
        self.add(0, 100)
        self.add(1, 40)
        self.add(2, 15)
        self.add(2, 44, sim=203, retrace=303)
        self.add(2, 99, 1, 120, sim=203, retrace=303)
        self.add(2, 90, sim=204, retrace=304, scene=(2, 4))
        self.add(0, 90)
        match = self.report()['match']
        self.assertEqual(match['sources'], 2)
        self.assertEqual(match['presentations'], 2)
        self.assertEqual(match['phase_one_repeats'], 0)
        self.assertEqual(match['interval']['max_ms'], 15)
        self.assertEqual(match['boundary_reasons'], {'match_entry': 1, 'held_frame': 1})
        self.assertEqual(match['boundary']['over_threshold'], 2)

    def test_discontinuities_reset_drift_and_break_windows(self):
        self.add(5, 0)
        self.add(6, 16)
        self.add(7, 100, retrace=312)
        self.add(8, 16, retrace=313)
        self.add(5, 80)
        self.add(6, 150, scene=(3, 1))
        self.add(7, 90, scene=(3, 1), number=100)
        self.add(8, 17, scene=(3, 1), number=101)
        result = self.report([5], window_frames=4)
        m = result['match']
        self.assertEqual(m['boundary_reasons'], {'timeline_break': 2, 'scene_change': 1, 'presentation_break': 1})
        self.assertEqual(m['interval']['count'], 3)
        self.assertEqual(m['source_gap']['over_threshold'], 0)
        self.assertEqual(m['absolute_drift']['max_ms'], 0.667)
        self.assertEqual(m['last_drift_ms'], 0.333)
        self.assertFalse(result['windows'][0]['complete_source_coverage'])

    def test_window_boundary_gaps_include_repeats_on_either_edge(self):
        self.add(425, 0)
        self.add(425, 21)
        self.add(426, 17)
        self.add(427, 16)
        self.add(427, 25)
        self.add(428, 23)
        report = self.report([426], window_frames=2)
        window, = report['windows']
        self.assertTrue(window['complete_source_coverage'])
        self.assertEqual(window['boundary_reasons'], {'window_entry': 1, 'window_exit': 1})
        self.assertEqual(window['boundary_over_threshold'], {'window_entry': 1, 'window_exit': 1})
        self.assertEqual(window['boundary']['worst']['reason'], 'window_exit')
        self.assertEqual(window['boundary']['over_threshold'], 2)
        self.assertEqual(window['boundary']['max_ms'], 48)
        self.assertEqual(window['source_gap']['max_ms'], 16)
        self.assertEqual(report['match']['source_gap']['over_threshold'], 2)

    def test_fast_path_skips_and_trace_end_hold(self):
        self.add(1, 0)
        self.add(6, 36)
        self.add(6, 15, 1, 20)
        self.add(6, 20, 1, 40)
        report = self.report([2], window_frames=3, paced=False)
        match = report['match']
        self.assertEqual(match['skipped_sources'], 4)
        self.assertEqual(match['gaps_with_skips'], 1)
        self.assertEqual(match['over_threshold_with_skips'], 1)
        self.assertEqual(match['boundary_reasons'], {'trace_end': 1})
        self.assertEqual(match['boundary']['max_ms'], 35)
        self.assertNotIn('absolute_drift', match)
        self.assertNotIn('last_drift_ms', match)
        window, = report['windows']
        self.assertEqual(window['sources'], 0)
        self.assertEqual(window['boundary_reasons'], {'window_skipped': 1})
        self.assertFalse(window['complete_source_coverage'])

    def test_new_segment_resets_signed_drift_after_a_pause(self):
        self.add(1, 0)
        self.add(2, 21)
        self.add(2, 37, sim=203, retrace=303)
        self.add(3, 99, sim=204, retrace=304)
        match = self.report()['match']
        self.assertEqual(match['segments'], 2)
        self.assertEqual(match['boundary_over_threshold'], {'held_frame': 1, 'held_resume': 1})
        self.assertEqual(match['absolute_drift']['max_ms'], 4.333)
        self.assertIsNone(match['last_drift_ms'])

    def test_varying_repeat_counts_against_a_known_source_clock(self):
        # Each first-to-first spacing is distinct. Split it into different
        # numbers of presentations without changing the source clock.
        self.add(1, 0)
        gaps = []
        for frame in range(1, 1025):
            us = 10_000 + frame * 25
            gaps.append(us)
            repeats = frame % 6
            slice_us = us // (repeats + 1)
            for _ in range(repeats):
                self.add(frame, slice_us / 1000)
            self.add(frame + 1, (us - repeats * slice_us) / 1000)
        report = self.report([3, 20, 300, 760])
        match = report['match']
        self.assertEqual(match['sources'], 1025)
        self.assertEqual(match['source_gap']['count'], len(gaps))
        self.assertEqual(match['source_gap']['max_ms'], max(gaps) / 1000)
        self.assertEqual(match['source_gap']['p99_ms'], gaps[1013] / 1000)
        self.assertEqual(match['source_gap']['over_threshold'], sum(us > 33_000 for us in gaps))
        self.assertEqual(match['last_drift_ms'], (sum(gaps) - round(len(gaps) * 1_000_000 / 60)) / 1000)
        for window in report['windows']:
            self.assertTrue(window['complete_source_coverage'])
            self.assertEqual(window['source_gap']['count'], 60)
            self.assertEqual(window['source_gap']['max_ms'], gaps[window['end'] - 2] / 1000)

    def test_percentiles_alternate_filenames_and_simulation_coverage(self):
        for i in range(101):
            self.add(i + 1, i)
        self.write('presents.csv', PRESENT, self.rows)
        self.write('frame-times.csv', SIM, [(1, 2, 2, 0, 55), (2, 2, 2, 1, 33), (3, 2, 2, 2, 34),
                                            (4, 2, 2, 2, 70), (5, 2, 4, 2, 100)])
        report = pacing_report.analyze(self.work, [1])
        self.assertEqual(report['present_file'], 'presents.csv')
        self.assertEqual(report['sim_file'], 'frame-times.csv')
        self.assertEqual(report['match']['source_gap']['p99_ms'], 99)
        self.assertEqual(report['match']['sim']['over_threshold'], 1)
        window, = report['windows']
        self.assertEqual(window['sim']['max_ms'], 34)
        self.assertEqual(window['sources'], 61)
        self.assertTrue(window['complete_source_coverage'])
        self.write('times.csv', SIM, [(1, 2, 2, 1, 17)])
        self.rows = []
        preferred = self.report()
        self.assertEqual(preferred['present_file'], 'present.csv')
        self.assertEqual(preferred['match']['presentations'], 0)
        self.assertEqual(preferred['match']['sim']['max_ms'], 17)

    def test_missing_trace_and_no_match_do_not_fabricate_timing(self):
        with self.assertRaises(FileNotFoundError):
            pacing_report.analyze(self.work)
        self.write('times.csv', SIM, [(1, 2, 2, 1, 9)])
        report = pacing_report.analyze(self.work)
        self.assertIsNone(report['present_file'])
        self.assertIsNone(report['match']['interval']['max_ms'])
        self.add(0, 100)
        report = self.report([10])
        self.assertEqual(report['match']['boundary']['count'], 0)
        self.assertIsNone(report['match']['source_gap']['max_ms'])
        self.assertFalse(report['windows'][0]['complete_source_coverage'])

    def test_malformed_data_is_rejected(self):
        self.write('presents.csv', SIM, [])
        with self.assertRaisesRegex(ValueError, 'missing'):
            pacing_report.analyze(self.work)
        for bad in (-1, float('nan'), float('inf'), 'incomplete'):
            with self.subTest(duration=bad):
                self.rows = []
                self.add(1, bad)
                with self.assertRaisesRegex(ValueError, 'present.csv:2'):
                    self.report()
        for options in (dict(threshold_ms=0), dict(window_frames=-1), dict(starts=[0])):
            with self.subTest(options=options), self.assertRaises(ValueError):
                self.report(**options)


if __name__ == '__main__':
    unittest.main()
