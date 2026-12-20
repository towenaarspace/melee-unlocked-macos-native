#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
root=$PWD
source_app=${1:-"$root/build-mac-universal/MeleeUnlocked.app"}
source_app=$(cd "$source_app" && pwd)
work=$(mktemp -d)
export HOME="$work" TMPDIR="$work" MELEE_PRO_AI_NO_DOWNLOAD=1
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1 ROSETTA_ADVERTISE_AVX=1
mkdir -p "$work/bin" "$work/Contents/"{MacOS,Frameworks,Resources} "$work/user"
printf '#!/bin/sh\nexit 77\n' >"$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:$PATH"
ln -s "$source_app/Contents/Resources/ProAI" "$work/Contents/Resources/ProAI"
ln -s "$source_app/Contents/Frameworks/libonnxruntime.dylib" "$work/Contents/Frameworks/libonnxruntime.dylib"
for arch in x86_64 arm64; do
  dir=build-mac-full
  if [[ $arch == arm64 ]]; then dir=build-mac-full-arm64; fi
  exe="$work/Contents/MacOS/probe-$arch"
  object="$dir/objects/port_runtime_hle_phillip_ai.cpp.o"
  if [[ ${TRAINING_FROM_SOURCE:-0} == 1 ]]; then
    object="$work/training-$arch.o"
    nice -n 15 /usr/bin/clang++ -arch "$arch" -std=c++17 -O2 -mmacosx-version-min=15 -w \
      -DMELEE_LINUX -DMELEE_SOURCE_PORT -include port/linux/compat/windows.h \
      -Iport/linux/compat -Iport/runtime/hle -Iport/runtime/ppc -Iport/runtime/host -Iport/runtime/abi \
      -Iport/runtime/gx -Iport/third_party -Iport/third_party/onnxruntime/include \
      -c port/runtime/hle/phillip_ai.cpp -o "$object"
  fi
  nice -n 15 /usr/bin/clang++ -arch "$arch" -std=c++17 -O2 -mmacosx-version-min=15 -Iport/runtime/hle \
    port/mac/tests/training/run.cpp "$object" -o "$exe"
  echo "$arch"
  (cd "$work/user" && nice -n 15 /usr/bin/arch "-$arch" "$exe") 2>&1 | tee "$work/$arch.log"
  if grep -Ei 'Non-zero status|pro ai: (input|step|output):|error|slippi: logged in as' "$work/$arch.log"; then
    exit 8
  fi
  [[ $(grep -c '^PASS fighter' "$work/$arch.log") == 4 ]]
done
