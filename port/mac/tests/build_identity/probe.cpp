// SPDX-License-Identifier: GPL-2.0-or-later
// Headless launcher probe. The sibling "game" is a copy of this executable.
#include "core_internal.h"
#include "launcher_yougame.h"
#include "../../platform_paths.h"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

namespace core::internal { bool start_process(const std::vector<std::string>&); }
namespace launcher::yougame { std::string handed_out_build(); }
namespace yg = launcher::yougame;
namespace fs = std::filesystem;
namespace in = core::internal;
#define REQUIRE(test) do { if (!(test)) { std::cerr << "Failed line " << __LINE__ << " " #test "\n"; return 1; } } while (0)

int main(int argc, char** argv) {
  const auto self = mac_host::executable();
  REQUIRE(std::getenv("MELEE_LAUNCHER_TEST_NO_API") && std::getenv("MELEE_LAUNCHER_TEST"));
  if (self.filename() == "MeleeUnlocked") {
    REQUIRE(std::getenv("MELEE_YOUGAME_LAUNCHER"));
    std::cout << "host " << mac_host::game_library().filename().string() << std::endl;
    return 0;
  }

  REQUIRE(argc == 3 && std::getenv("HOME") && std::getenv("TMPDIR"));
  in::g_dir = std::getenv("HOME");
  REQUIRE(fs::equivalent(in::g_dir, std::getenv("TMPDIR")));
  const auto exe = self.parent_path() / "MeleeUnlocked";
  REQUIRE(fs::equivalent(exe, self));
  const auto build = in::launch_build(exe.string());
  REQUIRE(build.library == mac_host::game_library().string());
  const fs::path packaged(argv[2]);
  REQUIRE(fs::equivalent(in::launch_build(packaged.string()).library, build.library));
  const int port = std::stoi(argv[1]);
  REQUIRE(port > 0 && port <= 65535);
  REQUIRE(yg::env().site == "http://127.0.0.1:" + std::to_string(port));
  yg::set_token_source([](bool) { return "local-fixture"; });
  REQUIRE(yg::resume_token() && yg::start_bridge(nullptr));
  REQUIRE(in::start_process({exe.string(), "--headless", "--volume", "0"}));
  for (int i = 0; i < 500 && in::playing(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  REQUIRE(!in::playing());
  yg::sdk_request(R"({"type":"mpTicket","room":"macprivate01","players":2})", build.version);
  std::cout << "listed " << yg::handed_out_build() << '\n';
  std::cout << "exe " << yg::file_sha256(packaged.wstring()) << '\n';
}
