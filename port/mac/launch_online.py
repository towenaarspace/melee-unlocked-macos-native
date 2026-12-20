"""Two isolated mock accounts, real HTTP and WebSockets, native setup validation.
Build launch_online.cpp as a dylib with C++17, MU_SQUAD=1 and -Iport/third_party.
Run with the dylib path and optionally --probe PATH to the headless lobby probe.
Replay a failed combination with --case ID. No external service address is accepted.
"""
import argparse
import base64
import ctypes
import hashlib
import http.client
import json
import os
from pathlib import Path
import random
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import ExitStack

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tools/yougame_fake'))
import fake_site
from fake_lobby import fresh_rules, RANDOM_STAGES
from test_fake_watch import send, receive

SEED = 0x98125
ACCOUNTS = ('MapleMac', 'CedarMac')


class PrivateFixture(fake_site.Handler):
    # The default fixture has one device user. Give each sequential approval its own
    # identity, retaining the fixture's normal expiry, restore and revocation paths.
    def route(self, method, path, query, headers, body):
        status, reply = super().route(method, path, query, headers, body)
        if path == '/oauth/token' and status == 200:
            with fake_site.STATE.lock:
                user = fake_site.STATE.users[reply['access_token']]
                if user['id'] == 'user-linux':
                    user.update(profile(self.server.pending))
        return status, reply

    def handle(self):
        self.request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        super().handle()


def profile(label):
    return dict(id='user-'+label, name=label, email=label+'@example.test', code=label.upper())


def request(address, token, path, data=None):
    conn = http.client.HTTPConnection(*address, timeout=5)
    try:
        conn.request('POST' if data else 'GET', path, json.dumps(data) if data else None,
                     {'Authorization': 'Bearer '+token, 'Content-Type': 'application/json'})
        response = conn.getresponse()
        assert response.status == 200, (path, response.status)
        return json.loads(response.read())
    finally:
        conn.close()


def environment(home, address):
    directory = home/'game'
    directory.mkdir(exist_ok=True)
    sender = home/'curl'
    sender.write_text('#!/bin/sh\nexit 77\n')
    sender.chmod(0o700)
    env = dict(HOME=str(home), TMPDIR=str(home), SDL_AUDIODRIVER='dummy', SDL_MAC_BACKGROUND_APP='1',
               MELEE_NO_GC_ADAPTER='1', PATH=str(home)+':/usr/bin:/bin:/usr/sbin:/sbin',
               MELEE_LAUNCHER_TEST='1', MELEE_LAUNCHER_TEST_SCRIPT='1', MELEE_LAUNCHER_TEST_NO_API='1',
               MELEE_YOUGAME_SITE='http://127.0.0.1:'+str(address[1]), LANG='en_US.UTF-8')
    return directory, env


def check_profile(home):
    for ini in home.rglob('launcher.ini'):
        assert not any('/'+folder+'/' in ini.read_text() for folder in ('Downloads', 'Desktop', 'Documents'))


