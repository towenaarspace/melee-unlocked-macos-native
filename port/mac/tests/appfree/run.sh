#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the project root after building the launchers.
set -eu
work=$(mktemp -d)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' > "$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work" TMPDIR="$work" PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
sdl=${MELEE_MAC_DEPS:-"$PWD/build-mac-deps"}/sdl2/lib
if [ "$#" -eq 0 ]; then set -- arm64 x86_64; fi
for arch in "$@"; do
  echo "$arch"
  case "$arch" in
    arm64) dir=build-mac-full-arm64 ;;
    x86_64) dir=build-mac-full ;;
    *) exit 2 ;;
  esac
  source_dir="${BUILD_ROOT:-$PWD}/$dir/launcher-objects"
  case "$source_dir" in */Desktop/*|*/Downloads/*|*/Documents/*) exit 1;; esac
  if [[ ! "$source_dir/port_app_launcher_room.cpp.o" -nt port/app/launcher_room_state.h ]]; then
    echo "Rebuild the launcher objects with the current room state before testing"
    exit 1
  fi
  objects=()
  for obj in "$source_dir"/*.o; do
    case "$obj" in *launcher_qt_*|*gen_*|*launcher_bridge*|*launcher_core.cpp.o) continue;; esac
    objects+=("$obj")
  done
  flags=(-std=c++17 -arch "$arch" -mmacosx-version-min=15 -DNOMINMAX -DMELEE_LINUX "-DMELEE_PORT_VERSION=\"$(cat VERSION)\"" -Iport/linux/launcher/core -Iport/app -Iport/runtime/host -Iport/runtime/ppc -Iport/runtime/abi -isystem port/third_party)
  nice -n 15 clang++ "${flags[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
    -c port/linux/launcher/core/launcher_core.cpp -o "$work/core-$arch.o"
  nice -n 15 clang++ "${flags[@]}" -Iport/mac/launcher port/mac/launcher/bridge.cpp port/mac/tests/appfree/probe.cpp \
    "$work/core-$arch.o" "${objects[@]}" -Wl,-rpath,"$sdl" -L"$sdl" \
    -lSDL2-2.0.0 -lcurl -liconv -framework OpenGL -framework AppKit -framework Security \
    -framework CoreServices -framework CoreFoundation -framework IOKit -framework UniformTypeIdentifiers \
    -o "$work/probe-$arch"
  nice -n 15 python3 -B port/mac/tests/appfree/check.py "$work/probe-$arch"
done
