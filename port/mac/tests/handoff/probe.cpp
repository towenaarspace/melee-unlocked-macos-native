// SPDX-License-Identifier: GPL-2.0-or-later
// Two copies of this headless launcher drive an invite-only party and the native games.
#include "core_internal.h"
#include "launcher_core.h"
#include "launcher_room.h"
#include "launcher_yougame.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <iostream>
#include <thread>

namespace core::internal {
bool start_process(const std::vector<std::string>&);
extern std::atomic<pid_t> g_game_pid;
extern std::atomic<int> g_game_code;
extern std::atomic<bool> g_game_done;
}
namespace launcher::yglobby {
void note_room_locked(const std::string& code);
}
namespace in = core::internal;
namespace room = launcher::room;
namespace yg = launcher::yougame;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
  if (argc != 3 || !room::test_loopback_room() || !std::getenv("MELEE_LAUNCHER_TEST_NO_API") ||
      !std::getenv("MELEE_LAUNCHER_TEST_ROOM_PORT") || !std::getenv("MELEE_LAUNCHER_TEST_ROOM_ID") ||
      !std::getenv("HOME") || !std::getenv("TMPDIR") || !std::getenv("MELEE_CHECK_DISC")) return 2;
  const std::string site = "http://127.0.0.1:" + std::string(std::getenv("MELEE_LAUNCHER_TEST_ROOM_PORT"));
  if (yg::env().site != site) return 2;
  const fs::path home(std::getenv("HOME")), exe(argv[1]);
  if (!fs::equivalent(home, std::getenv("TMPDIR")) || !fs::equivalent(home, fs::current_path()) ||
      exe.filename() != "MeleeUnlocked" || !fs::is_regular_file(exe)) return 2;
  in::g_dir = home.string();
  const bool leader = std::string(argv[2]) == "host";
  const std::string label = leader ? "maplemac" : "cedarmac";
  if (label != std::getenv("MELEE_LAUNCHER_TEST_ROOM_ID")) return 2;
  yg::set_token_source([label](bool) { return "local-" + label; });
  if (!yg::resume_token() || !yg::start_bridge(nullptr)) return 3;

  const int cycles = std::getenv("MELEE_TEST_RESTART_PARTY") ? 2 : 1;
  std::atomic<int> started{0};
  const bool match = std::getenv("MELEE_TEST_ARENA_AUTOLOCK") != nullptr;
  const bool rematch = match && std::getenv("MELEE_TEST_ARENA_REMATCH") != nullptr;
  const char* limit = std::getenv("MELEE_TEST_ARENA_LEAVE");
  if (limit && (!match || limit[0] < '1' || limit[0] > '8' || limit[1])) return 2;
  const int rounds = limit ? limit[0]-'0' : 0;
  const int duration = rounds > 2 ? 5250 + (rounds-2)*1920 : rematch ? 5250 : match ? 3600 : 1200;
  std::array<room::State, 2> party;
  if (match && !fs::is_regular_file(home/"inputs.txt")) return 2;
  auto available = [](int variant) {
    return variant == 0 && !in::playing() ? std::string() : std::string("Unexpected party launch");
  };
  auto launch = [&](int, const std::string& code, bool hosting, const std::string& ready) {
    const int cycle = started.load();
    if (cycle >= cycles || hosting != leader || !room::valid_code(code)) throw std::runtime_error("Wrong handoff");
    auto& before = party[cycle];
    before = room::current();
    if (!before.connected || before.arena != code || before.members.size() != 2)
      throw std::runtime_error("Party changed before launch");
    const auto profile = cycle ? home.parent_path()/"again"/home.filename() : home;
    if (cycle) {
      if (before.arena == party[0].arena || before.code != party[0].code || before.host != party[0].host ||
          before.me != party[0].me || !std::ofstream(profile/"request"))
        throw std::runtime_error("Expected a fresh arena in the same party");
      // The driver rechecks global process capacity before each new game.
      for (int i = 0; i < 200 && !fs::exists(profile/"capacity"); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      if (!fs::exists(profile/"capacity")) throw std::runtime_error("Missing capacity check");
    }
    // A partial write is a valid-looking room code. It must not launch the guest.
    if (hosting) {
      std::ofstream partial(ready);
      partial << code.substr(0, 6);
      if (!partial) throw std::runtime_error("Cannot prepare readiness check");
    }
    const auto sys = exe.parent_path().parent_path() / "Resources/Sys";
    std::vector<std::string> args{exe.string(), "--iso", std::getenv("MELEE_CHECK_DISC"),
         "--headless", "--volume", "0", "--frames", std::to_string(duration - (hosting ? 0 : 420)),
         "--settings-path", (home/"settings.ini").string(), "--sys-dir", sys.string(),
         "--user-dir", (home/"user").string(), "--card-dir", (home/"cards").string(),
         "--replay-dir", (profile/"replays").string(), "--log-file", (profile/"host.log").string(),
         "--shader-cache", (home/"shaders").string(), "--no-mod-autodetect",
         "--launcher-arena", code, hosting ? "host" : "guest", hosting ? ready : "-",
         "--room-melee103", "off"};
    if (match) args.insert(args.end(), {"--allow-matchmaking", "--script", (profile/"inputs.txt").string()});
    if (!in::start_process(args)) throw std::runtime_error("Game failed to start");
    std::cout << "GAME " << in::g_game_pid.load() << std::endl;
    started = cycle + 1;
  };
  room::init({available, launch, {}, in::launch_build(exe.string()).version, home.string()});
  const bool locked = std::getenv("MELEE_TEST_LOCKED_PARTY") != nullptr;
  // Synthetic marker constructed in process. No command-line, environment
  // or file ever supplies a password to this fixture.
  auto marker = [] { return std::string(12, '_'); };
  if (leader) {
    room::open("", 0, false, room::kInviteOnly, locked ? marker() : std::string());
    room::allow("cedarmac");
  } else {
    int prompts = 0;
    if (locked) {
      launcher::yglobby::note_room_locked(argv[2]);
      core::yglobby::set_password_prompt([&](std::string* out) {
        if (++prompts == 1) return false;
        *out = marker();
        return true;
      });
      core::yglobby::join_party_code(argv[2], "MapleMac");
      if (!room::current().code.empty() || prompts != 1) { room::shutdown(); return 5; }
    }
    core::yglobby::join_party_code(argv[2], "MapleMac");
    core::yglobby::set_password_prompt({});
    if (locked && prompts != 2) { room::shutdown(); return 5; }
    if (locked) std::cout << "ADMISSION CHECKED" << std::endl;
  }
  bool sent_code = false, requested = false, ok = false, returned = false, checked = false;
  const std::string peer_name = leader ? "CedarMac" : "MapleMac";
  int finished = 0;
  for (int attempt = 0; attempt < cycles * (2400 + (rounds > 2 ? (rounds-2)*640 : 0)); ++attempt) {
    const auto state = room::current();
    if (!state.error.empty()) { std::cerr << "Room failed: " << state.error << '\n'; break; }
    if (leader && state.hosting() && !sent_code) {
      std::cout << "PARTY " << state.code << std::endl;
      sent_code = true;
    }
    if (leader && state.members.size() == 2 && !state.admitted.empty() && state.can_start() && !requested &&
        (!finished || fs::exists(home.parent_path()/peer_name/"ready-again"))) {
      room::start();
      requested = true;
    }
    if (started > finished && in::g_game_done.load() && !in::playing()) {
      const auto& before = party[finished];
      const auto now = room::current();
      const auto base = finished ? home.parent_path()/"again" : home.parent_path();
      const auto profile = base/home.filename(), peer = base/peer_name;
      if (in::g_game_code != 0 || now.started || !now.connected || now.finished_arena != before.arena) {
        std::cerr << "Game or party ended unexpectedly\n";
        break;
      }
      // Both game processes must be reaped before either launcher checks
      // its roster. Both launchers check it before the guest disconnects.
      if (!returned) {
        if (!std::ofstream(profile/"returned")) break;
        returned = true;
        std::cout << "RETURNED" << std::endl;
      }
      if (!checked && fs::exists(peer/"returned") && (!leader || now.can_start())) {
        if (now.code != before.code || now.arena != before.arena || now.me != before.me ||
            now.host != before.host || now.members.size() != 2 || now.launching || now.launch_due ||
            !now.members.count(before.members.begin()->first) || !now.members.count(before.members.rbegin()->first) ||
            (leader && now.admitted != before.admitted)) {
          std::cerr << "Party changed during gameplay\n";
          break;
        }
        if (!std::ofstream(profile/"checked")) break;
        checked = true;
        std::cout << "PARTY INTACT" << std::endl;
      }
      if (checked && fs::exists(peer/"checked")) {
        if (finished+1 < cycles) {
          ++finished;
          requested = returned = checked = false;
          if (!leader && !std::ofstream(profile/"ready-again")) break;
        } else if (!leader || now.members.size() == 1) {
          ok = true;
          break;
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  room::shutdown();
  return ok && !room::current().connected && !in::playing() ? 0 : 4;
}
