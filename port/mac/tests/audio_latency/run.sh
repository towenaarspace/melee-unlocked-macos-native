#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# From the repository root: build and run the CoreAudio vs SDL latency test (see main.mm).
# MELEE_MAC_SDL: an SDL2 install (include/ and lib/), the one the app bundles.
set -eu
sdl=${MELEE_MAC_SDL:-"$HOME/Documents/Codex/deps/sdl2-arm64"}
work=$(mktemp -d)
xcrun clang++ -std=c++17 -O2 -I"$sdl/include" port/mac/tests/audio_latency/main.mm port/mac/coreaudio_out.cpp \
  -L"$sdl/lib" -lSDL2-2.0.0 -Wl,-rpath,"$sdl/lib" -framework AudioToolbox -framework CoreAudio \
  -framework CoreFoundation -o "$work/audio_latency"
"$work/audio_latency" "$@"
