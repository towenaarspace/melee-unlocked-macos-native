// Melee Unlocked Launcher for Linux: the UI-free core (launcher_core.h). The logic below moved here unchanged
// from launcher_linux.cpp; the public API at the end wraps it for the front ends.
// Compiled with -include compat/windows.h, like the shared launcher files it calls.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "core_internal.h"
#include <nlohmann/json.hpp>
#include "launcher_replay_data.h"
#include "launcher_trace_view.h"
#include "launcher_replay_stats.h"
#include "replay_slpz.h"
#include "launcher_stage_builder.h"
#include "launcher_crash_text.h"
#include "launcher_lobby_p2p.h"
#include "launcher_room_directory.h"
#include "launcher_watch_directory.h"
#include "launcher_room_snapshot.h"
#include "slippi_account.h"
#include "launcher_slippi_accounts.h"
#include "updater.h"
#include "launcher_yougame.h"
#include "launcher_room.h"
#ifdef __APPLE__
#include "../../../mac/mac_desktop.h"
#include "../../../mac/sign_out.h"
#include <cerrno>
#endif
#include "launcher_beta.h"
#include "launcher_engine.h"
#include "disc_rvz.h"
#include "launcher_melee_assets.h"
#ifdef __APPLE__
// The Mac app: this launcher is the bundle's main program and the game (MeleeUnlocked) sits beside it in
// Contents/MacOS; Sys, SysPlayback and the game library are in Contents/Resources; everything the launcher writes
// goes to ~/Library/Application Support/Melee Unlocked (the bundle stays as it was signed).
#include "../../../mac/platform_paths.h"
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <optional>

extern char** environ;
namespace fs = std::filesystem;

#ifndef MELEE_PORT_VERSION
#define MELEE_PORT_VERSION "dev"
#endif
namespace core { void wake(); }

namespace host {
// The updater and the shared helpers log through these; the launcher keeps its own log file.
static FILE* g_log = nullptr;
static std::atomic<bool> g_exit_requested{false};
void log(const char* fmt, ...) {
  char buf[2048];
  va_list ap; va_start(ap, fmt); std::vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  if (g_log) { std::fprintf(g_log, "%s\n", buf); std::fflush(g_log); }
}
void request_exit(int) { g_exit_requested.store(true); }
}  // namespace host

