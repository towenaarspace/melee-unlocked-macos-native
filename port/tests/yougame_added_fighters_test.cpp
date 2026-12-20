// SPDX-License-Identifier: GPL-2.0-or-later
// A mod's added fighters in a YouGame Friends room (yougame_added_fighters.h): the stand-in the room gets, the
// message's exact bytes and its refusals, and the frozen setup each game plays with every seat's real fighter (the
// block it writes is what the setup hash covers).
#include "yougame_added_fighters.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace yougame::lobby;
namespace af = yougame::added_fighters;

static const size_t kBlock = 0x138;

// Four seats: two people (ports 0 and 1, each on its own machine), then two CPUs; teams on.
static Plan room(const Pick& a, const Pick& b, const char* me) {
  json seats = json::array();
  seats.push_back({{"seat", 0}, {"port", 0}, {"kind", "human"}, {"id", "human-a"}, {"name", "A"}, {"char", a.ch}, {"color", a.color}, {"team", a.team}});
  seats.push_back({{"seat", 1}, {"port", 1}, {"kind", "human"}, {"id", "human-b"}, {"name", "B"}, {"char", b.ch}, {"color", b.color}, {"team", b.team}});
  seats.push_back({{"seat", 4}, {"port", 2}, {"kind", "cpu"}, {"id", "cpu:4"}, {"name", "CPU 5"}, {"char", 9}, {"color", 0}, {"team", 1}, {"level", 3}});
  seats.push_back({{"seat", 5}, {"port", 3}, {"kind", "cpu"}, {"id", "cpu:5"}, {"name", "CPU 6"}, {"char", 2}, {"color", 0}, {"team", 1}, {"level", 3}});
  const json f = {{"t", "yg.mu.lobby"}, {"v", 1}, {"op", "setup"}, {"mode", "teams"}, {"rev", 9}, {"matchId", "lobby-1"}, {"seed", 77}, {"seats", seats},
                  {"rules", {{"teams", true}, {"friendlyFire", false}, {"mode", "stock"}, {"stocks", 4}, {"minutes", 8}, {"pause", false}}},
                  {"stage", 31}};
  Incoming in = decode(f);
  CHECK(in.op == Op::Setup && !in.why);
  Plan p = plan(in.setup, me);
  CHECK(p.ok);
  return p;
}

static std::vector<unsigned char> wire(const af::Message& m) {
  std::vector<unsigned char> b(af::kWireMax);
  b.resize(af::encode(m, b.data(), b.size()));
  return b;
}

