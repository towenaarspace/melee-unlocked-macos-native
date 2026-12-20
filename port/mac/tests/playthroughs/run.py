"""Run headless offline VS from a packaged Mac build. A run label resumes its exact plan."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

os.environ.setdefault('MELEE_MAC_ARCH', 'arm64')
from cases import COUNT, FRAMES, ROOT, SEED, SMOKE, from_identifier, make_case, require, verify
import check_full as check

BASE = ROOT/'build-mac-logs/playthroughs'


def save(path, data):
    pending = path.with_suffix('.pending')
    pending.write_text(json.dumps(data, indent=2, sort_keys=True) + '\n')
    pending.replace(path)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def prepare(destination, cases):
    disc = Path(check.DISC)
    forbidden = {'Desktop', 'Downloads', 'Documents'}
    require(disc.is_absolute() and not forbidden.intersection(disc.parts) and
            not forbidden.intersection(disc.resolve().parts) and disc.is_file(),
            'set MELEE_CHECK_DISC to the approved local disc image outside protected folders')
    source = check.build_dir()
    check.BUILD = destination/'package'
    check.EXE = check.BUILD/'MeleeUnlocked.app/Contents/MacOS/MeleeUnlocked'
    if not check.BUILD.exists():
        # A rebuild during the sweep must never silently change the executable.
        with tempfile.TemporaryDirectory(dir=destination) as tmp:
            copy = Path(tmp)/'package'
            shutil.copytree(source/'MeleeUnlocked.app', copy/'MeleeUnlocked.app', symlinks=True)
            shutil.copy2(source/'build-manifest.json', copy/'build-manifest.json')
            shutil.copy2(ROOT/'VERSION', copy/'VERSION')
            copy.rename(check.BUILD)
    # check_full compares the application, build manifest and source version
    # for each launch. Use the original version file from this snapshot.
    check.ROOT = check.BUILD
    manifest = json.loads((check.BUILD/'build-manifest.json').read_text())
    require(manifest['arch'] == check.ARCH and not manifest['agent_test_hook'] and
            manifest['version'] == (check.BUILD/'VERSION').read_text().strip() and
            manifest['host_sha256'] == sha(check.EXE), 'unexpected packaged build')
    plan = dict(build=manifest, library_sha256=sha(check.EXE.parent.parent/'Resources/melee_game.so'),
                suite_sha256=sha(Path(__file__)), cases_sha256=sha(Path(__file__).with_name('cases.py')),
                ids=[case.identifier for case in cases])
    path = destination/'plan.json'
    if path.exists():
        require(json.loads(path.read_text()) == plan, 'plan or suite changed, choose a new run label')
    else:
        save(path, plan)
    return manifest


def run_case(destination, case):
    out = destination/'results'/case.identifier
    record, evidence = out.with_suffix('.json'), out.with_suffix('.zip')
    if record.exists():
        result = json.loads(record.read_text())
        require(result.get('id') == case.identifier and result['evidence_sha256'] == sha(evidence),
                f'changed evidence for {case.identifier}')
        return result
    with tempfile.TemporaryDirectory(dir=destination/'profiles', prefix=case.identifier+'-') as profile:
        work, env, args = check.isolation(Path(profile)/'case')
        require(Path(env['HOME']).parent == work and Path(env['TMPDIR']).parent == work and
                env['SDL_AUDIODRIVER'] == 'dummy' and env['SDL_MAC_BACKGROUND_APP'] == '1' and
                env['MELEE_NO_GC_ADAPTER'] == '1' and '--headless' in args and
                args[args.index('--volume') + 1] == '0', 'isolation or hidden launch not active')
        fake = work/'bin/curl'
        require(env['PATH'].split(':')[0] == str(fake.parent) and fake.is_file(), 'missing curl stub')
        fake.write_text('#!/bin/sh\n: > "$HOME/curl-attempted"\nexit 77\n')
        inputs = work/'inputs.txt'
        inputs.write_text(case.script)
        args += ['--fast', '--frames', str(FRAMES), '--vanilla-game', '--vanilla-only', '--time-base', '0',
                 '--rng-seed', hex(case.rng), '--script', str(inputs), '--state-digest', str(work/'digest.csv'),
                 '--threaded-renderer']
        save(work/'command.json', args)
        result = dict(id=case.identifier, index=case.index, route=case.route, moves=list(case.moves),
                      variant=case.variant, rng=case.rng, passed=False)
        try:
            rc = check.checked_run(args, work, env, timeout=90)
            require(rc == 0, f'game exit {rc}')
            result.update(verify(case, work))
            result['passed'] = True
        except (ValueError, OSError, KeyError, IndexError) as error:
            result['error'] = str(error)
        # Keep both independent streams and the launch evidence. Disposable
        # profiles can contain megabytes of identical generated resources.
        with ZipFile(evidence, 'w', compression=ZIP_DEFLATED, compresslevel=3) as archive:
            for path in [inputs, work/'command.json', work/'host.log', work/'console.log',
                         work/'digest.csv', *(work/'replays').rglob('*.slp')]:
                if path.is_file():
                    archive.write(path, path.relative_to(work))
        result['evidence_sha256'] = sha(evidence)
        save(record, result)
        return result


def summarize(rows, target):
    passed = [row for row in rows if row['passed']]
    signatures, collisions = {}, {}
    for name in ('id', 'input_sha256', 'state_sha256', 'digest_sha256'):
        seen = {}
        for row in passed:
            seen.setdefault(row[name], []).append(row['id'])
        signatures[name] = len(seen)
        if len(seen) != len(passed):
            collisions[name] = [ids for ids in seen.values() if len(ids) > 1]
    failures = {row['id']: row['error'] for row in rows if not row['passed']}
    return dict(target=target, completed=len(rows), verified=len(passed), failures=failures,
                distinct=signatures, duplicates=collisions,
                verified_player_frames=sum(row['verified_player_frames'] for row in passed),
                routes=Counter(row['route'] for row in passed),
                stages=Counter(row['stage'] for row in passed),
                matchups=Counter('/'.join(map(str, row['fighters'])) for row in passed),
                moves=Counter(move for row in passed for move in row['moves']),
                passed=bool(target) and not failures and len(rows) == target and
                       all(value == target for value in signatures.values()))


def plan(args):
    if args.case:
        cases = [from_identifier(key) for key in args.case]
    else:
        indices = SMOKE if args.smoke else range(COUNT)
        if args.span:
            first, count = args.span
            require(0 <= first < COUNT and 0 < count <= COUNT - first, 'invalid case range')
            indices = range(first, first + count)
        cases = [make_case(i, args.seed) for i in indices]
    for field in ('identifier', 'events', 'script', 'rng'):
        require(len({getattr(case, field) for case in cases}) == len(cases), f'duplicate {field}')
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--plan', action='store_true', help='Check the full plan without launching any game')
    mode.add_argument('--smoke', action='store_true', help='Cover all four routes and eight opening moves')
    mode.add_argument('--span', nargs=2, type=int, metavar=('FIRST', 'COUNT'))
    mode.add_argument('--case', action='append', help='Replay a saved case by ID')
    mode.add_argument('--all', action='store_true', help='Run the full offline suite')
    parser.add_argument('--seed', type=lambda s: int(s, 0), default=SEED)
    parser.add_argument('--run', help='Label under build-mac-logs/playthroughs')
    parser.add_argument('--jobs', choices=(1, 2), default=1, type=int)
    args = parser.parse_args()
    cases = plan(args)
    if args.plan:
        print(json.dumps(dict(distinct=len(cases), seed=args.seed, routes=Counter(c.route for c in cases))))
        return 0
    if not args.run or not re.fullmatch('[A-Za-z0-9][A-Za-z0-9_-]*', args.run):
        parser.error('supply --run with a simple label')
    destination = BASE/args.run
    for folder in ('results', 'profiles'):
        (destination/folder).mkdir(parents=True, exist_ok=True)
    manifest = prepare(destination, cases)
    print(manifest['arch'], manifest['version'], manifest['host_sha256'], flush=True)
    results = []
    with ThreadPoolExecutor(args.jobs) as pool:
        for i in range(0, len(cases), args.jobs):
            if (destination/'PAUSE').exists():
                save(destination/'summary.json', summarize(results, len(cases)))
                return 75
            batch = cases[i:i+args.jobs]
            for row in pool.map(lambda c: run_case(destination, c), batch):
                results.append(row)
                print(len(results), row['id'], row.get('error', 'verified'), flush=True)
            if len(results) % 16 == 0:
                save(destination/'summary.json', summarize(results, len(cases)))
    summary = summarize(results, len(cases))
    save(destination/'summary.json', summary)
    print(json.dumps(summary), flush=True)
    return int(not summary['passed'])


if __name__ == '__main__':
    raise SystemExit(main())
