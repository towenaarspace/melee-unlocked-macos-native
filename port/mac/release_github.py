"""Resolve the exact game release and attach only its verified, notarized Mac ZIP."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
REPO = 'Hero88go/melee-unlocked'
VERSION = re.compile(r'v(?:0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){2}')
COMMIT = re.compile('[a-f0-9]{40}')


def filename(tag):
    if not VERSION.fullmatch(tag):
        raise ValueError('Select a stable vX.Y.Z game release')
    return f'MeleeUnlocked-{tag[1:]}-macos-universal.zip'


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as src:
        for block in iter(lambda: src.read(1024*1024), b''):
            h.update(block)
    return 'sha256:' + h.hexdigest()


def api(path):
    return json.loads(subprocess.check_output(['gh', 'api', f'repos/{REPO}/{path}']))


def release(tag, required=True):
    filename(tag)
    # Draft releases are included for the release owner. A tag lookup alone can miss them.
    for page in range(1, 21):
        rows = api(f'releases?per_page=100&page={page}')
        if not isinstance(rows, list):
            raise ValueError('Invalid release listing')
        found = [r for r in rows if r['tag_name'] == tag]
        if len(found) > 1:
            raise ValueError('Multiple releases for this version')
        if found:
            return found[0]
        if len(rows) < 100:
            break
    else:
        raise ValueError('Release search exceeded its page limit')
    if required:
        raise ValueError('Create a GitHub draft for this tag first')
    return None


def tag_commit(tag):
    filename(tag)
    ref = 'refs/tags/' + tag
    rows = api('git/matching-refs/tags/' + tag)
    if not isinstance(rows, list):
        raise ValueError('Invalid tag listing')
    targets = [r['object'] for r in rows if r['ref'] == ref]
    if not targets:
        return None
    if len(targets) != 1:
        raise ValueError('Ambiguous release tag')
    obj = targets[0]
    # Peel annotated tags, never a same-named branch.
    for _ in range(5):
        if not COMMIT.fullmatch(obj['sha']):
            break
        if obj['type'] == 'commit':
            return obj['sha']
        if obj['type'] != 'tag':
            break
        obj = api('git/tags/' + obj['sha'])['object']
    raise ValueError('Release tag does not resolve to a commit')


def resolve(tag, entry=None):
    filename(tag)
    entry = entry if entry is not None else release(tag)
    if entry['tag_name'] != tag or entry['prerelease']:
        raise ValueError('Use a stable release or its draft')
    revision = tag_commit(tag)
    if not revision and entry['draft']:
        # A draft can precede its tag. A moving branch is not a pinned draft.
        revision = entry.get('target_commitish', '')
    if not revision or not COMMIT.fullmatch(revision):
        raise ValueError('Use a release tag or a draft pinned to a full commit SHA')
    if api(f'compare/{revision}...main')['status'] not in ('ahead', 'identical'):
        raise ValueError('Release must come from main')
    return revision


def inspect(tag, revision):
    name = filename(tag)
    if tag != 'v' + (ROOT/'VERSION').read_text().strip():
        raise ValueError('VERSION and release tag do not match')
    entry = release(tag)
    if resolve(tag, entry) != revision:
        raise ValueError('Release no longer points to this commit')
    matches = [a for a in entry['assets'] if a['name'] == name]
    if len(matches) > 1:
        raise ValueError('Ambiguous Mac downloads')
    if matches:
        asset = matches[0]
        if asset['state'] != 'uploaded' or not asset['size'] or not re.fullmatch(r'sha256:[a-f0-9]{64}', asset.get('digest') or ''):
            raise ValueError('Existing Mac asset is incomplete or unverified')
        return asset
    if entry.get('immutable'):
        raise ValueError('For immutable releases, run the Mac build before publishing the draft')
    return None


def verify_download(archive):
    from local_archive import verify_zip
    from sign_notarize import preflight
    from audit_bundle import audit

    verify_zip(archive, 'MeleeUnlocked.app')
    with tempfile.TemporaryDirectory() as temp:
        subprocess.run(['/usr/bin/ditto', '-x', '-k', archive, temp], check=True)
        app = Path(temp)/'MeleeUnlocked.app'
        preflight(app)
        audit(app)
        requirement = ('anchor apple generic and identifier "co.yougame.meleeunlocked" and '
                       'certificate leaf[field.1.2.840.113635.100.6.1.13] exists')
        subprocess.run(['/usr/bin/codesign', '--verify', '--deep', '--strict', '-R='+requirement, app], check=True)
        subprocess.run(['/usr/bin/xcrun', 'stapler', 'validate', app], check=True)
        subprocess.run(['/usr/sbin/spctl', '--assess', '--type', 'execute', app], check=True)


def attach(tag, revision):
    if (os.environ.get('RUNNER_ENVIRONMENT') != 'github-hosted' or os.environ.get('RUNNER_OS') != 'macOS'
            or os.environ.get('GITHUB_REPOSITORY') != REPO or os.environ.get('GITHUB_ACTIONS') != 'true'):
        raise ValueError('Only the hosted Mac release job can attach the download')
    path = ROOT/'dist'/filename(tag)
    if path.is_symlink() or not path.is_file() or not path.stat().st_size:
        raise ValueError('Missing notarized release archive')
    sha = digest(path)
    verify_download(path)
    existing = inspect(tag, revision)
    if not existing:
        if digest(path) != sha:
            raise ValueError('The signed archive changed during verification')
        subprocess.run(['gh', 'release', 'upload', tag, str(path), '--repo', REPO], check=True)
        existing = inspect(tag, revision)
    if not existing or existing['digest'] != sha or existing['size'] != path.stat().st_size:
        raise ValueError('Remote bytes differ from the signed archive. No existing file was overwritten.')
    print('Verified', path.name, sha)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['resolve', 'check', 'attach'])
    parser.add_argument('tag')
    parser.add_argument('revision', nargs='?')
    args = parser.parse_args()
    if args.action == 'resolve':
        print(resolve(args.tag))
    elif not args.revision:
        parser.error('Choose a commit for the release')
    elif args.action == 'check':
        print('present' if inspect(args.tag, args.revision) else 'needed')
    else:
        attach(args.tag, args.revision)