namespace core::internal {
// ---------------------------------------------------------------------------- state
std::string g_dir;                 // the folder the launcher and the game are in
std::string g_iso;
bool g_save_replays = true;
bool g_compress_replays = false;  // launcher.ini compressreplays=1: the game keeps earlier replays as .slpz
bool g_yg_extension = false;      // launcher.ini ygextension=1: explicitly opt into the YouGame extension
bool g_lobby_beta = false;        // launcher.ini lobbybeta=1: "Beta: new lobby system" (launcher_beta.h, owner 12-04)
#ifdef __APPLE__
bool g_lobby_beta_chosen = false; // preserve an explicit opt-out as lobbybeta=0
#endif
bool g_sb_downloads = false;      // launcher.ini sbdownloads=1: Stage Builder "Opponent stages" (as the Windows launcher)
bool g_restart_self = false;      // the beta switch changed: start this launcher again on the way out
std::string g_replay_folder;      // launcher.ini replaydir=: where replays are saved; empty = <g_dir>/Replays
bool g_replay_as_played = false;
int g_replay_sort = 0;
// The Brawl Online look, as Windows saves it: skincolor=#RRGGBB (only once the player picks one; until then the default
// follows the lobby beta) and skinsize=W,H (the window at 96 dpi; none = 1264x711).
int g_skin_color = -1;            // 0xRRGGBB, -1 = not saved
int g_skin_w = 0, g_skin_h = 0;
// The Game page's choices, in the Windows keys: cpubuild= (0 Auto, 1 AVX2, 2 Compatibility), activeversion= (a release
// in Versions/ that Play starts), autoupdate=1, notesseen= (the last version whose What's new opened by itself),
// vanilla=1 and vanillaowncode=1 (launcher_engine.h), and selectionlauncher= (the launcher that saved activeversion).
int g_cpu_build = launcher::CPU_AUTO;
std::string g_active_version;
bool g_auto_update = false;
std::string g_notes_seen;
launcher::VanillaChoice g_vanilla;
std::string g_version_pending;   // Choose version is getting this release folder; picked once it is in place
bool g_replay_hide_short = false;
std::string g_status;
std::mutex g_status_mutex;
void status(const std::string& s) {
  { std::lock_guard<std::mutex> lock(g_status_mutex); g_status = s; }
  host::log("%s", s.c_str());
  core::wake();   // status() is also called from worker threads
}
std::string status_text() { std::lock_guard<std::mutex> lock(g_status_mutex); return g_status; }

#ifdef __APPLE__
std::string exe_dir() {   // on the Mac: where the launcher writes (settings, logs, replays, mods)
  const char* home = std::getenv("HOME");
  const fs::path dir = fs::path(home && *home ? home : "/tmp") / "Library/Application Support/Melee Unlocked";
  std::error_code ec;
  fs::create_directories(dir, ec);
  return dir.string();
}
#else
std::string exe_dir() {
  std::error_code ec;
  const fs::path self = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::current_path().string() : self.parent_path().string();
}
#endif
std::string ini_path() { return g_dir + "/launcher.ini"; }
// Where the game leaves its own files (melee_port.log, melee_port_crash.txt): its working folder. On the Mac
// that is the --user-dir the launcher gives it (full_launch.h moves there), User/Slippi under this folder;
// on Linux it is this folder. The crash offer and the report look here, so a Mac crash is found and sent.
std::string game_files_dir() {
#ifdef __APPLE__
  return g_dir + "/User/Slippi";
#else
  return g_dir;
#endif
}
bool file_exists(const std::string& p) { std::error_code ec; return fs::is_regular_file(p, ec); }
// The game is built for AVX2. A processor without it (older than Intel Haswell or AMD Ryzen) stopped
// on its first instruction with code 132, so it gets the compatibility build beside it instead.
#if defined(__aarch64__)
bool cpu_has_avx2() { return false; }   // Apple silicon runs its own native game
#else
bool cpu_has_avx2() { __builtin_cpu_init(); return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma"); }
#endif
// A release folder name from launcher.ini: letters, digits, '.', '-' and '_' only (Windows' safe_version_folder).
bool safe_version_folder(const std::string& s) {
  if (s.empty() || s.size() > 70 || s.find("..") != std::string::npos) return false;
  for (char c : s)
    if (!std::isalnum((unsigned char)c) && c != '.' && c != '-' && c != '_') return false;
  return true;
}
// The release Play starts: this folder, or Versions/<activeversion> picked in Choose version.
std::string active_dir() { return g_active_version.empty() ? g_dir : g_dir + "/Versions/" + g_active_version; }
// Where the release's read-only files are: the Mac bundle's Resources for this version, else its folder.
std::string release_dir() {
#ifdef __APPLE__
  if (g_active_version.empty()) return mac_host::resources().string();
#endif
  return active_dir();
}
std::string game_exe() {
#ifdef __APPLE__
  // The game program beside this launcher; a universal app picks its own slice when it starts.
  if (g_active_version.empty()) return (mac_host::executable().parent_path() / "MeleeUnlocked").string();
#endif
  // cpubuild=: Auto picks the compatibility build only on a processor without AVX2; the player can force either.
  const std::string dir = active_dir();
  const bool have_compat = file_exists(dir + "/melee_" "source_compat");
  const bool compat = have_compat && (g_cpu_build == launcher::CPU_COMPAT || (g_cpu_build == launcher::CPU_AUTO && !cpu_has_avx2()));
  return dir + (compat ? "/melee_" "source_compat" : "/melee_" "source");
}

// Lines this launcher does not read (the Windows launcher's, a newer release's) are kept as they were and written
// back on save, so launcher.ini round-trips between launchers, with the Windows key names.
std::vector<std::string> g_ini_unknown;
bool known_ini_line(const std::string& line) {
  const std::string key = line.substr(0, line.find('='));
  for (const char* k : {"iso", "savereplays", "ygextension", "compressreplays", "replaydir", "replayasplayed",
                        "replayhideshort", "replaysort", "skincolor", "skinsize", "cpubuild", "activeversion", "autoupdate",
                        "notesseen", "vanilla", "vanillaowncode", "selectionlauncher", "sbdownloads"})
    if (key == k) return true;
  // A build without the beta does not read its line: kept, so a later build finds it again.
  const std::string beta = launcher::beta::kIniLine;
  return launcher::beta::kShips && key == beta.substr(0, beta.find('='));
}
// The disc every install on this computer shares (Windows' shared_ini_path, %LOCALAPPDATA%\MeleeUnlocked\launcher.ini):
// only iso=, read when this install's own disc is missing.
std::string shared_ini_path() {
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const std::string base = xdg && *xdg ? xdg : home && *home ? std::string(home) + "/.config" : std::string();
  return base.empty() ? std::string() : base + "/MeleeUnlocked/shared.ini";
}
std::string read_shared_iso() {
  std::ifstream f(shared_ini_path());
  for (std::string line; std::getline(f, line);)
    if (line.rfind("iso=", 0) == 0) return line.substr(4);
  return {};
}
void write_shared_iso(const std::string& iso) {
  const std::string path = shared_ini_path();
  if (path.empty() || iso.empty() || read_shared_iso() == iso) return;
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  std::ofstream(path, std::ios::trunc) << "iso=" << iso << "\n";
}
void load_ini() {
  // Back to the defaults first, so loading twice (tests) reads only the file.
  g_iso.clear(); g_save_replays = true; g_compress_replays = false; g_yg_extension = false; g_lobby_beta = false;
#ifdef __APPLE__
  g_lobby_beta_chosen = false;
#endif
  g_sb_downloads = false;
  g_replay_folder.clear(); g_replay_as_played = false; g_replay_sort = 0; g_replay_hide_short = false;
  g_skin_color = -1; g_skin_w = g_skin_h = 0;
  g_cpu_build = launcher::CPU_AUTO; g_active_version.clear(); g_auto_update = false; g_notes_seen.clear(); g_vanilla = {};
  std::string saved_launcher;
  g_ini_unknown.clear();
  std::ifstream f(ini_path());
  for (std::string line; std::getline(f, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (launcher::yougame::load_line(line)) continue;
    if (!known_ini_line(line)) { if (!line.empty()) g_ini_unknown.push_back(line); continue; }
    if (line.rfind("iso=", 0) == 0) g_iso = line.substr(4);
    else if (line == "savereplays=0") g_save_replays = false;
    else if (line == "ygextension=0" || line == "ygextension=1") g_yg_extension = line.back() == '1';
    else if (line == launcher::beta::kIniLine) g_lobby_beta = launcher::beta::kShips;   // a build without the beta keeps it off
#ifdef __APPLE__
    else if (line == launcher::beta::kIniOff) { g_lobby_beta = false; g_lobby_beta_chosen = true; }
#endif
    else if (line == "compressreplays=1") g_compress_replays = true;
    else if (line == "sbdownloads=1") g_sb_downloads = true;
    else if (line.rfind("replaydir=", 0) == 0) g_replay_folder = line.substr(10);
    else if (line == "replayasplayed=1") g_replay_as_played = true;
    else if (line == "replayhideshort=1") g_replay_hide_short = true;
    else if (line.rfind("replaysort=", 0) == 0) g_replay_sort = std::clamp(std::atoi(line.c_str() + 11), 0, 3);
    else if (line.rfind("skinsize=", 0) == 0) {   // the same limits as Windows; anything else is dropped there too
      int w = 0, h = 0;
      if (std::sscanf(line.c_str() + 9, "%d,%d", &w, &h) == 2 && w >= 948 && h >= 420 && w <= 8000 && h <= 5000) { g_skin_w = w; g_skin_h = h; }
    } else if (line.rfind("skincolor=#", 0) == 0 && line.size() == 17 &&
               std::all_of(line.begin() + 11, line.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
      g_skin_color = (int)std::strtoul(line.c_str() + 11, nullptr, 16);
    else if (launcher::parse_vanilla_line(line, g_vanilla)) {}
    else if (line.rfind("cpubuild=", 0) == 0) {
      const int v = std::atoi(line.c_str() + 9);
      if (v >= launcher::CPU_AUTO && v <= launcher::CPU_COMPAT) g_cpu_build = v;
    } else if (line.rfind("activeversion=", 0) == 0 && safe_version_folder(line.substr(14))) {
      g_active_version = line.substr(14);
      if (g_active_version.rfind("0.9.220", 0) == 0) g_active_version.clear();   // a stale tag, as on Windows
    } else if (line == "autoupdate=1") g_auto_update = true;
    else if (line.rfind("notesseen=", 0) == 0) g_notes_seen = line.substr(10);
    else if (line.rfind("selectionlauncher=", 0) == 0) saved_launcher = line.substr(18);
  }
  // An older release picked in Choose version does not hide an update (launcher_engine.h), and one whose files are
  // gone is forgotten.
  if (!g_active_version.empty() && launcher::reset_saved_version(saved_launcher, MELEE_PORT_VERSION, g_auto_update)) {
    host::log("version: cleared saved selection %s (saved launcher %s, current %s)", g_active_version.c_str(), saved_launcher.c_str(), MELEE_PORT_VERSION);
    g_active_version.clear();
  }
  if (!g_active_version.empty() && (!file_exists(active_dir() + "/Sys/codehandler.bin") || !file_exists(active_dir() + "/melee_source")))
    g_active_version.clear();
  if (!g_iso.empty() && !file_exists(g_iso)) g_iso.clear();
  if (g_iso.empty()) { const std::string shared = read_shared_iso(); if (!shared.empty() && file_exists(shared)) g_iso = shared; }
  if (g_iso.empty() && file_exists(g_dir + "/melee.iso")) g_iso = g_dir + "/melee.iso";
  yglobby_settings();
  apply_language();
}
void save_ini() {
  std::ofstream f(ini_path(), std::ios::trunc);
#ifdef __APPLE__
  if (!f) { status("Could not open launcher settings for writing."); return; }
#endif
  f << "iso=" << g_iso << "\n";
  f << "selectionlauncher=" << MELEE_PORT_VERSION << "\n";
  if (!g_active_version.empty()) f << "activeversion=" << g_active_version << "\n";
  if (g_auto_update) f << "autoupdate=1\n";
  if (!g_notes_seen.empty()) f << "notesseen=" << g_notes_seen << "\n";
  if (g_cpu_build != launcher::CPU_AUTO) f << "cpubuild=" << g_cpu_build << "\n";
  if (g_vanilla.vanilla) f << "vanilla=1\n";
  if (g_vanilla.own_code) f << "vanillaowncode=1\n";   // kept while Vanilla is off, as on Windows
  if (!g_save_replays) f << "savereplays=0\n";
  if (g_yg_extension) f << "ygextension=1\n";
  if (g_lobby_beta) f << launcher::beta::kIniLine << "\n";
#ifdef __APPLE__
  else if (g_lobby_beta_chosen) f << launcher::beta::kIniOff << "\n";
#endif
  if (g_compress_replays) f << "compressreplays=1\n";
  if (g_sb_downloads) f << "sbdownloads=1\n";
  if (!g_replay_folder.empty()) f << "replaydir=" << g_replay_folder << "\n";
  if (g_replay_as_played) f << "replayasplayed=1\n";
  if (g_replay_hide_short) f << "replayhideshort=1\n";
  if (g_replay_sort) f << "replaysort=" << g_replay_sort << "\n";
  if (g_skin_w) f << "skinsize=" << g_skin_w << "," << g_skin_h << "\n";
  if (g_skin_color >= 0) {
    char sc[24]; std::snprintf(sc, sizeof sc, "skincolor=#%06X", g_skin_color & 0xFFFFFF);
    f << sc << "\n";
  }
  for (const std::string& line : g_ini_unknown) f << line << "\n";
  f << launcher::yougame::ini_lines();   // YouGame: the environment and the saved session
  f.close();
#ifdef __APPLE__
  if (!f) { status("Could not save launcher settings."); return; }
#endif
  chmod(ini_path().c_str(), 0600);       // the session is in it: readable by this user only
  write_shared_iso(g_iso);
}

// The same check as the Windows launcher's: Melee NTSC 1.02 and a full image (not an NKit one).
bool verify_iso(const std::string& path, std::string* why) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { *why = "cannot open the file"; return false; }
  char hdr[8]{}; f.read(hdr, 8);
  if (std::string(hdr, 6) != "GALE01") { *why = "not a Melee NTSC disc (game id " + std::string(hdr, 6) + ")"; return false; }
  if (hdr[7] != 2) { *why = "Melee NTSC 1.0" + std::to_string((int)hdr[7]) + "; version 1.02 is required"; return false; }
  char tag[4]{}; f.seekg(0x200); f.read(tag, 4);
#ifdef __APPLE__
  if (!f) { *why = "too small to contain a disc header"; return false; }
#endif
  if (!std::memcmp(tag, "NKIT", 4)) { *why = "an NKit image: restore it with NKit's Recover to ISO first"; return false; }
  f.seekg(0, std::ios::end);
  const auto size = (unsigned long long)f.tellg();
#ifdef __APPLE__
  if (!f || size == static_cast<unsigned long long>(-1)) { *why = "unreadable at the end of the file"; return false; }
#endif
  if (size < 1000000000ull) { *why = "too small to be a full disc image (" + std::to_string(size / 1000000) + " MB)"; return false; }
  return true;
}

std::string account_line(bool* ok) {
  *ok = false;
  // A switch made in the Slippi Launcher reaches this install (Windows 1.0.71): its own copy stays in the list.
  if (const auto code = launcher::slippi_accounts::follow_slippi_launcher(g_dir); !code.empty())
    host::log("slippi: the Slippi Launcher switched to %s: this install follows it", code.c_str());
  if (auto profile = ::slippi::account::resolve(fs::path(g_dir) / "User" / "Slippi")) {
    launcher::slippi_accounts::keep(g_dir, profile);   // offered in the Slippi menu from now on
    auto name = ::slippi::account::text(profile.data, "displayName");
    if (name.empty()) name = "?";
    *ok = true;
    return "Slippi account: " + name + " (" + ::slippi::account::text(profile.data, "connectCode") + ")";
  }
  switch (::slippi::account::why_missing(fs::path(g_dir) / "User" / "Slippi")) {
    case ::slippi::account::Missing::SignIn: return "Slippi Launcher found, but no sign-in: open it, log in, and start Slippi Dolphin once.";
    case ::slippi::account::Missing::ConnectCode: return "Your Slippi sign-in has no connect code yet: finish the account in the Slippi Launcher.";
    default: return "Slippi online needs an account: install the Slippi Launcher and log in once.";
  }
}

// ---------------------------------------------------------------------------- dialogs
bool have_program(const char* name) {
  const char* path = std::getenv("PATH");
  if (!path) return false;
  std::stringstream ss(path); std::string dir;
  while (std::getline(ss, dir, ':')) if (!dir.empty() && access((dir + "/" + name).c_str(), X_OK) == 0) return true;
  return false;
}
std::string run_capture(const std::vector<std::string>& argv) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return {};
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, pipefd[1], 1);
  posix_spawn_file_actions_addclose(&actions, pipefd[0]);
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid = 0;
  const int rc = posix_spawnp(&pid, args[0], &actions, nullptr, args.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(pipefd[1]);
  std::string out;
  if (rc == 0) {
    char buf[4096]; ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, (size_t)n);
    int st = 0; waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) out.clear();
  }
  close(pipefd[0]);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}
void open_path(const std::string& path) {
#ifdef __APPLE__
  mac_desktop::open(path);
  return;
#endif
  const char* opener = "xdg-open";
  std::vector<char*> args{const_cast<char*>(opener), const_cast<char*>(path.c_str()), nullptr};
  pid_t pid; if (posix_spawnp(&pid, opener, nullptr, nullptr, args.data(), environ) == 0) std::thread([pid] { int s; waitpid(pid, &s, 0); }).detach();
}

// ---------------------------------------------------------------------------- the game process
std::atomic<pid_t> g_game_pid{0};
static std::wstring build_path(const std::string& path) {
#ifdef __APPLE__
  // Bundle and user folder names can contain multi-byte UTF-8 characters.
  return fs::u8path(path).wstring();
#else
  return std::wstring(path.begin(), path.end());
#endif
}
// Use the executable actually being started, including one-time YouGame restarts.
LaunchBuild launch_build(const std::string& exe) {
  const std::filesystem::path path(exe);
  const auto dir = path.parent_path();
  std::string version = MELEE_PORT_VERSION;
  if (dir.parent_path() == std::filesystem::path(g_dir) / "Versions") {
    version = dir.filename().string();
    if (version.size() > 7 && version.compare(version.size() - 7, 7, "-legacy") == 0)
      version.resize(version.size() - 7);
  }
#ifdef __APPLE__
  if (path.filename() == "MeleeUnlocked") return {version, mac_host::game_library(path).string()};
#endif
  return {version, (dir / (path.filename() == "melee_source_compat" ? "melee_game_compat.so" : "melee_game.so")).string()};
}
std::atomic<bool> g_game_done{false};
std::atomic<int> g_game_code{0};
std::chrono::system_clock::time_point g_launch_time;
bool g_replay_active = false;

bool playing() { return g_game_pid.load() != 0; }

// The game executable needs its exec bit: an unzip tool that drops file modes leaves melee_source
// without it, and the start then failed with "Permission denied" before the game could fix its own
// helpers. Give it back for this user (logged on stderr), or return what to do. "" when it can run.
std::string game_runnable(const std::string& exe) {
  const std::string shown = exe.rfind(g_dir + "/", 0) == 0 ? exe.substr(g_dir.size() + 1) : exe;
  if (access(exe.c_str(), X_OK) == 0) return {};
  std::error_code ec;
  std::filesystem::permissions(exe, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add, ec);
  if (!ec && access(exe.c_str(), X_OK) == 0) {
    std::fprintf(stderr, "%s had no exec permission (unzipped without file modes); made it executable\n", shown.c_str());
    return {};
  }
  return shown + " is not executable: unzip Melee Unlocked again with a tool that keeps file permissions, "
                 "or run chmod +x " + shown;
}
bool start_process(const std::vector<std::string>& argv, pid_t* foreground = nullptr) {
  if (const std::string why = game_runnable(argv[0]); !why.empty()) { status(why); return false; }
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addchdir_np(&actions, g_dir.c_str());
  // The game's error output goes to melee_port.stderr.log beside it (sent with a crash report): the C
  // library and the graphics driver say there why they stopped the game, and the game's log cannot.
  { std::error_code ec; fs::create_directories(game_files_dir(), ec); }   // a first start: the game makes it only later
  const std::string stderr_log = game_files_dir() + "/melee_port.stderr.log";
  if (!foreground) posix_spawn_file_actions_addopen(&actions, 2, stderr_log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  pid_t pid = 0;
  // The game's YouGame rows ask this launcher (launcher_yougame.h): its address and a launch token.
  std::vector<std::string> env_store;
  for (char** e = environ; *e; ++e)
    if (std::strncmp(*e, "YOUGAME_", 8) != 0 && std::strncmp(*e, "MELEE_YOUGAME_", 14) != 0 &&
        std::strncmp(*e, "MELEE_LOBBY_BETA=", 17) != 0 && std::strncmp(*e, "MELEE_SB_DOWNLOADS=", 19) != 0)
      env_store.push_back(*e);
  // This launcher signs in through the YouGame app (Connect, sign_in_app): it holds no YouGame sign-in of
  // its own, so its bridge answers every game request "Connect YouGame in the launcher" (the launcher said
  // Connected and the game said not signed in, with no window to sign in at: Linux report 11-22). The game
  // goes to the app's own channel instead, as it does with the extension on; it keeps looking for the app,
  // so Connect pressed after the game started is found too. The bridge serves only a sign-in of this
  // launcher's own, when there is one.
  const launcher::yougame::Account yg_account = launcher::yougame::account();
  const bool own_sign_in = yg_account.signed_in && !yg_account.app;
  if (!own_sign_in && !g_yg_extension) {
    // The switch below the YouGame line is off: the game starts without YouGame (Slippi and the by-code lobby only).
    std::fprintf(stderr, "yougame: extension off: the game starts without YouGame\n");
  } else if (!own_sign_in) {
    env_store.push_back("MELEE_YOUGAME_EXTENSION=1");
    std::fprintf(stderr, "yougame: the game uses the YouGame app's channel (%s)\n",
                 yg_account.app ? "connected through the app" : "not connected yet");
  } else if (const std::string bridge = launcher::yougame::bridge_url(); !bridge.empty()) {
    const auto build = launch_build(argv[0]);
    launcher::yougame::set_build(build.version, build_path(argv[0]), build_path(build.library));
    env_store.push_back("YOUGAME_BRIDGE=" + bridge);
    env_store.push_back("YOUGAME_TOKEN=" + launcher::yougame::new_launch_token());
    env_store.push_back("MELEE_YOUGAME_LAUNCHER=1");
  }
  // Beta: new lobby system: this start only (never a saved game setting); off leaves the game exactly as stable.
  if (g_lobby_beta) {
    env_store.push_back(std::string(launcher::beta::kGameEnv) + "=1");
    std::fprintf(stderr, "beta: new lobby system on: the game starts with it (MELEE_LOBBY_BETA=1)\n");
  }
  // Stage Builder: "Opponent stages" (the sidebar switch under the Beta's). Off, or an inherited value dropped above:
  // a Slippi Direct opponent's custom stage is never downloaded and the match is played on the plain stage.
  if (g_sb_downloads) env_store.push_back("MELEE_SB_DOWNLOADS=1");
#ifdef __APPLE__
  // Fork: grant the launcher's Slippi sign-in to the game, exactly the file YOUGAME_SLIPPI_USER_JSON names
  // (slippi_account.h app_sign_in), as the YouGame app passes it, so Slippi rows open under YouGame.
  if (const auto profile = ::slippi::account::resolve(fs::path(g_dir) / "User" / "Slippi")) {
    env_store.push_back("YOUGAME_SLIPPI_USER_JSON=" + profile.file.string());
    std::fprintf(stderr, "slippi: Slippi sign-in granted to the game (%s)\n", ::slippi::account::text(profile.data, "connectCode").c_str());
  }
#endif

  std::fprintf(stderr, "stage builder: opponent stages %s\n", g_sb_downloads ? "on (downloaded)" : "off (never downloaded)");
  std::vector<char*> env;
  for (auto& s : env_store) env.push_back(s.data());
  env.push_back(nullptr);
  const int rc = posix_spawn(&pid, args[0], &actions, nullptr, args.data(), env.data());
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) { status(std::string("The game could not be started: ") + std::strerror(rc)); return false; }
  if (foreground) { *foreground = pid; return true; }
  g_launch_time = std::chrono::system_clock::now();
  g_game_pid.store(pid);
  g_game_done.store(false);
#ifdef __APPLE__
  // The party may have changed by the time this game exits. Only reset
  // the handoff this particular child received.
  const auto flag = std::find(argv.begin(), argv.end(), "--launcher-arena");
  const std::string arena = flag != argv.end() && flag + 1 != argv.end() ? *(flag + 1) : std::string();
  std::thread([pid, arena] {
    int st = 0;
    pid_t child;
    do { child = waitpid(pid, &st, 0); } while (child < 0 && errno == EINTR);
#else
  std::thread([pid] {
    int st = 0; waitpid(pid, &st, 0);
#endif
    g_game_code.store(WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
    g_game_pid.store(0);
#ifdef __APPLE__
    if (child == pid && !arena.empty()) launcher::room::game_ended(arena);
#endif
    g_game_done.store(true);
  }).detach();
  return true;
}

std::string replay_dir() { return g_replay_folder.empty() ? g_dir + "/Replays" : g_replay_folder; }
// With "Save my replays" off the game still records (online reporting and the desync checks read the
// file during the match) into a scratch folder that is emptied before every start, as on Windows.
// It was never emptied, so unsaved replays piled up there like saved ones.
std::string unsaved_replay_dir() {
  const std::string dir = g_dir + "/User/UnsavedReplays";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  return dir;
}
// The arguments every start passes (game_args on Windows).
std::vector<std::string> base_args() {
  std::vector<std::string> a{game_exe(), "--iso", g_iso, "--threaded-renderer", "--settings-path", g_dir + "/port-settings.ini"};
  if (file_exists(release_dir() + "/Sys/codehandler.bin")) {
    a.insert(a.end(), {"--sys-dir", release_dir() + "/Sys", "--user-dir", g_dir + "/User/Slippi", "--card-dir", g_dir + "/User/GC/CardA"});
    a.insert(a.end(), {"--replay-dir", g_save_replays ? replay_dir() : unsaved_replay_dir()});
  }
  a.insert(a.end(), {"--lobby-status-file", g_dir + "/lobby-game-status.json"});
  return a;
}
bool check_ready() {
  if (core::game::running_anywhere(true)) { status("The game is already running."); return false; }   // also one this launcher did not start
  std::string why;
  if (g_iso.empty() || !verify_iso(g_iso, &why)) { status(g_iso.empty() ? "Choose your Melee NTSC 1.02 disc image first." : "That disc image is " + why + "."); return false; }
  if (!file_exists(game_exe())) { status("The game is missing from this folder: extract the whole release archive again."); return false; }
  return true;
}
void play(const std::vector<std::string>& extra) {
  if (!check_ready()) return;
  auto a = base_args();
  a.insert(a.end(), extra.begin(), extra.end());
#ifdef __APPLE__
  append_mac_look(a);
#endif
  g_replay_active = false;
  if (start_process(a)) status("Melee Unlocked is running.");
}
// YouGame on an older release: the game asked to restart in it (bridge thread); the main loop starts
// it once the game has closed. One start only: the next Play is this version again.
std::mutex g_yg_restart_mutex;
std::string g_yg_restart_version, g_yg_restart_mode;
std::string yougame_older_dir(const std::string& version) { return g_dir + "/Versions/" + version + "-legacy"; }
std::string yougame_restart_older(const launcher::yougame::Allowed& older, const std::string& mode) {
  const std::string folder = yougame_older_dir(older.version);
  const std::string exe = folder + "/melee_source", lib = folder + "/melee_game.so";
  if (!file_exists(exe) || !file_exists(lib)) {
    if (host::updater::rollback_state() != host::updater::RollbackState::Downloading)
      host::updater::install_release(older.version, false, g_dir);
    return "Getting Melee Unlocked " + older.version + " for YouGame. Try again in a minute.";
  }
  // YouGame's own hashes, when it lists them, must be what was installed.
  if ((!older.exe_sha256.empty() && launcher::yougame::file_sha256(build_path(exe)) != older.exe_sha256) ||
      (!older.game_sha256.empty() && launcher::yougame::file_sha256(build_path(lib)) != older.game_sha256))
    return "Melee Unlocked " + older.version + " in the Versions folder is not the build YouGame uses.";
  std::lock_guard<std::mutex> lock(g_yg_restart_mutex);
  g_yg_restart_version = older.version;
  g_yg_restart_mode = mode;
  return std::string();
}
bool start_yougame_older() {
  std::string version, mode;
  {
    std::lock_guard<std::mutex> lock(g_yg_restart_mutex);
    if (g_yg_restart_version.empty()) return false;
    version.swap(g_yg_restart_version); mode.swap(g_yg_restart_mode);
    g_yg_restart_version.clear(); g_yg_restart_mode.clear();
  }
  const std::string folder = yougame_older_dir(version);
  // That release's own game and Sys; this install's settings, saves, card and replays.
  std::vector<std::string> a = base_args();
  a[0] = folder + "/melee_source";
  for (size_t i = 0; i + 1 < a.size(); ++i)
    if (a[i] == "--sys-dir") a[i + 1] = folder + "/Sys";
  a.insert(a.end(), {"--online-mode", mode});
  g_replay_active = false;
  const bool ok = start_process(a);
  status(ok ? "Melee Unlocked " + version + " is running for YouGame." : "Melee Unlocked " + version + " could not be started.");
  return ok;
}

void open_settings(const std::string& tab) {
  if (!file_exists(game_exe())) { status("The game is missing from this folder."); return; }
  std::vector<std::string> a{game_exe(), "--settings-window", "--settings-path", g_dir + "/port-settings.ini"};
  if (!tab.empty()) a.insert(a.end(), {"--settings-tab", tab});
  std::vector<char*> args;
  for (const auto& s : a) args.push_back(const_cast<char*>(s.c_str()));
  args.push_back(nullptr);
  pid_t pid = 0;
  if (posix_spawn(&pid, args[0], nullptr, nullptr, args.data(), environ) == 0) std::thread([pid] { int s; waitpid(pid, &s, 0); }).detach();
}

// ---------------------------------------------------------------------------- replays
std::vector<fs::path> g_replay_files;
std::map<std::string, launcher::replay::Info> g_replay_info;
std::mutex g_replay_mutex;
std::atomic<bool> g_replay_scanning{false};
int g_replay_selected = -1;
std::vector<fs::path> g_replay_queue, g_replay_playing;
size_t g_replay_play_at = 0;
char g_replay_filter[128] = "";
fs::path g_replay_browsed;   // a file opened with Browse...: listed first, whatever the search says
bool g_live_watch = false;
std::set<std::string> g_live_seen;

std::vector<fs::path> replay_roots() {
  std::vector<fs::path> roots{replay_dir()};
  if (!g_replay_folder.empty()) roots.push_back(g_dir + "/Replays");   // replays saved before the folder was changed
  // The Slippi Launcher's replay folder too, as on Windows.
  for (const auto& root : ::slippi::account::launcher_roots()) {
    std::ifstream input(root / "Settings", std::ios::binary);
    if (!input) continue;
    const auto data = nlohmann::json::parse(input, nullptr, false);
    if (!data.is_object()) continue;
    const auto inner = data.find("settings");
    const nlohmann::json& s = inner != data.end() && inner->is_object() ? *inner : data;
    if (const auto v = s.find("rootSlpPath"); v != s.end() && v->is_string() && !v->get<std::string>().empty()) roots.push_back(fs::u8path(v->get<std::string>()));
  }
  if (const char* home = std::getenv("HOME")) roots.push_back(fs::path(home) / "Slippi");
  return roots;
}
void refresh_replays() {
  if (g_replay_scanning.exchange(true)) return;
  std::thread([] {
    std::vector<fs::path> files;
    std::set<std::string> seen;
    for (const auto& root : replay_roots()) {
      std::error_code ec;
      if (!fs::is_directory(root, ec)) continue;
      for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec) || (it->path().extension() != ".slp" && it->path().extension() != ".slpz")) continue;
        const auto canon = fs::weakly_canonical(it->path(), ec).string();
        if (seen.insert(canon).second) files.push_back(it->path());
      }
    }
    {
      // Newest game first by when it was played (launcher::replay::game_time), not the file's time.
      std::vector<std::pair<long long, size_t>> order;
      order.reserve(files.size());
      for (size_t i = 0; i < files.size(); ++i) {
        std::error_code ec;
        order.emplace_back(launcher::replay::game_time(files[i], fs::last_write_time(files[i], ec)), i);
      }
      std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
      std::vector<fs::path> sorted;
      sorted.reserve(files.size());
      for (const auto& o : order) sorted.push_back(std::move(files[o.second]));
      files.swap(sorted);
    }
    if (files.size() > 2000) files.resize(2000);
    {
      std::error_code ec;
      if (!g_replay_browsed.empty() && fs::is_regular_file(g_replay_browsed, ec) &&
          std::find(files.begin(), files.end(), g_replay_browsed) == files.end())
        files.insert(files.begin(), g_replay_browsed);
    }
    std::map<std::string, launcher::replay::Info> info;
    for (const auto& f : files) info[f.string()] = launcher::replay::inspect(f);
    std::lock_guard<std::mutex> lock(g_replay_mutex);
    g_replay_files = std::move(files);
    g_replay_info = std::move(info);
    g_replay_scanning.store(false);
    core::wake();
  }).detach();
}
fs::path live_spectate_folder() {
  for (const auto& root : ::slippi::account::launcher_roots()) {
    std::ifstream input(root / "Settings", std::ios::binary);
    if (!input) continue;
    const auto data = nlohmann::json::parse(input, nullptr, false);
    if (!data.is_object()) continue;
    const auto inner = data.find("settings");
    const nlohmann::json& s = inner != data.end() && inner->is_object() ? *inner : data;
    if (const auto v = s.find("spectateSlpPath"); v != s.end() && v->is_string() && !v->get<std::string>().empty()) return fs::u8path(v->get<std::string>());
    if (const auto v = s.find("rootSlpPath"); v != s.end() && v->is_string() && !v->get<std::string>().empty()) return fs::u8path(v->get<std::string>()) / "Spectate";
  }
  const char* home = std::getenv("HOME");
  return home ? fs::path(home) / "Slippi" / "Spectate" : fs::path();
}
enum class ReplayStart { Started, Skipped, Failed };
ReplayStart replay_start(const fs::path& file, const std::vector<std::string>& extra = {}) {
  if (playing()) { status("Close the running game before opening a replay."); return ReplayStart::Failed; }
  std::string why;
  if (g_iso.empty() || !verify_iso(g_iso, &why)) { status("Choose your Melee disc image on the Play page first."); return ReplayStart::Failed; }
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) { status(file.filename().string() + " is no longer there."); return ReplayStart::Skipped; }
  const auto info = launcher::replay::inspect(file);
  if (info.valid && info.stage_id > 85) { status("This replay was recorded with a mod (stage " + std::to_string(info.stage_id) + " is not in the standard game). It needs that mod to play."); return ReplayStart::Skipped; }
  auto a = base_args();
  std::string sys = release_dir() + "/SysPlayback";
  if (!file_exists(sys + "/codehandler.bin")) sys = release_dir() + "/Sys";
  a.insert(a.end(), {"--sys-dir", sys, "--replay", file.string()});
  if (g_replay_as_played && file_exists(fs::path(file).replace_extension(".trace").string())) a.push_back("--as-experienced");   // Game_X.trace, as the game writes it
  a.insert(a.end(), extra.begin(), extra.end());
  if (!start_process(a)) return ReplayStart::Failed;
  g_replay_active = true;
  status("Watching " + file.filename().string());
  return ReplayStart::Started;
}
// The queue, as Windows words it: "Watching 2 of 5: <file>", then "Queue finished." with what was skipped.
int g_replay_skipped = 0;
std::string g_replay_skip_reason;
bool replay_queue_next() {
  if (g_replay_play_at == 0) { g_replay_skipped = 0; g_replay_skip_reason.clear(); }
  while (g_replay_play_at < g_replay_playing.size()) {
    const size_t at = g_replay_play_at++;
    const auto r = replay_start(g_replay_playing[at]);
    if (r == ReplayStart::Started) {
      if (g_replay_playing.size() > 1)
        status("Watching " + std::to_string(at + 1) + " of " + std::to_string(g_replay_playing.size()) + ": " +
               g_replay_playing[at].filename().string());
      return true;
    }
    if (r == ReplayStart::Failed) { g_replay_playing.clear(); return false; }
    ++g_replay_skipped;
    g_replay_skip_reason = status_text();
  }
  status(g_replay_skipped ? "Queue finished. Skipped " + std::to_string(g_replay_skipped) + ": " + g_replay_skip_reason
                          : std::string("Queue finished."));
  g_replay_playing.clear();
  return false;
}

