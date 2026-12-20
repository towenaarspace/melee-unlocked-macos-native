"""Run the Windows YouGame Friends menu script on two isolated Mac game processes."""
# SPDX-License-Identifier: GPL-2.0-or-later
import concurrent.futures
import json
from pathlib import Path
import re
import subprocess
import sys
import threading

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT/'port/mac'))
from launch_offscreen import LOOPBACK
from launch_online import check_profile, fake_site
import fake_bridge
import check_full as check


class FriendsOnly(fake_site.Handler):
    def route(self, method, path, query, headers, body):
        if path == '/api/multiplayer/ticket':
            data = json.loads(body)
            if data.get('queue') != 'private' or data.get('public') or data.get('ranked'):
                return 403, {'error': 'Only private rooms are supported'}
        return super().route(method, path, query, headers, body)


def play(seat, invite):
    player = fake_bridge.PLAYERS[seat]
    work, env, args = check.isolation('friends-' + str(seat))
    env.update(YOUGAME_BRIDGE=fake_bridge.serve(player), YOUGAME_TOKEN=player.token,
               MELEE_YOUGAME_LAUNCHER='1', MELEE_TEST_YOUGAME_OPEN='1')
    # The old two-player script opens a separate lobby per player on current builds.
    # Host through the real Friends menu. Guest follows the same route as an accepted invite.
    windows = (ROOT/'port/scripts/yougame_friends_bot.txt').read_text()
    menu, match = windows.split('\n@match\n')
    # Keep the menu navigation, then time fighter selection for two lobby seats.
    menu = ''.join(line for line in menu.splitlines(keepends=True)
                   if line.split() and line.split()[0].isdigit() and int(line.split()[0]) < 840) if not seat else ''
    if seat:
        env['MELEE_TEST_FRIENDS_LOBBY'] = 'file:' + str(invite)
    controls = '1100 sx=61 sy=127\n1117\n1140 A\n1150\n1300 START\n1310\n1500 START\n1510\n'
    (work/'inputs.txt').write_text(menu + controls + '@match\n' + match)
    (work/'settings.ini').write_text('startup 0\nvolume 0\nscale 1\n')
    args.extend(['--frames', '3600', '--script', str(work/'inputs.txt'),
                 '--no-music', '--load-settings', '--time-base', '1', '--allow-matchmaking'])
    rc = check.checked_run(['/usr/bin/sandbox-exec', '-p', LOOPBACK, *args], work, env, timeout=165)
    check_profile(work)
    log = (work/'host.log').read_text(errors='replace')
    frames = [int(f) for f in re.findall(r'online frame (\d+) wall', log)]
    checksums = re.findall(r'checksums agree through frame (\d+) \((\d+) compared, (\d+) mismatched\)', log)
    result = dict(seat=seat, exit=rc, signed_in='yougame: signed in as' in log,
                  opponent='YouGame opponent found' in log, online_frames=max(frames, default=0),
                  compared=int(checksums[-1][1]) if checksums else 0,
                  clean=all(int(c[2]) == 0 for c in checksums) and 'DESYNC:' not in log and 'mm.slippi.gg' not in log)
    print(json.dumps(result), flush=True)
    return (not rc and result['signed_in'] and result['opponent'] and result['online_frames'] > 600
            and result['compared'] > 0 and result['clean'])


if __name__ == '__main__':
    check.BUILD = check.build_dir()
    check.EXE = check.BUILD/'MeleeUnlocked.app/Contents/MacOS/MeleeUnlocked'
    check.check_development_build()
    disc = Path(check.DISC).resolve(strict=True)
    check.DISC = str(disc)
    if not disc.is_file() or disc.stat().st_nlink != 1 or {'Desktop','Documents','Downloads'}.intersection(disc.parts):
        sys.exit('Set MELEE_CHECK_DISC to an isolated local image')
    count = subprocess.run(['/usr/bin/pgrep','-x','MeleeUnlocked'], capture_output=True)
    if count.returncode not in (0,1) or len(count.stdout.splitlines()) > 6:
        sys.exit('Cannot reserve two game slots')
    events = []
    fake_site.STATE = fake_site.State(None)
    invite, _, _ = check.isolation('friends-invite')
    invite = invite/'room'

    def record(**event):
        events.append(event)
        if event.get('route') == 'room-open' and event.get('seats') == 1 and not invite.exists():
            temp = invite.with_suffix('.tmp')
            temp.write_text(event['room'])
            temp.replace(invite)

    fake_site.STATE.log = record
    with fake_site.Server(('127.0.0.1', 0), FriendsOnly) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            site = f'http://127.0.0.1:{server.server_address[1]}'
            for name in ('maplemac','cedarmac'):
                fake_bridge.PLAYERS.append(fake_bridge.Player(site, name+'@example.test'))
            with concurrent.futures.ThreadPoolExecutor(2) as pool:
                results = list(pool.map(play, [0,1], [invite,invite]))
        finally:
            server.shutdown()
    tickets = [e for e in events if e.get('route') == 'ticket']
    candidates = sum(e.get('route') == 'room-cand' for e in events)
    print('Private tickets', len(tickets), 'candidates', candidates)
    if not all(results) or len({e['user'] for e in tickets}) != 2 or candidates < 2:
        sys.exit(1)
