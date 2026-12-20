#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A launcher-only build from the public checkout. No game, private release kit or signing inputs.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
export HOME="$work" CFFIXED_USER_HOME="$work" TMPDIR="$work"
export MELEE_MAC_DEPS="$work/deps" MELEE_MAC_SDL="$work/deps/sdl2"
export SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
archive="$work/SDL2.tar.gz"
/usr/bin/curl --fail --silent --show-error --location --proto '=https' --retry 2 --max-time 120 \
  https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz -o "$archive"
echo "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165  $archive" | shasum -a 256 -c -
tar -xf "$archive" -C "$work"
cmake -S "$work/SDL2-2.32.10" -B "$work/sdl-build" -G Ninja \
  -DCMAKE_OSX_ARCHITECTURES='arm64;x86_64' -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$MELEE_MAC_SDL" \
  -DSDL_TEST=OFF -DSDL_TESTS=OFF -DSDL_STATIC=OFF -DSDL_SHARED=ON
cmake --build "$work/sdl-build" --target install --parallel 3
lipo "$MELEE_MAC_SDL/lib/libSDL2-2.0.0.dylib" -verify_arch arm64 x86_64
mkdir -p "$work/bin"
printf '#!/bin/sh\nexit 77\n' > "$work/bin/curl"
chmod 700 "$work/bin/curl"
export PATH="$work/bin:$PATH"
for cpu in arm64 x86_64; do
  MELEE_MAC_ARCH="$cpu" python3 -B port/mac/build_full.py --launcher-only
done
lipo -create build-mac-full{,-arm64}/MeleeUnlockedLauncher -output "$work/MeleeUnlockedLauncher"
lipo "$work/MeleeUnlockedLauncher" -verify_arch arm64 x86_64
echo 'Both Swift launcher architectures linked.'
bash port/mac/tests/appfree/run.sh arm64
NAV_SIZES=2 bash port/mac/tests/navigation/run.sh arm64
for suite in release pacing packaging handoff; do
  python3 -B -m unittest discover -s "port/mac/tests/$suite"
done
