"""Release commands use synthetic archives and mocked GitHub calls. No live requests."""
# SPDX-License-Identifier: GPL-2.0-or-later
import io
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

MAC = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(MAC))
import release_github as gh
import stage_release as stage

TAG = 'v1.1.0'
REV = 'a'*40
NAME = 'MeleeUnlocked-1.1.0'
MAC_ZIP = NAME+'-macos-universal.zip'
CI = dict(GITHUB_ACTIONS='true', RUNNER_OS='macOS', RUNNER_ENVIRONMENT='github-hosted', GITHUB_REPOSITORY=gh.REPO)


class Workspace(unittest.TestCase):
    def mock(self, change):
        result = change.start()
        self.addCleanup(change.stop)
        return result

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.mock(patch.dict(os.environ, HOME=str(self.root), clear=True))
        self.mock(patch.object(stage, 'ROOT', self.root))
        self.mock(patch.object(gh, 'ROOT', self.root))
        self.run = self.mock(patch.object(subprocess, 'run'))
        self.out = self.mock(patch.object(subprocess, 'check_output', side_effect=AssertionError('unexpected command')))
        self.api = self.mock(patch.object(gh, 'api', side_effect=self.response))
        (self.root/'VERSION').write_text(TAG[1:]+'\n')
        self.ref = {'ref': 'refs/tags/'+TAG, 'object': {'type': 'commit', 'sha': REV}}
        self.entry = {'tag_name': TAG, 'prerelease': False, 'draft': True, 'target_commitish': REV, 'assets': []}
        self.status = 'identical'
        self.releases = [self.entry]
        self.refs = [self.ref]

    def response(self, path):
        if path == 'releases?per_page=100&page=1':
            return self.releases
        if path == 'git/matching-refs/tags/'+TAG:
            return self.refs
        if path == 'git/tags/'+'b'*40:
            return {'object': {'sha': REV, 'type': 'commit'}}
        if path == 'commits/main':
            return {'sha': REV}
        if path == 'compare/'+REV+'...main':
            return {'status': self.status}
        raise AssertionError('Unexpected API call '+path)

    @staticmethod
    def asset(src):
        return dict(name=src.name, digest=gh.digest(src), size=src.stat().st_size, state='uploaded')


