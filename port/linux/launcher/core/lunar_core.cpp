// Lunar Melee uploads for the Linux launcher (core::lunar in launcher_core.h): the shared uploader of
// port/app/lunar_upload.h on this launcher's replay folders, its switch in launcher.ini (lunarupload=1 turns
// auto-upload on; it starts off), the player's upload key (User/lunar-upload-key.txt, only this user can read it)
// and the requests through the WinHTTP layer (lunar_upload_http.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "core_internal.h"

#include <cstdlib>
#include <memory>
#include <mutex>

#include "lunar_upload_http.h"
#include "replay_slpz.h"

namespace core::internal {
namespace {
std::unique_ptr<::lunar::Uploader> g_lunar;
std::string g_lunar_roots;      // the folders last given to the uploader, joined
bool g_lunar_game = false;      // the game was running at the last tick
std::string g_lunar_said;       // the last line put on the status bar
std::string key_path() { return g_dir + "/User/lunar-upload-key.txt"; }

bool lunar_setting() { return ini_extra("lunarupload") == "1"; }   // off until the player turns it on
std::vector<std::filesystem::path> lunar_roots() {
  // This game's replays only: the replay folder, and Replays beside the launcher when the folder was changed
  // (replays saved before). Never the Slippi Launcher's folders, nor the unsaved-replays scratch folder.
  std::vector<std::filesystem::path> roots{std::filesystem::u8path(core::replays::replay_dir())};
  if (!core::settings::options().replay_folder.empty()) roots.push_back(std::filesystem::u8path(g_dir + "/Replays"));
  return roots;
}
}  // namespace

void lunar_init() {
  if (g_lunar) return;
  ::lunar::Uploader::Config c;
  c.ledger_path = g_dir + "/User/lunar-uploads.json";
  c.user_agent = std::string("MeleeUnlocked/") + MELEE_PORT_VERSION + " (+https://github.com/Hero88go/melee-unlocked)";
  // The launcher's own tests (MELEE_LAUNCHER_TEST=1) never send a replay anywhere: no answer, the queue waits.
  if (std::getenv("MELEE_LAUNCHER_TEST")) c.transport = [](const ::lunar::Request&) { return ::lunar::Reply{}; };
  else c.transport = ::lunar::http_send;
  c.reader = [](const std::string& path, std::vector<uint8_t>& slp) { return slpz::read_replay(path, slp); };
  c.wake = [] { core::wake(); };
  c.backfill = false;   // earlier replays: only the ones the player picks
  g_lunar = std::make_unique<::lunar::Uploader>(c);
  g_lunar->set_roots(lunar_roots());
  g_lunar->set_enabled(lunar_setting());
  g_lunar->set_key(::lunar::load_key(key_path()));
  g_lunar->start();
}
void lunar_tick() {
  if (!g_lunar) return;
  std::string joined;
  const auto roots = lunar_roots();
  for (const auto& r : roots) joined += ::lunar::utf8(r) + '\n';
  if (joined != g_lunar_roots) { g_lunar_roots = joined; g_lunar->set_roots(roots); g_lunar->request_scan(); }
  // While the game runs, finished matches are looked for every few seconds; once more when it closes.
  if (playing() != g_lunar_game) { g_lunar_game = playing(); g_lunar->set_game_running(g_lunar_game); }
  // The status bar hears when Lunar is closed and when a run of uploads ends, not every step.
  const std::string say = ::lunar::bar_line(g_lunar->status(), [](const char* english) { return lang::tx(english); });
  if (!say.empty() && say != g_lunar_said) { g_lunar_said = say; status(say); }
}
void lunar_shutdown() {
  // Not joined: an upload on its way would hold the closing window. The record is written whole (renamed into
  // place), so a request cut off by the exit is only sent again next time.
  if (g_lunar) { g_lunar->request_stop(); (void)g_lunar.release(); }
}
}  // namespace core::internal

namespace in = core::internal;

namespace core::lunar {
static State convert(::lunar::State s) {
  switch (s) {
    case ::lunar::State::Queued: return State::Queued;
    case ::lunar::State::Uploading: return State::Uploading;
    case ::lunar::State::Sent: return State::Sent;
    case ::lunar::State::InLunar: return State::InLunar;
    case ::lunar::State::Rejected: return State::Rejected;
    case ::lunar::State::Failed: return State::Failed;
    default: return State::None;
  }
}
bool auto_upload() { return in::lunar_setting(); }
void set_auto_upload(bool on) {
  in::set_ini_extra("lunarupload", on ? "1" : "");   // off is the default: no line
  if (in::g_lunar) in::g_lunar->set_enabled(on);
  in::status(lang::tx(on ? "Replays upload to Lunar Melee after each match from now on. They include both players' names and codes."
                          : "Auto-upload to Lunar Melee is off. Right-click a replay to upload it."));
}
bool upload(const std::string& path) {
  if (!in::g_lunar) return false;
  const bool queued = in::g_lunar->upload_now(path);
  if (!queued) in::status(lang::tx("That replay is already in Lunar Melee or waiting to upload."));
  else {
    std::string line = lang::tx("Uploading to Lunar Melee: {file}");
    const auto at = line.find("{file}");
    if (at != std::string::npos) line.replace(at, 6, ::lunar::utf8(std::filesystem::u8path(path).filename()));
    in::status(line);
  }
  return queued;
}
State state(const std::string& path) { return in::g_lunar ? convert(in::g_lunar->state(path)) : State::None; }
std::string reason(const std::string& path) { return in::g_lunar ? in::g_lunar->reason(path) : std::string(); }
std::string status() { return in::g_lunar ? in::g_lunar->status().text : std::string(); }
bool busy() { return in::g_lunar && in::g_lunar->busy(); }
bool has_key() { return in::g_lunar && in::g_lunar->has_key(); }
bool key_refused() { return in::g_lunar && in::g_lunar->status().key_bad; }
bool paused() { return in::g_lunar && in::g_lunar->status().paused; }
bool set_key(const std::string& text) {
  const std::string key = ::lunar::clean_key(text);
  if (!key.empty() && !::lunar::key_looks_right(key)) return false;
  ::lunar::save_key(in::key_path(), key);
  if (in::g_lunar) in::g_lunar->set_key(key);
  in::status(lang::tx(key.empty() ? "The Lunar Melee upload key was removed." : "Lunar Melee upload key saved."));
  return true;
}
const char* key_page() { return ::lunar::kKeyPage; }
}  // namespace core::lunar
