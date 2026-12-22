## Install

Windows: download `MeleeUnlocked-1.1.4-win64.zip`, close the game and launcher, and extract it over your existing Melee Unlocked folder. Your settings, saves, mods, and replays stay in place. Use your own Melee NTSC 1.02 ISO.

Linux: download `MeleeUnlocked-1.1.4-linux-x86_64.tar.gz`, extract it, and run `./MeleeUnlocked`.

## Fixes

- **Online, smoother at high ping:** with Predict ahead (the default in-between frames), the picture used to freeze for a frame on every rollback, which at higher ping read as constant stutter. It now keeps moving through a rollback, with the stage and every fighter staying together, and a fighter the rollback corrected slides into place instead of jumping.
- **Online, fewer rollbacks:** small stick movements the game ignores (inside the stick's dead zone, or wobble at the edge of the stick) no longer make the other player's game roll back. This works when both players are on 1.1.4.
- **Rooms, Start works again after a game:** when the host closed the game, the party stayed on "starting" until everyone left it. Now the host can press Start again as often as they like, with the same room settings, and a public room stays public.
- **Rooms, no more dead rooms:** pressing Start right after closing the game could send the party into the room that had just closed.
- **Public room list:** if YouGame missed one request, the launcher kept an old list for 5 minutes, so new rooms were missing. It now asks again after 30 seconds.
- **"In a match":** players who only had the launcher open were shown as in a match. It now shows only for players who are playing.
- **Linux, rooms:** Start opens the party's room, including rooms hosted on Windows, and joining a room with a password works.
- **Public rooms:** a room shows all of its seats (an 8-seat room drew only 6), and an FFA room no longer shows "vs".
- **Chat:** an @mention of a name with a space in it (like "@Toasted Bun") is highlighted as one name.
