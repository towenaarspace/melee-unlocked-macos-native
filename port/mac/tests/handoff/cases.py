"""Finite headless controls for invitation-only local fixture matches."""
# SPDX-License-Identifier: GPL-2.0-or-later
CASE_COUNT = 48 * 32
ACTIVITIES = ('movement', 'dash_attack', 'shield', 'aerial', 'smash', 'grab', 'dash_back', 'special')


def schedule(case, count, reverse=False, repeat=None):
    if repeat is not None:
        if case or count != 1 or not repeat or len(repeat) != len(set(repeat)):
            raise ValueError('Choose distinct repeat cases without --case or --count')
        if any(n < 0 or n >= CASE_COUNT for n in repeat):
            raise ValueError(f'Choose repeat cases within 0..{CASE_COUNT-1}')
        # Keep each host CPU from the original full sequence starting at zero.
        return [(n, reverse ^ bool(n % 2)) for n in repeat]
    if count < 1 or case < 0 or case + count > CASE_COUNT:
        raise ValueError(f'Choose a nonempty range within 0..{CASE_COUNT-1}')
    return [(case + i, reverse ^ bool(i % 2)) for i in range(count)]


def script(case, seat):
    if not 0 <= case < CASE_COUNT or seat not in (0, 1):
        raise ValueError('Expected an available case and seat 0 or 1')
    repeat, case = divmod(case, 48)
    group, variant = divmod(case, 6)
    period = 240 - variant * 8
    delay = 20 + 50 * (seat ^ (variant % 2)) + group
    direction = 127 if (case // 2 + seat * (case // 4)) % 2 else -127
    towards = 127 if seat == 0 else -127
    move = f'sx={towards}'
    drive = f'sx={direction}'
    events = {0: ''}
    if group:
        first = 4 + variant * 2 + seat * 3
        t = 33 + 3 * variant + seat * 2
        events[first] = move
        action = ACTIVITIES[group]
        if action == 'dash_attack':
            events[t] = move+' A'
            events[t+3] = move
        elif action == 'shield':
            events[t] = 'L' if seat == 0 else 'R'
            events[t+10] = ''
        elif action == 'aerial':
            events[t] = move + (' X' if seat == 0 else ' Y')
            events[t+2] = move
            events[t+8] = move+' A'
            events[t+11] = move
        elif action == 'smash':
            events[t-5] = ''
            events[t] = f'cx={towards}'
            events[t+3] = ''
        elif action == 'grab':
            events[t] = 'Z' if seat == variant%2 else 'R'
            events[t+6] = ''
        elif action == 'dash_back':
            events[t] = f'sx={-towards}'
            events[t+8] = move
            events[t+16] = 'A'
            events[t+18] = ''
        elif action == 'special':
            events[t] = 'B'
            events[t+3] = ''
        events[78 + 12 * (delay > 50)] = drive
    else:
        events[delay] = drive
    if repeat:
        # Vary the opening walk before either player can lose a stock. Vary
        # the later stop and restart independently of the character select.
        events[1] = f'sx={(36 + repeat) * (1 if seat == 0 else -1)}'
        events[3] = ''
        pause = 109 + 2 * repeat + seat
        events[pause] = ''
        events[pause + 4 + repeat % 7] = drive
    for cycle in range(4):
        if cycle:
            events[cycle * period + delay] = drive
        events[min((cycle+1)*period - 2, 852)] = ''
    # Return the stick to neutral before the result. Stages where both players
    # are still standing get another movement interval.
    events[1020] = drive
    events[1132] = ''
    if group:
        events[1200] = drive
        events[1380] = ''
    rows = ['@scene 8', '60 sx=61 sy=127', '77', '100 A', '110']
    if repeat:
        # The scene clock persists between matches. Use it for an opening
        # walk at a different speed each round, before scripted attacks take
        # over on the match clock. No extra buttons are pressed in menus.
        for phase in range(31):
            strength = 34 + phase
            rows.append(f'{320 + phase * 540} sx={strength if seat == 0 else -strength}')
        del events[0]
        events = {(frame + 8 if frame < 100 else frame): value for frame, value in events.items()}
    rows.append('@match')
    rows.extend((f'{frame} {state}').rstrip() for frame, state in sorted(events.items()))
    return '\n'.join(rows)+'\n'
