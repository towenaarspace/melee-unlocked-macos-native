// Native macOS file and folder pickers for the launcher (NSOpenPanel).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>

namespace mac_dialogs {
// patterns: space-separated globs as the Linux launcher passes them ("*.iso *.gcm"); "" for any file.
// Returns the chosen path, or "" when cancelled.
std::string choose_file(const std::string& title, const std::string& patterns);
std::string choose_folder(const std::string& title);
}
