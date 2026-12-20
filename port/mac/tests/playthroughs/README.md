# Mac offline VS playthroughs

This suite boots a packaged game and drives both controllers from the menu through character and stage selection into a short VS match. It runs headless, muted and unpaced. It does not exercise online services, rendered frame pacing or a full match to the results screen.

Set `MELEE_CHECK_DISC` to the local NTSC 1.02 disc and choose a packaged slice with `MELEE_MAC_ARCH` (defaults to arm64). Run from the repository root.

```sh
python3 -B -m unittest discover -s port/mac/tests/playthroughs -v
python3 -B port/mac/tests/playthroughs/run.py --plan
nice -n 15 python3 -B port/mac/tests/playthroughs/run.py --smoke --run first_four
nice -n 15 python3 -B port/mac/tests/playthroughs/run.py --all --run candidate --jobs 1
```

The full plan has four menu routes, eight opening moves per controller and eight timing and follow-up variants. Each case uses a distinct two-port input sequence. Its ID encodes the seed, index and a fingerprint of the script. Replay one by passing `--case ID --run recheck`, or run a subset with `--span FIRST COUNT` using zero-based indices. One worker is the default. The optional second worker needs a free game slot.

Each run freezes the app, build manifest and source version in `build-mac-logs/playthroughs/<label>/package`. Each launch gets a fresh temporary profile and a fake curl. Logs, inputs, command, digest and replay are saved in a per-case archive before discarding the temporary profile. The summary requires distinct observed inputs, distinct player state streams and distinct digests. It also records any duplicate case IDs and failures. Each case checks both controllers' actual inputs, expected opening actions, exact player-frame coverage and six fields shared by the replay and digest.

To pause after the current batch, create an empty file named `PAUSE` in the run folder. Move it aside and rerun the same command to resume. Completed archives are verified before reuse. Use a new run label for a changed suite, a different build or to retry a failed case.

After a run, audit the frozen binaries, archived commands, profiles, boot and exit markers, and gameplay histories. The second command compares two complete runs of the same cases, including every in-match digest field except the boot-relative retrace. Menu RNG can differ before the VS seed is applied.

```sh
nice -n 15 python3 -B port/mac/tests/playthroughs/audit.py --run candidate
nice -n 15 python3 -B port/mac/tests/playthroughs/audit.py --run final --compare candidate
```

The audit counts per-frame action pairs and distinct action timelines separately from complete gameplay histories. A partial run reports completed records so far and exits with a nonzero status until every case has passed.
