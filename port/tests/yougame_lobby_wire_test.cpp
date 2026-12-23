// Declared lobby frames and search tickets, checked without a window or network.
namespace host { void log(const char*, ...) {} }  // No game logger in standalone tests.
#include "yougame_friends.h"
#include "yougame_lobby.h"
#include "yougame_lobby_search.h"
#include <cstdio>
#include <cstdlib>
using namespace yougame::lobby;
static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static json state_json(const std::string& mode = "ffa") {
  json seats = json::array();
  for (int i = 0; i < 6; ++i) seats.push_back({{"seat", i}, {"kind", i ? "closed" : "human"}});
  seats[0]["id"] = "home-a"; seats[0]["name"] = "A";
  seats[0]["pick"] = {{"char", 2}, {"color", 1}, {"team", 0}};
  return {{"t", kType}, {"v", 1}, {"op", "state"}, {"rev", 7}, {"host", 0},
          {"friends", friends_declaration_json()}, {"mode", mode}, {"seats", seats},
          {"rules", rules_json(mode == "doubles" ? doubles_rules() : Rules{})}, {"setup", nullptr}};
}
int main() {
  namespace f = yougame::friends;
  const std::string key = "friends-lobby-2:mu-test";
  auto declaration = friends_declaration_json();
  FriendsDeclaration parsed;
  CHECK(read_friends_declaration(declaration, &parsed));
  CHECK(friends_declaration_json(parsed) == declaration);
  CHECK(declaration["chars"] == 26 && declaration["colors"] == 6);
  // YouGame refuses a whole declaration when any mode leaves out teams, so a mode without teams says false.
  for (const auto& m : declaration["modes"]) CHECK(m.count("teams") && m["teams"].is_boolean());
  CHECK(friends_mode_json(*find_friends_mode(parsed, "singles"))["teams"] == false);
  // No stage list: YouGame then takes any stage the select offers (2-32 but 21 and 26) and Random's six.
  CHECK(!declaration.count("stages"));
  for (const char* id : {"ffa", "squad", "doubles", "teams", "singles", "meleevs"}) CHECK(find_friends_mode(parsed, id));
  const auto* doubles = find_friends_mode(parsed, "doubles");
  CHECK(doubles->max_players == 4 && doubles->options["queueTeams"] == 2 && doubles->options["gameSeats"] == 1);
  CHECK(doubles->options["rated"] == true && doubles->options["ranked"] == false);
  const auto* singles = find_friends_mode(parsed, "singles");
  CHECK(singles->min_players == 2 && singles->max_players == 2);
  CHECK(singles->options["bestOf"] == 3 && singles->options["winsRequired"] == 2);
  for (auto change : {json{{"queueTeams", 3}}, json{{"gameSeats", 4}}, json{{"startAfter", 0}},
                     json{{"startAfter", 601}}, json{{"bestOf", 3}}, json{{"ranked", 1}}}) {
    auto invalid = declaration; invalid["modes"][2].update(change); CHECK(!read_friends_declaration(invalid, nullptr));
  }
  auto invalid = declaration; invalid["modes"][4]["max"] = 3; CHECK(!read_friends_declaration(invalid, nullptr));
  auto listed = declaration; listed["stages"] = {2, 3, 8}; CHECK(read_friends_declaration(listed, &parsed));
  CHECK(friends_declaration_json(parsed) == listed);
  invalid = declaration; invalid["stages"] = {3, 3}; CHECK(!read_friends_declaration(invalid, nullptr));
  // The Create room dialog's privacy wins over public yes/no; Friends is YouGame's default, never invite only.
  CHECK(f::create_visibility(0, false) == 1 && f::create_visibility(1, false) == -1 && f::create_visibility(2, true) == 0);
  CHECK(f::create_visibility(-1, true) == 1 && f::create_visibility(-1, false) == 0);
  {   // a public room has a new code each time: the host's own code still leads there
    namespace c = yougame::friends_room_contract;
    const std::string home = c::home_room("FOX#779");
    const auto view = [](const char* room, const char* host, const char* mode, const char* in) {
      return nlohmann::json{{"friends", nlohmann::json::array()},
        {"players", {{{"name", "Fox"}, {"code", "FOX#779"}, {"room", in}}, {{"name", "Falco"}, {"code", "FAL#1"}, {"room", ""}}}},
        {"rooms", {{{"code", room}, {"host", host}, {"native_mode", mode}}}}};
    };
    CHECK(f::listed_room_of_home(view("newroom12345", "Fox", "ffa", ""), home) == "newroom12345");
    CHECK(f::listed_room_of_home(view("newroom12345", "", "ffa", "newroom12345"), home) == "newroom12345");
    CHECK(f::listed_room_of_home(view("newroom12345", "Falco", "ffa", ""), home).empty());        // someone else's room
    CHECK(f::listed_room_of_home(view("m0abcdefghjk", "Fox", "mu-launcher", ""), home).empty());  // held by the launcher
    CHECK(f::listed_room_of_home(view("newroom12345", "Fox", "ffa", ""), "newroom12345").empty()); // not a player's own code
    auto two = view("newroom12345", "Fox", "ffa", "");
    two["rooms"].push_back({{"code", "otherroom123"}, {"host", "Fox"}, {"native_mode", "ffa"}});
    CHECK(f::listed_room_of_home(two, home).empty());                                             // two fit: no guess
    auto told = view("newroom12345", "", "ffa", "");                                              // shared by its host's launcher
    told["rooms"][0]["home"] = home;
    CHECK(f::listed_room_of_home(told, home) == "newroom12345");
    CHECK(f::listed_room_of_home(told, c::home_room("FOX#780")).empty());
    CHECK(f::listed_room_of_home(nlohmann::json(), home).empty());
  }
  CHECK(!f::lobby_v2_hold(key).count("public"));
  CHECK(f::lobby_v2_hold(key, 0)["public"] == false && f::lobby_v2_hold(key, 1)["public"] == true);
  CHECK(f::lobby_v2_hold(key, -1, {}, "doubles")["mode"] == "doubles");
  CHECK(f::lobby_v2_hold(key)["friends"] == declaration);
  // A join carries the held room's key and mode: one player per computer, as the app's hold says, and the hold's mode.
  CHECK(f::lobby_v2_ticket(key, "abcdefgh")["mode"] == "ffa");
  CHECK(f::lobby_v2_ticket(key, "abcdefgh", "doubles")["mode"] == "doubles");
  CHECK(f::lobby_v2_ticket(key, "abcdefgh")["lobby"]["maxLocalPlayers"] == 1);
  CHECK(f::lobby_v2_ticket(key, "abcdefgh")["lobby"]["friends"] == f::lobby_v2_hold(key)["friends"]);
  CHECK(f::team_ticket(key, "mutabc")["mode"] == "teams");
  CHECK(f::team_ticket(key, "mutabc")["lobby"]["friends"] == declaration);
  CHECK(f::lobby_invite("abcdefgh")["players"] == 6);
  for (const auto& mode : parsed.modes) {
    for (bool ranked : {false, true}) {
      if (ranked && !mode.options.value("ranked", true)) continue;
      auto q = f::search_ticket(key, mode.id, ranked, "generation", 2);
      CHECK(q["friends_mode"] == friends_mode_json(mode));
      CHECK(q["players"] == mode.max_players && q["lobby"]["minPlayers"] == mode.min_players);
      CHECK(q["queue"] == (ranked ? "ranked" : "casual"));
      CHECK(q["lobby"]["maxLocalPlayers"] == (ranked ? 1 : 2));
      CHECK(!q["lobby"].count("friends"));
      CHECK(q["party"] == json({{"id", "generation"}, {"n", 2}}));
      CHECK(!q.count("game_seats") && !q.count("local_players") && !q.count("room"));
    }
  }
  auto cpu = f::search_ticket(key, "doubles", false, {}, 1, false, 1);
  CHECK(cpu["game_seats"] == 1 && !cpu.count("party"));
  auto couch = f::search_ticket(key, "doubles", false, {}, 1, true);
  CHECK(couch["local_players"] == 2 && !couch.count("game_seats") && !couch.count("party"));
  CHECK(couch["queue"] == "casual" && couch["lobby"]["maxLocalPlayers"] == 2);
  bool threw = false;
  try { f::search_ticket(key, "doubles", true); } catch (...) { threw = true; } CHECK(threw);
  threw = false;
  try { f::search_ticket(key, "teams", true, {}, 1, true); } catch (...) { threw = true; } CHECK(threw);
  threw = false;
  try { f::search_ticket(key, "squad", true); } catch (...) { threw = true; } CHECK(threw);
  threw = false;
  try { f::search_ticket(key, "unknown", false); } catch (...) { threw = true; } CHECK(threw);
  for (bool ranked : {false, true}) {
    auto start = search_frame(7, ranked); CHECK(valid_outgoing(start));
    CHECK(!start.count("stage") && !start.count("ranked"));
    start["stage"] = "random"; CHECK(!valid_outgoing(start));
  }
  CHECK(valid_outgoing(hello_frame("mu-s1-123", "native")));
  CHECK(valid_outgoing(rules_frame(Rules{}, 7, "ffa")));
  CHECK(!valid_outgoing(rules_frame(Rules{}, 7, "unknown")));
  CHECK(valid_outgoing(pick_frame(5, {25, 5, 2}, nullptr)));
  CHECK(!valid_outgoing(pick_frame(6, {25, 5, 2}, nullptr)));
  CHECK(!valid_outgoing(pick_frame(0, {26, 0, 0}, nullptr)));
  auto closed = open_seat_frame(5, 7); closed["kind"] = "closed"; CHECK(valid_outgoing(closed));
  auto state = state_json(); auto in = decode(state);
  CHECK(in.op == Op::State && !in.why && in.state.seats[1].kind == Kind::Closed);
  state["searching"] = true; CHECK(decode(state).state.searching);
  state["mode"] = "unknown"; CHECK(decode(state).why);
  state = state_json(); state.erase("friends"); CHECK(decode(state).why);
  state = state_json();
  for (int n = 5; n >= 2; --n) {
    state["seats"].erase(n);
    auto smaller = decode(state);
    CHECK(!smaller.why && smaller.op == Op::State && smaller.state.size == n);
  }
  state["seats"].erase(1); CHECK(decode(state).why);
  state = state_json(); state["seats"].push_back({{"seat", 6}, {"kind", "open"}});
  CHECK(decode(state).why);
  state = state_json(); state["seats"][1] = {{"seat", 1}, {"kind", "local"}, {"owner", "old-a"}, {"localIndex", 1}};
  CHECK(decode(state).state.seats[1].kind == Kind::Local);
  Session::Options options; options.me = "home-a"; options.mode = "doubles"; options.party_home = true; options.ranked = true;
  Session session(options); CHECK(session.receive(state_json("doubles"))); session.due(1);
  CHECK(!session.ranked() && !session.start_search(true));
  CHECK(session.start(0)); auto frames = session.due(2); CHECK(frames.size() == 1 && frames[0] == search_frame(7, false));
  state = state_json("doubles"); state["searching"] = true; session.receive(state);
  CHECK(session.cancel()); frames = session.due(3); CHECK(frames.size() == 1 && frames[0] == cancel_frame());
  SearchParty party;
  auto searching = json{{"party", {{"queueing", {{"id", "generation"}, {"queue", "casual"}, {"n", 1}, {"mode", "doubles"}, {"players", 4}, {"minPlayers", 2}}}}}};
  CHECK(party.observe(searching));
  CHECK(party.generation == "generation" && party.mode == "doubles" && party.queue == "casual" && party.humans == 1);
  searching["party"]["queueing"]["queue"] = "ranked";
  CHECK(party.observe(searching) && party.generation.empty());
  party.observe({{"party", {{"queueing", nullptr}}}}); CHECK(party.generation.empty());
  // A declared Teams home may search with at most one team's seats.
  for (int players = 1; players <= 4; ++players) {
    auto teams = state_json("teams"); teams["rules"]["teams"] = true;
    for (int i = 1; i < players; ++i)
      teams["seats"][i] = {{"seat", i}, {"kind", "human"}, {"id", "home-" + std::to_string(i)},
                            {"pick", {{"char", 2}, {"color", 0}, {"team", 0}}}};
    Session team_home(options); CHECK(team_home.receive(teams)); team_home.due(1);
    CHECK(team_home.search_fits() == (players <= 3));
    if (players <= 3) {
      CHECK(team_home.start(0)); frames = team_home.due(2);
      CHECK(frames.size() == 1 && frames[0] == search_frame(7, true));
    }
  }
  CHECK(queue_message({{"t", "matched"}, {"room", "matchroom"}}).news == QueueNews::Matched);
  CHECK(queue_message({{"t", "search-error"}, {"code", "group_too_big"}}).news == QueueNews::Refused);
  std::printf("%d checks passed\n", checks);
}
