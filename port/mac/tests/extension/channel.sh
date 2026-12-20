#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the checkout. Long build paths cause the socket fixture to skip.
set -euo pipefail
work=$(mktemp -d /private/tmp/mu-app.XXXXXXXX)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' > "$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export HOME="$work" TMPDIR="$work" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
for arch in arm64 x86_64; do
  profile="$work/$arch"
  mkdir -m 700 "$profile"
  nice -n 15 /usr/bin/clang++ -arch "$arch" -std=c++17 -O2 -mmacosx-version-min=15 \
    -Iport/runtime/hle -isystem port/third_party port/tests/yougame_channel_test.cpp \
    port/runtime/hle/yougame_channel.cpp -o "$profile/channel"
  echo "$arch"
  (cd "$profile" && HOME="$profile" TMPDIR="$profile" nice -n 15 /usr/bin/arch "-$arch" ./channel "$profile/sockets") | tee "$profile/groups.log"
  if grep -Eiq 'skipped|slippi: logged in as' "$profile/groups.log"; then exit 2; fi
  awk '/^yougame_channel: [0-9]+ groups passed$/ && $2 >= 13 {ok=1} END {exit !ok}' "$profile/groups.log"
done
