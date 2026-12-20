#!/usr/bin/env python3
"""Invite a second Mac launcher to a local party and wait for both native games to join its arena."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ROOT/'port/mac'))
from cases import schedule, script
from audit import inspect_party
from result import check_rounds, summarize
from build_full import memory_gate
from launch_online import ACCOUNTS, PrivateFixture, check_profile, environment, fake_site, profile

# Applied to both the launcher and its child. No fallback without the network restriction.
LOOPBACK = '''(version 1)
(allow default)
(deny network*)
(allow network-bind network-inbound (local ip "localhost:*"))
(allow network-outbound (remote ip "localhost:*"))'''


class PrivateSite(PrivateFixture):
    # Reuse the local launcher's TCP_NODELAY handler. Only the validated
    # private ticket path below reaches the inherited HTTP router.
    def route(self, method, path, query, headers, body):
        state = fake_site.STATE
        user = state.user_for(headers)
        if path == '/g/melee-unlocked':
            return 200, {}
        if path == '/api/multiplayer/code' and user:
            return 200, dict(code=user['code'], account=user['id'], name=user['name'])
        if path == '/api/multiplayer/ticket' and method == 'POST' and user:
            request = json.loads(body)
            if (request.get('queue') == 'private' and request.get('public', False) is False
                    and request.get('ranked', False) is False
                    and request.get('player_id') == user['id']
                    and re.fullmatch('[a-z0-9]{12}', request.get('room', ''))):
                headers['host'] = '127.0.0.1:' + str(self.server.server_address[1])
                return super().route(method, path, query, headers, body)
        state.log(route='refused')
        return 403, dict(error='Only private test rooms are allowed')


def read(path):
    return path.read_text(errors='replace') if path.is_file() else ''


def check_login(home, positions=None):
    # A traced run can produce several megabytes of pads. Scan only new
    # content while waiting. On shutdown, scan every log again in full.
    if positions is None:
        positions = {}
    marker = b'slippi: logged in as'
    for log in home.rglob('*.log'):
        with log.open('rb') as stream:
            previous = positions.get(log, 0)
            if previous and log.stat().st_size >= previous:
                stream.seek(max(0, previous - len(marker) + 1))
            if marker in stream.read().lower():
                raise RuntimeError('Unexpected login in isolated profile')
            positions[log] = stream.tell()
    check_profile(home)


def stop(proc, home):
    # Only a game reported by this launcher and still in its private group may be stopped.
    for child in re.findall(r'^GAME (\d+)$', read(home/'probe.log'), re.M):
        pid = int(child)
        try:
            if pid > 0 and os.getpgid(pid) == proc.pid:
                os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
    if proc.poll() is None:
        proc.terminate()
    proc.wait(timeout=10)
    check_login(home)


def verify_capacity(needed):
    check = subprocess.run(['/usr/bin/pgrep', '-x', 'MeleeUnlocked'], capture_output=True, timeout=3)
    if check.returncode not in (0, 1) or len(check.stdout.splitlines()) + needed > 6:
        raise RuntimeError('Cannot confirm two free game slots')


def between_pairs(root):
    # Only reached after both launcher groups have exited and the server
    # has closed. A timing pass can hold the next pair without pausing a game.
    hold = root/'hold'
    if not hold.exists():
        return
    print('Waiting between private pairs', flush=True)
    for _ in range(3600):
        if not hold.exists() or hold.read_text().strip() == 'resume':
            return
        time.sleep(1)
    raise SystemExit('Stopped between pairs after an hour on hold')


def verify_return(proc, home, cycles=1):
    # A private process group belongs to each launcher and its children.
    # Any surviving process is a failed cleanup, even after a zero exit.
    lines = read(home/'probe.log').splitlines()
    order = [line for line in lines if line in ('RETURNED', 'PARTY INTACT')]
    if proc.returncode != 0 or order != ['RETURNED', 'PARTY INTACT'] * cycles:
        raise RuntimeError('Missing return to the original two-member party')
    if any(home.glob('arena-ready-*.txt')):
        raise RuntimeError('Pending arena launch')
    check = subprocess.run(['/usr/bin/pgrep', '-g', str(proc.pid)], capture_output=True, timeout=3)
    if check.returncode != 1 or check.stdout:
        raise RuntimeError('Cannot confirm launcher and children exited')


def run(args, work, server, events):
    exe = args.app.resolve()/'Contents/MacOS/MeleeUnlocked'
    resources = exe.parent.parent/'Resources'
    manifest = json.loads((resources/'build-manifest.json').read_text())
    source = Path(os.environ['MELEE_CHECK_DISC'])
    excluded = {'Desktop', 'Documents', 'Downloads'}
    if excluded.intersection(source.parts):
        raise RuntimeError('Use the isolated local test disc')
    disc = source.resolve()
    if excluded.intersection(disc.parts) or not disc.is_file() or disc.stat().st_nlink != 1:
        raise RuntimeError('Use the local test disc outside personal folders')
    if any(manifest[a]['agent_test_hook'] for a in ('arm64', 'x86_64')):
        raise RuntimeError('Use the release bundle')
    arches = ['arm64', 'x86_64']
    roots = [work, work/'again'] if args.restart_party else [work]
    if args.reverse:
        arches.reverse()
    memory_gate()
    with ExitStack() as stack:
        def start(seat, room):
            home = work/ACCOUNTS[seat]
            home.mkdir()
            _, env = environment(home, server.server_address)
            env.update(MELEE_CHECK_DISC=str(disc), MELEE_LAUNCHER_TEST_ROOM_PORT=str(server.server_address[1]),
                       MELEE_LAUNCHER_TEST_ROOM_ID=ACCOUNTS[seat].lower(), ROSETTA_ADVERTISE_AVX='1')
            if args.restart_party:
                env['MELEE_TEST_RESTART_PARTY'] = '1'
                (work/'again'/ACCOUNTS[seat]).mkdir(parents=True)
                stack.callback(check_login, work/'again'/ACCOUNTS[seat])
            if args.locked_fixture:
                env['MELEE_TEST_LOCKED_PARTY'] = '1'
            if args.private_match:
                env['MELEE_TEST_ARENA_AUTOLOCK'] = '1'
                if args.rematch:
                    env['MELEE_TEST_ARENA_REMATCH'] = '1'
                if args.rounds:
                    env['MELEE_TEST_ARENA_LEAVE'] = str(args.rounds)
                if args.trace_pads:
                    env['MELEE_TRACE_P2P_PADS'] = '1'
                for root in roots:
                    (root/ACCOUNTS[seat]/'inputs.txt').write_text(script(args.case, seat))
            for key in ('XDG_DATA_HOME', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_STATE_HOME',
                        'XDG_RUNTIME_DIR', 'APPDATA', 'LOCALAPPDATA'):
                (home/key).mkdir()
                env[key] = str(home/key)
            out = stack.enter_context((home/'probe.log').open('wb'))
            probe = args.probes.resolve()/('probe-'+arches[seat])
            verify_capacity(2 - seat)
            proc = subprocess.Popen(['/usr/bin/sandbox-exec', '-p', LOOPBACK, probe, exe, room], cwd=home,
                                    env=env, stdout=out, stderr=subprocess.STDOUT, start_new_session=True)
            stack.callback(stop, proc, home)
            return proc

        host = start(0, 'host')
        party = None
        for _ in range(200):
            party = re.search(r'^PARTY ([a-z0-9]{12})$', read(work/ACCOUNTS[0]/'probe.log'), re.M)
            if party or host.poll() is not None:
                break
            time.sleep(.05)
        if not party:
            raise RuntimeError('Host did not create the local party')
        guest = start(1, party[1])
        deadline = time.monotonic() + len(roots)*(130 + max(0, args.rounds-2)*32)
        positions = {}
        while host.poll() is None or guest.poll() is None:
            for seat, (proc, account) in enumerate(zip((host, guest), ACCOUNTS)):
                for root in roots:
                    check_login(root/account, positions)
                if proc.poll() not in (None, 0):
                    raise RuntimeError(f'{account} failed ({proc.returncode})')
                again = work/'again'/account
                if args.restart_party and (again/'request').is_file() and not (again/'capacity').exists():
                    verify_capacity(2 - seat)
                    (again/'capacity').touch()
            if time.monotonic() > deadline:
                raise RuntimeError('Handoff timed out')
            time.sleep(.25)
        assert host.returncode == guest.returncode == 0
        for proc, account in zip((host, guest), ACCOUNTS):
            verify_return(proc, work/account, len(roots))

    assert not any(event['route'] == 'refused' for event in events)
    if args.locked_fixture:
        assert 'ADMISSION CHECKED' in read(work/ACCOUNTS[1]/'probe.log')
        assert 'party admission received' in read(work/ACCOUNTS[0]/'room-trace.log')
        assert all('"pass":' not in read(work/user/'room-trace.log') for user in ACCOUNTS)
    tickets = [event['body'] for event in events if event['route'] == 'ticket']
    assert len(tickets) >= 2*len(roots), 'Expected a native private ticket per player'
    arenas = list(dict.fromkeys(ticket['room'] for ticket in tickets))
    assert party[1] not in arenas and len(arenas) == len(roots)
    assert {t['player_id'] for t in tickets} == {'user-'+name for name in ACCOUNTS}
    assert all(e['route'] != 'room-open' or e['room'] in (party[1], *arenas) for e in events)
    host_sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    for root, arena in zip(roots, arenas):
        assert any(e['route'] == 'room-open' and e['room'] == arena and e['seats'] == 2 for e in events)
        verify_arena(root, arches, manifest, host_sha, [t for t in tickets if t['room'] == arena], args.private_match)
    return dict(host=arches[0], guest=arches[1], version=manifest[arches[0]]['version'],
                host_sha256=host_sha, game_sha256=[manifest[a]['game_sha256'] for a in arches],
                party_intact=True, children_reaped=True, requested_rounds=args.rounds, fixture_nodelay=True,
                party_handoff=True, locked_fixture=args.locked_fixture,
                arena_launches=len(arenas), private_tickets=len(tickets),
                renewals=len(tickets)-2*len(arenas), public_tickets=0)


def verify_arena(work, arches, manifest, host_sha, tickets, private_match):
    for seat, (account, arch) in enumerate(zip(ACCOUNTS, arches)):
        game = read(work/account/'host.log')
        assert 'launcher room: opening the arena character select' in game
        assert f'melee_game-{arch}.so' in game
        assert 'DESYNC:' not in game
        # A long-lived private room renews its ticket. Every renewal must
        # belong to the same player, same room and same executable slice.
        requests = [t for t in tickets if t['player_id'] == 'user-'+account]
        assert len(requests) == 1 + game.count('yougame: room ticket renewed')
        expected = dict(exe_sha256=host_sha, game_sha256=manifest[arch]['game_sha256'],
                        version=manifest[arch]['version'])
        assert all(ticket['build'] == expected for ticket in requests)
        if private_match:
            assert 'matchmaking blocked:' not in game
            assert 'checksums agree through frame' in game
        if seat == 0:
            assert 'arena: user-CedarMac joined as ' in game
        else:
            assert 'arena: in the room as member ' in game


def fixture(args, work):
    state = fake_site.STATE = fake_site.State(None)
    events = []
    state.log = lambda **event: events.append(event)
    state.users = {'local-'+label.lower(): profile(label) for label in ACCOUNTS}
    with fake_site.Server(('127.0.0.1', 0), PrivateSite) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            return run(args, work, server, events)
        finally:
            server.shutdown()
            thread.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probes', type=Path)
    parser.add_argument('--app', type=Path, default=ROOT/'build-mac-universal/MeleeUnlocked.app')
    parser.add_argument('--reverse', action='store_true')
    parser.add_argument('--private-match', action='store_true')
    parser.add_argument('--restart-party', action='store_true',
                        help='Launch a second fresh arena in the same party after both games close')
    parser.add_argument('--locked-fixture', action='store_true',
                        help='Test cancellation and admission with a built-in local fixture marker')
    parser.add_argument('--case', type=int, default=0, help='Controller script number')
    parser.add_argument('--count', type=int, default=1, help='Sequential private pairs, alternating host CPU')
    parser.add_argument('--repeat', type=int, nargs='+', help='Repeat case IDs with their original host CPUs')
    parser.add_argument('--rematch', action='store_true', help='Allow time for a complete second game')
    parser.add_argument('--rounds', type=int, choices=range(1, 9), default=0,
                        help='Leave the arena at character select after this many completed games')
    parser.add_argument('--trace-pads', action='store_true')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Assertions are required')
    try:
        plan = schedule(args.case, args.count, args.reverse, args.repeat)
    except ValueError as error:
        parser.error(str(error))
    if not args.private_match and (args.case or args.count != 1 or args.rematch or args.trace_pads or
                                   args.rounds or args.repeat):
        parser.error('Match options require --private-match')
    if args.rounds == 1 and args.rematch:
        parser.error('--rematch needs at least two rounds')
    if args.restart_party and not (args.rounds and args.trace_pads):
        parser.error('--restart-party needs --rounds and --trace-pads')
    args.rematch |= args.rounds >= 2
    root = Path(tempfile.mkdtemp(prefix='arena-')).resolve()
    print('Isolated logs', root, flush=True)
    signatures = set()
    failed = 0
    for case, reverse in plan:
        between_pairs(root)
        pair = argparse.Namespace(**vars(args))
        pair.case = case
        pair.reverse = reverse
        work = root/f'case-{pair.case:04d}'
        work.mkdir(mode=0o700)
        try:
            row = fixture(pair, work)
        except Exception as error:
            # Keep a receipt even when the fixture cannot finish validating
            # the handoff. Never continue after an isolation or cleanup error.
            failed_row = dict(case=case, host='x86_64' if reverse else 'arm64',
                              guest='arm64' if reverse else 'x86_64', status='aborted',
                              party_handoff=False, error=type(error).__name__)
            with (root/'results.jsonl').open('a') as output:
                print(json.dumps(failed_row), file=output)
            raise
        row.update(case=pair.case, status='pass', repeated_profile=bool(args.repeat))
        if pair.private_match:
            try:
                if args.trace_pads:
                    row.update(inspect_party(work, pair.case, args.rematch, row))
                else:
                    row.update(summarize(work, pair.case, args.rematch))
                    check_rounds(work, row, args.rounds)
                signature = row['games'][0]['controls_sha256']
                if signature in signatures:
                    raise ValueError('Duplicate realized controller sequence')
                signatures.add(signature)
                if row.get('strict_replay_equality') is False:
                    row.update(status='fail', error='Different replay events recorded in diagnostics')
                    failed += 1
                elif row.get('strict_trace_equality') is False:
                    row.update(status='fail', error='Trace disagreement in trailing frames')
                    failed += 1
            except ValueError as error:
                row.update(status='fail', error=str(error))
                failed += 1
        with (root/'results.jsonl').open('a') as output:
            print(json.dumps(row), file=output)
        count = row.get('completed_games', 0) + row.get('second_launch', {}).get('completed_games', 0)
        print(row['status'].upper(), pair.case, row['host'], row['guest'],
              count, 'completed', row.get('error', ''), flush=True)
    if failed:
        raise SystemExit(f'{failed} private checks failed')


if __name__ == '__main__':
    main()
