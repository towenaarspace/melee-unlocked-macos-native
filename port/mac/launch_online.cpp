// SPDX-License-Identifier: GPL-2.0-or-later
// Feed the private room's actual setup through the same decoder and planner as the game.
#include "../runtime/hle/yougame_lobby_setup.h"

extern "C" int check_online_pair(const char* frame, const char* first, const char* second) {
  using namespace yougame::lobby;
  try {
    const auto in = decode(json::parse(frame));
    if (in.why || in.op != Op::Setup) return 1;
    const auto a = plan(in.setup, first, "settings", "card");
    const auto b = plan(in.setup, second, "settings", "card");
    if (!a.ok || !b.ok) return 2;
    if (a.humans != 2 || a.ports != 2 || a.machines != 2 || a.local_port != 0 || b.local_port != 1) return 3;
    if (a.ids != b.ids || a.ids.at(0) != first || a.ids.at(1) != second) return 4;
    if (a.match_id.empty() || a.frozen != b.frozen || setup_digest(a) != setup_digest(b)) return 5;
    if (a.input_delay != in.setup.input_delay || a.stage != in.setup.stage) return 6;
    for (int i = 0; i < 2; ++i)
      if (!(a.port[i].pick == in.setup.seats.at(i).pick) || !(a.port[i].pick == b.port[i].pick)) return 7;
    return 0;
  } catch (...) {
    return 8;
  }
}
