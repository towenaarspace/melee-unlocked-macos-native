# Upload replays to Lunar Melee

Status: **built** on both launchers (Windows, Linux Qt, Linux ImGui). Branch `claude/festive-cerf-8i2yeh`, cut
from upstream `Hero88go/melee-unlocked` `main` at 7058e23 (1.0.99). The branch adds new files and makes small,
additive edits to existing ones, so it merges into upstream cleanly.

Lunar opened real uploads on 2026-12-20 at `https://lunarmelee.com/api/uploads`
(https://lunarmelee.com/developers#guide-uploads). The launchers use that endpoint. The earlier test endpoint at
`api.lunarmelee.com` stays switched off (it answers `503 uploads_closed`).

## Goal

1. When a match ends, its new `.slp` is uploaded to Lunar Melee (LunarDB) automatically.
2. The Replays tab has an **Upload to Lunar Melee** switch. It starts on.
3. With the switch off, any replay can still be uploaded from its right-click menu.
4. With the switch on, earlier replays that are not in LunarDB yet are queued and uploaded.

## Lunar's upload API (guide v1.2.0, checked 2026-12-20)

- **Key.** Every request carries `Authorization: Bearer lunar_up_...`. Each player makes their own key on their
  Lunar Melee Account page (https://lunarmelee.com/account, Uploads) and pastes it into the launcher. Lunar asks apps
  not to ship a key of their own, so **nothing is uploaded until the player adds a key.** Without one the answer is
  `401 key_required`; a wrong or deleted key gets `401 bad_key`.
- `POST /api/uploads/known`: `{"files":[{"h":"<sha256>"}]}`, up to 1,000 hashes, answers `{"known":[0,...]}` (the
  positions Lunar already has). 2,000 checks an hour.
- `POST /api/uploads`: the raw `.slp`, or a `.zip` of them, as the body (not multipart; `.slpz` is not taken),
  `Content-Type: application/octet-stream`, `X-Filename`. At most 50 MB a request; Lunar suggests zips of about
  40 MB.
  - `202`: `{"batch", "files": <taken>, "skipped": ["<name> (<reason>)"], "skippedCount", "status"}`.
  - `422`: none taken, with the same `skipped` list.
  - `413` too large, `415` not a replay or zip, `400 invalid_replay`.
  - `429` (with `Retry-After`): one upload at a time and 120 an hour per account, 240 an hour per network, 600
    uploads and 10,000 replays a day.
  - `502`/`503`: try again in a few minutes.
- Lunar asks clients not to resend refused files and to show players the reasons.
- `GET /api/uploads` lists the account's latest 60 uploads and their states (`waiting`, `filing`, `done`,
  `duplicate`, `rejected`, ...). The launcher does not read it yet.

## Design

The game is not changed. All the work is in the launchers, which stay open (minimized) during play on both
Windows and Linux. That keeps the game offline-clean and away from upstream's busiest files.

### Shared code (header-only)

- `port/app/lunar_upload.h`, namespace `lunar`, no platform code:
  - `sha256_hex`, `crc32`, `store_zip` (a stored, uncompressed zip writer), `slp_finished` (the `.slp` raw
    length is set, so the game has finished writing it), `safe_name`.
  - `parse_answer(http, body, retry_after)`: Lunar's answer as per-file results (`accepted`, `duplicate`,
    `rejected` with reason), or a whole-request outcome (`uploads_closed`, `rate_limited`, `too_large`,
    `storage_busy`, network error...).
  - `class Uploader`: one worker thread, the ledger and the queue. The transport (`Request` → `Reply`) and the
    file reader are injected, so the tests run it against a fake Lunar with a fake clock.
  - `bar_line(status, tx)`: the lines the Replays page shows (a key is needed or was refused, Lunar is closed, a
    run of uploads finished), as English templates passed through the launcher's translator.
  - `clean_key`, `key_looks_right`, `load_key`, `save_key`: the player's upload key in `User/lunar-upload-key.txt`.
    On Linux the file is created owner-only (`0600`) before the key is written, then renamed into place. On Windows
    the key is sealed with DPAPI (`CryptProtectData`, this Windows user only), so another account that can read the
    game folder cannot use it; a plain-text key file from an earlier build is still read. It is never logged, and
    goes only to lunarmelee.com over HTTPS.
- `port/app/lunar_upload_http.h`: `lunar::http_send`, the request over WinHTTP in the style of
  `crash_relay_post.h`. On Linux it compiles unchanged through the WinHTTP-over-libcurl layer the Linux core is
  built with.

