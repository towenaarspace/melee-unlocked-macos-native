#!/usr/bin/env python3
"""Build the Stage Builder's base stage kit (the release's StageBuilder/ folder) for a full release.

The kit is data only: the overlays that the game joins onto the player's own Battlefield and Final Destination
files to make the in-game editor's base stages (mexstages/stagebuilder_fork/sb_base.c), plus VERSION, LICENSE.md and
README.txt. It comes from the GHCANX/melee-stagebuilder commit that the game's module was copied from
(sourceport/game/mexstages/stagebuilder/UPSTREAM), built with that commit's hsdtool (.NET 10 SDK) and base_plan.py.
No game data is read or written.

    python3 tools/build_stagebuilder_kit.py                 # -> build-stagebuilder-kit/StageBuilder
    python3 tools/build_stagebuilder_kit.py --source DIR    # use a melee-stagebuilder checkout instead of cloning

tools/build_linux_release.sh runs it, and tools/package_linux_release.py / package_release.py put the folder beside
the game, so a normal full build ships the Stage Builder with no separate release on top.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
REPO = 'https://github.com/GHCANX/melee-stagebuilder'
HOSTS = ('battlefield', 'finaldestination')   # what the release carries
EXTRA_HOSTS = ('dreamland', 'yoshistory', 'fountain')   # downloaded with a stage that needs one: WORK/extra-bases
README = """The Stage Builder's base stage kit, from GHCANX/melee-stagebuilder {sha}.
Keep this folder beside the game. The game joins these overlays (the editor's live pool, collision and
backdrop, no game data) onto the stage files from your own disc to make the editor's base stages, in
memory. Nothing in this folder is a program. The overlays are under PolyForm Noncommercial 1.0.0
(LICENSE.md), separate from the GPL game library.
"""


def run(*command, cwd=None):
    command = [str(c) for c in command]
    print('+ ' + ' '.join(command), flush=True)
    subprocess.run(command, check=True, cwd=cwd)


def find_dotnet():
    for candidate in (os.environ.get('DOTNET'), shutil.which('dotnet'),
                      str(Path.home() / '.dotnet/dotnet'), '/usr/share/dotnet/dotnet', '/usr/lib/dotnet/dotnet'):
        if candidate and Path(candidate).is_file():
            sdks = subprocess.run([candidate, '--list-sdks'], capture_output=True, text=True).stdout
            if any(line.split('.')[0].isdigit() and int(line.split('.')[0]) >= 10 for line in sdks.splitlines()):
                return candidate
    raise SystemExit(
        'build_stagebuilder_kit: the Stage Builder kit needs the .NET 10 SDK (or newer) to build hsdtool.\n'
        '  Debian/Ubuntu, no root needed:\n'
        '    curl -sSL https://dot.net/v1/dotnet-install.sh | bash -s -- --channel 10.0\n'
        '  (installs to ~/.dotnet, which this script finds by itself), or set DOTNET=/path/to/dotnet.')


def checkout(sha, work):
    """A melee-stagebuilder tree at sha, cloned into work/src (reused when it is already there)."""
    src = work / 'src'
    if not (src / '.git').is_dir():
        if src.exists():
            shutil.rmtree(src)
        run('git', 'init', '-q', src)
        run('git', '-C', src, 'remote', 'add', 'origin', REPO)
    have = subprocess.run(['git', '-C', str(src), 'cat-file', '-e', sha + '^{commit}'], capture_output=True)
    if have.returncode:
        run('git', '-C', src, 'fetch', '-q', '--depth=1', 'origin', sha)
    run('git', '-C', src, 'checkout', '-q', '--force', sha)
    return src


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--source', type=Path, help='a melee-stagebuilder checkout (default: clone the UPSTREAM commit)')
    parser.add_argument('--work', type=Path, default=ROOT / 'build-stagebuilder-kit',
                        help='work folder; the kit is written to WORK/StageBuilder (default build-stagebuilder-kit)')
    args = parser.parse_args()

    sha = (ROOT / 'sourceport/game/mexstages/stagebuilder/UPSTREAM').read_text().strip()
    if len(sha) != 40 or any(c not in '0123456789abcdef' for c in sha):
        raise SystemExit(f'build_stagebuilder_kit: UPSTREAM is not a commit id: {sha!r}')
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    dotnet = find_dotnet()
    src = args.source.resolve() if args.source else checkout(sha, work)
    if args.source:
        head = subprocess.run(['git', '-C', str(src), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        if head and head != sha:
            print(f'warning: {src} is at {head}, UPSTREAM is {sha}', file=sys.stderr)

    tool = work / 'hsdtool'
    run(dotnet, 'build', src / 'hsdtool', '-c', 'Release', '-o', tool, '--nologo', '-v', 'q')
    plans = work / 'plans'
    plans.mkdir(exist_ok=True)
    # base_plan.py needs only the standard library (bake.py, stagedoc.py); -I keeps the current folder out.
    run(sys.executable, '-I', src / 'stagebuilder/base_plan.py', plans)

    out = work / 'StageBuilder'
    if out.exists():
        shutil.rmtree(out)
    out.mkdir()
    for host in HOSTS:
        run(dotnet, tool / 'hsdtool.dll', 'base-overlay', plans / f'base_{host}.plan.json', out / f'base_{host}.overlay.dat')
        if not (out / f'base_{host}.overlay.dat').is_file():
            raise SystemExit(f'build_stagebuilder_kit: hsdtool wrote no overlay for {host}')
    extra = work / 'extra-bases'
    extra.mkdir(exist_ok=True)
    for host in EXTRA_HOSTS:
        run(dotnet, tool / 'hsdtool.dll', 'base-overlay', plans / f'base_{host}.plan.json', extra / f'base_{host}.overlay.dat')
    (out / 'VERSION').write_text(sha + '\n')
    shutil.copy2(src / 'LICENSE.md', out / 'LICENSE.md')
    (out / 'README.txt').write_text(README.format(sha=sha))
    print(f'Stage Builder kit: {out}')
    for path in sorted(out.iterdir()):
        print(f'  {path.name} ({path.stat().st_size} bytes)')


if __name__ == '__main__':
    main()
