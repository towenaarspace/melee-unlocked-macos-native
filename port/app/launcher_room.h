// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_room_state.h"
#include <functional>
namespace launcher::room {
struct Callbacks {
  std::function<std::string(int)> available; // Empty when the selected version can launch.
  std::function<void(int, const std::string&, bool, const std::string&)> launch;
  std::function<void()> changed;
  std::string version, directory;
  std::function<std::string()> hosted_room;   // this PC's game: the Friends room it hosts now, "" while none (Start)
  std::function<bool(const std::string& user, const std::string& name)> is_friend;   // the host's YouGame friend check
};
void init(Callbacks callbacks);
// privacy (Privacy, launcher_room_state.h) and pass: a room this launcher creates; pass when joining: the one typed.
void open(const std::string& code, int variant, bool public_room, int privacy = kPublic, const std::string& pass = {});
void allow(const std::string& user);   // host: an invited player may join even a friends-only or private room
std::string locked_code();             // host: this room's code while it has a password, else ""
void start();
// This player's game closed, or could not open: the party is back in the launcher and may Start again. arena: only the
// handoff of that room ("" the current one).
void game_ended(const std::string& arena = {}, const std::string& error = {});
void invite();
bool chat_send(const std::string& expected_room_code, const std::string& text);
bool test_loopback_room();  // isolated launcher fixture, never a production login override
void leave();
void shutdown();
State current();
}