class HostedRelease(Workspace):
    def setUp(self):
        super().setUp()
        self.path = self.root/'dist'/MAC_ZIP
        self.path.parent.mkdir()
        self.path.write_bytes(b'fixture')
        self.verified = self.mock(patch.object(gh, 'verify_download'))

    def test_rejects_non_game_tags_before_any_request(self):
        for tag in ['v1.1.0-beta', 'content-1', 'parts-1.1.0', 'v01.2.3', '../v1.1.0', '1.1.0', 'v1.0.999999']:
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                gh.resolve(tag)
        self.api.assert_not_called()
        self.assertEqual(gh.filename(TAG), MAC_ZIP)

    def test_exact_or_annotated_tag_only(self):
        self.entry.update(draft=False)
        self.refs.append({'ref': 'refs/tags/'+TAG+'1', 'object': {'type': 'commit', 'sha': 'c'*40}})
        self.assertEqual(gh.resolve(TAG), REV)
        self.ref['object'] = {'type': 'tag', 'sha': 'b'*40}
        self.assertEqual(gh.resolve(TAG), REV)
        self.refs.pop(0)
        with self.assertRaisesRegex(ValueError, 'full commit'):
            gh.resolve(TAG)

    def test_draft_before_tag(self):
        self.refs.clear()
        self.assertIsNone(gh.inspect(TAG, REV))
        self.entry['target_commitish'] = 'main'
        with self.assertRaisesRegex(ValueError, 'full commit'):
            gh.inspect(TAG, REV)

    def test_requires_reviewed_history(self):
        for state in ('behind', 'diverged', 'unknown'):
            self.status = state
            with self.assertRaisesRegex(ValueError, 'from main'):
                gh.resolve(TAG)
        self.status = 'ahead'
        self.assertEqual(gh.resolve(TAG), REV)
        with self.assertRaisesRegex(ValueError, 'no longer'):
            gh.inspect(TAG, 'b'*40)

    def test_rejects_missing_or_mismatched_release(self):
        self.releases.clear()
        with self.assertRaisesRegex(ValueError, 'draft'):
            gh.inspect(TAG, REV)
        self.releases.extend([self.entry, self.entry])
        with self.assertRaisesRegex(ValueError, 'Multiple'):
            gh.inspect(TAG, REV)
        self.releases.pop()
        self.entry['prerelease'] = True
        with self.assertRaisesRegex(ValueError, 'stable'):
            gh.inspect(TAG, REV)
        (self.root/'VERSION').write_text('1.0.98')
        with self.assertRaisesRegex(ValueError, 'VERSION'):
            gh.inspect(TAG, REV)

    def test_existing_asset_and_immutable_release(self):
        self.entry['immutable'] = True
        with self.assertRaisesRegex(ValueError, 'immutable'):
            gh.inspect(TAG, REV)
        a = self.asset(self.path)
        self.entry['assets'].append(a)
        self.assertEqual(gh.inspect(TAG, REV), a)
        for key, value in [('state', 'open'), ('size', 0), ('digest', ''), ('digest', 'sha256:'+'g'*64)]:
            self.entry['assets'] = [dict(a, **{key: value})]
            with self.assertRaisesRegex(ValueError, 'incomplete'):
                gh.inspect(TAG, REV)
        self.entry['assets'] = [a, a]
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            gh.inspect(TAG, REV)

    def test_rejects_local_attachment(self):
        with self.assertRaisesRegex(ValueError, 'hosted'):
            gh.attach(TAG, REV)
        self.api.assert_not_called()
        self.run.assert_not_called()

    def test_untrusted_zip_blocks_every_upload(self):
        self.verified.side_effect = ValueError('invalid Apple verification')
        with patch.dict(os.environ, CI), self.assertRaisesRegex(ValueError, 'invalid Apple'):
            gh.attach(TAG, REV)
        self.api.assert_not_called()
        self.run.assert_not_called()

    def test_never_replaces_existing_download(self):
        self.entry['assets'] = [dict(self.asset(self.path), digest='sha256:'+'0'*64)]
        with patch.dict(os.environ, CI), self.assertRaisesRegex(ValueError, 'differ'):
            gh.attach(TAG, REV)
        self.run.assert_not_called()

    def test_upload_once_and_verify_remote_digest(self):
        self.run.side_effect = lambda *a, **kw: self.entry['assets'].append(self.asset(self.path))
        with patch.dict(os.environ, CI):
            gh.attach(TAG, REV)
            gh.attach(TAG, REV)
        self.run.assert_called_once_with(['gh', 'release', 'upload', TAG, str(self.path), '--repo', gh.REPO], check=True)

    def test_workflow_guard(self):
        text = (MAC.parents[1]/'.github/workflows/mac-release.yml').read_text()
        for marker in ['github.repository ==', 'git merge-base --is-ancestor', 'persist-credentials: false',
                       'environment: mac-release', 'fetch-depth: 0', 'macos-15', 'runner_build.py', 'runner_sign.sh',
                       'release_github.py attach', 'MAC_INPUT_SHA256']:
            self.assertIn(marker, text)
        self.assertLess(text.index('runner_sign.sh'), text.index('release_github.py attach'))
        for forbidden in ['pull_request_target:', '--clobber', 'gh release edit', 'gh release create', 'git push']:
            self.assertNotIn(forbidden, text)


