// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise command-line paths without opening a window, disc or network connection.
#include "full_launch.h"
#include <algorithm>
#include <iostream>

namespace fs = std::filesystem;
#define REQUIRE(expr) do { if (!(expr)) { std::cerr << "Failed line " << __LINE__ << " " #expr "\n"; return 1; } } while (0)

int main() {
  const char* home = std::getenv("HOME");
  REQUIRE(home && std::getenv("TMPDIR") && fs::equivalent(home, fs::current_path()));
  REQUIRE(fs::equivalent(home, std::getenv("TMPDIR")));
  const auto start = fs::current_path();
  const auto root = start / u8"試合 notes";
  const std::vector<std::string> paths = {
    "--iso", "--exec", "-e", "--replay", "-i", "--slippi-input", "--output-directory",
    "--user-dir", "--replay-dir", "--log-file", "--settings-path", "--shader-cache", "--sys-dir",
    "--card-dir", "--lab-dir", "--sysgen-data-dir", "--mod-iso", "--mod-gci", "--mod-dir",
    "--frame-times", "--capture", "--audio-dump", "--input-log", "--trace", "--state-trace",
    "--state-digest", "--script", "--dump", "--lcancel-log", "--ranked-rules", "--lobby-status-file",
    "--p2p-identity", "--p2p-result", "--mod-base-iso", "--gecko-codes"};
  for (bool absolute : {false, true}) {
    std::vector<std::string> args = {"game", "--volume", "0", "--headless", "--scale", "4", "--mod-profile", "vanilla"};
    for (const auto& flag : paths) {
      auto path = root / flag.substr(1) / "local file";
      args.push_back(flag);
      args.push_back((absolute ? path : path.lexically_relative(start)).string());
    }
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    auto got = mac_host::full_launch_arguments(static_cast<int>(argv.size()), argv.data());
    REQUIRE(std::equal(got.begin(), got.begin()+8, args.begin()));
    size_t index = 8;
    for (const auto& flag : paths) {
      REQUIRE(got.at(index++) == flag);
      const auto expected = root / flag.substr(1) / "local file";
      if (fs::path(got.at(index++)) != expected) { std::cerr << "Wrong path for " << flag << "\n"; return 2; }
    }
    REQUIRE(fs::current_path() == root / "-user-dir/local file");
    REQUIRE(fs::equivalent(std::getenv("TMPDIR"), "tmp"));
    for (const auto name : {"imports", "exports", "downloads"})
      REQUIRE(fs::is_directory(fs::path("Mods/StageBuilder") / name));
    fs::current_path(start);
  }
  std::cout << "PASS " << paths.size() << " relative and absolute paths, values and per-user folders\n";
}
