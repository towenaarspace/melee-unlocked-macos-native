# Offline Stage Builder regression

Set `MELEE_CHECK_DISC` to the absolute path of the isolated NTSC 1.02 test disc. Run from the repository root after preparing the release content and packaging the apps.

```sh
nice -n 15 python3 -I -B port/mac/tests/stages/check.py \
  --app build-mac-full/MeleeUnlocked.app \
  --app build-mac-full-arm64/MeleeUnlocked.app \
  --app build-mac-universal/MeleeUnlocked.app
```

Omit the `--app` arguments to check just the prepared kit. Each kit gets four joins, one per stage on each CPU slice. The probe calls the Mac loader's actual file import and the game's C merge routine. The disc inputs, joined stage files and comparison digests stay in memory. Only synthetic profile markers are written to the disposable test profiles.

The checks cover the stage markers, collision roots, relocation order, duplicate joins, truncated inputs, missing resources, profile shadows, imports, exports, downloads and the local status file. The probe launches no game or editor.
