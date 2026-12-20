"""Run the native sidebar in an invisible window against a local approval service."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from launch_offscreen import LOOPBACK
from launch_online import environment, fake_site, check_profile

import json

class ChatFixture(fake_site.Handler):
    def route(self, method, path, query, headers, body):
        if path == '/api/chats/qa-peer/messages':
            if method == 'POST':
                assert fake_site.STATE.user_for(headers)
                self.server.denials += 1
                return (403 if self.server.denials == 1 else 200), dict(ok=False, error="The player didn't approve this.")
            return 200, dict(messages=[])
        if method == 'POST' and path == '/api/friends':
            assert fake_site.STATE.user_for(headers)
            assert json.loads(body)['action'] in ('request', 'accept')
            return 403, dict(error='The player didn’t approve this.')
        if path == '/api/games/melee-unlocked/chat':
            if method == 'POST':
                assert fake_site.STATE.user_for(headers)
                assert json.loads(body)['body'] == 'Hello こんにちは 🎮 👋 🤞 :fox: :bailey:'
                self.server.sends += 1
                return 200, dict(id='chat1', body=json.loads(body)['body'], name='Test', mine=True)
            return 200, dict(messages=[])
        return super().route(method, path, query, headers, body)

with tempfile.TemporaryDirectory() as temp, fake_site.Server(('127.0.0.1', 0), ChatFixture) as server:
    server.sends = server.denials = 0
    fake_site.STATE = fake_site.State(None)
    fake_site.STATE.log = lambda **event: None
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        home = Path(temp)
        _, env = environment(home, server.server_address)
        env.update(CFFIXED_USER_HOME=temp, MELEE_LAUNCHER_TEST_NO_APP='1',
                   NAV_SIZES=os.getenv('NAV_SIZES', '48'), ROSETTA_ADVERTISE_AVX='1')
        subprocess.run(['/usr/bin/sandbox-exec', '-p', LOOPBACK, Path(sys.argv[1]).resolve()],
                       env=env, cwd=temp, timeout=1200, check=True)
        assert server.sends == 1 and server.denials == 2
        check_profile(home)
    finally:
        server.shutdown()
        thread.join(timeout=5)
