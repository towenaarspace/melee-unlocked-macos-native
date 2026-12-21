// High FPS (fork): which settings file the Mac game reads. The regular profile (port-settings.ini) holds the
// "highfps" switch (missing means on, as the fork's game always used the High FPS profile). When it is on, the game,
// the launcher's Mods page and the Swift settings window all use port-settings-optimized.ini beside it, made on first
// use from port-settings-high-refresh.ini (the old High FPS app's file) or the regular profile, with the unlocked
// frame-rate defaults. MELEE_HIGH_REFRESH=1 (the old High FPS app) forces it on.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <unistd.h>

namespace mac_high_fps {
namespace fs = std::filesystem;

inline bool enabled(const fs::path& regular) {
  if (const char* forced = std::getenv("MELEE_HIGH_REFRESH"); forced && *forced == '1') return true;
  std::ifstream in(regular);
  bool on = true;
  for (std::string line; std::getline(in, line);) {
    const auto space = line.find(' ');
    if (space == std::string::npos || line.compare(0, space, "highfps") != 0) continue;
    on = line.compare(space + 1, std::string::npos, "0") != 0;
  }
  return on;
}

// The file to read and write: the optimized profile (made if missing) when High FPS is on, else the regular one.
inline fs::path active_profile(const fs::path& regular) {
  if (!enabled(regular)) return regular;
  const fs::path profile = regular.parent_path() / "port-settings-optimized.ini";
  std::error_code ec;
  if (fs::exists(profile, ec)) return profile;
  static std::mutex seeding;
  std::lock_guard<std::mutex> guard(seeding);
  if (fs::exists(profile, ec)) return profile;
  fs::path seed = regular.parent_path() / "port-settings-high-refresh.ini";
  if (!fs::is_regular_file(seed, ec)) seed = regular;
  std::ifstream src(seed);
  if (!src && fs::exists(seed, ec)) return profile;
  const fs::path staged = profile.string() + ".init-" + std::to_string(getpid());
  std::ofstream out(staged);
  for (std::string line; std::getline(src, line);) {
    const auto key = line.substr(0, line.find(' '));
    // highfps belongs to the regular profile only.
    if (key != "scale" && key != "ssaa" && key != "vsync" && key != "vsyncchoice" && key != "fps" && key != "showfps" &&
        key != "showfps_yougame2" && key != "highfps")
      out << line << "\n";
  }
  out << "scale 2\nssaa 1\nvsync 0\nvsyncchoice 1\nfps -1\nshowfps 1\nshowfps_yougame2 1\n";
  out.close();
  if (out && !src.bad()) fs::create_hard_link(staged, profile, ec);
  fs::remove(staged, ec);
  return profile;
}
}  // namespace mac_high_fps
