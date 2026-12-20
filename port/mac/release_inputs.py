#!/usr/bin/env python3
"""Create or restore the private, version-independent inputs for the Mac runner."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from collections import deque
import hashlib
import os
from pathlib import Path, PurePosixPath
import posixpath
import re
import subprocess
import tarfile
import tempfile

import prepare_content
from build_full import DEPS, ROOT

KIT = 'mac-build-inputs.tar.gz'
GEN = Path('build-mac-full/gen/port-generated')
HEADERS = ('guest_symbols.h', 'hle_decls.h')
SOURCE = 'dl/melee-039c4bf4-flat.tar'


def inputs():
    for name in ['gcc/aarch64-unknown-linux-gnu', 'gcc/x86_64-unknown-linux-gnu',
                 'sdl2/include/SDL2', 'sdl2/lib/libSDL2-2.0.0.dylib', 'shader-seed',
                 'tools/bin/glslangValidator', 'tools/bin/spirv-cross', 'tools/bin/xdelta3', SOURCE]:
        yield DEPS/name, Path('build-mac-deps')/name
    for name in HEADERS:
        yield ROOT/GEN/name, GEN/name
    for name in [Path('libonnxruntime.dylib'), Path('ProAI/catalog.json'),
                 *(Path('ProAI')/n for n in prepare_content.MODELS),
                 *(Path('StageBuilder')/n for n in prepare_content.STAGES),
                 *(Path('licenses')/n for n in prepare_content.NOTICES.values())]:
        yield prepare_content.CONTENT/name, Path('build-mac-content')/name


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as f:
        for part in iter(lambda: f.read(1024*1024), b''):
            result.update(part)
    return result.hexdigest()


def check_entry(entry, allowed):
    name = PurePosixPath(entry.name)
    if (not name.parts or name.is_absolute() or '..' in name.parts or '\\' in entry.name
            or any(p.startswith('.') for p in name.parts)
            or name.suffix.lower() in ('.iso', '.dol', '.gcm', '.rvz', '.slp', '.slpz',
                                       '.pem', '.key', '.p12', '.p8', '.mobileprovision', '.pfx', '.cer',
                                       '.certsigningrequest', '.keychain', '.keychain-db')
            or name.name.lower() in ('launcher.ini', 'user.json', 'port-settings.ini', 'agent-test.json')
            or not any(path == name or path in name.parents for path in allowed)):
        raise ValueError(f'Unexpected build input {entry.name}')
    if entry.issym() or entry.islnk():
        base = name.parent if entry.issym() else PurePosixPath()
        dest = PurePosixPath(posixpath.normpath(str(base / entry.linkname)))
        if (not entry.linkname or '\\' in entry.linkname or dest.is_absolute() or '..' in dest.parts
                or not any(dest == p or p in dest.parents for p in allowed)):
            raise ValueError('Build kit link leaves the selected inputs')
    elif not (entry.isfile() or entry.isdir()):
        raise ValueError('Unsupported file type in build kit')
    return name


def pack(target):
    prepare_content.validate()
    allowed = {PurePosixPath(name) for _, name in inputs()}
    def normalized(entry):
        if entry.name.endswith('/.DS_Store'):
            return None
        check_entry(entry, allowed)
        entry.uid = entry.gid = entry.mtime = 0
        entry.uname = entry.gname = ''
        entry.pax_headers.clear()
        return entry
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as temp:
        out = Path(temp)/KIT
        with tarfile.open(out, 'w:gz', compresslevel=3, dereference=False) as archive:
            for src, dst in inputs():
                if src.is_symlink():
                    raise ValueError(f'Unexpected top-level link {src.name}')
                archive.add(src, arcname=dst.as_posix(), filter=normalized)
        out.chmod(0o600)
        # A private input archive is never silently replaced.
        os.link(out, target)
    print(f'{digest(target)}  {target.name}')


def validate_links(links, seen, allowed):
    # The sysroot uses links through directory aliases, e.g.
    # lib64 -> lib. Resolve each part
    # in the archive before extraction, including nested aliases and "..".
    if allowed & links.keys() or any(p in links for name in seen for p in name.parents):
        raise ValueError('Unexpected linked directory in the build kit')
    for name in links:
        path, pending = PurePosixPath(), deque(name.parts)
        count = 0
        while pending:
            part = pending.popleft()
            if part == '..':
                if not path.parts:
                    raise ValueError('Build kit link leaves the checkout')
                path = path.parent
                continue
            item = path / part
            if item not in links:
                path = item
                continue
            count += 1
            if count > 32:
                raise ValueError('Circular or excessively deep build kit links')
            target, hard = links[item]
            if hard:
                path = PurePosixPath()
            pending.extendleft(reversed(target.parts))
        if path not in seen:
            raise ValueError('Build kit link has no selected target')


def restore(archive, expected, root=ROOT):
    if not re.fullmatch('[0-9a-f]{64}', expected) or digest(archive) != expected:
        raise ValueError('The private Mac input archive does not match the pinned SHA-256')
    allowed = {PurePosixPath(name) for _, name in inputs()}
    for folder in {path.parts[0] for path in allowed}:
        if (root/folder).exists() or (root/folder).is_symlink():
            raise ValueError('Restore requires a clean checkout')
    seen, links = set(), {}
    with tarfile.open(archive, 'r|gz') as tar:
        for member in tar:
            name = check_entry(member, allowed)
            if name in seen:
                raise ValueError(f'Duplicate build input {name}')
            seen.add(name)
            if member.issym() or member.islnk():
                links[name] = (PurePosixPath(member.linkname), member.islnk())
    validate_links(links, seen, allowed)
    if allowed - seen:
        raise ValueError('Build inputs incomplete')
    subprocess.run(['/usr/bin/tar', '-xzf', archive, '-C', root], check=True)
    for path in seen:
        f = root / path
        if f.is_symlink() and not f.resolve(strict=True).is_relative_to(root.resolve()):
            raise ValueError('Extracted link outside build directory')
    prepare_content.validate(root/'build-mac-content')
    print(f'Verified and restored {len(seen)} private build input entries.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--pack', type=Path)
    mode.add_argument('--restore', type=Path)
    parser.add_argument('--sha256')
    args = parser.parse_args()
    if args.pack:
        pack(args.pack)
    elif not args.sha256:
        parser.error('Restoring a kit requires --sha256')
    else:
        restore(args.restore, args.sha256)
