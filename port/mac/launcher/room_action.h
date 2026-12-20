// Resolve a previously drawn row against the latest public room listing.
// Reordering is safe. Never turn a stale Watch into a Join, or vice versa.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_core.h"

namespace mac_room {
using Room = core::yglobby::Room;

enum class Action { Changed, Unsupported, Full, Watch, JoinParty, JoinGame };

inline Action select(const std::vector<Room>& rooms, const Room& shown, Room* result) {
  if (shown.code.empty()) return Action::Changed;
  const Room* found = nullptr;
  for (const auto& room : rooms) {
    if (room.code != shown.code) continue;
    if (found || room.in_game != shown.in_game || room.native_mode != shown.native_mode) return Action::Changed;
    found = &room;
  }
  if (!found) return Action::Changed;
  *result = *found;
  if (!found->supported) return Action::Unsupported;
  if (found->in_game) return Action::Watch;
  if (found->players >= found->size) return Action::Full;
  return found->native_mode == "mu-launcher" ? Action::JoinParty : Action::JoinGame;
}
}  // namespace mac_room
