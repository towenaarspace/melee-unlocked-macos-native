// core::yglobby: the YouGame lobby for the Qt launcher, over port/app/launcher_yglobby.cpp (the Windows file, compiled
// unchanged with core/win_ui). Its data comes by value in UTF-8; its starts become the Linux game starts, with the
// arguments the Windows launcher gives the game (launcher.cpp, yglobby::init's play callback).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "launcher_core.h"
#include "core_internal.h"

#include "launcher_yglobby.h"
#include "launcher_room.h"
#include "launcher_room_directory.h"
#include "launcher_lobby.h"
#include "launcher_yougame.h"
#ifdef __APPLE__
#include "../../../mac/launcher/room_action.h"
#endif

#include <algorithm>
#include <cstdio>
#include <functional>
#include <chrono>
#include <cctype>
#include <mutex>
#include <string>

namespace host { void log(const char* fmt, ...); }   // launcher_core.cpp: the launcher's log

namespace core::internal {
namespace {
namespace yg = launcher::yglobby;

// A room password as the game's --room-pass and open-request.json take it (Windows launcher.cpp, 1.0.72).
std::string hex(const std::string& bytes) {
  std::string out;
  for (unsigned char c : bytes) { char b[3]; std::snprintf(b, sizeof b, "%02x", c); out += b; }
  return out;
}

std::string utf8(const std::wstring& w) {
  std::string out;
  for (size_t i = 0; i < w.size(); ++i) {
    uint32_t c = uint32_t(w[i]);
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | c >> 6); out += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { out += char(0xE0 | c >> 12); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
    else { out += char(0xF0 | c >> 18); out += char(0x80 | (c >> 12 & 63)); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
  }
  return out;
}
std::wstring wide(const std::string& s) {
  std::wstring out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = (unsigned char)s[i];
    const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    uint32_t v = n == 1 ? c : n == 2 ? (c & 31) : n == 3 ? (c & 15) : (c & 7);
    for (int k = 1; k < n && i + k < s.size(); ++k) v = v << 6 | ((unsigned char)s[i + k] & 63);
    out += wchar_t(v);
    i += size_t(n);
  }
  return out;
}

std::mutex g_feedback_mutex;
std::string g_feedback;
void say(const std::wstring& text) {
  { std::lock_guard<std::mutex> lock(g_feedback_mutex); g_feedback = utf8(text); }
  core::wake();
}

// The lobby's starts (Windows launcher.cpp, yglobby::init): what 0-2 a queue, 5 a board lobby, 6 Create room, 7 Challenge,
// 8 Join a Friends room.
void lobby_play(int what) {
  static const char* modes[3] = {"unranked", "ranked", "doubles"};
  std::vector<std::string> args;
  if (what >= 0 && what < 3) args = {"--open-mode", modes[what]};
  if (what == 6) {
    const bool public_room = yg::take_public_want() != 0;
    const std::string rules = yg::take_room_rules_want(), settings = yg::take_room_settings_want();
    if (playing()) {
      status(hand_friends_room_to_game(false, {}, 4, public_room) ? "Room request sent to the running game."
                                                                   : "The room request could not be sent to the running game.");
      return;
    }
    args = {"--create-friends-room", public_room ? "public" : "private"};
    if (!rules.empty()) args.insert(args.end(), {"--room-rules", rules});
    if (!settings.empty()) args.insert(args.end(), {"--room-settings", settings});
  }
  if (what == 8) {
    int seats = 0;
    const std::string code = yg::take_join_friends_room(&seats);
    if (code.empty()) return;
    // The password the launcher asked for (1.0.72), as hex; the room's join carries it, and it is never logged.
    const std::string pass_hex = hex(yg::take_join_friends_pass());
    if (playing()) {
      status(hand_friends_room_to_game(true, code, seats, false, pass_hex) ? "Room request sent to the running game."
                                                                  : "The room request could not be sent to the running game.");
      return;
    }
    args = {"--join-friends-room", code, std::to_string(seats)};
    if (!pass_hex.empty()) { args.insert(args.end(), {"--room-pass", pass_hex}); host::log("Friends room: the room's password goes with the join"); }
  }
  if (what == 5) { const std::string code = yg::take_join_lobby(); if (!code.empty()) args = {"--join-lobby", code}; }
  if (what == 7) {
    const std::string code = yg::take_challenge();
    args = code.empty() ? std::vector<std::string>{"--open-mode", "friends"} : std::vector<std::string>{"--invite-code", code};
  }
  if (playing()) { status("Melee Unlocked is already running."); return; }
  play(args);
}
std::wstring lobby_watch(const std::string& room) {
  if (playing()) return L"Close the game first, then press Watch again.";
  play({"--watch-room", room});
  return L"Opening the match...";
}

core::yglobby::Player player(const yg::Player& p) {
  core::yglobby::Player o;
  o.name = utf8(p.name); o.code = utf8(p.code); o.avatar = p.avatar; o.party = utf8(p.party);
  o.searching = utf8(p.searching); o.watch_room = utf8(p.watch_room);
  o.main = p.main; o.rating = p.rating; o.build = p.build; o.link = p.link;
  o.in_match = p.in_match; o.friend_ = p.friend_; o.you = p.you; o.hidden = p.hidden;
  if (const yg::NameTag* t = yg::tag_of(p)) {
    o.tag = utf8(t->word);
    o.tag_look = t->style;
    if (t->name) o.tag_name = (uint32_t)GetRValue(t->name) << 16 | (uint32_t)GetGValue(t->name) << 8 | GetBValue(t->name);
  }
  o.party_locked = !o.party.empty() && yg::room_locked(o.party);
  o.wii = p.wii;
  return o;
}
// The party room (launcher_room.cpp), as Windows launcher.cpp starts it: what it needs before the game opens.
std::string room_available(int variant) {
#ifdef __APPLE__
  if (playing()) return "Close your current game before joining this room.";
#endif
  if (g_iso.empty()) return "Choose your Melee USA 1.02 disc first.";
  if ((variant == 1 || variant == 2) && room_disc(variant).empty())
    return std::string("Install ") + launcher::room::variant_name(variant) + " on the Mods page first.";
  return {};
}
// The room says start: the game opens into it (Windows WM_APP_ROOM_LAUNCH), on the UI thread's next tick.
struct RoomLaunch { int variant = 0; std::string code, ready; bool host = false; };
std::mutex g_room_mutex;
std::vector<RoomLaunch> g_room_launches;
void room_launch_now(int variant, const std::string& code, bool host, const std::string& ready) {
  if (const std::string error = room_available(variant); !error.empty()) {
    say(std::wstring(error.begin(), error.end()));
    launcher::room::game_ended();
    return;
  }
#ifndef __APPLE__
  // As Windows (WM_APP_ROOM_LAUNCH): the host's game opens a Friends room with the Create room dialog's rules, and its
  // code opens every member's game into it. This still started the older arena, whose room a Start never learned of:
  // the party was dropped after 90 seconds, and a Windows host's room did not open here.
  if (variant == 0) {
    if (host) { yg::start_party_room(launcher::room::current().code); return; }
    if (!launcher::room::valid_code(code)) { launcher::room::game_ended(); return; }
    const std::string pass_hex = hex(yg::party_pass(launcher::room::current().code));
    if (playing()) {
      status(hand_friends_room_to_game(true, code, 6, false, pass_hex) ? "Room request sent to the running game."
                                                                       : "The room request could not be sent to the running game.");
      return;
    }
    std::vector<std::string> join = {"--join-friends-room", code, "6"};
    if (!pass_hex.empty()) join.insert(join.end(), {"--room-pass", pass_hex});
    play(join);
    return;
  }
#endif
  std::vector<std::string> args = {"--no-mod-autodetect", "--launcher-arena", code, host ? "host" : "guest",
                                   ready.empty() ? "-" : ready, "--room-melee103", variant == 3 ? "on" : "off"};
  if (const std::string disc = room_disc(variant); !disc.empty()) args.insert(args.end(), {"--mod-iso", disc});
#ifndef __APPLE__
  if (const std::string pass = yg::party_pass(code); !pass.empty()) {   // the party's room password (1.0.72)
    args.insert(args.end(), {"--room-pass", hex(pass)});
    host::log("party: the room's password goes with the game");
  }
#endif
  play(args);
}
void room_launch(int variant, const std::string& code, bool host, const std::string& ready) {
  { std::lock_guard<std::mutex> lock(g_room_mutex); g_room_launches.push_back({variant, code, ready, host}); }
  core::wake();
}
}  // namespace

// muLobbyView: this launcher's lobby for the game's YouGame page, from the same feed the pages draw. A port of
// Windows launcher.cpp lobby_view_json (same fields and order), which lives in the Windows window file.
std::string lobby_view_json() {
  yg::game_wants_view();
  const auto d = yg::current();
  using nlohmann::json;
  json friends = json::array(), rooms = json::array(), party = json::array();
  std::vector<std::wstring> friend_names;
  for (const auto& p : d.players) {
    if (!p.friend_ || p.you) continue;
    friend_names.push_back(p.name);
    std::wstring where = p.in_match ? L"In a match" : !p.searching.empty() ? L"Searching " + p.searching : L"Menus";
    if (!p.party.empty())
      for (const auto& r : d.rooms) if (r.code == p.party || r.host == p.name) { where = r.name; break; }
    friends.push_back({{"name", utf8(p.name)}, {"main", p.main}, {"where", utf8(where)}, {"in_match", p.in_match},
                       {"code", utf8(p.code)}, {"room", utf8(p.party)}, {"watch_room", utf8(p.watch_room)},
                       {"locked", yg::room_locked(utf8(p.party))}});
  }
  for (const auto& r : d.rooms) {
    const std::wstring mode = r.native_mode == L"squad" ? L"Squad Strike" : r.size == 6 && r.mode == 1 ? L"3v3" : r.mode == 1 ? L"Teams" : r.mode == 2 ? L"FFA" : L"1v1";
    const bool by_friend = std::find(friend_names.begin(), friend_names.end(), r.host) != friend_names.end();
    auto members = r.members;
    if (members.empty()) for (const auto& name : r.member_names) {
      const auto player = std::find_if(d.players.begin(), d.players.end(), [&](const auto& p) { return p.name == name || p.code == name; });
      members.push_back(player == d.players.end() ? -1 : player->main);
    }
    // A face per taken seat at most, as Windows (1.0.71): names past the room's player count are not seated players.
    if ((int)members.size() > std::clamp(r.players, 0, 6)) members.resize((size_t)std::clamp(r.players, 0, 6));
    rooms.push_back({{"name", utf8(r.name)}, {"code", utf8(r.code)}, {"host", utf8(r.host)}, {"mode", utf8(mode)},
                     {"rules", utf8(r.rules)}, {"players", r.players}, {"size", r.size}, {"in_game", r.in_game},
                     {"native_mode", utf8(r.native_mode)}, {"supported", r.supported},
                     {"members", members}, {"room_attributes", r.attributes}, {"friend", by_friend},
                     {"home", utf8(r.home)}, {"locked", yg::room_locked(utf8(r.code))}});
  }
  json players = json::array();
  static const char* const kTiers[6] = {"Bronze", "Silver", "Gold", "Platinum", "Diamond", "Challenger"};
  for (int pass = 0; pass < 2; ++pass)
    for (const auto& p : d.players) {
      if (p.you || p.friend_ != (pass == 0) || players.size() >= 200) continue;
      std::wstring where = p.in_match ? L"In a match" : !p.searching.empty() ? L"Searching " + p.searching : L"Online";
      if (!p.party.empty()) for (const auto& r : d.rooms) if (r.code == p.party || r.host == p.name) { where = r.name; break; }
      const int tier = yg::tier_of_rating(p.rating);
      players.push_back({{"name", utf8(p.name)}, {"main", p.main}, {"where", utf8(where)}, {"in_match", p.in_match},
                         {"rank", tier >= 0 ? kTiers[tier] : "Unranked"}, {"friend", p.friend_}, {"code", utf8(p.code)}, {"room", utf8(p.party)}});
    }
  const auto lobby = yg::game_lobby();
  auto main_of = [&](const std::string& name) {
    if (d.me_known && (utf8(d.me.name) == name || utf8(d.me.code) == name)) return d.me.main;
    for (const auto& p : d.players) if (utf8(p.name) == name || utf8(p.code) == name) return p.main;
    return -1;
  };
  if (lobby.active) for (const auto& m : lobby.members) party.push_back({{"name", m.name}, {"main", main_of(m.name)}, {"ready", m.ready}});
  else if (d.me_known) party.push_back({{"name", utf8(d.me.name)}, {"main", d.me.main}, {"ready", true}});
  for (const auto& i : core::yglobby::party().invited) {   // invited, not in yet: greyed in the game's party chip
    int main = -1;
    for (const auto& p : d.players) if (utf8(p.name) == i.name) main = p.main;
    party.push_back({{"name", i.name}, {"main", main}, {"invited", true}, {"left", std::max(0, i.seconds_left)}});
  }
  return json{{"known", d.known}, {"online", d.online}, {"friends", friends}, {"rooms", rooms}, {"party", party}, {"players", players},
              {"theme_rgb", core::look::skin_color()},
              {"party_size", lobby.active && lobby.capacity > 0 ? lobby.capacity : 6}}.dump();   // as Your party shows it ("1/6" alone)
}

void party_game_closed() {
  yg::game_room_gone();   // before the party may Start again: never the closed game's room
  launcher::room::game_ended();
}
void yglobby_tick() {
#ifndef __APPLE__
  // Beside lobby-now.json, the room this PC's game is in. The folder can be chosen after start-up.
  if (static std::string dir; dir != g_dir) { dir = g_dir; yg::set_board_file(wide(g_dir + "/User/lobby-board.txt")); }
#endif
  static auto listing_at = std::chrono::steady_clock::now();
  if (const auto now = std::chrono::steady_clock::now(); now - listing_at >= std::chrono::seconds(2)) {
    listing_at = now;
    for (const auto& note : yg::listing_notes()) {
      host::log("%s", note.log.c_str());
      if (note.missing) say(L"YouGame's own list leaves your room out, so your launcher shares it. Players see it on 1.1.6 or newer.");
    }
  }
  std::vector<RoomLaunch> due;
  { std::lock_guard<std::mutex> lock(g_room_mutex); due.swap(g_room_launches); }
  for (const auto& l : due) room_launch_now(l.variant, l.code, l.host, l.ready);
}

void yglobby_init() {
#ifdef __APPLE__
  launcher::room::init({room_available, room_launch, [] { core::wake(); }, MELEE_PORT_VERSION, g_dir});
#else
  launcher::room::init({room_available, room_launch, [] { core::wake(); }, MELEE_PORT_VERSION, g_dir,
                        [] { return yg::hosted_friends_room(); }, {}});
#endif
  yg::Callbacks cb;
  cb.play = lobby_play;
  cb.changed = [] { core::wake(); };
  cb.version = MELEE_PORT_VERSION;
  cb.watch = lobby_watch;
  yg::init(nullptr, cb);
  yg::set_watch(lobby_watch);
  yglobby_settings();
}
std::string lobby_token(bool force) { return yg::code_access_token(force); }
void lobby_start_sign_in() { yg::start_code_sign_in(); }
int lobby_sign_in_state(std::string* text) {
  std::wstring w;
  const int st = int(yg::code_sign_in(&w));
  if (text) *text = utf8(w);
  return st;
}
void lobby_sign_out() { yg::sign_out_code(); }
// After launcher.ini is read: the lobby's own lines, kept as Windows writes them.
void yglobby_settings() {
  yg::set_preview(ini_extra("lobbypreview") == "1");
  yg::set_elo(ini_extra("lobbyelo") == "1");
}
}  // namespace core::internal

