// SPDX-License-Identifier: GPL-2.0-or-later
// Test only the directory conversion used by the lobby. No sign-in or network calls.
#include "win_ui.h"
#include <iostream>

namespace fs = std::filesystem;
#define REQUIRE(test) do { if (!(test)) { std::cerr << "Failed line " << __LINE__ << " " #test "\n"; return 1; } } while (0)

int main() {
  REQUIRE(std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("HOME") && std::getenv("TMPDIR"));
  const fs::path root = std::getenv("HOME");
  REQUIRE(fs::equivalent(root, std::getenv("TMPDIR")) && fs::equivalent(root, fs::current_path()));
  unsigned tested = 0;
  for (const auto name : {"plain", "Two Words", u8"Café", u8"Cafe\u0301", u8"日本語", u8"العربية", u8"사용자", u8"🎮 Player"}) {
    const auto home = root / (std::to_string(tested++) + "-" + name);
    REQUIRE(fs::create_directories(home / "Library"));
    REQUIRE(setenv("HOME", home.c_str(), 1) == 0);
    const auto expected = home / "Library/Application Support/Melee Unlocked";
    for (int attempt = 0; attempt < 2; ++attempt) {
      wchar_t* result = nullptr;
      REQUIRE(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &result) == S_OK && result);
      const auto actual = fs::path(result) / L"Melee Unlocked";
      CoTaskMemFree(result);
      REQUIRE(actual == expected && fs::is_directory(actual));
      struct stat info{};
      REQUIRE(stat(actual.c_str(), &info) == 0 && (info.st_mode & 0777) == 0700);
      if (attempt == 0) REQUIRE(chmod(actual.c_str(), 0755) == 0);
    }
  }
  wchar_t* unused = nullptr;
  REQUIRE(unsetenv("HOME") == 0);
  REQUIRE(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &unused) == E_FAIL && !unused);
  REQUIRE(setenv("HOME", "", 1) == 0);
  REQUIRE(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &unused) == E_FAIL && !unused);
  std::cout << "PASS " << tested << " home paths, first use and reopen, owner-only mode, missing and empty HOME\n";
}
