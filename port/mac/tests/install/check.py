"""Exercise existing, verified local packages in a disposable Mac profile without showing a window."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from local_archive import contents, verify_zip, digest
from launch_online import environment
from launch_offscreen import records

OFFLINE = '(version 1)(allow default)(deny network-outbound (remote ip "*:*") )'
PROTECTED = {'Desktop', 'Downloads', 'Documents'}


def require(value, reason):
    if not value:
        raise RuntimeError(reason)


def verify(path, expected):
    path = path.resolve()
    require(not PROTECTED.intersection(path.parts) and path.is_file() and path.stat().st_nlink == 1,
            'Use one local ZIP outside protected directories')
    require(re.fullmatch('[a-f0-9]{64}', expected) and digest(path) == expected, 'ZIP checksum mismatch')
    verify_zip(path, 'MeleeUnlocked.app')
    return path


def check_profile(home):
    for ini in home.rglob('launcher.ini'):
        require(not any('/'+name+'/' in ini.read_text() for name in PROTECTED), 'Unsafe profile path')
    for log in home.rglob('*.log'):
        require(b'slippi: logged in as' not in log.read_bytes(), 'Unexpected login')


def launch(app, home, arch, step, disc):
    _, env = environment(home, ('127.0.0.1', 1))
    env.update(CFFIXED_USER_HOME=str(home), ROSETTA_ADVERTISE_AVX='1')
    support = home/'Library/Application Support/Melee Unlocked'
    game = support/'User/Slippi'
    macos = app/'Contents/MacOS'
    dest = home/step
    dest.mkdir()
    require(env['SDL_AUDIODRIVER'] == 'dummy' and env['SDL_MAC_BACKGROUND_APP'] == '1', 'Unsafe audio setting')
    prefix = ['/usr/bin/sandbox-exec', '-p', OFFLINE, '/usr/bin/arch', '-'+arch]
    with (dest/'launcher.log').open('wb') as log:
        proc = subprocess.run([*prefix, macos/'MeleeUnlockedLauncher', '--screenshot-pages', dest],
                       cwd=home, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=180)
    if proc.returncode:
        check_profile(home)
        print((dest/'launcher.log').read_text(errors='replace')[-1000:])
        proc.check_returncode()
    check_profile(home)
    pages = records(dest, 'mac')
    env['YOUGAME_STDIO'] = '1'
    args = [*prefix, macos/'MeleeUnlocked', '--iso', disc, '--headless', '--volume', '0', '--no-music',
            '--user-dir', game, '--card-dir', support/'User/GC/CardA', '--replay-dir', support/'Replays',
            '--log-file', dest/'host.log', '--shader-cache', game/'shaders', '--frames', '1800',
            '--fast', '--vanilla-game', '--vanilla-only', '--time-base', '0', '--rng-seed', '0x12345678',
            '--state-digest', dest/'state.csv']
    n = subprocess.run(['/usr/bin/pgrep', '-x', 'MeleeUnlocked'], capture_output=True)
    require(n.returncode in (0, 1) and len(n.stdout.splitlines()) < 8, 'Game instance limit')
    with (dest/'game.log').open('wb') as log, subprocess.Popen(
            args, cwd=home, env=env, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT) as child:
        try:
            result = child.wait(timeout=180)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()
            raise
        require(result == 0, f'Game exited {result}')
    check_profile(home)
    host = (dest/'host.log').read_text(errors='replace')
    decisions = re.findall(r'memory-card boot auto-confirm decision (5|7)', host)
    require(decisions == (['5', '7'] if step == 'fresh' else []), f'{step} unexpected card prompts {decisions}')
    saves = [p for p in (support/'User/GC/CardA/VanillaOnly').glob('*.gci') if p.is_file() and p.name.startswith('GALE01')]
    require(saves and all(p.stat().st_size for p in saves), 'No card save')
    require(len((dest/'state.csv').read_bytes().splitlines()) >= 1800, 'Game exited before the test finished')
    return dict(phase=step, pages=len(pages), confirmations=decisions, save_files=len(saves),
                frames=1800, save_names=sorted(p.relative_to(support).as_posix() for p in saves))


def run(arch, old, new, disc):
    with tempfile.TemporaryDirectory(prefix='mu-install-') as directory:
        root = Path(directory)
        home = root/'Local Player'
        folder = home/'Applications'
        folder.mkdir(parents=True)
        app = folder/'MeleeUnlocked.app'
        support = home/'Library/Application Support/Melee Unlocked'
        require(not support.exists(), 'Profile is not clean')
        history = []
        for i, (archive, phases) in enumerate([(old, ['fresh']), (new, ['upgrade', 'relaunch'])]):
            if i:
                app.rename(root/'previous.app')
            subprocess.run(['/usr/bin/ditto', '-x', '-k', archive, folder], check=True)
            info = plistlib.loads((app/'Contents/Info.plist').read_bytes())
            require(info['CFBundleIdentifier'] == 'co.yougame.meleeunlocked' and
                    info['CFBundleExecutable'] == 'MeleeUnlockedLauncher', 'Incorrect launcher entry')
            require(info['CFBundleShortVersionString'] == ('1.0.98' if not i else '1.1.0'), 'Incorrect version')
            subprocess.run(['/usr/bin/codesign','--verify','--deep','--strict',app], check=True)
            baseline = contents(app)
            for phase in phases:
                old_saves = {support/name: digest(support/name) for name in history[0]['save_names']} if history else {}
                result = launch(app, home, arch, phase, disc)
                for path, old_digest in old_saves.items():
                    require(path.exists() and (digest(path) == old_digest or any(
                        digest(backup) == old_digest for backup in (path.parent/'Backups').glob(path.stem+'.*.gci'))),
                        'Previous save data missing from active card and backups')
                if not history:
                    marker = support/'Replays'/'Keep my replays.txt'
                    marker.write_text('fixture')
                    preference = support/'launcher.ini'
                    with preference.open('a') as f:
                        f.write('\nmacstyle=1\n')
                require('macstyle=1' in preference.read_text().splitlines(), 'Launcher preference lost')
                require(marker.read_text() == 'fixture', 'Replay folder lost')
                require(result['save_names'] == (history[0] if history else result)['save_names'], f'Memory card changed {result}')
                result['version'] = info['CFBundleShortVersionString']
                history.append(result)
                print(arch, json.dumps(result), flush=True)
            check_profile(home)
            require(contents(app) == baseline, 'Running the app changed its bundle')
        data = contents(support)
        app.rename(root/'removed.app')
        require(not app.exists() and contents(support) == data, 'Removing the app changed user data')
        return dict(arch=arch, history=history, app_unchanged=True, remove_kept_files=len(data),
                    temporary_home=True, native_pages_only=True, visible_windows=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--previous-sha256', required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--candidate-sha256', required=True)
    parser.add_argument('--arch', choices=['arm64', 'x86_64'], required=True)
    args = parser.parse_args()
    disc = Path(os.environ['MELEE_CHECK_DISC']).resolve()
    require(not PROTECTED.intersection(disc.parts) and disc.is_file(), 'Use a safe local test image')
    old = verify(args.previous, args.previous_sha256)
    new = verify(args.candidate, args.candidate_sha256)
    print(json.dumps(run(args.arch, old, new, disc)))
