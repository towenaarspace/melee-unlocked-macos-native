#!/usr/bin/env python3
"""Check a Windows-led release locally. Opt in to stage a GitHub draft and start the Mac build."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
from pathlib import Path
import re
import stat
import subprocess
import tarfile
import zipfile

import release_github as gh

ROOT = gh.ROOT
DENIED = {'.iso', '.gcm', '.rvz', '.dol', '.slp', '.slpz', '.key', '.pem', '.p8', '.p12', '.pfx', '.dbg'}
PERSONAL = {'user.json', 'launcher.ini', 'port-settings.ini', 'agent-test.json'}


def check_member(name, prefix, seen):
    parts = name.rstrip('/').split('/')
    key = '/'.join(parts)
    if (parts[0] != prefix or '\\' in name or any(part in ('', '.', '..') for part in parts)
            or key in seen or Path(key).suffix.lower() in DENIED or parts[-1].lower() in PERSONAL):
        raise ValueError(f'Unexpected release archive member {name}')
    seen.add(key)
    return '/'.join(parts[1:])


def archive(path, prefix, windows):
    if not path.is_file() or path.is_symlink() or not path.stat().st_size:
        raise ValueError(f'Missing {path.name}')
    required = {'yougame-native.json', 'StageBuilder/base_battlefield.overlay.dat',
                'StageBuilder/base_finaldestination.overlay.dat', 'melee_game.snapexcl'}
    seen = set()
    if windows:
        required.update({'MeleeUnlockedLauncher.exe', 'melee_source.exe', 'melee_game.dll', 'melee_port.exe'})
        with zipfile.ZipFile(path) as z:
            for item in z.infolist():
                name = check_member(item.filename, prefix, seen)
                if stat.S_ISLNK(item.external_attr >> 16):
                    raise ValueError('Unexpected Windows link')
                if item.file_size and not item.is_dir():
                    required.discard(name)
            if z.testzip() is not None:
                raise ValueError('Corrupt Windows ZIP')
    else:
        required.update({'MeleeUnlocked', 'melee_source', 'melee_game.so'})
        with tarfile.open(path, 'r|gz') as tar:
            for item in tar:
                name = check_member(item.name, prefix, seen)
                if not (item.isfile() or item.isdir() or item.issym() or item.islnk()):
                    raise ValueError('Unexpected archive member type')
                if item.isfile() and item.size:
                    if name in ('MeleeUnlocked', 'melee_source') and not item.mode & 0o111:
                        raise ValueError(f'{name} is not executable')
                    required.discard(name)
    if required:
        raise ValueError(f'{path.name} missing {sorted(required)}')
    return gh.digest(path)


def plan(windows, linux):
    tag = 'v' + (ROOT/'VERSION').read_text(encoding='ascii').strip()
    mac = gh.filename(tag)
    version, prefix = tag[1:], 'MeleeUnlocked-'+tag[1:]
    notes = ROOT/'release'/f'RELEASE_NOTES_{version}.md'
    text = notes.read_text(encoding='utf-8-sig')
    win = prefix+'-win64.zip'
    nix = prefix+'-linux-x86_64.tar.gz'
    if windows.name != win or linux.name != nix:
        raise ValueError('Use the exact Windows and Linux game archives for VERSION')
    needed = [f'Melee Unlocked {version}', win, nix, mac]
    if version == '1.1.0':
        needed.append('/pull/170')
    if not all(marker in text for marker in needed):
        raise ValueError('Review the release heading, downloads and first Mac release credit')
    files = {windows: archive(windows, prefix, True), linux: archive(linux, prefix, False)}
    return tag, notes, files


def check_remote_files(entry, files):
    if not entry['draft'] or entry['prerelease']:
        raise ValueError('Expected an unpublished stable draft')
    for path, sha in files.items():
        assets = [f for f in entry['assets'] if f['name'] == path.name]
        if (len(assets) != 1 or assets[0]['state'] != 'uploaded' or assets[0].get('digest') != sha
                or assets[0]['size'] != path.stat().st_size):
            raise ValueError(f'Verify the draft copy of {path.name} before requesting the Mac build')


def parts(windows, tag):
    """Additional Windows components referenced by the main download."""
    prefix = 'MeleeUnlocked-' + tag[1:]
    records = {}
    with zipfile.ZipFile(windows) as z:
        for checksum, suffix in (('compat.sha256', '-compat-win64.zip'), ('rtxpack.sha256', '-RTX-Pack.zip')):
            name = prefix+'/'+checksum
            if name not in z.namelist():
                continue
            if z.getinfo(name).file_size > 512:
                raise ValueError('Unexpected size of '+name)
            fields = z.read(name).decode('ascii').split()
            if len(fields) != 2 or not re.fullmatch(r'[0-9a-f]{64}', fields[0]) or fields[1] != prefix+suffix:
                raise ValueError('Invalid parts reference in '+name)
            records[fields[1]] = 'sha256:'+fields[0]
    return records


def review_parts(tag, records):
    if not records:
        return
    part_tag = 'parts-'+tag[1:]
    entry = gh.api('releases/tags/'+part_tag)
    if entry['tag_name'] != part_tag or entry['draft']:
        raise ValueError('Check that the separate '+part_tag+' release is available')
    for name, sha in records.items():
        assets = [item for item in entry['assets'] if item['name'] == name]
        if (len(assets) != 1 or assets[0]['state'] != 'uploaded' or
                not assets[0].get('size') or assets[0].get('digest') != sha):
            raise ValueError(f'{part_tag} does not have the expected {name}')


def stage(tag, notes, files, *, review=False):
    def git(*args):
        return subprocess.check_output(['git', *args], cwd=ROOT, text=True).strip()
    if git('status', '--porcelain', '--untracked-files=no') or git('branch', '--show-current') != 'main':
        raise ValueError('Check out a clean main branch first')
    revision = git('rev-parse', 'HEAD')
    if not gh.COMMIT.fullmatch(revision) or gh.api('commits/main')['sha'] != revision:
        raise ValueError('The checkout must match the latest GitHub main commit')
    if git('ls-files', '--error-unmatch', notes.relative_to(ROOT).as_posix()) != notes.relative_to(ROOT).as_posix():
        raise ValueError('Commit the release notes first')
    existing = gh.tag_commit(tag)
    if existing and existing != revision:
        raise ValueError('The tag already points to another revision')
    entry = gh.release(tag, required=review)
    if entry is None:
        if review:
            raise ValueError('The pinned draft does not exist')
        subprocess.run(['gh', 'release', 'create', tag, '--repo', gh.REPO, '--target', revision, '--draft',
                        '--title', 'Melee Unlocked '+tag[1:], '--notes-file', str(notes), *map(str, files)], check=True)
        entry = gh.release(tag)
    if gh.resolve(tag, entry) != revision:
        raise ValueError('Draft revision changed')
    check_remote_files(entry, files)
    if (entry.get('body') or '').replace('\r\n', '\n').strip() != notes.read_text(encoding='utf-8-sig').strip():
        raise ValueError('Draft notes differ from the reviewed file')
    mac = gh.inspect(tag, revision)
    if review:
        if not mac:
            raise ValueError('The draft is still missing the Mac download')
        windows = next(p for p in files if p.name.endswith('-win64.zip'))
        review_parts(tag, parts(windows, tag))
        print('Draft metadata, release notes and referenced downloads match.')
        print('Compare the Mac SHA-256 with the successful Mac release job before publishing.')
        print(mac['digest'], mac['name'])
        return
    if mac:
        print('The draft already contains a Mac download. No assets were replaced.')
        return
    subprocess.run(['gh', 'workflow', 'run', 'mac-release.yml', '--repo', gh.REPO, '--ref', 'main',
                    '-f', 'tag='+tag], check=True)
    print('Requested the Mac build. The release remains a draft.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--windows', type=Path, required=True)
    parser.add_argument('--linux', type=Path, required=True)
    action = parser.add_mutually_exclusive_group()
    action.add_argument('--review', action='store_true', help='Read back the draft and its download records without changing it')
    action.add_argument('--stage', action='store_true', help='Create or verify a GitHub draft and request the hosted Mac build')
    args = parser.parse_args()
    tag, notes, files = plan(args.windows, args.linux)
    print(json.dumps(dict(version=tag, notes=notes.name, assets={p.name: h for p, h in files.items()},
                          expected_mac=gh.filename(tag), windows_parts=parts(args.windows, tag)), indent=2))
    if args.stage:
        stage(tag, notes, files)
    elif args.review:
        stage(tag, notes, files, review=True)
    else:
        print('Local checks only. No remote changes.')


if __name__ == '__main__':
    main()
