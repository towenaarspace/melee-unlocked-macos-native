// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the native launcher bridge and the shared sign-in callback offline.
#include "bridge.h"
#include "launcher_core.h"
#include <chrono>
#include <cstdlib>
#include <thread>
#include <string>

bool connected() {
  for (int i = 0; i < 300; ++i) {
    mu_tick();
    const auto state = core::yougame::state();
    if (state.signed_in && !state.app && !state.busy) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return false;
}
int main(int argc, char** argv) {
  const char* site = std::getenv("MELEE_YOUGAME_SITE");
  if (argc != 2 || !site || std::string(site).find("http://127.0.0.1:") != 0 ||
      !std::getenv("MELEE_LAUNCHER_TEST") || std::getenv("MELEE_LAUNCHER_TEST_YOUGAME_APP") ||
      !std::getenv("MELEE_LAUNCHER_TEST_SCRIPT") || !std::getenv("MELEE_LAUNCHER_TEST_NO_API")) return 2;
  mu_init(1, argv);
  const std::string step = argv[1];
  int rc = 0;
  if (step == "native" || step == "core") {
    mu_free(mu_do(R"({"op":"yg_app"})"));
    for (int i = 0; i < 100 && core::yougame::state().busy; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto missing = core::yougame::state();
    if (missing.signed_in || missing.app || missing.busy || missing.message.find("Connect with a code") == std::string::npos)
      rc = 3;
    auto connect = [&] {
      if (step == "native") mu_free(mu_do(R"({"op":"yg_connect"})"));
      else core::yougame::connect_code();
    };
    if (!rc) {
      connect();
      for (int i = 0; i < 200 && core::yougame::state().busy; ++i) {
        mu_tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      const auto declined = core::yougame::state();
      if (declined.signed_in || declined.busy || declined.message.find("declined") == std::string::npos)
        rc = 7;
      else connect();
    }
  } else if (step != "restore") rc = 4;
  if (!rc && !connected()) rc = 5;
  if (!rc) {
    core::yglobby::set_view(true);
    for (int i = 0; i < 200; ++i) {
      mu_tick();
      auto lobby = core::yglobby::current();
      if (lobby.known && lobby.me_known && !lobby.rooms.empty()) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (i == 199) rc = 6;
    }
    core::yglobby::set_view(false);
  }
  mu_shutdown();
  return rc;
}
