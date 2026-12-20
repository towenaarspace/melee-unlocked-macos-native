"""Offline checks for the hosted build inputs and the zip we hand to players."""
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import io
import os
from pathlib import Path, PurePosixPath
import plistlib
import struct
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

MAC = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(MAC))
import archive_xcode
import bundle_icon
import local_archive
import release_inputs as kit
import runner_build as runner


class Files(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        env = patch.dict(os.environ, HOME=str(self.base))
        env.start()
        self.addCleanup(env.stop)


class Icon(Files):
    def setUp(self):
        super().setUp()
        self.ico = (MAC.parents[0]/'app/launcher.ico').read_bytes()

    def test_lossless_finder_frames(self):
        data = bundle_icon.icns(self.ico)
        self.assertEqual(data[:4], b'icns')
        self.assertEqual(struct.unpack_from('>I', data, 4)[0], len(data))
        at, sizes = 8, {}
        while at < len(data):
            code, length = struct.unpack_from('>4sI', data, at)
            self.assertGreater(length, 32)
            payload = data[at+8:at+length]
            self.assertTrue(payload in self.ico)
            sizes[code] = struct.unpack_from('>II', payload, 16)
            at += length
        self.assertEqual(at, len(data))
        self.assertEqual(len(sizes), 8)
        self.assertEqual(sizes[b'ic13'], (256, 256))
        self.assertEqual(sizes[b'icp4'], (16, 16))

    def test_bounds(self):
        for length in [0, 1, 5, 6, 16, 65, len(self.ico)-1]:
            with self.subTest(length=length), self.assertRaises(ValueError):
                bundle_icon.icns(self.ico[:length])

    def test_inconsistent_frames(self):
        for offset, value in [(0, 1), (2, 2), (4, 0), (4, 33), (6, 1), (14, 6), (18, 0), (102, 0)]:
            data = bytearray(self.ico)
            struct.pack_into('<I', data, offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                bundle_icon.icns(data)


class PrivateInputs(Files):
    def setUp(self):
        super().setUp()
        self.file = self.base/'kit.tar.gz'
        self.input = 'build-mac-deps/tool'
        self.target = self.base/'checkout'
        self.target.mkdir()
        selected = patch.object(kit, 'inputs', return_value=[(None, Path(self.input))])
        selected.start()
        self.addCleanup(selected.stop)

    def create(self, entries):
        with tarfile.open(self.file, 'w:gz') as tar:
            for name, kind, value in entries:
                entry = tarfile.TarInfo(name)
                entry.type = kind
                if kind == tarfile.DIRTYPE:
                    entry.mode = 0o755
                if kind == tarfile.REGTYPE:
                    entry.size = len(value)
                    tar.addfile(entry, io.BytesIO(value))
                else:
                    entry.linkname = value
                    tar.addfile(entry)
        return kit.digest(self.file)

    def test_valid(self):
        sha = self.create([(self.input, tarfile.REGTYPE, b'payload')])
        with patch.object(kit.prepare_content, 'validate') as validate:
            kit.restore(self.file, sha, self.target)
            validate.assert_called_once_with(self.target/'build-mac-content')
        self.assertEqual((self.target/self.input).read_bytes(), b'payload')
        with self.assertRaisesRegex(ValueError, 'clean checkout'):
            kit.restore(self.file, sha, self.target)

    def test_framework_and_sysroot_links(self):
        d, directory, link = self.input, tarfile.DIRTYPE, tarfile.SYMTYPE
        sha = self.create([(d, directory, ''), (d+'/lib', directory, ''),
                           (d+'/lib/binary', tarfile.REGTYPE, b'payload'),
                           (d+'/lib64', link, 'lib'), (d+'/tool', link, 'lib64/binary'),
                           (d+'/active', link, 'tool')])
        with patch.object(kit.prepare_content, 'validate'):
            kit.restore(self.file, sha, self.target)
        self.assertEqual((self.target/d/'active').read_bytes(), b'payload')

    def test_prohibited(self):
        forbidden = ['file.ISO', 'test.DOL', 'a.key', 'user.json', 'agent-test.json', '.git/config', 'test.cer',
                     'a.pem', 'a.p8', 'a.p12', 'a.pfx', 'launcher.ini', 'a.slp', 'a.keychain-db', 'saved.rvz']
        for path in [self.input+'/'+p for p in forbidden]+['../outside', '/file', 'build-mac-input', self.input+'/../file']:
            with self.subTest(path=path), self.assertRaises(ValueError):
                kit.check_entry(tarfile.TarInfo(path), {PurePosixPath(self.input)})

    def test_require_digest_before_extraction(self):
        self.file.write_bytes(b'unreadable archive')
        with patch.object(kit.subprocess, 'run') as extract, self.assertRaisesRegex(ValueError, 'SHA-256'):
            kit.restore(self.file, '0'*64, self.target)
        extract.assert_not_called()

    def test_malformed_kits(self):
        f, link, directory = tarfile.REGTYPE, tarfile.SYMTYPE, tarfile.DIRTYPE
        d = self.input
        for entries in [[], [(d, f, b'a'), (d, f, b'b')], [(d, tarfile.FIFOTYPE, '')],
                        [(d, link, '/root')], [(d, directory, ''), (d+'/l', link, '../escape')],
                        [(d, directory, ''), (d+'/l', link, 'missing')],
                        [(d, directory, ''), (d+'/a', link, 'b'), (d+'/b', link, 'a')],
                        [(d, directory, ''), (d+'/a', link, 'a/x')],
                        [(d, directory, ''), (d+'/lib', directory, ''), (d+'/lib64', link, 'lib'),
                         (d+'/broken', link, 'lib64/missing')],
                        [(d, directory, ''), (d+'/l', link, 'here'), (d+'/here', directory, ''), (d+'/l/data', f, b'bad')]]:
            sha = self.create(entries)
            with self.subTest(entries=entries), patch.object(kit.subprocess, 'run') as extract:
                with self.assertRaises(ValueError):
                    kit.restore(self.file, sha, self.target)
                extract.assert_not_called()

    def test_rebuild_epoch(self):
        with patch.dict(os.environ, {'SOURCE_DATE_EPOCH': '1797670881'}):
            self.assertEqual(runner.source_date(), '1797670881')
            for value in ['', ' 123', '-1', '0', '1.5', str(2**40)]:
                os.environ['SOURCE_DATE_EPOCH'] = value
                with self.assertRaises(SystemExit):
                    runner.source_date()
        with patch.dict(os.environ, {}, clear=True), patch.object(runner.subprocess, 'check_output', return_value='12345\n'):
            self.assertEqual(runner.source_date(), '12345')

    def test_unsigned_host_plan(self):
        with patch.dict(os.environ, {}), patch.object(runner, 'run') as calls:
            runner.hosts(unsigned=True)
        commands = [c.args for c in calls.call_args_list]
        self.assertEqual(len(commands), 5)
        for args in commands:
            self.assertTrue('--unsigned' in args or '--check-only' in args)
        self.assertEqual([c[c.index('--arch')+1] for c in commands if '--arch' in c], ['x86_64', 'arm64'])


class PlayerArchive(Files):
    def test_unsigned_xcode_project(self):
        source = self.base/'MeleeUnlocked.app'
        (source/'Contents/MacOS').mkdir(parents=True)
        (source/'Contents/Info.plist').write_bytes(b'fixture')
        p = archive_xcode.project(source)
        objs = p['objects']
        self.assertEqual(objs[p['rootObject']]['isa'], 'PBXProject')
        phases = [o for o in objs.values() if o['isa'].endswith('BuildPhase')]
        self.assertEqual([o['isa'] for o in phases], ['PBXCopyFilesBuildPhase'])
        self.assertEqual(len(phases[0]['files']), 2)
        settings = [o['buildSettings'] for o in objs.values() if o['isa'] == 'XCBuildConfiguration'
                    and 'PRODUCT_NAME' in o['buildSettings']]
        self.assertEqual(len(settings), 1)
        self.assertEqual(settings[0]['CODE_SIGNING_ALLOWED'], 'NO')
        self.assertEqual(settings[0]['CODE_SIGNING_REQUIRED'], 'NO')
        self.assertEqual(settings[0]['CODE_SIGN_IDENTITY'], '')
        self.assertEqual(plistlib.loads(plistlib.dumps(p)), p)

    def test_archive_properties(self):
        props = dict(ApplicationPath='Applications/MeleeUnlocked.app', Architectures=['x86_64', 'arm64'],
                     CFBundleIdentifier='co.yougame.meleeunlocked', CFBundleVersion='1.1.0',
                     CFBundleShortVersionString='1.1.0', Team='', SigningIdentity='')
        path = self.base/'Info.plist'
        path.write_bytes(plistlib.dumps({'ApplicationProperties': props}))
        self.assertEqual(archive_xcode.validate(self.base, '1.1.0'),
                         self.base/'Products/Applications/MeleeUnlocked.app')
        for key, value in [('ApplicationPath', '../Example.app'), ('Team', 'placeholder'),
                           ('SigningIdentity', 'unexpected'), ('CFBundleVersion', '0.1.0'),
                           ('Architectures', ['arm64'])]:
            path.write_bytes(plistlib.dumps({'ApplicationProperties': {**props, key: value}}))
            with self.subTest(key=key), self.assertRaises(ValueError):
                archive_xcode.validate(self.base, '1.1.0')

    def test_keep_output_outside_app(self):
        with self.assertRaisesRegex(ValueError, 'outside'):
            local_archive.archive(self.base, self.base/'inside', unsigned=True, xcode=True)

    def write(self, names):
        self.file = self.base/'test.zip'
        with zipfile.ZipFile(self.file, 'w') as z:
            for name in names:
                z.writestr(name, b'x')

    def test_package_paths(self):
        self.write(['MeleeUnlocked.app/', 'MeleeUnlocked.app/Contents/Info.plist'])
        self.assertEqual(local_archive.verify_zip(self.file, 'MeleeUnlocked.app'), 2)
        for name in ('extra', '/absolute', 'MeleeUnlocked.app/../wrong', 'MeleeUnlocked.app/./x',
                     'MeleeUnlocked.app/x\\y', 'MeleeUnlocked.app/info.PLIST'):
            self.write(['MeleeUnlocked.app/INFO.plist', name])
            with self.subTest(name=name), self.assertRaises(ValueError):
                local_archive.verify_zip(self.file, 'MeleeUnlocked.app')

    def test_no_links_or_missing_modes(self):
        test = self.base/'launcher'
        test.write_bytes(b'exe')
        test.chmod(0o755)
        self.assertEqual(local_archive.contents(self.base), {'launcher': (0o111, hashlib.sha256(b'exe').hexdigest())})
        (self.base/'link').symlink_to(test)
        with self.assertRaises(ValueError):
            local_archive.contents(self.base)


if __name__ == '__main__':
    unittest.main()