// Replays page > Export video (video_export.h). Two steps: the game plays the replay into a work folder
// (--output-directory: framedump0.avi and dspdump.wav), then `melee_source --mux-video` joins them into the MP4 on a
// worker thread. The work folder is removed either way; only the finished MP4 is left.
struct VideoExport {
  std::string replay, out, work;
  bool rendering = false;
  bool cancelled = false;    // Cancel video export: the hidden game was stopped on purpose
  std::atomic<bool> muxing{false};
  std::atomic<int> percent{0};
  std::mutex mutex;
  std::string result;        // the mux step's outcome, for the status line (set by the worker)
  bool result_ready = false;
};
VideoExport g_export;

// ~/Videos/Melee Unlocked when the desktop has a Videos folder, else a Videos folder beside the replays.
fs::path video_export_folder() {
  std::error_code ec;
#ifdef __APPLE__
  const char* videos = "Movies";   // the Mac's own videos folder
#else
  const char* videos = "Videos";
#endif
  if (const char* home = std::getenv("HOME"); home && *home && fs::is_directory(fs::path(home) / videos, ec))
    return fs::path(home) / videos / "Melee Unlocked";
  return fs::u8path(replay_dir()) / "Videos";
}

void video_export_start(const fs::path& file) {
  if (g_export.rendering || g_export.muxing.load()) { status("A video is already being exported."); return; }
  std::error_code ec;
  const fs::path folder = video_export_folder();
  fs::create_directories(folder, ec);
  fs::path out = folder / (file.stem().string() + ".mp4");
  for (int n = 2; fs::exists(out, ec); ++n) out = folder / (file.stem().string() + " (" + std::to_string(n) + ").mp4");
  const fs::path work = fs::path(g_dir) / "VideoExport";
  fs::remove_all(work, ec);
  fs::create_directories(work, ec);
  g_export.replay = file.filename().string();
  g_export.out = out.string();
  g_export.work = work.string();
  g_export.cancelled = false;
  g_replay_playing.clear();
  if (replay_start(file, {"--output-directory", work.string(), "--dump-unpaced", "--volume", "0"}) != ReplayStart::Started) {
    fs::remove_all(work, ec);
    return;
  }
  g_export.rendering = true;
  status("Exporting " + g_export.replay + ": the replay plays once, out of sight and as fast as your PC can draw it. "
         "Right-click a replay to cancel.");
}

