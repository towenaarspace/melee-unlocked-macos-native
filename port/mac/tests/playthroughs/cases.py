"""Deterministic two-controller VS scripts and independent playback checks."""
# SPDX-License-Identifier: GPL-2.0-or-later
from dataclasses import dataclass
from functools import lru_cache
import hashlib
import math
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path[:0] = [str(ROOT/'port/mac'), str(ROOT/'tools')]
from compare_digest import load
from replay_compare import parse_slp

# Stage and external fighter IDs in the game-start event.
SETUPS = {'parity_vs': (9, 11, 13), 'parity_vs_onett': (9, 11, 4),
          'parity_vs_west': (5, 11, 4), 'west_pikachu': (5, 11, 13)}
ROUTES = tuple(SETUPS)
MOVES = ('jab', 'crouch', 'shield', 'up_smash', 'down_smash', 'dash', 'neutral_air', 'air_dodge')
FRAMES = 1610
COUNT = len(ROUTES) * len(MOVES)**2 * 8
SEED = 0x12345678
# One route per run, covering all eight opening moves across the two ports.
SMOKE = (32, 361, 690, 1019)
BUTTONS = {'A': 0x100, 'X': 0x400, 'Y': 0x800, 'L': 0x40, 'R': 0x20}
AXES = {'sx': 'jx', 'sy': 'jy', 'cx': 'cx', 'cy': 'cy'}


def require(ok, message):
    if not ok:
        raise ValueError(message)


@lru_cache(maxsize=None)
def prelude(route):
    fixture = 'parity_vs_west' if route == 'west_pikachu' else route
    text = (ROOT/'port/scripts'/(fixture + '.txt')).read_text()
    menu, delimiter, _ = text.partition('\n@match\n')
    require(delimiter and '@scene 1:0' in menu, f'missing menu or match marker in {route}')
    if route == 'west_pikachu':
        # Keep the west stage cursor and use the second controller's original
        # character selection from the first route.
        require(menu.count('400 p=2 sx=61 sy=127') == 1, 'unexpected second port CSS inputs')
        menu = menu.replace('400 p=2 sx=61 sy=127', '400 p=2 sy=127')
    return '\n'.join(line for line in menu.splitlines() if line and not line.startswith('#')) + '\n@match\n'


@dataclass(frozen=True)
class Case:
    index: int
    route: str
    moves: tuple
    variant: int
    rng: int
    identifier: str
    script: str
    events: tuple
    expected: tuple


def make_case(index, seed=SEED):
    """Four menu routes, both ports' 8x8 opening moves and eight follow-up sequences."""
    require(0 <= index < COUNT and 0 <= seed < 2**32, 'case or seed out of range')
    n, route = divmod(index, len(ROUTES))
    n, left = divmod(n, len(MOVES))
    variant, right = divmod(n, len(MOVES))
    events, expected = [], []
    for port, move in enumerate((MOVES[left], MOVES[right])):
        # Each route and variant gives a distinct onset, even if menu choices
        # resolve to the same stage. Port 2 varies independently of port 1.
        start = 12 + route + 4 * (variant if not port else (variant * 5 + 3) % 8)
        toward = -80 if port else 80

        def press(at, duration, command, actions=None):
            events.extend(((at, port, command), (at + duration, port, '')))
            if actions:
                expected.append((at, port, actions))

        if move == 'jab':
            press(start, 3, 'A', (44,))
        elif move == 'crouch':
            press(start, 12, 'sy=-80', (39, 40))
        elif move == 'shield':
            press(start, 10, 'L', (178, 182))  # GuardOn or digital GuardReflect
            expected.append((start + 8, port, (179,)))  # Guard while held
        elif move == 'up_smash':
            # Port 1 uses the fighter's own motion states for both vertical smashes.
            press(start, 4, 'cy=80', (63,) if port else (342,))
        elif move == 'down_smash':
            press(start, 4, 'cy=-80', (64,) if port else (345,))
        elif move == 'dash':
            press(start, 6, f'sx={toward}', (20,))
        else:
            press(start, 8, 'X', (24,))
            if move == 'neutral_air':
                press(start + 16, 4, 'A', (65,))
            else:
                press(start + 16, 5, f'L sx={toward}', (236,))

        # Let the first move resolve, then test jump and airborne inputs on
        # both ports. A hit or a moving stage may interrupt these follow-ups.
        tick = start + 133
        follow = (variant + 3 * port) % 8
        press(tick, 8, 'Y')
        press(tick + 14 + variant, 4,
              ('A', 'X', 'cy=80', 'cy=-80', f'cx={toward}', f'cx={-toward}', 'R', f'L sx={toward}')[follow])
    events.sort()
    text = prelude(ROUTES[route])
    for tick, port, command in events:
        text += f'{tick}{" p=2" if port else ""} {command}'.rstrip() + '\n'
    key = hashlib.sha256(struct.pack('>I', seed) + text.encode()).digest()
    rng = int.from_bytes(key[:4], 'big') or 1
    identifier = f'{seed:08x}-{index:04d}-{key.hex()[:16]}'
    return Case(index, ROUTES[route], (MOVES[left], MOVES[right]), variant, rng,
                identifier, text, tuple(events), tuple(expected))


