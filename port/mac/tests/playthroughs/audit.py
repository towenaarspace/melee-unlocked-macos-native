"""Recheck archived offline runs and compare gameplay histories across builds."""
# SPDX-License-Identifier: GPL-2.0-or-later
from collections import Counter
from pathlib import Path
import argparse
import hashlib
import json
import re
from zipfile import BadZipFile, ZipFile

from cases import FRAMES, from_identifier, require
from run import BASE, sha, summarize


def history(data, length):
    """Hash only match rows. Menu RNG varies before the VS seed is applied."""
    header, *rows = data.splitlines()
    fields = header.split(b',')
    require(len(rows) == FRAMES and 0 < length <= FRAMES and fields[0] == b'frame',
            'bad history length or header')
    index = fields.index(b'match_frame')
    actions = tuple(fields.index(column) for column in (b'p0_action', b'p1_action'))
    match, motion = hashlib.sha256(), hashlib.sha256()
    counts = Counter()
    for n, line in enumerate(rows[-length:], 1):
        values = line.split(b',')
        require(len(values) == len(fields) and int(values[index], 16) == n,
                f'invalid history at match frame {n}')
        # compare_digest.compare ignores the boot-relative retrace column.
        match.update(line.partition(b',')[2] + b'\n')
        pair = tuple(int(values[p], 16) for p in actions)
        counts[pair] += 1
        for action in pair:
            motion.update(action.to_bytes(4, 'big'))
    return match.hexdigest(), motion.hexdigest(), counts


def audit(folder):
    plan = json.loads((folder/'plan.json').read_text())
    ids = set(plan['ids'])
    require(len(ids) == len(plan['ids']), 'duplicate planned IDs')
    app = folder/'package/MeleeUnlocked.app/Contents'
    require(sha(app/'MacOS/MeleeUnlocked') == plan['build']['host_sha256'] and
            sha(app/'Resources/melee_game.so') == plan['library_sha256'], 'changed package')
    rows, profiles, fingerprints, timelines, action_pairs = [], set(), {}, set(), Counter()
    launched = booted = returned = 0
    for path in sorted((folder/'results').glob('*.json')):
        row = json.loads(path.read_text())
        key = row['id']
        require(key == path.stem and key in ids, f'unplanned case {path.name}')
        case = from_identifier(key)
        archive = path.with_suffix('.zip')
        require(sha(archive) == row['evidence_sha256'], f'changed evidence for {key}')
        with ZipFile(archive) as z:
            require(z.read('inputs.txt').decode() == case.script, f'changed script for {key}')
            args = json.loads(z.read('command.json'))
            profile = Path(args[args.index('--script') + 1]).parent
            require(profile not in profiles and profile.parent.parent == folder/'profiles' and
                    profile.parent.name.startswith(key + '-') and
                    Path(args[0]) == app/'MacOS/MeleeUnlocked' and
                    '--headless' in args and args[args.index('--volume') + 1] == '0' and
                    args[args.index('--rng-seed') + 1] == hex(case.rng), f'bad launch for {key}')
            profiles.add(profile)
            launched += 'console.log' in z.namelist()
            host = z.read('host.log') if 'host.log' in z.namelist() else b''
            booted += b'gameplay: verified retail disc' in host
            returned += b'game returned 0' in host
            if row['passed']:
                data = z.read('digest.csv')
                require(hashlib.sha256(data).hexdigest() == row['digest_sha256'], f'bad digest for {key}')
                fingerprint, timeline, counts = history(data, row['match_frames'])
                fingerprints[key] = fingerprint
                timelines.add(timeline)
                action_pairs.update(counts)
        rows.append(row)
    result = summarize(rows, len(ids))
    result.update(build=plan['build'], launches_archived=launched, disc_verified=booted,
                  returned_zero=returned, profiles=len(profiles), action_pairs=len(action_pairs),
                  distinct_actions=[len({pair[p] for pair in action_pairs}) for p in (0, 1)],
                  action_histories=len(timelines), match_histories=len(set(fingerprints.values())))
    result['passed'] &= (launched == booted == returned == len(profiles) == result['match_histories'] == len(ids)
                         and sum(action_pairs.values()) * 2 == result['verified_player_frames'])
    return result, fingerprints


def compare(a, b):
    missing = sorted(a.keys() ^ b.keys())
    differing = sorted(k for k in a.keys() & b.keys() if a[k] != b[k])
    return dict(shared=len(a.keys() & b.keys()), unpaired=missing, differing=differing,
                passed=bool(a) and not missing and not differing)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', required=True)
    parser.add_argument('--compare', help='Previous run label with identical planned cases')
    args = parser.parse_args()
    for label in filter(None, [args.run, args.compare]):
        if not re.fullmatch('[A-Za-z0-9][A-Za-z0-9_-]*', label):
            parser.error('expected a simple run label')
    try:
        report, current = audit(BASE/args.run)
        if args.compare:
            other, reference = audit(BASE/args.compare)
            report['comparison'] = compare(current, reference)
            report['passed'] &= other['passed'] and report['comparison']['passed']
    except (BadZipFile, ValueError, KeyError, IndexError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(report, sort_keys=True, indent=2))
    return int(not report['passed'])


if __name__ == '__main__':
    raise SystemExit(main())
