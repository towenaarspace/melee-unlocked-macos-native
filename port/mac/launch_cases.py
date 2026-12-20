"""Build launch_cases.cpp with clang++ -std=c++17 -O2 -dynamiclib -Iport/third_party.
Pass its dylib path, then optionally --case 0x12345 or --count N for a subset.
"""
import argparse
import ctypes
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tools/yougame_fake'))
from fake_lobby import Lobby

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('library')
parser.add_argument('--case', type=lambda x: int(x, 0))
parser.add_argument('--count', type=int, default=1 << 20)
args = parser.parse_args()
check = ctypes.CDLL(args.library).check_room
seed = 0x98125
# Odd multiplier permutes the full 20-bit domain without replacement.
ids = [args.case] if args.case is not None else ((i*65537+seed) % (1 << 20) for i in range(args.count))
seen = bytearray(1 << 20)
failed = 0
for case in ids:
    if not 0 <= case < len(seen) or seen[case]:
        raise ValueError(case)
    seen[case] = 1
    lobby = Lobby(4, lambda **kw: None)
    model = [15]*4
    host = None
    for shift in range(0,20,4):
        p = (case >> shift) & 7
        if (case >> shift) & 8:
            lobby.leave(str(p))
            if p in model:
                model[model.index(p)] = 15
                if host == p:
                    host = next((q for q in model if q != 15), None)
        else:
            if p not in model and 15 in model:
                model[model.index(15)] = p
                if host is None:
                    host = p
            if lobby.join(str(p), 'Guest'+str(p)) != (p in model):
                raise RuntimeError(hex(case), 'join')
        if [int(s.get('id',15)) for s in lobby.seats] != model or lobby.host != (model.index(host) if host is not None else None):
            raise RuntimeError(hex(case), 'seat or host')
    result = check(case, sum(p << (4*i) for i,p in enumerate(model)), -1 if host is None else host)
    if result:
        failed += 1
        if failed <= 10:
            print(hex(case), 'rule', result)
print('seed',hex(seed),'distinct',sum(seen),'failed',failed)
sys.exit(bool(failed))
