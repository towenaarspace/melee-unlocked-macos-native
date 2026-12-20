#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the repository root after both launchers build. Pass --case ID to replay one input.
set -eu
: "${MELEE_CHECK_DISC:?Set the path to the local disc image}"
sdl=${MELEE_MAC_DEPS:-"$PWD/build-mac-deps"}/sdl2/lib
work=$(mktemp -d)
mkdir "$work/bin" "$work/home"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:$PATH" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1 HOME="$work/home"
includes=(-Iport/app -Iport/runtime/host -Iport/runtime/hle -Iport/runtime/abi -Iport/linux/launcher/core -isystem port/third_party)
nice -n 15 clang++ -std=c++17 -O2 -dynamiclib -DMU_SQUAD=1 "${includes[@]}" \
  port/mac/launch_online.cpp -o "$work/online.dylib"
for arch in x86_64 arm64; do
  dir=build-mac-full
  if [[ $arch == arm64 ]]; then dir=build-mac-full-arm64; fi
  dir="${BUILD_ROOT:-$PWD}/$dir"
  case "$dir" in */Desktop/*|*/Downloads/*|*/Documents/*) exit 1;; esac
  if [[ ! "$dir/launcher-objects/port_app_launcher_room.cpp.o" -nt port/app/launcher_room_state.h ]]; then
    echo "Rebuild the $arch launcher with the current room state before testing"
    exit 1
  fi
  objects=()
  for obj in "$dir"/launcher-objects/*.o; do
    case "$obj" in *launcher_qt_*|*gen_*|*launcher_bridge*) continue;; esac
    objects+=("$obj")
  done
  for name in probe profiles party; do
    src=port/linux/launcher/dev/lobby_probe.cpp
    if [[ $name == profiles ]]; then src=port/mac/tests/rooms/profiles.cpp; fi
    if [[ $name == party ]]; then src=port/mac/launch_party.cpp; fi
    nice -n 15 clang++ -std=c++17 -arch "$arch" -mmacosx-version-min=15 "${includes[@]}" \
      "$src" "${objects[@]}" -Wl,-rpath,"$sdl" -L"$sdl" \
      -lSDL2-2.0.0 -lcurl -liconv -framework OpenGL -framework AppKit -framework Security \
      -framework CoreServices -framework CoreFoundation -framework IOKit -framework UniformTypeIdentifiers \
      -o "$work/$name-$arch"
  done
  isolated=$(mktemp -d)
  (cd "$isolated"
   HOME="$isolated" TMPDIR="$isolated" MELEE_LAUNCHER_TEST=1 MELEE_LAUNCHER_TEST_NO_API=1 \
     MELEE_LAUNCHER_TEST_SCRIPT=1 "$work/profiles-$arch") >"$work/$arch.log" 2>&1 || {
    echo "Profile checks failed for $arch. See $work/$arch.log"
    exit 1
  }
  if grep -qi 'slippi: logged in as' "$work/$arch.log" ||
     grep -Eq '/(Downloads|Desktop|Documents)/' "$isolated/launcher-fixture/launcher.ini"; then
    echo "Profile isolation failed for $arch"
    exit 1
  fi
  echo "$arch $(grep '^PASS ' "$work/$arch.log")"
done
python3 -B port/mac/launch_online.py "$work/online.dylib" --probe "$work/probe-arm64" \
  --peer-probe "$work/probe-x86_64" --party "$work/party-arm64" "$work/party-x86_64" "$@"