namespace core::yglobby {
namespace in = core::internal;
namespace yg = launcher::yglobby;

int source() { return yg::source_state(); }
#ifdef __APPLE__
std::string room_share_code() {
  const auto game = yg::game_lobby();
  if (game.active) return game.short_code.empty() ? game.code : game.short_code;
  const auto room = launcher::room::current();
  return room.connected && launcher::room::valid_code(room.code) ? room.code : std::string();
}
LobbyPages lobby_pages() {
  const auto data = yg::current();
  LobbyPages pages;
  for (const auto& p : data.players)
    if (!p.you && (p.friend_ || p.link == 1)) pages.friends.push_back(in::player(p));
  for (const auto& p : data.offline_friends) pages.offline.push_back(in::player(p));
  for (const auto& r : data.results)
    pages.results.push_back({in::utf8(r.at), in::utf8(r.result), r.rating, r.change});
  for (const auto& l : data.leaders)
    pages.leaders.push_back({in::utf8(l.name), in::utf8(l.user), l.place, l.rating, l.wins, l.matches});
  return pages;
}
#endif
Data current() {
  const yg::Data d = yg::current();
  Data o;
  o.known = d.known; o.preview = yg::preview();
  o.online = d.online; o.in_match = d.in_match; o.in_rooms = d.in_rooms;
  for (int i = 0; i < 3; ++i) { o.waiting[i] = d.waiting[i]; o.playing[i] = d.playing[i]; }
  for (const auto& p : d.players) o.players.push_back(in::player(p));
  for (const auto& r : d.rooms) {
    Room x;
    x.name = in::utf8(r.name); x.host = in::utf8(r.host); x.rules = in::utf8(r.rules); x.code = in::utf8(r.code);
    x.native_mode = in::utf8(r.native_mode); x.members = r.members;
    for (const auto& m : r.member_names) x.member_names.push_back(in::utf8(m));
    x.mode = r.mode; x.players = r.players; x.size = r.size; x.viewers = r.viewers; x.build = r.build;
    x.in_game = r.in_game; x.supported = r.supported;
    o.rooms.push_back(std::move(x));
  }
  for (const auto& l : d.live) {
    Live x;
    for (const auto& s : l.a) x.a.push_back({s.main, in::utf8(s.name)});
    for (const auto& s : l.b) x.b.push_back({s.main, in::utf8(s.name)});
    x.kind = l.kind; x.viewers = l.viewers; x.build = l.build; x.what = in::utf8(l.what); x.game = in::utf8(l.game);
    x.code = in::utf8(l.code);
    o.live.push_back(std::move(x));
  }
  o.me = in::player(d.me);
  o.me_known = d.me_known; o.players_known = d.players_known;
  o.me_matches = d.me_matches; o.me_wins = d.me_wins; o.me_losses = d.me_losses;
  o.me_tier = yg::my_tier(d); o.me_label = in::utf8(d.me_label); o.me_history = d.me_history;
  for (const auto& r : d.leaders) o.leaders.push_back({in::utf8(r.name), in::utf8(r.user), r.place, r.rating, r.wins, r.matches});
  return o;
}
std::string status_line(const std::string& what) {
  switch (source()) {
    case 0: return "Loading " + what + " from YouGame...";
    case 3: return "Can't reach YouGame right now. Trying again shortly.";
    default: return "YouGame hasn't opened " + what + " to the launcher yet. This fills in by itself once it does.";
  }
}
void set_view(bool on_screen) { yg::attach_view(on_screen ? kLinuxView : nullptr); }
int tier_of_rating(int rating) { return yg::tier_of_rating(rating); }
const char* tier_name(int tier) {
  static const char* names[6] = {"Bronze", "Silver", "Gold", "Platinum", "Diamond", "Challenger"};
  return tier >= 0 && tier < 6 ? names[tier] : "Unranked";
}
const char* build_name(int build) {
  static const char* names[4] = {"", "Akaneia 1.0.1", "ACE 2.0.1", "20XX Melee 1.03"};
  return build >= 0 && build < 4 ? names[build] : "";
}
void play(int queue) { yg::play(queue); }
#ifdef __APPLE__
void join_room(const Room& shown) {
  Room room;
  switch (mac_room::select(current().rooms, shown, &room)) {
    case mac_room::Action::Changed: in::say(L"The room has changed. Choose it again."); return;
    case mac_room::Action::Unsupported: in::say(L"This Friends room's mode is not supported by this build yet."); return;
    case mac_room::Action::Full: in::say(L"That Friends room is full."); return;
    case mac_room::Action::Watch:
      if (!yg::repeat_press()) in::say(yg::watch(in::wide(room.code)));
      return;
    case mac_room::Action::JoinParty:
      // A launcher-held party opens no game until the host starts it.
      // join_party_code checks the current lock and asks before joining.
      join_party_code(room.code, room.host.empty() ? room.name : room.host);
      return;
    case mac_room::Action::JoinGame:
      // Use the directory's mode-to-seat mapping, including Squad Strike.
      join_text(room.code);
      return;
  }
}
#else
void join_room(const Room& room) { yg::join(in::wide(room.code), room.size, [](const std::wstring& s) { in::say(s); }); }
#endif
std::string watch(const std::string& code) { return in::utf8(yg::watch(in::wide(code))); }
void join_text(const std::string& input) { yg::join_text(in::wide(input), [](const std::wstring& s) { in::say(s); }); }
void create_room(bool is_public) { yg::create_room(is_public); }
bool challenge(const std::string& username) {
  std::wstring said;
  const bool ok = yg::challenge(username, &said);
  if (!said.empty()) in::say(said);
  return ok;
}
std::string take_feedback() {
  std::lock_guard<std::mutex> lock(in::g_feedback_mutex);
  std::string s;
  s.swap(in::g_feedback);
  return s;
}
SignIn sign_in_state(std::string* text) {
  std::wstring w;
  const auto st = yg::code_sign_in(&w);
  if (text) *text = in::utf8(w);
  switch (st) {
    case yg::CodeSignIn::kStarting: return SignIn::Starting;
    case yg::CodeSignIn::kWaiting: return SignIn::Waiting;
    case yg::CodeSignIn::kSignedIn: return SignIn::SignedIn;
    case yg::CodeSignIn::kFailed: return SignIn::Failed;
    default: return SignIn::Off;
  }
}
void start_sign_in() { yg::start_code_sign_in(); }
void open_sign_in_link() { yg::open_code_link(); }
void sign_out() { yg::sign_out_code(); }
void friend_action(const std::string& username, bool accept) {
  yg::friend_action(username, accept, [](const std::wstring& s) { in::say(s); });
}
bool preview() { return yg::preview(); }
void set_preview(bool on) { yg::set_preview(on); in::set_ini_extra("lobbypreview", on ? "1" : ""); core::wake(); }
bool elo() { return yg::elo(); }
void set_elo(bool on) { yg::set_elo(on); in::set_ini_extra("lobbyelo", on ? "1" : ""); core::wake(); }
int my_main() { return yg::my_main(); }
bool main_picked() { return yg::main_picked(); }
void set_my_main(int character) {
  yg::set_my_main(character, true);   // saved by the lobby (launcher_lobby save_mains), as on Windows
  core::wake();
}
const char* const kCharacterNames[26] = {"Captain Falcon", "Donkey Kong", "Fox", "Mr. Game & Watch", "Kirby", "Bowser",
  "Link", "Luigi", "Mario", "Marth", "Mewtwo", "Ness", "Peach", "Pikachu", "Ice Climbers", "Jigglypuff", "Samus", "Yoshi",
  "Zelda", "Sheik", "Falco", "Young Link", "Dr. Mario", "Roy", "Pichu", "Ganondorf"};
std::vector<int> my_mains() { return launcher::lobby::saved_mains(); }
void set_my_mains(const std::vector<int>& mains) {
  std::vector<int> v;
  for (int c : mains) if (c >= 0 && c < 26 && std::find(v.begin(), v.end(), c) == v.end() && v.size() < 3) v.push_back(c);
  // set_my_main marks the mains for publishing (the lobby's own flag); the full list is then saved over its one.
  yg::set_my_main(v.empty() ? -1 : v.front(), true);
  launcher::lobby::save_mains(v);
  core::wake();
}
std::vector<DmChat> dm_chats() {
  std::vector<DmChat> out;
  for (const auto& c : yg::dm_chats()) {
    DmChat x;
    x.user = c.user; x.name = in::utf8(c.name); x.code = in::utf8(c.code); x.avatar = c.avatar; x.note = in::utf8(c.note);
    x.main = c.main; x.unread = c.unread; x.expanded = c.expanded; x.loading = c.loading;
    for (const auto& m : c.messages) x.messages.push_back({m.from, m.text, m.at, m.mine});
    out.push_back(std::move(x));
  }
  return out;
}
void dm_open(const Player& p) {
  // The chat's address is the row's code (YouGame's username), as the Windows rail opens it.
  yg::dm_open(p.code, in::wide(p.name), in::wide(p.code), p.main, p.avatar);
}
void dm_close(const std::string& user) { yg::dm_close(user); }
void dm_toggle(const std::string& user) { yg::dm_toggle(user); }
void dm_send(const std::string& user, const std::string& text) { yg::dm_send(user, in::wide(text)); }
PublicChat public_chat() {
  const auto c = yg::public_chat();
  PublicChat o;
  o.note = in::utf8(c.note); o.signed_in = c.signed_in; o.loaded = c.loaded; o.more = c.more;
  for (const auto& l : c.lines) {
    PublicLine x{l.id, in::utf8(l.name), in::utf8(l.body), in::utf8(l.sender), l.at, l.mine, l.main};
    std::wstring body;
    if (yg::edited_body(l.id, l.sender, &body)) { x.body = in::utf8(body); x.edited = true; }
    x.reply_to = yg::reply_parent(l.id, l.sender);
    for (const auto& r : yg::reactions(l.id)) x.reactions.push_back({r.emoji, r.users, r.mine});
    o.lines.push_back(std::move(x));
  }
  return o;
}
void public_chat_send(const std::string& text, const std::string& reply_to) { yg::public_chat_send(in::wide(text), reply_to); }
void public_chat_more() { yg::public_chat_more(); }
void public_chat_delete(const std::string& id) { yg::public_chat_delete(id); }
void edit_message(const std::string& id, const std::string& body) { yg::edit_message(id, in::wide(body)); }
void toggle_reaction(const std::string& id, const std::string& emoji) { yg::toggle_reaction(id, emoji); }

namespace {
std::string bare_name(const std::string& n) { const size_t h = n.find('#'); return h != std::string::npos && h > 0 ? n.substr(0, h) : n; }
bool same_name(const std::string& a, const std::string& b) {
  const std::string x = bare_name(a), y = bare_name(b);
  return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](char l, char r) { return std::tolower((unsigned char)l) == std::tolower((unsigned char)r); });
}
struct Pending { std::string user, name; std::chrono::steady_clock::time_point at; };
std::mutex g_party_mutex;
std::vector<Pending> g_invites;
std::pair<std::string, std::string> g_party_error_shown;
// The chat line that carries a party invite; a chat shows it as a Join card (Windows invite_text).
// A room with a password says so (1.0.72): the friend's launcher asks for it before their game starts.
std::string invite_text(const std::string& code) {
  const auto lobby = yg::game_lobby();
  const bool locked = lobby.active && lobby.hosting && lobby.locked && lobby.code == code;
  return "Join my party in Melee Unlocked (party code " + code + ")" + (locked ? " (password)" : "");
}
}  // namespace

