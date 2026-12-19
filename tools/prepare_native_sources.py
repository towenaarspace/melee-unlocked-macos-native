"""Apply the released native adaptations to the pinned public Melee submodule."""
import argparse
from pathlib import Path
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
BASE = '039c4bf4ca33338c35d21901ad19b7ede19d19ad'


def prepare(decomp, archive=None):
    # Applied in order. meleevs-native.patch holds MeleeVS's own edits (#if MU_MELEEVS), kept apart
    # so they stay readable and rebase on their own. stagebuilder-native.patch (this fork) attaches the
    # Stage Builder's in-game editor to Battlefield and Final Destination (#ifdef MU_NATIVE).
    patches = [ROOT / 'sourceport/patches' / name
               for name in ('melee-native.patch', 'meleevs-native.patch', 'movement-assists-native.patch',
                            'squad-falcon-20xx-native.patch', 'squad-random-stage-switches.patch',
                            'stagebuilder-native.patch', 'battlefield-background.patch')]
    patches = [p for p in patches if p.exists()]
    def git(*args):
        return subprocess.run(['git', '-C', str(decomp), *args], capture_output=True, text=True)
    def apply_patch(patch, *options):
        # GitHub tarballs use LF while Windows git archives can use CRLF.
        # The Falcon and stage-switch patches are tracked with LF in either case.
        whitespace = ['--ignore-space-change'] if patch.name in {
            'squad-falcon-20xx-native.patch', 'squad-random-stage-switches.patch', 'battlefield-background.patch'
        } else []
        return git('apply', *whitespace, *options, str(patch))
    def applied(patch):
        return apply_patch(patch, '--reverse', '--check').returncode == 0
    if archive:
        top = git('rev-parse', '--show-toplevel')
        if top.returncode or Path(top.stdout.strip()).resolve() != decomp.resolve():
            subprocess.run(['git', '-C', str(decomp), 'init', '-q'], check=True)
    # Check from the newest patch backwards, because later patches may touch
    # the context of earlier ones.
    start = next((i + 1 for i in range(len(patches) - 1, -1, -1) if applied(patches[i])), 0)
    if start == len(patches):
        print('Native Melee sources are already prepared.')
        return
    if start:
        pass  # the tree checks below already ran when the earlier patches went on
    elif archive:
        # git archives lack .git. Verify both their embedded pinned commit and
        # every extracted file before applying; never accept an arbitrary tree.
        with archive.open('rb') as stream:
            commit = subprocess.run(['git', 'get-tar-commit-id'], stdin=stream,
                                    capture_output=True, text=True)
        if commit.returncode or commit.stdout.strip() != BASE:
            raise SystemExit('Archive is not the pinned Melee commit')
        with tarfile.open(archive) as tree:
            for member in tree.getmembers():
                if member.isdir():
                    continue
                if not member.isfile() or Path(member.name).is_absolute() or '..' in Path(member.name).parts:
                    raise SystemExit('Unsupported archive member')
                path = decomp / member.name
                if not path.is_file() or path.is_symlink() or path.read_bytes() != tree.extractfile(member).read():
                    raise SystemExit('Extracted Melee sources differ from the pinned archive')
    else:
        head = git('rev-parse', 'HEAD')
        if head.returncode or head.stdout.strip() != BASE:
            raise SystemExit('Initialize the pinned sources first: git submodule update --init sourceport/extern/melee')
        status = git('status', '--porcelain', '--untracked-files=no')
        if status.returncode or status.stdout.strip():
            raise SystemExit('Melee sources have local changes. Use a clean checkout before applying the native patch.')
    for patch in patches[start:]:
        check = apply_patch(patch, '--check')
        if check.returncode:
            raise SystemExit(check.stderr)
        result = apply_patch(patch)
        if result.returncode:
            raise SystemExit(result.stderr)
    print('Prepared the released native Melee sources.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--decomp', type=Path, default=ROOT / 'sourceport/extern/melee')
    parser.add_argument('--archive', type=Path, help='pinned git archive used to populate --decomp')
    args = parser.parse_args()
    prepare(args.decomp, args.archive)
