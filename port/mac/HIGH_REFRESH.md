# High refresh rendering on macOS

The 1.0.95.1 test build pairs the 1.0.95 Mac host with a Mac-compatible game library built from the same source. Use a separate app for testing. Keep the 1.0.19.4 host and its library together if you need to go back.

## Design

The simulation thread feeds the existing bounded frame queue at the original 60 Hz. The main thread owns Cocoa, SDL window events and the presentation loop. The renderer samples the authored animation between simulation frames. It uploads geometry and shader constants in batches and binds aligned ranges for each draw.

Metal is the default for standalone Mac windows. Older automatic profiles move to Metal. Explicit OpenGL and Vulkan choices carry over. The embedded YouGame panel requires OpenGL. To change the renderer, use **Settings > Video > Graphics backend**, save and restart. If startup fails, set `backend opengl` in `~/Library/Application Support/MeleeUnlocked/port-settings-optimized.ini` or pass `--backend opengl` to the game executable.

The first run creates **port-settings-optimized.ini** beside the normal settings file. It seeds this profile from the earlier high-refresh profile if present, otherwise from the regular profile. Defaults are Match monitor, 2× internal resolution, VSync and supersampling off, FPS counter on. The normal game's saves, replays and launcher folders remain shared.

## Build and verify

Use the Mac full-host prerequisites in README.md, including the matching generated headers, SDL2 and Mac-compatible game library. With the game library, matching snapshot exclusions and Sys directory in build-mac-input, run `python3 -B port/mac/build_full.py --squad-strike` to compile and package the host. Use the native game build described in M7-0956.md with the current source and Squad Strike enabled. Set GAME to build-mac-full-squad/MeleeUnlocked.app. The launcher packaging script needs Homebrew xdelta and xz. Replay video export uses the local FFmpeg executable at /opt/homebrew/bin/ffmpeg or /usr/local/bin/ffmpeg. Keep all game assets, generated binaries, local profiles, logs and replays outside Git.

For a controlled comparison, use the same local replay, the same display, a warm shader cache and a temporary copy of the same profile for each build. The example below targets a standalone test bundle. Set GAME to the absolute path of MeleeUnlocked.app and ISO and REPLAY to your own files. Use a fresh temporary home per run. Set CACHE to a dedicated, writable shader cache directory.

```sh
scratch=$(mktemp -d)
mkdir -p "$scratch"/{User,CardA,Replays}
HOME="$scratch" MELEE_NO_GC_ADAPTER=1 MELEE_GL_COSTS=1 \
  "$GAME/Contents/MacOS/MeleeUnlocked" --hidden --frames 960 --window 2560x1440 \
  --load-settings --threaded-renderer --volume 0 --iso "$ISO" --replay "$REPLAY" \
  --settings-path "$scratch/port-settings.ini" --user-dir "$scratch/User" \
  --card-dir "$scratch/CardA" --sys-dir "$GAME/Contents/Resources/Sys" \
  --replay-dir "$scratch/Replays" --log-file "$scratch/port.log" \
  --shader-cache "$CACHE" >"$scratch/render.log" 2>&1
python3 port/mac/benchmark_refresh.py "$scratch/render.log"
```

For pixel comparison, use a separate run capped at 60 with `--fps 60 --frame-mode authored --capture "$scratch/frame.ppm" --capture-sim-frame 310` and compare the two PPM files with the command below.

```sh
python3 port/mac/benchmark_refresh.py before.log after.log --frames before.ppm after.ppm
```

A single frame checks only that frame. A hidden window measures renderer throughput and pacing, not scanout or live controller latency. Check a local VS match on the display before release.

## Launching alongside an installed game

The High FPS download includes the optimized game host and Mac Launcher 1.0.95.1. For [visual mods](launcher/MODS.md), use Mods in this launcher. To package it locally, set GAME to the optimized game bundle with its build manifest. Build the launcher first, then embed its ZIP. The first launch extracts it to a versioned folder under ~/Library/Application Support/Melee Unlocked High FPS. No launcher installation in Applications is required.

```sh
bash port/mac/launcher/package-launcher.sh
LAUNCHER_ZIP=build-mac-launcher/Melee-Unlocked-Launcher-macos-arm64-1.0.95.1.zip
bash port/mac/package-high-refresh.sh "$GAME" "$PWD/Melee Unlocked High FPS.app" "$LAUNCHER_ZIP" "$(shasum -a 256 "$LAUNCHER_ZIP" | cut -d' ' -f1)"
"$PWD/Melee Unlocked High FPS.app/Contents/MacOS/HighRefresh" --check-routing
```

For a prerelease, append a positive integer as the fifth argument to `package-high-refresh.sh`. For example, `2` adds `-experimental.2` to the manifest channel and leaves the launcher revision unchanged.

Quit both the game and the launcher before opening High FPS. The entry point passes the embedded game path through MELEE_MAC_APP. Launching another copy of the regular launcher while one is open would hand the request to the older process and lose the selected path. Check the game log for “High refresh: main thread rendering” to confirm selection.
