#!/usr/bin/env python3
"""Check private fixture boundaries with in-memory requests and disposable test logs."""
# SPDX-License-Identifier: GPL-2.0-or-later
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check import PrivateSite, between_pairs, check_login, fake_site, verify_capacity, verify_return


class IsolationTests(unittest.TestCase):
    def setUp(self):
        self.events = []
        self.site = object.__new__(PrivateSite)
        self.site.server = SimpleNamespace(server_address=('127.0.0.1', 8299))
        self.player = dict(id='fixture-one')
        self.state = SimpleNamespace(user_for=lambda headers: self.player,
                                     log=lambda **event: self.events.append(event))
        self.request = dict(room='fixture00001', player_id=self.player['id'], queue='private')
        self.headers = {}

    def send(self, request):
        with patch.object(fake_site, 'STATE', self.state):
            return self.site.route('POST', '/api/multiplayer/ticket', {}, self.headers, json.dumps(request))

    def test_private_room(self):
        with patch.object(fake_site.Handler, 'route', return_value=(200, {})) as parent:
            self.assertEqual(self.send(self.request)[0], 200)
        self.assertEqual(parent.call_count, 1)
        self.assertEqual(self.headers['host'], '127.0.0.1:8299')

    def test_rejected_nonprivate_requests(self):
        for change in (dict(queue='ranked'), dict(queue='public'), dict(public=True), dict(public=1),
                       dict(ranked=True), dict(room='missing'), dict(player_id='other')):
            with self.subTest(change=change), patch.object(fake_site.Handler, 'route') as parent:
                self.assertEqual(self.send(dict(self.request, **change))[0], 403)
                parent.assert_not_called()
                self.assertEqual(self.events[-1], dict(route='refused'))

    def test_unidentified_user(self):
        self.player = None
        with patch.object(fake_site.Handler, 'route') as parent:
            self.assertEqual(self.send(self.request)[0], 403)
            parent.assert_not_called()

    def test_fixture_disables_buffering_without_login_routes(self):
        self.site.request = Mock()
        with patch.object(fake_site.Handler, 'handle') as parent:
            self.site.handle()
            parent.assert_called_once()
        self.site.request.setsockopt.assert_called_once_with(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        with patch.object(fake_site, 'STATE', self.state), patch.object(fake_site.Handler, 'route') as parent:
            self.assertEqual(self.site.route('POST', '/oauth/token', {}, {}, '{}')[0], 403)
            parent.assert_not_called()

    def test_capacity(self):
        for count, wanted, code, legal in ((0, 2, 1, True), (4, 2, 0, True), (5, 1, 0, True),
                                            (5, 2, 0, False), (6, 1, 0, False), (0, 1, 2, False)):
            result = subprocess.CompletedProcess([], code, stdout=b'1\n'*count)
            with self.subTest(count=count, wanted=wanted), patch('subprocess.run', return_value=result):
                if legal:
                    verify_capacity(wanted)
                else:
                    with self.assertRaises(RuntimeError):
                        verify_capacity(wanted)

    def test_reaped_launchers_and_intact_party(self):
        with tempfile.TemporaryDirectory() as folder, patch('subprocess.run') as run:
            home = Path(folder)
            proc = SimpleNamespace(pid=12345, returncode=0)
            log = home/'probe.log'
            run.return_value = subprocess.CompletedProcess([], 1, stdout=b'')
            for lines in ('RETURNED\n', 'PARTY INTACT\nRETURNED\n', 'RETURNED\nRETURNED\nPARTY INTACT\n'):
                log.write_text(lines)
                with self.assertRaises(RuntimeError):
                    verify_return(proc, home)
            log.write_text('RETURNED\nPARTY INTACT\n')
            verify_return(proc, home)
            run.assert_called_once_with(['/usr/bin/pgrep', '-g', '12345'], capture_output=True, timeout=3)
            log.write_text('RETURNED\nPARTY INTACT\n'*2)
            verify_return(proc, home, 2)
            with self.assertRaises(RuntimeError):
                verify_return(proc, home, 1)
            log.write_text('RETURNED\nPARTY INTACT\n')
            for returncode, output in ((0, b'42\n'), (2, b''), (1, b'4\n')):
                run.return_value = subprocess.CompletedProcess([], returncode, stdout=output)
                with self.assertRaises(RuntimeError):
                    verify_return(proc, home)
            run.return_value = subprocess.CompletedProcess([], 1, stdout=b'')
            (home/'arena-ready-test.txt').touch()
            with self.assertRaisesRegex(RuntimeError, 'Pending arena'):
                verify_return(proc, home)

    def test_pause_before_next_pair(self):
        with tempfile.TemporaryDirectory() as folder, patch('time.sleep') as pause:
            root = Path(folder)
            between_pairs(root)
            pause.assert_not_called()
            (root/'hold').touch()
            pause.side_effect = lambda _: (root/'hold').write_text('resume')
            between_pairs(root)
            pause.assert_called_once_with(1)

    def test_split_marker_and_truncation(self):
        with tempfile.TemporaryDirectory() as folder:
            home = Path(folder)
            log = home/'test.log'
            positions = {}
            log.write_bytes(b'x'*300+b'\nslippi: log')
            check_login(home, positions)
            with log.open('ab') as stream:
                stream.write(b'ged in as fixture')
            with self.assertRaises(RuntimeError):
                check_login(home, positions)
            log.write_bytes(b'SLIPPI: LOGGED IN AS fixture')
            with self.assertRaises(RuntimeError):
                check_login(home, positions)


if __name__ == '__main__':
    unittest.main()
