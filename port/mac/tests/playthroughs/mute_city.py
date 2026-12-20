"""Exercise the Mute City car spawn that crashed before the first playable frame."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from pathlib import Path

from cases import parse_slp, load, require
import check_full as check


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    args = parser.parse_args()
    check.use_universal(args.app, check.ARCH)
    work, env, command = check.isolation('mute-city')
    command += ['--fast', '--frames', '1800', '--vanilla-only', '--time-base', '0',
                '--rng-seed', '0x12345678', '--script', str(Path(__file__).resolve().with_suffix('.txt')),
                '--state-digest', str(work/'digest.csv')]
    require(check.checked_run(command, work, env) == 0, 'Mute City game failed')
    recordings = list((work/'replays').rglob('*.slp'))
    require(len(recordings) == 1, 'expected one offline recording')
    start, post, _ = parse_slp(recordings[0])
    require((int.from_bytes(start[19:21], 'big'), start[101], start[137]) == (10, 2, 11),
            'expected Fox and Ness on Mute City')
    rows, match = load(work/'digest.csv')
    require(len(rows) == 1800 and len(match) >= 600 and len(post) >= 600,
            'missing gameplay after car spawn')
    print(f'PASS {check.ARCH} Fox vs Ness on Mute City, {len(match)} gameplay frames')


if __name__ == '__main__':
    main()
