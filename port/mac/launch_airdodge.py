"""Paced hidden run. Drive the same four air dodges from the parity script's match marker."""
import argparse
import csv
import json
from pathlib import Path

import check_full as check
import pacing_report
from build_full import ARCH


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scale', type=int, choices=(2, 3, 4), default=3)
    target = parser.add_mutually_exclusive_group()
    target.add_argument('--app', type=Path, help='Run a verified, extracted universal app')
    target.add_argument('--baseline', action='store_true', help='Use the existing universal app before rebuilding')
    args = parser.parse_args()
    check.BUILD = check.build_dir()
    check.EXE = check.BUILD/'MeleeUnlocked.app/Contents/MacOS/MeleeUnlocked'
    label = 'unlocked-base' if args.baseline else 'unlocked'
    if args.app:
        check.use_universal(args.app, ARCH)
        label = 'extracted'
    work, env, command = check.isolation(f'airdodge-{label}-{ARCH}-s{args.scale}')
    if args.baseline:
        app = check.ROOT/'build-mac-universal/MeleeUnlocked.app'
        command[0] = str(app/'Contents/MacOS/MeleeUnlocked')
        command[command.index('--sys-dir')+1] = str(app/'Contents/Resources/Sys')
        command[:0] = ['/usr/bin/arch', '-'+ARCH]
    else:
        app = check.EXE.parents[2]
    scripts = check.ROOT/'port/scripts'
    inputs = (scripts/'parity_vs.txt').read_text().split('\n@match\n')[0]+'\n@match\n'
    # Start after the countdown, independent of the duration of the boot scenes.
    for line in (scripts/'airdodge.txt').read_text().split('# airdodge 1:', 1)[1].splitlines()[1:]:
        if line and line[0].isdigit():
            frame, _, rest = line.partition(' ')
            inputs += f'{int(frame)-1350} {rest}\n'
    (work/'inputs.txt').write_text(inputs)
    command[command.index('--headless')] = '--hidden'
    command += ['--no-music', '--frames', '2700', '--vanilla-game', '--vanilla-only', '--time-base', '0',
                '--rng-seed', '0x12345678', '--script', str(work/'inputs.txt'), '--threaded-renderer', '--fps', 'unlocked', '--frame-mode', 'authored',
                '--frame-times', str(work/'present.csv'), '--state-digest', str(work/'digest.csv'), '--scale', str(args.scale)]
    env.update(MELEE_SIM_TIMES=str(work/'times.csv'), MELEE_SHADER_SEED=str(app/'Contents/Resources/shader-seed'))
    rc = check.checked_run(command, work, env, timeout=160)
    if rc:
        return rc
    return report(work, label, ARCH, args.scale)


def report(work, label, arch, scale):
    _, match = check.load(work/'digest.csv')
    with (work/'times.csv').open() as f:
        times = {int(r['match_frame']): float(r['sim_ms']) for r in csv.DictReader(f) if int(r['match_frame'])}
    # EscapeAir is action 236. Count transitions, not the number of frames spent in the state.
    starts = [n for n, r in match.items() if r['p0_action'] == 236 and match.get(n-1, {}).get('p0_action') != 236]
    windows = [[times[n] for n in range(i, i+61) if n in times] for i in starts]
    with (work/'present.csv').open() as f:
        displayed = [(int(r['source_match_frame']), float(r['interval_ms'])) for r in csv.DictReader(f)
                     if int(r['source_match_frame']) > 0]
    intervals = [ms for frame, ms in displayed if any(start <= frame <= start+60 for start in starts)]
    result = dict(build=label, arch=arch, scale=scale, starts=starts, match_frames=len(times),
                  match_max_ms=max(times.values(), default=None), match_over_33=sum(t>33 for t in times.values()),
                  dodge_max_ms=[max(w, default=None) for w in windows],
                  dodge_over_33=sum(t>33 for w in windows for t in w),
                  presented=len(displayed), dodge_presented=len(intervals),
                  dodge_present_max_ms=max(intervals, default=None),
                  dodge_present_over_33=sum(t > 33 for t in intervals),
                  complete=bool(intervals) and len(starts)==4 and all(len(w)==61 for w in windows))
    result["pacing"] = pacing_report.analyze(work, starts)
    print(json.dumps({k: v for k, v in result.items() if k != "pacing"}), flush=True)
    (work/'timing.json').write_text(json.dumps(result, indent=2)+'\n')
    return int(not result['complete'])


if __name__ == '__main__':
    raise SystemExit(main())
