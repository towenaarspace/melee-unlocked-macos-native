#!/usr/bin/env python3
"""Prepare the Mac release's read-only training and stage files, without a disc.

Pass a verified base release and the universal runtime archive. Run once to
prepare the private build inputs, then reuse them for routine host updates.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
from pathlib import Path
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
CONTENT = ROOT/'build-mac-content'
WINDOWS = 'MeleeUnlocked-1.1.10-win64.zip'
WINDOWS_SHA = '92de6a64d9b2fd6660dd236fca10015a96a96b0745f924f0c32d52c89b0e551c'
RUNTIME = 'onnxruntime-osx-universal2-1.23.2.tgz'
RUNTIME_SHA = '49ae8e3a66ccb18d98ad3fe7f5906b6d7887df8a5edd40f49eb2b14e20885809'
STAGES = ('base_battlefield.overlay.dat', 'base_finaldestination.overlay.dat', 'VERSION', 'README.txt', 'LICENSE.md')
MODELS = ('fox_d18_imitation_v3.onnx', 'marth_d18_imitation_v3.onnx',
          'yoshi_d18_imitation_v3.onnx', 'falco_d18_mang0_v1.onnx')
NOTICES = {'LICENSE': 'onnxruntime.txt', 'ThirdPartyNotices.txt': 'onnxruntime-third-party.txt'}


def checked(path, sha):
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != sha:
        raise SystemExit(f'Missing or incorrect SHA-256 for {path.name}')
    return path


def validate(content=CONTENT):
    stage = content/'StageBuilder'
    upstream = ROOT/'sourceport/game/mexstages/stagebuilder/UPSTREAM'
    files = [stage/name for name in STAGES] + [content/'licenses'/name for name in NOTICES.values()]
    files += [content/'libonnxruntime.dylib', content/'ProAI/catalog.json']
    for f in files:
        if not f.is_file() or not f.stat().st_size or f.is_symlink():
            raise SystemExit(f'Missing release content {f.name}. Run port/mac/prepare_content.py first.')
    if (stage/'VERSION').read_text().strip() != upstream.read_text().strip():
        raise SystemExit('Stage Builder kit is for a different game revision. Rebuild the kit first.')
    catalog = json.loads((content/'ProAI/catalog.json').read_text())
    entries = {m['file']: m for m in catalog['models']}
    if catalog['version'] != 1 or len(entries) != len(catalog['models']):
        raise SystemExit('Invalid training catalog')
    for name in MODELS:
        entry = entries.get(name)
        if not entry or checked(content/'ProAI'/name, entry['sha256']).stat().st_size != entry['size']:
            raise SystemExit(f'Invalid training file {name}')


def prepare(archives, content=CONTENT):
    windows = checked(archives/WINDOWS, WINDOWS_SHA)
    runtime = checked(archives/RUNTIME, RUNTIME_SHA)
    def store(name, data):
        out = content/name
        out.parent.mkdir(exist_ok=True, parents=True)
        if out.exists() and (out.is_symlink() or out.read_bytes() != data):
            raise SystemExit(f'Refusing to overwrite different release content {out}')
        if not out.exists():
            with out.open('xb') as writer:
                writer.write(data)
    with zipfile.ZipFile(windows) as base:
        for folder, filenames in [('StageBuilder', STAGES), ('ProAI', (*MODELS, 'catalog.json'))]:
            for name in filenames:
                store(f'{folder}/{name}', base.read(f'{WINDOWS[:-len("-win64.zip")]}/{folder}/{name}'))
    with tarfile.open(runtime) as archive:
        prefix = './' + RUNTIME[:-4] + '/'
        for name, target in NOTICES.items():
            store('licenses/' + target, archive.extractfile(prefix + name).read())
        store('libonnxruntime.dylib', archive.extractfile(prefix + 'lib/libonnxruntime.dylib').read())
        (content/'libonnxruntime.dylib').chmod(0o755)
    validate(content)
    print('Verified two Stage Builder overlays, four training models, runtime and notices.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archives', type=Path, help=f'Directory containing {WINDOWS} and {RUNTIME}')
    prepare(parser.parse_args().archives)
