## Install

Windows: download `MeleeUnlocked-1.1.5-win64.zip`, close the game and launcher, and extract it over your existing Melee Unlocked folder. Your settings, saves, mods, and replays stay in place. Use your own Melee NTSC 1.02 ISO.

Linux: download `MeleeUnlocked-1.1.5-linux-x86_64.tar.gz`, extract it, and run `./MeleeUnlocked`.

## New

- **Send logs button:** Settings now has a clear Send logs button right where the panel opens, in every settings style.
- **Public rooms:** the launcher checks whether YouGame is really showing your room in the list, and tells you when it isn't. Friends can still join with the room's code.

## Fixes

- **Public rooms:** when you made another public room, the game could reuse an old room of yours instead of opening a new one. Every public room is now a new one. Friends can still type your player code to join it once it shows in the list.
- **Friends rooms:** a room set to Friends became invite only when you pressed Start. It now stays open to your friends.
- **Lossless lag test:** your offline input delay is turned off for the test, so the result is no longer 2 frames too high when you play with a delay.
- **Older processors (no AVX2):** starting the game from RecompLauncher, Steam or a shortcut closed it after a second. It now uses the build for older processors, or opens the launcher to download it.
- **Mods:** a mod disc you deleted no longer stops the game from starting. The game starts without it.
- **Send logs:** a crash from an older version is no longer sent with a new report.
