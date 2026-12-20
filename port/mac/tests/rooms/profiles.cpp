// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
namespace fs = std::filesystem;
namespace config = core::settings;
#define REQUIRE(test) do { if (!(test)) { std::cerr << "Failed line " << __LINE__ << " " #test "\n"; return 1; } } while (0)

int main(int argc, char** argv) {
  REQUIRE(argc == 1 && std::getenv("MELEE_LAUNCHER_TEST_NO_API"));
  const char* home = std::getenv("HOME");
  REQUIRE(home && std::getenv("TMPDIR") && fs::equivalent(home, std::getenv("TMPDIR")));
  const fs::path dir = fs::path(home)/"launcher-fixture";
  REQUIRE(fs::create_directory(dir));
  core::init(1, argv);
  config::set_dir(dir.string());
  config::load_ini();
  REQUIRE(config::iso().empty() && !core::versions::auto_update());
  std::string why;
  const auto path = (dir/"sample.iso").string();
  REQUIRE(!config::verify_iso(path, &why));
  for (const auto& bytes : {std::string("OTHER1xx"), std::string("GALE01\0\1",8),
                            std::string("GALE01\0\2",8)+std::string(504,0)+"NKIT",
                            std::string("GALE01\0\2",8)+std::string(512,0),
                            std::string("GALE01\0\2",8)}) {
    std::ofstream(path,std::ios::binary) << bytes;
    why.clear();
    REQUIRE(!config::verify_iso(path,&why) && !why.empty());
  }
  if (const char* image = std::getenv("MELEE_CHECK_DISC")) REQUIRE(config::verify_iso(image,&why));
  const auto ini = config::ini_path();
  std::ofstream(ini) << "selectionlauncher=1.0.70\r\nsavereplays=0\r\nreplaysort=3\r\n"
                     << "example_option=keep\r\nmacstyle=2\r\n";
  config::load_ini();
  REQUIRE(!config::options().save_replays && config::options().replay_sort == 3);
  REQUIRE(config::ini_value("macstyle") == "2");
  for (const char* style : {"0","1","2"}) {
    config::set_ini_value("macstyle",style);
    for (bool enabled : {true,false}) {
      core::versions::set_auto_update(enabled);
      config::load_ini();
      REQUIRE(core::versions::auto_update() == enabled && config::ini_value("macstyle") == style);
      REQUIRE(config::ini_value("example_option") == "keep" && config::options().replay_sort == 3);
    }
  }
  REQUIRE(chmod(ini.c_str(),0400) == 0 && chmod(dir.c_str(),0500) == 0);
  core::versions::set_auto_update(true);
  config::load_ini();
  REQUIRE(!core::versions::auto_update() && config::ini_value("example_option") == "keep");
  struct stat info{};
  REQUIRE(stat(ini.c_str(), &info) == 0 && (info.st_mode & 0777) == 0400);
  REQUIRE(chmod(dir.c_str(),0700) == 0);
  core::shutdown();
  std::cout << "PASS disc validation, old profile, update choice, three style values, read-only settings\n";
}
