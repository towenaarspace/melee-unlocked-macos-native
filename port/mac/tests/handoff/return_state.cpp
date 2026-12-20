// SPDX-License-Identifier: GPL-2.0-or-later
// No service or game access. Exercise the real Apple launcher party state.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "launcher_room_state.h"
#include <cassert>
#include <iostream>
#include <random>
using namespace launcher::room;

static void relay(State& from, State& to) {
  const auto messages = std::move(from.out);
  from.out.clear();
  for (auto frame : messages) {
    if (frame.count("to") && frame["to"] != to.me) continue;
    frame["from"] = from.me;
    frame.erase("to");
    to.receive(frame);
  }
}

static void deliver(State& to, const std::string& from, json data) {
  to.receive({{"t", "msg"}, {"from", from}, {"d", std::move(data)}});
}

int main() {
  const json roster = json::array({{{"id", "host"}, {"name", "Host"}},
                                    {{"id", "guest"}, {"name", "Guest"}}});
  State host, guest;
  host.code = guest.code = "partycode001";
  host.privacy = kInviteOnly;
  host.invited.insert("guest");
  host.arena = "firstarena01";
  host.pass = std::string(12, '_');
  const Member invited{"Guest", false, "guest"};
  assert(!host.admission(invited, "").empty());
  guest.pass = host.pass;
  assert(host.admission(invited, guest.pass).empty());
  host.receive({{"t", "welcome"}, {"me", "host"}, {"host", "host"}, {"players", roster}});
  guest.receive({{"t", "welcome"}, {"me", "guest"}, {"host", "host"}, {"players", roster}});
  host.ready(true);
  host.out.clear();
  relay(guest, host);
  relay(host, guest);
  guest.ready(true);
  relay(guest, host);
  assert(host.can_start() && host.admitted.count("guest"));
  const auto hello = guest.hello();

  // An early host exit must cancel its pending handoff without starting the guest.
  assert(host.start());
  host.launch_due = false;
  assert(!host.game_ended("otherarena01"));
  assert(host.game_ended(host.arena));
  host.host_ready(host.arena);
  assert(host.can_start() && !host.started && !guest.launch_due && host.out.empty());

  std::mt19937 rng(190012);
  int host_first = 0, guest_first = 0;
  for (int i = 0; i < 10000; ++i) {
    assert(host.can_start() && host.start() && !host.start());
    const auto previous = host.arena;
    const std::string target = "arena" + std::to_string(1000000+i);
    host.arena = target;
    host.launch_due = false;
    host.host_ready(target);
    assert(host.started && !host.can_start() && !host.members.at("guest").ready);
    const auto started = host.out.back().at("d");
    relay(host, guest);
    assert(guest.launch_due && guest.started && guest.arena == target);
    guest.launch_due = false;
    deliver(guest, "host", started);
    assert(!guest.launch_due);
    assert(!host.game_ended(previous) && !guest.game_ended(previous));
    State departed = host;
    departed.receive({{"t", "leave"}, {"host", "host"},
                      {"players", json::array({{{"id", "host"}, {"name", "Host"}}})}});
    assert(departed.game_members.empty() && departed.game_ended(target) && departed.can_start());

    const bool first = rng() % 2;
    if (first) {
      ++host_first;
      assert(host.game_ended(target) && !host.can_start());
    } else {
      ++guest_first;
    }
    deliver(host, "guest", {{"kind", "mu-launcher-ready"}, {"ready", true}});
    deliver(host, "guest", {{"kind", "mu-launcher-returned"}, {"arena", previous}});
    deliver(host, "other", {{"kind", "mu-launcher-returned"}, {"arena", target}});
    deliver(host, "guest", {{"kind", "mu-launcher-returned"}, {"arena", 7}});
    assert(!host.can_start() && !host.members.at("guest").ready);
    assert(guest.game_ended(target) && !guest.game_ended(target));
    relay(guest, host);
    assert(host.members.at("guest").ready);
    if (!first) {
      assert(!host.can_start());
      deliver(host, "guest", hello);
      relay(host, guest);
      assert(host.members.at("guest").ready);
      assert(host.game_ended(target));
    }
    deliver(guest, "host", started);
    assert(!guest.started && !guest.launch_due);
    assert(!host.game_ended(target) && !host.launching && !host.started && host.can_start());
    assert(host.members.size() == 2 && host.code == guest.code && host.admitted.count(guest.me));
  }
  std::cout << "Apple party returns, host first " << host_first << ", guest first " << guest_first << '\n';
}