def launcher(probe, home, address, commands):
    directory, env = environment(home, address)
    result = subprocess.run([probe, directory, *commands], cwd=home, env=env, timeout=90,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert result.returncode == 0 and b'slippi: logged in as' not in result.stdout, commands
    check_profile(home)


def party(address, programs):
    # A slow join and an idle chat must both outlast the upgrade read timeout.
    disc = Path(os.environ['MELEE_CHECK_DISC']).resolve()
    assert not {'Desktop', 'Documents', 'Downloads'}.intersection(disc.parts) and disc.is_file()
    with ExitStack() as stack:
        def start(slot, code):
            home = Path(stack.enter_context(tempfile.TemporaryDirectory()))
            directory, env = environment(home, address)
            env.update(MELEE_CHECK_DISC=str(disc), MELEE_LAUNCHER_TEST_ROOM_PORT=str(address[1]),
                       MELEE_LAUNCHER_TEST_ROOM_ID=ACCOUNTS[slot].lower())
            log = home/'party.log'
            output = stack.enter_context(log.open('wb'))
            proc = subprocess.Popen([programs[slot].resolve(), directory, code], cwd=home, env=env,
                                    stdout=output, stderr=subprocess.STDOUT)
            def stop():
                if proc.poll() is None:
                    proc.kill()
                proc.wait()
                check_profile(home)
                assert b'slippi: logged in as' not in log.read_bytes()
            stack.callback(stop)
            return proc, log

        host, log = start(0, 'host')
        for _ in range(200):
            room = re.search(r'^ROOM ([a-z0-9]+)$', log.read_text(), re.M)
            if room or host.poll() is not None:
                break
            time.sleep(.1)
        assert room, 'host did not connect'
        time.sleep(2)
        guest, other = start(1, room[1])
        for proc, output in ((guest, other), (host, log)):
            assert proc.wait(timeout=45) == 0, 'party process failed'
            assert 'PASS peer chat' in output.read_text()
        assert 'PASS guest left' in log.read_text()
        print('PASS delayed join, idle bilingual chat and leave, host', programs[0].name, flush=True)


def join(stack, address, token, room, seats):
    ticket = request(address, token, '/api/multiplayer/ticket',
                     dict(queue='private', room=room, players=seats,
                          lobby=dict(compatibility='friends-lobby-2:mac-test', seats=seats)))
    assert ticket['queue'] == 'private' and ticket['room'] == room
    sock = stack.enter_context(socket.create_connection(address, timeout=5))
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    key = base64.b64encode(os.urandom(16)).decode()
    sock.sendall((f"GET /room/{room}?ticket={ticket['ticket']} HTTP/1.1\r\n"
                  f"Host: 127.0.0.1:{address[1]}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                  f"Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: {key}\r\n\r\n").encode())
    response = bytearray()
    while not response.endswith(b'\r\n\r\n'):
        chunk = sock.recv(1)
        assert chunk and len(response) < 4096
        response.extend(chunk)
    assert response.startswith(b'HTTP/1.1 101 ')
    welcome = receive(sock)
    assert welcome['t'] == 'welcome' and welcome['me'] == 'c-'+ticket['player']['id']
    assert len(welcome['muLobby']['seats']) == seats
    return sock, welcome


def lobby(op, **fields):
    return dict(t='yg.mu.lobby', v=1, op=op, **fields)


def both(peers, kind='state'):
    one, two = map(receive, peers)
    assert one == two and one.get('op', one['t']) == kind and not one.get('error')
    return one


def inputs(number):
    # The ordered fighter and colour pairs distinguish all 4096 matches.
    a, b, colour = number % 26, number // 26 % 26, number // 676
    rng = random.Random(SEED + number)
    return dict(picks=[dict(char=a, color=colour % 6, team=0),
                       dict(char=b, color=(rng.randrange(3) + 3*(colour//6)) % 6, team=0)],
                rules=dict(fresh_rules(), stocks=1+number % 9, minutes=number//9 % 16,
                           pause=bool(number & 8), friendlyFire=bool(number & 32)),
                delay=1+rng.randrange(9), stage=rng.choice(RANDOM_STAGES),
                seats=4 if number & 1 else 6, reverse=bool(number & 2))


def exercise(peers, ids, state, spec, native):
    for i, pick in enumerate(spec['picks']):
        send(peers[i], lobby('pick', seat=i, **pick))
        state = both(peers)
        assert state['seats'][i]['pick'] == pick
    send(peers[0], lobby('rules', rules=spec['rules'], mode='ffa', rev=state['rev']))
    current = both(peers)
    assert current['rules'] == spec['rules'] and current['rev'] == state['rev']+1
    send(peers[0], lobby('start', stage=spec['stage'], inputDelay=spec['delay'], rev=current['rev']))
    setup = both(peers, 'setup')
    assert setup['stage'] == spec['stage'] and setup['inputDelay'] == spec['delay']
    assert setup['rules'] == spec['rules'] and [s['id'] for s in setup['seats']] == ids
    for i, seat in enumerate(setup['seats']):
        assert seat['port'] == i and all(seat[k] == v for k, v in spec['picks'][i].items())
    rc = native(json.dumps(setup).encode(), *(p.encode() for p in ids))
    assert rc == 0, ('native plan', rc)
    active = both(peers)
    assert active['setup'] and active['rev'] == setup['rev']
    ranking = ids[::-1] if spec['rules']['pause'] else ids
    send(peers[1], dict(t='finish', matchId=setup['matchId'], ranking=ranking, setup=active['setup']))
    result = both(peers, 'result')
    assert result['matchId'] == setup['matchId'] and result['ranking'] == ranking
    fresh = both(peers)
    assert fresh['setup'] is None and fresh['rev'] == active['rev']+1
    return fresh


def series(address, tokens, native, cases, seen):
    seats, reverse = cases[0][1]['seats'], cases[0][1]['reverse']
    room = 'macprivate'+str(cases[0][0])
    with ExitStack() as stack:
        pair = [join(stack, address, tokens[n], room, seats) for n in ((1, 0) if reverse else (0, 1))]
        peers = [p[0] for p in pair]
        ids = [p[1]['me'] for p in pair]
        assert len(set(ids)) == 2 and receive(peers[0])['t'] == 'join'
        state = receive(peers[0])
        assert state == pair[1][1]['muLobby'] and state['host'] == 0
        for i in range(2):
            send(peers[i], lobby('hello', settingsDigest='settings', cardDigest='card'))
            state = both(peers)
            assert state['seats'][i]['ready']
            message = dict(kind='mu-chat', body=['こんにちは', 'مرحبا'][i]+room)
            send(peers[i], dict(t='msg', to=ids[1-i], d=message))
            assert receive(peers[1-i]) == dict(t='msg', **{'from': ids[i]}, d=message)
        for case, spec in cases:
            digest = hashlib.sha256(json.dumps(spec, sort_keys=True).encode()).hexdigest()
            assert digest not in seen
            try:
                state = exercise(peers, ids, state, spec, native)
            except Exception:
                print('Reproduce with --case', case, flush=True)
                raise
            seen.add(digest)
        peers[0].shutdown(socket.SHUT_RDWR)
        after = receive(peers[1])
        assert after['host'] == 1 and after['seats'][0]['kind'] == 'open'
        assert after['seats'][1]['id'] == ids[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('--probe', type=Path)
    parser.add_argument('--peer-probe', type=Path, help='Other launcher slice for the second profile')
    parser.add_argument('--party', type=Path, nargs=2, help='Two native party probes. Test both host orders.')
    parser.add_argument('--case', type=int, choices=range(4096), metavar='ID')
    args = parser.parse_args()
    if args.peer_probe and not args.probe:
        parser.error('--peer-probe requires --probe')
    if not __debug__:
        raise RuntimeError('Assertions are required')
    native = ctypes.CDLL(str(args.library.resolve())).check_online_pair
    native.argtypes = [ctypes.c_char_p]*3
    seen = set()
    state = fake_site.STATE = fake_site.State(None)
    state.lobby_seats = 'six'
    random.seed(SEED)
    events = []
    state.log = lambda route, **fields: events.append(route) if route.startswith('device-') else None
    with ExitStack() as stack:
        server = stack.enter_context(fake_site.Server(('127.0.0.1', 0), PrivateFixture))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.shutdown)
        address = server.server_address
        if args.party:
            party(address, args.party)
            party(address, args.party[::-1])
        homes, tokens = [], []
        for name, probe in zip(ACCOUNTS, (args.probe, args.peer_probe or args.probe)):
            if probe:
                home = Path(stack.enter_context(tempfile.TemporaryDirectory()))
                homes.append((home, probe))
                server.pending = name
                launcher(probe.resolve(), home, address, ['signin', 'lists'])
                launcher(probe.resolve(), home, address, ['restore', 'lists'])
                token, = [k for k, v in state.users.items() if v['name'] == name]
            else:
                token = 'local-'+name
                state.users[token] = profile(name)
            assert request(address, token, '/api/multiplayer/code')['code'] == name.upper()
            tokens.append(token)
        print('Local profiles', *ACCOUNTS, 'launcher checks', bool(args.probe), flush=True)
        planned = [args.case] if args.case is not None else [(i*769+SEED)%4096 for i in range(4096)]
        groups = 0
        for mode in range(4):
            cases = [(n, inputs(n)) for n in planned if n%4 == mode]
            for offset in range(0, len(cases), 32):
                series(address, tokens, native, cases[offset:offset+32], seen)
                groups += 1
        assert len(seen) == len(planned)
        for home, probe in homes:
            launcher(probe.resolve(), home, address, ['restore', 'signout'])
        if homes:
            assert not state.users and events.count('device-revoke') == 2, (len(state.users), events)
        print(json.dumps(dict(seed=SEED, distinct=len(seen), rooms=groups, plan_checks=2*len(seen),
                              fingerprints=hashlib.sha256(''.join(sorted(seen)).encode()).hexdigest(),
                              transport='loopback', launcher=bool(homes), revocations=events.count('device-revoke'),
                              passed=True)))


if __name__ == '__main__':
    main()
