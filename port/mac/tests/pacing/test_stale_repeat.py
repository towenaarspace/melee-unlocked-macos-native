"""Queue and cancellation wiring checks for the Mac presentation loop."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import re
import unittest


GX = Path(__file__).resolve().parents[3]/'runtime/gx'
BACKEND = (GX/'threaded_backend.cpp').read_text()
QUEUE = (GX/'frame_queue.h').read_text()
POSE = BACKEND[BACKEND.index('const uint64_t pushed_at_start'):BACKEND.index('solver.present_shown();')]
PREFLIGHT = POSE[:POSE.index('const std::function<bool()> newer')]


class StaleRepeatWiringTests(unittest.TestCase):
    def test_counter_tracks_pushes_pops_and_resets(self):
        # Either push path can advance the sequence between try_pop and build.
        for method in ('push', 'push_and_recycle'):
            with self.subTest(method=method):
                body = QUEUE.split(f'bool {method}(', 1)[1].split('return true;', 1)[0]
                self.assertLess(body.index('frames.push_back('), body.index('pushes.fetch_add(1,'))
        reset = BACKEND.split('queue.discard_pending();', 1)[1].split('reset->set_value();', 1)[0]
        self.assertIn('popped_total = queue.pushed();', reset)
        pop = BACKEND.split('queue.try_pop(incoming)) {', 1)[1].split('if (cur < 0)', 1)[0]
        self.assertEqual(pop.count('++popped_total'), 1)

    def test_push_between_empty_poll_and_snapshot_retries_before_pose(self):
        retry = re.search(r'if \(repeat && pushed_at_start != popped_total\) \{([^{}]+)\}', PREFLIGHT)
        self.assertIsNotNone(retry)
        self.assertEqual(' '.join(retry[1].split()), '++stale_discards; goto take_frame;')
        self.assertEqual(PREFLIGHT.count('queue.pushed()'), 1)
        self.assertLess(PREFLIGHT.index('pushed_at_start = queue.pushed();'), retry.start())
        self.assertLess(PREFLIGHT.index('#ifdef __APPLE__'), retry.start())
        self.assertLess(retry.end(), PREFLIGHT.rindex('#endif'))
        self.assertLess(BACKEND.index('take_frame:'), BACKEND.index('queue.try_pop(incoming)'))

    def test_fresh_frames_and_captures_never_arm_the_mac_retry(self):
        guard = PREFLIGHT.split('if (repeat && pushed_at_start != popped_total)', 1)[0]
        self.assertIn('current.sequence == rendered_sequence && options_.pin_phase < 0 && stale_discard', guard)
        for protection in ('MELEE_TEST_SHOT', '!options_.capture_path.empty()', '!live_options.capture_path.empty()',
                           'live_options.flicker_scan', 'gx_capture_request()'):
            with self.subTest(protection=protection):
                self.assertIn(protection, guard)
                self.assertIn('repeat = false;', guard.split(protection, 1)[1])
        self.assertNotRegex(PREFLIGHT, r'wait_available|sleep_for|fps_cap|set_skip_present')

    def test_push_during_pose_or_submission_still_cancels_only_repeats(self):
        # No second snapshot between preflight and the solver. Resampling there
        # would reopen the race when a push lands immediately after the guard.
        self.assertEqual(POSE.count('pushed_at_start = queue.pushed()'), 1)
        checks = ('return queue.pushed() != pushed_at_start;',
                  'repeat ? &newer : nullptr',
                  'if (repeat && (!built || queue.pushed() != pushed_at_start))',
                  'const bool cancellable = repeat && submit_cancel;',
                  'if (cancellable) renderer->set_submit_cancel(&newer);',
                  'renderer->submit_frame(current, overrides.data());',
                  'renderer->set_submit_cancel(nullptr);',
                  'if (renderer->submit_cancelled())',
                  'goto take_frame;')
        at = 0
        for expected in checks:
            at = POSE.index(expected, at) + len(expected)


if __name__ == '__main__':
    unittest.main()
