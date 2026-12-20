// The Mac desktop's own ways for what Linux does with xdg-open, xdg-mime and gio trash: open a link or folder,
// ask whether an app handles a link type, and move a file to the Trash (Finder's Put Back works).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>

namespace mac_desktop {
bool game_running();
// /usr/bin/open on a link, file or folder; background: the opened app does not come to the front (open -g).
bool open(const std::string& target, bool background = false);
// An installed app takes <scheme>:// links (LaunchServices), as the Info.plist of the YouGame app declares.
bool handles_scheme(const std::string& scheme);
// The Trash, as Finder does it. why: the system's reason when it fails.
bool trash(const std::string& path, std::string* why = nullptr);
}