def from_identifier(identifier):
    seed, index, _ = identifier.split('-')
    case = make_case(int(index), int(seed, 16))
    require(case.identifier == identifier, 'case ID or menu fixture changed')
    return case


def check_input(command, pad, frame, port):
    """Compare the actual recorded pre-frame pad with the intended button and stick state."""
    buttons = 0
    axes = dict.fromkeys(AXES.values(), 0)
    for token in command.split():
        if '=' in token:
            axis, value = token.split('=')
            axes[AXES[axis]] = int(value) // 80
        else:
            buttons |= BUTTONS[token]
    label = f'frame {frame} p{port+1} {command or "released"}'
    require(pad['buttons'] & 0x0fff == buttons, f'{label} incorrect buttons {pad["buttons"]:#x}')
    for axis, expected in axes.items():
        require(abs(pad[axis] - expected) < 0.01, f'{label} {axis} was {pad[axis]}')
    require(abs(pad['trig'] - int(bool(buttons & 0x60))) < 0.01, f'{label} incorrect trigger')


def check_gameplay(case, rows, match, post, pre):
    """Check one full script against two separately emitted streams from the game."""
    require(len(rows) == FRAMES and all(row['frame'] == i for i, row in enumerate(rows, 1)),
            'missing, extra or out-of-order retraces')
    scenes = []
    for row in rows:
        scene = row['scene_major'], row['scene']
        if not scenes or scenes[-1] != scene:
            scenes.append(scene)
    require(scenes[-4:] == [(1, 0), (2, 0), (2, 1), (2, 2)], f'missing menu, CSS, SSS or VS scene {scenes}')
    require(len(match) >= case.events[-1][0] + 24, 'script did not reach its final gameplay window')
    first = len(rows) - len(match)
    require(all(row['match_frame'] == max(0, n - first) for n, row in enumerate(rows, 1)),
            'missing, duplicate or rewound match frames')
    require(set(range(-123, len(match) + 1)) == set(pre) == set(post), 'incomplete replay timeline')
    for at, port, actions in case.expected:
        actual = [match[n][f'p{port}_action'] for n in range(at + 1, at + 9)]
        require(any(value in actions for value in actual),
                f'p{port+1} expected action {actions} after {at}, observed {actual}')

    pads, states = hashlib.sha256(), hashlib.sha256()
    changes = {(at + 1, port): cmd for at, port, cmd in case.events}
    current = ['', '']
    motions = [set(), set()]
    for n, row in match.items():
        require((row['scene_major'], row['scene']) == (2, 2), f'wrong scene at match frame {n}')
        require(not any(row[f'p{i}_present'] for i in range(2, 6)), f'extra player at frame {n}')
        require(set(pre[n]) == set(post[n]) == {(0, 0), (1, 0)}, f'wrong player coverage at frame {n}')
        for p in (0, 1):
            pad, player = pre[n][p, 0], post[n][p, 0]
            current[p] = changes.get((n, p), current[p])
            check_input(current[p], pad, n, p)
            pads.update(struct.pack('>I5f', pad['buttons'], *(pad[k] for k in ('jx', 'jy', 'cx', 'cy', 'trig'))))
            prefix = f'p{p}_'
            require(row[prefix+'present'] == 1, f'missing p{p+1} at frame {n}')
            require(0 <= player['stocks'] <= 4 and 0 <= player['percent'] <= 999,
                    f'invalid stocks or damage at frame {n}')
            require(all(math.isfinite(player[k]) for k in ('x', 'y', 'facing', 'percent', 'shield')),
                    f'non-finite state at frame {n}')
            recorded = (player['state'], player['stocks'],
                        *(int(player['_float_bits'][k], 16) for k in ('x', 'y', 'facing', 'percent')))
            observed = tuple(row[prefix+k] for k in ('action', 'stocks', 'pos_x', 'pos_y', 'facing', 'percent'))
            require(observed == recorded, f'digest differs from replay for p{p+1} at frame {n}')
            states.update(struct.pack('>6I', *observed))
            motions[p].add(player['state'])
    require(all(len(s) >= 3 and 14 in s for s in motions), 'idle or missing fighter')
    return dict(match_frames=len(match), verified_player_frames=2*len(match), scenes=scenes,
                actions=[sorted(s) for s in motions], input_sha256=pads.hexdigest(), state_sha256=states.hexdigest())


def verify(case, work):
    host = (work/'host.log').read_text(errors='replace')
    for marker in ('gameplay: verified retail disc', 'slippi menus: off (--vanilla-game)',
                   'rng-seed: forced (VS item-setup boundary)', 'game returned 0'):
        require(marker in host, f'missing host marker {marker}')
    require(not (work/'home/curl-attempted').exists(), 'unexpected curl attempt')
    replays = list((work/'replays').rglob('*.slp'))
    require(len(replays) == 1, f'expected one offline recording, got {len(replays)}')
    start, post, pre = parse_slp(replays[0])
    rows, match = load(work/'digest.csv')
    result = check_gameplay(case, rows, match, post, pre)
    stage = int.from_bytes(start[0x13:0x15], 'big')
    fighters = [start[0x65], start[0x89]]
    require((stage, *fighters) == SETUPS[case.route], f'unexpected stage {stage} or fighters {fighters}')
    result.update(stage=stage, fighters=fighters,
                  digest_sha256=hashlib.sha256((work/'digest.csv').read_bytes()).hexdigest())
    return result
