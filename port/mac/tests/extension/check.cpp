// SPDX-License-Identifier: GPL-2.0-or-later
// Use the shipping launcher core. A child inspects the opt-in before executing
// the verified local game in an offline, headless test profile.
#include "launcher_core.h"
#include "platform_paths.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
namespace cfg = core::settings;
namespace core::internal { extern std::atomic<int> g_game_code; extern std::atomic<bool> g_game_done; }
#define REQUIRE(expr) do { if (!(expr)) { std::cerr << "FAIL line " << __LINE__ << "\n"; return 1; } } while (0)

int main(int argc, char** argv) {
  REQUIRE(std::getenv("MELEE_LAUNCHER_TEST_NO_API") && std::getenv("HOME") && std::getenv("TMPDIR"));
  REQUIRE(fs::equivalent(std::getenv("HOME"), std::getenv("TMPDIR")));
  const bool enabled = std::getenv("EXPECT_ENABLED");
  if (mac_host::executable().filename() == "MeleeUnlocked") {
    const char* flag = std::getenv("MELEE_YOUGAME_EXTENSION");
    REQUIRE(enabled ? flag && std::string(flag) == "1" : !flag);
    for (const auto name : {"MELEE_YOUGAME_LAUNCHER", "YOUGAME_BRIDGE", "YOUGAME_STDIO", "MELEE_YOUGAME_APP_EXPECTED"})
      REQUIRE(!std::getenv(name));
    const std::vector<std::string> args(argv, argv+argc);
    for (const auto name : {"--headless", "--no-music", "--threaded-renderer", "--user-dir", "--settings-path", "--replay-dir"})
      REQUIRE(std::find(args.begin(), args.end(), name) != args.end());
    const auto vol = std::find(args.begin(), args.end(), "--volume");
    REQUIRE(vol != args.end() && vol+1 != args.end() && vol[1] == "0");
    const char* exe = std::getenv("TEST_GAME");
    REQUIRE(exe);
    std::cout << "child validated, extension " << (enabled ? "on" : "off") << std::endl;
    argv[0] = const_cast<char*>(exe);
    execv(exe, argv);
    return 2;
  }
  REQUIRE(argc == 2 && std::getenv("MELEE_CHECK_DISC"));
  cfg::set_dir(cfg::exe_dir());
  cfg::load_ini();
  REQUIRE(!core::yougame::state().signed_in);
  const auto disc = std::getenv("MELEE_CHECK_DISC");
  if (!std::getenv("CHECK_REOPEN")) {
    REQUIRE(!cfg::options().yg_extension && cfg::iso().empty());
    cfg::choose_disc(disc);
    REQUIRE(cfg::take_iso_changed() && cfg::iso() == disc && core::game::check_ready());
    REQUIRE(setenv("CHECK_REOPEN", "1", 1) == 0);
    execv(argv[0], argv);
    return 3;
  }
  REQUIRE(!cfg::options().yg_extension && cfg::iso() == disc);
  auto options = cfg::options();
  for (bool value : {true, false, enabled}) {
    options.yg_extension = value;
    cfg::set_options(options);
    cfg::load_ini();
    REQUIRE(cfg::options().yg_extension == value);
  }
  REQUIRE(core::game::check_ready());
  std::vector<std::string> extra{"--headless", "--volume", "0", "--no-music", "--frames", "180", "--fast",
    "--state-digest", cfg::dir()+"/digest.csv", "--log-file", cfg::dir()+"/game.log"};
  if (std::string(argv[1]) == "cli") {
    extra.insert(extra.begin(), {argv[0], "--play"});
    std::vector<char*> command;
    for (auto& arg : extra) command.push_back(arg.data());
    return core::run_cli(int(command.size()),command.data()).value_or(1);
  }
  core::game::play(extra);
  for (int i=0; i<9000 && !core::internal::g_game_done.load(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  REQUIRE(core::internal::g_game_done && core::internal::g_game_code == 0 && !core::game::playing());
  return 0;
}
