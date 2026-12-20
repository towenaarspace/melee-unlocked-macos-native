#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the checkout with a verified game app and corresponding launcher objects.
set -euo pipefail
app=$(cd "$1" && pwd -P)
build=$(cd "${2:-.}" && pwd -P)
probe="$PWD/port/mac/tests/extension/check.cpp"
: "${MELEE_CHECK_DISC:?Set the path to a local disc image}"
export MELEE_CHECK_DISC=$(python3 -B -c 'from pathlib import Path; import os; print(Path(os.environ["MELEE_CHECK_DISC"]).resolve(strict=True))')
for path in "$app" "$build" "$MELEE_CHECK_DISC" "$probe"; do
  case "$path" in */Downloads/*|*/Desktop/*|*/Documents/*) exit 1;; esac
done
work=$(mktemp -d)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work" TMPDIR="$work" PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
/usr/bin/codesign --verify --deep --strict "$app"
sdl="$app/Contents/Frameworks"
for arch in ${ARCHES:-x86_64 arm64}; do
  dir="$build/build-mac-full"
  if [[ $arch == arm64 ]]; then dir="$build/build-mac-full-arm64"; fi
  if [[ ! "$dir/launcher-objects/port_app_launcher_room.cpp.o" -nt port/app/launcher_room_state.h ]]; then
    echo "Rebuild the $arch launcher with the current room state before testing"
    exit 1
  fi
  objects=()
  for obj in "$dir"/launcher-objects/*.o; do
    case "$obj" in *launcher_qt_*|*gen_*|*launcher_bridge*) continue;; esac
    objects+=("$obj")
  done
  out="$work/$arch/Contents/MacOS"
  mkdir -p "$out"
  ln -s "$app/Contents/Resources" "$out/../Resources"
  (cd "$build"
  nice -n 15 /usr/bin/clang++ -std=c++17 -arch "$arch" -mmacosx-version-min=15 \
    -Iport/mac -Iport/app -Iport/runtime/host -Iport/runtime/hle -Iport/runtime/abi -Iport/linux/launcher/core -isystem port/third_party \
    "$probe" "${objects[@]}" -Wl,-rpath,"$sdl" -L"$sdl" \
    -lSDL2-2.0.0 -lcurl -liconv -framework OpenGL -framework AppKit -framework Security \
    -framework CoreServices -framework CoreFoundation -framework IOKit -framework UniformTypeIdentifiers -o "$out/check")
  ln "$out/check" "$out/MeleeUnlocked"
  for route in play cli; do
    for mode in off on; do
      profile=$(mktemp -d)
      overrides=(MELEE_YOUGAME_EXTENSION=1)
      if [[ "$mode" == on ]]; then overrides=(EXPECT_ENABLED=1); fi
      running=$(pgrep -x MeleeUnlocked || [[ $? == 1 ]])
      if [[ $(printf '%s' "$running" | awk 'END {print NR}') -ge 8 ]]; then exit 2; fi
      echo "$arch $route $mode"
      (cd "$profile"
       nice -n 15 /usr/bin/env -i HOME="$profile" TMPDIR="$profile" CFFIXED_USER_HOME="$profile" PATH="$PATH" \
         ROSETTA_ADVERTISE_AVX=1 MELEE_LAUNCHER_TEST=1 MELEE_LAUNCHER_TEST_NO_API=1 MELEE_NO_GC_ADAPTER=1 \
         SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1 MELEE_CHECK_DISC="$MELEE_CHECK_DISC" \
         TEST_GAME="$app/Contents/MacOS/MeleeUnlocked" MELEE_TEST_YOUGAME_CHANNEL=1 "${overrides[@]}" \
         /usr/bin/sandbox-exec -p '(version 1)(allow default)(deny network*)' /usr/bin/arch "-$arch" "$out/check" "$route"
      ) >"$profile/check.log" 2>&1 || { echo "Failed profile $profile"; exit 3; }
      data="$profile/Library/Application Support/Melee Unlocked"
      if grep -Rqi 'slippi: logged in as' "$profile" || grep -Eq '/(Downloads|Desktop|Documents)/' "$data/launcher.ini"; then exit 4; fi
      grep -F "child validated, extension $mode" "$profile/check.log"
      [[ $(wc -l <"$data/digest.csv") -ge 180 ]]
      echo "PASS 180 frames"
    done
  done
done