// The game has ended while exporting: join the files, or clean up after a stop.
void video_export_game_ended(int code) {
  g_export.rendering = false;
  if (g_export.cancelled) code = 4;
  std::error_code ec;
  if (code != 0) {
    fs::remove_all(g_export.work, ec);
    status(code == 4 ? "Video export cancelled." : "Video export stopped: the replay ended with an error. Check melee_port.log.");
    return;
  }
  g_export.muxing = true;
  g_export.percent = 0;
  status("Saving the video of " + g_export.replay + "...");
  std::thread([exe = game_exe(), work = g_export.work, out = g_export.out, dir = g_dir] {
    std::string result;
    int pipe_fd[2] = {-1, -1};
    if (pipe(pipe_fd) != 0) pipe_fd[0] = pipe_fd[1] = -1;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addchdir_np(&actions, dir.c_str());
    if (pipe_fd[1] >= 0) {
      posix_spawn_file_actions_adddup2(&actions, pipe_fd[1], 1);
      posix_spawn_file_actions_adddup2(&actions, pipe_fd[1], 2);
      posix_spawn_file_actions_addclose(&actions, pipe_fd[0]);
    }
    std::vector<std::string> argv_store = {exe, "--mux-video", work, out};
    std::vector<char*> argv;
    for (auto& a : argv_store) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int spawned = posix_spawn(&pid, exe.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (pipe_fd[1] >= 0) close(pipe_fd[1]);
    std::string last_error;
    if (spawned == 0 && pipe_fd[0] >= 0) {
      // "[MUX] done total" progress lines; anything else is kept as the reason when it fails.
      std::string line;
      char buffer[512];
      ssize_t n;
      while ((n = read(pipe_fd[0], buffer, sizeof buffer)) > 0)
        for (ssize_t i = 0; i < n; ++i) {
          if (buffer[i] != '\n') { line += buffer[i]; continue; }
          unsigned long done = 0, total = 0;
          if (std::sscanf(line.c_str(), "[MUX] %lu %lu", &done, &total) == 2 && total) {
            g_export.percent = int(done * 100 / total);
            core::wake();
          } else if (line.rfind("video export: ", 0) == 0) {
            last_error = line.substr(14);
          }
          line.clear();
        }
    }
    if (pipe_fd[0] >= 0) close(pipe_fd[0]);
    int st = 0;
    const bool ok = spawned == 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    std::error_code ec;
    fs::remove_all(work, ec);
    if (ok) result = "Video saved: " + out;
    else result = "The video could not be saved" + (last_error.empty() ? std::string(".") : ": " + last_error + ".");
    {
      std::lock_guard<std::mutex> lock(g_export.mutex);
      g_export.result = result;
      g_export.result_ready = true;
    }
    g_export.muxing = false;
    core::wake();
  }).detach();
}

void video_export_tick() {
  if (g_export.muxing.load()) {
    status("Saving the video of " + g_export.replay + ": " + std::to_string(g_export.percent.load()) + "%");
    return;
  }
  std::lock_guard<std::mutex> lock(g_export.mutex);
  if (!g_export.result_ready) return;
  g_export.result_ready = false;
  status(g_export.result);
}

// Delete to the trash: gio (the desktop's own, any drive), else the freedesktop trash in the home folder (same drive
// only, as the spec allows). A replay is never removed outright.
std::string trash_url_path(const std::string& p) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : p) {
    if (std::isalnum(c) || c == '/' || c == '.' || c == '-' || c == '_' || c == '~') out += char(c);
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}
bool trash_file(const fs::path& file, std::string* why) {
  std::error_code ec;
  const fs::path abs = fs::absolute(file, ec);
#ifdef __APPLE__
  // The Mac's Trash as Finder does it (Put Back works). Test runs keep to their own HOME's .Trash instead, so a test
  // never fills the owner's Trash.
  if (!std::getenv("MELEE_LAUNCHER_TEST")) return mac_desktop::trash(abs.string(), why);
  if (const char* home = std::getenv("HOME"); home && *home) {
    const fs::path bin = fs::path(home) / ".Trash";
    std::string name = abs.filename().string();
    for (int n = 2; fs::exists(bin / name, ec); ++n) name = abs.stem().string() + " " + std::to_string(n) + abs.extension().string();
    fs::rename(abs, bin / name, ec);
    if (!ec) return true;
  }
  if (why) *why = "it could not be moved to the Trash";
  return false;
#endif
  {
    std::vector<char*> args{const_cast<char*>("gio"), const_cast<char*>("trash"), const_cast<char*>(abs.c_str()), nullptr};
    pid_t pid = 0;
    if (posix_spawnp(&pid, "gio", nullptr, nullptr, args.data(), environ) == 0) {
      int st = 0;
      waitpid(pid, &st, 0);
      if (WIFEXITED(st) && WEXITSTATUS(st) == 0 && !fs::exists(abs, ec)) return true;
    }
  }
  const char* xdg = std::getenv("XDG_DATA_HOME");
  const char* home = std::getenv("HOME");
  const fs::path data = xdg && *xdg ? fs::path(xdg) : home ? fs::path(home) / ".local" / "share" : fs::path();
  if (data.empty()) { if (why) *why = "there is no trash folder"; return false; }
  const fs::path files = data / "Trash" / "files", info = data / "Trash" / "info";
  fs::create_directories(files, ec);
  fs::create_directories(info, ec);
  std::string name = abs.filename().string();
  for (int n = 2; fs::exists(files / name, ec) || fs::exists(info / (name + ".trashinfo"), ec); ++n)
    name = abs.stem().string() + "." + std::to_string(n) + abs.extension().string();
  char when[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", std::localtime(&now));
  { std::ofstream(info / (name + ".trashinfo")) << "[Trash Info]\nPath=" << trash_url_path(abs.string()) << "\nDeletionDate=" << when << "\n"; }
  fs::rename(abs, files / name, ec);
  if (ec) {
    fs::remove(info / (name + ".trashinfo"), ec);
    if (why) *why = "it is on another drive than the trash";
    return false;
  }
  return true;
}

// Compress all / Uncompress all.
std::atomic<bool> g_batch_running{false}, g_batch_cancel{false}, g_batch_compress{true};
std::atomic<int> g_batch_done{0}, g_batch_total{0}, g_batch_failed{0};
void replay_batch(bool compress) {
  if (g_batch_running.exchange(true)) return;
  g_batch_cancel = false;
  g_batch_compress = compress;
  g_batch_done = g_batch_failed = 0;
  std::vector<fs::path> todo;
  {
    std::lock_guard<std::mutex> lock(g_replay_mutex);
    for (const auto& f : g_replay_files)
      if (f.extension() == (compress ? ".slp" : ".slpz")) todo.push_back(f);
  }
  g_batch_total = int(todo.size());
  core::wake();
  std::thread([todo, compress] {
    for (const auto& f : todo) {
      if (g_batch_cancel) break;
      const std::string out = compress ? slpz::compress_file(f.string()) : slpz::decompress_file(f.string());
      if (out.empty()) ++g_batch_failed;
      ++g_batch_done;
      core::wake();
    }
    const int done = g_batch_done, failed = g_batch_failed;
    status(std::string(compress ? "Compressed " : "Uncompressed ") + std::to_string(done - failed) + " replays" +
           (failed ? " (" + std::to_string(failed) + " could not be changed: still being written, or damaged)" : "") +
           (g_batch_cancel ? ". Stopped." : "."));
    g_batch_running = false;
    refresh_replays();
  }).detach();
}

// Stats, read away from the UI thread.
std::mutex g_stats_mutex;
std::string g_stats_path;
launcher::replay::Info g_stats_info;
launcher::trace::Overview g_stats_trace;
std::atomic<bool> g_stats_loading{false};
std::atomic<int> g_stats_request{0};
void load_stats(const std::string& path) {
  const int request = ++g_stats_request;
  { std::lock_guard<std::mutex> lock(g_stats_mutex); g_stats_path = path; g_stats_info = {}; g_stats_trace = {}; }
  g_stats_loading = true;
  std::thread([path, request] {
    auto info = launcher::replay::inspect(fs::u8path(path), true);
    auto trace = launcher::trace::load(fs::u8path(path));
    std::lock_guard<std::mutex> lock(g_stats_mutex);
    if (request != g_stats_request) return;   // another replay was opened meanwhile
    g_stats_info = std::move(info);
    g_stats_trace = std::move(trace);
    g_stats_loading = false;
    core::wake();
  }).detach();
}
void live_tick() {
  if (!g_live_watch || playing()) return;
  static auto last = std::chrono::steady_clock::now();
  if (std::chrono::steady_clock::now() - last < std::chrono::seconds(1)) return;
  last = std::chrono::steady_clock::now();
  const auto folder = live_spectate_folder();
  std::error_code ec;
  if (folder.empty() || !fs::is_directory(folder, ec)) return;
  fs::path newest; fs::file_time_type newest_time{};
  for (const auto& e : fs::directory_iterator(folder, ec)) {
    if (ec || !e.is_regular_file(ec) || e.path().extension() != ".slp" || g_live_seen.count(e.path().string())) continue;
    const auto t = e.last_write_time(ec);
    if (!ec && (newest.empty() || t > newest_time)) { newest = e.path(); newest_time = t; }
  }
  if (newest.empty()) return;
  g_live_seen.insert(newest.string());
  if (replay_start(newest) == ReplayStart::Started) status("Watching live: " + newest.filename().string());
}
void live_toggle() {
  if (!g_live_watch && playing()) { status("Close the running game before watching live."); return; }
  g_live_watch = !g_live_watch;
  g_live_seen.clear();
  if (g_live_watch) {
    const auto folder = live_spectate_folder();
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    if (!folder.empty() && fs::is_directory(folder, ec))
      for (const auto& e : fs::directory_iterator(folder, ec))
        if (!ec && e.path().extension() == ".slp" && now - e.last_write_time(ec) > std::chrono::seconds(10)) g_live_seen.insert(e.path().string());
    status("Waiting for a live game: in the Slippi Launcher, open Spectate and watch a broadcast. It plays here.");
  } else status("Stopped watching live.");
}

// ---------------------------------------------------------------------------- crash reports
// The same relay and zip as the Windows launcher's "Send logs".
// The relay names the engine only for its exact names ("Source Port"): the Mac sends that, and says it is a Mac
// in X-MU-Platform. Linux keeps its own header text.
#ifdef __APPLE__
constexpr const char* kReportPlatform = "X-MU-Platform: macos";
constexpr const char* kReportEngine = "X-MU-Engine: Source Port";
#else
constexpr const char* kReportPlatform = "X-MU-Platform: linux";
constexpr const char* kReportEngine = "X-MU-Engine: Source Port (Linux)";
#endif
constexpr const char* kCrashRelayUrl = "https://melee-crash-relay.firescribe-share-worker.workers.dev/report";
std::atomic<bool> g_sending{false};
std::string g_crash_offer;   // non-empty: a crash report is waiting for the player's answer
bool crash_newer_than_launch() {
  std::error_code ec;
  const auto path = fs::path(game_files_dir()) / "melee_port_crash.txt";
  if (!fs::exists(path, ec)) return false;
  const auto t = fs::last_write_time(path, ec);
  const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
  return sys > g_launch_time;
}
// What the Windows launcher tells the relay in headers (launcher_crash.inl post): without them every Linux
// report read "Engine: unknown" and carried no crash line or note (1.0.2 reports).
std::string header_safe(const std::string& text, size_t max) {
  std::string out;
  for (unsigned char c : text.substr(0, max)) out += (c >= 0x20 && c < 0x7F) ? (char)c : ' ';
  return out;
}
std::string url_encoded(const std::string& text) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : text) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}
void send_report(const std::string& note) {
  if (g_sending.exchange(true)) return;
  // Beta: new lobby system: the note carries the mark (the relay posts it as text), the header says it too.
  std::thread([note = launcher::beta::mark_note(g_lobby_beta, note)] {
    auto files = launcher::crash::collect(game_files_dir(), g_dir);
    // A crash file from another version is an old crash, not this one: it went out with every later report
    // (a 0.9.12 crash sent as 1.0.2's). Its first line names the version it came from.
    std::string where;
    for (auto it = files.begin(); it != files.end(); ++it) {
      if (it->first != "melee_port_crash.txt") continue;
      const std::string text(it->second.begin(), it->second.end());
      const std::string first = text.substr(0, text.find('\n'));
      if (first.find(std::string("version ") + MELEE_PORT_VERSION) == std::string::npos) { files.erase(it); break; }
      where = first;
      break;
    }
    if (!note.empty()) files.emplace_back("note.txt", std::vector<uint8_t>(note.begin(), note.end()));
    const auto zip = launcher::crash::capped_zip(files);
    std::string body;
    // libcurl through the command-line tool keeps this file free of another library.
    const std::string tmp = g_dir + "/melee_crash_report.zip";
    launcher::crash::save_report(tmp, (const char*)zip.data(), zip.size());
    const std::string answer = run_capture({"curl", "-sS", "-o", "/dev/null", "-w", "%{http_code}", "-X", "POST",
        "-H", "Content-Type: application/zip", "-H", std::string("X-MU-Version: ") + MELEE_PORT_VERSION, "-H", kReportPlatform,
        "-H", kReportEngine, "-H", std::string("X-MU-Kind: ") + (where.empty() ? "logs" : "crash"),
        "-H", "X-MU-Crash: " + header_safe(where, 300), "-H", "X-MU-Note: " + url_encoded(note.substr(0, 2000)),
        "-H", g_lobby_beta ? launcher::beta::kReportHeader : "X-MU-Beta: off",
        "--data-binary", "@" + tmp, kCrashRelayUrl});
    if (answer == "200") status("Report sent. Thank you.");
    else if (answer == "429") status("A report was sent from this PC a moment ago; try again in two minutes.");
    else status("The report could not be sent (" + (answer.empty() ? std::string("no connection") : "HTTP " + answer) + "). It is saved as melee_crash_report.zip in the game folder.");
    g_sending.store(false);
  }).detach();
}

// ---------------------------------------------------------------------------- mods
struct ModDisc { fs::path path; std::string kind; };
std::vector<ModDisc> g_mods;
void refresh_mods() {
  g_mods.clear();
  std::error_code ec;
  for (const auto& [sub, kind] : {std::pair<const char*, const char*>{"Mods/Discs", "disc"}, {"Mods/Saves", "te"}}) {
    const fs::path dir = fs::path(g_dir) / sub;
    fs::create_directories(dir, ec);
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      if (ec || !e.is_regular_file(ec)) continue;
      std::string ext = e.path().extension().string();
      for (char& c : ext) c = (char)std::tolower((unsigned char)c);
      if ((std::string(kind) == "disc" && (ext == ".iso" || ext == ".gcm")) || (std::string(kind) == "te" && ext == ".gci"))
        g_mods.push_back({e.path(), kind});
    }
  }
}
// Dolphin's RVZ/WIA images: unpacked once, on a thread, to the full ISO they were made from.
struct Unpack {
  std::thread worker;
  std::atomic<int> percent{0};
  std::atomic<bool> done{false};
  bool ok = false, game = false;
  std::string error;
  fs::path out;
};
std::unique_ptr<Unpack> g_unpack;
bool g_iso_changed = false;   // the Play page copies g_iso into its text box again
bool compressed_disc(const std::string& path) { return disc_rvz::detect(fs::path(path)) != disc_rvz::Format::NotCompressed; }
void start_unpack(const fs::path& src, const fs::path& out, bool game) {
  if (g_unpack) { status("Already unpacking a disc image."); return; }
  g_unpack = std::make_unique<Unpack>();
  g_unpack->out = out; g_unpack->game = game;
  status("Unpacking " + src.filename().string() + " to a full ISO...");
  Unpack* u = g_unpack.get();
  u->worker = std::thread([u, src] {
    u->ok = disc_rvz::convert(src, u->out, [u](uint64_t done, uint64_t total) {
      u->percent = total ? (int)(done * 100 / total) : 0; return true; }, &u->error);
    u->done = true;
    core::wake();
  });
}
void refresh_mods();
void poll_unpack() {
  if (!g_unpack || !g_unpack->done) return;
  g_unpack->worker.join();
  if (!g_unpack->ok) status(g_unpack->error);
  else if (g_unpack->game) { g_iso = g_unpack->out.string(); g_iso_changed = true; save_ini(); status("Unpacked to " + g_iso); }
  else { refresh_mods(); status("Unpacked and added " + g_unpack->out.filename().string()); }
  g_unpack.reset();
}
// The Linux launcher's older sign-in by code (launcher_yougame's codeflow, ~/.config/melee-unlocked/yougame-signin)
// moves once to the lobby's sign-in (launcher_yglobby, $XDG_DATA_HOME/Melee Unlocked/yougame-signin.bin, the folder
// owner-only), so a player who signed in before stays signed in. Only for YouGame itself, never another site.
void move_codeflow_signin() {
  if (launcher::yougame::site_url().find("://yougame.co") == std::string::npos) return;
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  if (!home || !*home) return;
  const fs::path old = (xdg && *xdg ? fs::path(xdg) : fs::path(home) / ".config") / "melee-unlocked" / "yougame-signin";
  const char* data = std::getenv("XDG_DATA_HOME");
  const fs::path folder = (data && *data == '/' ? fs::path(data) : fs::path(home) / ".local/share") / "Melee Unlocked";
  const fs::path now = folder / "yougame-signin.bin";
  std::error_code ec;
  if (!fs::exists(old, ec)) return;
  if (!fs::exists(now, ec)) {
    std::string refresh;
    { std::ifstream in(old, std::ios::binary); std::getline(in, refresh); }
    if (refresh.empty()) return;
    fs::create_directories(folder, ec);
    fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace, ec);
    const fs::path staged = folder / "yougame-signin.bin.tmp";
    { std::ofstream out(staged, std::ios::binary | std::ios::trunc); out << refresh; if (!out) return; }
    fs::permissions(staged, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
    fs::rename(staged, now, ec);
    if (ec) { fs::remove(staged, ec); return; }
  }
  fs::remove(old, ec);   // one refresher only: two would spend each other's refresh token
}
std::string ini_extra(const std::string& key) {
  for (const std::string& line : g_ini_unknown)
    if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == '=') return line.substr(key.size() + 1);
  return {};
}
void set_ini_extra(const std::string& key, const std::string& value) {
  bool done = false;
  for (auto it = g_ini_unknown.begin(); it != g_ini_unknown.end();) {
    if (it->size() > key.size() && it->compare(0, key.size(), key) == 0 && (*it)[key.size()] == '=') {
      if (value.empty() || done) { it = g_ini_unknown.erase(it); continue; }
      *it = key + "=" + value;
      done = true;
    }
    ++it;
  }
  if (!done && !value.empty()) g_ini_unknown.push_back(key + "=" + value);
  save_ini();
}
void set_game_disc(const std::string& iso) {
  g_iso = iso;
  g_iso_changed = true;
  save_ini();
  core::wake();
}
void wake() { core::wake(); }
void play_mod(const ModDisc& mod) {
  play({mod.kind == "te" ? "--mod-gci" : "--mod-iso", mod.path.string(), "--card-dir", g_dir + "/User/GC/Mods/" + mod.path.stem().string()});
}

