#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# No launcher main or native desktop platform plugin is started.
set -eu
arch=${1:-arm64}
case "$arch" in
  arm64) dir=build-mac-full-arm64 ;;
  x86_64) dir=build-mac-full ;;
  *) exit 2 ;;
esac
qt=${MELEE_MAC_QT:-"${MELEE_MAC_DEPS:-$PWD/build-mac-deps}/qt/6.8.3/macos"}
test -f "$qt/plugins/platforms/libqoffscreen.dylib"
work=$(mktemp -d)
if test -n "${2:-}"; then
  mkdir "$2"
  export MELEE_QT_CONTROL_CAPTURES="$2"
else
  unset MELEE_QT_CONTROL_CAPTURES
fi
export HOME="$work" TMPDIR="$work" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORM_PLUGIN_PATH="$qt/plugins/platforms"
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' > "$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
src=port/linux/launcher/qt
flags=(-std=c++17 -arch "$arch" -mmacosx-version-min=15 -DQT_NO_DEBUG -F"$qt/lib" -Iport/linux/launcher/core -I"$src" -Iport/app -Iport/runtime/host)
if test "$arch" = arm64; then flags+=(-include arm_acle.h); fi
for module in QtWidgets QtCore QtGui QtNetwork QtSvg; do flags+=(-I"$qt/lib/$module.framework/Headers"); done
function compile_fixture() {
  nice -n 15 /usr/bin/clang++ "${flags[@]}" "$@"
}
for unit in Dialogs MainWindow SwiftChat; do
  compile_fixture -fsyntax-only "$src/$unit.cpp"
  echo "PASS $arch $unit.cpp"
done
nice -n 15 "$qt/libexec/moc" -I"$src" -F"$qt/lib" "$src/pages/GamePage.h" -o "$work/moc_game.cpp"
nice -n 15 "$qt/libexec/moc" -I"$src" -F"$qt/lib" "$src/SkinCanvas.h" -o "$work/moc_canvas.cpp"
compile_fixture port/mac/tests/release/qt_controls.cpp "$src/pages/GamePage.cpp" "$work/moc_game.cpp" \
  "$src"/{SkinCanvas,Sidebar,StatusLine,FriendsRail,LobbyPaint,MeleeText}.cpp "$work/moc_canvas.cpp" \
  "$dir"/launcher-objects/port_linux_launcher_qt_Theme.cpp.o \
  "$dir"/launcher-objects/*gen_qrc_resources.cpp.o \
  -framework QtCore -framework QtGui -framework QtWidgets -Wl,-rpath,"$qt/lib" -o "$work/controls"
nice -n 15 "$work/controls" "$PWD/build-mac-universal/MeleeUnlocked.app/Contents/Resources/lang"
