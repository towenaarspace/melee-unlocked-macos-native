# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the game's first pad wait across consecutive private matches, offline."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ONLINE = Path(__file__).resolve().parents[4] / "sourceport/game/shim/mu_online.c"


class RestartPadTest(unittest.TestCase):
    def test_menu_queue_is_discarded_once_per_match(self):
        source = ONLINE.read_text()

        def function(signature):
            start = source.index(signature + "\n{")
            return source[start:source.index("\n}", start) + 2]

        # Use the real arm/reset and engine gate. Stand in for the controller
        # driver and the external game hooks, so no game or service is needed.
        fixture = r"""
#include <assert.h>
#include <string.h>
typedef unsigned char u8;
static struct {
    int mode, input_source, selftest_ref_frame, pending, active, console_active;
    int loop_entered, force_pad_renew, forced_renews;
    int rollback_active, rollback_end_frame, rollback_should_load, savestate_frame;
    int stable_rollback_active, stable_rollback_end_frame, stable_should_load, stable_savestate_frame;
} mu_online;
static int queue, flushes, renewals;
enum { HSD_PAD_FLUSH_QUEUE_THROWAWAY = 1 };
void HSD_PadFlushQueue(int kind) {
    assert(kind == HSD_PAD_FLUSH_QUEUE_THROWAWAY && queue > 0);
    queue = 0;
    ++flushes;
}
static void direct_renew(void) {
    /* The first renewal can produce a neutral sample only in this state. */
    assert(mu_online.loop_entered && !queue);
    ++renewals;
    queue = 1;
}
static int hooks_on(void) { return mu_online.active; }
int mu_redo_gate(void) { return 0; }
int mu_console_engine_gate(int *count) { return mu_online.console_active && *count != 0; }
"""
        fixture += function("void mu_online_arm(int mode, int input_port)") + "\n"
        fixture += function("int mu_online_engine_gate(int* count)") + "\n"
        fixture += r"""
int main(void) {
    for (int match = 1; match <= 2; ++match) {
        mu_online_arm(0, 0);
        mu_online.active = 1;
        queue = match;  /* a held menu sample, then a backlog on restart */
        int count = queue;
        assert(mu_online_engine_gate(&count) == 0 && count == 0);
        assert(flushes == match && renewals == match && queue == 1);
        assert(mu_online.forced_renews == 1 && !mu_online.force_pad_renew);
        /* The replacement (-123), then genuine network samples (-122 onward). */
        for (int samples = 1; samples <= 2; ++samples) {
            queue = count = samples;
            assert(mu_online_engine_gate(&count) == 1 && count == samples);
            assert(queue == samples && flushes == match && renewals == match);
        }
    }
    /* Offline play must retain its initial controller sample. */
    mu_online.active = mu_online.loop_entered = 0;
    int count = queue = 1;
    assert(mu_online_engine_gate(&count) == 1 && count == 1 && queue == 1);
    assert(!mu_online.loop_entered && flushes == 2 && renewals == 2);
}
"""
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "restart-pad"
            subprocess.run(["cc", "-DMU_MAC_HOST", "-std=c11", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                           input=fixture, text=True, check=True)
            subprocess.run([exe], check=True, cwd=work)


if __name__ == "__main__":
    unittest.main()
