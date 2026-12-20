"""Test the local controls without starting the app or contacting any service.

Run after build_probe.sh with its executable path as the argument. Append
--layout <new-folder> <quick|localized|all|language-code|widgets|embedded> for detached native layouts.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]


def run(probe, args):
    with tempfile.TemporaryDirectory(prefix="MU controls ") as temp:
        home = Path(temp)
        contents = home/'Fixture.app/Contents'
        program = contents/'MacOS/probe'
        program.parent.mkdir(parents=True)
        shutil.copy2(probe, program)
        resources = contents/'Resources'
        resources.mkdir()
        version = (ROOT/'VERSION').read_text().strip()
        shutil.copyfile(ROOT/f'release/RELEASE_NOTES_{version}.md', resources/'RELEASE_NOTES.md')
        source = ROOT/'build-mac-universal/MeleeUnlocked.app/Contents/Resources'
        for folder in ('lang', 'ui'):
            shutil.copytree(source/folder, resources/folder)
        curl = home/'curl'
        curl.write_text('#!/bin/sh\ntouch "$HOME/unexpected-curl"\nexit 77\n')
        curl.chmod(0o700)
        env = dict(HOME=temp, TMPDIR=temp, PATH=temp+':/usr/bin:/bin:/usr/sbin:/sbin',
                   MELEE_LAUNCHER_TEST='1', MELEE_LAUNCHER_TEST_NO_API='1', MELEE_LAUNCHER_TEST_SCRIPT='1',
                   MELEE_LAUNCHER_TEST_LISTED_OLDER='1.0.99', MELEE_NO_GC_ADAPTER='1',
                   MELEE_UPDATER_TEST_BASE='http://127.0.0.1:1', MELEE_YOUGAME_SITE='http://127.0.0.1:1',
                   SDL_AUDIODRIVER='dummy', SDL_MAC_BACKGROUND_APP='1', LANG='en_US.UTF-8')
        result = subprocess.run([program, *args], cwd=temp, env=env, timeout=1200 if args[-1] == 'all' else 480)
        assert not (home/'unexpected-curl').exists()
        for ini in home.rglob('launcher.ini'):
            assert not any('/'+part+'/' in ini.read_text() for part in ('Desktop', 'Documents', 'Downloads'))
        result.check_returncode()


if __name__ == '__main__':
    args = ['--controls']
    if len(sys.argv) > 2:
        assert len(sys.argv) == 5 and sys.argv[2] == '--layout'
        dest = Path(sys.argv[3]).resolve()
        dest.mkdir(parents=True)
        args = ['--screenshot-pages', dest, '--offline-layout', sys.argv[4]]
    run(Path(sys.argv[1]).resolve(strict=True), args)
