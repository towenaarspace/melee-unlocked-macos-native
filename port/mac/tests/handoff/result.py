"""Verify isolated, synthetic launcher fixtures using recorded game state and peer agreement."""
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import re
import struct
from cases import ACTIVITIES, script

BUTTONS = dict(A=0x100, B=0x200, X=0x400, Y=0x800, Z=0x10, R=0x20, L=0x40)
SEATS = ('MapleMac', 'CedarMac')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def check_rounds(work, row, requested):
    if not requested:
        return
    require(row.get('party_intact') and row.get('children_reaped'), 'Unverified return to party')
    require(row['completed_games'] == requested and not row['unfinished_rounds'], 'Missing complete paired rounds')
    left = False
    for user in SEATS:
        profile = work/user
        game = (profile/'host.log').read_text(errors='replace')
        require((profile/'returned').is_file() and (profile/'checked').is_file()
                and not any(profile.glob('arena-ready-*.txt')), 'Missing return or pending arena launch')
        require('online: disconnected at frame' not in game and 'winner none' not in game,
                'Unexpected interrupted round')
        for marker in ('slippi: online game starts', 'online: match over at frame', 'arena: my game '):
            require(game.count(marker) == requested, 'Unexpected number of starts or results')
        left |= 'test: leaving the room as the panel does' in game
    require(left, 'Missing room exit at character select')


def replay(path, diagnostics=None):
    data = path.read_bytes()
    require(data[:11] == b'{U\x03raw[$U#l', 'Missing replay header')
    length = int.from_bytes(data[11:15], 'big')
    raw = data[15:15+length]
    require(length == len(raw) and raw and raw[0] == 0x35, 'Incomplete replay stream')
    sizes = dict(struct.iter_unpack('>BH', raw[2:1+raw[1]]))
    expected = {0x36: 828, 0x37: 66, 0x38: 92, 0x39: 6, 0x3a: 12, 0x3c: 8}
    require(all(sizes.get(cmd) == size for cmd, size in expected.items()), 'Unsupported replay version')
    pos = 1+raw[1]
    records = {}
    finalization = {}
    extra_sizes = {0x3b: 44, 0x3f: 9, 0x40: 5, 0x41: 8}
    code = hashlib.sha256()
    rollback = 0
    current = None
    setup = result = None
    while pos < len(raw):
        command = raw[pos]
        require(command in sizes, 'Undeclared event')
        payload = raw[pos:pos+1+sizes[command]]
        pos += len(payload)
        require(len(payload) == sizes[command]+1, 'Truncated event')
        if command == 0x36:
            require(setup is None, 'Duplicate setup')
            require(payload[0x2be:0x2c1] == b'yg-', 'Missing private room replay source')
            setup = payload[1:]
        elif command in (0x10, 0x3d):
            code.update(payload)
        elif command == 0x39:
            require(result is None, 'Duplicate result')
            result = payload[1:]
        else:
            frame = int.from_bytes(payload[1:5], 'big', signed=True)
            if command == 0x3a:
                # A rollback replaces the entire predicted event list,
                # including any item that did not survive re-simulation.
                require(current is None, 'Missing preceding frame bookend')
                rollback += int(frame in records)
                current = frame
                records[frame] = {(command,): payload}
                extra = 0
                continue
            require(frame == current, 'Event outside its frame')
            if command in (0x37, 0x38):
                records[frame][(command, *payload[5:7])] = payload
            elif command in extra_sizes:
                require(sizes[command] == extra_sizes[command], 'Unsupported stage or item event')
                records[frame][(command, extra)] = payload
                extra += 1
            elif command == 0x3c:
                latest = int.from_bytes(payload[5:9], 'big', signed=True)
                require(-123 <= latest <= frame, 'Invalid frame finalization')
                finalization[frame] = latest
                current = None
            else:
                raise ValueError('Unexpected replay event')
    require(current is None and finalization.keys() == records.keys(), 'Missing final frame bookend')
    require(setup and records and min(records) == -123 and len(records) == max(records)+124,
            'Missing recorded frames')
    for row in records.values():
        require((0x3a,) in row and all((cmd, port, 0) in row for cmd in (0x37, 0x38) for port in (0, 1)),
                'Missing player record')
    if diagnostics is not None:
        diagnostics.update(finalization=finalization, rollback=rollback, code=code.digest())
    return setup, records, result


