"""Run the update transaction on disposable folders. Trust decisions and app launch are simulated."""
from pathlib import Path
import os
import plistlib
import struct
import subprocess
import tempfile
import unittest
from zipfile import ZipFile

SCRIPT = Path(__file__).resolve().parents[2]/'update.sh'
FAT_HEADER = struct.pack('>12I', 0xcafebabe, 2, 0x01000007, 3, 4096, 2048, 12, 0x0100000c, 0, 8192, 2048, 12)

# Source the unmodified installer in a shell with fixture functions. No real
# application is opened or installed. ditto, plutil and filesystem moves are real.
HARNESS = r'''
set -eu
codesign() {
    if [ "$1" = -dv ]; then
        echo "TeamIdentifier=ABCDEF1234"
        return 0
    fi
    test "$1 $2 $3" = "--verify --deep --strict"
    case "$4" in
        *'anchor apple generic'*'co.yougame.meleeunlocked'*'ABCDEF1234'*'100.6.1.13'*) ;;
        *) exit 80 ;;
    esac
    test -f "$5/marker"
    test "$FAIL" != "sign-$(cat "$5/marker")"
}
spctl() {
    test "$1 $2 $3" = "--assess --type execute"
    test "$(cat "$4/marker")" = new
    test "$FAIL" != assessment
}
od() {
    echo "check $(basename "$5")" >>"$TRACE"
    test "$FAIL" != "thin-$(basename "$5")" && /usr/bin/od "$@"
}
open() {
    version=$(cat "$1/marker")
    echo "launch $version" >>"$TRACE"
    test "$FAIL" != "launch-$version"
}
mv() {
    if [ "$FAIL" = swap ] && [ "$1" = "$candidate" ]; then return 1; fi
    /bin/mv "$1" "$2"
}
kill() { test "$1" = -0 && test "$FAIL" = busy; }
pgrep() {
    test "$1 $2" = "-x MeleeUnlocked" || exit 80
    if [ "$FAIL" = process-error ]; then return 2; fi
    test "$FAIL" = game
}
sleep() { :; }
. "$SCRIPT"
'''


class UpdateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="Mac test's ")
        self.addCleanup(temp.cleanup)
        self.home = Path(temp.name)
        self.app = self.home/'Melee Unlocked.app'
        self.stage = self.home/'.mu-update-fixture'
        self.candidate = self.stage/'MeleeUnlocked.app'
        self.trail = self.home/'trace'
        self.trail.touch()
        (self.app/'Contents').mkdir(parents=True)
        self.installed_version = self.app/'Contents/Info.plist'
        self.installed_version.write_bytes(plistlib.dumps({'CFBundleShortVersionString': '1.0.98'}))
        self.stage.mkdir()
        (self.app/'marker').write_text('old')
        self.archive = self.stage/'download.zip'
        with ZipFile(self.archive, 'w') as z:
            with_name = 'MeleeUnlocked.app/'
            z.writestr(with_name+'marker', 'new')
            z.writestr(with_name+'Contents/Info.plist', plistlib.dumps({'CFBundleShortVersionString':'2.0.0'}))
            for program in ('MeleeUnlocked', 'MeleeUnlockedLauncher'):
                z.writestr(with_name+'Contents/MacOS/'+program, FAT_HEADER)
        curl = self.home/'curl'
        curl.write_text('#!/bin/sh\nexit 77\n')
        curl.chmod(0o700)

    def invoke(self, mode, fail='', version='2.0.0'):
        env = dict(HOME=str(self.home), TMPDIR=str(self.home), PATH=str(self.home)+':/usr/bin:/bin:/usr/sbin:/sbin',
                   SDL_AUDIODRIVER='dummy', SDL_MAC_BACKGROUND_APP='1', SCRIPT=str(SCRIPT), TRACE=str(self.trail), FAIL=fail)
        output = subprocess.run(['/bin/sh', '-c', HARNESS, 'fixture', str(self.app), str(self.stage), version,
                                 str(os.getpid()), mode], cwd=self.home, env=env, timeout=8, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertNotIn('slippi: logged in as', output.stdout)
        self.assertNotEqual(output.returncode, 80, 'missing trust requirement')
        return output.returncode

    def prepare(self):
        self.assertEqual(self.invoke('prepare'), 0)
        self.assertEqual((self.app/'marker').read_text(), 'old')
        self.assertNotIn('launch', self.trail.read_text())

    def test_upgrade_retains_previous_app(self):
        self.prepare()
        self.assertEqual(self.invoke('install'), 0)
        self.assertEqual((self.app/'marker').read_text(), 'new')
        self.assertEqual((self.stage/'previous.app/marker').read_text(), 'old')
        self.assertFalse(self.archive.exists())
        checks = ['check MeleeUnlocked','check MeleeUnlockedLauncher']
        self.assertEqual(self.trail.read_text().splitlines(), checks*2+['launch new'])

    def test_rollback_on_launch_failure(self):
        self.prepare()
        self.assertNotEqual(self.invoke('install', 'launch-new'), 0)
        self.assertEqual((self.app/'marker').read_text(), 'old')
        self.assertEqual(self.trail.read_text().splitlines()[-2:], ['launch new','launch old'])

    def test_rollback_on_move_failure(self):
        self.prepare()
        self.assertNotEqual(self.invoke('install', 'swap'), 0)
        self.assertEqual((self.app/'marker').read_text(), 'old')
        self.assertNotIn('launch', self.trail.read_text())

    def test_parent_never_quits(self):
        self.prepare()
        self.assertNotEqual(self.invoke('install', 'busy'), 0)
        self.assertEqual((self.app/'marker').read_text(), 'old')
        self.assertNotIn('launch', self.trail.read_text())

    def test_racing_installations_and_active_games(self):
        self.prepare()
        lock = Path(str(self.app)+'.update-in-progress')
        lock.mkdir()
        self.assertNotEqual(self.invoke('install'), 0)
        lock.rmdir()
        for condition in ('game', 'process-error'):
            self.assertNotEqual(self.invoke('install', condition), 0)
            self.assertFalse(lock.exists())
        for version in ('2.0.0', '2.0.1', '3.0.0', 'bad'):
            self.installed_version.write_bytes(plistlib.dumps({'CFBundleShortVersionString': version}))
            self.assertNotEqual(self.invoke('install'), 0)
            self.assertFalse(lock.exists())
        self.assertEqual((self.app/'marker').read_text(), 'old')
        self.assertNotIn('launch', self.trail.read_text())

    def test_header_records(self):
        self.prepare()
        exe = self.candidate/'Contents/MacOS/MeleeUnlocked'
        for header in (FAT_HEADER[:32], FAT_HEADER[:8]+FAT_HEADER[8:28]*2,
                       FAT_HEADER[:4]+struct.pack('>I', 1)+FAT_HEADER[8:]):
            exe.write_bytes(header)
            self.assertNotEqual(self.invoke('install'), 0)
            self.assertEqual((self.app/'marker').read_text(), 'old')
        exe.write_bytes(FAT_HEADER[:8]+FAT_HEADER[28:]+FAT_HEADER[8:28])
        self.assertEqual(self.invoke('install'), 0)

    def test_preparation_refuses_incompatible_release(self):
        for case in ('sign-old', 'sign-new', 'assessment', 'thin-MeleeUnlocked', 'thin-MeleeUnlockedLauncher', 'wrong-version'):
            with self.subTest(case=case):
                version = '3.0.0' if case == 'wrong-version' else '2.0.0'
                self.assertNotEqual(self.invoke('prepare', case, version), 0)
                self.assertEqual((self.app/'marker').read_text(), 'old')
                self.assertNotIn('launch', self.trail.read_text())

    def test_recheck_after_parent_termination(self):
        self.prepare()
        for case in ('sign-new', 'sign-old', 'assessment', 'thin-MeleeUnlockedLauncher', 'wrong-version'):
            with self.subTest(case=case):
                version = '3.0.0' if case == 'wrong-version' else '2.0.0'
                self.assertNotEqual(self.invoke('install', case, version), 0)
                self.assertEqual((self.app/'marker').read_text(), 'old')
                self.assertNotIn('launch', self.trail.read_text())


if __name__ == '__main__':
    unittest.main(verbosity=2)
