#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the repository root. Only the launcher compatibility headers are needed.
set -eu
work=$(mktemp -d /private/tmp/mu-unicode.XXXXXXXX)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work" TMPDIR="$work" PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1 MELEE_LAUNCHER_TEST=1
for arch in arm64 x86_64; do
  nice -n 15 /usr/bin/clang++ -std=c++17 -arch "$arch" -mmacosx-version-min=15 \
    -Iport/linux/compat -Iport/linux/launcher/core/win_ui \
    port/mac/tests/unicode_home/check.cpp -o "$work/check-$arch"
  mkdir "$work/$arch"
  echo "$arch"
  (cd "$work/$arch" && HOME="$PWD" TMPDIR="$PWD" "$work/check-$arch")
done
