#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
work=$(mktemp -d)
mkdir "$work/bin"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work" TMPDIR="$work" PATH="$work/bin:$PATH"
for arch in arm64 x86_64; do
  nice -n 15 clang++ -std=c++17 -O2 -arch "$arch" -Iport/runtime/gx -Iport/runtime/host \
    port/mac/tests/backlog/verify.cpp -o "$work/test-$arch"
  echo "$arch"
  "$work/test-$arch"
done
