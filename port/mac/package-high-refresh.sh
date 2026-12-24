#!/bin/bash
# Build the self-contained Apple Silicon distribution from pinned inputs.
set -euo pipefail
game="${1:?Pass the optimized MeleeUnlocked.app path}"
app="${2:?Pass a new output .app path}"
launcher="${3:?Pass the Mac launcher build ZIP}"
version="$(plutil -extract CFBundleShortVersionString raw "$game/Contents/Info.plist")"
revision="$(cat "$(dirname "$0")/launcher/MAC_REVISION")"
expected="${4:?Pass the SHA-256 of the freshly packaged launcher}"
channel="mac-high-refresh-v$version.$revision"
if [[ -n "${5:-}" ]]; then
  [[ "$5" =~ ^[1-9][0-9]*$ ]] || { echo "Expected a positive experimental release number." >&2; exit 1; }
  channel="$channel-experimental.$5"
fi
test "$(shasum -a 256 "$launcher" | cut -d' ' -f1)" = "$expected" || { echo "Unexpected launcher ZIP" >&2; exit 1; }
test ! -e "$app" || { echo "Choose a new output path." >&2; exit 1; }
test -x "$game/Contents/MacOS/MeleeUnlocked"
grep -aq 'High refresh: main thread rendering' "$game/Contents/MacOS/MeleeUnlocked" || { echo 'Expected a high-refresh game build.' >&2; exit 1; }
c="$app/Contents"
mkdir -p "$c/MacOS" "$c/Resources"
cp "$launcher" "$c/Resources/Launcher.zip"
export CLANG_MODULE_CACHE_PATH="$(mktemp -d)"
swiftc -target arm64-apple-macos15.0 "$(dirname "$0")/HighRefreshLauncher.swift" -o "$c/MacOS/HighRefresh"
plutil -create xml1 "$c/Info.plist"
plutil -insert CFBundleIdentifier -string local.meleeunlocked.highrefresh "$c/Info.plist"
plutil -insert CFBundleName -string "Melee Unlocked High FPS" "$c/Info.plist"
plutil -insert CFBundleExecutable -string HighRefresh "$c/Info.plist"
plutil -insert CFBundlePackageType -string APPL "$c/Info.plist"
plutil -insert CFBundleShortVersionString -string "$version" "$c/Info.plist"
plutil -insert CFBundleVersion -string "$revision" "$c/Info.plist"
plutil -insert LSMinimumSystemVersion -string 15.0 "$c/Info.plist"
nested="$c/Resources/MeleeUnlocked.app"
ditto "$game" "$nested"
plutil -replace CFBundleIdentifier -string local.meleeunlocked.highrefresh.game "$nested/Contents/Info.plist"
codesign --force --sign - "$nested/Contents/Frameworks/libSDL2-2.0.0.dylib"
mv "$nested/Contents/Resources/build-manifest.json" "$c/Resources/build-manifest.json"
if [[ -n "${5:-}" ]]; then
  printf '%s\n' "$channel" 'Metal is the default. To switch, open Settings > Video > Graphics backend and restart.' > "$nested/Contents/Resources/EXPERIMENTAL.txt"
  printf '%s\n' 'Open Melee Unlocked High FPS.app to play. This experimental build is ad hoc signed.' > "$nested/Contents/Resources/README.txt"
fi
codesign --force --sign - "$nested"
digest=$(shasum -a 256 "$nested/Contents/MacOS/MeleeUnlocked" | cut -d' ' -f1)
plutil -replace channel -string "$channel" "$c/Resources/build-manifest.json"
plutil -replace host_sha256 -string "$digest" "$c/Resources/build-manifest.json"
plutil -convert json "$c/Resources/build-manifest.json"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