// YouGame: the account line, Connect (email sign-in, sent only to YouGame) or Disconnect, and Open
// YouGame (the Melee Unlocked page on the YouGame site, in the browser).
std::atomic<bool> g_yg_save{false};
std::atomic<bool> g_yg_busy{false};
std::atomic<bool> g_yg_restoring{false};   // the saved sign-in is being checked at start-up
std::mutex g_yg_mutex;
std::string g_yg_status;
launcher::room_snapshot::Lobby current_game_friends_room() {
  const fs::path path = fs::path(g_dir) / "User" / "lobby-now.json";
  std::error_code ec;
  const auto age = fs::file_time_type::clock::now() - fs::last_write_time(path, ec);
  if (ec || age >= std::chrono::seconds(10)) return {};
  std::ifstream input(path);
  return input ? launcher::room_snapshot::parse(nlohmann::json::parse(input, nullptr, false))
               : launcher::room_snapshot::Lobby{};
}
std::mutex g_friends_rooms_mutex;
std::vector<launcher::room_directory::Listing> g_friends_rooms;
std::string g_friends_rooms_status;
std::atomic<bool> g_friends_rooms_loading{false};
std::chrono::steady_clock::time_point g_friends_rooms_last_refresh{};
void refresh_friends_rooms(std::chrono::seconds max_age = std::chrono::seconds(0)) {
  {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(g_friends_rooms_mutex);
    if (g_friends_rooms_last_refresh.time_since_epoch().count() != 0 &&
        now - g_friends_rooms_last_refresh < max_age) return;
    if (g_friends_rooms_loading.exchange(true)) return;
    g_friends_rooms_last_refresh = now;
  }
  std::thread([] {
    std::string body;
    const int status = launcher::yougame::site_public_get(
        "/api/games/melee-unlocked/social?part=rooms", &body);
    const nlohmann::json answer = status == 200 ? nlohmann::json::parse(body, nullptr, false) : nlohmann::json();
    std::vector<launcher::room_directory::Listing> rooms;
    std::string message;
    const bool valid_list = answer.is_object() && answer.count("rooms") && answer["rooms"].is_array();
    if (valid_list) {
      rooms = launcher::room_directory::parse(answer["rooms"]);
      message = rooms.empty() ? "No public Friends rooms are open." : std::to_string(rooms.size()) + " public Friends rooms.";
    } else {
      message = status == 0 ? "YouGame did not answer. Check your connection and refresh." : status == 200 ?
                "YouGame returned an invalid public room list." :
                "YouGame could not load the public rooms (HTTP " + std::to_string(status) + ").";
    }
    {
      std::lock_guard<std::mutex> lock(g_friends_rooms_mutex);
      if (valid_list) g_friends_rooms = std::move(rooms);
      g_friends_rooms_status = std::move(message);
    }
    g_friends_rooms_loading.store(false);
    core::wake();
  }).detach();
}

bool hand_friends_room_to_game(bool join, const std::string& code, int seats, bool public_room, const std::string& pass_hex) {
  if (join && !::yougame::friends_room_contract::valid_join(code, seats)) return false;
  const fs::path user_dir = fs::path(g_dir) / "User";
  std::error_code ec;
  fs::create_directories(user_dir, ec);
  if (ec) return false;
  const fs::path pending = user_dir / "open-request.json";
  const fs::path temporary = user_dir / "open-request.json.tmp";
  nlohmann::json request{{"action", join ? "friends-join" : "friends-create"},
                         {"at", (long long)std::time(nullptr)}};
  if (join) { request["room"] = code; request["seats"] = seats; request["pass"] = pass_hex; }   // pass: 1.0.72, hex
  else request["public"] = public_room;
  {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output << request.dump() << '\n';
    output.close();
    if (!output) { fs::remove(temporary, ec); return false; }
  }
  fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write,
                  fs::perm_options::replace, ec);
  if (ec) { fs::remove(temporary, ec); return false; }
  fs::rename(temporary, pending, ec);
  if (ec) { fs::remove(temporary, ec); return false; }
  return true;
}

void start_friends_room(bool join, const std::string& code = {}, int seats = 4, bool public_room = false) {
  if (!launcher::yougame::account().signed_in) {
    status("Connect YouGame on the Play page before opening or joining a Friends room.");
    return;
  }
  if (playing()) {
    if (!hand_friends_room_to_game(join, code, seats, public_room)) {
      status("The room request could not be sent to the running game.");
      return;
    }
    status("Room request sent to the running game.");
    return;
  }
  if (join) play({"--join-friends-room", code, std::to_string(seats)});
  else play({"--create-friends-room", public_room ? "public" : "private"});
}

