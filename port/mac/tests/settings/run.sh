#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# From the repository root after the Intel launcher has been built.
set -eu
deps=${MELEE_MAC_DEPS:-"$PWD/build-mac-deps"}
sdl=$deps/sdl2/lib
work=$(mktemp -d)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:$PATH" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
sources=()
objects=()
for src in port/mac/launcher/*.swift; do
  [[ "$src" == */main.swift ]] || sources+=("$src")
done
for obj in build-mac-full/launcher-objects/*.o; do
  case "$obj" in *launcher_qt_*|*gen_*) continue;; esac
  objects+=("$obj")
done
nice -n 15 xcrun swiftc -swift-version 5 -target x86_64-apple-macos15.0 -module-name MacSettingsTest \
  -import-objc-header port/mac/launcher/bridge.h "${sources[@]}" port/mac/tests/settings/main.swift \
  "${objects[@]}" -lc++ -Xlinker -rpath -Xlinker "$sdl" -L"$sdl" -lSDL2-2.0.0 -lcurl -liconv \
  -framework OpenGL -framework AppKit -framework Security -framework CoreServices -framework CoreFoundation \
  -framework IOKit -framework UniformTypeIdentifiers -o "$work/settings_test"
cd "$work"
HOME="$work" ./settings_test
