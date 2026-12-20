#!/usr/bin/env python3
"""Verify the complete shipping layout offline, with no user profile or game launch."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
from pathlib import Path
import plistlib
import re
import subprocess

import bundle_icon
import prepare_content as content
import release_inputs
from sign_notarize import check_architectures, nested_code, PROGRAMS, ROOT


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def verify_layout(app, version):
    c = app/'Contents'
    resources = c/'Resources'
    info = plistlib.loads((c/'Info.plist').read_bytes())
    require(info.get('CFBundleShortVersionString') == info.get('CFBundleVersion') == version,
            'Inconsistent installed version')
    require(info.get('LSMinimumSystemVersion') == '15.0' and
            info.get('LSArchitecturePriority') == ['arm64', 'x86_64'], 'Incorrect system or CPU targets')
    require(info.get('CFBundleIconFile') == 'Launcher.icns' and
            (resources/'Launcher.icns').read_bytes() == bundle_icon.icns((ROOT/'port/app/launcher.ico').read_bytes()),
            'Missing or stale launcher icon')
    notes = ROOT/'release'/f'RELEASE_NOTES_{version}.md'
    if notes.exists():
        require((resources/'RELEASE_NOTES.md').read_bytes() == notes.read_bytes(), 'Release notes are stale')
    if version == '1.1.0':
        require(notes.exists() and '/pull/170' in notes.read_text(), 'First Mac release credit missing')
    for s in (2, 3, 4):
        cache = resources/'shader-seed'/f'gx-gl410-v2-s{s}'
        require((cache/'recipes.bin').stat().st_size > 0 and any(cache.glob('vs-*.glsl')) and
                any(cache.glob('ps-*.glsl')), f'Incomplete {s}x shader cache')
    for name in ['Sys/GC/dsp_coef.bin', 'SysPlayback/GC/dsp_coef.bin', 'Shaders/crt-shaders.pak',
                 'ui/bailey.bmp', 'TrainingMods.md', 'licenses/phillip-slippi-ai-MIT.txt']:
        require((resources/name).stat().st_size > 0, f'Empty {name}')
    for folder in ['StageBuilder', 'ProAI']:
        for file in (content.CONTENT/folder).iterdir():
            require(release_inputs.digest(resources/folder/file.name) == release_inputs.digest(file),
                    f'Missing or stale {file.name}')
    for name in content.NOTICES.values():
        require((resources/'licenses'/name).read_bytes() == (content.CONTENT/'licenses'/name).read_bytes(),
                f'Runtime notice does not match {name}')
    for name in ['melee_game.so', 'melee_game.snapexcl']:
        require(not (resources/name).exists(), 'A single-architecture game was left in the app')
    denied = {f['target'] for f in json.loads((ROOT/'port/sys_deltas/manifest.json').read_text())['files']}
    for file in app.rglob('*'):
        if file.is_symlink() or file.name in denied or file.suffix.lower() in {'.dol', '.rvz', '.slpz', '.p8', '.dSYM'.lower()}:
            raise ValueError(f'Invalid bundled file {file.name}')
    for exe in PROGRAMS:
        require(str(ROOT).encode() not in (c/'MacOS'/exe).read_bytes(), f'{exe} still contains checkout paths')
    return c


def audit(app, *, unsigned=False):
    version = (ROOT/'VERSION').read_text().strip()
    c = verify_layout(app, version)
    binaries = [*(c/'MacOS'/exe for exe in PROGRAMS), *nested_code(c)]
    # Verify the dependency names in every slice, including plug-ins loaded only at run time.
    loads = subprocess.check_output(['/usr/bin/otool', '-arch', 'all', '-l', *binaries], text=True)
    # LC_ID_DYLIB is the library's own name, not a dependency.
    libs = set(re.findall(r'^\s*cmd LC_(?:LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD)_DYLIB\n'
                          r'\s*cmdsize \d+\n\s*name (.+?) \(offset \d+\)$', loads, re.MULTILINE))
    require(libs, 'No library dependencies found')
    for path in libs:
        if path.startswith(('/usr/lib/', '/System/Library/')):
            continue
        require(re.fullmatch(r'@rpath/[-.a-zA-Z0-9_]+\.dylib', path) and
                (c/'Frameworks'/Path(path).name).is_file(), 'Unresolved runtime dependency ' + path)
    check_architectures(c/'Frameworks/libonnxruntime.dylib')
    if unsigned:
        print('Unsigned layout only. Signature verification is outstanding.')
    else:
        subprocess.run(['/usr/bin/codesign', '--verify', '--deep', '--strict', app], check=True)
    print(f'{version} verified {len(binaries)} universal app components, {len(libs)} library names, '
          'icon, Swift launcher, overlays, AI, notices and 2x, 3x and 4x shader caches.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, default=ROOT/'build-mac-universal/MeleeUnlocked.app')
    parser.add_argument('--unsigned', action='store_true', help='Audit an unsigned staging tree only')
    args = parser.parse_args()
    audit(args.app.resolve(), unsigned=args.unsigned)
