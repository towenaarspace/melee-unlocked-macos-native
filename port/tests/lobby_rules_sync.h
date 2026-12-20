// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
static void sync_rules_x_for_test(Session& s) {
  if (!s.is_host() || s.doubles()) return;
  const auto& state = s.state();
  const std::string host_id = state.seats[(size_t)state.host].id;
  s.set_host_connection("test-" + host_id);
  json participants = json::array();
  for (const auto& seat : state.seats) if (seat.kind == Kind::Human && !seat.id.empty())
    participants.push_back({{"id", seat.id}, {"connectionId", "test-" + seat.id}, {"localIndex", 0}});
  s.set_room_participants(participants);
  Session::RulesX defaults{{0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 10, 0}};
  CHECK(s.set_rules_x(defaults));
  for (const auto& seat : state.seats) if (seat.kind == Kind::Human && seat.id != s.state().seats[(size_t)state.host].id) {
    json ack = {{"t", "msg"}, {"from", "test-" + seat.id},
                {"d", {{"kind", "mu-rules-x-ack"}, {"v", 1}, {"id", seat.id}, {"rev", 1}}}};
    s.receive(ack);
  }
}
