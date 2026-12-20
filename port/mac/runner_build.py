#!/usr/bin/env python3
"""Build both game libraries and the universal Mac app in a clean release checkout."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from pathlib import Path
import os
import shutil
import subprocess
import sys

from build_full import ROOT
from release_inputs import SOURCE

DEPS = ROOT/'build-mac-deps'
PYTHON = [sys.executable, '-B']
ARCHES = ('x86_64', 'arm64')


def run(*cmd):
    subprocess.run([str(v) for v in cmd], cwd=ROOT, check=True)


def prepare():
    # The private kit includes the verified public source archive, never a disc or executable dump.
    archive = DEPS/SOURCE
    sources = ROOT/'sourceport/extern/melee'
    if sources.is_symlink() or (sources.exists() and any(sources.iterdir())):
        raise SystemExit('Use a clean checkout without initialized game submodules.')
    sources.mkdir(parents=True, exist_ok=True)
    run('/usr/bin/tar', '-xf', archive, '-C', sources)
    run(*PYTHON, 'tools/prepare_native_sources.py', '--archive', archive)
    fix_car_offset(sources)


def fix_car_offset(sources):
    # The Mac game loader maps disc pointers above 4 GiB. DP already widens
    # the archive base. Widening a relative byte count adds that base twice.
    path = sources/'src/melee/gr/grfzerocar.c'
    data = path.read_bytes()
    old = (b'(DynamicModelDesc*) ((u8*) MU_Z(offset) +\n'
           b'                                 (uintptr_t) DP(archive->unk4->unk8))')
    fixed = b'(DynamicModelDesc*) ((u8*) DP(archive->unk4->unk8) + offset)'
    if data.count(fixed) == 1 and old not in data:
        return
    if data.count(old) != 1 or fixed in data:
        raise SystemExit('Review Mute City car offsets after the native source change')
    path.write_bytes(data.replace(old, fixed))


def source_date():
    # The training screen embeds __DATE__ and __TIME__. Keep the game digest
    # stable when the same game sources are rebuilt in a different checkout.
    value = os.environ.get('SOURCE_DATE_EPOCH')
    if value is None:
        value = subprocess.check_output(
            ['git', 'log', '-1', '--format=%ct', '--', 'sourceport/game', 'sourceport/cmake',
             'sourceport/extern/melee'], cwd=ROOT, text=True).strip()
    if not value.isascii() or not value.isdecimal() or not 0 < int(value) < 2**34:
        raise SystemExit('Set SOURCE_DATE_EPOCH to the game revision timestamp')
    return value


def libraries():
    os.environ['SOURCE_DATE_EPOCH'] = source_date()
    os.environ['TZ'] = 'UTC'
    for arch in ARCHES:
        dest = ROOT/('build-mac-x86-game' if arch == 'x86_64' else 'build-mac-arm64-game')
        src = 'x86_64' if arch == 'x86_64' else 'aarch64'
        tool = DEPS/'gcc'/f'{src}-unknown-linux-gnu'
        if not (tool/'bin'/f'{src}-unknown-linux-gnu-gcc').is_file():
            raise SystemExit(f'Missing {arch} game toolchain')
        # CMake's nested compiler checks load the toolchain file again with a fresh cache.
        os.environ[f'MU_{src.upper()}_TOOLCHAIN'] = str(tool)
        run('cmake', '-S', 'sourceport/game', '-B', dest, '-G', 'Ninja',
            f'-DMU_{src.upper()}_TOOLCHAIN={tool}',
            f'-DCMAKE_TOOLCHAIN_FILE={ROOT}/sourceport/cmake/linux-{src}.cmake')
        run('cmake', '--build', dest, '--target', 'melee_game', '-j', '3')
        inputs = ROOT/'build-mac-input'/('arm64' if arch == 'arm64' else '')
        if any((inputs/name).is_symlink() for name in ['.', 'Sys', 'Sys/GC', 'Sys/GC/dsp_coef.bin',
                                                        'melee_game.so', 'melee_game.snapexcl']):
            raise SystemExit('Use a clean release checkout with no shared build inputs')
        (inputs/'Sys/GC').mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT/'port/slippi_sys/GC/dsp_coef.bin', inputs/'Sys/GC/dsp_coef.bin')
        for name in ['melee_game.so', 'melee_game.snapexcl']:
            shutil.copy2(dest/name, inputs/name)


def hosts(unsigned=False):
    options = ['--unsigned'] if unsigned else []
    for arch in ARCHES:
        os.environ['MELEE_MAC_ARCH'] = arch
        run(*PYTHON, 'port/mac/build_full.py', '--arch', arch, *options)
    run(*PYTHON, 'port/mac/package_full.py', '--universal', *options)
    run(*PYTHON, 'port/mac/sign_notarize.py', '--check-only')
    run(*PYTHON, 'port/mac/audit_bundle.py', *options)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--unsigned', action='store_true', help='Build without signing commands')
    parser.add_argument('--stage', choices=('all', 'libraries', 'hosts'), default='all')
    args = parser.parse_args()
    for key in list(os.environ):
        if key.startswith(('MELEE_', 'MU_')):
            del os.environ[key]
    if args.stage in ('all', 'libraries'):
        prepare()
        libraries()
    if args.stage in ('all', 'hosts'):
        hosts(args.unsigned)


if __name__ == '__main__':
    main()
