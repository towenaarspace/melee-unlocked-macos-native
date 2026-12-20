#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
arch=${1:-arm64}
build=${BUILD_ROOT:-$PWD}
case "$arch" in
  arm64) dir=build-mac-full-arm64 ;;
  x86_64) dir=build-mac-full ;;
  *) exit 2 ;;
esac
work=$(mktemp -d)
export HOME="$work" TMPDIR="$work" CFFIXED_USER_HOME="$work"
sdl=${MELEE_MAC_DEPS:-"$build/build-mac-deps"}/sdl2/lib
objects=()
for obj in "$build/$dir"/launcher-objects/*.o; do
  case "$obj" in *launcher_qt_*|*gen_*) continue;; esac
  objects+=("$obj")
done
sources=()
for path in port/mac/launcher/*.swift; do
  [[ "$path" == */main.swift ]] || sources+=("$path")
done
nice -n 15 xcrun swiftc -swift-version 5 -target "$arch-apple-macos15.0" -module-name SidebarChecks \
  -import-objc-header port/mac/launcher/bridge.h "${sources[@]}" port/mac/tests/navigation/main.swift \
  "${objects[@]}" -lc++ -Xlinker -rpath -Xlinker "$sdl" -L"$sdl" -lSDL2-2.0.0 -lcurl -liconv \
  -framework OpenGL -framework AppKit -framework Security -framework CoreServices -framework CoreFoundation \
  -framework IOKit -framework UniformTypeIdentifiers -o "$work/probe"
contents="$work/Fixture.app/Contents"
mkdir -p "$contents/MacOS" "$contents/Resources/ui"
cp "$work/probe" "$contents/MacOS/probe"
cp -R port/app/stock_icons port/app/emotes "$contents/Resources/ui/"
nice -n 15 python3 -B port/mac/tests/navigation/run.py "$contents/MacOS/probe"
