# Releasing Melee Unlocked from Windows

For 1.1.0, plan a **GitHub draft first**. This lets you review all three downloads together before the public announcement. Routine releases can use a hosted Mac while your own Mac is off. The hosted job still needs the one-time setup below. [Launch status](STATUS.md) lists what has actually run.

## Review on Windows

1. Open [PR #176](https://github.com/Hero88go/melee-unlocked/pull/176). Review the checks, the Mac workflow, the launcher update behavior and the [1.1.0 release notes](../../release/RELEASE_NOTES_1.1.0.md).
2. For local review, open PowerShell in a clean checkout with GitHub CLI available. These commands fetch the PR without merging or publishing.

   ```powershell
   git fetch origin main
   gh pr checkout 176 --detach
   git diff --stat origin/main...HEAD
   git -c core.whitespace=cr-at-eol diff --check origin/main...HEAD -- .github/ port/ release/ README.md VERSION
   ```

3. Resolve the open gates in [launch status](STATUS.md) before shipping. Once the changes are approved, merge through GitHub. Use the reviewed commit on main for the hosted workflow. Keep private build inputs, disc images, user profiles and signing files out of the checkout.

## Automatic launcher checks

On pull requests and pushes to main, **Mac launcher checks** builds the Swift launcher for both processors on a GitHub-hosted Mac. It downloads SDL from its pinned upstream release, verifies the archive digest, links both slices, and runs isolated sign-in and regression checks. This job has read-only repository access and uses no signing secrets, game disc or private kit. It does not upload an app. To reproduce it in a clean checkout on Apple silicon with Xcode, CMake, Ninja and Python 3 installed, run `nice -n 15 bash port/mac/check_launcher.sh`.

## Configure the GitHub environment from Windows

In a checkout of this PR with Python 3 and GitHub CLI authenticated as the repository administrator, run the following once.

```powershell
py -3 port/mac/setup_release.py --create
```

This creates a missing `mac-release` environment with the repository owner as a required reviewer and selects the main branch and v* tags. It leaves an existing environment untouched. An initial failure listing missing names is expected before the private inputs and secrets below are configured. Run `py -3 port/mac/setup_release.py` for a read-only recheck. Both modes check names only and never upload signing materials. Use the protected environment settings to supply values. Review the exact commit before approving a release job.

Cloud Managed Developer ID permission in App Store Connect can enable Xcode distribution. The hosted job uses a separately provisioned Developer ID Application certificate and private key in a password-protected PKCS#12 file, plus notarization API credentials. Granting cloud access alone does not populate GitHub secrets. An unsigned review archive cannot be published as the Mac download.

## One-time setup before a public release

1. Confirm that the team can use **Developer ID Application** for direct Mac distribution and has authorized notarization. An Apple Distribution identity for the store cannot sign this download. If this access is unavailable, keep the Mac release private. See [Apple's Developer ID requirements](https://developer.apple.com/help/account/certificates/create-developer-id-certificates/).
2. The repository needs Actions enabled and a protected `mac-release` environment. Limit access to reviewed main and game release tags, and require release approval as appropriate. The job uses a hosted Apple silicon runner. It needs permission to attach the ZIP to the selected release.
3. A maintainer with appropriate access must separately provision the private build inputs. For the Swift-only release, regenerate the kit with the current `port/mac/release_inputs.py --pack` and update the pinned digest. Older kits include dependencies that are no longer accepted. The kit is named `mac-build-inputs.tar.gz` and belongs on a dedicated private release. The runner reads `MAC_INPUT_REPO` (owner/repository), `MAC_INPUT_TAG`, `MAC_INPUT_SHA256` (64 lowercase hex digits), and a read-only `MAC_INPUT_TOKEN` secret. Verify the digest against the local kit first. Do not attach this kit to the public game release.
4. The signing job requires a separately authorized signing and notarization setup. Its protected environment inputs are named in [the workflow](../../.github/workflows/mac-release.yml). Keep all private keys out of chat, Git, bundles, shared drives and release assets. An unsigned local archive cannot pass the install checks.
5. Rebuild the private inputs when the pinned source revision, toolchains, generated headers or bundled dependencies change. Game source and launcher changes are built from the release commit. Test new hardware or graphics features on a Mac before shipping them.

## Windows agent handoff for 1.1.0 and later versions

After setup, the personal Mac can stay off for routine builds. Use the same version for all platforms. For a new release, commit the version in `VERSION` and add `release/RELEASE_NOTES_X.Y.Z.md`. Update the direct download link to `https://github.com/Hero88go/melee-unlocked/releases/download/vX.Y.Z/MeleeUnlocked-X.Y.Z-macos-universal.zip`. The link works only after the matching release and asset are public.

Use Git, Python 3 and an authenticated GitHub CLI on Windows with access to releases and Actions. Stop if a package is missing, a check fails or the draft targets a different commit. Never substitute a local review ZIP. Merging this PR alone does not build or publish a Mac download.

1. Check out the merged `main` and confirm it matches GitHub. Use your usual Windows and Linux builds for the same revision. The version in `VERSION`, the heading in [the notes](../../release/RELEASE_NOTES_1.1.0.md), the asset filenames and `v1.1.0` must agree. Keep any optional Windows component downloads on the separate `parts-1.1.0` release.
2. In PowerShell, validate the local packages. This step needs Python 3 and reads local files only.

   ```powershell
   $v = (Get-Content -Raw VERSION).Trim()
   $packages = @(
     '--windows', "release/MeleeUnlocked-$v-win64.zip",
     '--linux', "release/MeleeUnlocked-$v-linux-x86_64.tar.gz"
   )
   py -3 port/mac/stage_release.py @packages
   ```

3. Only once you intend to upload the Windows and Linux assets, use the GitHub CLI from the clean main checkout to create a draft pinned to that commit and request its Mac build.

   ```powershell
   py -3 port/mac/stage_release.py @packages --stage
   ```

4. In Actions, open **Mac release** for `v1.1.0`. Watch the two game builds, the launcher and host builds, archive checks, Developer ID verification, notarization, stapling and Gatekeeper assessment. A failure leaves the release unpublished. After a setup correction, repeat step 3 against the same draft. The job refuses to overwrite assets.
5. Verify the draft from Windows. This step only reads GitHub and the two local packages.

   ```powershell
   py -3 port/mac/stage_release.py @packages --review
   ```

6. Compare the printed Mac SHA-256 with the successful job summary. Check that the draft has the reviewed notes and `MeleeUnlocked-1.1.0-macos-universal.zip`. For the first release, test that exact download on a clean Mac, including first open, upgrade, private play and quit. Verify that a new profile can browse to an ISO and play without a YouGame account or desktop app. Repeat with the extension enabled and complete a private match between approved test accounts. Repeat on Mac for changes to packaging, permissions, rendering or platform features. Check [remaining launch tests](LAUNCH_TESTS.md). Publish manually only after those checks pass. Publishing can trigger the announcement workflow.

## Future releases

Update the version, notes and file paths together. Repeat the draft steps to have every download present at launch. A stable game release published through GitHub also triggers the Mac workflow when the Mac ZIP is missing. That route can leave a gap after the announcement, and an immutable release requires the draft route. Publishing with another workflow's default token may suppress the release event. In that case use the draft workflow or dispatch **Mac release** from main with the exact game tag.

The launcher checks stable releases at startup or when the player chooses **Check for updates**. **Update automatically** is off initially. With it off, the player can defer the update. With it on, the launcher waits for games to close, verifies the download, quits, replaces the app and reopens it. It installs nothing while the launcher is closed. Replacing the app leaves saves, settings and replays in the user's data folder.