### The uploader

- **Ledger** `User/lunar-uploads.json` (version 2): `replays: sha256 → {state, reason, id, time}` (id: Lunar's
  batch) and `paths: path → {sha256, size, mtime}`, so a replay is hashed
  once and a renamed or copied file is still recognised. It is written whole (temp file, then rename).
- **Finding replays.** The worker scans the launcher's replay folders: every 4 s while the game runs, every
  60 s otherwise, and at once when the game closes, the folder changes or the switch is turned on. Files younger
  than 3 s are left for the next scan; a `.slp` whose raw length is still 0 (the game is writing it) waits up to
  2 minutes. `.slpz` files are read with `replay_slpz.h` and sent as plain `.slp`, so the hash is Lunar's.
- **Which folders.** This game's replays only: `replay_folder()` / `replay_dir()`, plus `Replays` beside the
  launcher when the folder was changed. Never `Documents\Slippi` or the unsaved-replays scratch folder.
- **Order.** Manual uploads first, then new matches, then the backlog (oldest first).
- **Known first.** Before each upload the batch's hashes go to `/api/uploads/known`; replays Lunar has are
  marked "in Lunar" without being sent. If the check fails (rate limit, network), the upload goes anyway.
- **Batches.** One replay goes as a single `.slp`. Two or more go as one stored zip of up to 100 replays or
  40 MB. A replay over 50 MB is marked refused (`too_large`) and not sent. Entries are named
  `<sha256 prefix>_<file name>.slp`, so Lunar's `skipped` lines are matched back to their files. One request is in
  flight at a time, at most one upload every 30 s (120 an hour).
- **Answers.** `202`: the files in `skipped` are refused with Lunar's reason and never resent, except a `duplicate`
  skip, which means Lunar already has it (marked in Lunar); the rest are sent.
  `422`: all refused. A refused whole zip (`413`, `415`, `422` without a list, `400 invalid_replay`) is split in
  half and retried down to single files. `401`: nothing more is sent until the player gives a new key.
  `Retry-After` is followed on `429`; without one, the wait doubles from 30 s to 10 min. `503 uploads_closed` (the
  old test endpoint) pauses for 15 minutes with the queue kept. Any other `4xx` (except `408` and `429`), such as
  `403` or `404`, is one a retry will not soon fix: uploads pause for 6 hours with the queue kept, and the page says
  "Lunar Melee stopped taking uploads: <Lunar's reason>". A new key, auto-upload off and on, or **Upload to Lunar
  Melee** on a replay asks again at once.
- **Speed with big folders.** The queue keeps a set of its paths, so a scan of thousands of replays checks each one
  without walking the queue. The ledger is copied under the lock and written without it, at most every 5 s (and
  when the uploader stops), so the page never waits on the disk.
- **Damaged ledger.** A field of the wrong type in `User/lunar-uploads.json` is skipped, not fatal: the replay is
  checked with Lunar again.
- **Exit.** The launcher does not wait for an upload in flight. What is settled is written when it closes; a cut-off
  request is sent again next time (and then found by the known check).

### The upload key

- Windows: right-click a replay, **Lunar Melee upload key...**: a small box with the steps, a masked field,
  **Get a key** (opens the account page), **Save** and **Cancel**. Saving it empty removes the key.
- Linux Qt: the same menu item opens the same box (the account page is a link in it).
- Linux ImGui: a masked field with **Save key** under the switch.
- The box also opens when auto-upload is turned on without a key, and when **Upload to Lunar Melee** is picked
  without one. Until a key is added the page says "Add your Lunar Melee upload key to upload replays."
- The key is checked to start with `lunar_up_` before it is saved.

### Settings (`launcher.ini`)

- `lunarupload=1`: the switch is **off by default**, so only "on" is written. Turned on, only matches finished from then
  on go up by themselves; earlier replays go up one at a time from the right-click menu. Redirects are never followed.
- Windows: `g_lunar_upload` in `load_ini()`/`save_ini()` (`port/app/launcher.cpp`).
- Linux: `ini_extra("lunarupload")` / `set_ini_extra`, the core's store for lines it keeps on save, so
  `core::settings::Options` is unchanged.

### Replays tab

Windows (`port/app/launcher_lunar.inl`, `launcher_replays.inl`, `launcher.cpp`):

- **Upload to Lunar Melee** tick box on the top row (`ID_REPLAY_LUNAR`, `g_replays[17]`).
- Right-click: **Upload to Lunar Melee** when the switch is off, or when an earlier try was refused or failed;
  **In Lunar Melee ✓** or **Uploading to Lunar Melee...** (greyed); **Lunar refused it: reason**; a checkable
  **Upload to Lunar Melee after each match**; and **Lunar Melee upload key...**.
