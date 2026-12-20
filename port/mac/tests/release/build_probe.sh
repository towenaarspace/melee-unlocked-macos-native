#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run after building the launcher. Relink the hidden fixture in a temporary
# directory so no test hooks or files can enter the release.
set -eu
arch=${1:-arm64}
case "$arch" in
  arm64) dir=build-mac-full-arm64 ;;
  x86_64) dir=build-mac-full ;;
  *) exit 2 ;;
esac
sdl=${MELEE_MAC_DEPS:-"$PWD/build-mac-deps"}/sdl2/lib
work=$(mktemp -d)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work" TMPDIR="$work" PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
sources=()
objects=()
for src in port/mac/launcher/*.swift; do
  [[ "$src" == */main.swift ]] || sources+=("$src")
done
for obj in "$dir"/launcher-objects/*.o; do
  case "$obj" in *launcher_qt_*|*gen_*|*launcher_bridge*|*host_updater*|*mac_desktop.mm.o|*launcher_core.cpp.o|*launcher_yougame.cpp.o|*launcher_room.cpp.o|*launcher_yglobby.cpp.o|*yglobby_core.cpp.o) continue;; esac
  objects+=("$obj")
done
includes=(-Iport/linux/launcher/core -Iport/app -Iport/runtime/host -Iport/runtime/ppc -Iport/runtime/abi -isystem port/third_party)
cxx=(-std=c++17 -arch "$arch" -mmacosx-version-min=15 -DNOMINMAX -DMELEE_LINUX "-DMELEE_PORT_VERSION=\"$(cat VERSION)\"")
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
  -c port/linux/launcher/core/launcher_core.cpp -o "$work/core.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h \
  -c port/runtime/host/updater.cpp -o "$work/updater.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
  -c port/app/launcher_yougame.cpp -o "$work/yougame.o"
# The shared room state is passed by value. Compile every consumer against
# the current header when relinking from earlier launcher objects.
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
  -c port/app/launcher_room.cpp -o "$work/room.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
  -Iport/linux/launcher/core/win_ui -include port/linux/launcher/core/win_ui/win_ui.h \
  -O2 -fno-strict-aliasing -c port/app/launcher_yglobby.cpp -o "$work/listings.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -Iport/linux/compat -include port/linux/compat/windows.h -Iport/runtime/hle \
  -Iport/linux/launcher/core/win_ui -include port/linux/launcher/core/win_ui/win_ui.h \
  -c port/linux/launcher/core/yglobby_core.cpp -o "$work/yglobby.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -c port/mac/launcher/bridge.cpp -o "$work/bridge.o"
nice -n 15 clang++ "${cxx[@]}" "${includes[@]}" -c port/mac/tests/release/init.cpp -o "$work/init.o"
nice -n 15 xcrun swiftc -swift-version 5 -target "$arch-apple-macos15.0" -module-name MacUpdateTest \
  -import-objc-header port/mac/tests/release/fixture.h "${sources[@]}" port/mac/tests/release/{controls,layout,main}.swift \
  "$work/core.o" "$work/bridge.o" "$work/updater.o" "$work/yougame.o" "$work/room.o" "$work/listings.o" "$work/yglobby.o" "$work/init.o" "${objects[@]}" -lc++ -Xlinker -rpath -Xlinker "$sdl" -L"$sdl" -lSDL2-2.0.0 -lcurl -liconv \
  -framework OpenGL -framework AppKit -framework Security -framework CoreServices -framework CoreFoundation \
  -framework IOKit -framework UniformTypeIdentifiers -o "$work/probe"
echo "$work/probe"
