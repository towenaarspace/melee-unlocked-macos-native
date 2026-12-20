#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run from the checkout. Python and the native launcher fixture must use
# the same sanitizer runtime, initialized before any dynamic libraries.
set -euo pipefail
work=$(mktemp -d)
mkdir -p "$work/bin" "$work/build" "$work/normal" "$work/sanitized"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export HOME="$work/build" TMPDIR="$work/build" PATH="$work/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
developer=${DEVELOPER_DIR:-$(xcode-select -p)}
frameworks="$developer/Library/Frameworks"
test -f "$frameworks/Python3.framework/Headers/Python.h"
common=(-std=c++17 -dynamiclib -Iport/third_party port/mac/launch_cases.cpp)
instrument=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
if [[ ${1:-} == --sanitizers-only ]]; then
  shift
else
  nice -n 15 clang++ -O2 "${common[@]}" -o "$work/cases.dylib"
  HOME="$work/normal" TMPDIR="$work/normal" nice -n 15 /usr/bin/python3 -I -B port/mac/launch_cases.py "$work/cases.dylib" "$@"
fi
nice -n 15 clang++ -O1 -g "${instrument[@]}" "${common[@]}" -o "$work/checked.dylib"
cat >"$work/runner.c" <<'C'
#include <Python3/Python.h>
int main(int argc, char **argv) { return Py_BytesMain(argc, argv); }
C
nice -n 15 clang "${instrument[@]}" "$work/runner.c" -I"$frameworks/Python3.framework/Headers" -F"$frameworks" -framework Python3 \
  -Wl,-rpath,"$frameworks" -o "$work/runner"
export HOME="$work/sanitized" TMPDIR="$work/sanitized" ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
nice -n 15 "$work/runner" -I -B port/mac/launch_cases.py "$work/checked.dylib" --count 8192 "$@"
