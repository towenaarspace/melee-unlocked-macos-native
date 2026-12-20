#!/usr/bin/env python3
"""Offline classification of traced private fixture pairs. Keep strict replay failures visible."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cases import script
from result import SEATS, check_rounds, require, summarize


def trace(log):
    pads, confirmed, predicted = {}, {}, set()
    pending, grouped = set(), set()
    states = {}
    for line in log.splitlines():
        if 'state f ' in line:
            event = re.search(r'state f (\d+) (.*)', line)
            if event:
                frame = int(event[1])
                states[frame] = event[2]
                pending.discard(frame)
        if 'pads f ' not in line:
            continue
        event = re.search(r'pads f (\d+) (\w+) conf ([01]) local \d+: (.*)', line)
        if not event:
            continue
        n, kind, conf, value = event.groups()
        frame = int(n)
        if frame == 0:
            continue
        if kind == 'run':
            if frame - 1 in pending:
                grouped.add(frame)
            pending.add(frame)
        pads[frame] = value
        if conf == '1':
            confirmed[frame] = value
        else:
            predicted.add(frame)
    require(1 in confirmed and confirmed[1] and not confirmed[1].replace('0', '').strip(),
            'Missing confirmed neutral network frame 1')
    require(0 in states, 'Missing initial engine state')
    return dict(confirmed=confirmed, applied=pads, states=states,
                predictions=len(predicted), resimulated=log.count(' resim conf '), grouped=grouped)


def compare_traces(game, logs, traces):
    # The replay begins at -123, which is engine frame zero. A result is
    # reported later. Both peers may then continue to poll pads in the menus.
    # Never shorten the checked interval based on where a difference occurs.
    last = game['common_frames'] - 1
    markers = [list(map(int, re.findall(r'online: match over at frame (\d+)', log))) for log in logs]
    checks = [max(map(int, re.findall(r'checksums agree through frame (\d+)', log)), default=0)
              for log in logs]
    disconnects = [list(map(int, re.findall(r'online: disconnected at frame (\d+)', log))) for log in logs]
    if game['completed']:
        require(len(markers[0]) == 1 and markers[0] == markers[1] and markers[0][0] >= last,
                'Missing or inconsistent match-over markers')
        require(not any(disconnects) and min(checks) > 0, 'Incomplete network result')
        horizon = max(last, markers[0][0], *checks)
    else:
        # On a bounded stop the first peer runs out of frames. A later
        # match-over marker after disconnection belongs to the remaining peer.
        horizon = max(last, *checks)
    game.update(match_over_at=markers, checksum_through=checks, disconnected_at=disconnects,
                trace_through=horizon, trailing_trace_differences={})
    for field in ('confirmed', 'applied', 'states'):
        first, second = (trace[field] for trace in traces)
        common = first.keys() & second.keys()
        through = {f for f in common if f <= horizon}
        # Correct predictions are not always re-emitted as confirmed. All
        # applied inputs and resolved states must still be present and equal.
        start = 0 if field == 'states' else 1
        require(through and (field == 'confirmed' or set(range(start, horizon+1)) <= through),
                'Missing live trace in ' + field)
        differences = sorted(f for f in common if first[f] != second[f])
        if differences:
            require(differences[0] > horizon, 'Live trace disagreement in ' + field)
            if not game['completed']:
                require(any(disconnects) and differences[0] > min(f for fs in disconnects for f in fs),
                        'Trace disagreement before disconnect in ' + field)
            game['trailing_trace_differences'][field] = dict(
                count=len(differences), first=differences[0], last=differences[-1],
                phase='after_result' if game['completed'] else 'after_disconnect')
        game['common_'+field] = len(through)
    game['strict_trace_equality'] = not game['trailing_trace_differences']


def direct_results(game, logs):
    results = []
    for seat, log in enumerate(logs):
        found = re.findall(r'netplay summary: mode (\w+) frames (\d+) .*? rollbacks (\d+) '
                           r'max-rollback (\d+) stalls (\d+) .*? desyncs (\d+) result (\w+)', log)
        require(len(found) == log.count('netplay summary:') <= 1, 'Unexpected direct game summary')
        if not found:
            require(not game['completed'], 'Missing completed network result')
            results.append(None)
            continue
        mode, n, rollbacks, depth, stalls, desyncs, outcome = found[0]
        require(mode == 'direct' and int(desyncs) == 0, 'Wrong session mode or desync')
        if game['completed']:
            require(outcome == 'completed' and [int(n)] == game['match_over_at'][seat],
                    'Direct result and match-over marker disagree')
        else:
            require(outcome == 'disconnected' and [int(n)] == game['disconnected_at'][seat],
                    'Unexpected outcome of an interrupted game')
        results.append(dict(outcome=outcome, frame=int(n), rollbacks=int(rollbacks),
                            max_rollback=int(depth), stalls=int(stalls)))
    return results


def inspect(work, case, rematch=False):
    logs = []
    for seat, user in enumerate(SEATS):
        profile = work/user
        require((profile/'inputs.txt').read_text() == script(case, seat), 'Expected local fixture controls')
        log = (profile/'host.log').read_text(errors='replace')
        require('slippi: logged in as' not in log.lower(), 'Unexpected account')
        logs.append(log.split('slippi: match setup teams')[1:])
    row = summarize(work, case, rematch, diagnose=True)
    for index, game in enumerate(row['games']):
        require(all(len(runs) > index for runs in logs), 'Missing network match setup')
        pair = [runs[index] for runs in logs]
        a, b = [trace(log) for log in pair]
        compare_traces(game, pair, (a, b))
        game['direct_results'] = direct_results(game, pair)
        game['stage'] = int(re.search(r' stage (\d+)', logs[0][index])[1])
        game['predictions'] = [a['predictions'], b['predictions']]
        game['resimulated'] = [a['resimulated'], b['resimulated']]
        game['camera_frames_with_queued_pads'] = [
            f for f in game['camera_frames'] if f+123 in (a['grouped'] | b['grouped'])]
    row['queued_menu_differences'] = sum(g['queued_menu_difference'] for g in row['games'])
    row['camera_differences'] = sum(len(g['camera_frames']) for g in row['games'])
    row['strict_replay_equality'] = not any(g['differing_frames'] for g in row['games'])
    row['strict_trace_equality'] = all(g['strict_trace_equality'] for g in row['games'])
    row['network_gameplay_agreement'] = True
    return row


def inspect_party(work, case, rematch, run):
    count = run.get('arena_launches', 1)
    require(count in (1, 2) and run['party_handoff'] and run['private_tickets'] == 2*count+run.get('renewals', 0)
            and run['public_tickets'] == 0, 'Private party handoff was not verified')
    launches = []
    for root in ([work] if count == 1 else [work, work/'again']):
        row = inspect(root, case, rematch)
        row.update(party_intact=run.get('party_intact'), children_reaped=run.get('children_reaped'))
        check_rounds(root, row, run.get('requested_rounds'))
        launches.append(row)
    combined = launches[0]
    if count == 2:
        combined['second_launch'] = launches[1]
        combined['strict_replay_equality'] &= launches[1]['strict_replay_equality']
        combined['strict_trace_equality'] &= launches[1]['strict_trace_equality']
    return combined


def verify(root, rematch):
    with (root/'results.jsonl').open() as results:
        for line in results:
            run = json.loads(line)
            case = run['case']
            row = dict(case=case, strict_run=run['status'], strict_reason=run.get('error', ''),
                       host=run['host'], guest=run['guest'])
            try:
                work = root/f'case-{case:04d}'
                row.update(inspect_party(work, case, rematch, run))
                if run['status'] != 'pass':
                    reason = row['strict_reason']
                    require((reason.startswith('Different replay events ') and not row['strict_replay_equality'])
                            or (reason.startswith('Trace disagreement in ') and not row['strict_trace_equality']),
                            'Other strict run failure')
            except ValueError as error:
                row.update(network_gameplay_agreement=False, error=str(error))
            yield row


def totals(rows):
    valid = [row for row in rows if row['network_gameplay_agreement']]
    restarts = [row['second_launch'] for row in valid if 'second_launch' in row]
    launches = valid + restarts
    complete = [game for row in launches for game in row['games'] if game['completed']]
    direct = [result for game in complete for result in game.get('direct_results', []) if result]
    return dict(pairs=len(rows), verified_pairs=len(valid), failed_cases=[row['case'] for row in rows
                if not row['network_gameplay_agreement']], completed_games=len(complete),
                verified_restarts=len(restarts), restarted_games=sum(r['completed_games'] for r in restarts),
                unique_first_controls=len({row['games'][0]['controls_sha256'] for row in valid}),
                unique_completed_controls=len({game['controls_sha256'] for game in complete}),
                unique_completed_trajectories=len({game['trajectory_sha256'] for game in complete}),
                unique_completed_play=len({game['play_sha256'] for game in complete}),
                unfinished_rounds=sum(row.get('unfinished_rounds', 0) for row in launches),
                strict_failures=[row['case'] for row in rows if row.get('strict_run') == 'fail'],
                trailing_trace_differences=sum(not game.get('strict_trace_equality', True) for row in launches
                                               for game in row['games']),
                exact_completed_replays=sum(not game['differing_frames'] for game in complete),
                games_with_damage=sum(any(game['damage_observed']) for game in complete),
                games_with_both_damaged=sum(all(game['damage_observed']) for game in complete),
                item_events=sum(game['item_events'] for game in complete),
                stage_events=sum(game['stage_events'] for game in complete),
                finalization_timing_differences=sum(game['finalization_timing_differences'] for game in complete),
                resolved_rollback_frames=sum(sum(game['rollback_frames']) for game in complete),
                completed_direct_reports=len(direct),
                direct_stalled_frames=sum(result['stalls'] for result in direct),
                direct_max_rollback=max((result['max_rollback'] for result in direct), default=0),
                queued_menu_differences=sum(game['queued_menu_difference'] for game in complete),
                camera_differences=sum(len(game['camera_frames']) for game in complete),
                confirmed_pads=sum(game['common_confirmed'] for game in complete),
                applied_pads=sum(game['common_applied'] for game in complete),
                compared_checksums=sum(sum(game['runtime_compared']) for game in complete))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('roots', type=Path, nargs='+', help='Isolated directories printed by check.py --trace-pads')
    parser.add_argument('--rematch', action='store_true')
    parser.add_argument('--summary', action='store_true', help='Count distinct completed trajectories across runs')
    args = parser.parse_args()
    rows = []
    for root in args.roots:
        for row in verify(root, args.rematch):
            rows.append(row)
            if not args.summary:
                print(json.dumps(row), flush=True)
    report = totals(rows)
    if args.summary:
        print(json.dumps(report, indent=2))
    if report['failed_cases'] or not report['verified_pairs']:
        raise SystemExit('At least one case failed or no verified pair was recorded')


if __name__ == '__main__':
    main()