Party party() {
  Party o;
  const auto lobby = yg::game_lobby();
  const auto room = launcher::room::current();
  if (!room.connected && !room.error.empty()) {
    const auto error = std::make_pair(room.code, room.error);
    std::lock_guard<std::mutex> lock(g_party_mutex);
    if (g_party_error_shown != error) { g_party_error_shown = error; in::say(in::wide(room.error)); }
  } else { std::lock_guard<std::mutex> lock(g_party_mutex); g_party_error_shown = {}; }
  if (lobby.active) {
    o.active = true; o.capacity = lobby.capacity > 0 ? lobby.capacity : 6; o.code = lobby.code; o.host = lobby.host;
    o.in_match = lobby.in_match; o.hosting = lobby.hosting;
    for (const auto& m : lobby.members) o.members.push_back({m.name, m.ready});
    const auto game = yg::game_party();   // the game's Friends room has its own party chat (launcher_skin_beta party_chat_state)
    if (game.connected) { o.chat_open = true; for (const auto& l : game.chat) o.chat.push_back({l.name, l.body, (long long)l.at_ms, l.self}); }
  } else if (!room.code.empty() && (room.connected || room.error.empty())) {
    o.active = true; o.code = room.code; o.hosting = room.hosting(); o.can_start = room.can_start();
    o.starting = room.started || room.launching;
    for (const auto& [id, m] : room.members) { o.members.push_back({m.name, m.ready}); if (id == room.host) o.host = m.name; }
    if (o.members.empty()) { const std::string me = launcher::yougame::account().name; o.members.push_back({me, false}); o.host = me; }
    if (room.connected && launcher::room::valid_code(room.code) && !room.me.empty() && room.members.count(room.me)) {
      o.chat_open = true;
      for (const auto& l : room.chat) o.chat.push_back({l.name, l.body, (long long)l.at_ms, l.self});
    }
  }
  std::lock_guard<std::mutex> lock(g_party_mutex);
  const auto now = std::chrono::steady_clock::now();
  g_invites.erase(std::remove_if(g_invites.begin(), g_invites.end(), [&](const Pending& i) {
    if (now - i.at > std::chrono::minutes(10)) return true;
    for (const auto& m : o.members) if (same_name(m.name, i.name)) return true;
    return false; }), g_invites.end());
  for (const auto& i : g_invites)
    o.invited.push_back({i.user, i.name, int(600 - std::chrono::duration_cast<std::chrono::seconds>(now - i.at).count())});
  return o;
}
bool party_chat_send(const std::string& text) {
  if (yg::game_lobby().active) {
    const auto game = yg::game_party();
    return game.connected && yg::game_party_send(game.code, text);
  }
  const auto room = launcher::room::current();
  return room.connected && launcher::room::chat_send(room.code, text);
}
void party_invite(const Player& p) {
  if (p.code.empty()) return;
  std::string code = yg::game_lobby().active ? yg::game_lobby().code : launcher::room::current().code;
  if (code.empty()) { launcher::room::open(std::string(), 0, false); code = launcher::room::current().code; }   // no game
  if (code.empty()) { in::say(L"Couldn't open your party. Sign in to YouGame and try again."); return; }
  auto record = [p] {
    {
      std::lock_guard<std::mutex> lock(g_party_mutex);
      bool listed = false;
      for (auto& i : g_invites) if (i.user == p.code) { i.at = std::chrono::steady_clock::now(); listed = true; }
      if (!listed) g_invites.push_back({p.code, p.name, std::chrono::steady_clock::now()});
    }
    in::say(in::wide("Invited " + bare_name(p.name) + ": they get a Join button in their messages."));
  };
#ifdef __APPLE__
  yg::dm_send_checked(p.code, in::wide(invite_text(code)), [record, code](bool sent) {
    if (!sent) { in::say(L"Invite not sent. Share the party code so your friend can join."); return; }
    const auto lobby = yg::game_lobby();
    if ((lobby.active ? lobby.code : launcher::room::current().code) == code) record();
  });
#else
  record();
  yg::dm_send(p.code, in::wide(invite_text(code)));
#endif
}
void party_leave() { launcher::room::leave(); in::say(L"You left the room."); }
void party_start() {
  const auto room = launcher::room::current();
  if (room.can_start()) { launcher::room::start(); in::say(L"Creating a room with your party: everyone's game opens into it."); }
  else if (room.members.size() < 2) in::say(L"Invite a friend to your party first.");
  else if (room.started || room.launching) in::say(L"Your party's room is already starting.");
  else in::say(L"Waiting for everyone in your party: each needs Melee set up in the launcher.");
}
std::string invite_code_in(const std::string& text) {
  const std::string key = "(party code ";
  const size_t at = text.find(key);
  if (at == std::string::npos) return {};
  const size_t end = text.find(')', at + key.size());
  if (end == std::string::npos) return {};
  const std::string code = text.substr(at + key.size(), end - at - key.size());
  if (!launcher::room::valid_code(code)) return {};
  if (text.find("(password)", end) != std::string::npos) yg::note_room_locked(code);   // its Join asks first (1.0.72)
  return code;
}
void join_party_code(const std::string& code, const std::string& from) {
  if (!launcher::room::valid_code(code)) return;
  std::string pass;
  if (yg::room_locked(code)) {
    if (!yg::ask_room_password(&pass)) { in::say(L"Join cancelled."); return; }
#ifndef __APPLE__
    yg::set_party_pass(code, pass);
#endif
  }
  { std::lock_guard<std::mutex> lock(g_party_mutex); g_party_error_shown = {}; }
#ifdef __APPLE__
  // The launcher party checks admission in hello(). Start creates a
  // separate arena, so keep the party password out of the game arguments.
  launcher::room::open(code, 0, false, launcher::room::kPublic, pass);
#else
  launcher::room::open(code, 0, false, launcher::room::kPublic, pass);   // its password, or the host refuses
#endif
  in::say(in::wide("Joining " + bare_name(from) + "'s party."));
}
void create_room_with(int privacy, int size, const std::string& password, int mode, int stocks, int items) {
  if (yg::repeat_press()) return;
  yg::set_room_rules_want(mode, std::clamp(stocks, 1, 99), items == 0 ? 0xFF : items - 1);
  std::string p8;
  for (char c : password) if (c >= 32 && c < 127 && p8.size() < 24) p8 += c;
  yg::set_room_settings_want(std::clamp(privacy, 0, 2), std::clamp(size, 2, 6), p8);
  yg::create_room(privacy == 0);
  in::say(L"Starting the game: your room opens with these rules.");
}
bool room_locked(const std::string& code) { return yg::room_locked(code); }
namespace { std::function<bool(std::string*)> g_password_prompt; }
void set_password_prompt(std::function<bool(std::string* password)> prompt) { g_password_prompt = std::move(prompt); }
// win_ui.h's DialogBoxIndirectParamW, for the Windows file's Room password box: the window's prompt, at most 24
// printable characters, as the Windows box keeps.
bool ask_password_for_dialog(std::string* out) {
  if (!g_password_prompt || !out) return false;
  std::string typed;
  if (!g_password_prompt(&typed)) return false;
  out->clear();
  for (char c : typed) if (c >= 32 && c < 127 && out->size() < 24) *out += c;
  return !out->empty();
}
void party_join(const Player& p) {
  if (p.party.empty()) return;
  yg::join(in::wide(p.party), 0, [](const std::wstring& s) { in::say(s); });
}
}  // namespace core::yglobby
