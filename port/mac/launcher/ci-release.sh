#!/bin/bash
# Keeps this fork's Apple Silicon MeleeUnlocked.app releases in step with the official ones
# (.github/workflows/mac-launcher.yml runs it on a macOS runner, on main). It merges the newest official release tag
# into this branch (the Mac revision starts again at 0), and when no mac-v<version> release exists for the result,
# restores the private build inputs, builds the app with port/mac/fork_release.py, runs the offline Mac tests,
# pushes the branch and publishes the release with its zip. The app's updater (port/runtime/host/updater_mac.inl)
# installs it from there. A merge conflict opens an issue and stops. DRY_RUN=1 builds without pushing or publishing.
# Needs GH_TOKEN, a full clone, and the kit: MAC_INPUT_TOKEN (read-only), MAC_INPUT_REPO, MAC_INPUT_TAG,
# MAC_INPUT_SHA256 (see port/mac/RELEASE_FORK.md).
set -euo pipefail
cd "$(dirname "$0")/../../.."
# "Melee Unlocked 1.1.1 for Apple Silicon", or for a Mac-only fix build
# "Melee Unlocked 1.1.1.3 for Apple Silicon (Mac build 3 of Melee Unlocked 1.1.1)".
release_title() {
  if [ "$1" = "$2" ]; then echo "Melee Unlocked $1 for Apple Silicon"
  else echo "Melee Unlocked $1 for Apple Silicon (Mac build ${1##*.} of Melee Unlocked $2)"; fi
}
FORK="${FORK:-towenaarspace/melee-unlocked-macos-native}"
UPSTREAM="${UPSTREAM:-hero88go/melee-unlocked}"
BRANCH="${BRANCH:-main}"
DRY_RUN="${DRY_RUN:-0}"
git config user.name "github-actions[bot]"
git config user.email "41898283+github-actions[bot]@users.noreply.github.com"

latest="$(gh api "repos/$UPSTREAM/releases/latest" --jq .tag_name)"
echo "Official release: $latest"
git fetch --no-tags "https://github.com/$UPSTREAM.git" "refs/tags/$latest"
merged=0
if ! git merge-base --is-ancestor FETCH_HEAD HEAD; then
  if ! git merge --no-edit -m "Merge official release $latest into $BRANCH" FETCH_HEAD; then
    git merge --abort || true
    title="Mac app: merging $latest conflicts"
    if [ "$DRY_RUN" != 1 ] && [ -z "$(gh issue list -R "$FORK" --state open --search "\"$title\" in:title" --json number --jq '.[0].number')" ]; then
      gh issue create -R "$FORK" --title "$title" --body "The scheduled Mac build could not merge the official release \`$latest\` into \`$BRANCH\` without conflicts. Merge it by hand and push \`$BRANCH\`; the next run builds and publishes the release. Run: ${GITHUB_SERVER_URL:-https://github.com}/${GITHUB_REPOSITORY:-$FORK}/actions/runs/${GITHUB_RUN_ID:-}"
    fi
    echo "::error::Merging $latest into $BRANCH conflicts"
    exit 1
  fi
  echo 0 > port/mac/launcher/MAC_REVISION
  git add port/mac/launcher/MAC_REVISION
  git diff --cached --quiet || git commit -m "Mac app: revision 0 for $latest"
  merged=1
fi

base="$(head -1 VERSION)"
zip_name="$(cd port/mac && python3 -B fork_release.py zip-name)"
version="${zip_name#MeleeUnlocked-macos-arm64-}"; version="${version%.zip}"
tag="mac-v$version"
if gh release view "$tag" -R "$FORK" >/dev/null 2>&1 && [ "$DRY_RUN" != 1 ]; then
  echo "$tag is already released; nothing to do"
  exit 0
fi

echo "Building $tag"
command -v ninja >/dev/null || brew install ninja
if [ -z "${MAC_INPUT_TOKEN:-}" ]; then
  # Not set up yet (port/mac/RELEASE_FORK.md): say so without failing every scheduled run.
  echo "::warning::The MAC_INPUT_TOKEN secret is not set, so $tag cannot be built. See port/mac/RELEASE_FORK.md."
  exit 0
fi
[[ "${MAC_INPUT_REPO:-}" =~ ^[a-zA-Z0-9_.-]+/[a-zA-Z0-9_.-]+$ ]] || { echo "::error::Set the MAC_INPUT_REPO variable"; exit 1; }
[[ "${MAC_INPUT_TAG:-}" =~ ^[a-zA-Z0-9][a-zA-Z0-9_.-]*$ ]] || { echo "::error::Set the MAC_INPUT_TAG variable"; exit 1; }
[[ "${MAC_INPUT_SHA256:-}" =~ ^[0-9a-f]{64}$ ]] || { echo "::error::Set the MAC_INPUT_SHA256 variable"; exit 1; }
kit_dir="$(mktemp -d)"
[ "$(GH_TOKEN="$MAC_INPUT_TOKEN" gh api "repos/$MAC_INPUT_REPO" --jq .private)" = true ] || { echo "::error::$MAC_INPUT_REPO must be private"; exit 1; }
GH_TOKEN="$MAC_INPUT_TOKEN" gh release download "$MAC_INPUT_TAG" -R "$MAC_INPUT_REPO" -p mac-build-inputs-arm64.tar.gz -D "$kit_dir"
(cd port/mac && python3 -B fork_release.py restore "$kit_dir/mac-build-inputs-arm64.tar.gz" --sha256 "$MAC_INPUT_SHA256")
rm -rf "$kit_dir"
(cd port/mac && nice -n 15 python3 -B fork_release.py build)
zip="build-mac-full-arm64/$zip_name"
[ "$(plutil -extract CFBundleVersion raw -o - build-mac-full-arm64/MeleeUnlocked.app/Contents/Info.plist)" = "$version" ]

# The official offline Mac tests, with no network and a throwaway home folder.
(
  export HOME="$(mktemp -d)"
  mkdir -p "$HOME/bin"; printf '#!/bin/sh\nexit 77\n' > "$HOME/bin/curl"; chmod 700 "$HOME/bin/curl"
  export PATH="$HOME/bin:$PATH" SDL_AUDIODRIVER=dummy SDL_MAC_BACKGROUND_APP=1
  for suite in release pacing packaging handoff; do python3 -B -m unittest discover -s "port/mac/tests/$suite"; done
  python3 -B -m unittest discover -s port/mac -p package_full_test.py
)

sha="$(shasum -a 256 "$zip" | cut -d' ' -f1)"
commit="$(git rev-parse HEAD)"
notes="$(mktemp)"
sed -e '1d' -e "s/{VERSION}/$version/g" -e "s/{BASE}/$base/g" -e "s/{COMMIT}/${commit:0:8}/g" -e "s/{SHA256}/$sha/g" port/mac/launcher/RELEASE_NOTES.md > "$notes"
if [ "$DRY_RUN" = 1 ]; then
  echo "Dry run: built $zip ($sha); not pushed or published"
  exit 0
fi
[ "$merged" = 1 ] && git push origin "HEAD:refs/heads/$BRANCH"
gh release create "$tag" "$zip" -R "$FORK" --target "$commit" --latest \
  --title "$(release_title "$version" "$base")" --notes-file "$notes"
echo "Published $tag"
