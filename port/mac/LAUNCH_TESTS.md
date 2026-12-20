# Mac 1.1.0 validation

See [PR #176](https://github.com/Hero88go/melee-unlocked/pull/176) for the latest run against main. The following results use isolated profiles and hidden windows. Intel ran through Rosetta. Evidence paths are relative to `build-mac-logs/v3/` on the build Mac.

| Check | Scope and evidence |
| --- | --- |
| ISO and launch | Earlier 1.1 game, both CPUs. Eight passes through the Browse handler, process restart, Play or CLI and extension off or on. Each ran the default game for 180 frames. See `first-run.log`. |
| Sign-in without desktop app | Swift bridge and shared sign-in handler with local HTTP approval, refusal, retry and persisted login. See `appfree-final.log`. No live identity was used. |
| Desktop app protocol | 13 groups per CPU against a local socket fixture. See `pr-channel.log`. |
| Installation | Earlier 1.0.98 to local 1.1, both CPUs. Seven native pages and 1,800 game frames per phase, fresh install, upgrade and reopen. App removal preserved the profile. See `install-arm64.log` and `install-x86_64.log`. The older app failed in a separate Unicode home. The Swift-only development build passed fresh use and relaunch in Unicode homes on both CPU targets. The full Unicode upgrade remains open. |
| Presentation | Swift-only build at 4×, exact game state with visible timing risk. See `swift4x.log` and [status](STATUS.md). |

# Historical verification for 1.0.98

**Public launch is blocked.** Live accounts and distribution signing remain unverified. No production matchmaking, release upload or push took place.

## Test scope

The current archive uses game code at `5d80c7b0` and launcher code at `a0ebccdc`. Testing tools through `c24b9bd5` include the offscreen renderer and recorded peer comparison. Both means Apple silicon and Intel through Rosetta on the same Mac. No physical Intel hardware was used. Paths resolve under `build-mac-logs/` unless they start with `build-mac-full`. The evidence ZIP includes selected logs, summaries, captures and the per-frame hashes.

The unit run covers 286 tests with no skips or missing binaries. The previous failures included stale seat, lobby, input, squad and rank panel fixtures. Build `e0663886` updated the tests and registered the disc input in a disposable directory. Each test received an isolated home. The initial and final reruns both passed.

The million-case suite exhausts the 20-bit space of five ordered join and leave operations over eight identities. The input bits encode the case ID. The seed is `0x98125`. Reproduce one with `python3 -B port/mac/launch_cases.py build-mac-logs/cases.dylib --case 0x98125`. The smaller sanitizer run covers the native portion. The 4,096 lobby scenarios use real loopback sockets and a local stand-in. They test both seat orders, stage, delay, character picks, readiness, host transfer and bilingual messages. Run `bash port/mac/tests/rooms/run.sh --case 40` for one configuration.

The three private games compare recorded inputs and player fields through the last checksum frame that both peers reported. The final in-flight frames are excluded. The distinct count uses the two controllers together, deduplicated across seeds. Frames belong to three games. They do not represent that many matches or people. Scripted recording and the account fixtures are separate checks. We have no live party-to-match evidence.

Timing uses a 33 ms threshold. Fast runs include menus and startup. Paced runs use 60 Hz logic, unlocked presentation and a 61-frame interval starting at each confirmed air dodge. The older build was already clean in those windows. The earlier 4x quit did not repeat. Its original cause is unknown. Video creation passed. A command to decode into a null output failed because this encoder lacks that format. The Mac media reader verified the file independently.

The Qt smoke test uses the development kit's offscreen display, which excludes the embedded native chat panel. The SwiftUI screenshots can omit native controls. Model tests and static control lists leave click behavior, translated layouts and in-game effects open. Historical rows below retain the previous build number. The new rows take precedence for repeated tests.

## Current verification

| Section | Test | Build | CPU | Style | Result | Evidence or blocker |
|---|---|---|---|---|---|---|
| A | Game host rebuild | 5d80c7b0 | Both | Game | Pass | v2/build-arm.log and v2/host-x86_64 |
| A | Both launcher styles and shared core | a0ebccdc | Both | All | Pass | v2/party-build-arm64.log and v2/party-build-x86_64.log |
| A | Local ZIP integrity and deep signature | a0ebccdc | Both | All | Pass, 1,510 entries, all three programs universal, ad hoc | v2/final-archive.log |
| A | Card creation and boot prompts | 5d80c7b0 | arm64 | Game | Pass, decisions 5 and 7 | v2/arm64-card.log |
| A | Host compatibility | c24b9bd5 | arm64 | Game | Pass | v2/arm64-compat.log |
| A | Local bridge, hello and mpCode | c24b9bd5 | arm64 | Game | 3/3 pass | v2/bridge-rerun.log |
| C | Disc, old settings, read-only file and folder, style and update persistence | a0ebccdc | arm64 | Launcher core | Pass | v2/profiles-arm64.log |
| F | Reference comparison from extracted local ZIP | a0ebccdc | arm64 | Game | 7,200 match frames, zero differences | v2/final-zip.log |
| A | Card creation and boot prompts | 5d80c7b0 | x86_64 | Game | Pass, decisions 5 and 7 | v2/x86_64-card.log |
| A | Host compatibility | c24b9bd5 | x86_64 | Game | Pass | v2/x86_64-compat.log |
| A | Local bridge, hello and mpCode | c24b9bd5 | x86_64 | Game | 3/3 pass | v2/bridge-rerun.log |
| C | Disc, old settings, read-only file and folder, style and update persistence | a0ebccdc | x86_64 | Launcher core | Pass | v2/profiles-x86_64.log |
| F | Reference comparison from extracted local ZIP | a0ebccdc | x86_64 | Game | 7,200 match frames, zero differences | v2/final-zip.log |
| A | Repaired unit fixtures and rank panel builds | a0ebccdc | Intel target and native scripts | Unit suite | 286/286 pass on both reruns, zero skips | v2/units.log and v2/units-final.log |
| A | Address repair disabled | 5d80c7b0 | arm64 | Game | 7,200 match frames, zero differences | v2/repair.log |
| A | Input policy, packet ring, adapter and merge checks | c24b9bd5 | Both | Host | 6/6 pass | v2/policies.log |
| A | Seeded fast run at 2x | 8b1b3830 (1.0.70) | arm64 | Game | Parity pass, 1 of 8999 over 33 ms, max 41.54 ms | v2/final-old.log |
| A | Seeded fast run at 2x | 5d80c7b0 | arm64 | Game | Parity pass, 0 of 8999 over 33 ms, max 26.538 ms | v2/final2.log |
| A | Seeded fast run at 3x | 5d80c7b0 | arm64 | Game | Parity pass, 4 of 8999 over 33 ms, max 66.556 ms | v2/final3.log |
| A | Seeded fast run at 4x | 5d80c7b0 | arm64 | Game | Parity pass, 18 of 8999 over 33 ms, max 93.143 ms | v2/final4.log |
| A | Original 4x replay 09 with cold synchronous shaders | 5d80c7b0 | arm64 | Game | Exit 0, playback finished after 7,442 retraces | v2/replay09.log |
| B | Distinct private lobby scenarios, seed 0x98125 | a0ebccdc | Both | Loopback | 4,096 distinct, 128 rooms, 8,192 native plan checks | v2/rooms-party.log |
| C | Short file retaining an otherwise valid disc header | a0ebccdc | arm64 | Launcher core | Reproduced then fixed | v2/profile-before.log and v2/profiles-arm64.log |
| C | Search, invalid values, reload and endpoints | a0ebccdc | x86_64 | SwiftUI | 102 rows and 94 keys passed | v2/settings.log |
| C | Offscreen play | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Offscreen spectate | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Offscreen game | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Offscreen replays | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Offscreen mods | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Offscreen build | c24b9bd5 | arm64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-arm64.log |
| C | Hidden seven-page capture | a0ebccdc | arm64 | mac | 7 files, partial AppKit rendering | v2/native-arm64.log |
| C | Hidden seven-page capture | a0ebccdc | arm64 | brawl | 7 files, partial AppKit rendering | v2/native-arm64.log |
| C | Offscreen play | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Offscreen spectate | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Offscreen game | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Offscreen replays | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Offscreen mods | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Offscreen build | c24b9bd5 | x86_64 | Qt | 1x, 2x and virtual screen rendered | v2/qt-x86_64.log |
| C | Hidden seven-page capture | a0ebccdc | x86_64 | mac | 7 files, partial AppKit rendering | v2/native-x86_64.log |
| C | Hidden seven-page capture | a0ebccdc | x86_64 | brawl | 7 files, partial AppKit rendering | v2/native-x86_64.log |
| D | Local sign-in, restore, list and immediate quit after sign-out | a0ebccdc | Both | Launcher core | Both simulated approvals revoked | v2/rooms-party.log |
| D | Idle party disconnect before fix | 5d80c7b0 | Both | Launcher core | Failed when the guest took over one second to join | v2/mixed-party.log |
| D | Guest joined two seconds late, both idle, exchanged chat, guest left | a0ebccdc | arm64 host | Launcher core | Pass with opposite slice as guest | v2/rooms-party.log |
| D | Guest joined two seconds late, both idle, exchanged chat, guest left | a0ebccdc | x86_64 host | Launcher core | Pass with opposite slice as guest | v2/rooms-party.log |
| E | Shield and dodge stress, 50 ms delay and 8 ms jitter | 5d80c7b0 | arm64 | Local game | 2400 checksums agreed | v2/peer0.log and build-mac-full-arm64/checks/netplay-0/host.log |
| E | Shield and dodge stress, 50 ms delay and 8 ms jitter | 5d80c7b0 | x86_64 | Local game | 2480 checksums agreed | v2/peer1.log and build-mac-full/checks/netplay-1/host.log |
| E | Game seed 0x98125, 45 ms delay and 7 ms jitter | a0ebccdc | Both | ZIP, loopback | 6326 shared frames, 5481 distinct input pairs, no differences | v2/pairs.log |
| E | Game seed 0x98126, 62 ms delay and 12 ms jitter | a0ebccdc | Both | ZIP, loopback | 5525 shared frames, 4825 distinct input pairs, no differences | v2/pairs-reversed.log |
| E | Game seed 0x98127, 0 ms delay and 0 ms jitter | a0ebccdc | Both | ZIP, loopback | 7721 shared frames, 6641 distinct input pairs, no differences | v2/pairs-local.log |
| E | Deduplicated inputs from three peer runs | a0ebccdc | Both | ZIP, loopback | 15,549 distinct pairs in 19,572 shared frames | v2/combined.log and v2/verified-pairs.csv |
| E | Four air dodges at 3x with unlocked rendering | acb2222b | arm64 | Game | 487 presentations during dodge windows, 0 over 33 ms, max 17.51 ms | v2/unlocked-base.log |
| E | Four air dodges at 3x with unlocked rendering | 5d80c7b0 | arm64 | Game | 1088 presentations during dodge windows, 0 over 33 ms, max 10.302 ms | v2/unlocked.log |
| E | Four air dodges at 4x with unlocked rendering | 5d80c7b0 | arm64 | Game | 1013 presentations during dodge windows, 0 over 33 ms, max 8.662 ms | v2/unlocked4.log |
| F | Developer ID Application availability | a0ebccdc | Local Mac | Signing | Blocked, zero valid identities | v2/identities.log |
| F | Reject untrusted update | a0ebccdc | Both | Updater | Rejected ad hoc ZIP as required | v2/final-archive.log |
| F | Missing encoder | 5d80c7b0 | arm64 | Game | Exit 3 without output file | v2/video.log |
| F | Replay export and independent decode | 5d80c7b0 | arm64 | Game | Export exit 0, media reader decoded 477 video frames and 254,880 stereo audio samples | v2/video.log and v2/decode.log |

## Earlier measurements and remaining checks

| Section | Test | Build | CPU | Style | Result | Evidence or blocker |
|---|---|---|---|---|---|---|
| A | Build both game libraries | acb2222b | Both | Game | Pass | build.log |
| A | Compile both hosts and both launchers | acb2222b | Both | All | Pass | apps.log, intel-final.log |
| A | Universal package, ZIP integrity, deep signature | acb2222b | Both | All | Pass, ad hoc only | repack.log, archive.log |
| A | arm64-parity | acb2222b | arm64 | Game | 7200 frames, 0 differences | arm64-parity.log |
| A | repair-off | acb2222b | arm64 | Game | 7200 frames, 0 differences | repair-off.log |
| A | Memory card creation and boot decisions | acb2222b | arm64 | Game | Pass | arm64-card.log |
| F | Parity from the extracted local ZIP | acb2222b | arm64 | Game | Pass, 7200 match frames | zip-check.log |
| A | x86\_64-parity | acb2222b | x86\_64 | Game | 7200 frames, 0 differences | x86\_64-parity.log |
| A | Memory card creation and boot decisions | acb2222b | x86\_64 | Game | Pass | x86\_64-card.log |
| F | Parity from the extracted local ZIP | acb2222b | x86\_64 | Game | Pass, 7200 match frames | zip-check.log |
| A | Cross-slice loopback at 50 ms, peer 0 | acb2222b | arm64 | Game | slippi: checksums agree through frame 1718 (1220 compared, 0 mismatched) | build-mac-full-arm64/checks/netplay-0-previous-1797672024988150000/host.log |
| A | Cross-slice loopback at 50 ms, peer 1 | acb2222b | x86\_64 | Game | slippi: checksums agree through frame 1709 (1220 compared, 0 mismatched) | build-mac-full/checks/netplay-1-previous-1797672024988153000/host.log |
| A | baseline seeded | 8b1b3830 (1.0.70) | arm64 | Game | Pass, 28 over 33 ms, max 78.621 ms | baseline.log |
| A | graphics-2 seeded | acb2222b | arm64 | Game | Pass, 6 over 33 ms, max 55.174 ms | graphics-2.log |
| A | graphics-3 seeded | acb2222b | arm64 | Game | Pass, 31 over 33 ms, max 193.465 ms | graphics-3.log |
| A | graphics-4 seeded | acb2222b | arm64 | Game | Pass, 38 over 33 ms, max 183.72 ms | graphics-4.log |
| A | Legacy scale 4 seed replay 09 | historical | arm64 | Game | System quit at retrace 5053, initiator unknown | Original worktree build-mac-full-arm64/seed-runs/s4/replay-09/host.log |
| B | Seed 0x98125, all five-operation sequences | acb2222b | arm64 | Shared room state | 1,048,576 unique, 0 failures | million.log |
| B | Address and undefined behavior sanitizers on C++ room state | acb2222b | arm64 | Shared room state | 8,192 cases, 0 failures | san.log |
| C | Windows settings comparison | acb2222b | Source | SwiftUI | 102 matching rows, 2 pointer rows excluded | settings.csv |
| C | Settings search, endpoints, reload, invalid file values | acb2222b | x86\_64 | SwiftUI | 102 rows, 94 keys, no failures | settings-final.log |
| C | Static control declaration scan | acb2222b | Source | All | Partial, dynamic controls and click behavior unverified | controls.csv |
| C | Hidden captures at 1180 x 760 | acb2222b | x86\_64 | mac | 7 PNGs, partial rendering | local-79rfhabv/mac |
| C | Hidden captures at 1180 x 760 | acb2222b | x86\_64 | brawl | 7 PNGs, partial rendering | local-79rfhabv/brawl |
| C | All button and menu actions | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Game receives every setting | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Reset and restart | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Min and max sizes, both appearances, all languages | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Style switch retaining sign-in, party, room and drafts | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | No disc interactive first run | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Wrong disc in UI | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Read-only folder in UI | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Older profile migration in UI | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Drag chat windows and rail tabs | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | Get mod end to end | a0ebccdc | Pending | mac | Not run | Interactive checks pending |
| C | All button and menu actions | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Game receives every setting | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Reset and restart | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Min and max sizes, both appearances, all languages | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Style switch retaining sign-in, party, room and drafts | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | No disc interactive first run | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Wrong disc in UI | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Read-only folder in UI | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Older profile migration in UI | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Drag chat windows and rail tabs | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | Get mod end to end | a0ebccdc | Pending | brawl | Not run | Interactive checks pending |
| C | All button and menu actions | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Game receives every setting | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Reset and restart | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Min and max sizes, both appearances, all languages | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Style switch retaining sign-in, party, room and drafts | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | No disc interactive first run | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Wrong disc in UI | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Read-only folder in UI | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Older profile migration in UI | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Drag chat windows and rail tabs | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | Get mod end to end | a0ebccdc | Pending | Qt | Not run | Interactive checks pending |
| C | No network and no disc, isolated settings harness | acb2222b | x86\_64 | SwiftUI | Settings checks passed only | settings-final.log |
| D | Local fixture sign-in, friend presence, rooms and game view | acb2222b | x86\_64 | Shared core | Pass, fixture only | local-v5khs3uf/login.log |
| D | Restore fixture profile then sign out | acb2222b | x86\_64 | Shared core | Pass, fixture only | local-v5khs3uf/restart.log |
| D | Two local profiles, join, bidirectional party chat, leave | acb2222b | x86\_64 | Shared core | Pass, loopback only | local-v5khs3uf/leader.log and guest.log |
| D | Real sign-in and sign-out | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Restart and session expiry | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Extension on and off | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Friends list and online state | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Add and remove friend | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Invite, accept and decline | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Party creation and join | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Leave, kick and transfer leader | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Party chat and leader quit | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Public lobby | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Private room code and capacity | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Ready, start and return | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | In-game seats and identity | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Match, rematch and select | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Quit and crash recovery | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Doubles | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Squad Strike | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Other online modes | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Mac against Windows | a0ebccdc | Pending | All | Not run | No live accounts or second computer used |
| D | Ranked and stranger matchmaking | a0ebccdc | Pending | All | Not run | No approval |
| E | Online rooms and direct codes | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Interactive offline VS | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Training | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Spectate | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Stage Builder | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Skins, looks and texture packs | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Settings menu | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Fullscreen and resize | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Sleep and wake | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Controller disconnect | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | USB adapter | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Keyboard and gamepads | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Audio hot swap | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Long sessions and memory | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Interactive air dodge on the player’s display | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Replay drift against Windows | a0ebccdc | Pending | Game | Not run | Interactive, hardware or cross-platform evidence pending |
| E | Scripted offline match and save creation | acb2222b | Both | Game | Pass | arm64-parity.log and x86\_64-card.log |
| F | Developer ID and notarization | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Signed update and restart | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Clean-user first launch, quit and relaunch | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Upgrade over old install | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Crash prompt | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Report a problem in UI | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Uninstall | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Physical Intel Mac | a0ebccdc | Pending | All | Not run | Distribution or interactive test pending |
| F | Reject ad hoc update | acb2222b | Both | Updater | Pass | archive.log |
| F | Crash ZIP filtering and Mac stderr | acb2222b | arm64 | Shared core | Pass | crash.log |
| F | Relay privacy suite | acb2222b | arm64 | Local relay | 29 pass, 1 skip, undeployed | relay |
| F | Packaging provenance checks | acb2222b | arm64 | Packaging | 2 pass | package-tests |
| F | Missing FFmpeg | acb2222b | arm64 | Game | Exit 3 with installation instructions, no MP4 | build-mac-full-arm64/checks/mux-False/console.log |
| F | Export short replay | acb2222b | arm64 | Game | 7.97 s, H.264 60 fps, stereo AAC. See decoder result | video-retry.log and decode.log |
| A | Sequential scale 2 retest | 8b1b3830 (1.0.70) | arm64 | Game | 9 over 33 ms, worst 55.486 ms | repeat-old.log |
| A | Sequential scale 2 retest | acb2222b | arm64 | Game | 6 over 33 ms, worst 68.306 ms | repeat-new.log |
| F | Independent video and audio decode | acb2222b | arm64 | Media reader | Pass, 477 frames and 254880 audio samples | decode.log |
| A | Real disc retest with fixture directory supplied | acb2222b | x86\_64 | Unit | Pass, 1 verified | real-disc.log |
| A | Console latency isolated retest | acb2222b | x86\_64 | Unit | Pass | build-mac-full/checks/latency-retest/console.log |

## Final unit run

| Section | Test | Build | CPU | Style | Result | Evidence or blocker |
|---|---|---|---|---|---|---|
| A | port\_yougame\_embed\_view | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_view.log |
| A | port\_embed\_view\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_embed\_view\_wiring.log |
| A | port\_yougame\_embed\_volume | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_volume.log |
| A | port\_yougame\_embed\_fullscreen | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_fullscreen.log |
| A | port\_embed\_fullscreen\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_embed\_fullscreen\_wiring.log |
| A | port\_yougame\_embed\_toplevel | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_toplevel.log |
| A | port\_yougame\_embed\_toplevel\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_toplevel\_wiring.log |
| A | port\_disc\_image\_reader | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_disc\_image\_reader.log |
| A | port\_settings\_log | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_settings\_log.log |
| A | port\_startup\_clock | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_startup\_clock.log |
| A | port\_friends\_retire\_slow | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_retire\_slow.log |
| A | port\_friends\_retire\_sequence | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_retire\_sequence.log |
| A | port\_friends\_retire\_exit | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_retire\_exit.log |
| A | port\_handoff\_state | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_state.log |
| A | port\_handoff\_diff | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_diff.log |
| A | port\_handoff\_agent\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_agent\_hook.log |
| A | port\_handoff\_agent\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_agent\_off.log |
| A | port\_handoff\_delta | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_delta.log |
| A | port\_handoff\_quiescence | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_handoff\_quiescence.log |
| A | port\_friends\_handoff\_join | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_handoff\_join.log |
| A | port\_friends\_link\_evidence | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_link\_evidence.log |
| A | port\_friends\_pause\_guard | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_pause\_guard.log |
| A | port\_friends\_capture\_timing | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_capture\_timing.log |
| A | port\_friends\_transfer\_timing | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_transfer\_timing.log |
| A | port\_friends\_drop\_timing | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_drop\_timing.log |
| A | port\_friends\_timing\_mutants | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_timing\_mutants.log |
| A | port\_friends\_input | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_input.log |
| A | port\_session\_logs | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_session\_logs.log |
| A | port\_net\_diagnostics | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_net\_diagnostics.log |
| A | port\_yg\_enet\_socket | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yg\_enet\_socket.log |
| A | port\_yg\_enet\_posix\_ring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yg\_enet\_posix\_ring.log |
| A | port\_friends\_menu\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_menu\_wiring.log |
| A | port\_mex\_games\_menu | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_mex\_games\_menu.log |
| A | port\_friends\_label | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_label.log |
| A | port\_online\_menu | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_online\_menu.log |
| A | port\_results\_sjis\_labels | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_results\_sjis\_labels.log |
| A | port\_slippi\_title | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_title.log |
| A | port\_css\_state\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_state\_wiring.log |
| A | port\_css\_state | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_state.log |
| A | port\_yougame\_udp | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_udp.log |
| A | port\_yougame\_udp\_enet | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_udp\_enet.log |
| A | port\_yougame\_match\_state | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_match\_state.log |
| A | port\_sb\_stage\_wire | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_sb\_stage\_wire.log |
| A | port\_yougame\_env | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_env.log |
| A | port\_yougame\_start | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_start.log |
| A | port\_sdl\_video\_thread | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_sdl\_video\_thread.log |
| A | port\_yougame\_console\_integration | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_integration.log |
| A | port\_css\_join | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_join.log |
| A | port\_css\_origin | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_origin.log |
| A | port\_yougame\_console\_engine | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_engine.log |
| A | port\_yougame\_console\_pad | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_pad.log |
| A | port\_yougame\_console\_link | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_link.log |
| A | port\_console\_card\_agreement | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_card\_agreement.log |
| A | port\_console\_room\_refusals | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_room\_refusals.log |
| A | port\_yougame\_console\_latency | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_latency.log |
| A | port\_console\_watchdog | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_watchdog.log |
| A | port\_agent\_open\_settings\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_agent\_open\_settings\_wiring.log |
| A | port\_startup\_window\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_startup\_window\_wiring.log |
| A | port\_css\_join\_adoption | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_join\_adoption.log |
| A | port\_linux\_test\_targets | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_linux\_test\_targets.log |
| A | port\_css\_join\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_join\_wiring.log |
| A | port\_css\_origin\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_css\_origin\_wiring.log |
| A | port\_replay\_mods\_folder\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_replay\_mods\_folder\_wiring.log |
| A | port\_sdl\_video\_thread\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_sdl\_video\_thread\_wiring.log |
| A | port\_card\_ring\_zero\_init | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_card\_ring\_zero\_init.log |
| A | port\_stage\_joint\_key | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_stage\_joint\_key.log |
| A | port\_setjmp\_done | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_setjmp\_done.log |
| A | port\_tlut\_obj\_zero\_init | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_tlut\_obj\_zero\_init.log |
| A | port\_yougame\_sound\_mode | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_sound\_mode.log |
| A | port\_gx\_object\_layout\_source | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_gx\_object\_layout\_source.log |
| A | port\_gx\_object\_layout | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_gx\_object\_layout.log |
| A | port\_friends\_order | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_order.log |
| A | port\_slippi\_agent\_lock | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_agent\_lock.log |
| A | port\_friends\_disconnect | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_disconnect.log |
| A | port\_friends4\_css\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends4\_css\_wiring.log |
| A | port\_declared\_lobby\_source | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_declared\_lobby\_source.log |
| A | port\_doubles\_lobby\_select | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_doubles\_lobby\_select.log |
| A | port\_doubles\_partner\_cycle | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_doubles\_partner\_cycle.log |
| A | port\_doubles\_pair\_colour | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_doubles\_pair\_colour.log |
| A | port\_round38\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_round38\_wiring.log |
| A | port\_round38c | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_round38c.log |
| A | port\_round38b | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_round38b.log |
| A | port\_yougame\_console\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_console\_wiring.log |
| A | port\_console\_input\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_input\_wiring.log |
| A | port\_console\_friends\_flow | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_friends\_flow.log |
| A | port\_console\_save\_boot | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_console\_save\_boot.log |
| A | port\_opponent\_display | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_opponent\_display.log |
| A | port\_yougame\_mode\_policy | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_mode\_policy.log |
| A | port\_yougame\_display\_defaults | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_display\_defaults.log |
| A | port\_yougame\_display\_defaults\_agent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_display\_defaults\_agent.log |
| A | port\_yougame\_display\_defaults\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_display\_defaults\_wiring.log |
| A | port\_pipeline\_cache\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_pipeline\_cache\_wiring.log |
| A | port\_slippi\_link | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_link.log |
| A | port\_slippi\_address | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_address.log |
| A | port\_slippi\_fallback | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_fallback.log |
| A | port\_slippi\_link\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_link\_wiring.log |
| A | port\_yougame\_blend | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_blend.log |
| A | port\_yougame\_channel | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_channel.log |
| A | port\_yougame\_channel\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_channel\_wiring.log |
| A | port\_signin\_window\_on\_screen\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_signin\_window\_on\_screen\_wiring.log |
| A | port\_yougame\_search | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_search.log |
| A | port\_yougame\_release\_default | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_release\_default.log |
| A | port\_yougame\_release\_mixed | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_release\_mixed.log |
| A | port\_yougame\_http\_cancel | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_http\_cancel.log |
| A | port\_yougame\_blend\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_blend\_wiring.log |
| A | port\_yougame\_embed\_focus\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_embed\_focus\_wiring.log |
| A | port\_yougame\_0981\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0981\_merge.log |
| A | port\_yougame\_0982\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0982\_merge.log |
| A | port\_yougame\_0983\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0983\_merge.log |
| A | port\_pacing\_diagnostics | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_pacing\_diagnostics.log |
| A | port\_pacing\_diagnostics\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_pacing\_diagnostics\_wiring.log |
| A | port\_yougame\_tourney | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_tourney.log |
| A | port\_yougame\_tourney\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_tourney\_wiring.log |
| A | port\_yougame\_tourney\_scene | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_tourney\_scene.log |
| A | port\_yougame\_relay\_output\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_output\_hook.log |
| A | port\_yougame\_relay\_output\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_output\_off.log |
| A | port\_relay\_output\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_relay\_output\_wiring.log |
| A | port\_yougame\_relay\_output\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_output\_absent.log |
| A | port\_yougame\_relay\_timing | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_timing.log |
| A | port\_yougame\_relay\_rumble | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_rumble.log |
| A | port\_yougame\_relay\_family | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_family.log |
| A | port\_yougame\_relay\_present | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_present.log |
| A | port\_yougame\_relay\_pulse | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_pulse.log |
| A | port\_practice\_ghost\_placeholders | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_practice\_ghost\_placeholders.log |
| A | port\_yougame\_pad\_trace\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_pad\_trace\_hook.log |
| A | port\_yougame\_pad\_trace\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_pad\_trace\_absent.log |
| A | port\_compliance\_diagnostics\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_compliance\_diagnostics\_wiring.log |
| A | port\_yougame\_unranked | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_unranked.log |
| A | port\_yougame\_release | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_release.log |
| A | port\_phob\_mirror | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_phob\_mirror.log |
| A | port\_phob\_mirror\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_phob\_mirror\_hook.log |
| A | port\_phob\_mirror\_hook\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_phob\_mirror\_hook\_absent.log |
| A | port\_yougame\_unranked\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_unranked\_wiring.log |
| A | port\_yougame\_release\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_release\_wiring.log |
| A | port\_phob\_mirror\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_phob\_mirror\_wiring.log |
| A | port\_yougame\_shortcuts\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_shortcuts\_off.log |
| A | port\_yougame\_shortcuts\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_shortcuts\_hook.log |
| A | port\_yougame\_shortcuts\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_shortcuts\_wiring.log |
| A | port\_yougame\_escape\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_escape\_wiring.log |
| A | port\_ingame\_menu\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ingame\_menu\_wiring.log |
| A | port\_yougame\_ranked\_r1 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_r1.log |
| A | port\_yougame\_ranked\_opponent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_opponent.log |
| A | port\_yougame\_ranked\_panel | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_panel.log |
| A | port\_yougame\_ranked\_panel\_branch | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_panel\_branch.log |
| A | port\_yougame\_ranked\_record | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_record.log |
| A | port\_yougame\_ranked\_policy | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_policy.log |
| A | port\_yougame\_ranked\_switch | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_switch.log |
| A | port\_yougame\_ranked\_optional | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_optional.log |
| A | port\_yougame\_ranked\_nosp | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_nosp.log |
| A | port\_yougame\_ranked\_fix\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_fix\_wiring.log |
| A | port\_yougame\_ranked\_branch\_on | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_branch\_on.log |
| A | port\_yougame\_ranked\_branch\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_branch\_off.log |
| A | port\_yougame\_ranked\_branch\_configured | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_branch\_configured.log |
| A | port\_ranked\_setup\_widgets\_layout | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_widgets\_layout.log |
| A | port\_ranked\_setup\_widgets\_timers | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_widgets\_timers.log |
| A | port\_ranked\_setup\_widgets\_inputs | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_widgets\_inputs.log |
| A | port\_ranked\_setup\_widgets\_characters | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_widgets\_characters.log |
| A | port\_ranked\_setup\_widgets\_walk | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_widgets\_walk.log |
| A | port\_ranked\_setup\_screen\_cpu | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_screen\_cpu.log |
| A | port\_ranked\_setup\_stages | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_stages.log |
| A | port\_ranked\_setup\_colors | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_colors.log |
| A | port\_ranked\_setup\_timers | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_timers.log |
| A | port\_ranked\_setup\_interleave | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_interleave.log |
| A | port\_ranked\_setup\_disconnects | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_disconnects.log |
| A | port\_ranked\_setup\_tiebreak | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_tiebreak.log |
| A | port\_ranked\_setup\_mirror\_idle | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_mirror\_idle.log |
| A | port\_ranked\_setup\_cpu\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_cpu\_hook.log |
| A | port\_ranked\_setup\_cpu\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_cpu\_off.log |
| A | port\_ranked\_setup\_cpu\_branch | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_cpu\_branch.log |
| A | port\_ranked\_setup\_online\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_online\_hook.log |
| A | port\_ranked\_setup\_online\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_online\_off.log |
| A | port\_ranked\_setup\_online\_branch | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_online\_branch.log |
| A | port\_ranked\_setup\_cpu\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_cpu\_absent.log |
| A | port\_ranked\_setup\_motion | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_ranked\_setup\_motion.log |
| A | port\_yougame\_ranked\_ui\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_ui\_off.log |
| A | port\_yougame\_ranked\_ui\_branch | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_ui\_branch.log |
| A | port\_yougame\_ranked\_reveal | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_reveal.log |
| A | port\_yougame\_rank\_badges | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_rank\_badges.log |
| A | port\_yougame\_rank\_badge\_source | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_rank\_badge\_source.log |
| A | port\_yougame\_sysgen | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_sysgen.log |
| A | port\_settings\_mouse | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_settings\_mouse.log |
| A | port\_settings\_nav | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_settings\_nav.log |
| A | port\_settings\_navigation\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_settings\_navigation\_wiring.log |
| A | port\_keyboard\_navigation | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_keyboard\_navigation.log |
| A | port\_keyboard\_navigation\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_keyboard\_navigation\_wiring.log |
| A | port\_controller\_profiles | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_controller\_profiles.log |
| A | port\_settings\_profile\_bindings | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_settings\_profile\_bindings.log |
| A | port\_dolphin\_profile | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_dolphin\_profile.log |
| A | port\_controller\_relay | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_controller\_relay.log |
| A | port\_yougame\_controller\_relay | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_controller\_relay.log |
| A | port\_yougame\_relay\_gap | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_gap.log |
| A | port\_yougame\_relay\_virtual | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_virtual.log |
| A | port\_yougame\_relay\_ps\_fixture | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_ps\_fixture.log |
| A | port\_production\_integrity | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_production\_integrity.log |
| A | port\_real\_disc\_vanilla | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_real\_disc\_vanilla.log |
| A | port\_native\_ai\_env\_plain | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_native\_ai\_env\_plain.log |
| A | port\_native\_ai\_env\_yougame | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_native\_ai\_env\_yougame.log |
| A | port\_native\_ai\_env\_vanilla | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_native\_ai\_env\_vanilla.log |
| A | port\_production\_env\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_production\_env\_wiring.log |
| A | port\_mu\_plugin | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_mu\_plugin.log |
| A | port\_gc\_adapter\_guard | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_gc\_adapter\_guard.log |
| A | port\_yougame\_0956\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0956\_merge.log |
| A | port\_yougame\_0962\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0962\_merge.log |
| A | port\_yougame\_ranked\_menu\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_menu\_wiring.log |
| A | port\_local\_build\_engine\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_local\_build\_engine\_wiring.log |
| A | port\_akaneia\_probe\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_akaneia\_probe\_wiring.log |
| A | port\_relay\_pads\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_relay\_pads\_wiring.log |
| A | port\_yougame\_0965\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0965\_merge.log |
| A | port\_yougame\_0968\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0968\_merge.log |
| A | port\_yougame\_0969\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0969\_merge.log |
| A | port\_yougame\_0971\_merge | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_0971\_merge.log |
| A | port\_shader\_auto\_fit | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_shader\_auto\_fit.log |
| A | port\_yougame\_live\_stream\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_live\_stream\_test.log |
| A | port\_squad\_stage\_rules\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_squad\_stage\_rules\_test.log |
| A | port\_cosmetic\_cli | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_cosmetic\_cli.log |
| A | port\_slippi\_netplay\_receive | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_netplay\_receive.log |
| A | port\_slippi\_gone\_port | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_gone\_port.log |
| A | port\_local\_partner | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_local\_partner.log |
| A | port\_slippi\_time\_sync | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_slippi\_time\_sync.log |
| A | port\_pad\_mirror\_posix | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_pad\_mirror\_posix.log |
| A | port\_lcancel\_policy | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_lcancel\_policy.log |
| A | port\_gc\_content\_sha1 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_gc\_content\_sha1.log |
| A | port\_yougame\_net | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_net.log |
| A | port\_yougame\_net\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_net\_off.log |
| A | port\_rollback\_perf | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_rollback\_perf.log |
| A | port\_sim\_work | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_sim\_work.log |
| A | port\_frame\_queue | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_frame\_queue.log |
| A | port\_prewarm\_only | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_prewarm\_only.log |
| A | port\_prewarm\_only\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_prewarm\_only\_wiring.log |
| A | port\_pipeline\_cache\_store | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_pipeline\_cache\_store.log |
| A | port\_mac\_digest | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_mac\_digest.log |
| A | port\_mac\_ws\_frames | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_mac\_ws\_frames.log |
| A | port\_yougame\_relay\_pads | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_relay\_pads.log |
| A | port\_yougame\_friends\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_friends\_test.log |
| A | port\_yougame\_lobby\_search\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_lobby\_search\_test.log |
| A | port\_yougame\_lobby\_wire\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_lobby\_wire\_test.log |
| A | port\_yougame\_lobby\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_lobby\_test.log |
| A | port\_yougame\_lobby\_screen\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_lobby\_screen\_test.log |
| A | port\_friends4\_setup\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends4\_setup\_test.log |
| A | port\_yougame\_added\_fighters\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_added\_fighters\_test.log |
| A | port\_squad\_online\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_squad\_online\_test.log |
| A | port\_friends\_squad\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_squad\_wiring.log |
| A | port\_squad\_online\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_squad\_online\_wiring.log |
| A | port\_squad\_wiring | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_squad\_wiring.log |
| A | port\_friends\_squad\_lobby\_0 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_squad\_lobby\_0.log |
| A | port\_friends\_squad\_lobby\_1 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_squad\_lobby\_1.log |
| A | port\_friends\_meleevs\_lobby\_0 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_meleevs\_lobby\_0.log |
| A | port\_friends\_meleevs\_lobby\_1 | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_friends\_meleevs\_lobby\_1.log |
| A | port\_yougame\_ux | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ux.log |
| A | port\_yougame\_parity\_test | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_parity\_test.log |
| A | port\_yougame\_agent\_present | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_present.log |
| A | port\_yougame\_agent\_present\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_present\_off.log |
| A | port\_yougame\_agent\_keys | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_keys.log |
| A | port\_yougame\_agent\_keys\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_keys\_off.log |
| A | port\_yougame\_agent\_script | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_script.log |
| A | port\_yougame\_agent\_script\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_script\_off.log |
| A | port\_yougame\_agent\_script\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_script\_absent.log |
| A | port\_native\_online\_policy | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_native\_online\_policy.log |
| A | port\_source\_mod\_view | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_source\_mod\_view.log |
| A | port\_yougame\_mod\_online | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_mod\_online.log |
| A | port\_yougame\_mod\_online\_noslippi | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_mod\_online\_noslippi.log |
| A | port\_yougame\_agent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent.log |
| A | port\_stage\_read\_pin | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_stage\_read\_pin.log |
| A | port\_yougame\_agent\_fight | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_fight.log |
| A | port\_yougame\_agent\_fight\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_fight\_off.log |
| A | port\_yougame\_agent\_static | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_static.log |
| A | port\_yougame\_agent\_static\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_static\_off.log |
| A | port\_yougame\_agent\_static\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_static\_absent.log |
| A | port\_yougame\_agent\_pad | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_pad.log |
| A | port\_yougame\_memcard\_static | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_memcard\_static.log |
| A | port\_yougame\_memcard | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_memcard.log |
| A | port\_host\_stub\_policy | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_host\_stub\_policy.log |
| A | port\_yougame\_exit\_reason | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_exit\_reason.log |
| A | port\_yougame\_duel\_mapping | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_duel\_mapping.log |
| A | port\_yougame\_room | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_room.log |
| A | port\_yougame\_transport | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_transport.log |
| A | port\_yougame\_drop\_room\_hook | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_drop\_room\_hook.log |
| A | port\_yougame\_drop\_room\_off | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_drop\_room\_off.log |
| A | port\_yougame\_ranked | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked.log |
| A | port\_yougame\_ranked\_rules | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_ranked\_rules.log |
| A | port\_static\_mod\_online | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_static\_mod\_online.log |
| A | port\_yougame\_agent\_pad\_ui | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_yougame\_agent\_pad\_ui.log |
| A | port\_agent\_test\_hook\_absent | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/port\_agent\_test\_hook\_absent.log |
| A | native\_practice\_model | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/native\_practice\_model.log |
| A | packed\_animation | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/packed\_animation.log |
| A | native\_animation | a0ebccdc | Intel target / native scripts | Unit | Pass | build-mac-full/unit/native\_animation.log |