int main() {
  // ---- what the room gets ----
  CHECK(!af::added(0) && !af::added(25) && af::added(26) && af::added(46) && !af::added(0xFF));
  CHECK(af::room_pick(24, 3, 1) == (Pick{24, 3, 1}));                  // a standard fighter as it is
  CHECK(af::room_pick(46, 4, 1) == (Pick{af::kStandIn, 0, 1}));        // an added one: the stand-in, its team kept
  CHECK(af::room_pick(46, 4, 1).ch <= kCharMax);

  // ---- the message ----
  const Pick stand0 = af::room_pick(46, 2, 0), stand1 = af::room_pick(39, 0, 0);
  Plan a = room(stand0, stand1, "human-a"), b = room(stand0, stand1, "human-b");
  CHECK(af::key(a) == af::key(b));
  af::Message ma;
  ma.sender = 0; ma.key = af::key(a); ma.count = 1;
  ma.seat[0] = {0, 46, 2, stand0};
  af::Message mb;
  mb.sender = 1; mb.key = af::key(b); mb.count = 1;
  mb.seat[0] = {1, 39, 0, stand1};
  const auto wa = wire(ma), wb = wire(mb);
  CHECK(wa.size() == af::kHeader + af::kSeatBytes && wa[0] == 'M' && wa[1] == 'U' && wa[2] == 'F' && wa[3] == af::kVersion);
  af::Message back;
  CHECK(af::decode(wa.data(), wa.size(), &back) && back.sender == 0 && back.key == ma.key && back.count == 1 &&
        back.seat[0].port == 0 && back.seat[0].ch == 46 && back.seat[0].costume == 2 && back.seat[0].stand_in == stand0);
  af::Message none;
  none.sender = 1; none.key = af::key(a);
  const auto wn = wire(none);
  CHECK(wn.size() == af::kHeader && af::decode(wn.data(), wn.size(), &back) && back.count == 0);
  // Refused: shorter, longer, another version, a standard fighter, a costume out of range, a seat named twice.
  CHECK(!af::decode(wa.data(), wa.size() - 1, &back));
  { auto x = wa; x.push_back(0); CHECK(!af::decode(x.data(), x.size(), &back)); }
  { auto x = wa; x[3] = 2; CHECK(!af::decode(x.data(), x.size(), &back)); }
  { auto x = wa; x[af::kHeader + 1] = 25; CHECK(!af::decode(x.data(), x.size(), &back)); }
  { auto x = wa; x[af::kHeader + 2] = af::kCostumeMax + 1; CHECK(!af::decode(x.data(), x.size(), &back)); }
  { auto x = wa; x[af::kHeader + 3] = 5; CHECK(!af::decode(x.data(), x.size(), &back)); }
  {
    af::Message twice = ma; twice.count = 2; twice.seat[1] = twice.seat[0];
    const auto x = wire(twice);
    CHECK(x.size() == af::kHeader + 2 * af::kSeatBytes && !af::decode(x.data(), x.size(), &back));
  }
  { af::Message three = ma; three.count = 3; CHECK(wire(three).empty()); }

  // ---- the match each game plays ----
  // Both games put both messages in, in either order: the same setup, the same block.
  std::string why;
  Plan pa = a, pb = b;
  CHECK(af::apply(ma, 0, &pa, &why) && af::apply(mb, 1, &pa, &why));
  CHECK(af::apply(mb, 1, &pb, &why) && af::apply(ma, 0, &pb, &why));
  CHECK(pa.port[0].pick == (Pick{46, 2, 0}) && pa.port[1].pick == (Pick{39, 0, 0}));
  CHECK(pa.port[2].pick == a.port[2].pick && pa.port[3].pick == a.port[3].pick);   // CPUs as the room froze them
  std::vector<uint8_t> ba(kBlock, 0), bb(kBlock, 0);
  CHECK(apply(pa, ba.data(), ba.size()) && apply(pb, bb.data(), bb.size()));
  CHECK(ba == bb);
  CHECK(ba[0x60] == 46 && ba[0x63] == 2 && ba[0x60 + 0x24] == 39 && ba[0x63 + 0x24] == 0);
  CHECK(ba[0x60 + 2 * 0x24] == 9 && ba[0x60 + 3 * 0x24] == 2 && ba[0x69] == 0 && ba[0x69 + 2 * 0x24] == 1);
  CHECK(ba[0xF] == 31 && ba[0x8] == 1);   // the stage and teams stay the room's
  // A game that misses one message plays another block: the setup hash refuses it.
  Plan partial = a;
  CHECK(af::apply(ma, 0, &partial, &why));
  std::vector<uint8_t> bp(kBlock, 0);
  CHECK(apply(partial, bp.data(), bp.size()) && bp != ba);
  // Another costume than the one sent: another block too.
  { af::Message skew = ma; skew.seat[0].costume = 3; Plan s = a; CHECK(af::apply(skew, 0, &s, &why));
    std::vector<uint8_t> bs(kBlock, 0); CHECK(apply(s, bs.data(), bs.size()) && bs != bp); }

  // Refused: another match, a sender claiming another port, a seat that is not the sender's, a CPU's seat, a seat whose
  // frozen pick is not the stand-in named.
  { Plan x = a; af::Message m = ma; m.key ^= 1; CHECK(!af::apply(m, 0, &x, &why)); }
  { Plan x = a; CHECK(!af::apply(ma, 1, &x, &why)); }
  { Plan x = a; af::Message m = ma; m.seat[0].port = 1; CHECK(!af::apply(m, 0, &x, &why)); }
  { Plan x = a; af::Message m = ma; m.seat[0].port = 2; CHECK(!af::apply(m, 0, &x, &why)); }
  { Plan x = room(Pick{24, 0, 0}, stand1, "human-a"); af::Message m = ma; m.key = af::key(x); CHECK(!af::apply(m, 0, &x, &why)); }
  { Plan x = a; af::Message m = ma; m.seat[0].stand_in.team = 1; CHECK(!af::apply(m, 0, &x, &why)); }
  // A message with no seats changes nothing.
  { Plan x = a; CHECK(af::apply(none, 1, &x, &why) && x.port[1].pick == stand1); }

  std::puts("yougame_added_fighters_test: ok");
  return 0;
}
