#!/usr/bin/env python3
"""Fork: build the Apple Silicon MeleeUnlocked.app (Metal, CoreAudio, High FPS) from a private inputs kit.

The official runner (runner_build.py, release_inputs.py) builds a universal app from a kit with both game
toolchains and signs it with Developer ID. This fork ships arm64 only, signed ad hoc, so its kit holds the arm64
toolchain, a portable SDL2, MoltenVK, the tools, the pinned game source archive, the two generated headers and the
release content. The checks on the kit are release_inputs.py's own (same pack and restore code, this file list).

  python3 port/mac/fork_release.py pack <dir>             make mac-build-inputs-arm64.tar.gz from build-mac-deps
  python3 port/mac/fork_release.py restore <kit> --sha256 <hex>   unpack it into a clean checkout (CI)
  python3 port/mac/fork_release.py build                  game library, app, ad hoc signature and release zip
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

import prepare_content
import release_inputs
import runner_build
from build_full import DEPS, ROOT, mac_build_version

KIT = 'mac-build-inputs-arm64.tar.gz'
APP = ROOT/'build-mac-full-arm64/MeleeUnlocked.app'


def inputs():
    for name in ['gcc/aarch64-unknown-linux-gnu', 'sdl2/include/SDL2', 'sdl2/lib/libSDL2-2.0.0.dylib',
                 'moltenvk/libMoltenVK.dylib', 'moltenvk/LICENSE',
                 'tools/bin/glslangValidator', 'tools/bin/spirv-cross', 'tools/bin/xdelta3', release_inputs.SOURCE]:
        yield DEPS/name, Path('build-mac-deps')/name
    for name in release_inputs.HEADERS:
        yield ROOT/release_inputs.GEN/name, release_inputs.GEN/name
    for name in [Path('libonnxruntime.dylib'), Path('ProAI/catalog.json'),
                 *(Path('ProAI')/n for n in prepare_content.MODELS),
                 *(Path('StageBuilder')/n for n in prepare_content.STAGES),
                 *(Path('licenses')/n for n in prepare_content.NOTICES.values())]:
        yield prepare_content.CONTENT/name, Path('build-mac-content')/name


release_inputs.inputs = inputs   # pack() and restore() read the list through the module


def zip_name():
    return f'MeleeUnlocked-macos-arm64-{mac_build_version()}.zip'


def build():
    for key in list(os.environ):
        if key.startswith(('MELEE_', 'MU_')):
            del os.environ[key]
    runner_build.prepare()
    runner_build.ARCHES = ('arm64',)
    runner_build.libraries()
    os.environ.update(MELEE_MAC_ARCH='arm64', MELEE_MAC_MOLTENVK=str(DEPS/'moltenvk'))
    subprocess.run([sys.executable, '-B', str(ROOT/'port/mac/build_full.py'), '--arch', 'arm64'], cwd=ROOT, check=True)
    # Nothing in the shipped app may point at the build machine (a Homebrew SDL, say).
    for exe in [APP/'Contents/MacOS/MeleeUnlocked', APP/'Contents/MacOS/MeleeUnlockedLauncher']:
        links = subprocess.run(['/usr/bin/otool', '-L', exe], capture_output=True, text=True, check=True).stdout
        bad = [l.split()[0] for l in links.splitlines()[1:] if l.split() and l.split()[0].startswith(('/opt/', '/usr/local/', str(Path.home())))]
        if bad:
            raise SystemExit(f'{exe.name} links {", ".join(bad)}: build with the kit\'s portable SDL')
    subprocess.run(['/usr/bin/codesign', '--force', '--deep', '-s', '-', APP], check=True)
    subprocess.run(['/usr/bin/codesign', '--verify', '--deep', '--strict', APP], check=True)
    out = APP.parent/zip_name()
    out.unlink(missing_ok=True)
    subprocess.run(['/usr/bin/ditto', '-c', '-k', '--keepParent', APP, out], check=True)
    print(out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='mode', required=True)
    p = sub.add_parser('pack'); p.add_argument('dir', type=Path)
    r = sub.add_parser('restore'); r.add_argument('kit', type=Path); r.add_argument('--sha256', required=True)
    sub.add_parser('build')
    sub.add_parser('zip-name')
    args = parser.parse_args()
    if args.mode == 'pack':
        release_inputs.pack(args.dir/KIT)
    elif args.mode == 'restore':
        release_inputs.restore(args.kit, args.sha256)
    elif args.mode == 'build':
        build()
    else:
        print(zip_name())