using FriendsWatchItem = launcher::watch_directory::Match;
std::mutex g_watch_list_mutex;
std::string g_watch_account;
std::vector<FriendsWatchItem> g_watch_matches;
std::chrono::steady_clock::time_point g_watch_next{};
bool g_watch_loading = false;
bool g_watch_failed = false;
bool g_update_prompted = false;   // the one yes/no per launch, as on Windows (refresh_updater)
// --update: the same update without a window (a terminal, Steam Game Mode, a machine over SSH). Asks GitHub; with
// a newer release, installs it the way the button does and restarts what was started (this command again, which
// then finds itself up to date). Exit 0 when up to date or handing over to update.sh, 1 when it could not.
int update_from_command_line() {
  using host::updater::State;
  std::string shown;
  const auto say = [&] {
    const std::string m = host::updater::message();
    if (!m.empty() && m != shown) { std::printf("%s\n", m.c_str()); std::fflush(stdout); shown = m; }
  };
  host::updater::check(MELEE_PORT_VERSION);
  while (host::updater::state() == State::Checking) { say(); std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
  say();
  if (host::updater::state() != State::UpdateAvailable) {
    const bool current = host::updater::state() == State::UpToDate;
    host::updater::shutdown();
    return current ? 0 : 1;
  }
  host::updater::download_and_install();
  while (host::updater::state() == State::Downloading && !host::g_exit_requested.load()) {
    say(); std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  host::updater::shutdown();
  say();
  if (!host::g_exit_requested.load()) return 1;
  std::printf("Installing Melee Unlocked %s: it starts again when the files are in place.\n", host::updater::latest_version().c_str());
  return 0;
}
}  // namespace core::internal

// ============================================================================ the public API (launcher_core.h)
namespace core {
namespace in = internal;
namespace {
std::mutex g_wake_mutex;
std::function<void()> g_wake;
bool g_basic_init = false;
// What every start does first, window or not: the folder, the log, launcher.ini.
void basic_init() {
  if (g_basic_init) return;
  g_basic_init = true;
  if (in::g_dir.empty()) in::g_dir = in::exe_dir();
  host::g_log = std::fopen((in::g_dir + "/launcher.log").c_str(), "w");
  in::load_ini();
}
std::string lower(std::string text) {
  for (char& c : text) c = (char)std::tolower((unsigned char)c);
  return text;
}
}  // namespace

const char* version() { return MELEE_PORT_VERSION; }

void set_wake(std::function<void()> wake) {
  std::lock_guard<std::mutex> lock(g_wake_mutex);
  g_wake = std::move(wake);
}
void wake() {
  std::function<void()> w;
  { std::lock_guard<std::mutex> lock(g_wake_mutex); w = g_wake; }
  if (w) w();
}

std::optional<int> run_cli(int argc, char** argv) {
  if (argc <= 1) return std::nullopt;
  const bool update = std::strcmp(argv[1], "--update") == 0, quick_play = std::strcmp(argv[1], "--play") == 0;
  if (!update && !quick_play) return std::nullopt;
  basic_init();
  if (update) return in::update_from_command_line();
  // Steam Game Mode: open the game directly with the saved ISO, CPU compatibility choice,
  // controller/card paths and replay preference, without creating a launcher window.
  std::vector<std::string> extra;
  std::string mod_name;
  for (int i = 2; i < argc; ++i) {
    if (std::strcmp(argv[i], "--iso") == 0) {
      if (++i == argc) { std::fprintf(stderr, "--iso requires a disc path\n"); return 2; }
      in::g_iso = fs::absolute(fs::u8path(argv[i])).string();
    } else if (std::strcmp(argv[i], "--mod") == 0) {
      if (++i == argc) { std::fprintf(stderr, "--mod requires the name of an installed mod\n"); return 2; }
      mod_name = argv[i];
    } else extra.push_back(argv[i]);
  }
  // --play --mod <name>: straight into an installed mod (a disc in Mods/Discs or a save in Mods/Saves),
  // as its Play button on the Mods page starts it. The name is the file's name without the extension,
  // or any part of it, upper or lower case ("akaneia" finds Akaneia.iso).
  if (!mod_name.empty()) {
    const std::optional<mods::Mod> found = mods::find(mod_name);
    if (!found) {
      std::fprintf(stderr, "No installed mod is named \"%s\". Installed:\n", mod_name.c_str());
      for (const in::ModDisc& m : in::g_mods) std::fprintf(stderr, "  %s\n", m.path.stem().string().c_str());
      if (in::g_mods.empty()) std::fprintf(stderr, "  (none: get one on the launcher's Mods page, or put its .iso in Mods/Discs)\n");
      return 2;
    }
    extra.insert(extra.begin(), {found->kind == "te" ? "--mod-gci" : "--mod-iso", found->path, "--card-dir",
                                 in::g_dir + "/User/GC/Mods/" + found->stem});
  }
  if (!in::check_ready()) { std::fprintf(stderr, "%s\n", in::status_text().c_str()); return 2; }
  auto args = in::base_args();
  args.insert(args.end(), extra.begin(), extra.end());
  std::vector<char*> command;
  for (auto& arg : args) command.push_back(arg.data());
  command.push_back(nullptr);
  if (chdir(in::g_dir.c_str()) != 0) { std::perror("game folder"); return 1; }
  if (const std::string why = in::game_runnable(args[0]); !why.empty()) { std::fprintf(stderr, "%s\n", why.c_str()); return 1; }
#ifndef MELEE_YOUGAME_COMING_SOON
  // A saved launcher sign-in needs a live bridge for the entire Steam game.
  // Keep explicit YouGame app launches on their original stdio channel.
  if (!std::getenv("YOUGAME_STDIO") && !std::getenv("YOUGAME_BRIDGE")) {
    in::move_codeflow_signin();
    launcher::yougame::set_token_source([](bool force) { return in::lobby_token(force); });
    std::string why;
    if (launcher::yougame::resume_token(&why)) {
      launcher::yougame::set_lobby_view(in::lobby_view_json);
      if (launcher::yougame::start_bridge(&why)) {
        pid_t child = 0;
        if (!in::start_process(args, &child)) {
          std::fprintf(stderr, "%s\n", in::status_text().c_str());
          return 1;
        }
        int st = 0;
        while (waitpid(child, &st, 0) < 0) {
          if (errno == EINTR) continue;
          std::perror("waiting for Melee Unlocked");
          return 1;
        }
        return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
      }
      std::fprintf(stderr, "yougame: bridge did not start (%s)\n", why.c_str());
    } else if (why != "no saved sign-in by code") {
      std::fprintf(stderr, "yougame: sign-in could not be restored (%s)\n", why.c_str());
    }
  }
#endif
  // Steam quick play uses the saved beta choice just like the windowed launcher.
  // Drop inherited beta overrides when this launcher profile has the beta off.
  const int beta_env = in::g_lobby_beta ? setenv(launcher::beta::kGameEnv, "1", 1)
                                        : unsetenv(launcher::beta::kGameEnv);
  if (beta_env != 0) { std::perror("Melee Unlocked could not prepare the lobby setting"); return 1; }
  // Stage Builder's "Opponent stages", as the windowed launcher: never inherited when the switch is off.
  const int sb_env = in::g_sb_downloads ? setenv("MELEE_SB_DOWNLOADS", "1", 1) : unsetenv("MELEE_SB_DOWNLOADS");
  if (sb_env != 0) { std::perror("Melee Unlocked could not prepare the Opponent stages setting"); return 1; }
  // The extension is a separate opt-in. Keep any explicit YouGame stdio launch
  // intact, but do not inherit the desktop extension when the box is unchecked.
  const int ext_env = in::g_yg_extension ? setenv("MELEE_YOUGAME_EXTENSION", "1", 1)
                                         : unsetenv("MELEE_YOUGAME_EXTENSION");
  if (ext_env != 0) { std::perror("Melee Unlocked could not prepare the extension setting"); return 1; }
  // Replacing this process lets Steam track the game and receive its real exit status.
  execv(command[0], command.data());
  std::perror("Melee Unlocked could not start");
  return 1;
}

void init(int, char**) {
  basic_init();
  // YouGame: the bridge for the game's YouGame rows, up for the whole run. On Linux the release YouGame
  // is on cannot be fetched beside this one yet: the game says where to get it instead.
  launcher::yougame::set_on_session_change([] { in::g_yg_save = true; core::wake(); });
  launcher::yougame::set_lobby_view(in::lobby_view_json);   // the lobby beta's YouGame page in the game
#ifndef MELEE_YOUGAME_COMING_SOON
  if (std::string why; !launcher::yougame::start_bridge(&why)) std::fprintf(stderr, "yougame: bridge did not start (%s)\n", why.c_str());
  launcher::yougame::set_restart_older(in::yougame_restart_older);
  // Restore the Linux launcher's saved device-code sign-in on every start. Keep the refresh and
  // account lookup off the UI thread; the saved refresh token remains in the owner-only file.
  in::g_yg_restoring.store(true);
  std::thread([] {
    // One sign-in, as on Windows: the lobby's sign-in by code (launcher_yglobby) is the token source, so friend
    // requests, messages and chat use the same account as the game's YouGame rows.
    in::move_codeflow_signin();
    launcher::yougame::set_token_source([](bool force) { return in::lobby_token(force); });
    std::string why;
    if (launcher::yougame::resume_token(&why)) {
      in::g_yg_save.store(true);
      std::lock_guard<std::mutex> lock(in::g_yg_mutex);
      in::g_yg_status = "Connected.";
    } else if (why != "no saved sign-in by code" && why != "already connected") {
      std::lock_guard<std::mutex> lock(in::g_yg_mutex);
      in::g_yg_status = "YouGame sign-in could not be restored: " + why;
    }
    in::g_yg_restoring.store(false);
    core::wake();
  }).detach();
  // Which builds YouGame allows: when it is on an older release, get that one beside this version
  // now, so the game's offer to restart in it is ready when a player takes it.
  std::thread([exe = in::game_exe(), build = in::launch_build(in::game_exe())] {
    launcher::yougame::refresh_allowed(build.version, in::build_path(exe), in::build_path(build.library));
    const launcher::yougame::Allowed older = launcher::yougame::behind();
    if (older.version.empty()) return;
    for (int i = 0; i < 60 && host::updater::releases().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (!in::file_exists(in::yougame_older_dir(older.version) + "/melee_source"))
      host::updater::install_release(older.version, false, in::g_dir);
  }).detach();
#endif   // MELEE_YOUGAME_COMING_SOON: none of YouGame starts until it opens
  in::refresh_replays();
  in::lunar_init();
  in::refresh_mods();
  in::mods_init();
  in::yglobby_init();
#ifdef __APPLE__
  if (std::getenv("MELEE_LAUNCHER_TEST_NO_API")) return;
#endif
  host::updater::check(MELEE_PORT_VERSION);
}

TickResult tick() {
  TickResult result;
  in::mods_tick();
  in::yglobby_tick();
  // The game has ended: a queue's next replay, a crash report offer.
  if (in::g_game_done.exchange(false) && !in::start_yougame_older()) {
#ifndef __APPLE__
    in::party_game_closed();   // the party is back in the launcher: its Start works again
#endif
    const int code = in::g_game_code.load();
    if (in::crash_newer_than_launch()) in::g_crash_offer = "Melee Unlocked stopped with an error. Send the crash report to the developer?";
    if (in::g_replay_active && in::g_export.rendering) {
      in::g_replay_active = false;
      in::video_export_game_ended(code);
    } else if (in::g_replay_active) {
      in::g_replay_active = false;
      if (in::g_live_watch) {
        if (code == 4) { in::g_live_watch = false; in::status("Stopped watching live."); }
        else in::status("Live game over. Waiting for the next one.");
      } else if (!in::g_replay_playing.empty() && code == 0 && in::g_crash_offer.empty()) {
        in::replay_queue_next();
      } else {
        in::g_replay_playing.clear();
        in::status(code == 4 ? "Replay stopped." : code ? "Replay playback ended with an error. Check melee_port.log." : "Replay finished.");
      }
    } else if (code == 128 + SIGILL) {
      in::status(in::cpu_has_avx2() ? "The game stopped on an instruction this processor does not have (code 132). Send logs from Help."
                                    : "This processor has no AVX2 and the compatibility build is missing: extract the whole release archive again.");
    } else in::status(code ? "The game ended with code " + std::to_string(code) + "." : "Ready.");
    result.game_ended = true;
  }
  in::live_tick();
  in::lunar_tick();
  in::video_export_tick();
  in::lobby_tick();
  in::poll_unpack();
  if (!in::g_version_pending.empty() && host::updater::rollback_state() != host::updater::RollbackState::Downloading) {
    const std::string folder = in::g_version_pending;
    in::g_version_pending.clear();
    const std::string dir = in::g_dir + "/Versions/" + folder;
    if (host::updater::rollback_state() == host::updater::RollbackState::Ready && in::file_exists(dir + "/melee_source")) {
      in::g_active_version = folder;
      in::save_ini();
      in::status("Play starts Melee Unlocked " + folder.substr(0, folder.size() - 7) + " now. Choose version takes you back to " MELEE_PORT_VERSION ".");
    } else {
      in::status(host::updater::rollback_message());
    }
  }
  if (in::g_yg_save.exchange(false)) in::save_ini();
  return result;
}

bool busy() { return core::mods::busy() || in::playing() || in::g_batch_running || in::g_stats_loading || !in::g_version_pending.empty() || in::g_live_watch || in::g_replay_scanning || in::g_sending || in::g_unpack; }
void shutdown() {
  core::pad::set_active(false);   // the adapter reader's threads end before anything else goes
  launcher::room::shutdown();
  in::lobby_shutdown();
  in::lunar_shutdown();
#ifdef __APPLE__
  mac_sign_out::drain();
#endif
  host::updater::shutdown();
}
bool exit_requested() { return host::g_exit_requested.load(); }
bool restart_requested() { return in::g_restart_self; }
void restart_self(char** argv) {
  // The beta switch changed: the same launcher again, in the new mode.
#ifdef __APPLE__
  execv(mac_host::executable().c_str(), argv);
#else
  execv("/proc/self/exe", argv);
#endif
  std::perror("the launcher could not start again");
}
void open_path(const std::string& path_or_url) { in::open_path(path_or_url); }

// ---------------------------------------------------------------------------- status
namespace status {
void set(const std::string& text) { in::status(text); }
std::string text() { return in::status_text(); }
}  // namespace status

// ---------------------------------------------------------------------------- settings
namespace settings {
const std::string& dir() { return in::g_dir; }
void set_dir(const std::string& dir) { in::g_dir = dir; }
std::string ini_value(const std::string& key) { return in::ini_extra(key); }
void set_ini_value(const std::string& key, const std::string& value) { in::set_ini_extra(key, value); }
std::string exe_dir() { return in::exe_dir(); }
std::string ini_path() { return in::ini_path(); }
void load_ini() { in::load_ini(); }
void save_ini() { in::save_ini(); }
std::string iso() { return in::g_iso; }
void set_iso(const std::string& path) { in::g_iso = path; in::save_ini(); }
bool take_iso_changed() {
  const bool changed = in::g_iso_changed;
  in::g_iso_changed = false;
  return changed;
}
Options options() {
  Options o;
  o.save_replays = in::g_save_replays;
  o.compress_replays = in::g_compress_replays;
  o.yg_extension = in::g_yg_extension;
  o.lobby_beta = in::g_lobby_beta;
  o.sb_downloads = in::g_sb_downloads;
  o.replay_as_played = in::g_replay_as_played;
  o.replay_hide_short = in::g_replay_hide_short;
  o.replay_sort = in::g_replay_sort;
  o.replay_folder = in::g_replay_folder;
  return o;
}
void set_options(const Options& o) {
  // As the Windows launcher's version menu: saved, then the launcher starts again in that mode. Only a build that
  // offers the beta can turn it on.
  const bool beta_changed = launcher::beta::kShips && o.lobby_beta != in::g_lobby_beta;
#ifdef __APPLE__
  if (beta_changed) in::g_lobby_beta_chosen = true;
#endif
  in::g_save_replays = o.save_replays;
  in::g_compress_replays = o.compress_replays;
  in::g_yg_extension = o.yg_extension;
  if (launcher::beta::kShips) in::g_lobby_beta = o.lobby_beta;
  if (o.sb_downloads != in::g_sb_downloads) host::log("stage builder: opponent stages %s", o.sb_downloads ? "on" : "off");
  in::g_sb_downloads = o.sb_downloads;   // read by the game when it starts: no restart
  in::g_replay_as_played = o.replay_as_played;
  in::g_replay_hide_short = o.replay_hide_short;
  in::g_replay_sort = std::clamp(o.replay_sort, 0, 3);
  in::g_replay_folder = o.replay_folder;
  in::save_ini();
  if (beta_changed) {
    host::log("beta: new lobby system %s; the launcher starts again", in::g_lobby_beta ? "on" : "off");
    in::g_restart_self = true;
    host::g_exit_requested.store(true);
  }
}
void set_replay_folder(const std::string& folder) {
  in::g_replay_folder = folder == in::g_dir + "/Replays" ? std::string() : folder;
  in::save_ini();
}
bool verify_iso(const std::string& path, std::string* why) { return in::verify_iso(path, why); }
void choose_disc(const std::string& picked) {
  if (picked.empty()) return;
  if (in::compressed_disc(picked)) {
    in::start_unpack(picked, fs::path(in::g_dir) / "Disc" / fs::path(picked).stem().concat(".iso"), true);
    return;
  }
  in::g_iso = picked;
  in::g_iso_changed = true;
  in::save_ini();
}
}  // namespace settings

// ---------------------------------------------------------------------------- look
namespace look {
uint32_t skin_color() {
  if (in::g_skin_color >= 0) return (uint32_t)in::g_skin_color;
  return in::g_lobby_beta ? 0x6C5FC0u : 0x4C5FD5u;   // launcher.cpp kDefaultBetaSkinColor, kDefaultSkinColor
}
void set_skin_color(uint32_t rgb) { in::g_skin_color = (int)(rgb & 0xFFFFFF); in::save_ini(); }
#ifdef __APPLE__
bool has_skin_color() { return in::g_skin_color >= 0; }
void reset_skin_color() { in::g_skin_color = -1; in::save_ini(); }
#endif
Size skin_size() { return in::g_skin_w ? Size{in::g_skin_w, in::g_skin_h} : Size{1264, 711}; }
void set_skin_size(int w, int h) {
  if (w < 948 || h < 420 || w > 8000 || h > 5000) return;
  if (w == in::g_skin_w && h == in::g_skin_h) return;
  in::g_skin_w = w; in::g_skin_h = h; in::save_ini();
}
namespace {
Image image_of(const launcher::melee_assets::Image& im) { return Image{im.w, im.h, im.bgra}; }
std::mutex g_art_mutex;
std::string g_art_disc;   // the disc the cached art came from
std::shared_ptr<const MeleeArt> g_art;
}  // namespace
std::shared_ptr<const MeleeArt> melee_art() {
  std::lock_guard<std::mutex> lock(g_art_mutex);
  if (g_art && g_art_disc == in::g_iso) return g_art;
  launcher::melee_assets::set_disc(in::g_iso);
  auto art = std::make_shared<MeleeArt>();
  const auto& f = launcher::melee_assets::font();
  art->font_ok = f.ok;
  if (f.ok) {
    art->font_sheet = image_of(f.sheet);
    for (int i = 0; i < 128; ++i) art->glyph[i] = Glyph{f.glyph[i].index, f.glyph[i].left, f.glyph[i].right};
  }
  art->button_rim = image_of(launcher::melee_assets::button_rim());
  art->button_fill = image_of(launcher::melee_assets::button_fill());
  art->hand = image_of(launcher::melee_assets::hand());
  for (int i = 0; i < 3; ++i) art->hand_pose[i] = image_of(launcher::melee_assets::hand_pose(i));
  g_art_disc = in::g_iso;
  g_art = std::move(art);
  return g_art;
}
}  // namespace look

// ---------------------------------------------------------------------------- game
namespace game {
bool cpu_has_avx2() { return in::cpu_has_avx2(); }
std::string game_exe() { return in::game_exe(); }
bool running_anywhere(bool same_folder) {
  if (playing()) return true;
#ifdef __APPLE__
  // Other profiles may play together. Updates must wait for every profile.
  return !same_folder && mac_desktop::game_running();
#else
  std::error_code ec;
  const fs::path folder = fs::weakly_canonical(fs::path(in::g_dir), ec);
  for (const auto& e : fs::directory_iterator("/proc", ec)) {
    const std::string pid = e.path().filename().string();
    if (pid.empty() || pid.find_first_not_of("0123456789") != std::string::npos) continue;
    std::error_code rc;
    const fs::path exe = fs::read_symlink(e.path() / "exe", rc);   // only our own processes are readable
    if (rc) continue;
    const std::string name = exe.filename().string();
    if (name != "melee_source" && name != "melee_source_compat") continue;
    if (!same_folder || exe.parent_path() == folder) return true;
  }
  return false;
#endif
}
Choices choices() {
  Choices c;
  c.vanilla = in::g_vanilla.vanilla;
  c.vanilla_own_code = in::g_vanilla.own_code;
  c.cpu_build = CpuBuild(in::g_cpu_build);
  return c;
}
void set_choices(const Choices& c) {
  in::g_vanilla.vanilla = c.vanilla;
  in::g_vanilla.own_code = c.vanilla_own_code;
  in::g_cpu_build = std::clamp(int(c.cpu_build), int(launcher::CPU_AUTO), int(launcher::CPU_COMPAT));
  in::save_ini();
}
bool compat_build_present() { return in::file_exists(in::active_dir() + "/melee_" "source_compat"); }
bool playing() { return in::playing(); }
bool check_ready() { return in::check_ready(); }
void play(const std::vector<std::string>& extra) {
  if (!extra.empty()) { in::play(extra); return; }
  // The plain Play: Vanilla's flags, split on spaces (launcher_engine.h).
  std::vector<std::string> args;
  std::istringstream words(launcher::vanilla_launch_args(in::g_vanilla));
  for (std::string w; words >> w;) args.push_back(w);
  in::play(args);
}
void open_settings(const std::string& tab) { in::open_settings(tab); }
}  // namespace game

// ---------------------------------------------------------------------------- Slippi
namespace slippi {
Account account() {
  Account a;
  a.message = in::account_line(&a.ok);
  if (a.ok)
    if (auto profile = ::slippi::account::resolve(fs::path(in::g_dir) / "User" / "Slippi")) {
      a.name = ::slippi::account::text(profile.data, "displayName");
      if (a.name.empty()) a.name = "?";
      a.code = ::slippi::account::text(profile.data, "connectCode");
    }
  return a;
}
std::vector<Saved> saved() {
  std::vector<Saved> out;
  std::string current;
  if (auto profile = ::slippi::account::resolve(fs::path(in::g_dir) / "User" / "Slippi")) current = ::slippi::account::text(profile.data, "uid");
  for (const auto& a : launcher::slippi_accounts::list(in::g_dir)) out.push_back({a.uid, a.name, a.code, a.uid == current});
  return out;
}
bool has_own() { return launcher::slippi_accounts::has_own(in::g_dir); }
bool use(const std::string& uid) {
  if (in::playing()) { in::status("Close the game first: it keeps the account it started with."); return false; }
  for (const auto& a : launcher::slippi_accounts::list(in::g_dir))
    if (a.uid == uid) return launcher::slippi_accounts::use(in::g_dir, a);
  return false;
}
bool use_slippi_launcher() {
  if (in::playing()) { in::status("Close the game first: it keeps the account it started with."); return false; }
  launcher::slippi_accounts::use_slippi_launcher(in::g_dir);
  return true;
}
}  // namespace slippi

// ---------------------------------------------------------------------------- replays
namespace replays {
void refresh() { in::refresh_replays(); }
bool scanning() { return in::g_replay_scanning.load(); }
std::string replay_dir() { return in::replay_dir(); }
std::vector<Row> snapshot(const std::string& filter_text, bool hide_short, Sort sort) {
  namespace rs = launcher::replay_stats;
  const auto words = rs::search_words(filter_text);
  std::vector<Row> rows;
  std::lock_guard<std::mutex> lock(in::g_replay_mutex);
  rows.reserve(in::g_replay_files.size());
  for (size_t i = 0; i < in::g_replay_files.size(); ++i) {
    const auto& file = in::g_replay_files[i];
    const auto it = in::g_replay_info.find(file.string());
    if (it == in::g_replay_info.end()) continue;
    const auto& info = it->second;
    if (file != in::g_replay_browsed && !rs::listed(info, file.filename().string(), words, hide_short)) continue;
    const int seconds = rs::seconds(info);
    std::string players;
    std::vector<Side> sides;
    for (const auto& pl : info.players) {
      Side side;
      side.character = pl.character;
      side.costume = pl.costume;
      side.port = pl.port;
      side.name = pl.name;
      side.code = pl.code;
      side.winner = sides.size() == size_t(info.winner);
      sides.push_back(side);
    }
    for (size_t p = 0; p < info.players.size(); ++p) {
      if (p) players += "  vs  ";
      const auto& pl = info.players[p];
      players += std::string(launcher::replay::character_name(pl.character)) + (pl.code.empty() ? "" : " (" + pl.code + ")");
      if ((int)p == info.winner) players += " *";
    }
    Row row;
    row.index = i;
    row.path = file.string();
    row.file_name = file.filename().string();
    row.date = launcher::replay::display_date(info);
    row.players = std::move(players);
    row.stage = info.stage;
    row.seconds = seconds;
    row.sides = std::move(sides);
    row.compressed = file.extension() == ".slpz";
    row.frames = info.last_frame;
    row.stage_id = info.stage_id;
    row.duration = rs::duration(info);
    rows.push_back(std::move(row));
  }
  // The scan keeps newest first; the other orders are stable on top of it.
  if (sort == Sort::LeastRecent) std::reverse(rows.begin(), rows.end());
  else if (sort != Sort::MostRecent) {
    const bool longest = sort == Sort::Longest;
    std::stable_sort(rows.begin(), rows.end(), [longest](const Row& a, const Row& b) { return rs::length_before(a.frames, b.frames, longest); });
  }
  return rows;
}
size_t total() {
  std::lock_guard<std::mutex> lock(in::g_replay_mutex);
  return in::g_replay_files.size();
}
void browse(const std::string& path) {
  in::g_replay_browsed = fs::u8path(path);
  in::refresh_replays();
}
bool has_trace(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::u8path(path).replace_extension(".trace"), ec);
}
void clear_queue() { in::g_replay_queue.clear(); }
void show_in_folder(const std::string& path) {
#ifdef __APPLE__
  {
    const std::string file = fs::absolute(fs::u8path(path)).string();
    std::vector<char*> args{const_cast<char*>("/usr/bin/open"), const_cast<char*>("-R"), const_cast<char*>(file.c_str()), nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, args[0], nullptr, nullptr, args.data(), environ) == 0) std::thread([pid] { int s; waitpid(pid, &s, 0); }).detach();
    return;
  }
#endif
  // The desktop's file manager with the file selected (org.freedesktop.FileManager1), else just its folder.
  const std::string uri = "file://" + in::trash_url_path(fs::absolute(fs::u8path(path)).string());
  const std::string items = "['" + uri + "']";
  std::vector<char*> args{const_cast<char*>("gdbus"), const_cast<char*>("call"), const_cast<char*>("--session"),
                          const_cast<char*>("--dest"), const_cast<char*>("org.freedesktop.FileManager1"),
                          const_cast<char*>("--object-path"), const_cast<char*>("/org/freedesktop/FileManager1"),
                          const_cast<char*>("--method"), const_cast<char*>("org.freedesktop.FileManager1.ShowItems"),
                          const_cast<char*>(items.c_str()), const_cast<char*>(""), nullptr};
  pid_t pid = 0;
  int st = 1;
  if (posix_spawnp(&pid, "gdbus", nullptr, nullptr, args.data(), environ) == 0) waitpid(pid, &st, 0);
  if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) in::open_path(fs::u8path(path).parent_path().string());
}
bool remove(const std::string& path, std::string* why) {
  if (!in::trash_file(fs::u8path(path), why)) return false;
  // The .trace beside it goes too, as on Windows.
  std::error_code ec;
  const fs::path trace = fs::u8path(path).replace_extension(".trace");
  if (fs::is_regular_file(trace, ec)) in::trash_file(trace, nullptr);
  in::refresh_replays();
  return true;
}
bool uncompress(const std::string& path) {
  const bool ok = !slpz::decompress_file(path).empty();
  in::status(ok ? "Uncompressed " + fs::u8path(path).filename().string() + "." : "That replay could not be uncompressed.");
  in::refresh_replays();
  return ok;
}
void start_batch(bool compress) { in::replay_batch(compress); }
void cancel_batch() { in::g_batch_cancel = true; }
Batch batch() {
  Batch b;
  b.running = in::g_batch_running;
  b.compress = in::g_batch_compress;
  b.done = in::g_batch_done;
  b.total = in::g_batch_total;
  b.failed = in::g_batch_failed;
  return b;
}
void load_stats(const std::string& path) { in::load_stats(path); }
Stats stats() {
  Stats st;
  std::lock_guard<std::mutex> lock(in::g_stats_mutex);
  st.loading = in::g_stats_loading;
  st.path = in::g_stats_path;
  st.info = in::g_stats_info;
  st.trace = in::g_stats_trace;
  return st;
}
Start start(const std::string& path) {
  switch (in::replay_start(fs::path(path))) {
    case in::ReplayStart::Started: return Start::Started;
    case in::ReplayStart::Skipped: return Start::Skipped;
    default: return Start::Failed;
  }
}
std::vector<std::string> queue() {
  std::vector<std::string> out;
  for (const auto& p : in::g_replay_queue) out.push_back(p.string());
  return out;
}
bool queued(const std::string& path) {
  return std::find(in::g_replay_queue.begin(), in::g_replay_queue.end(), fs::path(path)) != in::g_replay_queue.end();
}
void toggle_queue(const std::string& path) {
  const fs::path file(path);
  auto& q = in::g_replay_queue;
  if (queued(path)) q.erase(std::remove(q.begin(), q.end(), file), q.end());
  else q.push_back(file);
}
void play_queue() {
  in::g_replay_playing = in::g_replay_queue;
  in::g_replay_play_at = 0;
  in::replay_queue_next();
}
bool live_watching() { return in::g_live_watch; }
void live_toggle() { in::live_toggle(); }
void export_video(const std::string& path) { in::video_export_start(fs::path(path)); }
bool exporting_video() { return in::g_export.rendering || in::g_export.muxing.load(); }
bool rendering_video() { return in::g_export.rendering; }
// The export's game has no window on screen to close: stop it from here.
void cancel_video_export() {
  if (!in::g_export.rendering) return;
  in::g_export.cancelled = true;
  if (const pid_t pid = in::g_game_pid.load()) kill(pid, SIGTERM);
}
std::string video_folder() { return in::video_export_folder().string(); }
}  // namespace replays

