"""Offline generation checks only. This file starts no games or services."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from cases import ACTIVITIES, CASE_COUNT, schedule, script
import json

valid = set('A B X Y L R Z sx=127 sx=-127 cx=127 cx=-127'.split())
valid.update(f'sx={direction * magnitude}' for direction in (-1, 1) for magnitude in range(37, 68))
all_cases = set()
first_match = set()
for case in range(CASE_COUNT):
    pair = tuple(script(case, seat) for seat in range(2))
    assert pair[0] != pair[1]
    all_cases.add(pair)
    per_seat = []
    for seat, text in enumerate(pair):
        assert '@loop' not in text
        menu, match = text.split('@match\n')
        rows = match.splitlines()
        keys = [int(s.split()[0]) for s in rows]
        assert sorted(set(keys)) == keys and keys[0] == (0 if case < 48 else 9)
        phases = menu.splitlines()[5:]
        assert len(phases) == (0 if case < 48 else 31)
        for i, phase in enumerate(phases):
            assert phase == f'{320 + 540*i} sx={(34+i) * (1 if seat == 0 else -1)}'
        assert all(set(entry.split()[1:]) <= valid for entry in rows)
        assert not rows[-1].split()[1:]
        states = {int(entry.split()[0]): entry.split()[1:] for entry in rows}
        assert all(not states[max(k for k in keys if k <= f)] for f in (852, 880, 920, 1019, 1132, 1400))
        # Redundant repeats of a held input must not make a case unique.
        transitions = []
        previous = ()
        for key in keys:
            if key > 700:
                break
            controls = tuple(sorted(states[key]))
            if previous != controls:
                transitions.append((key, controls))
            previous = controls
        per_seat.append(tuple(transitions))
    first_match.add(tuple(per_seat))
assert len(all_cases) == len(first_match) == CASE_COUNT
full = schedule(0, CASE_COUNT)
assert full == schedule(0, 48) + schedule(48, CASE_COUNT-48)
repeat = [1, 3, 4, 5, 12, 16, 96]
assert schedule(0, 1, repeat=repeat) == [full[n] for n in repeat]
assert schedule(0, 1, True, repeat) == [(n, not full[n][1]) for n in repeat]
for request in ((0, 0), (CASE_COUNT, 1), (0, 2, False, [1]), (0, 1, False, []),
                (0, 1, False, [1, 1]), (0, 1, False, [-1]), (0, 1, False, [CASE_COUNT])):
    try:
        schedule(*request)
    except ValueError:
        continue
    raise AssertionError('Missing range check')
for case, seat in ((CASE_COUNT, 0), (-1, 1), (2, 2)):
    try:
        script(case, seat)
    except ValueError:
        continue
    raise AssertionError('Missing bounds check')
print(json.dumps(dict(offline_generation_only=True, case_pairs=len(first_match), activities=ACTIVITIES,
                      neutral_result_window=True)))
