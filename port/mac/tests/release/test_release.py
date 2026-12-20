"""Offline checks for release preparation. All signing, identity and submission calls are simulated."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

MAC = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(MAC))
import sign_notarize as release


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.home = Path(temp.name)
        curl = self.home/'curl'
        curl.write_text('#!/bin/sh\nexit 77\n')
        curl.chmod(0o700)
        environment = patch.dict(os.environ, HOME=str(self.home), PATH=f'{self.home}:/usr/bin:/bin:/usr/sbin:/sbin')
        environment.start()
        self.addCleanup(environment.stop)
        self.app = self.home/'MeleeUnlocked.app'
        self.contents = self.app/'Contents'
        self.resources = self.contents/'Resources'
        self.version = (release.ROOT/'VERSION').read_text().strip()
        self.dist = self.home/'dist'
        self.dist.mkdir()
        self.final = self.dist/f'MeleeUnlocked-{self.version}-macos-universal.zip'
        self.final.write_bytes(b'earlier release')
        self.manifest = {}
        self.resources.mkdir(parents=True)
        for arch in release.ARCHES:
            game = self.resources/f'melee_game-{arch}.so'
            header = bytearray(64)
            header[:7] = b'\x7fELF\x02\x01\x01'
            struct.pack_into('<HHI', header, 16, 3, 183 if arch == 'arm64' else 62, 1)
            game.write_bytes(header)
            game.with_suffix('.snapexcl').write_text('fixture')
            self.manifest[arch] = dict(version=self.version, arch=arch, agent_test_hook=False, channel='release',
                                       host_entry='port/app/main.cpp', build_script='port/mac/build_full.py',
                                       game_sha256=hashlib.sha256(game.read_bytes()).hexdigest())
        self.write_manifest()
        info = dict(CFBundleIdentifier='co.yougame.meleeunlocked', CFBundleExecutable='MeleeUnlockedLauncher',
                    NSMicrophoneUsageDescription='Voice chat',
                    CFBundleURLTypes=[dict(CFBundleURLSchemes=['meleeunlocked'])],
                    CFBundleShortVersionString=self.version, CFBundleVersion=self.version)
        (self.contents/'Info.plist').write_bytes(plistlib.dumps(info))
        (self.resources/'update.sh').write_bytes((MAC/'update.sh').read_bytes())
        binaries = ['Frameworks/libSDL2-2.0.0.dylib',
                    'Resources/bin/glslangValidator', 'Resources/bin/spirv-cross', 'Resources/tools/xdelta3']
        for name in binaries + ['MacOS/'+p for p in release.PROGRAMS]:
            exe = self.contents/name
            exe.parent.mkdir(parents=True, exist_ok=True)
            exe.write_bytes(b'fixture')
            exe.chmod(0o700)
        # These tests must never invoke the actual system signing or notarization tools.
        signing = patch.object(release, 'run')
        self.commands = signing.start()
        self.commands.side_effect = lambda *args, **kwargs: (
            'x86_64 arm64\n' if args[0] == '/usr/bin/lipo' else self.commands.return_value)
        self.addCleanup(signing.stop)
        self.commands.return_value = '         path @executable_path/../Frameworks (offset 12)\n'
        output = contextlib.redirect_stdout(io.StringIO())
        output.__enter__()
        self.addCleanup(output.__exit__, None, None, None)

    def write_manifest(self):
        (self.resources/'build-manifest.json').write_text(json.dumps(self.manifest))

    def test_check_only_uses_local_tools(self):
        with patch.object(sys, 'argv', ['sign_notarize.py', '--check-only', '--app', str(self.app)]):
            release.main()
        commands = [call.args for call in self.commands.call_args_list]
        self.assertEqual({args[0] for args in commands}, {'/bin/sh', '/usr/bin/lipo', '/usr/bin/otool'})
        slices = [args for args in commands if args[0] == '/usr/bin/lipo']
        self.assertEqual(len(slices), 6)
        self.assertTrue(all(args[-1] == '-archs' for args in slices))

    def test_requires_exact_architectures(self):
        for output in ('arm64', 'x86_64', 'arm64 arm64', 'arm64 x86_64 i386', ''):
            with self.subTest(output=output), patch.object(release, 'run', return_value=output):
                with self.assertRaisesRegex(SystemExit, 'arm64 and x86_64'):
                    release.preflight(self.app)
        for output in ('x86_64 arm64', 'arm64 x86_64\n'):
            with self.subTest(output=output), patch.object(release, 'run', return_value=output):
                release.check_architectures(self.app)

    def test_staging_rejected_on_either_slice(self):
        for arch in release.ARCHES:
            for field, value in [('agent_test_hook', True), ('channel', 'STAGING ONLY'), ('version', 'old')]:
                with self.subTest(arch=arch, field=field), patch.dict(self.manifest[arch], {field: value}):
                    self.write_manifest()
                    with self.assertRaisesRegex(SystemExit, 'manifest'):
                        release.preflight(self.app)

    def test_game_and_snapshot_inputs_required(self):
        for arch in release.ARCHES:
            game = self.resources/f'melee_game-{arch}.so'
            original = game.read_bytes()
            game.write_bytes(original+b'changed')
            with self.assertRaisesRegex(SystemExit, 'game files'):
                release.preflight(self.app)
            game.write_bytes(original)
            game.with_suffix('.snapexcl').unlink()
            with self.assertRaisesRegex(SystemExit, 'game files'):
                release.preflight(self.app)
            game.with_suffix('.snapexcl').write_text('fixture')

    def test_swapped_game_with_matching_digest(self):
        wrong = (self.resources/'melee_game-arm64.so').read_bytes()
        (self.resources/'melee_game-x86_64.so').write_bytes(wrong)
        self.manifest['x86_64']['game_sha256'] = hashlib.sha256(wrong).hexdigest()
        self.write_manifest()
        with self.assertRaisesRegex(SystemExit, 'architecture'):
            release.preflight(self.app)

    def test_release_has_no_player_data(self):
        for name in ('disc.ISO', 'launcher.ini', 'user.json', 'replay.slp', 'agent-test.json'):
            with self.subTest(name=name):
                path = self.resources/name
                path.touch()
                with self.assertRaisesRegex(SystemExit, 'personal or test'):
                    release.preflight(self.app)
                path.unlink()

    def test_missing_or_malformed_manifest(self):
        path = self.resources/'build-manifest.json'
        path.unlink()
        with self.assertRaisesRegex(SystemExit, 'manifest'):
            release.preflight(self.app)
        for body in ('{', '[]', '{"arm64":null}'):
            with self.subTest(body=body):
                path.write_text(body)
                with self.assertRaisesRegex(SystemExit, 'manifest'):
                    release.preflight(self.app)

    def test_stale_helper_rejected(self):
        (self.resources/'update.sh').write_text('older helper')
        with self.assertRaisesRegex(SystemExit, 'stale'):
            release.preflight(self.app)

    def test_microphone_and_play_links_required(self):
        path = self.contents/'Info.plist'
        info = plistlib.loads(path.read_bytes())
        for field, value in [('NSMicrophoneUsageDescription', '  '), ('CFBundleURLTypes', []),
                             ('CFBundleURLTypes', [dict(CFBundleURLSchemes=['other'])])]:
            with self.subTest(field=field), patch.dict(info, {field: value}):
                path.write_bytes(plistlib.dumps(info))
                with self.assertRaisesRegex(SystemExit, 'microphone|play link'):
                    release.preflight(self.app)

    def test_extra_launcher_rejected(self):
        self.assertEqual(set(release.PROGRAMS), {'MeleeUnlocked', 'MeleeUnlockedLauncher'})
        (self.contents/'MacOS/MeleeUnlockedQt').touch()
        with self.assertRaisesRegex(SystemExit, 'extra launcher'):
            release.preflight(self.app)

    def test_missing_launcher_rejected(self):
        (self.contents/'MacOS/MeleeUnlockedLauncher').unlink()
        with self.assertRaisesRegex(SystemExit, 'MeleeUnlockedLauncher'):
            release.preflight(self.app)

    def test_build_machine_load_paths_rejected(self):
        for field in ('name', 'path'):
            with self.subTest(field=field):
                self.commands.return_value = f'     {field} /tmp/local build/lib (offset 12)\n'
                with self.assertRaisesRegex(SystemExit, 'build-machine'):
                    release.preflight(self.app)

    def test_team_selection_and_identity_types(self):
        self.commands.return_value = '  1) ' + '3'*40 + ' "Apple Development: Test (TEAM111111)"\n'
        with self.assertRaisesRegex(SystemExit, 'No matching'):
            release.identity()
        self.commands.return_value += '  2) ' + '4'*40 + ' "Developer ID Application: A (TEAM111111)"\n'
        self.assertEqual(release.identity(), '4'*40)
        self.commands.return_value += '  4) ' + '8'*40 + ' "Developer ID Application: A (TEAM111111)"\n'
        self.assertEqual(release.identity(), '4'*40)
        self.commands.return_value += '  3) ' + '5'*40 + ' "Developer ID Application: B (TEAM222222)"\n'
        with self.assertRaisesRegex(SystemExit, 'Multiple'):
            release.identity()
        self.assertEqual(release.identity('TEAM222222'), '5'*40)
        with self.assertRaisesRegex(SystemExit, 'No matching'):
            release.identity('TEAM333333')

    def test_hardened_executables_and_game_entitlement(self):
        release.sign(self.app, 'fixture')
        commands = [x.args for x in self.commands.call_args_list]
        signed = commands[:-1]
        self.assertEqual(signed[-1][-1], self.app)
        self.assertEqual([c[-1] for c in signed if '--entitlements' in c], [self.contents/'MacOS/MeleeUnlocked'])
        self.assertTrue(all('--timestamp' in c and 'runtime' in c for c in signed))
        self.assertEqual(commands[-1][1:4], ('--verify', '--deep', '--strict'))
        data = release.ENTITLEMENTS.read_bytes()
        self.assertEqual(plistlib.loads(data), {'com.apple.security.cs.allow-unsigned-executable-memory': True,
                                               'com.apple.security.device.audio-input': True})
        self.assertEqual(data, plistlib.dumps(plistlib.loads(data)))

    def submission(self, status, fail=None):
        def simulate(*args, **kwargs):
            if fail and fail in args:
                raise subprocess.CalledProcessError(1, 'fixture')
            if 'notarytool' in args:
                return json.dumps({'status': status, 'id': 'fixture'})
            if args[0] == '/usr/bin/ditto' and '-c' in args:
                args[-1].write_bytes(b'candidate')
        self.commands.side_effect = simulate
        release.notarize(self.app, self.version, 'fixture', self.dist)

    def test_notary_status_required(self):
        for status in ('Invalid', 'Rejected', 'In Progress', None):
            with self.subTest(status=status), self.assertRaisesRegex(SystemExit, 'accepted'):
                self.submission(status)
            self.assertEqual(self.final.read_bytes(), b'earlier release')
            self.assertFalse(any('stapler' in c.args for c in self.commands.call_args_list))

    def test_late_failure_preserves_previous_archive(self):
        for fail in ('staple', '-x', '--verify', 'validate', '--assess'):
            with self.subTest(fail=fail), self.assertRaises(subprocess.CalledProcessError):
                self.submission('Accepted', fail)
            self.assertEqual(self.final.read_bytes(), b'earlier release')
            self.assertEqual(list(self.dist.iterdir()), [self.final])

    def test_restored_archive_checked_before_publication(self):
        self.submission('Accepted')
        commands = [c.args for c in self.commands.call_args_list]
        check_paths = [c[-1] for c in commands if any(op in c for op in ('--verify', 'validate', '--assess'))]
        self.assertEqual(len(check_paths), 3)
        self.assertTrue(all(path.parent.name == 'unpacked' and path.name == self.app.name for path in check_paths))
        self.assertEqual(self.final.read_bytes(), b'candidate')


if __name__ == '__main__':
    unittest.main(verbosity=2)