// ---------------------------------------------------------------------------- crash reports
namespace crash {
bool sending() { return in::g_sending.load(); }
void send_report(const std::string& note) { in::send_report(note); }
std::string offer() { return in::g_crash_offer; }
void clear_offer() { in::g_crash_offer.clear(); }
}  // namespace crash

// ---------------------------------------------------------------------------- mods
namespace mods {
namespace {
Mod to_mod(const in::ModDisc& m) {
  return Mod{m.path.string(), m.path.filename().string(), m.path.stem().string(), m.kind};
}
}  // namespace
std::vector<Mod> list() {
  std::vector<Mod> out;
  for (const auto& m : in::g_mods) out.push_back(to_mod(m));
  return out;
}
void refresh() { in::refresh_mods(); }
void play(const Mod& mod) { in::play_mod(in::ModDisc{fs::path(mod.path), mod.kind}); }
void add_file(const std::string& picked) {
  if (picked.empty()) return;
  if (in::compressed_disc(picked)) {
    in::start_unpack(picked, fs::path(in::g_dir) / "Mods" / "Discs" / fs::path(picked).stem().concat(".iso"), false);
    return;
  }
  const fs::path src(picked);
  const std::string ext = lower(src.extension().string());
  const fs::path dst = fs::path(in::g_dir) / "Mods" / (ext == ".gci" ? "Saves" : "Discs") / src.filename();
  std::error_code ec;
  fs::create_directories(dst.parent_path(), ec);
  fs::copy_file(src, dst, fs::copy_options::skip_existing, ec);
  in::status(ec ? "Could not copy " + src.filename().string() + " (" + ec.message() + ")" : "Added " + src.filename().string());
  in::refresh_mods();
}
std::optional<Mod> find(const std::string& name) {
  in::refresh_mods();
  const std::string want = lower(name);
  for (const auto& m : in::g_mods) if (lower(m.path.stem().string()) == want) return to_mod(m);
  for (const auto& m : in::g_mods) if (lower(m.path.stem().string()).find(want) != std::string::npos) return to_mod(m);
  return std::nullopt;
}
bool unpacking() { return (bool)in::g_unpack; }
int unpack_percent() { return in::g_unpack ? in::g_unpack->percent.load() : 0; }
}  // namespace mods

// ---------------------------------------------------------------------------- Friends rooms
namespace friends {
GameRoom current_game_room() {
  const auto room = in::current_game_friends_room();
  GameRoom out;
  if (!room.active) return out;
  out.active = true;
  out.name = room.name.empty() ? "Friends room" : room.name;
  out.code = room.code;
  std::string summary = room.host.empty() ? "Host unknown" : "Host " + room.host;
  if (room.capacity > 0) summary += "  ·  " + std::to_string(room.members.size()) + "/" + std::to_string(room.capacity) + " players";
  summary += "  ·  " + (room.mode == "teams" ? std::string("Teams") : room.mode == "squad" ? std::string("Squad Strike") : std::string("Singles"));
  const nlohmann::json rules = nlohmann::json::parse(room.rules, nullptr, false);
  if (rules.is_object()) {
    summary += rules.value("mode", std::string()) == "time"
        ? "  ·  " + std::to_string(rules.value("minutes", 0)) + " min"
        : rules.count("stocks") ? "  ·  " + std::to_string(rules.value("stocks", 0)) + " stocks" : std::string();
    summary += std::string("  ·  Friendly fire ") + (rules.value("friendlyFire", false) ? "on" : "off");
  }
  out.summary = std::move(summary);
  for (const auto& m : room.members) {
    if (!out.members.empty()) out.members += ", ";
    out.members += m.name;
    if (m.kind == "cpu") out.members += " (CPU)";
    else if (m.kind == "local") out.members += " (Local " + std::to_string(m.local_index + 1) + ")";
    if (room.mode == "teams") out.members += " (Team " + std::to_string(m.team + 1) + ")";
  }
  out.status = room.status;
  return out;
}
void refresh_rooms(int max_age_seconds) { in::refresh_friends_rooms(std::chrono::seconds(max_age_seconds)); }
bool rooms_loading() { return in::g_friends_rooms_loading.load(); }
std::vector<Room> rooms() {
  using launcher::room_directory::Kind;
  std::vector<launcher::room_directory::Listing> listed;
  { std::lock_guard<std::mutex> lock(in::g_friends_rooms_mutex); listed = in::g_friends_rooms; }
  std::vector<Room> out;
  for (const auto& r : listed) {
    Room room;
    room.name = r.name; room.code = r.code; room.host = r.host; room.mode = r.mode; room.rules = r.rules;
    room.players = r.players; room.size = r.size; room.joinable = r.joinable();
    room.mode_label = r.mode == "squad" ? "Squad Strike" : r.kind == Kind::Teams ? "Teams" : r.kind == Kind::FreeForAll ? "Free for all"
                    : r.kind == Kind::Singles ? "Singles" : r.mode;
    out.push_back(std::move(room));
  }
  return out;
}
std::string rooms_status() {
  std::lock_guard<std::mutex> lock(in::g_friends_rooms_mutex);
  return in::g_friends_rooms_status;
}
void create(bool public_room) { in::start_friends_room(false, {}, 4, public_room); }
void join(const std::string& input, int seats) {
  std::vector<launcher::room_directory::Listing> listed;
  { std::lock_guard<std::mutex> lock(in::g_friends_rooms_mutex); listed = in::g_friends_rooms; }
  using launcher::room_directory::JoinError;
  const auto target = launcher::room_directory::select_join(input, listed, launcher::yougame::account().code, seats);
  switch (target.error) {
    case JoinError::None: in::start_friends_room(true, target.code, target.seats); break;
    case JoinError::OwnCode: in::status("That is your own connect code. Create a Friends room to host."); break;
    case JoinError::Ambiguous: in::status("Several public rooms have that name. Select a room below or use its code."); break;
    case JoinError::Full: in::status("That Friends room is full."); break;
    case JoinError::Unsupported: in::status("This build cannot join that Friends room mode."); break;
    case JoinError::Invalid: in::status("Enter a connect code, public room name, Friends room code, or invite link."); break;
  }
}
int join_listed(const Room& room) {
  const int seats = ::yougame::friends_room_contract::launcher_join_seats(room.mode, room.size);
  in::start_friends_room(true, room.code, seats);
  return seats;
}
WatchState watch_poll() {
  WatchState out;
  if (!in::g_lobby_beta) return out;
  const auto account = launcher::yougame::account();
  const std::string key = !account.signed_in || account.code.empty() ? std::string()
                       : launcher::yougame::site_url() + "|" + account.code + (account.app ? "|app" : "|launcher");
  const auto now = std::chrono::steady_clock::now();
  bool request = false;
  {
    std::lock_guard<std::mutex> lock(in::g_watch_list_mutex);
    if (key != in::g_watch_account) {
      in::g_watch_account = key;
      in::g_watch_matches.clear();
      in::g_watch_next = {};
      in::g_watch_failed = false;
    }
    if (key.empty()) return out;
    if (!in::g_watch_loading && now >= in::g_watch_next) {
      in::g_watch_next = now + std::chrono::seconds(20);
      in::g_watch_loading = request = true;
    }
    out.shown = true;
    for (const auto& m : in::g_watch_matches) out.matches.push_back({m.room, m.name, m.mode});
    out.loading = in::g_watch_loading;
    out.failed = in::g_watch_failed;
  }
  if (request) std::thread([key, app = account.app] {
    using nlohmann::json;
    std::vector<in::FriendsWatchItem> found;
    std::string body;
    bool ok = false;
    try {
      int status = launcher::yougame::site_get("/api/friends/live?slug=melee-unlocked", &body);
      if (status != 200 && app) {
        const auto reply = json::parse(launcher::yougame::sdk_request(R"({"type":"friendsLive"})", MELEE_PORT_VERSION), nullptr, false);
        if (reply.is_object() && reply.count("matches")) { body = reply.dump(); status = 200; }
        else if (reply.is_object() && reply.count("result") && reply["result"].is_object()) {
          body = reply["result"].dump();
          status = 200;
        }
      }
      if (status == 200) {
        const auto parsed = launcher::watch_directory::parse(body);
        ok = parsed.valid;
        found = parsed.matches;
      }
    } catch (...) {
      // The app can be signed out between polling and its answer.
    }
    {
      std::lock_guard<std::mutex> lock(in::g_watch_list_mutex);
      in::g_watch_loading = false;
      if (key == in::g_watch_account) {
        in::g_watch_matches = std::move(found);
        in::g_watch_failed = !ok;
      }
    }
    core::wake();
  }).detach();
  return out;
}
void watch(const std::string& room) {
  if (launcher::yougame::account().app && !in::g_yg_extension)
    in::status("Enable Launch with YouGame extension to watch using your YouGame app account.");
  else
    in::play({"--watch-room", room});
}
std::string lobby_view_json() { return in::lobby_view_json(); }
}  // namespace friends

