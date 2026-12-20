#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
app=$1
stage=$2
version=$3
parent=$4
candidate="$stage/MeleeUnlocked.app"
universal() {
    # lipo is a developer tool. Inspect the two architecture records in the
    # signed universal Mach-O header with the system tools on a stock Mac.
    header=$(od -An -v -tx1 -N48 "$1" | tr -d '[:space:]')
    test "${#header}" = 96
    test "$(printf '%s' "$header" | cut -c1-16)" = cafebabe00000002
    cpus=$(printf '%s' "$header" | cut -c17-24,57-64)
    # CPU_TYPE_X86_64, CPU_TYPE_ARM64 in either order.
    test "$cpus" = 010000070100000c || test "$cpus" = 0100000c01000007
}
verify() {
    team=$(codesign -dv --verbose=4 "$app" 2>&1 | sed -n 's/^TeamIdentifier=//p')
    printf '%s\n' "$team" | grep -Eq '^[A-Z0-9]{10}$' || return 1
    requirement="anchor apple generic and identifier \"co.yougame.meleeunlocked\" and certificate leaf[subject.OU] = \"$team\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists"
    codesign --verify --deep --strict -R="$requirement" "$app"
    codesign --verify --deep --strict -R="$requirement" "$candidate"
    spctl --assess --type execute "$candidate"
    test "$(plutil -extract CFBundleShortVersionString raw "$candidate/Contents/Info.plist")" = "$version"
    # A second launcher may already have installed this version or a newer
    # one. Compare again under the installation lock before replacing it.
    current=$(plutil -extract CFBundleShortVersionString raw "$app/Contents/Info.plist")
    awk -v old="$current" -v new="$version" 'BEGIN {
        if (old !~ /^[0-9]+[.][0-9]+[.][0-9]+$/ || new !~ /^[0-9]+[.][0-9]+[.][0-9]+$/) exit 1
        split(old, a, "[.]")
        split(new, b, "[.]")
        for (i = 1; i <= 3; i++) if (a[i]+0 != b[i]+0) exit (a[i]+0 < b[i]+0 ? 0 : 1)
        exit 1
    }'
    for program in MeleeUnlocked MeleeUnlockedLauncher; do
        universal "$candidate/Contents/MacOS/$program"
    done
}
if [ "$5" = prepare ]; then
    ditto -x -k "$stage/download.zip" "$stage"
    verify
    exit 0
fi
test "$5" = install
for i in $(jot 120); do
    kill -0 "$parent" 2>/dev/null || break
    sleep 1
done
if kill -0 "$parent" 2>/dev/null; then exit 1; fi
lock="$app.update-in-progress"
mkdir "$lock"
trap 'rmdir "$lock"' EXIT
verify
# The game could have started from another launcher while the parent quit.
# pgrep returns 1 only if the search succeeded and there were no matches.
if pgrep -x MeleeUnlocked >/dev/null; then exit 1; else test "$?" = 1; fi
mv "$app" "$stage/previous.app"
if ! mv "$candidate" "$app"; then
    mv "$stage/previous.app" "$app"
    exit 1
fi
if ! open "$app"; then
    mv "$app" "$candidate"
    mv "$stage/previous.app" "$app"
    open "$app"
    exit 1
fi
# Keep the previous signed app available for recovery.
unlink "$stage/download.zip"
