"""Render the Swift launcher with a local account fixture and detached windows.
Usage: python3 -B port/mac/tests/release/run_screens.py <launcher-or-probe> <new-evidence-dir>
"""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT/'port/mac'))
from launch_online import check_profile, environment, fake_site

PAGES = {'play','spectate','game','replays','mods','build','report'}


def run(program, dest):
    dest.mkdir(parents=True)
    with fake_site.Server(('127.0.0.1', 0), fake_site.Handler) as server:
        fake_site.STATE = fake_site.State(None)
        fake_site.STATE.log = lambda **event: None
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as temp:
                home = Path(temp)
                _, env = environment(home, server.server_address)
                env.update(MELEE_LAUNCHER_TEST_SIGNIN='1', MELEE_UPDATER_TEST_BASE=env['MELEE_YOUGAME_SITE'])
                launcher = program
                if program.name == 'probe':
                    contents = home/'Fixture.app/Contents'
                    launcher = contents/'MacOS/probe'
                    launcher.parent.mkdir(parents=True)
                    shutil.copy2(program, launcher)
                    resources = ROOT/'build-mac-universal/MeleeUnlocked.app/Contents/Resources'
                    version = (ROOT/'VERSION').read_text().strip()
                    (contents/'Resources').mkdir()
                    shutil.copyfile(ROOT/f'release/RELEASE_NOTES_{version}.md', contents/'Resources/RELEASE_NOTES.md')
                    for folder in ('lang', 'ui'):
                        if (resources/folder).is_dir():
                            shutil.copytree(resources/folder, contents/'Resources'/folder)
                output = dest/'mac'
                command = [launcher, '--screenshot-pages', output]
                log = dest/'mac.log'
                with log.open('wb') as stream:
                    subprocess.run(command, cwd=temp, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                   check=True, timeout=65)
                check_profile(home)
                for path in (log, *home.rglob('*.log')):
                    assert b'slippi: logged in as' not in path.read_bytes().lower()
                assert {p.stem for p in output.glob('*.png')} == PAGES
                for png in output.glob('*.png'):
                    data = png.read_bytes()
                    assert data.startswith(b'\x89PNG\r\n\x1a\n') and struct.unpack_from('>II', data, 16) == (2360, 1520)
                    assert len(data) > 30000, f'Empty capture: {png}'
                print('mac', 'PASS', len(PAGES), 'detached native page captures', flush=True)
        finally:
            server.shutdown()


if __name__ == '__main__':
    run(Path(sys.argv[1]).resolve(strict=True), Path(sys.argv[2]).resolve())
