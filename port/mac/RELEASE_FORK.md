# This fork's Mac releases

`.github/workflows/mac-launcher.yml` runs `port/mac/launcher/ci-release.sh` every 3 hours (and by hand, with an
optional dry run). It merges the newest official release into `main`, builds the Apple Silicon `MeleeUnlocked.app`
(Metal, MoltenVK, CoreAudio, High FPS) with `port/mac/fork_release.py build`, runs the offline Mac tests and publishes
a `mac-v<version>` release (marked Latest) with `MeleeUnlocked-macos-arm64-<version>.zip`. The app's updater
(`port/runtime/host/updater_mac.inl`) installs those releases. A Mac-only fix: bump `port/mac/launcher/MAC_REVISION`
and push; the next run publishes `<version>.<revision>`.

## The private inputs kit

The build needs files that are not in the repo: the arm64 Linux cross compiler (GCC 15), a portable SDL2, MoltenVK,
glslangValidator, spirv-cross and xdelta3, the pinned game source archive, the Stage Builder and Pro AI content, and
two headers generated from a Melee disc (`guest_symbols.h`, `hle_decls.h`). Those headers must stay private, so the
kit lives as a release asset in a **private** repo and the workflow reads it with a read-only token.

Settings on this repo:

| Kind | Name | Value |
| --- | --- | --- |
| Secret | `MAC_INPUT_TOKEN` | Fine-grained token, only the private inputs repo, **Contents: Read-only** |
| Variable | `MAC_INPUT_REPO` | `owner/name` of the private inputs repo |
| Variable | `MAC_INPUT_TAG` | The release tag that holds `mac-build-inputs-arm64.tar.gz` |
| Variable | `MAC_INPUT_SHA256` | The kit's SHA-256 (printed by `pack`) |

Without the secret, runs print a warning and stop.

## Making a new kit

Only when an input changes (a new compiler, SDL, MoltenVK, tools or content). Put real copies (no links) in a folder
laid out as `build-mac-deps`:

```
gcc/aarch64-unknown-linux-gnu/   sdl2/include/SDL2/   sdl2/lib/libSDL2-2.0.0.dylib   moltenvk/{libMoltenVK.dylib,LICENSE}
tools/bin/{glslangValidator,spirv-cross,xdelta3}   dl/melee-039c4bf4-flat.tar
```

The SDL2 must have the install name `@rpath/libSDL2-2.0.0.dylib` (a Homebrew SDL is refused by `build`). The source
archive is `git -C sourceport/extern/melee archive --format=tar -o <path> <pinned commit>`. With
`build-mac-full/gen/port-generated` and `build-mac-content` (`prepare_content.py`) in the checkout:

```
MELEE_MAC_DEPS=<that folder> python3 port/mac/fork_release.py pack <output folder>
```

Upload the kit to a new release in the private repo, then set `MAC_INPUT_TAG` and `MAC_INPUT_SHA256` to match.
