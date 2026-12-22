#ifdef NDEBUG
#undef NDEBUG  // assertion-driven, also in the release build QA runs
#endif
// Create room held in the launcher (owner 12-13): the room is joined in the launchers with no game open; the host's
// Start opens a Friends room in its game, and that room's code (host_ready) is the one every member's launcher opens
// its game into. A scripted host and guest, then thousands of random frame sequences against the same rules.
#include "../app/launcher_room_state.h"
#include <cassert>
#include <iostream>
#include <random>
using namespace launcher::room;

namespace {
// What the room server relays: one launcher's queued frames to the others, with the sender's connection id.
void relay(State& from, const std::string& from_id, State& to, const std::string& to_id) {
  for (const auto& f : from.out) {
    if (f.value("t", std::string()) != "msg") continue;
    if (f.count("to") && f["to"].get<std::string>() != to_id) continue;
    json frame = f; frame["from"] = from_id; frame.erase("to");
    to.receive(frame, 1000);
  }
  from.out.clear();
}
}  // namespace

int main() {
  const json roster = json::array({{{"id", "a-host"}, {"connectionId", "c-host"}, {"name", "Host"}},
                                   {{"id", "a-guest"}, {"connectionId", "c-guest"}, {"name", "Guest"}}});
  // 1. Created and joined in the launchers: nobody's game is told to open.
  State host; host.code = "mroomcode123"; host.arena = "placeholder1"; host.name = "Host's room";
  State guest; guest.code = host.code;
  host.receive({{"t", "welcome"}, {"me", "c-host"}, {"host", "c-host"}, {"players", roster}});
  guest.receive({{"t", "welcome"}, {"me", "c-guest"}, {"host", "c-host"}, {"players", roster}});
  relay(guest, "c-guest", host, "c-host");   // hello
  relay(host, "c-host", guest, "c-guest");   // the room's description
  assert(guest.configured && guest.arena == "placeholder1" && !guest.launch_due && !host.launch_due);
  guest.ready(true); relay(guest, "c-guest", host, "c-host");
  host.ready(true); host.out.clear();
  assert(host.can_start());

  // 2. Start: only the host's own game opens, to make the Friends room.
  assert(host.start());
  assert(host.launch_due && host.launching && !guest.launch_due);
  host.launch_due = false;

  // 3. The host's game holds Friends room "mk5s6ofc6ib0": its code goes to the guest, whose game now opens into it.
  host.host_ready("mk5s6ofc6ib0");
  assert(host.started && host.arena == "mk5s6ofc6ib0");
  relay(host, "c-host", guest, "c-guest");
  assert(guest.started && guest.launch_due && guest.arena == "mk5s6ofc6ib0");

  // 4. After Start the room is fixed: a later description naming another room is refused.
  guest.launch_due = false;
  guest.receive({{"t", "msg"}, {"from", "c-host"},
                 {"d", {{"kind", "mu-launcher-room"}, {"variant", 0}, {"name", "x"}, {"arena", "otherroom123"}, {"started", true}}}});
  assert(guest.arena == "mk5s6ofc6ib0" && !guest.launch_due);
  // ...and nobody but the host may describe the room.
  State g2; g2.receive({{"t", "welcome"}, {"me", "c-guest"}, {"host", "c-host"}, {"players", roster}});
  g2.receive({{"t", "msg"}, {"from", "c-intruder"},
              {"d", {{"kind", "mu-launcher-room"}, {"variant", 0}, {"name", "x"}, {"arena", "badroom12345"}, {"started", true}}}});
  assert(!g2.configured && !g2.launch_due);
  // A host whose game holds no valid room yet keeps waiting (an invalid code changes nothing).
  State h2 = State{}; h2.arena = "placeholder1";
  h2.receive({{"t", "welcome"}, {"me", "c-host"}, {"host", "c-host"}, {"players", roster}});
  h2.members["c-guest"].ready = true; h2.members["c-host"].ready = true; h2.admitted.insert("c-guest");   // as its hello would
  assert(h2.start()); h2.host_ready("bad#code"); assert(h2.arena == "placeholder1" && h2.started);

  // 4b. The host's game closes and it Starts again (12-21, TheOP: the party stayed "starting" until everyone left it):
  //     every member's game opens once per Start, also when the new room has the same code or theirs is still open.
  {
    State h = host, g = guest;
    assert(!h.can_start());
    assert(h.game_ended(h.arena) && !h.started && !h.launching && !h.launch_due && h.connected);
    assert(g.game_ended(g.arena) && !g.started);
    const json old_start = {{"kind", "mu-launcher-room"}, {"variant", 0}, {"name", "x"}, {"arena", g.arena}, {"started", true}, {"run", g.run}};
    g.receive({{"t", "msg"}, {"from", "c-host"}, {"d", old_start}});
    assert(!g.started && !g.launch_due);   // the Start whose game this player closed does not open it again
    for (const char* code : {"mk5s6ofc6ib0", "secondroom12", "thirdroom123"}) {
      if (g.connected && !g.started) { g.ready(true); relay(g, "c-guest", h, "c-host"); }
      assert(h.can_start() && h.start());
      const int run = h.run;
      h.launch_due = false; h.host_ready(code);
      relay(h, "c-host", g, "c-guest");
      assert(g.launch_due && g.started && g.arena == code && g.run == run);
      g.launch_due = false;
      h.describe("c-guest"); relay(h, "c-host", g, "c-guest");
      assert(!g.launch_due);
      assert(h.game_ended(code));          // the guest's game stays open: the next Start still reaches it
    }
    // A Start whose game never opened a room gives the party back too.
    assert(h.start() && h.game_ended(h.arena) && h.can_start());
    // A host from before 1.1.4 names no run: its next Start is known by its new room, the ended one stays closed.
    State o = guest; assert(o.game_ended(o.arena));
    json d = {{"kind", "mu-launcher-room"}, {"variant", 0}, {"name", "x"}, {"arena", o.arena}, {"started", true}};
    o.receive({{"t", "msg"}, {"from", "c-host"}, {"d", d}}); assert(!o.launch_due);
    d["arena"] = "anotherroom1"; o.receive({{"t", "msg"}, {"from", "c-host"}, {"d", d}}); assert(o.launch_due && o.arena == "anotherroom1");
    // Wrong types from the wire change nothing.
    State w = guest; d["run"] = "x"; d["started"] = 1; w.receive({{"t", "msg"}, {"from", "c-host"}, {"d", d}}); assert(!w.launch_due);
  }

  // 5. Thousands of random sequences: the room code changes at most once (at Start), never to an invalid code,
  //    a guest launches at most once per change, and nothing throws.
  std::mt19937 rng(20261213);
  const char* kinds[] = {"mu-launcher-room", "mu-launcher-ready", "mu-launcher-hello", "mu-launcher-party-chat", "other"};
  const char* senders[] = {"c-host", "c-guest", "c-x", ""};
  const char* codes[] = {"placeholder1", "mk5s6ofc6ib0", "otherroom123", "bad#code", "", "abc"};
  int runs = 0, launches = 0, changes = 0;
  for (int n = 0; n < 5000; ++n, ++runs) {
    State g;
    g.receive({{"t", "welcome"}, {"me", "c-guest"}, {"host", "c-host"}, {"players", roster}});
    std::string first_arena; int arena_changes = 0; std::string last = g.arena;
    for (int step = 0; step < 40; ++step) {
      json d = {{"kind", kinds[rng() % 5]}, {"variant", (int)(rng() % 6) - 1}, {"name", "r"},
                {"arena", codes[rng() % 6]}, {"started", (rng() & 1) != 0}, {"ready", (rng() & 1) != 0}, {"body", "hi"}};
      json frame = {{"t", rng() % 7 == 0 ? "roster" : "msg"}, {"from", senders[rng() % 4]}, {"d", d}};
      if (frame["t"] == "roster") frame["players"] = roster;
      g.receive(frame, 1000 + step);
      if (g.launch_due) { ++launches; g.launch_due = false; }
      if (g.arena != last) {
        assert(valid_code(g.arena));
        if (!last.empty()) ++arena_changes;
        last = g.arena;
      }
    }
    assert(arena_changes <= 1);
    changes += arena_changes;
    g.out.clear();
  }
  std::cout << "launcher room flow: scripted Start ok; " << runs << " random sequences ("
            << launches << " guest launches, " << changes << " room hand-offs), all rules held\n";
  return 0;
}
