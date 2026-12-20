// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "launcher_core.h"
#include <QString>
#include <algorithm>
#include <map>
#include <set>

namespace mac_lobby {
// The same mockup units and preference as the Windows room/chat divider.
// Keep enough real pixels for the SwiftUI chat at minimum window size.
inline int room_width(int requested, double scale) {
  return std::clamp(requested, 360, std::min(478, int(704 - 182 / std::clamp(scale, 0.75, 1.0))));
}

// Filter the snapshot before both painting and dispatch. The source room code,
// never a position in an unfiltered array, is the target for Watch.
inline void matches(core::yglobby::Data& lobby, int category, const QString& search) {
  const auto query = search.trimmed();
  auto contains = [&](const std::string& value) {
    return QString::fromStdString(value).contains(query, Qt::CaseInsensitive);
  };
  std::set<std::string> aliases;
  if (!query.isEmpty())
    for (const auto& player : lobby.players)
      if (contains(player.code)) aliases.insert(player.name);
  auto player_matches = [&](const auto& p) { return contains(p.name) || aliases.count(p.name); };
  auto& live = lobby.live;
  std::map<std::string, int> counts;
  for (const auto& game : live) ++counts[game.code];
  live.erase(std::remove_if(live.begin(), live.end(), [&](const auto& game) {
    if (game.code.empty() || counts[game.code] != 1 || (category && game.kind != category - 1)) return true;
    return !query.isEmpty() && !std::any_of(game.a.begin(), game.a.end(), player_matches) &&
           !std::any_of(game.b.begin(), game.b.end(), player_matches);
  }), live.end());
  std::stable_sort(live.begin(), live.end(), [](const auto& x, const auto& y) { return x.viewers > y.viewers; });
}
}  // namespace mac_lobby
