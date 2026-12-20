# Private launcher and game rehearsal

## Windows test coverage

The Windows [two-game harness](../../../../tools/yougame_fake/e2e.py) uses a local service. Its [bridge](../../../../tools/yougame_fake/fake_bridge.py) creates synthetic players and connects the game processes to that service. The [direct pair tool](../../../../tools/online_pair.py) defaults to local peering. Its real mode requires existing Slippi profiles. Neither provisions live YouGame accounts. On Mac, the party harness below checks real launcher callbacks, private tickets, game handoff and return against a loopback service.

Run from the repository root after packaging both CPU slices and the universal app. Set `MELEE_CHECK_DISC` to the absolute path of a local NTSC 1.02 test disc outside personal folders. The tests need the matching launcher objects. The game stays headless and muted.

The following checks open no services or games.

```sh
python3 -I -B port/mac/tests/handoff/test_cases.py
python3 -I -B port/mac/tests/handoff/test_result.py
python3 -I -B port/mac/tests/handoff/test_isolation.py
```

The first checks 1,536 distinct pairs of control scripts. The second checks generated replay events, including rollback, changed controls, camera flags and incomplete recordings. The third checks private requests, game capacity and isolated login guards. These tests do not count as played games.

The Apple launcher state test exercises 10,000 return cycles per CPU, including either player closing first and a delayed notification from an earlier game.

```sh
work=$(mktemp -d)
for arch in arm64 x86_64; do
  nice -n 15 /usr/bin/clang++ -std=c++17 -O1 -arch "$arch" -mmacosx-version-min=15 \
    -Iport/app -isystem port/third_party port/mac/tests/handoff/return_state.cpp -o "$work/return-$arch"
  nice -n 15 "$work/return-$arch"
done
```

## Run the Windows Friends flow on Mac

After building the selected CPU slice and setting `MELEE_CHECK_DISC`, run
`MELEE_MAC_ARCH=arm64 nice -n 15 python3 -B port/mac/tests/rooms/friends.py`
or substitute `x86_64`. Run one pair at a time. The original two-player script now opens two separate home rooms. This check uses its host menu navigation and in-match controls, then passes the host room to the guest through the accepted-invite test hook. Both game processes are headless, muted and restricted to loopback. A passing run requires two private identities, candidate exchange, a connected opponent on both sides, over 600 online frames per player and matching game checksums.

## Run private fixtures

The launcher test uses the production party callbacks with two synthetic local profiles. A test server listens on 127.0.0.1. A separate sandbox around each launcher and its game denies all non-loopback network traffic. No public queue or external player is accepted. Keep both sandboxing and the process-count check enabled. Use this in one terminal only and do not start additional pairs concurrently.

The server uses the local launcher's `TCP_NODELAY` setting for small WebSocket writes. The network summaries report rollback depth and stalled input frames on this local fixture. They do not measure public network latency or rendering performance.

For a private party and arena handoff, run

```sh
nice -n 15 bash port/mac/tests/build_identity/run.sh --handoff
```

For the first 48 full cases including rematches, run

```sh
nice -n 15 bash port/mac/tests/build_identity/run.sh --handoff \
  --private-match --case 0 --count 48 --rounds 2 --trace-pads
```

The runner alternates the host CPU on successive cases. Add `--reverse` to start with x86_64. Use further ranges from 48 through 1535 for longer runs. To repeat a subset of a full sequence that started at zero, replace `--case 0 --count 48` with the case numbers, for example `--repeat 1 5 8`. The host CPU follows the original sequence. Stage selection and network scheduling may vary.

The first 48 profiles use the same opening controls throughout a party. Later profiles start each game with a brief walk whose speed changes with elapsed scene time, then switch to match-relative controls. The audit counts the distinct input sequences that were actually recorded. It counts repeated profiles separately from distinct inputs.

`--rounds` accepts one through eight games. The game leaves the room at character select after that many results. Both launchers must reap their child process and still see the original two-member party before the guest leaves. The runner checks both private process groups for remaining children. Each pair has a finite frame budget. To exercise interruption at the end of a fixed budget, use `--rematch` in place of `--rounds 2`. This allows additional rounds after the required rematch.

Add `--restart-party` with `--rounds` and `--trace-pads` to close both games, verify that Start is available again, and open a second private arena from the original party. The second launch has its own recordings under `again`. The summary counts the second launch and its completed games separately.

Add `--locked-fixture` to exercise the launcher's private party prompt on a synthetic guest. It checks cancellation first, then uses a fixed in-memory test value on both sides. The test accepts no password input. It checks that the party admission message stays out of the room trace.

The runner prints a private scratch directory and writes one row per pair to `results.jsonl`. A strict comparison checks resolved replay events on both peers. Full games must have matching placements, reported winners and complete frame counts. An unfinished final game is checked only for the common recorded frames and excluded from completion totals. Leave raw logs and replays in the private test directory.

To reserve an idle machine between profiles, create an empty `hold` file in the printed scratch directory. The runner finishes its current pair, closes the local server, and waits up to one hour. Write `resume` into the same file when ready for the next pair.

## Audit the recordings and controller traces

Set `RUN` to the scratch directory printed by the runner. For a traced run with at least two requested games, run

```sh
python3 -I -B port/mac/tests/handoff/audit.py "$RUN" --rematch
python3 -I -B port/mac/tests/handoff/audit.py "$RUN" --rematch --summary
```

The audit reports strict equality separately from gameplay agreement. It checks every resolved input and engine state, all jointly confirmed controls and the reported checksums. For complete games this continues through the latest of the last recorded frame, both match-over markers and both checksum reports. Any later discrepancy remains a strict failure with its exact count and range. For interrupted games, only differences after both the recorded interval and an explicit disconnect are classified as teardown. The audit also identifies two replay differences.

* Engine frame zero consumes a local sample from the previous menu at replay frame -123. The first network pad is at -122. Only the controls of the first local port can receive this classification.
* A fighter's offscreen magnifier flag in post-frame byte 0x2A can change a frame later when two queued simulation steps share a draw. The audit reports the exact frames. Every other bit must agree.

The replay check compares setup, initial code stream, frame starts, controls, fighters, items and stage events after rollback. It validates the finalization markers in both recordings. The latest frame each side had confirmed at the time of writing can differ, so the runner reports this timing separately. An exact match of resolved replay events does not imply identical files.

Pass more run directories to `--summary` to count distinct outcomes across batches. Use `controls_sha256` for input sequences over the first 701 active frames and `trajectory_sha256` for completed fighter-state sequences. The independent `play_sha256` comparison uses only fighter, action, whole-unit positions, damage, shield and stocks. It excludes fractional motion, display flags, internal identifiers, names and timestamps. These counters do not establish real account access, a completed external match or compatibility with another operating system.
