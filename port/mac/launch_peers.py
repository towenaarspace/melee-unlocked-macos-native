"""Drive two headless slices of a packaged app over loopback and compare their recorded inputs and states."""
import argparse
import concurrent.futures
import hashlib
import json
from pathlib import Path
import random
import re
import socket
import sys

import check_full as check

sys.path.insert(0, str(check.ROOT/'tools'))
from replay_compare import parse_slp


def scripts(seed, frames):
    prelude = (check.ROOT/'port/scripts/online_shield_stress.txt').read_text().split('@match\n')[0]
    rng = random.Random(seed)
    scripts = [[prelude, '@match\n'] for _ in range(2)]
    for frame in range(frames):
        for script in scripts:
            # Vary shield, spot dodge, jab and jump with small horizontal movements.
            button = rng.choice(('', '', 'L', 'R', 'A', 'X', 'Z'))
            script.append(f'{frame} sx={rng.randint(-29,29)} sy={rng.randint(-80,42)} {button}\n')
    return [''.join(script) for script in scripts]


def ports():
    with socket.socket(type=socket.SOCK_DGRAM) as a, socket.socket(type=socket.SOCK_DGRAM) as b:
        for sock in (a, b):
            sock.bind(('127.0.0.1', 0))
        return [sock.getsockname()[1] for sock in (a, b)]


def peer(args, seat, arch, pair, script):
    work, env, command = check.isolation(f'paired-{args.seed}-{arch}')
    env.update(MELEE_NET_LAG_MS=str(args.lag), MELEE_NET_JITTER_MS=str(args.jitter),
               MELEE_TEST_SCRIPT_PAD_FRAMES='1')
    inputs = work/'inputs.txt'
    inputs.write_text(script)
    command = ['/usr/bin/arch', '-'+arch, *command, '--frames', str(args.frames),
               '--online-test', 'direct', '--local-peer', f'{seat}:{pair[seat]}:127.0.0.1:{pair[1-seat]}',
               '--test-stage', '2', '--rng-seed', '0x12345678', '--time-base', '0', '--script', str(inputs)]
    rc = check.checked_run(command, work, env, timeout=90+args.frames//30)
    if rc:
        raise RuntimeError(f'{arch} exited {rc}')
    log = (work/'host.log').read_text(errors='replace')
    checks = re.findall(r'checksums agree through frame (\d+) \((\d+) compared, (\d+) mismatched\)', log)
    if not checks or 'DESYNC:' in log or any(int(c[2]) for c in checks):
        raise RuntimeError(f'{arch} missing or mismatched checksums')
    replays = list((work/'replays').glob('*.slp'))
    if len(replays) != 1:
        raise RuntimeError(f'{arch} expected one recording, found {len(replays)}')
    _, post, pre = parse_slp(replays[0])
    stats = dict(arch=arch, input_sha256=hashlib.sha256(script.encode()).hexdigest(),
                 compared=int(checks[-1][1]), through=int(checks[-1][0]),
                 rollbacks=max(map(int, re.findall(r'online frame .*?rollbacks (\d+)', log)), default=0))
    return stats, post, pre


def report(recordings):
    # Termination can leave predicted input in the tail. Check the common
    # recording through the last shared checksum, using the replay frame origin.
    a, b = recordings
    start = -123
    end = min(a[0]['through'], b[0]['through']) + start - 1
    pairs = set()
    for f in range(start, end+1):
        for i, kind in [(1, 'player state'), (2, 'input')]:
            if f not in a[i] or f not in b[i] or a[i][f] != b[i][f]:
                raise RuntimeError(f'{kind} missing or differs at replay frame {f}')
        pads = a[2][f]
        if (0, 0) not in pads or (1, 0) not in pads:
            raise RuntimeError(f'missing seat at replay frame {f}')
        pairs.add(tuple(tuple(sorted(pads[p, 0].items())) for p in range(2)))
    return dict(peers=[a[0], b[0]], first=start, last=end, common_frames=end-start+1,
                different_frames=0, distinct_recorded_input_pairs=len(pairs))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, default=check.ROOT/'build-mac-universal/MeleeUnlocked.app')
    parser.add_argument('--seed', type=lambda s: int(s, 0), default=0x98125)
    parser.add_argument('--frames', type=int, default=6600)
    parser.add_argument('--lag', type=int, default=45)
    parser.add_argument('--jitter', type=int, default=7)
    parser.add_argument('--reverse', action='store_true')
    args = parser.parse_args()
    if not 1500 <= args.frames <= 36000 or not 0 <= args.jitter <= args.lag <= 120:
        parser.error('Require 1500 to 36000 frames and 0 <= jitter <= lag <= 120 ms')
    check.EXE = args.app.resolve()/'Contents/MacOS/MeleeUnlocked'
    disc = Path(check.DISC).resolve()
    if not disc.is_file() or {'Desktop', 'Documents', 'Downloads'}.intersection(disc.parts):
        parser.error('Set MELEE_CHECK_DISC to a local test image outside personal folders')
    arches = ['arm64', 'x86_64']
    if args.reverse:
        arches.reverse()
    commands = scripts(args.seed, args.frames)
    pair = ports()
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        tasks = [pool.submit(peer, args, i, arch, pair, commands[i]) for i, arch in enumerate(arches)]
        result = report([t.result() for t in tasks])
    result.update(seed=args.seed, lag=args.lag, jitter=args.jitter, retraces=args.frames)
    print(json.dumps(result), flush=True)
    if result['common_frames'] < args.frames // 2 or any(p['compared'] < 200 for p in result['peers']):
        raise RuntimeError('insufficient common match coverage')


if __name__ == '__main__':
    main()
