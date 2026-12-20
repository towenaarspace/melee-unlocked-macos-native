// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "launcher_yougame.h"
#include "fixture.h"
#include "../../mac_desktop.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>

static int opens = 0;
extern "C" int fixture_open_count() { return opens; }

extern "C" void fixture_prepare() {
  core::settings::set_dir(std::getenv("HOME"));
  core::settings::load_ini();
  const auto older = launcher::yougame::listed_older();
  if (older.version != "1.0.99" || older.restart) std::abort();
}

// Never probe, open or alter other apps during fixture runs. The CLI's first
// game check is before download and its second check precedes handover.
namespace mac_desktop {
bool game_running() {
  static std::atomic<int> calls{0};
  const char* value = std::getenv("FIXTURE_GAME");
  const std::string scenario = value ? value : "";
  return scenario == "playing" || (scenario == "started" && calls.fetch_add(1) > 0);
}
bool open(const std::string& path, bool) {
  if (path != std::string(std::getenv("HOME")) + "/Mods" || !std::filesystem::is_directory(path)) std::abort();
  ++opens;
  return true;
}
bool handles_scheme(const std::string&) { return false; }
bool trash(const std::string&, std::string*) { std::abort(); }
}