def menu_sample_only(first, second):
    # Engine frame 0 consumes an already queued local menu pad. Network
    # frame 1 starts at replay -122. Do not excuse RNG, damage or other
    # player-state differences at -123, or any difference in later frames.
    if first.keys() != second.keys():
        return False
    for key, value in first.items():
        other = second[key]
        if value != other and (key != (0x37, 0, 0) or value[:0x19] != other[:0x19]
                               or value[0x3c:0x40] != other[0x3c:0x40]):
            return False
    return True


def camera_flag_only(first, second):
    # The high bit of post-frame byte 0x2A is the camera visibility flag,
    # updated when a fighter is drawn. Every other bit must agree exactly.
    if first.keys() != second.keys():
        return False
    for key, value in first.items():
        other = second[key]
        if value == other:
            continue
        if (key[0] != 0x38 or value[0x2a] ^ other[0x2a] != 0x80 or
                value[:0x2a] != other[:0x2a] or value[0x2b:] != other[0x2b:]):
            return False
    return True


def compare(a, b, completed, diagnose=False):
    left, right = {}, {}
    setup, first, end = replay(a, left)
    other, second, finish = replay(b, right)
    require(setup == other, 'Setup difference')
    require(left['code'] == right['code'], 'Initial code stream difference')
    if completed:
        require(end == finish and end and end[0] in (1, 2) and end[1] == 255 and sorted(end[2:4]) == [0, 1],
                'Game ended without matching placements')
        require(first.keys() == second.keys(), 'Complete replays have different lengths')
    common = sorted(first.keys() & second.keys())
    finalization_differences = sum(left['finalization'][f] != right['finalization'][f] for f in common)
    items = sum(key[0] == 0x3b for f in common for key in first[f])
    stage_events = sum(key[0] in (0x3f, 0x40, 0x41) for f in common for key in first[f])
    differences = [f for f in common if first[f] != second[f]]
    queued = -123 in differences and menu_sample_only(first[-123], second[-123])
    camera = [f for f in differences if camera_flag_only(first[f], second[f])]
    isolated = len(differences) == int(queued) + len(camera)
    require(not differences or (diagnose and isolated), 'Different replay events at frames ' + str(differences[:3]))
    # The digest covers actual controller samples, independent of stage RNG and player names.
    identity = hashlib.sha256()
    trajectory = hashlib.sha256()
    play = hashlib.sha256()
    buttons = [set(), set()]
    moving = [False, False]
    cstick = [False, False]
    damage = [False, False]
    for frame in common:
        for seat in (0, 1):
            # Compare gameplay trajectories without recording identities,
            # timestamps, RNG seeds, or the offscreen magnifier flag.
            state = first[frame][0x38, seat, 0]
            trajectory.update(state[7:0x2a] + bytes([state[0x2a] & 0x7f]) + state[0x2b:])
            # A conservative second identity uses only fighter, action,
            # whole-unit x/y, damage, shield and stocks. Fractional drift,
            # internal IDs and the magnifier cannot create another game.
            x, y, _, percent, shield = struct.unpack_from('>5f', state, 0x0a)
            play.update(state[7:0x0a] + struct.pack('>4iB', round(x), round(y), round(percent),
                                                   round(shield), state[0x21]))
            damage[seat] |= struct.unpack_from('>f', state, 0x16)[0] > 0.0
        if not 0 <= frame <= 700:
            continue
        for seat in (0, 1):
            row = first[frame][0x37, seat, 0]
            identity.update(row[0x31:0x3c] + row[0x40:0x43])
            held = struct.unpack_from('>H', row, 0x31)[0]
            buttons[seat].update(name for name, mask in BUTTONS.items() if held & mask)
            moving[seat] |= bool(row[0x3b])
            cstick[seat] |= bool(row[0x41])
    return dict(completed=completed, common_frames=len(common), recorded_frames=[len(first), len(second)],
                item_events=items, stage_events=stage_events, rollback_frames=[left['rollback'], right['rollback']],
                finalization_timing_differences=finalization_differences,
                replay_winner=(end[2:4].index(0)+1) if completed else None,
                differing_frames=len(differences), queued_menu_difference=queued, camera_frames=camera,
                trajectory_sha256=trajectory.hexdigest(), play_sha256=play.hexdigest(), damage_observed=damage,
                controls_sha256=identity.hexdigest(), movement=moving, c_stick=cstick,
                buttons=[sorted(items) for items in buttons])


