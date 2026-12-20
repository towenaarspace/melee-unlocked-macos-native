"""Render Mac launcher pages without showing windows. Pass --app to test an extracted universal ZIP."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import threading

import check_full as check
from build_full import ARCH
from launch_online import fake_site, check_profile, environment

LOOPBACK = '''(version 1)
(allow default)
(deny network*)
(allow network-bind network-inbound (local ip "localhost:*"))
(allow network-outbound (remote ip "localhost:*"))'''
PAGES = {'play', 'spectate', 'game', 'replays', 'mods', 'build'}


def records(work, style):
    if style != 'mac':
        raise ValueError('Expected the native Mac launcher')
    expected = PAGES | {'report'}
    captures = {}
    for name in sorted(expected):
        src = (work/f'{name}.png').read_bytes()
        if len(src) < 4096 or not src.startswith(b'\x89PNG\r\n\x1a\n') or not src.endswith(b'IEND\xaeB\x60\x82'):
            raise RuntimeError(f'Invalid capture for {name}')
        width, height = struct.unpack_from('>II', src, 16)
        if width < 640 or height < 360:
            raise RuntimeError(f'Unexpected capture size for {name}')
        captures[name] = dict(width=width, height=height, sha256=hashlib.sha256(src).hexdigest())
    if len({c['sha256'] for c in captures.values()}) != len(expected):
        raise RuntimeError('Two pages rendered the same content')
    (work/'captures.json').write_text(json.dumps(captures, indent=2)+'\n')
    return captures


def capture(app, style, saved_disc=None):
    label = f'extracted-mac-{ARCH}' if app else 'native-offscreen-'+ARCH
    if saved_disc:
        saved_disc = saved_disc.resolve(strict=True)
        if not saved_disc.is_file() or {'Desktop', 'Downloads', 'Documents'}.intersection(saved_disc.parts):
            raise ValueError('Use a native style and a safe local ISO')
        label += '-saved'
    work, _, _ = check.isolation(label)
    with tempfile.TemporaryDirectory() as temp, fake_site.Server(('127.0.0.1', 0), fake_site.Handler) as server:
        home = Path(temp)
        if saved_disc:
            ini = home/'Library/Application Support/Melee Unlocked/launcher.ini'
            ini.parent.mkdir(parents=True)
            ini.write_text(f'iso={saved_disc}\n')
        fake_site.STATE = fake_site.State(None)
        fake_site.STATE.log = lambda **fields: None
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            _, env = environment(home, server.server_address)
            env.update(MELEE_LAUNCHER_TEST_SIGNIN='1', ROSETTA_ADVERTISE_AVX='1', CFFIXED_USER_HOME=str(home))
            macos = app/'Contents/MacOS' if app else check.build_dir()
            cmd = [macos/'MeleeUnlockedLauncher', '--screenshot-pages', work]
            cmd = ['/usr/bin/sandbox-exec', '-p', LOOPBACK, '/usr/bin/arch', '-'+ARCH, *cmd]
            with (work/'launcher.log').open('wb') as out:
                subprocess.run(cmd, cwd=home, env=env, stdout=out, stderr=subprocess.STDOUT, check=True, timeout=180)
            check_profile(home)
            for path in [work/'launcher.log', *home.rglob('*.log')]:
                if b'slippi: logged in as' in path.read_bytes():
                    raise RuntimeError('Unexpected login in test profile')
            expected = 'play' if saved_disc else 'game'
            if f'Initial launcher page: {expected}' not in (work/'launcher.log').read_text(errors='replace').splitlines():
                raise RuntimeError(f'Expected native launcher to open on {expected}')
            rendered = records(work, style)
            print(ARCH, 'PASS', style, len(rendered), 'offscreen page captures', flush=True)
            return rendered
        finally:
            server.shutdown()
            thread.join(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path)
    parser.add_argument('--style', choices=['mac'], default='mac')
    parser.add_argument('--saved-disc', type=Path, help='Check native startup with a valid saved ISO')
    args = parser.parse_args()
    if args.app:
        check.use_universal(args.app, ARCH)
    capture(args.app.resolve() if args.app else None, args.style, args.saved_disc)


if __name__ == '__main__':
    main()
