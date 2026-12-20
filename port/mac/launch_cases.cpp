// SPDX-License-Identifier: GPL-2.0-or-later
#include "../app/launcher_room_state.h"

// Each nibble encodes a player (0..7) and a join or leave. Replay the
// stand-in's resulting seat assignment through the launcher's room state.
extern "C" int check_room(unsigned id, unsigned seats, int leader) {
  using namespace launcher::room;
  State room;
  json players = json::array();
  for (unsigned i = 0; i < 4; ++i) {
    unsigned p = (seats >> (4*i)) & 15;
    if (p < 8) players.push_back({{"id",std::to_string(p)},{"name","Guest"+std::to_string(p)}});
  }
  std::string host = std::to_string(leader);
  room.receive({{"t","welcome"},{"me",host},{"host",host},{"players",players}});
  if (room.members.size() != players.size()) return 1;
  if (leader < 0) return room.can_start() ? 2 : 0;
  if (!room.hosting() || !room.members.count(host)) return 3;
  room.privacy = id % 3;
  room.is_friend = [id](auto&,auto&) { return (id & 16) != 0; };
  bool ready = true;
  for (auto& [key,m] : room.members) {
    const int p = key[0]-'0';
    bool invited = (id >> (p+8)) & 1;
    if (invited) room.invited.insert(key);
    bool allow = !room.privacy || invited || (room.privacy == 1 && (id & 16));
    if (room.admission(m,"").empty() != allow) return 4;
    if (allow) room.admitted.insert(key);
    m.ready = (id >> p) & 1;
    if (allow || key == host) ready &= m.ready;
  }
  if (room.can_start() != ready) return 5;
  const char* texts[] = {"hello", "こんにちは", "مرحبا", "   "};
  unsigned kind = id >> 18;
  if (room.party_say(texts[kind], 6000) != (kind != 3)) return 6;
  if (room.chat.size() != (kind != 3)) return 7;
  room.receive({{"t","leave"},{"players",json::array()}});
  return !room.members.empty() || room.can_start() ? 8 : 0;
}
