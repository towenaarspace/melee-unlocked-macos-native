#!/usr/bin/env python3
"""Run under nice -n 15 with MELEE_CHECK_DISC and optional --app bundles for offline stage checks."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT/'port/mac'))
sys.path.insert(0, str(ROOT/'tools/yougame_menu'))
from prepare_content import CONTENT, STAGES
from sysfile import iso_files


def disc_input():
    source = os.environ.get('MELEE_CHECK_DISC', '')
    if not source or {'Desktop', 'Downloads', 'Documents'}.intersection(Path(source).parts):
        raise SystemExit('Set MELEE_CHECK_DISC to the isolated local disc image')
    path = Path(source).resolve(strict=True)
    if {'Desktop', 'Downloads', 'Documents'}.intersection(path.parts) or path.stat().st_nlink != 1:
        raise SystemExit('Use an isolated local disc image')
    data = bytearray()
    with path.open('rb') as disc:
        if disc.read(8) != b'GALE01\x00\x02':
            raise SystemExit('Expected an NTSC 1.02 disc')
        files = iso_files(path)
        for name in ('GrNBa.dat', 'GrNLa.dat'):
            offset, size = files[name]
            if not 0 < size < 8*1024*1024:
                raise SystemExit('Unexpected stage size')
            disc.seek(offset)
            stage = disc.read(size)
            if len(stage) != size:
                raise SystemExit('Short stage read')
            data.extend(struct.pack('=I', size))
            data.extend(stage)
    return data


def compile_probe(temp, arch, env):
    app = temp/'Stage Test 日本語.app/Contents'
    exe = app/'MacOS'/arch
    exe.parent.mkdir(parents=True, exist_ok=True)
    flags = ['-arch', arch, '-mmacosx-version-min=15', '-I'+str(ROOT/'port/mac'),
             '-I'+str(ROOT/'port/runtime/host'), '-I'+str(ROOT/'port/runtime/abi'),
             '-I'+str(ROOT/'sourceport/game/mexstages/stagebuilder_fork')]
    obj = temp/(arch+'.o')
    for command in (['/usr/bin/clang', '-std=c11', '-c', HERE/'merge.c', '-o', obj],
                    ['/usr/bin/clang++', '-std=c++17', HERE/'probe.cpp',
                     ROOT/'port/mac/linux_abi_arm64.cpp', obj, '-o', exe]):
        subprocess.run([*command, *flags], env=env, cwd=temp, check=True)
    return exe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', action='append', default=[], type=Path)
    args = parser.parse_args()
    if os.getpriority(os.PRIO_PROCESS, 0) < 15:
        raise SystemExit('Run this probe under nice -n 15')
    prepared = CONTENT/'StageBuilder'
    upstream = ROOT/'sourceport/game/mexstages/stagebuilder/UPSTREAM'
    if (prepared/'VERSION').read_text().strip() != upstream.read_text().strip():
        raise SystemExit('Mismatched Stage Builder version')
    kits, bundles = [prepared], []
    for app in args.app:
        resources = app.resolve()/'Contents/Resources'
        manifest = json.loads((resources/'build-manifest.json').read_text())
        builds = [manifest] if 'arch' in manifest else [manifest[a] for a in ('arm64', 'x86_64')]
        bundles.append({entry['arch']: entry['version'] for entry in builds})
        kits.append(resources/'StageBuilder')
    for kit in kits:
        for name in STAGES:
            file = kit/name
            if file.is_symlink() or not file.is_file() or file.read_bytes() != (prepared/name).read_bytes():
                raise SystemExit('Missing or different packaged file '+name)

    with tempfile.TemporaryDirectory(prefix='mu-stages-', dir='/private/tmp') as work:
        temp = Path(work)
        curl = temp/'curl'
        curl.write_text('#!/bin/sh\nexit 77\n')
        curl.chmod(0o700)
        env = dict(HOME=work, TMPDIR=work, PATH=work+':/usr/bin:/bin:/usr/sbin:/sbin',
                   SDL_MAC_BACKGROUND_APP='1', SDL_AUDIODRIVER='dummy', LANG='en_US.UTF-8')
        binaries = [compile_probe(temp, arch, env) for arch in ('arm64', 'x86_64')]
        data = disc_input()
        first = None
        for exe in binaries:
            profile = temp/('profile '+exe.name)
            for category in ('base', 'exports', 'imports', 'downloads'):
                (profile/'Mods/StageBuilder'/category).mkdir(parents=True)
            (profile/'StageBuilder').mkdir()
            (profile/'.stage-test').touch()
            private = dict(env, HOME=str(profile), TMPDIR=str(profile))
            resources = exe.parent.parent/'Resources/StageBuilder'
            resources.mkdir(parents=True, exist_ok=True)
            subprocess.run([exe, 'missing'], cwd=profile, env=private, check=True)
            for kit in kits:
                files = [resources/name for name in STAGES if name.endswith('.overlay.dat')]
                for file in files:
                    file.symlink_to(kit/file.name)
                try:
                    digest = subprocess.run([exe, 'merge'], cwd=profile, env=private, check=True,
                                            input=data, stdout=subprocess.PIPE).stdout
                finally:
                    for file in files:
                        file.unlink()
                if len(digest) != 64 or digest[:32] == digest[32:] or (first and first != digest):
                    raise SystemExit('Stage joins differ across architectures or bundles')
                first = digest
        print(json.dumps(dict(status='pass', architectures=[p.name for p in binaries],
                              stages=['Battlefield', 'Final Destination'], bundles=bundles,
                              joins=2*len(binaries)*len(kits), matching_across_architectures=True,
                              missing_bundle=True, local_profile=True, truncated_inputs=True,
                              duplicate_merge_rejected=True)))


if __name__ == '__main__':
    main()
