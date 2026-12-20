# Mac 1.1 launcher control review

The three Mac layouts are Mac, Brawl Online in SwiftUI, and the Qt Windows style. Tests ran on one Apple silicon Mac. Intel results use Rosetta. The fixtures used throwaway profiles and never displayed a window.

## Where to find the controls

This index follows the Windows actions through the Mac source. The next section identifies which paths were exercised.

| Task | Mac and Brawl Online | Qt Windows style |
|---|---|---|
| Set up the game | Game includes the disc picker, game choice, Slippi and YouGame controls, replay saving, and mods folder. Play prompts for a valid disc if needed. | The Game page exposes the same choices. Play on both Game and the lobby can reach the disc picker. |
| Change the launcher | Look switches styles, color, chat docking, timestamps and language. Select the sidebar picture to change it. | The Look menu returns to either native style. It also has the chat preferences and color choices. The status bar opens the language menu. |
| Configure settings | Open Settings or press Command-K to search. Friends, match history and leaderboard read the local lobby snapshot. Classic settings opens the game panel. | The settings tool embeds the same native panel. |
| Play with others | Play offers three queues, a roster with friends and Elo, and a room list. Create room asks for privacy and rules. Join accepts a room name, code or link. Copy code is available for the current room. | The same actions are on Play. Copy code is in Look when a room code is available. |
| Watch a match | Spectate has All, Ranked, Unranked, 2v2 and Tournament sets. Search by name or player code. The results are ordered by viewers. | The category and search controls are above the featured match. The roster search is independent. |
| Use beta chat | Drag the divider above chat. Choose a channel or open a conversation window. The public message menu includes replies, reactions, copying and translation. | Drag the divider between rooms and chat. Qt embeds the native chat panel and its invite banner. |
| Review replays and mods | Replays has search, sort, folders, queue and watch controls. Mods has local installs, catalog actions, skins and folder access. | The corresponding pages use painted controls and a pager. |
| Update or get help | Build includes the update preference, manual update and release notes. Help includes reports and project links. | Build and the version menu offer the update preference. Sidebar tools open reports and help. |

### Update behavior

The launcher checks for stable updates on startup. Turning off **Update automatically** leaves the manual check and a prompt for each new launch. Choosing **Not now** skips the download for that session. The launcher has no background updater when closed.

An automatic update waits for active games to close. After downloading and verifying the candidate, the launcher exits. A helper waits for its process to end, repeats the trust, version and active-game checks, then swaps the app and relaunches it. Both the installed and replacement bundles must pass the same Developer ID requirement. An unsigned build cannot establish that trust.

## Measured

| Surface | Exercise | Result | Evidence |
|---|---|---|---|
| Settings | Change and reload each supported value, including out-of-range inputs. Check search, presets, unknown settings and the game-running guard. | Both architectures passed 1,573 distinct assertions per run across 94 unique keys and 102 displayed rows. The assertions also cover roster, first-run and room state. | `arm-final-ui.log`, `intel-final-ui.log` |
| Shared Swift settings controls | Send native switch and slider actions. For pickers that populate only when opened, change the production selection binding with the menu closed. | 88 native actions and 14 picker bindings passed per architecture. | Same logs, rows marked `PRESS` and `BIND` |
| Settings inside Qt | Attach the same Swift view Qt requests. Toggle Unlock all off and on and check the stored result. | Both actions passed per architecture. The footer no longer overlaps the scrollable settings. | `arm-final-ui-embedded/embedded-settings.png`, `intel-final-ui-embedded/embedded-settings.png` |
| Native layouts | Check minimum-size layouts in nine languages. Toggle Update automatically and Save my replays in both layouts. Change Unlock all in the shared settings panel. | 81 detached views and ten target/action changes passed per architecture, including restoration of the original values. | `arm-final-ui-localized/`, `intel-final-ui-localized/` and the two final UI logs |
| Text and roster | Inspect selected 1040×620 captures after adjusting text widths. | The German queue label and Russian Play buttons fit. The signed-in fixture shows Kirbo once, the full player name with the self marker, rank and an Elo switch. | `arm-final-ui-localized/de-light-small-brawl-beta.png`, `arm-final-ui-localized/ru-light-small-mac-play.png` |
| Language and size matrix | Render both native layouts, settings and all 12 settings pages. Cover nine languages, light and dark system preferences, 1040×620 and 2560×1440 windows. | 1,044 detached root-size checks passed on ARM before the final room and text fixes. Brawl keeps its dark appearance. The large size is a test point. SwiftUI imposes no maximum. | `ax-matrix-1.log` |
| Qt Game and Build | Send press and release events at painted hit regions with a command recorder as the only receiver. Include a missing disc, a running game, both game builds, automatic updates on and off, and disabled updates. | 5,040 recorded button commands per architecture. Account controls were excluded from dispatch. | `qt-arm-routes.log`, `qt-intel-routes.log` |
| Qt lobby and settings | Check Join and Watch regions, unsupported rooms, the beta panel, saved room rules and nine languages. Exercise 948×420, 1264×711 and 8000×5000 lobby geometry. Cap the drawing surface at 1400×800. | The combined Qt fixture passed 648 layouts, 6,732 hit regions and 16,919 assertions per architecture, including the Game and Build checks. | Same Qt logs |
| Room routing | Compare synthetic listings with the selected room, including changed, duplicated, full, unsupported, in-game and launcher-held rooms. | 408 selector cases passed as part of each Qt run. A full in-game room still permits Watch. The selector refuses a changed action. | [Room selector](launcher/room_action.h) and [test cases](tests/release/qt_controls.cpp) |
| Update behavior | Use a loopback release feed, mocked trust and process checks, and a disposable app. Exercise opt-in, opt-out, prompt deferral and rejected packages. | 20 scenarios passed per architecture in the earlier updater pass. | `arm-final-updater.log`, `intel-final-updater.log` |

