// Bundle resource paths; no working-directory assumptions or writes to Resources.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <mach-o/dyld.h>
#include <filesystem>
#include <stdexcept>
#include <vector>
namespace mac_host {
inline std::filesystem::path executable() {
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> path(size);
  if (_NSGetExecutablePath(path.data(), &size)) throw std::runtime_error("Cannot locate executable");
  return std::filesystem::weakly_canonical(path.data());
}
inline std::filesystem::path resources(const std::filesystem::path& exe = executable()) {
  const auto directory = exe.parent_path();
  return directory.filename() == "MacOS" ? directory.parent_path() / "Resources" : directory;
}
// The launcher hashes the same game the host loads. Universal bundles ship one
// game per CPU slice, while single-architecture bundles ship melee_game.so.
inline std::filesystem::path game_library(const std::filesystem::path& exe = executable()) {
  const auto root = resources(exe);
#if defined(__aarch64__)
  const auto slice = root / "melee_game-arm64.so";
#else
  const auto slice = root / "melee_game-x86_64.so";
#endif
  std::error_code ec;
  return std::filesystem::is_regular_file(slice, ec) ? slice : root / "melee_game.so";
}
} // namespace mac_host
