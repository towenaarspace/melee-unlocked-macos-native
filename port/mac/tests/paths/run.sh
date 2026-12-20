#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
temp=$(mktemp -d)
export HOME=$temp TMPDIR=$temp SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
mkdir "$temp/bin"
printf '#!/bin/sh\nexit 77\n' > "$temp/bin/curl"
chmod 700 "$temp/bin/curl"
export PATH="$temp/bin:/usr/bin:/bin:/usr/sbin:/sbin"
for arch in arm64 x86_64; do
  profile="$temp/$arch"
  mkdir "$profile"
  nice -n 15 /usr/bin/clang++ -arch "$arch" -std=c++17 -mmacosx-version-min=15 -Iport/mac \
    port/mac/tests/paths/check.cpp -o "$temp/probe-$arch"
  echo "$arch"
  (cd "$profile" && HOME="$profile" TMPDIR="$profile" nice -n 15 /usr/bin/arch "-$arch" "$temp/probe-$arch")
done
