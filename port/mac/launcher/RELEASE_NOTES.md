<!-- Template for port/mac/launcher/ci-release.sh: {VERSION}, {BASE}, {COMMIT}, {SHA256}. -->
[Download Melee Unlocked {VERSION} for Apple Silicon](https://github.com/towenaarspace/melee-unlocked-macos-native/releases/download/mac-v{VERSION}/MeleeUnlocked-macos-arm64-{VERSION}.zip)

**Based on the official [Melee Unlocked {BASE}](https://github.com/hero88go/melee-unlocked/releases/tag/v{BASE}) release.** A version with a fourth number (for example 1.1.1.2) is a Mac-only fix build on top of that release.

The official Melee Unlocked Mac app (one `MeleeUnlocked.app` with the native Swift launcher and the game running natively on Apple Silicon), plus this fork's additions:

- **Metal** renderer (the default) and **Vulkan** through MoltenVK, picked in **Settings → Video → Graphics backend**
- **High FPS**: unlocked frame rate with main-thread rendering for high-refresh displays, switched in **Settings → Video → High FPS** (on by default)
- **CoreAudio** sound output
- **Animelee** and **Diet Melee** looks on the **Mods** page (Get, Import, Use)

### Requirements

- Apple Silicon Mac, macOS 15 or later
- Your own uncompressed NTSC 1.02 ISO

### Setup

1. Unzip and move **MeleeUnlocked.app** to Applications. It isn't notarized, so macOS blocks the first open: go to **System Settings → Privacy & Security**, click **Open Anyway**, and confirm.
2. Choose your ISO on the **Game** page.
3. Click **Sign in** (bottom left) to link YouGame.
4. Press **Play**, or join a queue or room.

**Coming from the old separate launcher ("Melee Unlocked Launcher.app") or Melee Unlocked High FPS?** This one app replaces both, and they can't update themselves to it, so download it once by hand. You can delete the old apps afterwards. This app keeps its data in `~/Library/Application Support/Melee Unlocked`; the old apps used `~/Library/Application Support/MeleeUnlocked`. To keep your memory card, copy `MeleeUnlocked/GC/CardA` to `Melee Unlocked/User/GC/CardA` before the first start.

### Updates

The app updates itself from these releases. A new release is built here a few hours after each official Melee Unlocked release. Official releases are not offered, because they would replace this fork's additions.

### Known limitations

- **Unsigned:** the app is ad hoc signed and not notarized by Apple.
- **Apple Silicon only:** there is no Intel build.

### Source

Branch [`main`](https://github.com/towenaarspace/melee-unlocked-macos-native/tree/main) (`{COMMIT}`). Built by `port/mac/launcher/ci-release.sh` with `port/mac/fork_release.py` (arm64 game library, Swift launcher and game host from `port/mac/build_full.py`). The project's LICENSE and NOTICE and the third-party licenses are in `Contents/Resources`.

**ZIP SHA-256**  
`{SHA256}`
