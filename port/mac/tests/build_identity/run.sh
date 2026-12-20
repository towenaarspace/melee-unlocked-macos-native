#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# From the repository root after packaging both launchers and the universal app.
# Pass --handoff to test an invite-only party with two actual headless games.
set -eu
suite=build_identity
if [[ "${1:-}" == --handoff ]]; then
  shift
  : "${MELEE_CHECK_DISC:?Set the local test disc path}"
  suite=handoff
fi
work=$(mktemp -d)
mkdir "$work/bin" "$work/home"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:$PATH" HOME="$work/home" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
sdl="$PWD/build-mac-universal/MeleeUnlocked.app/Contents/Frameworks"
for arch in arm64 x86_64; do
  dir=build-mac-full
  if [[ $arch == arm64 ]]; then dir=build-mac-full-arm64; fi
  objects=()
  for obj in "$dir"/launcher-objects/*.o; do
    case "$obj" in *launcher_qt_*|*gen_*|*launcher_bridge*) continue;; esac
    objects+=("$obj")
  done
  nice -n 15 /usr/bin/clang++ -std=c++17 -arch "$arch" -mmacosx-version-min=15 \
    -Iport/app -Iport/runtime/host -Iport/runtime/hle -Iport/runtime/abi -Iport/linux/launcher/core -isystem port/third_party \
    "port/mac/tests/$suite/probe.cpp" "${objects[@]}" -Wl,-rpath,"$sdl" -L"$sdl" \
    -lSDL2-2.0.0 -lcurl -liconv -framework OpenGL -framework AppKit -framework Security \
    -framework CoreServices -framework CoreFoundation -framework IOKit -framework UniformTypeIdentifiers \
    -o "$work/probe-$arch"
done
nice -n 15 python3 -B "port/mac/tests/$suite/check.py" "$work" "$@"
