"""The Qt launcher's offscreen smoke test.

Usage: linux_launcher_pages_test.py <built MeleeUnlocked> [--yougame <fake_site.py>] [evidence folder]

Copies the launcher into a fixture folder, runs `MeleeUnlocked --screenshot-pages` with QT_QPA_PLATFORM=offscreen
and MELEE_LAUNCHER_TEST=1, and checks that every page drew at scale 1 and 2. Without --yougame the lobby is the
preview (lobbypreview=1). With --yougame it starts tools/yougame_fake/fake_site.py on a free port, signs in by code
against it and checks the signed-in lobby (you, the friends, the public room). Nothing reaches the real YouGame or
GitHub: the updater is pointed at a closed local port. Never point this at the real service.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

args = sys.argv[1:]
if not args:
    sys.exit(__doc__)
launcher = Path(args.pop(0)).resolve()
fake = None
if args[:1] == ['--yougame']:
    args.pop(0)
    fake = Path(args.pop(0)).resolve()
evidence = Path(args[0]).resolve() if args else None


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


with tempfile.TemporaryDirectory(prefix='mu-pages-') as tmp:
    root = Path(tmp)
    folder = root / 'Melee Unlocked'
    folder.mkdir()
    shutil.copy2(launcher, folder / 'MeleeUnlocked')
    ini = ['skinsize=1264,711', 'kept-unknown=1']
    if not fake:
        ini.append('lobbypreview=1')
    (folder / 'launcher.ini').write_text('\n'.join(ini) + '\n')
    shots = root / 'shots'
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', MELEE_LAUNCHER_TEST='1',
               MELEE_UPDATER_TEST_BASE=f'http://127.0.0.1:{free_port()}', HOME=str(root / 'home'),
               XDG_DATA_HOME=str(root / 'home/.local/share'), XDG_CONFIG_HOME=str(root / 'home/.config'),
               XDG_CACHE_HOME=str(root / 'home/.cache'))
    env.pop('MELEE_LAUNCHER_TEST_NO_API', None)
    site = None
    if fake:
        port = free_port()
        site = subprocess.Popen([sys.executable, '-I', str(fake), '--port', str(port)],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        for _ in range(50):
            try:
                socket.create_connection(('127.0.0.1', port), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
        env.update(MELEE_YOUGAME_SITE=f'http://127.0.0.1:{port}', MELEE_LAUNCHER_TEST_SIGNIN='1')
    else:
        env['MELEE_LAUNCHER_TEST_NO_API'] = '1'
        env['MELEE_YOUGAME_SITE'] = f'http://127.0.0.1:{free_port()}'   # never the real YouGame, even signed out
    try:
        run = subprocess.run([str(folder / 'MeleeUnlocked'), '--screenshot-pages', str(shots)], env=env,
                             capture_output=True, text=True, timeout=120)
    finally:
        if site:
            site.terminate()
            site.wait(5)
    summary_file = shots / 'summary.json'
    if not summary_file.exists():
        sys.exit(f'no summary (exit {run.returncode}):\n{run.stdout}\n{run.stderr}')
    summary = json.loads(summary_file.read_text())
    if evidence:
        evidence.mkdir(parents=True, exist_ok=True)
        for f in shots.iterdir():
            shutil.copy2(f, evidence / f.name)
    problems = []
    names = [p['name'] for p in summary['pages']]
    if names != ['play', 'spectate', 'game', 'replays', 'mods', 'build', 'leaderboard']:
        problems.append(f'pages: {names}')
    for p in summary['pages']:
        for key in ('colours', 'colours@2x'):
            if p.get(key, 0) < 12:
                problems.append(f'{p["name"]} {key}: {p.get(key)} (blank?)')
        for scale in (1, 2):
            if not (shots / f'{p["name"]}@{scale}x.png').exists():
                problems.append(f'{p["name"]}@{scale}x.png missing')
    lobby, yg = summary['lobby'], summary['yougame']
    if fake:
        if not yg['signed_in'] or yg['name'] != 'LINUXTESTER':
            problems.append(f'not signed in as the stand-in player: {yg}')
        if not lobby['me_known'] or lobby['players'] < 2 or lobby['rooms'] < 1:
            problems.append(f'signed-in lobby: {lobby}')
    elif not lobby['preview'] or lobby['rooms'] < 1:
        problems.append(f'preview lobby: {lobby}')
    if 'kept-unknown=1' not in (folder / 'launcher.ini').read_text():
        problems.append('launcher.ini lost an unknown line')
    if run.returncode != 0:
        problems.append(f'exit {run.returncode}')
    if problems:
        sys.exit('\n'.join(problems) + f'\n{json.dumps(summary, indent=1)}\n{run.stderr[-3000:]}')
    print(f'linux launcher pages ({"YouGame stand-in" if fake else "preview"}): ok, '
          f'{len(names)} pages at 1x and 2x, lobby {lobby["players"]} players {lobby["rooms"]} rooms')