- A mark after the file name on each card: "Lunar: waiting", "↑ Lunar", "✓ Lunar", "✗ Lunar".
- `lunar_tick()` runs from the window's 500 ms timer: it passes the folders and whether the game runs, repaints
  the list when the worker changed something, and puts `bar_line` on the page's status line.

Linux Qt (`port/linux/launcher/qt/pages/ReplaysPage.*`, `core/lunar_core.cpp`, `launcher_core.*`): the same tick
box (bottom row, right of "Show it as it was played"), menu items and card marks, over a `core::lunar` API
(`auto_upload`, `set_auto_upload`, `upload`, `state`, `reason`, `status`, `busy`, `has_key`, `key_refused`,
`set_key`, `key_page`).

Linux ImGui fallback (`launcher_imgui.cpp`): a checkbox, a status line, the key field, and per row "In Lunar",
"Uploading" or an **Upload** button. It is English-only, like the rest of that fallback.

### Translations

The new strings have `@English = translation` lines at the end of each `lang/*.txt` (de, es, fr, ja, ko, pt-BR,
ru, zh-Hans).

### Privacy and consent

A replay holds both players' connect codes and names, and Lunar's guide says "Games are public records: players
are not hidden or removed on request." Nothing is uploaded until a player makes an upload key on their own
lunarmelee.com account and pastes it into the launcher, so adding the key is the opt-in; the switch still starts
on, as asked. A short line in the key box saying that uploaded games are public on Lunar Melee would make that
plainer; it is not built.

## Tests

- `port/tests/lunar_upload_test.cpp` (`port_lunar_upload` on Windows, `linux_lunar_upload` on Linux), against a
  stand-in for lunarmelee.com with a fake clock:
  - SHA-256 vectors, the zip (checked with Python's `zipfile` too), names, and the guide's `202`, `401` and
    known answers;
  - the key file (cleaning, owner-only permissions, removal);
  - backlog zips after the known check, and the ledger surviving a restart;
  - known replays and renamed copies marked without sending, and a failed check not blocking the upload;
  - no key (nothing sent) and a refused key (nothing sent until a new one);
  - split and backoff, the 40 MB zip cap and the 50 MB limit;
  - `uploads_closed`;
  - switch off plus a manual upload;
  - a new match first, and an unfinished recording waiting;
  - skipped replays keeping Lunar's reason, and unreadable files; a `duplicate` skip counted as in Lunar;
  - a `403`/`404` pausing the uploads (no resending), and the three ways to resume;
  - a damaged ledger with wrong field types;
  - 3,000 queued replays scanned quickly, and the ledger written at most every 5 s;
  - the status lines.

  Run with ASan/UBSan and TSan, as C++17 and C++20, and built with MinGW.
- `linux_launcher_core_test`: the `lunarupload` setting round-trips; the key is only saved when it starts with
  `lunar_up_`, lands in its own owner-only file, never in `launcher.ini`, and saving it empty removes it.
- Against the live site (2026-12-20), with the real `http_send` over the Linux WinHTTP layer: the known check and
  the upload both get `401 bad_key` for a wrong key, parsed as such. The Qt launcher with two replays and no key
  sent nothing and said "Add your Lunar Melee upload key to upload replays."; with a wrong key it said "Lunar
  Melee did not take your upload key." and stopped. The key never appeared in a log.
- **Not tried yet:** an upload with a real key (`202`, `skipped`, `known`), which needs a player's key.

## Keeping the merge into upstream clean

- The base is `upstream/main` (Hero88go/melee-unlocked 7058e23), not this fork's `main`. That leaves out the
  fork's Stage Builder changes.
- The new code is in new files. Edits to upstream files are small additions: `launcher.cpp` (ini, timer,
  WM_COMMAND, WM_DESTROY), `launcher_replays.inl`, `launcher_core.cpp/.h`, `core_internal.h`,
  `ReplaysPage.cpp/.h`, `launcher_imgui.cpp`, `linux_launcher_core_test.cpp`, both `CMakeLists.txt` (one test
  target each, and `lunar_core.cpp` in the Linux core) and `lang/*.txt` (lines at the end).
- `VERSION`, `FORK.md` and the game sources are not touched.
- `git merge-tree --write-tree upstream/main HEAD` reports no conflicts. Rebase onto the latest upstream `main`
  if it has moved.
