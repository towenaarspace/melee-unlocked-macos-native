#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../app/launcher_room_directory.h"
#include "../app/launcher_room_sharing.h"
#include "../app/launcher_room_snapshot.h"
#include <cassert>
#include <iostream>

using namespace launcher::room_directory;

int main() {
  const json rooms = json::array({
      {{"code", "room12345678"}, {"mode", "singles"}, {"players", 2}, {"size", 4},
       {"name", "Friends room"}, {"host", "Host"}, {"rules", "Items off"}},
      {{"code", "room13572468"}, {"mode", "ffa"}, {"players", 3}, {"size", 6},
       {"name", "Friends v2 room"}, {"host", "Host"}, {"rules", "Items off"}},
      {{"code", "room97531864"}, {"mode", "squad"}, {"players", 2}, {"size", 6},
       {"name", "Squad room"}, {"host", "Host"}, {"rules", "Squad"}},
      {{"code", "oldroom12345"}, {"mode", "mu-launcher"}, {"players", 1}, {"size", 8}},
      {{"code", "room23456789"}, {"mode", "teams"}, {"players", 4}, {"size", 4}},
      {{"code", "room34567890"}, {"mode", "singles"}, {"players", 2}, {"size", 6}},
      {{"code", "bad#code"}, {"mode", "singles"}, {"players", 1}, {"size", 2}},
      {{"code", "room45678901"}, {"mode", "singles"}, {"players", 5}, {"size", 4}},
      {{"code", "room56789012"}, {"mode", "invalid mode"}, {"players", 1}, {"size", 4}},
      {{"code", "room67890123"}, {"mode", "default"}, {"players", 1}, {"size", 2}},
  });
  const auto parsed = parse(rooms);
  assert(parsed.size() == 7);   // the launcher-held room is listed (12-13)
  assert(parsed[0].code == "room12345678" && parsed[0].players == 2 && parsed[0].size == 4);
  assert(parsed[0].name == "Friends room" && parsed[0].host == "Host" && parsed[0].rules == "Items off");
  assert(parsed[0].supported && parsed[0].joinable() && parsed[0].kind == Kind::Singles);
  assert(parsed[1].code == "room13572468" && parsed[1].kind == Kind::FreeForAll &&
         parsed[1].supported && parsed[1].joinable() && parsed[1].size == 6);
  assert(parsed[2].code == "room97531864" && parsed[2].kind == Kind::Teams && parsed[2].supported && parsed[2].joinable());
  assert(parsed[3].code == "oldroom12345" && parsed[3].mode == "mu-launcher" && parsed[3].supported && parsed[3].joinable() &&
         parsed[3].kind == Kind::FreeForAll);
  assert(parsed[4].kind == Kind::Teams && !parsed[4].supported && !parsed[4].joinable());
  assert(parsed[5].mode == "singles" && parsed[5].size == 6 && parsed[5].supported && parsed[5].joinable());
  assert(parsed[6].mode == "default" && !parsed[6].supported && !parsed[6].joinable());
  assert(parsed[0].mode == "singles");
  assert(::yougame::friends_room_contract::launcher_join_seats("singles", 2) == 2);
  assert(::yougame::friends_room_contract::launcher_join_seats("ffa", 6) == 6);
  assert(::yougame::friends_room_contract::launcher_join_seats("squad", 2) == 6);
  assert(::yougame::friends_room_contract::launcher_join_seats("teams", 6) == 0);
  assert(!valid_code("short") && !valid_code("room#123"));
  assert(::yougame::friends_room_contract::valid_join("room123456", 6));
  assert(!::yougame::friends_room_contract::valid_join("room123456", 5));
  const auto lookup = [&](const std::string& text, int seats = 4) {
    return select_join(text, parsed, "SELF#11", seats);
  };
  const auto check = [](const JoinTarget& found, const std::string& code, int seats) {
    if (found.error != JoinError::None || found.code != code || found.seats != seats)
      std::cerr << "Expected " << code << " / " << seats << ", got " << found.code << " / "
                << found.seats << ", error " << static_cast<int>(found.error) << '\n';
    assert(found.error == JoinError::None && found.code == code && found.seats == seats);
  };
  check(lookup("  ROOM12345678\r\n"), "room12345678", 4);
  check(lookup("Friends V2 ROOM", 2), "room13572468", 6);
  check(lookup("Squad room", 2), "room97531864", 6);
  check(lookup("https://example.test/invite/ROOM97531864/?from=chat#copy", 4), "room97531864", 6);
  check(lookup("http://example.test/invite/newcode5123", 2), "newcode5123", 2);
  check(lookup("  fox#123 ", 2), ::yougame::friends_room_contract::home_room("FOX#123"), 6);
  check(lookup(u8"\uFF26\uFF2F\uFF38\uFF03\uFF11\uFF12\uFF13", 2), ::yougame::friends_room_contract::home_room("FOX#123"), 6);
  assert(lookup("self#11").error == JoinError::OwnCode);
  assert(lookup("https://room12345678").error == JoinError::Invalid);
  assert(lookup("https://example.test?redirect=/room12345678").error == JoinError::Invalid);
  assert(lookup("https://example.test/invite/").error == JoinError::Invalid);
  assert(lookup("https://example.test/invite/abc!de1234").error == JoinError::Invalid);
  assert(lookup("short").error == JoinError::Invalid);
  assert(lookup("room23456789").error == JoinError::Unsupported);
  assert(lookup("othercode12", 5).error == JoinError::Invalid);
  auto duplicates = parsed;
  duplicates[1].name = duplicates[0].name;
  assert(select_join("Friends room", duplicates, {}, 4).error == JoinError::Ambiguous);
  check(select_join("room12345678", duplicates, {}, 2), "room12345678", 4);
  duplicates[0].players = duplicates[0].size;
  assert(select_join("room12345678", duplicates, {}, 4).error == JoinError::Full);
  const auto home = ::yougame::friends_room_contract::home_room("FOX#779");
  const std::string key = "friends-lobby-2:test";
  const auto recovered = ::yougame::friends_room_contract::admission_home(home, key);
  const auto same = [](const std::string& actual, const std::string& requested, const std::string& k) { return ::yougame::friends_room_contract::same_admission_home(actual, requested, k); };
  assert(!recovered.empty() && recovered != home);
  assert(same(home, home, key) && same(recovered, home, key));
  assert(!same(recovered, home, key + "other") && !same(recovered, "", key));
  assert(!same("", home, key) && !same(recovered, "publicroom12", key));
  assert(recovered != ::yougame::friends_room_contract::keyed_home_room(home, key));
  using launcher::room_sharing::Room;
  Room shared;
  {   // whether YouGame lists a hosted public room: only a list read after the room opened counts
    launcher::room_sharing::ListingWatch w;
    assert(w.step("roomaaaa1234", 1000, 500, false, 3).log.empty());       // read before the room
    assert(w.step("roomaaaa1234", 32000, 31000, false, 3).log.empty());    // too early to say
    const auto missing = w.step("roomaaaa1234", 80000, 77000, false, 3);
    assert(missing.missing && missing.log.find("NOT on YouGame's list after 76 s (the list has 3 rooms)") != std::string::npos);
    assert(w.step("roomaaaa1234", 110000, 107000, false, 3).log.empty());  // once
    const auto late = w.step("roomaaaa1234", 140000, 137000, true, 4);
    assert(!late.missing && late.log.find("is on YouGame's list after 136 s") != std::string::npos);
    assert(w.step("roomaaaa1234", 170000, 167000, true, 4).log.empty());
    assert(w.step("roomaaaa1234", 200000, 197000, false, 3).log.find("left YouGame's list") != std::string::npos);
    assert(w.step("roombbbb1234", 210000, 197000, false, 3).log.empty());  // another room starts over
    assert(!w.step("roombbbb1234", 240000, 227000, true, 4).log.empty());
    assert(w.step("", 250000, 249000, false, 3).log.empty() && w.code.empty());
  }
  {   // a public room YouGame leaves out is told from launcher to launcher
    namespace rs = launcher::room_sharing;
    rs::ListingWatch w;
    w.step("roomaaaa1234", 1000, 0, false, 0);
    assert(w.share);                                    // told at once: YouGame's own row wins once it has one (unlisted)
    w.step("roomaaaa1234", 32000, 31000, false, 0);
    assert(w.share);
    w.step("roomaaaa1234", 62000, 61000, true, 1);
    assert(!w.share);                                   // listed after all: taken back
    w.step("", 63000, 61000, false, 0);
    assert(!w.share);
    // a PC whose clock is wrong reads the room by YouGame's time
    assert(rs::clock_skew(1000000, 1000000) == 0 && rs::clock_skew(1000010, 1000000) == 0 && rs::clock_skew(0, 1000000) == 0);
    const int64_t wrong = 1000000 + 16 * 3600, right = wrong + rs::clock_skew(1000000, wrong);
    rs::OpenRoom seen;
    assert(right == 1000000 && !rs::parse_open(rs::make_open("roomaaaa1234", 1000000, "ffa", 6, 1), wrong, &seen) &&
           rs::parse_open(rs::make_open("roomaaaa1234", 1000000, "ffa", 6, 1), right, &seen));
    // the launcher's room and its game's room are one lobby
    rs::Room both;
    const json entry = rs::with_party(rs::make_entry(true, true, "public1234", 1000, 6, "ffa"), "m0aaaaaa1234");
    assert(entry.size() == 7 && rs::party_of(entry) == "m0aaaaaa1234" && rs::parse_entry(entry, 1010, &both) && both.code == "public1234" && both.attributes == -1);
    assert(rs::with_party(json::array(), "m0aaaaaa1234").empty() && rs::with_party(rs::make_entry(true, true, "public1234", 1000, 6, "ffa"), "").size() == 5 &&
           rs::with_party(rs::make_entry(true, true, "public1234", 1000, 6, "ffa"), "PUBLIC1234").size() == 5 && rs::party_of(json::array({1, 2})).empty());
    const std::string home = ::yougame::friends_room_contract::home_room("FOX#779");
    rs::OpenRoom r;
    assert(rs::parse_open(rs::make_open("roomaaaa1234", 5000, "ffa", 6, 1, home), 5100, &r) && r.size == 6 && r.players == 1 && r.home == home);
    assert(rs::parse_open(rs::make_open("m0aaaaaa1234", 5000, "mu-launcher", 8, 3), 5010, &r) && r.home.empty());
    assert(r.user.empty());   // the host is the entry's own key (open:<user>), never something the entry says
    assert(!rs::parse_open(rs::make_open("roomaaaa1234", 5000, "ffa", 6, 1), 5150, &r));          // old
    assert(!rs::parse_open(rs::make_open("roomaaaa1234", 5000, "ffa", 6, 1), 4900, &r));          // from the future
    assert(rs::make_open("roomaaaa1234", 5000, "ffa", 6, 6).empty() && rs::make_open("bad code", 5000, "ffa", 6, 1).empty() &&
           rs::make_open("roomaaaa1234", 5000, "ranked", 6, 1).empty());
    assert(!rs::parse_open(json::parse(R"(["roomaaaa1234",1e300,"ffa",6,1,""])"), 5000, &r));
    assert(!rs::parse_open(json::parse(R"(["roomaaaa1234",5000,"ffa",6,1,"not a home"])"), 5000, &r));
    const auto rows = rs::unlisted({{"ROOMAAAA1234", "ffa", "", 6, 1}, {"roombbbb1234", "ffa", "", 6, 1}, {"roombbbb1234", "ffa", "", 6, 2}}, {"roomaaaa1234"});
    assert(rows.size() == 1 && rows[0].code == "roombbbb1234");   // YouGame's row wins, and one row a room
  }
  {   // the codes a player's room is held under when YouGame refuses the first: host and friend agree, none repeats
    namespace c = ::yougame::friends_room_contract;
    const std::string mine = c::home_room("FOX#779"), k = "friends-lobby-2:mu-any-p2";
    const auto copies = c::admission_copies(mine, k, "1.1.6");
    assert(copies.size() == 4 && copies[0] == c::admission_home(mine, k) && copies == c::admission_copies(mine, k, "1.1.6"));
    assert(std::set<std::string>(copies.begin(), copies.end()).size() == 4);
    const auto later = c::admission_copies(mine, k, "1.1.7");
    assert(later[2] == copies[2] && later[3] != copies[3]);       // versions of one kind meet; the last is one version's own
    for (const auto& copy : copies) assert(c::valid_code(copy) && c::same_admission_home(copy, mine, k, "1.1.6"));
    assert(!c::same_admission_home(copies[1], c::home_room("FOX#780"), k, "1.1.6"));
    assert(c::open_admission_room(mine, k, "1.1.6", {}) == mine && c::open_admission_room(mine, k, "1.1.6", {mine}) == copies[0]);
    assert(c::open_admission_room(mine, k, "1.1.6", {copies[0], mine}) == copies[1]);
    assert(c::open_admission_room(mine, k, "1.1.6", {mine, copies[0], copies[1], copies[2], copies[3]}).empty());   // the host then holds a new room
    assert(c::admission_copies("notahome1234", k, "1.1.6").empty());   // a room's own code has no other
  }
  const auto public_room = launcher::room_sharing::make_entry(true, true, "public1234", 1000, 4, "singles");
  assert(public_room.size() == 5 && public_room[4] == true);
  assert(launcher::room_sharing::parse_entry(public_room, 1050, &shared));
  assert(shared.code == "public1234" && shared.size == 4 && shared.mode == "singles");
  assert(launcher::room_sharing::directory_confirms_public("public1234", {"PUBLIC1234"}, true));
  assert(!launcher::room_sharing::directory_confirms_public("public1234", {"public1234"}, false));
  assert(!launcher::room_sharing::directory_confirms_public("private12", {"public1234"}, true));
  assert(!launcher::room_sharing::parse_entry({"private12", 1000, 4, "singles"}, 1050, &shared));
  assert(launcher::room_sharing::make_entry(false, true, "public1234", 1000, 4, "singles").empty());
  assert(launcher::room_sharing::make_entry(true, false, "private12", 1000, 4, "singles").empty());
  const auto public_six = launcher::room_sharing::make_entry(true, true, "public1234", 1000, 6, "singles");
  assert(launcher::room_sharing::parse_entry(public_six, 1050, &shared) && shared.size == 6);
  const auto public_ffa = launcher::room_sharing::make_entry(true, true, "public1234", 1000, 6, "ffa");
  assert(launcher::room_sharing::parse_entry(public_ffa, 1050, &shared) && shared.mode == "ffa");
  const auto public_squad = launcher::room_sharing::make_entry(true, true, "public1234", 1000, 6, "squad");
  assert(launcher::room_sharing::parse_entry(public_squad, 1050, &shared) && shared.mode == "squad");
  assert(launcher::room_sharing::make_entry(true, true, "public1234", 1000, 6, "teams").empty());
  assert(launcher::room_sharing::make_entry(true, true, "public1234", 1000, 8, "singles").empty());
  assert(!launcher::room_sharing::parse_entry({"public1234", 1000, 8, "singles", true}, 1050, &shared));
  assert(!launcher::room_sharing::parse_entry(public_room, 1180, &shared));
  assert(!launcher::room_sharing::parse_entry(public_room, 940, &shared));
  const int allows = MU_ROOM_PERSONAL | MU_ROOM_ALLOW_20XX | MU_ASSIST_WAVEDASH | MU_ASSIST_BUFFER | MU_ASSIST_WALLJUMP;
  const auto advertised = launcher::room_sharing::make_entry(true, true, "public1234", 1000, 4, "singles", allows);
  assert(advertised.size() == 6);
  assert(launcher::room_sharing::parse_entry(advertised, 1050, &shared) && shared.attributes == allows);
  const std::vector<std::string> expected = {
    "20XX 1.03 allowed", "Tap jump off allowed", "Tilt stick allowed",
    "Wavedash Assist allowed", "Input buffer allowed", "Rivals wall jump allowed"};
  assert(room_attributes::labels(shared.attributes) == expected);
  const std::vector<std::string> blocked = {"Tap jump required", "Smash stick only"};
  assert(room_attributes::labels(MU_ROOM_PERSONAL | MU_ROOM_DENY_TAP | MU_ROOM_DENY_TILT) == blocked);
  assert(launcher::room_sharing::parse_entry(public_room, 1050, &shared) && shared.attributes == -1);
  assert(launcher::room_sharing::make_entry(true, false, "private1234", 1000, 4, "singles", allows).empty());
  assert(launcher::room_sharing::make_entry(true, true, "public1234", 1000, 4, "singles", 0xFF).size() == 5);
  auto invalid = advertised;
  invalid[5] = uint64_t{0x100000000ull} + allows;
  assert(launcher::room_sharing::parse_entry(invalid, 1050, &shared) && shared.attributes == -1);
  invalid[5] = MU_ASSIST_WAVEDASH;
  assert(launcher::room_sharing::parse_entry(invalid, 1050, &shared) && shared.attributes == -1);
  const auto room = launcher::room_snapshot::parse({
      {"active", true}, {"hosting", true}, {"in_match", true}, {"size", 6},
      {"public", true},
      {"name", "Host's Friends room"}, {"code", "room12345678"}, {"host", "Host"},
      {"mode", "teams"}, {"native_mode", "ffa"}, {"rules", "{\"teams\":true,\"stocks\":4}"}, {"status", "Match in progress"},
      {"members", json::array({
          {{"seat", 0}, {"kind", "human"}, {"name", "Host"}, {"ready", true}, {"picked", true}, {"team", 0}},
          {{"seat", 1}, {"kind", "cpu"}, {"name", "CPU"}, {"local_index", 0}, {"team", 1}},
          {{"seat", 2}, {"kind", "local"}, {"name", "Couch player"}, {"local_index", 1}, {"team", 1}},
      })},
  });
  assert(room.active && room.hosting && room.in_match && room.public_room && room.capacity == 6);
  assert(room.code == "room12345678" && room.host == "Host" && room.mode == "teams" && room.native_mode == "ffa");
  assert(room.members.size() == 3 && room.members[0].ready && room.members[0].picked);
  assert(room.members[1].kind == "cpu" && room.members[2].kind == "local" && room.members[2].local_index == 1);
  const auto old_room = launcher::room_snapshot::parse({{"active", true}, {"members", json::array({"Old member"})}});
  assert(old_room.active && !old_room.public_room && old_room.members.size() == 1 && old_room.members[0].name == "Old member");
  assert(!launcher::room_snapshot::parse({{"active", "yes"}}).active);
  std::cout << "Public room parsing and protocol support checks passed\n";
}
