"""Check on-device launcher code and lobby restoration against a loopback-only service."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from launch_online import fake_site, check_profile, environment
from launch_offscreen import LOOPBACK


class DeclineOnce(fake_site.Handler):
    def route(self, method, path, query, headers, body):
        status, result = super().route(method, path, query, headers, body)
        if path == '/oauth/token' and result.get('error') == 'access_denied':
            fake_site.STATE.device = 'approve'
        return status, result


def check(probe, route):
    with tempfile.TemporaryDirectory() as tmp, fake_site.Server(('127.0.0.1', 0), DeclineOnce) as server:
        state = fake_site.STATE = fake_site.State(None)
        state.device = 'deny'
        events = []
        state.log = lambda route, **fields: events.append(route)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            home = Path(tmp)
            _, env = environment(home, server.server_address)
            env.update(CFFIXED_USER_HOME=str(home), ROSETTA_ADVERTISE_AVX='1')
            for phase in (route, 'restore'):
                command = ['/usr/bin/sandbox-exec', '-p', LOOPBACK, probe, phase]
                run = subprocess.run(command, cwd=home, env=env, timeout=65, capture_output=True)
                check_profile(home)
                if b'slippi: logged in as' in run.stderr + run.stdout or any(
                        b'slippi: logged in as' in path.read_bytes() for path in home.rglob('*.log')):
                    raise RuntimeError('Unexpected login')
                if run.returncode:
                    raise RuntimeError(f'{route} {phase} failed at step {run.returncode}')
                if events.count('device-start') != 2 or events.count('device-poll') != 3:
                    raise RuntimeError('Unexpected approval or retry sequence')
                if phase == 'restore' and 'device-refresh' not in events:
                    raise RuntimeError('Saved session did not refresh')
                print('PASS', route, 'saved sign-in' if phase == 'restore' else 'missing app, decline and retry',
                      'with local signed-in lobby', flush=True)
        finally:
            server.shutdown()
            thread.join(timeout=5)


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Assertions required')
    for label in ('native', 'core'):
        check(Path(sys.argv[1]).resolve(), label)