def summarize(work, case, full_rematch=False, diagnose=False):
    logs = [(work/user/'host.log').read_text(errors='replace') for user in SEATS]
    paths = [sorted((work/user/'replays').glob('*.slp')) for user in SEATS]
    require(all('transport the YouGame room relay' in log and 'game returned 0' in log for log in logs),
            'Missing loopback relay or clean exit')
    require(all(not any(marker in log.lower() for marker in ('desync:', 'desync risk',
                'got other pads than it confirmed')) for log in logs),
            'Live game disagreement')
    runs = [s.split('slippi: online game starts')[1:] for s in logs]
    require(all(len(games) >= 1+int(full_rematch) for games in runs+paths), 'Missing match or rematch')
    results = []
    for index, files in enumerate(zip(*paths)):
        if index >= min(map(len, runs)):
            break
        checks = []
        winners = []
        for player in runs:
            game = player[index]
            samples = re.findall(r'checksums agree through frame (\d+) \((\d+) compared, (\d+) mismatched\)', game)
            require(all(int(sample[2]) == 0 for sample in samples), 'Runtime checksum mismatch')
            checks.append(int(samples[-1][1]) if samples else 0)
            winner = re.search(r'arena: my game [A-F0-9]+ ended \(winner user-(MapleMac|CedarMac)\)', game)
            winners.append(SEATS.index(winner[1])+1 if winner else None)
        require(winners[0] == winners[1], 'Different reported game results')
        completed = bool(winners[0])
        if index < 1+int(full_rematch):
            require(completed and min(checks) > 0, 'Expected a complete game and confirmed checksums')
        game = compare(*files, completed, diagnose)
        require(game['replay_winner'] == winners[0], 'Arena and replay reported different winners')
        game.update(runtime_compared=checks, runtime_mismatched=0, winner=winners[0])
        results.append(game)
    require(len(results) >= 1+int(full_rematch), 'Missing paired recordings')
    group = (case % 48)//6
    for seat, user in enumerate(SEATS):
        controls = script(case, seat)
        require((work/user/'inputs.txt').read_text() == controls, 'Script mismatch')
        expected = set(controls.split('@match\n')[1].split()) & set(BUTTONS)
        require(results[0]['movement'][seat] and expected <= set(results[0]['buttons'][seat]),
                'Recorded controls did not include requested movement or buttons')
        if ACTIVITIES[group] == 'smash':
            require(results[0]['c_stick'][seat], 'Expected recorded secondary stick movement')
    completed = sum(g['completed'] for g in results)
    started = list(map(len, runs))
    recorded = list(map(len, paths))
    return dict(case=case, activity=ACTIVITIES[group], games=results, completed_games=completed,
                games_started=started, games_recorded=recorded,
                unfinished_rounds=max(*started, *recorded) - completed,
                source='isolated local fixture')