class WindowsRelease(Workspace):
    def setUp(self):
        super().setUp()
        self.win = self.root/(NAME+'-win64.zip')
        self.linux = self.root/(NAME+'-linux-x86_64.tar.gz')
        shared = ['yougame-native.json', 'StageBuilder/base_battlefield.overlay.dat',
                  'StageBuilder/base_finaldestination.overlay.dat', 'melee_game.snapexcl']
        with zipfile.ZipFile(self.win, 'w') as z:
            for name in shared+['MeleeUnlockedLauncher.exe', 'melee_game.dll','melee_source.exe','melee_port.exe']:
                z.writestr(NAME+'/'+name, b'fixture')
        with tarfile.open(self.linux, 'w:gz') as t:
            for name in shared+['MeleeUnlocked', 'melee_source', 'melee_game.so']:
                info = tarfile.TarInfo(NAME+'/'+name)
                info.size, info.mode = 3, 0o755
                t.addfile(info, io.BytesIO(b'abc'))
        self.notes = self.root/'release/RELEASE_NOTES_1.1.0.md'
        self.notes.parent.mkdir()
        self.notes.write_text('Melee Unlocked 1.1.0\n'+self.win.name+' '+self.linux.name+' '+MAC_ZIP+' /pull/170\n')
        self.entry['body'] = self.notes.read_text()
        self.entry['assets'] = [self.asset(self.win),self.asset(self.linux)]

    def git(self, command, **kwargs):
        self.assertEqual(command[0], 'git')
        return {'status':'', 'branch':'main', 'rev-parse':REV, 'ls-files':self.notes.relative_to(self.root).as_posix()}[command[1]]

    def test_offline_dry_run(self):
        with patch.object(sys, 'argv', ['stage_release.py','--windows',str(self.win),'--linux',str(self.linux)]):
            stage.main()
        self.api.assert_not_called()
        self.run.assert_not_called()
        self.out.assert_not_called()

    def test_require_real_version_paths_and_notes(self):
        with self.assertRaisesRegex(ValueError, 'exact'):
            stage.plan(self.linux, self.win)
        self.notes.write_text('Melee Unlocked 1.1.0')
        with self.assertRaisesRegex(ValueError, 'heading'):
            stage.plan(self.win, self.linux)

    def test_reject_foreign_or_personal_assets(self):
        for item in ['Other/app','../app', NAME+'/launcher.ini',NAME+'/disc.iso',NAME+'/test.key',NAME+'/../file']:
            with self.subTest(item=item), self.assertRaises(ValueError):
                stage.check_member(item, NAME, set())
        with zipfile.ZipFile(self.win,'a') as z:
            z.writestr(NAME+'/agent-test.json',b'{}')
        with self.assertRaisesRegex(ValueError, 'Unexpected'):
            stage.plan(self.win,self.linux)

    def test_review_never_writes(self):
        self.out.side_effect = self.git
        args = stage.plan(self.win, self.linux)
        with self.assertRaisesRegex(ValueError, 'missing the Mac'):
            stage.stage(*args, review=True)
        mac = self.root/MAC_ZIP
        mac.write_bytes(b'review')
        self.entry['assets'].append(self.asset(mac))
        stage.stage(*args, review=True)
        self.releases.clear()
        with self.assertRaisesRegex(ValueError, 'draft'):
            stage.stage(*args, review=True)
        self.run.assert_not_called()

    def test_windows_parts_cross_check(self):
        parts = []
        with zipfile.ZipFile(self.win, 'a') as z:
            for record, suffix in [('compat.sha256', '-compat-win64.zip'), ('rtxpack.sha256', '-RTX-Pack.zip')]:
                path = self.root/(NAME+suffix)
                path.write_bytes(suffix.encode())
                parts.append(self.asset(path))
                z.writestr(NAME+'/'+record, parts[-1]['digest'].split(':')[1]+' '+path.name+'\r\n')
        records = stage.parts(self.win, TAG)
        self.assertEqual(records, {r['name']:r['digest'] for r in parts})
        entry = {'tag_name':'parts-1.1.0', 'draft':False, 'assets':parts}
        self.api.side_effect = None
        self.api.return_value = entry
        stage.review_parts(TAG, records)
        self.api.assert_called_once_with('releases/tags/parts-1.1.0')
        for changes in [dict(draft=True),dict(assets=[]),dict(tag_name='v1.1.0')]:
            with patch.dict(entry, changes), self.assertRaises(ValueError):
                stage.review_parts(TAG, records)
        with patch.dict(parts[0], digest='sha256:'+'0'*64), self.assertRaises(ValueError):
            stage.review_parts(TAG, records)
        self.run.assert_not_called()

    def test_incorrect_companion_version(self):
        with zipfile.ZipFile(self.win, 'a') as z:
            z.writestr(NAME+'/compat.sha256', 'a'*64+' MeleeUnlocked-1.0.98-compat-win64.zip')
        with self.assertRaisesRegex(ValueError, 'parts reference'):
            stage.parts(self.win, TAG)
        self.api.assert_not_called()
        self.run.assert_not_called()

    def test_draft_creation_and_retry(self):
        self.out.side_effect = self.git
        self.releases.clear()
        self.refs.clear()
        def simulate(command, **kwargs):
            if command[1:3] == ['release','create']:
                self.assertIn('--draft', command)
                self.assertEqual(command[command.index('--target')+1],REV)
                self.releases.append(self.entry)
            else:
                self.assertEqual(command[1:4],['workflow','run','mac-release.yml'])
                self.assertIn('tag='+TAG, command)
        self.run.side_effect = simulate
        args = stage.plan(self.win,self.linux)
        stage.stage(*args)
        stage.stage(*args)
        self.assertEqual(self.run.call_count,3)

    def test_changed_or_published_release_stops_before_dispatch(self):
        self.out.side_effect = self.git
        args = stage.plan(self.win,self.linux)
        for patch_values in [dict(body='different'), dict(assets=[]), dict(draft=False)]:
            with self.subTest(keys=patch_values.keys()), patch.dict(self.entry,patch_values), self.assertRaises(ValueError):
                stage.stage(*args)
        self.run.assert_not_called()

    def test_no_action_on_local_changes(self):
        self.out.side_effect = [' M VERSION']
        with self.assertRaisesRegex(ValueError, 'clean'):
            stage.stage(*stage.plan(self.win,self.linux))
        self.api.assert_not_called()
        self.run.assert_not_called()


if __name__ == '__main__':
    unittest.main()
