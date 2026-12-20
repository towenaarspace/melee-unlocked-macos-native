#!/usr/bin/env python3
"""Builds the Mods page's patch tool for the Mac app: xdelta3 3.0.11 (port/third_party/mod_tools/SOURCES.txt), one
universal program (arm64 and x86_64) with its LZMA, DJW and FGK secondary compressors, as the Windows xdelta3 reads
patches made with any of them. LZMA comes from macOS's own liblzma; only its header is needed at build time.

Unpacking (.zip, .7z, .tar.gz) needs no program of ours on a Mac: the launcher uses the system's bsdtar.

    python3 port/mac/build_mod_tools.py            -> $MELEE_MAC_DEPS/tools/bin/xdelta3
Inputs: $MELEE_MAC_DEPS/dl/xdelta/xdelta-3.0.11.tar.gz (fetched once, checked against its SHA-256), and lzma.h from
$MELEE_MAC_LZMA_INCLUDE (default /opt/homebrew/include, Homebrew's xz).
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEPS = Path(os.environ.get('MELEE_MAC_DEPS', str(ROOT / 'build-mac-deps'))).resolve()
LZMA_INCLUDE = Path(os.environ.get('MELEE_MAC_LZMA_INCLUDE', '/opt/homebrew/include'))
URL = 'https://github.com/jmacd/xdelta/archive/refs/tags/v3.0.11.tar.gz'
SHA256 = '28278a4d73127f3d2b00bbde179f8ee1f289ccd3f7f2ac7cd837f6580f90a7b7'
OUT = DEPS / 'tools/bin/xdelta3'


def source_archive():
    archive = DEPS / 'dl/xdelta/xdelta-3.0.11.tar.gz'
    if not archive.exists():
        archive.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(URL) as r, open(archive, 'wb') as f:
            shutil.copyfileobj(r, f)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != SHA256:
        sys.exit(f'{archive} is not the xdelta 3.0.11 source (sha256 {digest})')
    return archive


def main():
    if not (LZMA_INCLUDE / 'lzma.h').exists():
        sys.exit(f'lzma.h is not in {LZMA_INCLUDE}: set MELEE_MAC_LZMA_INCLUDE (Homebrew: brew install xz)')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        with tarfile.open(source_archive()) as t:
            # Its plain files and folders only (its few links are autotools helpers the build does not use), and
            # nothing outside the folder.
            members = [m for m in t.getmembers() if (m.isfile() or m.isdir())
                       and not m.name.startswith('/') and '..' not in Path(m.name).parts]
            t.extractall(tmp, members=members)
        src = next(tmp.glob('xdelta-*/xdelta3'))
        # Only liblzma's headers, so nothing else of Homebrew's reaches the build.
        inc = tmp / 'include'
        inc.mkdir()
        shutil.copy2(LZMA_INCLUDE / 'lzma.h', inc / 'lzma.h')
        shutil.copytree(LZMA_INCLUDE / 'lzma', inc / 'lzma')
        sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True, check=True).stdout.strip()
        defines = ['XD3_MAIN=1', 'XD3_POSIX=1', 'XD3_USE_LARGEFILE64=1', 'SECONDARY_DJW=1', 'SECONDARY_FGK=1',
                   'SECONDARY_LZMA=1', 'EXTERNAL_COMPRESSION=0', 'SHELL_TESTS=0', 'REGRESSION_TEST=0', 'XD3_DEBUG=0',
                   'SIZEOF_SIZE_T=8', 'SIZEOF_UNSIGNED_LONG_LONG=8', 'XD3_ENCODER=1']
        OUT.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(['xcrun', 'clang', '-arch', 'arm64', '-arch', 'x86_64', '-mmacosx-version-min=11.0', '-O2', '-w',
                        '-isysroot', sdk, '-I', str(inc), '-I', str(src), *['-D' + d for d in defines],
                        str(src / 'xdelta3.c'), '-llzma', '-o', str(OUT)], check=True)
    print(OUT)


if __name__ == '__main__':
    main()