Counts describe the checks within each fixture. Running the same scenario on a second CPU architecture verifies compatibility and does not create a new scenario.

## Inspected in source

The [inventory script](launch_inventory.py) maps all 126 named Windows launcher commands, including timers and Windows-only event handling. It also indexes menus, fields, pickers, custom-painted buttons and event handlers. The `inventory-final/` comparison lists 326 sites in Windows, 351 in Mac, 353 in Brawl Online and 437 in Qt. A single action can have several declaration sites. Shared Swift controls appear under each layout that uses them.

| File | What it establishes |
|---|---|
| `control-map.csv` | Windows command, file and line for each matching Mac layout, and differences. A missing counterpart is marked in the final column. |
| `controls.csv` | Declarations and event sites by source and style. Only rows tied to a detached settings test carry runtime evidence. |
| `settings.csv` | All 102 supported rows agree on label, section, default, minimum, maximum, step and choices. The two Windows pointer rows are excluded. |

Six [wiring tests](tests/release/test_ui.py) passed in `ui-regressions-final.log`. They cover both native presenters, hidden screenshot routing, first-run room confirmation, stable room selection and the Qt update and settings paths. The checks confirm that Qt skips the Linux desktop-file offer on macOS. The complete Swift launcher entry point type-checked for both architectures in `whole-swift-ui.log`. The release notes credit [towenaar.space](https://github.com/towenaarspace) for [PR #170](https://github.com/Hero88go/melee-unlocked/pull/170).

## Differences and open checks

- Mac does not ship the Windows-only legacy build panel, its cache and log tools, or the Windows Wii setup executable. The updater refuses older releases. The two Windows pointer controls have no Mac counterpart.
- Mac uses the system emoji picker and supports typed game emotes. The native list and sheets replace the Windows replay pager. The native L-cancel picker lists the training-mode choices Windows skips in its quick controls.
- Spectate lacks the Windows category filter. Public chat lacks the Windows translation action. Qt has fixed room and chat columns and supports party invites through chat cards without a separate decline banner.
- Live clicks involving a service, account, game, report, install, external link, system picker or clipboard remain unverified here. The room checks do not establish that a real party connected. The Qt recorder checks dispatch without executing the recorded command.
- Detached layouts verify root bounds and selected captures. They cannot establish full visible-window behavior, keyboard focus, user consent prompts, all translated labels or a physical Intel Mac. Some labels still use English when a language pack lacks that phrase. The packaged build needs its own checks.

## Reproduce

Evidence paths above are relative to `build-mac-logs/v3/native-1.1.0-101210/`. Run from the project root with the two launcher object trees and the app resources built. Set `MELEE_MAC_DEPS` to the local dependency directory if it lives elsewhere. Use a fresh output path for each detached run.

```bash
set -euo pipefail
out=$(mktemp -d)
for cpu in arm64 x86_64
do
  probe=$(bash port/mac/tests/release/build_probe.sh "$cpu")
  nice -n 15 python3 -B port/mac/tests/release/run_controls.py "$probe"
  for mode in embedded localized widgets
  do
    nice -n 15 python3 -B port/mac/tests/release/run_controls.py "$probe" --layout "$out/$cpu-$mode" "$mode" | tee "$out/$cpu-$mode.log"
  done
  bash port/mac/tests/release/run_qt_controls.sh "$cpu"
done
nice -n 15 python3 -B port/mac/tests/release/test_ui.py -v
nice -n 15 python3 -B port/mac/launch_inventory.py --out "$out/inventory" --widgets "$out/arm64-widgets.log"
```

Use `localized` for minimum-size native captures in each language or `all` for the full matrix. The Qt checks explicitly select the offscreen platform before constructing any widgets.
