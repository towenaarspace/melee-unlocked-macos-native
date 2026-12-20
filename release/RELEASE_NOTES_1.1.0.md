Official Mac support, with a new launcher written in Swift
Melee Unlocked now runs natively on Mac, on both Apple silicon and Intel (macOS 15 or later; Intel Macs need AVX2 and FMA). **[Download for Mac](https://github.com/Hero88go/melee-unlocked/releases/download/v1.1.0/MeleeUnlocked-1.1.0-macos-universal.zip)**
- One new launcher made for the Mac handles your disc, online play, friends, chat, replays, mods and updates.
- Sign in to YouGame with a code in your browser. Offline play needs no account.
- Unlocked frame rates and GameCube adapter support.

## Install

Windows: download `MeleeUnlocked-1.1.0-win64.zip`, close the game and launcher, and extract it over your existing Melee Unlocked folder. Your settings, saves, mods, and replays stay in place. Use your own Melee NTSC 1.02 ISO.

Mac: download `MeleeUnlocked-1.1.0-macos-universal.zip`, unzip it, and move MeleeUnlocked.app to Applications. Open it, choose your own disc with Browse, then press Play.

Linux: download `MeleeUnlocked-1.1.0-linux-x86_64.tar.gz`, extract it, and run `./MeleeUnlocked`.

## New

- **Sets in Friends rooms:** pick Best of 3 or Best of 5 in Lobby Settings. Stage bans and counterpicks work as they do in Ranked. Both players need this update.
- **Faster Friends rooms:** matches start right away, quitting a match returns to the room, and everyone can change fighter and rematch as often as they like.
- **Bring your fighter's face to life** on the versus screen. The stick looks around, A or the triggers open the mouth, B shuts the eyes, X winks, and the C-stick makes faces: smile, surprised, angry, sad. Only you see it.
- **Blast zone map:** a small map of the stage when a player goes off screen. Turn it on in Settings > Gecko Codes > Community codes.
- **Controller test and setup:** step-by-step setup in Settings. Frame1 gets slider sides, rest position, rounding, and light and medium shield.
- **Clock size** in Settings scales the time of day under the FPS.
- **Dolphin texture packs** also load from User/Load/Textures/GALE01 beside the game.

## Fixes

- **Friends rooms:** other players' hands always show, a guest who comes back late joins the match, and a seat someone leaves no longer becomes a CPU.
- **Main Stage HUD** fades when any fighter is behind a damage panel, and the window transparency option no longer fades the HUD.
- **Sheik costumes** from modified discs animate correctly in replays and online.
- **Linux on Steam:** starting with --play keeps you signed in to YouGame.
- **Launcher chat:** the message buttons no longer cover the name and time.

Thanks to towenaar.space for their Apple Silicon work, and to the players who sent reports.
