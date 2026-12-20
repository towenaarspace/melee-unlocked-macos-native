#!/usr/bin/env python3
"""Archive an existing local app unchanged and validate the extracted copy offline."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import zipfile

from audit_bundle import audit
from release_inputs import digest
from sign_notarize import ROOT, preflight


def contents(app):
    records = {}
    for item in sorted(app.rglob('*')):
        if item.is_symlink() or not (item.is_file() or item.is_dir()):
            raise ValueError('Unexpected item in application')
        if item.is_file():
            rel = item.relative_to(app).as_posix()
            records[rel] = (item.stat().st_mode & 0o111, digest(item))
    return records


def verify_zip(archive, appname):
    names = set()
    with zipfile.ZipFile(archive) as z:
        for entry in z.infolist():
            parts = entry.filename.rstrip('/').split('/')
            name = '/'.join(parts).casefold()
            if (parts[0] != appname or any(p in ('', '.', '..') or '\\' in p for p in parts)
                    or name in names or stat.S_ISLNK(entry.external_attr >> 16)):
                raise ValueError('Unexpected or duplicate path in the ZIP')
            names.add(name)
        if not names or z.testzip() is not None:
            raise ValueError('Incomplete or damaged ZIP')
    return len(names)


def archive(app, output, *, unsigned=False, xcode=False):
    if output == app or app in output.parents:
        raise ValueError('Keep local archives outside the source app')
    version = preflight(app)
    audit(app, unsigned=unsigned)
    before = contents(app)
    label = 'unsigned-review' if unsigned else 'local'
    name = f'MeleeUnlocked-{version}-macos-universal-{label}.zip'
    output.mkdir(parents=True, exist_ok=True)
    target = output/name
    if target.exists() or target.is_symlink():
        raise FileExistsError('Choose an empty output directory to preserve prior test archives')
    with tempfile.TemporaryDirectory(dir=output) as work:
        temp = Path(work)
        candidate = temp/name
        subprocess.run(['/usr/bin/ditto', '-c', '-k', '--norsrc', '--noextattr', '--keepParent',
                        app, candidate], check=True)
        entries = verify_zip(candidate, app.name)
        restored = temp/'extracted'/app.name
        subprocess.run(['/usr/bin/ditto', '-x', '-k', candidate, restored.parent], check=True)
        if contents(restored) != before or contents(app) != before:
            raise ValueError('Extracted files or executable permissions changed')
        preflight(restored)
        audit(restored, unsigned=unsigned)
        # A local test archive must never be mistaken for the release download.
        if unsigned:
            if (restored/'Contents/_CodeSignature').exists():
                raise ValueError('Expected a bundle prepared with --unsigned')
        else:
            info = subprocess.run(['/usr/bin/codesign', '-dvv', restored], capture_output=True,
                                  text=True, check=True).stderr
            if 'Signature=adhoc' not in info:
                raise ValueError('Expected the existing local development build')
        signature = 'unsigned review only' if unsigned else 'existing ad hoc'
        files_hash = hashlib.sha256(json.dumps(before, sort_keys=True).encode()).hexdigest()
        data = dict(name=name, version=version, local_only=True, signature=signature,
                    files=len(before), entries=entries, files_sha256=files_hash,
                    sha256=digest(candidate), bytes=candidate.stat().st_size)
        if (output/'extracted').exists():
            raise FileExistsError('Test installation already exists')
        if xcode:
            import archive_xcode
            package = output/f'MeleeUnlocked-{version}-{label}.xcarchive'
            archive_xcode.create(restored, package, version, contents)
            data['xcarchive'] = package.name
        restored.parent.rename(output/'extracted')
        os.link(candidate, target)
    (output/(name+'.sha256')).write_text(f"{data['sha256']}  {name}\n")
    (output/'verification.json').write_text(json.dumps(data, indent=2)+'\n')
    print(json.dumps(data))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--app', type=Path, default=ROOT/'build-mac-universal/MeleeUnlocked.app')
    parser.add_argument('--unsigned', action='store_true', help='Archive the unsigned review tree without launching it')
    parser.add_argument('--xcode', action='store_true', help='Also archive the unchanged app with Xcode signing disabled')
    args = parser.parse_args()
    archive(args.app.resolve(), args.output.resolve(), unsigned=args.unsigned, xcode=args.xcode)