// ---------------------------------------------------------------------------- YouGame
namespace yougame {
State state() {
  State s;
#ifdef MELEE_YOUGAME_COMING_SOON
  s.coming_soon = true;   // not open yet: nothing to connect
#endif
  const launcher::yougame::Account a = launcher::yougame::account();
  s.signed_in = a.signed_in;
  s.app = a.app;
  s.name = a.name;
  s.code = a.code;
  s.busy = in::g_yg_busy.load();
  std::lock_guard<std::mutex> lock(in::g_yg_mutex);
  s.message = in::g_yg_status;
  return s;
}
void connect_code() {
  if (in::g_yg_busy.exchange(true)) return;
  // Sign-in by code (owner 11-30): the launcher's own YouGame sign-in, the route Windows launchers use, so Linux
  // players find everyone (YouGame keeps the YouGame app's players apart from launchers'). The code shows here and
  // yougame.co/link opens with it filled in; approve there and this launcher is signed in for good. It is the lobby's
  // sign-in (launcher_yglobby), the same one Windows uses.
  { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status = "Asking YouGame for a code..."; }
  std::thread([] {
    // The saved sign-in is still being checked at start-up: a refresh it fails there would end this new sign-in.
    for (int i = 0; i < 150 && in::g_yg_restoring.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (launcher::yougame::account().signed_in) {
      { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status = "Connected."; }
      in::g_yg_busy.store(false);
      core::wake();
      return;
    }
    in::lobby_start_sign_in();
    std::string shown;
    for (int i = 0; i < 20 * 60 * 4; ++i) {   // the code lasts minutes; four checks a second
      std::string t;
      const int st = in::lobby_sign_in_state(&t);   // 0 off, 1 starting, 2 waiting, 3 signed in, 4 failed
      if (st == 2 && t != shown) {
        shown = t;
        { std::lock_guard<std::mutex> lock(in::g_yg_mutex);
          in::g_yg_status = "Your code: " + t + "  Approve it at yougame.co/link (opened in your browser)."; }
        core::wake();
      }
      if (st == 3) {
        std::string why;
        const bool ok = launcher::yougame::resume_token(&why) || why == "already connected";
        std::fprintf(stderr, "yougame: sign-in by code: %s\n", ok ? "signed in" : why.c_str());
        { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status = ok ? "Connected." : "Not connected: " + why; }
        if (ok) in::g_yg_save.store(true);
        break;
      }
      if (st == 4 || st == 0) {
        std::lock_guard<std::mutex> lock(in::g_yg_mutex);
        in::g_yg_status = t.empty() ? "Not connected." : "Not connected: " + t;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    in::g_yg_busy.store(false);
    core::wake();
  }).detach();
}
void connect_app() {
  if (in::g_yg_busy.exchange(true)) return;
  // Linux signs in through the YouGame app (its channel in the session's runtime folder): the launcher
  // takes the account the app is signed in with, starting the app in its tray when it is installed.
  // Seimy's report 11-22: Connect did nothing on Linux.
  { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status = "Asking the YouGame app..."; }
  std::thread([] {
    std::string detail;
    const auto result = launcher::yougame::sign_in_app(true, MELEE_PORT_VERSION, &detail);
    std::string text;
    switch (result) {
      case launcher::yougame::AppSignIn::kSignedIn: text = "Connected. Enable Launch with YouGame extension to use the app account in-game."; break;
      case launcher::yougame::AppSignIn::kSignedOut: text = "The YouGame app is open but not signed in: sign in there, then press Connect again."; break;
#ifdef __APPLE__
      case launcher::yougame::AppSignIn::kNoApp: text = "YouGame app not found. Choose Connect with a code in the YouGame menu to sign in using your browser."; break;
#else
      case launcher::yougame::AppSignIn::kNoApp: text = "Install the YouGame app for Linux and sign in there, then press Connect again (Open YouGame has the download)."; break;
#endif
      default: text = "The YouGame app did not answer (" + detail + "). Start it, sign in, then press Connect again."; break;
    }
    std::fprintf(stderr, "yougame: Connect through the app: %s\n", detail.c_str());
    { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status = text; }
    in::g_yg_busy.store(false);
    core::wake();
  }).detach();
}
void disconnect() {
  in::lobby_sign_out();
  launcher::yougame::code_forget();
  launcher::yougame::sign_out();
  { std::lock_guard<std::mutex> lock(in::g_yg_mutex); in::g_yg_status.clear(); }
  core::wake();
}
std::string game_page() { return launcher::yougame::game_page(); }
}  // namespace yougame

// ---------------------------------------------------------------------------- updates
namespace updates {
Row row() {
  using host::updater::State;
  const State st = host::updater::state();
  const bool choosing = host::updater::rollback_state() == host::updater::RollbackState::Downloading;
  const std::string line = st == State::Checking ? std::string("Checking for updates...") : host::updater::message();
  Row r;
  r.tone = st == State::UpdateAvailable ? Tone::Warn
         : st == State::Failed && !host::updater::check_failed() ? Tone::Bad
         : st == State::Checking || st == State::Failed ? Tone::Dim : Tone::Ok;
  r.text = "Version " + current_version() + ". " + line;
  r.button = st == State::Failed ? "Retry" : st == State::UpdateAvailable ? "Update and restart"
           : st == State::Checking ? "Checking..." : st == State::Downloading || st == State::ReadyToInstall ? "Updating..."
           : "Check for updates";
  r.button_enabled = !(choosing || st == State::Checking || st == State::Downloading || st == State::ReadyToInstall);
  return r;
}
void press() {
  if (!row().button_enabled) return;
#ifdef __APPLE__
  if (game::running_anywhere(false)) return;
#endif
  if (host::updater::state() == host::updater::State::UpdateAvailable) host::updater::download_and_install();
  else { in::g_update_prompted = false; host::updater::check(MELEE_PORT_VERSION); }   // a release found now asks again
}
// One yes/no per launch when a newer release exists (the Windows launcher's words). Nothing installs without a Yes.
// Never while a game runs, this launcher's or any other (the YouGame app's, a --play start, another copy): installing
// under it dropped a player out of an online match (Windows 1.0.73), so the question, and an automatic install, wait
// for the game to close. The process scan runs at most once a second, and only while an update waits.
bool take_prompt() {
  if (in::g_update_prompted || host::updater::state() != host::updater::State::UpdateAvailable) return false;
  static std::chrono::steady_clock::time_point next{};
  static bool game_open = false;
  const auto now = std::chrono::steady_clock::now();
  if (now >= next) { game_open = game::running_anywhere(false); next = now + std::chrono::seconds(1); }
  if (game_open) return false;
  in::g_update_prompted = true;
  return true;
}
std::string latest_version() { return host::updater::latest_version(); }
void install() {
#ifdef __APPLE__
  if (game::running_anywhere(false)) return;
#endif
  host::updater::download_and_install();
}
bool available() { return host::updater::state() == host::updater::State::UpdateAvailable; }
std::string current_version() {
#ifdef MELEE_MAC_LAUNCHER_VERSION
  return MELEE_MAC_LAUNCHER_VERSION;
#else
  return MELEE_PORT_VERSION;
#endif
}
// What's new: each release's notes from GitHub (the same text as the release pages), newest first, with the
// markdown marks taken out and the Install section (the same every release) left out.
std::vector<Release> whats_new() {
  std::vector<Release> out;
  auto releases = host::updater::releases();
#ifdef __APPLE__
  // Keep this build's notes readable offline and while GitHub is being checked.
  if (releases.empty()) {
    static const std::string bundled = [] {
      std::ifstream file(mac_host::resources() / "RELEASE_NOTES.md");
      return std::string(std::istreambuf_iterator<char>(file), {});
    }();
    if (!bundled.empty()) releases.push_back({MELEE_PORT_VERSION, "", bundled});
  }
#endif
  for (const auto& r : releases) {
    Release rel;
    rel.version = r.version;
    rel.published = r.published;
    bool install = false;
#ifdef __APPLE__
    bool quote = false;
#endif
    size_t at = 0;
    while (at <= r.notes.size()) {
      size_t end = r.notes.find('\n', at);
      if (end == std::string::npos) end = r.notes.size();
      std::string line = r.notes.substr(at, end - at);
      at = end + 1;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      for (const char* mark : {"**", "`"})
        for (size_t p; (p = line.find(mark)) != std::string::npos;) line.erase(p, std::strlen(mark));
      const bool heading = !line.empty() && line[0] == '#';
      if (heading) { line.erase(0, line.find_first_not_of("# ")); install = line == "Install"; }
#ifdef __APPLE__
      if (!install && line.rfind("> ", 0) == 0) {
        if (quote) rel.notes.back().text += " " + line.substr(2);
        else rel.notes.push_back({NoteLine::Kind::Text, line.substr(2)});
        quote = true;
        continue;
      }
      quote = false;
      if (heading && line == "Melee Unlocked " + r.version) continue;
#endif
      if (install || line.empty()) continue;
      if (heading) rel.notes.push_back({NoteLine::Kind::Heading, line});
      else if (line.rfind("- ", 0) == 0) rel.notes.push_back({NoteLine::Kind::Bullet, line.substr(2)});
      else rel.notes.push_back({NoteLine::Kind::Text, line});
    }
    out.push_back(std::move(rel));
  }
  return out;
}
int from_command_line() { return in::update_from_command_line(); }
bool take_notes_prompt() {
  if (in::g_notes_seen == MELEE_PORT_VERSION) return false;
  for (const auto& r : host::updater::releases())
    if (r.version == MELEE_PORT_VERSION && !r.notes.empty()) {
      in::g_notes_seen = MELEE_PORT_VERSION;
      in::save_ini();
      return true;
    }
  return false;
}
}  // namespace updates

namespace versions {
std::vector<Version> list() {
  std::vector<Version> out;
  Version self;
  self.version = MELEE_PORT_VERSION;
  self.installed = self.current = true;
  self.active = in::g_active_version.empty();
  out.push_back(self);
  for (const auto& r : host::updater::releases()) {
    if (r.version == MELEE_PORT_VERSION || !r.legacy) continue;
    Version v;
    v.version = r.version;
    v.published = r.published;
    const std::string folder = r.version + "-legacy";
    const std::string dir = in::g_dir + "/Versions/" + folder;
    v.installed = in::file_exists(dir + "/melee_source") && in::file_exists(dir + "/Sys/codehandler.bin");
    v.active = in::g_active_version == folder;
    out.push_back(v);
  }
  return out;
}
void choose(const std::string& version) {
  if (version.empty() || version == MELEE_PORT_VERSION) {
    in::g_active_version.clear();
    in::save_ini();
    in::status("Play starts Melee Unlocked " MELEE_PORT_VERSION " again.");
    return;
  }
  const std::string folder = version + "-legacy";
  if (!in::safe_version_folder(folder)) return;
  const std::string dir = in::g_dir + "/Versions/" + folder;
  if (in::file_exists(dir + "/melee_source") && in::file_exists(dir + "/Sys/codehandler.bin")) {
    in::g_active_version = folder;
    in::save_ini();
    in::status("Play starts Melee Unlocked " + version + " now. Choose version takes you back to " MELEE_PORT_VERSION ".");
    return;
  }
  // Not there yet: get it, then pick it once it is in place (tick()).
  if (host::updater::install_release(version, false, in::g_dir)) {
    in::g_version_pending = folder;
    in::status("Getting Melee Unlocked " + version + ". Play starts it when it is ready (a minute or two).");
  }
}
bool installing() { return host::updater::rollback_state() == host::updater::RollbackState::Downloading; }
std::string message() { return host::updater::rollback_message(); }
std::string active_label() {
  const std::string& f = in::g_active_version;
  return f.size() > 7 && f.compare(f.size() - 7, 7, "-legacy") == 0 ? f.substr(0, f.size() - 7) : f;
}
bool auto_update() { return in::g_auto_update; }
void set_auto_update(bool on) { in::g_auto_update = on; in::save_ini(); }
}  // namespace versions

}  // namespace core
