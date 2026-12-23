// The Multiplayer Lobby page on YouGame (launcher_yglobby.h). Layout and look follow the owner's picks
// (HANDOFF-YOUGAME-LOBBIES.md 9.6): the online list on the left (friends, then everyone; rank badge per
// player, an eye left of it when they are in a match, Show Elo for the number), the LIVE bar, the three
// queues, then Public rooms | Live games.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../runtime/hle/lobby_code.h"
#include "../runtime/hle/party_desktop.h"
#include "launcher_yglobby.h"
#include "launcher_friend_reply.h"
#include "launcher_room.h"
#include "launcher_room_directory.h"
#include "launcher_identity_resolver.h"
#include "launcher_room_sharing.h"
#include <commctrl.h>
#include "launcher_theme.h"
#include "launcher_yougame.h"
#include "launcher_yougame_app.h"
#include "launcher_lobby.h"
#include "launcher_pad.h"
#include "launcher_melee_look.h"
#include <winhttp.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#ifdef __APPLE__
#include "../mac/sign_out.h"
#endif
#include <nlohmann/json.hpp>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")
#include <wincrypt.h>
#include <bcrypt.h>
#pragma comment(lib, "shlwapi.lib")

#include <algorithm>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <cmath>
#include <deque>
#include <cwchar>
#include <ctime>
#include <cstring>

#pragma comment(lib, "msimg32.lib")

namespace launcher::yglobby {
namespace {

#include "launcher_yglobby_badges.inc"

// ---------------------------------------------------------------------------------------------- data

const wchar_t* kBuildName[4] = {L"", L"Akaneia 1.0.1", L"ACE 2.0.1", L"20XX Melee 1.03"};
const COLORREF kBuildColor[4] = {RGB(200, 210, 230), RGB(255, 179, 168), RGB(168, 212, 255), RGB(214, 190, 255)};

// The page's sample data for lobbypreview=1 (the same as the owner's mockups).
Data preview_data() {
  Data d; d.known = true; d.me_known = true; d.players_known = true;
  d.online = 128; d.in_match = 96; d.in_rooms = 14;
  d.waiting[0] = 3; d.waiting[1] = 1; d.waiting[2] = 0; d.playing[0] = 38; d.playing[1] = 52; d.playing[2] = 6;
  d.me = {L"hero", L"HERO#984", 2, false, false, 1520, 0};
  d.me_matches = 24; d.me_wins = 14; d.me_losses = 10; d.me_label = L"Gold";
  // preview only (lobbypreview=1): a ladder for the Leaderboard page's pictures
  d.leaders = {{L"knee", L"KNEE#1", 1, 2104, 61, 80}, {L"shine4days", L"SHNE#22", 2, 1987, 48, 70}, {L"wavedash_wendy", L"WEND#7", 3, 1902, 40, 61},
               {L"Moonwalker", L"MOON#3", 4, 1811, 33, 52}, {L"Pichu4L", L"PCHU#4", 5, 1760, 29, 47}, {L"puffpuff", L"PUFF#9", 6, 1702, 27, 45}};
  d.me_history = {1440, 1452, 1447, 1466, 1471, 1460, 1478, 1490, 1486, 1499, 1493, 1505, 1512, 1504, 1511, 1520};
  d.players = {
    {L"Hero88go", L"hero88go", 9, false, true, 1180, 0},   // a tagged row (DEV), matched by username like the live list
    {L"Kirbo", L"KIRB#221", 20, true, true, 1611, 0}, {L"Lucky Duck", L"DUCK#7", 16, false, true, 1388, 1},
    {L"Sandy", L"SAND#40", 12, true, true, -1, 0}, {L"knee", L"KNEE#1", 0, false, false, 1702, 0},
    {L"Pichu4L", L"PICH#88", 24, false, false, 1204, 2}, {L"wavedash_wendy", L"WEND#31", 9, true, false, 1459, 0},
    {L"ICYBOY", L"ICY#909", 14, false, false, -1, 0}, {L"shine4days", L"SHIN#12", 2, true, false, 1533, 1},
    {L"Moonwalker", L"MOON#5", 23, false, false, 1290, 0}, {L"puffpuff", L"PUFF#64", 15, false, false, 1101, 0},
  };
  // Test runs: MELEE_LAUNCHER_TEST_ROWS="Shown=username,..." puts those rows first (a holder's tag and name colour).
  if (std::getenv("MELEE_LAUNCHER_TEST"))
    if (const char* t = std::getenv("MELEE_LAUNCHER_TEST_ROWS")) {
      std::string all = t; size_t at = 0; int k = 0;
      while (at < all.size()) {
        const size_t end = std::min(all.find(',', at), all.size());
        const std::string one = all.substr(at, end - at); const size_t eq = one.find('=');
        if (eq != std::string::npos)
          d.players.insert(d.players.begin() + k++, Player{std::wstring(one.begin(), one.begin() + eq), std::wstring(one.begin() + eq + 1, one.end()), 15, false, true, 1900, 0});
        at = end + 1;
      }
    }
  d.rooms = {
    {L"hero's room", L"hero", L"Tap jump off", {2}, 0, 1, 2, false, 0, 0, L"k7q2md"},
    {L"Doubles warmup", L"Kirbo", L"Standard", {20, 9, 15}, 1, 3, 4, false, 0, 1, L"zp4wqx"},
    {L"Luna's Friends room", L"Luna", L"Standard", {12, 13, 9, 15}, 2, 4, 6, false, 0, 0, L"l6fr4m"},   // the owner's RS7 sample: six seats
    {L"falcon dittos only", L"knee", L"No items", {0}, 0, 1, 2, false, 0, 0, L"m2rt8b"},
    {L"chill ffa", L"Pichu4L", L"Items on", {24, 13}, 2, 2, 4, false, 0, 2, L"h9jd3c"},
    {L"netplay sets", L"Lucky Duck", L"Standard", {16, 5}, 0, 2, 2, true, 4, 0, L"q6wn1e"},
    {L"teams bo5", L"Sandy", L"Standard", {2, 20, 9, 12}, 1, 4, 4, true, 9, 1, L"t5bo5x"},
  };
  // Preview rows go through the same native Join contract as rooms returned by YouGame.
  for (auto& r : d.rooms) {
    r.native_mode = r.mode == 1 ? L"teams" : r.mode == 2 ? L"ffa" : L"singles";
    r.supported = r.mode != 1;
  }
  d.live = {
    {{{20, L"Kirbo"}}, {{9, L"wavedash_wendy"}}, 0, L"Gold vs Silver", L"Game 2 \u00B7 1-0", 12, 0, L"k7q2md"},
    {{{0, L"knee"}}, {{2, L"shine4days"}}, 3, L"Weekly #12 \u00B7 Winners semis", L"Game 3 \u00B7 2-0", 31, 0, L"zp4wqx"},
    {{{16, L"Lucky Duck"}}, {{14, L"ICYBOY"}}, 3, L"Weekly #12 \u00B7 Losers R2", L"Game 1 \u00B7 0-0", 8, 1, L"m2rt8b"},
    {{{3, L"GnW_enjoyer"}}, {{15, L"puffpuff"}}, 0, L"Silver vs Bronze", L"Game 1 \u00B7 0-0", 1, 2, L"h9jd3c"},
    {{{2, L"Sandy"}, {20, L"Jo"}}, {{9, L"Moon"}, {12, L"pk"}}, 2, L"Teams", L"Game 3 \u00B7 1-1", 9, 0, L"q6wn1e"},
    {{{24, L"Pichu4L"}}, {{23, L"Moonwalker"}}, 1, L"Unranked", L"Game 1", 2, 1, L"w3ka9p"},
  };
  if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_WATCH")) {
    for (auto& p : d.players) if (p.code == L"KIRB#221") p.watch_room = L"mftestwatch";
    d.live = {{{{-1, L"Kirbo"}}, {}, 1, L"Friends match", L"2 players", -1, 0, L"mftestwatch"}};
  }
  // Test runs only (MELEE_LAUNCHER_TEST_LOBBY_STATE): "crowd" is a busy night with long names, "empty" a dead hour.
  if (const char* t = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_LOBBY_STATE") : nullptr) {
    const std::string st = t;
    if (st == "friend-inbox") {
      Player incoming{L"Rowan", L"rowan-fixture", 2, false, false, -1, 0};
      incoming.link = friend_reply::Incoming;
      Player outgoing{L"Nori", L"nori-fixture", 12, false, false, -1, 0};
      outgoing.link = friend_reply::Requested;
      d.players.push_back(std::move(incoming));
      d.players.push_back(std::move(outgoing));
    }
    if (st.find("empty") != std::string::npos) {
      d.online = 1; d.in_match = 0; d.in_rooms = 0; for (int i = 0; i < 3; ++i) d.waiting[i] = d.playing[i] = 0;
      d.players.clear(); d.rooms.clear(); d.live.clear();
    }
    if (st.find("crowd") != std::string::npos) {
      d.online = 2481; d.in_match = 1904; d.in_rooms = 233;
      for (int i = 0; i < 60; ++i) {
        Player p = d.players[i % 10];
        p.name = i % 7 == 0 ? L"TheLongestNameAnyoneCouldPossiblyPickHere" + std::to_wstring(i) : p.name + std::to_wstring(i);
        p.friend_ = i < 14; d.players.push_back(p);
      }
      for (int i = 0; i < 24; ++i) {
        Room r = d.rooms[i % 6];
        r.name = i % 5 == 0 ? L"a room name that goes on and on and never stops talking " + std::to_wstring(i) : r.name + L" " + std::to_wstring(i);
        r.code = L"crowd" + std::to_wstring(10 + i); d.rooms.push_back(r);
      }
      for (int i = 0; i < 18; ++i) d.live.push_back(d.live[i % 6]);
      d.me.name = L"MyNameIsQuiteLongToo";
    }
  }
  return d;
}

std::atomic<HWND> g_window_for_worker{nullptr}, g_view_for_worker{nullptr};
// ---------------------------------------------------------------------------------------------- live data
// Where the page's numbers come from, newest first:
//  1. YouGame's public lobby read over plain HTTPS (no app, no sign-in): counts, rooms, live matches, who is online.
//  2. The launcher's own YouGame sign-in (its web view): you (name, code), your rank, your friends.
//  3. The YouGame app's local channel, only when the app is already running (never started for this).
// At most one round every 30 seconds, only while the page is open and the window is not minimised; a source that
// refuses (not there yet, notYet, an error) is asked again only after 5 minutes. Your rank: once per opening.
using json = nlohmann::json;
constexpr const char* kSlug = "melee-unlocked";
constexpr ULONGLONG kEvery = 30000, kBackoff = 300000;
enum Source { SRC_WAIT, SRC_OK, SRC_NOT_YET, SRC_OFFLINE };
struct Snapshot {   // what the worker last learned
  Data data;
  int lobby = SRC_WAIT, friends = SRC_WAIT;
  bool rank_known = false;
};
std::mutex g_live_mx;
Snapshot g_live_state;
std::mutex g_open_mx;
std::vector<launcher::room_sharing::OpenRoom> g_open_rooms;   // open:<user>: public rooms YouGame's list leaves out
long long world_now() { return launcher::yougame::server_now(); }   // every mark in the shared world is judged by YouGame's clock
// The launcher rooms whose game has a public room open: folded launcher room code -> folded game room code (with_party).
std::map<std::string, std::string> g_party_rooms;   // under g_open_mx
json g_open_mine = json::array();                                // this PC's, [] none (listing_notes)
std::mutex g_public_rooms_mx;
std::set<std::string> g_public_room_codes;
ULONGLONG g_public_rooms_at = 0;
std::atomic<bool> g_worker_quit{false}, g_reopened{true};
std::thread g_worker;

bool public_room_listed(const std::string& code) {
  std::lock_guard<std::mutex> lock(g_public_rooms_mx);
  const ULONGLONG now = GetTickCount64();
  return launcher::room_sharing::directory_confirms_public(code, g_public_room_codes,
      g_public_rooms_at && now >= g_public_rooms_at && now - g_public_rooms_at < 45000);
}

int queue_of(const std::string& key) {   // "<mode>:<queue>" -> 0 unranked, 1 ranked, 2 2v2
  if (key.find("team") != std::string::npos || key.find("doubles") != std::string::npos) return 2;
  return key.find("ranked") != std::string::npos && key.find("unranked") == std::string::npos ? 1 : 0;
}
int build_of(const json& o) {   // a room's or player's compatibility (or label): 0 vanilla, 1 Akaneia, 2 ACE, 3 another mod
  std::string c = o.value("label", std::string()) + " " + o.value("compatibility", std::string());
  for (auto& ch : c) ch = (char)std::tolower((unsigned char)ch);
  if (c.find("akaneia") != std::string::npos) return 1;
  if (c.find("ace") != std::string::npos) return 2;
  return c.find("-mod-") != std::string::npos ? 3 : 0;
}
std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
std::string str(const json& o, const char* k) { return o.is_object() && o.count(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); }
int num(const json& o, const char* k, int d = 0) { return o.is_object() && o.count(k) && o[k].is_number() ? (int)o[k].get<double>() : d; }

void parse_counts(const json& c, Data& d) {
  if (!c.is_object()) return;
  d.online = num(c, "online"); d.in_match = num(c, "inMatch"); d.in_rooms = num(c, "inRooms");
  for (int i = 0; i < 3; ++i) d.waiting[i] = d.playing[i] = 0;
  if (c.count("waiting") && c["waiting"].is_object()) for (auto it = c["waiting"].begin(); it != c["waiting"].end(); ++it) if (it.value().is_number()) d.waiting[queue_of(it.key())] += (int)it.value().get<double>();
  if (c.count("playing") && c["playing"].is_object()) for (auto it = c["playing"].begin(); it != c["playing"].end(); ++it) if (it.value().is_number()) d.playing[queue_of(it.key())] += (int)it.value().get<double>();
  d.known = true;
}
void parse_rooms(const json& rooms, Data& d) {
  if (!rooms.is_array()) return;
  d.rooms.clear();
  std::set<std::string> public_codes;
  for (const auto& entry : launcher::room_directory::parse(rooms)) {
    Room x; x.code = wide(entry.code);
    x.name = wide(entry.name); if (x.name.empty()) x.name = L"Friends room";
    x.host = wide(entry.host); x.rules = wide(entry.rules); x.native_mode = wide(entry.mode);
    x.size = entry.size; x.players = entry.players; x.supported = entry.supported;
    x.mode = entry.kind == launcher::room_directory::Kind::Teams ? 1 :
             entry.kind == launcher::room_directory::Kind::FreeForAll ? 2 : 0;
    d.rooms.push_back(x);
    public_codes.insert(entry.code);
  }
  { std::lock_guard<std::mutex> lock(g_public_rooms_mx); g_public_room_codes = std::move(public_codes); g_public_rooms_at = GetTickCount64(); }
  d.known = true;
}
// ---------------------------------------------------------------------------------------------- mains
// Everyone's preferred characters, from the "player-mains" YouGame world (sdk.md "Persistent worlds"): one key per
// player, main:<username> = [up to 3 character ids], written only by that player's launcher.
const char kMainsWorld[] = "player-mains";
void trace(const char* fmt, int a = 0, int b = 0, int c = 0);
std::mutex g_mains_mx;
// Public chat reactions (owner 12-13): message id -> emoji -> users, and this player's toggles waiting for the world.
std::map<std::string, std::map<std::string, std::vector<std::string>>> g_reactions;
std::vector<std::pair<std::string, std::string>> g_react_ops;
// Owner 12-14 (as Discord): edits and replies on public chat lines, as world keys like the reactions (YouGame has no edit
// call). edit:<message id>:<user> = [new body, unix s]; reply:<message id>:<user> = [parent message id, unix s]. A key
// counts only when <user> wrote that message (the chat shows the author's username), so nobody edits another's line.
struct ChatMark { std::string user, text; long long at = 0; };
std::map<std::string, ChatMark> g_edits, g_replies;
std::vector<std::pair<std::string, std::string>> g_edit_ops, g_reply_ops;
std::map<std::string, int> g_mains;     // username -> first main
std::map<std::string, int> g_seen_mains;   // lower-case name or code -> last character in your replays (set_seen_mains)
std::map<std::string, int> g_playing;      // username -> the character they are playing now (playing:<user>, fresh only)
std::map<std::string, std::string> g_name_codes;   // folded username -> their YouGame code (code:<user>, resolve_name)
std::set<std::string> g_wii;   // usernames whose client is Melee for the Wii (platform:<user> = "wii", written by the Wii)
std::map<std::string, std::string> g_searching;    // username -> "Ranked" etc. while they search (search:<user>, fresh only)
// The public player world has no access control. lobby:<user> is accepted only for a room confirmed by a fresh
// YouGame public-room listing; legacy entries without the public marker are ignored.
std::map<std::string, std::string> g_member_lobby;  // folded username -> the host code of the lobby they are in
std::map<std::string, int> g_member_lobby_size;     // folded username -> the room's native Friends capacity
std::map<std::string, std::string> g_member_lobby_mode; // folded username -> the room mode
std::map<std::string, launcher::room_sharing::Room> g_member_lobby_attributes;
std::string lobby_now_host();                       // this PC's game: the host code of its open lobby, "" when none
int lobby_now_size();
std::string lobby_now_mode();
bool lobby_now_public(const std::string& code);
bool lobby_now_locked();
// Password rooms (12-11): the rooms known to need one (lock:<user> world entries, invites that say so), folded codes.
std::set<std::string> g_locked_rooms, g_locked_local;
int lobby_now_attributes(const std::string& code);
int room_member_join_seats(const std::string& code) {
  std::lock_guard<std::mutex> lock(g_mains_mx);
  for (const auto& entry : g_member_lobby)
    if (entry.second == code) {
      const auto size = g_member_lobby_size.find(entry.first);
      const auto mode = g_member_lobby_mode.find(entry.first);
      if (size != g_member_lobby_size.end() && mode != g_member_lobby_mode.end() &&
          ::yougame::friends_room_contract::declared_mode(mode->second))
        return ::yougame::friends_room_contract::launcher_join_seats(mode->second, size->second);
    }
  return 0;
}
std::string g_my_username;              // YouGame's username for you ("friend": "you")
void add_unlisted_rooms(Data& data) {   // after YouGame's own list, so its row wins
  std::vector<launcher::room_sharing::OpenRoom> shared;
  { std::lock_guard<std::mutex> lock(g_open_mx); shared = g_open_rooms; }
  // Tests: the shared world's open: entries from a file, and this PC's own entry written beside it (never the live world).
  if (std::getenv("MELEE_LAUNCHER_TEST")) if (const char* path = std::getenv("MELEE_LAUNCHER_TEST_OPEN_ROOMS")) {
    std::ifstream in(path);
    const json world = in ? json::parse(in, nullptr, false) : json();
    launcher::room_sharing::OpenRoom room;
    if (world.is_object()) for (const auto& e : world.items())
      if (launcher::room_sharing::parse_open(e.value(), (long long)world_now(), &room)) {
        room.user = e.key().rfind("open:", 0) == 0 ? e.key().substr(5) : std::string();
        shared.push_back(room);
      }
    if (world.is_object() && world.count("lobby:other")) {   // another player's lobby entry: its launcher room and its game's room
      launcher::room_sharing::Room theirs;
      const std::string party = launcher::room_sharing::party_of(world["lobby:other"]);
      if (!party.empty() && launcher::room_sharing::parse_entry(world["lobby:other"], world_now(), &theirs)) {
        std::lock_guard<std::mutex> lock(g_open_mx); g_party_rooms[lobby_code::fold(party)] = lobby_code::fold(theirs.code);
      }
    }
    json mine; { std::lock_guard<std::mutex> lock(g_open_mx); mine = g_open_mine; }
    std::ofstream(std::string(path) + ".mine") << mine.dump();
  }
  data.rooms.erase(std::remove_if(data.rooms.begin(), data.rooms.end(), [](const Room& r) { return r.shared; }), data.rooms.end());
  std::set<std::string> listed;
  for (const auto& r : data.rooms) { std::string code; for (wchar_t c : r.code) code += c < 128 ? (char)c : '?'; listed.insert(code); }
  for (const auto& entry : launcher::room_sharing::unlisted(shared, listed)) {
    Room x; x.shared = true;
    x.code = wide(entry.code); x.name = L"Friends room"; x.home = wide(entry.home); x.owner = entry.user; x.native_mode = wide(entry.mode);
    x.size = entry.size; x.players = entry.players; x.supported = true;
    x.mode = entry.mode == "squad" ? 1 : entry.mode == "singles" ? 0 : 2;
    data.rooms.push_back(std::move(x));
  }
  trace("rooms: %d on YouGame's list, %d shared by launchers", (int)listed.size(), (int)(data.rooms.size() - listed.size()));
  // One row a lobby: the launcher's room goes while the public room its game opened is in the list (with_party).
  std::map<std::string, std::string> parties;
  { std::lock_guard<std::mutex> lock(g_open_mx); parties = g_party_rooms; }
  if (parties.empty()) return;
  std::set<std::string> here;
  const auto folded = [](const Room& r) { std::string code; for (wchar_t c : r.code) code += c < 128 ? (char)c : '?'; return lobby_code::fold(code); };
  for (const auto& r : data.rooms) here.insert(folded(r));
  data.rooms.erase(std::remove_if(data.rooms.begin(), data.rooms.end(), [&](const Room& r) {
    const auto it = parties.find(folded(r));
    return it != parties.end() && here.count(it->second) != 0;
  }), data.rooms.end());
  trace("rooms: %d shown, one row a lobby", (int)data.rooms.size());
}
void add_shared_room_members(Data& data) {
  std::lock_guard<std::mutex> lock(g_mains_mx);
  std::map<std::string, std::wstring> names;
  for (const auto& player : data.players) {
    std::string username;
    for (wchar_t c : player.code) username += c < 128 ? (char)c : '?';
    if (!username.empty()) names[lobby_code::fold(username)] = player.name.empty() ? player.code : player.name;
  }
  if (!g_my_username.empty() && data.me_known && !data.me.name.empty()) names[lobby_code::fold(g_my_username)] = data.me.name;
  for (auto& room : data.rooms) {
    std::string code;
    for (wchar_t c : room.code) code += c < 128 ? (char)c : '?';
    const std::string folded_code = lobby_code::fold(code);
    std::set<std::string> seen;
    room.member_names.clear();
    if (room.shared && room.host.empty() && !room.owner.empty()) {   // TheOP 12-22: "Friends room is hosting Friends room"
      const auto name = names.find(lobby_code::fold(room.owner));
      room.host = name == names.end() ? wide(room.owner) : name->second;
    }
    if (!room.host.empty()) {
      std::string host;
      for (wchar_t c : room.host) host += c < 128 ? (char)c : '?';
      if (!host.empty()) {
        room.member_names.push_back(room.host);
        const std::string owner = lobby_code::fold(host);
        std::string account = owner;
        if (!names.count(account)) {
          std::string unique;
          for (const auto& [key, name] : names) if (name == room.host) {
            if (!unique.empty()) { unique.clear(); break; }
            unique = key;
          }
          if (!unique.empty()) account = unique;
        }
        seen.insert(account);
        const auto shared = g_member_lobby_attributes.find(account);
        if (shared != g_member_lobby_attributes.end() &&
            lobby_code::fold(shared->second.code) == folded_code &&
            world_now() - shared->second.updated < 180 &&
            public_room_listed(code))
          room.attributes = shared->second.attributes;
      }
    }
    for (const auto& member : g_member_lobby) {
      if (lobby_code::fold(member.second) != folded_code || !seen.insert(member.first).second) continue;
      const auto name = names.find(member.first);
      room.member_names.push_back(name == names.end() ? std::wstring(member.first.begin(), member.first.end()) : name->second);
    }
  }
}
std::function<int()> g_playing_probe;      // set_playing_probe
int g_playing_mine = -1;                   // what this launcher last shared (-1 nothing)
std::atomic<bool> g_mains_busy{false}, g_mains_dirty{true};
std::atomic<ULONGLONG> g_mains_next{0};
void note_my_username(const std::string& u) { if (u.empty()) return; std::lock_guard<std::mutex> lock(g_mains_mx); if (g_my_username != u) { g_my_username = u; g_mains_dirty = true; } }
int g_my_main = -1;   // a guess from your replays, until you pick (main_picked)
std::vector<int> my_mains() { std::vector<int> v = launcher::lobby::saved_mains(); if (v.empty() && g_my_main >= 0) v.push_back(g_my_main); return v; }
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string url_part(const std::string& s) {
  std::string o; char b[4];
  for (unsigned char c : s) { if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; } }
  return o;
}
// One visit: a ticket from the YouGame app, the world's state over its WebSocket, your key set when it differs.
bool visit_mains_world(bool staging, const std::string& version) {
  // Register usernames even when the launcher has never opened its social page.
  // mpCode is the service's canonical username and code, rather than a display-name guess.
  if (!launcher::yougame::account().app) {
    std::string body;
    if (launcher::yougame::site_get("/api/multiplayer/code", &body) == 200) {
      const json identity = json::parse(body, nullptr, false);
      note_my_username(str(identity, "username"));
    }
  }
  const json ask = json{{"type", "mpTicket"}, {"world", kMainsWorld}, {"players", 2}, {"mode", "world"}};
  json t;
  if (launcher::yougame::account().app && launcher::yougame::app::running(staging)) {
    const auto got = launcher::yougame::app::social(staging, version, {ask}, 10000);
    auto it = got.answers.find("mpTicket");
    trace("mains: ticket answered %d ok %d", it != got.answers.end(), it != got.answers.end() && it->second.is_object() && it->second.value("ok", false));
    if (it == got.answers.end() || !it->second.is_object() || !it->second.value("ok", false)) return false;
    t = it->second.value("result", json());
  } else {
    // No YouGame app: the launcher's own sign-in asks for the ticket (owner 11-29: nobody else's picture showed,
    // because only players running the app ever read or wrote their mains).
    try { t = json::parse(launcher::yougame::sdk_request(ask.dump(), version, 10000), nullptr, false); }
    catch (const std::exception&) { trace("mains: the launcher's ticket was refused"); return false; }
    trace("mains: ticket through the launcher's sign-in %d", t.is_object() ? 1 : 0);
    if (!t.is_object()) return false;
  }
  const std::string url = str(t, "url"), ticket = str(t, "ticket");
  if (url.rfind("https://", 0) != 0 || ticket.empty()) return false;
  std::string host = url.substr(8); if (const size_t sl = host.find('/'); sl != std::string::npos) host.resize(sl);
  const std::wstring path = wide(std::string("/world/") + kMainsWorld + "?ticket=" + url_part(ticket));
  bool ok = false;
  HINTERNET s = WinHttpOpen(L"MeleeUnlocked launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) return false;
  WinHttpSetTimeouts(s, 5000, 5000, 8000, 8000);
  HINTERNET c = WinHttpConnect(s, wide(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
  HINTERNET ws = nullptr;
  if (r && WinHttpSetOption(r, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
      WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
    ws = WinHttpWebSocketCompleteUpgrade(r, 0);
  { DWORD code = 0, len = sizeof code; if (r) WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
    trace("mains: upgrade status %d socket %d error %d", (int)code, ws != nullptr, (int)GetLastError()); }
  launcher::yougame::note_server_time(r);
  if (r) WinHttpCloseHandle(r);
  // The next whole message (text frames joined), or false when the link closed.
  auto receive = [&](std::string& msg) {
    msg.clear(); std::vector<char> buf(64 * 1024);
    for (;;) {
      DWORD n = 0; WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
      if (WinHttpWebSocketReceive(ws, buf.data(), (DWORD)buf.size(), &n, &type) != NO_ERROR) return false;
      if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) return false;
      msg.append(buf.data(), n);
      if (msg.size() > 1024 * 1024) return false;
      if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) return true;
    }
  };
  if (ws) {
    std::string msg; json welcome;
    for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); trace("mains: message %d bytes, welcome %d", (int)msg.size(), m.is_object() && m.value("t", std::string()) == "welcome"); if (m.is_object() && m.value("t", std::string()) == "welcome") { welcome = m; break; } }
    if (welcome.is_object()) {
      ok = true;
      std::map<std::string, int> seen;
      const json st = welcome.value("state", json::object());
      if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
        if (e.key().rfind("main:", 0) != 0 || !e.value().is_array() || e.value().empty() || !e.value()[0].is_number_integer()) continue;
        const int ch = e.value()[0].get<int>(); if (ch >= 0 && ch < 26) seen[lower(e.key().substr(5))] = ch;
      }
      std::string me; { std::lock_guard<std::mutex> lock(g_mains_mx); me = lower(g_my_username); }
      // Names to codes (owner 12-01: "enter friend code or YG friend name"): code:<user> = their YouGame code, written
      // by their own launcher, read here so a typed name finds the code (resolve_name).
      std::map<std::string, std::string> codes;
      if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e)
        if (e.key().rfind("code:", 0) == 0 && e.value().is_string() && !e.value().get<std::string>().empty())
          codes[lobby_code::fold(e.key().substr(5))] = e.value().get<std::string>();
      {
        const std::string my_code = launcher::yougame::account().code;
        const std::string key = "code:" + me;
        if (!me.empty() && !my_code.empty() && (!st.is_object() || !st.count(key) || st[key] != json(my_code))) {
          const std::string out = json{{"t", "set"}, {"d", {{key, my_code}}}, {"id", 3}}.dump();
          if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
            for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
          trace("names: shared this player's code");
        }
        if (!me.empty() && !my_code.empty()) codes[lobby_code::fold(me)] = my_code;
      }
      { std::lock_guard<std::mutex> lock(g_mains_mx); g_name_codes = std::move(codes); }
      // Searching now (owner 12-01): search:<user> = [what, unix seconds], fresh for 2 minutes; this player's own from
      // the bridge's tickets (searching_now), written when it changes.
      {
        const long long unix_s = (long long)world_now();
        std::map<std::string, std::string> found;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
          if (e.key().rfind("search:", 0) != 0 || !e.value().is_array() || e.value().size() < 2) continue;
          if (!e.value()[0].is_string() || !e.value()[1].is_number_integer()) continue;
          const long long at = e.value()[1].get<long long>();
          if (unix_s - at < 120 && at - unix_s < 60) found[lower(e.key().substr(7))] = e.value()[0].get<std::string>();
        }
        if (!me.empty()) {
          const std::string now = launcher::yougame::searching_now(), key = "search:" + me;
          const json want = now.empty() ? json::array() : json::array({now, unix_s});
          const json have = st.is_object() && st.count(key) ? st[key] : json();
          const bool stale = have.is_array() && have.size() >= 2 && have[1].is_number_integer() && unix_s - have[1].get<long long>() > 60;
          const bool same = have.is_array() && have.size() >= 1 && want.size() >= 1 && have[0] == want[0];
          if ((now.empty() ? have.is_array() && !have.empty() : !same || stale)) {
            const std::string out = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 4}}.dump();
            if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
              for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
          }
          if (now.empty()) found.erase(me); else found[me] = now;
        }
        // Melee for the Wii (owner 12-11: "he needs a Wii identifier, he's on Wii"): platform:<user> = "wii".
        std::set<std::string> wii;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e)
          if (e.key().rfind("platform:", 0) == 0 && e.value().is_string() && lower(e.value().get<std::string>()) == "wii")
            wii.insert(lower(e.key().substr(9)));
        std::lock_guard<std::mutex> lock(g_mains_mx); g_searching = std::move(found); g_wii = std::move(wii);
      }
      // Public room only: [Friends room code, unix seconds, native seat count, mode, true].
      {
        const long long unix_s = (long long)world_now();
        std::map<std::string, std::string> in;
        std::map<std::string, int> seats;
        std::map<std::string, std::string> modes;
        std::map<std::string, launcher::room_sharing::Room> attributes;
        std::map<std::string, std::string> parties;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
          if (e.key().rfind("lobby:", 0) != 0) continue;
          launcher::room_sharing::Room shared;
          if (!launcher::room_sharing::parse_entry(e.value(), unix_s, &shared) || !public_room_listed(shared.code)) continue;
          if (const std::string party = launcher::room_sharing::party_of(e.value()); !party.empty()) parties[lobby_code::fold(party)] = lobby_code::fold(shared.code);
          const std::string user = lobby_code::fold(e.key().substr(6));
          in[user] = shared.code;
          seats[user] = shared.size;
          modes[user] = shared.mode;
          if (room_attributes::known(shared.attributes)) attributes[user] = shared;
        }
        if (!me.empty()) {
          const std::string room = lobby_now_host(), key = "lobby:" + me;
          const int size = lobby_now_size();
          const std::string mode = lobby_now_mode();
          const int options = lobby_now_attributes(room);
          const auto party = launcher::room::current();
          const json want = launcher::room_sharing::with_party(
              launcher::room_sharing::make_entry(!room.empty(), lobby_now_public(room), room, unix_s, size, mode, options), party.hosting() && party.listed ? party.code : std::string());
          if (const std::string own = launcher::room_sharing::party_of(want); !own.empty()) parties[lobby_code::fold(own)] = lobby_code::fold(room);
          const json have = st.is_object() && st.count(key) ? st[key] : json();
          const bool stale = have.is_array() && have.size() >= 2 && have[1].is_number_integer() && unix_s - have[1].get<long long>() > 60;
          const bool same = have.is_array() && have.size() >= 5 && have.size() == want.size() &&
              have[0] == want[0] && have[2] == want[2] && have[3] == want[3] && have[4] == true &&
              (want.size() == 5 || want[5] == have[5]) && launcher::room_sharing::party_of(want) == launcher::room_sharing::party_of(have);
          if (want.empty() ? have.is_array() && !have.empty() : !same || stale) {
            const std::string out = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 6}}.dump();
            if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
              for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
          }
          const std::string owner = lobby_code::fold(me);
          attributes.erase(owner);
          if (want.empty()) { in.erase(owner); seats.erase(owner); modes.erase(owner); }
          else {
            in[owner] = room; seats[owner] = size; modes[owner] = mode;
            launcher::room_sharing::Room shared;
            if (launcher::room_sharing::parse_entry(want, unix_s, &shared) && room_attributes::known(shared.attributes))
              attributes[owner] = std::move(shared);
          }
        }
        { std::lock_guard<std::mutex> lock(g_open_mx); g_party_rooms = std::move(parties); }
        std::lock_guard<std::mutex> lock(g_mains_mx); g_member_lobby = std::move(in); g_member_lobby_size = std::move(seats); g_member_lobby_mode = std::move(modes);
        g_member_lobby_attributes = std::move(attributes);
      }
      {   // Public rooms YouGame's list leaves out (room_sharing::make_open).
        const long long unix_s = (long long)world_now();
        json want; { std::lock_guard<std::mutex> lock(g_open_mx); want = g_open_mine; }
        if (want.size() == 6) want[1] = unix_s;
        const std::string key = "open:" + me;
        std::vector<launcher::room_sharing::OpenRoom> open;
        launcher::room_sharing::OpenRoom room;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e)
          if (e.key().rfind("open:", 0) == 0 && e.key() != key && launcher::room_sharing::parse_open(e.value(), unix_s, &room)) { room.user = e.key().substr(5); open.push_back(room); }
        if (!me.empty()) {
          const json have = st.is_object() && st.count(key) ? st[key] : json();
          if (want.empty() ? have.is_array() && !have.empty() : true) {   // renewed every visit while it stands
            const std::string text = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 8}}.dump();
            if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)text.data(), (DWORD)text.size()) == NO_ERROR)
              for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
          }
          if (launcher::room_sharing::parse_open(want, unix_s, &room)) { room.user = me; open.push_back(room); }
        }
        std::lock_guard<std::mutex> lock(g_open_mx); g_open_rooms = std::move(open);
      }
      {   // Password rooms (owner 12-11: a lock, and the launcher asks before the game starts). lock:<user> = [room code,
          // unix s] while that player's game hosts a room with a password, renewed every visit, cleared when it ends. The
          // code only: never the password. A mark that is not theirs only makes a join ask for a password.
        const long long unix_s = (long long)world_now();
        std::set<std::string> locked;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
          if (e.key().rfind("lock:", 0) != 0 || !e.value().is_array() || e.value().size() < 2) continue;
          if (!e.value()[0].is_string() || !e.value()[1].is_number_integer()) continue;
          const std::string code = e.value()[0].get<std::string>();
          const long long at = e.value()[1].get<long long>();
          if (launcher::room_sharing::valid_code(code) && unix_s - at < 600 && at - unix_s < 60) locked.insert(lobby_code::fold(code));
        }
        if (!me.empty()) {
          // The game's locked room, else the launcher room this player hosts with a password (owner 12-13).
          const std::string game_room = lobby_now_host(), launcher_room = launcher::room::locked_code();
          const bool game_locked = !game_room.empty() && lobby_now_locked();
          const std::string room = game_locked ? game_room : launcher_room, key = "lock:" + me;
          const bool mine = !room.empty() && launcher::room_sharing::valid_code(room) && (game_locked || !launcher_room.empty());
          const json want = mine ? json::array({room, unix_s}) : json::array();
          const json have = st.is_object() && st.count(key) ? st[key] : json();
          const bool stale = have.is_array() && have.size() >= 2 && have[1].is_number_integer() && unix_s - have[1].get<long long>() > 60;
          // TheOP 12-16 (1.0.91 crash at every start, reading address 0): want is empty when no locked room is hosted.
          const bool same = have.is_array() && !have.empty() && !want.empty() && have[0] == want[0];
          if (mine ? !same || stale : have.is_array() && !have.empty()) {
            const std::string out = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 7}}.dump();
            if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
              for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
            trace(mine ? "lock: this player's room has a password: marked" : "lock: cleared");
          }
          if (mine) locked.insert(lobby_code::fold(room));
        }
        std::lock_guard<std::mutex> lock(g_mains_mx); g_locked_rooms = std::move(locked);
      }
      {   // Reactions on public chat lines (owner 12-13, as Discord): react:<message id>:<user> = [emoji..., unix s], each
          // player's own key (at most 3 emoji a message, their 20 newest messages kept). Everyone's are read into counts.
        const long long unix_s = (long long)world_now();
        std::vector<std::pair<std::string, std::string>> ops;
        { std::lock_guard<std::mutex> lock(g_mains_mx); ops.swap(g_react_ops); }
        std::map<std::string, std::vector<std::string>> mine;   // message id -> my emoji, as stored
        std::map<std::string, long long> mine_at;
        std::map<std::string, std::map<std::string, std::vector<std::string>>> all;   // id -> emoji -> users
        const std::string suffix = me.empty() ? std::string() : ":" + me;
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
          const std::string& k = e.key();
          if (k.rfind("react:", 0) != 0 || !e.value().is_array()) continue;
          const size_t colon = k.find(':', 6);
          if (colon == std::string::npos || colon == 6 || colon + 1 >= k.size() || colon - 6 > 64) continue;
          const std::string id = k.substr(6, colon - 6), user = k.substr(colon + 1);
          std::vector<std::string> emoji;
          long long at = 0;
          for (const auto& v : e.value()) {
            if (v.is_string() && v.get<std::string>().size() <= 32 && emoji.size() < 3) emoji.push_back(v.get<std::string>());
            else if (v.is_number_integer()) at = v.get<long long>();
          }
          if (emoji.empty()) continue;
          if (!me.empty() && lower(user) == me) { mine[id] = emoji; mine_at[id] = at; }
          for (const auto& em : emoji) all[id][em].push_back(user);
        }
        auto write = [&](const std::string& key, const json& value) {
          const std::string out = json{{"t", "set"}, {"d", {{key, value}}}, {"id", 8}}.dump();
          if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
            for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
        };
        if (!me.empty()) {
          for (const auto& [id, em] : ops) {   // a toggle: add if not mine yet, else take it off
            auto& list = mine[id];
            auto found = std::find(list.begin(), list.end(), em);
            auto& users = all[id][em];
            if (found != list.end()) { list.erase(found); users.erase(std::remove_if(users.begin(), users.end(), [&](const std::string& u) { return lower(u) == me; }), users.end()); }
            else if (list.size() < 3) { list.push_back(em); users.push_back(me); }
            if (users.empty()) all[id].erase(em);
            json value = json::array();
            for (const auto& x : list) value.push_back(x);
            if (!list.empty()) value.push_back(unix_s);
            write("react:" + id + suffix, list.empty() ? json() : value);
            mine_at[id] = unix_s;
            if (list.empty()) mine.erase(id);
          }
          while (mine.size() > 20) {   // the oldest of my reactions goes (the world stays small)
            auto oldest = std::min_element(mine.begin(), mine.end(), [&](const auto& a, const auto& b) { return mine_at[a.first] < mine_at[b.first]; });
            write("react:" + oldest->first + suffix, json());
            mine.erase(oldest);
          }
        }
        std::lock_guard<std::mutex> lock(g_mains_mx); g_reactions = std::move(all);
      }
      {   // Edits and replies (see g_edits): read everyone's, write mine, keep my 20 newest of each.
        const long long unix_s = (long long)world_now();
        std::vector<std::pair<std::string, std::string>> eops, rops;
        { std::lock_guard<std::mutex> lock(g_mains_mx); eops.swap(g_edit_ops); rops.swap(g_reply_ops); }
        auto write = [&](const std::string& key, const json& value) {
          const std::string out = json{{"t", "set"}, {"d", {{key, value}}}, {"id", 9}}.dump();
          if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
            for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
        };
        std::map<std::string, ChatMark> edits, replies;
        std::map<std::string, long long> my_edits, my_replies;   // id -> at
        if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
          const std::string& k = e.key();
          const bool is_edit = k.rfind("edit:", 0) == 0, is_reply = k.rfind("reply:", 0) == 0;
          if ((!is_edit && !is_reply) || !e.value().is_array() || e.value().size() < 2) continue;
          const size_t start = is_edit ? 5 : 6, colon = k.find(':', start);
          if (colon == std::string::npos || colon == start || colon - start > 64 || colon + 1 >= k.size()) continue;
          const auto& v = e.value();
          if (!v[0].is_string() || !v[1].is_number_integer() || v[0].get_ref<const std::string&>().size() > 2000) continue;
          ChatMark m{lower(k.substr(colon + 1)), v[0].get<std::string>(), v[1].get<long long>()};
          const std::string id = k.substr(start, colon - start);
          if (!me.empty() && m.user == me) (is_edit ? my_edits : my_replies)[id] = m.at;
          (is_edit ? edits : replies)[id] = std::move(m);
        }
        if (!me.empty()) {
          for (const auto& [id, body] : eops) { write("edit:" + id + ":" + me, json::array({body, unix_s})); edits[id] = {me, body, unix_s}; my_edits[id] = unix_s; }
          for (const auto& [id, parent] : rops) { write("reply:" + id + ":" + me, json::array({parent, unix_s})); replies[id] = {me, parent, unix_s}; my_replies[id] = unix_s; }
          for (auto* mine : {&my_edits, &my_replies}) while (mine->size() > 20) {
            auto oldest = std::min_element(mine->begin(), mine->end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            write((mine == &my_edits ? "edit:" : "reply:") + oldest->first + ":" + me, json());
            mine->erase(oldest);
          }
        }
        std::lock_guard<std::mutex> lock(g_mains_mx);
        // what this launcher just did stays until the world has it (ops queued since this visit read the world)
        for (const auto& [id, b] : g_edit_ops) edits[id] = {me, b, unix_s};
        for (const auto& [id, p] : g_reply_ops) replies[id] = {me, p, unix_s};
        g_edits = std::move(edits); g_replies = std::move(replies);
      }
      // Signed in through the app, the list's own row may carry no username: the account's code is the same key,
      // so your last character still reaches everyone's list (it was never written then).
      if (me.empty()) me = lower(launcher::yougame::account().code);
      // Playing now: playing:<user> = [character, unix seconds], fresh for 15 minutes (a match is shorter).
      std::map<std::string, int> playing;
      const long long unix_now = (long long)world_now();
      if (st.is_object()) for (auto e = st.begin(); e != st.end(); ++e) {
        if (e.key().rfind("playing:", 0) != 0 || !e.value().is_array() || e.value().size() < 2) continue;
        if (!e.value()[0].is_number_integer() || !e.value()[1].is_number_integer()) continue;
        const int ch = e.value()[0].get<int>(); const long long at = e.value()[1].get<long long>();
        if (ch >= 0 && ch < 26 && unix_now - at < 15 * 60 && at - unix_now < 60) playing[lower(e.key().substr(8))] = ch;
      }
      if (!me.empty()) {
        const int now_ch = g_playing_mine;
        const std::string key = "playing:" + me;
        const json want = now_ch >= 0 ? json::array({now_ch, unix_now}) : json::array();
        const json have = st.is_object() && st.count(key) ? st[key] : json();
        if (have != want && !(now_ch < 0 && (have.is_null() || (have.is_array() && have.empty())))) {
          const std::string out = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 2}}.dump();
          if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
            for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
          trace("playing: shared %d", now_ch);
        }
        if (now_ch >= 0) playing[me] = now_ch; else playing.erase(me);
      }
      { std::lock_guard<std::mutex> lock(g_mains_mx); g_playing = std::move(playing); }
      const std::vector<int> mine = my_mains();
      if (!me.empty() && !mine.empty()) {
        const std::string key = "main:" + me;
        const json want = mine, have = st.is_object() && st.count(key) ? st[key] : json();
        if (have != want) {   // only your own key, only when it changed
          const std::string out = json{{"t", "set"}, {"d", {{key, want}}}, {"id", 1}}.dump();
          if (WinHttpWebSocketSend(ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)out.data(), (DWORD)out.size()) == NO_ERROR)
            for (int i = 0; i < 20 && receive(msg); ++i) { const json m = json::parse(msg, nullptr, false); if (m.is_object() && m.value("t", std::string()) == "ack") break; }
        }
        seen[me] = mine.front();
      }
      trace("mains world: %d keys read, mine %d, wrote %d", (int)seen.size(), mine.empty() ? -1 : mine.front(), (int)(!me.empty() && !mine.empty()));
      std::lock_guard<std::mutex> lock(g_mains_mx); g_mains = std::move(seen);
    }
    WinHttpWebSocketClose(ws, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    WinHttpCloseHandle(ws);
  }
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return ok;
}
// ---------------------------------------------------------------------------------------------- the lobby board
// The game's public lobbies (its online menu's Lobbies page) are listed on one YouGame room, "the board", where
// each host sends a listing every 3 s: what it plays, how many are in, its code, its name, its room. The launcher
// reads the same board so both show the same lobbies with the same names (owner 11-29: "it needs to be the same
// info on all pages, launcher, in game"). The board takes the game's own key, which the game writes beside itself
// (User/lobby-board.txt) the first time it goes online; until then the launcher has no board to read.
std::mutex g_board_mx;
std::wstring g_board_file;
std::string lobby_now_host() {
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return {};
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return {};   // the game rewrites it every 3 s while a lobby is open
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  return j.is_object() && j.value("active", false) ? j.value("code", std::string()) : std::string();
}
int lobby_now_size() {
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return 0;
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return 0;
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  const int size = j.is_object() && j.value("active", false) ? j.value("size", 0) : 0;
  return ::yougame::friends_room_contract::valid_seats(size) ? size : 0;
}
std::string lobby_now_mode() {
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return {};
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return {};
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  if (!j.is_object() || !j.value("active", false)) return {};
  const std::string native_mode = j.value("native_mode", std::string());
  if (::yougame::friends_room_contract::declared_mode(native_mode)) return native_mode;
  // Older game builds wrote the display mode only. Preserve their ordinary Friends room sharing.
  const std::string display_mode = j.value("mode", std::string());
  return display_mode == "singles" ? display_mode : std::string();
}
// This PC's game hosts a room with a password (lobby-now.json's "locked", never the password itself).
bool lobby_now_locked() {
  const auto lobby = game_lobby();
  return lobby.active && lobby.hosting && lobby.locked;
}
bool lobby_now_public(const std::string& code) {
  if (!public_room_listed(code)) return false;
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return false;
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return false;
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  return launcher::room_snapshot::bool_value(j, "active") && launcher::room_snapshot::bool_value(j, "public");
}
int lobby_now_attributes(const std::string& code) {
  if (code.empty()) return -1;
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return -1;
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return -1;
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  if (!launcher::room_snapshot::bool_value(j, "active") || !launcher::room_snapshot::bool_value(j, "hosting") ||
      !launcher::room_snapshot::bool_value(j, "public") || str(j, "code") != code) return -1;
  const auto raw = j.find("room_attributes");
  if (raw == j.end() || !raw->is_number_integer() || raw->get<double>() < 0 || raw->get<double>() > MU_ROOM_RULE_FLAGS) return -1;
  return room_attributes::known(raw->get<int>()) ? raw->get<int>() : -1;
}
std::string g_join_lobby;          // the board lobby Join was pressed on (the host's code)
std::string g_join_friends_room;
int g_join_friends_players = 0;
std::vector<Room> g_board;          // the last read
ULONGLONG g_board_next = 0;
std::string board_room() {          // slippi::arena::arena_by_code_room("MU#PUBLIC")
  uint64_t h = 1469598103934665603ull;
  for (char c : std::string("MU#PUBLIC")) { h ^= (uint8_t)std::toupper((unsigned char)c); h *= 1099511628211ull; }
  static const char kDigits[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  std::string room = "mu";
  for (int i = 0; i < 10; ++i) { room += kDigits[h % 36]; h /= 36; }
  return room;
}
std::string b64_decode(const std::string& in) {
  static const std::string k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out; uint32_t acc = 0; int bits = 0;
  for (char c : in) { const size_t v = k.find(c); if (v == std::string::npos) continue; acc = acc << 6 | (uint32_t)v; bits += 6; if (bits >= 8) { bits -= 8; out.push_back((char)(acc >> bits)); } }
  return out;
}
// The board's listing message (slippi_arena.cpp kListing = 21): want, players, then code, name and room, each a
// length byte and its text. A Room as the launcher lists it, or false.
bool board_listing(const std::string& b, Room* x) {
  if (b.size() < 3 || (uint8_t)b[0] != 21) return false;
  const int want = (uint8_t)b[1], players = (uint8_t)b[2];
  size_t at = 3; std::string f[3];
  for (auto& s : f) { if (at >= b.size()) return false; const size_t k = (uint8_t)b[at++]; if (at + k > b.size()) return false; s = b.substr(at, k); at += k; }
  const int size = want == 1 ? 2 : want == 2 ? 3 : want == 3 ? 6 : 0;   // slippi_arena.cpp team_size
  if (!size || f[0].empty()) return false;
  x->code = wide(f[0]);                                                  // the host's code: Join goes to them
  x->name = wide((f[1].empty() ? f[0] : f[1]) + "'s lobby");            // as the game's Lobbies page says it
  x->host = wide(f[1]); x->rules = wide(want == 1 ? "2v2" : want == 2 ? "3v3" : "Free-for-all");
  x->mode = want == 3 ? 2 : 1; x->size = size; x->players = players;
  return true;
}
// One read: about 4 s on the board (a listing comes every 3 s from each lobby), then away.
std::vector<Room> read_board(const std::string& version) {
  std::vector<Room> out;
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  std::string key;
  if (!file.empty()) if (FILE* f = _wfopen(file.c_str(), L"rb")) { char buf[128] = {}; if (std::fgets(buf, sizeof buf, f)) key = buf; std::fclose(f); }
  while (!key.empty() && (key.back() == '\n' || key.back() == '\r')) key.pop_back();
  if (key.empty() || key.size() > 64) { trace("board: no key yet"); return out; }
  const std::string room = board_room();
  const json ask = {{"type", "mpTicket"}, {"queue", "private"}, {"room", room}, {"players", 8},
                    {"lobby", {{"version", 1}, {"minPlayers", 2}, {"maxLocalPlayers", 1}, {"compatibility", key}}}};
  json t;
  try { t = json::parse(launcher::yougame::sdk_request(ask.dump(), version, 10000), nullptr, false); }
  catch (const std::exception&) { trace("board: ticket refused"); return out; }
  const std::string url = str(t, "url"), ticket = str(t, "ticket");
  if (url.rfind("https://", 0) != 0 || ticket.empty()) { trace("board: no ticket"); return out; }
  std::string host = url.substr(8); if (const size_t sl = host.find('/'); sl != std::string::npos) host.resize(sl);
  const std::wstring path = wide("/room/" + room + "?ticket=" + url_part(ticket));
  HINTERNET s = WinHttpOpen(L"MeleeUnlocked launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) return out;
  WinHttpSetTimeouts(s, 5000, 5000, 5000, 1500);
  HINTERNET c = WinHttpConnect(s, wide(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
  HINTERNET ws = nullptr;
  if (r && WinHttpSetOption(r, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
      WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr))
    ws = WinHttpWebSocketCompleteUpgrade(r, 0);
  if (r) WinHttpCloseHandle(r);
  if (ws) {
    const ULONGLONG until = GetTickCount64() + 4000;
    std::vector<char> buf(64 * 1024); std::string msg;
    while (GetTickCount64() < until) {
      DWORD n = 0; WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
      if (WinHttpWebSocketReceive(ws, buf.data(), (DWORD)buf.size(), &n, &type) != NO_ERROR) break;
      if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;
      msg.append(buf.data(), n);
      if (type != WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE && type != WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) continue;
      const json m = json::parse(msg, nullptr, false); msg.clear();
      if (!m.is_object() || str(m, "t") != "msg" || !m.count("d") || !m["d"].is_object() || str(m["d"], "kind") != "mu-arena") continue;
      const std::string raw = b64_decode(str(m["d"], "b"));
      if (raw.size() < 5) continue;
      const size_t len = ((size_t)(uint8_t)raw[0] << 8) | (uint8_t)raw[1];
      Room x;
      if (!board_listing(raw.substr(2, len), &x)) continue;
      bool known = false;
      for (Room& k : out) if (k.code == x.code) { k = x; known = true; }
      if (!known) out.push_back(x);
    }
    WinHttpWebSocketClose(ws, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    WinHttpCloseHandle(ws);
  }
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  trace("board: %d lobbies", (int)out.size());
  return out;
}
// Every round: the board's lobbies listed first, at most one read every 20 s. YouGame's own list names no host,
// so its nameless rooms are left out once the board answers (they are not lobbies the game can show).
void merge_board(Data& d, const std::string& version) {
  const ULONGLONG now = GetTickCount64();
  if (now >= g_board_next) {
    g_board_next = now + 20000;
    std::vector<Room> got = read_board(version);
    std::lock_guard<std::mutex> lk(g_board_mx); g_board = std::move(got);
  }
  std::lock_guard<std::mutex> lk(g_board_mx);
  if (g_board.empty()) return;
  // The old Slippi Arena board remains available to Slippi's own menu. The YouGame Friends list only shows
  // YouGame's native public room directory.
  auto low = [](std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; };
  for (Player& p : d.players)
    for (const Room& b : g_board)
      if (!b.host.empty() && (low(b.host) == low(p.name) || low(b.host) == low(p.code))) { p.party = b.code; break; }
}
// Owner 12-06 (asked of YouGame 12-03, live in the 12-06 SDK): the open lobbies a friend sits in, someone
// else's room included (GET /api/friends/lobbies, at most every 20 s): "Join their party" walks into it.
std::mutex g_flob_mx;
std::vector<std::pair<std::string, std::string>> g_flob;   // friend username, room code
ULONGLONG g_flob_next = 0;
void merge_friend_lobbies(Data& d, bool signed_in) {
  const ULONGLONG now = GetTickCount64();
  if (signed_in && now >= g_flob_next) {
    g_flob_next = now + 20000;
    std::string body;
    const int st = launcher::yougame::site_get(std::string("/api/friends/lobbies?slug=") + kSlug, &body);
    std::vector<std::pair<std::string, std::string>> got;
    const json j = st == 200 ? json::parse(body, nullptr, false) : json();
    if (j.is_object() && j.count("lobbies") && j["lobbies"].is_array())
      for (const auto& l : j["lobbies"]) {
        const std::string room = str(l, "room");
        if (room.empty() || !l.count("friends") || !l["friends"].is_array()) continue;
        for (const auto& f : l["friends"]) if (!str(f, "username").empty()) got.push_back({str(f, "username"), room});
      }
    trace("friend lobbies: status %d, %d friends in lobbies", st, (int)got.size());
    std::lock_guard<std::mutex> lk(g_flob_mx); g_flob = std::move(got);
  }
  std::lock_guard<std::mutex> lk(g_flob_mx);
  for (Player& p : d.players)
    for (const auto& [user, room] : g_flob)
      if (p.party.empty() && (_wcsicmp(p.code.c_str(), wide(user).c_str()) == 0 || _wcsicmp(p.name.c_str(), wide(user).c_str()) == 0)) { p.party = wide(room); break; }
}
void merge_friend_watches(Data& d, const launcher::yougame::Account& account) {
  struct Match { std::wstring username; Live live; };
  // Only the worker owns these. A sign-out or a different account drops the private list immediately.
  static std::vector<Match> cached;
  static std::string account_key;
  static ULONGLONG next = 0;
  const std::string key = account.signed_in ? account.code : std::string();
  if (key != account_key) { account_key = key; cached.clear(); next = 0; }
  d.live.clear();
  for (auto& player : d.players) player.watch_room.clear();
  if (key.empty()) return;
  const ULONGLONG now = GetTickCount64();
  if (now >= next) {
    next = now + 20000;  // YouGame asks for at least 15 seconds between polls.
    const std::string path = std::string("/api/friends/live?slug=") + kSlug;
    std::string body;
    int status = launcher::yougame::site_get(path, &body);
    if (status != 200 && account.app) {
      const auto result = launcher::yougame::app::social(launcher::yougame::staging_env(), MELEE_PORT_VERSION,
                                                        {{{"type", "friendsLive"}}});
      const auto it = result.answers.find("friendsLive");
      if (it != result.answers.end() && it->second.is_object() && it->second.value("ok", false)) {
        body = it->second.value("result", json()).dump(); status = 200;
      }
    }
    cached.clear();  // a failed/expired permission check never keeps old Watch buttons visible
    const auto document = status == 200 ? json::parse(body, nullptr, false) : json();
    if (document.is_object() && document.count("matches") && document["matches"].is_array()) {
      for (const auto& m : document["matches"]) {
        if (cached.size() >= 20) break;
        const std::string code = str(m, "room");
        if (!::yougame::friends_room_contract::valid_code(code) || !m.count("friend") || !m["friend"].is_object()) continue;
        const std::wstring username = wide(str(m["friend"], "username")), name = wide(str(m["friend"], "name"));
        if (username.empty()) continue;
        Live live; live.code = wide(code); live.what = L"Friends match"; live.kind = 1; live.viewers = -1;
        const std::string mode = str(m, "mode");
        if (mode == "squad") live.what = L"Squad Strike";
        else if (mode == "doubles" || mode == "teams") { live.what = L"Teams"; live.kind = 2; }
        const int seats = num(m, "players");
        if (seats > 0) live.game = std::to_wstring(seats) + (seats == 1 ? L" player" : L" players");
        live.a.push_back({-1, name.empty() ? username : name});
        cached.push_back({username, std::move(live)});
      }
    }
    trace("friend matches: status %d, %d watchable", status, (int)cached.size());
  }
  for (const auto& match : cached) {
    Live live = match.live;
    for (auto& player : d.players) {
      if (!player.you && player.watch_room.empty() && _wcsicmp(player.code.c_str(), match.username.c_str()) == 0) {
        player.watch_room = match.live.code;
        player.in_match = true;
        if (!live.a.empty()) live.a.front().main = player.main;
      }
    }
    if (std::none_of(d.live.begin(), d.live.end(), [&](const Live& v) { return v.code == live.code; }))
      d.live.push_back(std::move(live));
  }
}
void publish_view();
// From the worker, every round: a visit when due (first open, every 5 minutes, or your mains changed), never blocking it.
void maybe_visit_mains(bool staging, const std::string& version) {
  const ULONGLONG now = GetTickCount64();
  if (g_playing_probe) {
    static ULONGLONG asked = 0;
    if (now - asked > 10000) {
      asked = now;
      const int ch = g_playing_probe();
      if (ch != g_playing_mine) { g_playing_mine = ch; g_mains_dirty = true; trace("playing: now %d", ch); }
    }
  }
  if (!g_mains_dirty && now < g_mains_next) return;
  if (!launcher::yougame::app::running(staging) && !launcher::yougame::account().signed_in) return;
  if (g_mains_busy.exchange(true)) return;
  g_mains_dirty = false;
  std::thread([staging, version] {
    const bool ok = visit_mains_world(staging, version);
    trace("mains world visit ok %d", ok);
    g_mains_next = GetTickCount64() + (ok ? 30000ull : 60000ull);
    g_mains_busy = false;
    if (ok) publish_view();
  }).detach();
}

void parse_players(const json& players, Data& d) {
  if (!players.is_array()) return;
  d.players.clear();
  d.me_listed = false;
  for (const auto& q : players) {
    if (q.is_object() && str(q, "friend") == "you") {
      note_my_username(str(q, "username"));
      if (!d.me_known) { d.me_known = true; d.me.name = wide(str(q, "name").empty() ? str(q, "username") : str(q, "name")); }
      d.me.in_match = str(q, "status") == "in_match";   // your own row says it (data())
      d.me_listed = true;                                // and YouGame's Online count has you already
    }
    if (!q.is_object() || str(q, "friend") == "you") continue;   // you are on your own card, not in the list
    Player x; x.name = wide(str(q, "name")); x.code = wide(str(q, "username"));
    if (x.name.empty()) x.name = x.code;
    if (x.name.empty()) continue;
    x.main = -1; x.in_match = str(q, "status") == "in_match";
    const std::string f = str(q, "friend"); x.friend_ = f == "friends";
    x.link = friend_reply::link(f);
    x.rating = q.count("rating") && q["rating"].is_number() ? (int)q["rating"].get<double>() : -1; x.build = build_of(q);
    // YouGame's rank board names the picture avatar_url (owner 11-30: the online list showed only grey heads).
    for (const char* key : {"avatar_url", "avatar", "image", "picture"}) {
      x.avatar = str(q, key);
      if (x.avatar.rfind("https://", 0) == 0) break;
      x.avatar.clear();
    }
    if (x.avatar.empty() && std::getenv("MELEE_LAUNCHER_TEST")) if (const char* t = std::getenv("MELEE_LAUNCHER_TEST_AVATAR_URL")) x.avatar = t;   // test runs only
    d.players.push_back(x);
  }
  d.known = true; d.players_known = true;
}
// YouGame's friends list (social?part=friends: { friends: [{ username, name, online, here, playing }] }). The players
// list has only people with the game open, so a friend with just the launcher (or YouGame) open was missing and the
// Friends tab said 0 (runs yg1206_launch inv4/inv5). Friends on YouGame now are added (marked friends) so Invite
// reaches them; a friend already listed is marked a friend. Offline friends go to offline_friends (the Friends tab's
// Offline list, owner 12-12), never into the online players.
void merge_friends(const json& j, Data& d) {
  if (!j.is_object() || !j.count("friends") || !j["friends"].is_array()) return;
  d.offline_friends.clear();
  int added = 0, marked = 0;
  for (const auto& f : j["friends"]) {
    if (!f.is_object()) continue;
    const std::wstring user = wide(str(f, "username"));
    if (user.empty()) continue;
    const auto relation = friend_reply::link(str(f, "friend"));
    const bool pending = relation == friend_reply::Incoming || relation == friend_reply::Requested;
    const int rating = f.count("rating") && f["rating"].is_number() && f["rating"].get<double>() >= 0
        ? (int)f["rating"].get<double>() : -1;
    bool found = false;
    for (auto& p : d.players) if (_wcsicmp(p.code.c_str(), user.c_str()) == 0) {
      if (pending) { p.friend_ = false; p.link = relation; }
      else if (p.link != friend_reply::Incoming && p.link != friend_reply::Requested) { p.friend_ = true; p.link = friend_reply::Friends; }
      if (p.rating < 0) p.rating = rating;
      found = true; ++marked;
    }
    const bool on = f.value("online", false) || f.value("here", false);
    if (!found && !on && !pending) {
      Player x; x.code = user; x.name = wide(str(f, "name")); if (x.name.empty()) x.name = user;
      x.friend_ = true; x.link = friend_reply::Friends; x.main = -1; x.rating = rating;
      d.offline_friends.push_back(x);
      continue;
    }
    if (found) continue;
    Player x; x.code = user; x.name = wide(str(f, "name")); if (x.name.empty()) x.name = user;
    x.friend_ = !pending; x.link = pending ? relation : friend_reply::Friends; x.main = -1; x.rating = rating;
    d.players.push_back(x); ++added;
  }
  trace("friends: %d added from YouGame, %d marked in the list", added, marked);
}
void parse_live(const json& live, Data& d) {
  if (!live.is_array()) return;
  d.live.clear();
  for (const auto& m : live) {
    if (!m.is_object() || str(m, "code").empty() || !m.count("players") || !m["players"].is_array()) continue;
    Live x; x.code = wide(str(m, "code"));
    const auto& ps = m["players"]; const size_t half = (ps.size() + 1) / 2;
    for (size_t i = 0; i < ps.size(); ++i) { Side side{-1, wide(str(ps[i], "name"))}; (i < half ? x.a : x.b).push_back(side); }
    const std::string q = str(m, "queue"), mode = str(m, "mode");
    x.kind = q == "tournament" ? 3 : mode.find("team") != std::string::npos ? 2 : q == "ranked" ? 0 : 1;
    x.what = q == "tournament" ? L"Tournament" : q == "ranked" ? L"Ranked" : mode.find("team") != std::string::npos ? L"Teams" : L"Unranked";
    x.game = wide(str(m, "game")); x.viewers = num(m, "viewers"); x.build = build_of(m);
    d.live.push_back(x);
  }
}
// Your ratings as this launcher saw them (rank-history.txt beside it, one number a line, the last 40 kept): the
// card's line. YouGame gives the rating now, not its history.
std::wstring history_path() {
#ifdef __APPLE__
  const char* home = std::getenv("HOME");
  if (!home || !*home) return {};
  return wide(std::string(home) + "/Library/Application Support/Melee Unlocked/rank-history.txt");
#else
  wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring p = exe; const size_t slash = p.find_last_of(L"\\/"); return (slash == std::wstring::npos ? L"." : p.substr(0, slash)) + L"\\rank-history.txt";
#endif
}
std::vector<int> rating_history() {
  std::vector<int> v; FILE* f = _wfopen(history_path().c_str(), L"r"); if (!f) return v;
  int n = 0; while (fscanf(f, "%d", &n) == 1) v.push_back(n);
  fclose(f); return v;
}
void record_rating(int rating) {
  std::vector<int> v = rating_history();
  if (!v.empty() && v.back() == rating) return;
  v.push_back(rating); if (v.size() > 40) v.erase(v.begin(), v.end() - 40);
  if (FILE* f = _wfopen(history_path().c_str(), L"w")) { for (int n : v) fprintf(f, "%d\n", n); fclose(f); }
}
// A rank answer ({queue, mode, player, rank:{tier, division, label, placed, rating, matches}}, as the game reads mpRank).
bool parse_rank(const json& r, Data& d) {
  if (r.is_object() && !r.count("rank") && r.count("me") && r["me"].is_object()) {
    const auto& me = r["me"];
    if (!me.count("rank") || !me["rank"].is_object()) return false;
    return parse_rank(me,d);
  }
  const json rank = r.is_object() && r.count("rank") ? r["rank"] : json();
  if (!rank.is_object()) return false;
  const bool placed = rank.value("placed", false);
  double rating = rank.count("rating") && rank["rating"].is_number() ? rank["rating"].get<double>() : -1;
  if (r.count("rating") && r["rating"].is_number()) rating = r["rating"].get<double>();
  d.me.rating = placed && rating >= 0 ? (int)(rating + 0.5) : -1;
  d.me_matches = rank.count("matches") && rank["matches"].is_number() ? (int)rank["matches"].get<double>() : -1;
  d.me_label = wide(rank.value("label", std::string()));
  {   // YouGame names the tier ("silver"): use it, never a guess from the rating (Seimy 11-24: 1015 is Silver II, not Bronze).
    static const char* kTiers[6] = {"bronze", "silver", "gold", "platinum", "diamond", "challenger"};
    const std::string tier = rank.count("tier") && rank["tier"].is_string() ? rank["tier"].get<std::string>() : std::string();
    d.me_tier = -1;
    for (int i = 0; i < 6 && placed; ++i) if (tier == kTiers[i]) d.me_tier = i;
  }
  if (r.count("wins") && r["wins"].is_number() && d.me_matches >= 0) { d.me_wins = (int)r["wins"].get<double>(); d.me_losses = std::max(0, d.me_matches - d.me_wins); }
  if (d.me.rating >= 0) record_rating(d.me.rating);
  d.me_history = rating_history();
  d.results.clear();
  if (r.count("history") && r["history"].is_array()) for (const auto& row : r["history"]) {
    if (!row.is_object()) continue;
    auto number=[&](const char* key,int fallback) {return row.count(key) && row[key].is_number() ? (int)row[key].get<double>() : fallback;};
    auto at = str(row, "at"), result = str(row, "result");
    if (at.size() < 16 || result.empty()) continue;
    at.resize(16); at[10] = ' ';
    d.results.push_back({wide(at),wide(result),number("rating",-1),number("change",INT_MIN)});
    if (d.results.size() == 20) break;
  }
  return true;
}

int https_req(const wchar_t* method, const std::wstring& host, const std::wstring& path, const std::string& send, const std::wstring& headers, std::string* body, int* retry_after);
int https_get(const std::wstring& host, const std::wstring& path, std::string* body);
// Plain HTTPS GET (no sign-in): the status (0: no answer) and the body.
int https_get(const std::wstring& host, const std::wstring& path, std::string* body) { return https_req(L"GET", host, path, std::string(), std::wstring(), body, nullptr); }
int https_req(const wchar_t* method, const std::wstring& host, const std::wstring& path, const std::string& send, const std::wstring& headers, std::string* body, int* retry_after) {
  int status = 0;
  HINTERNET s = WinHttpOpen(L"MeleeUnlocked launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) return 0;
  WinHttpSetTimeouts(s, 5000, 5000, 8000, 8000);
  if (HINTERNET c = WinHttpConnect(s, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)) {
    if (HINTERNET r = WinHttpOpenRequest(c, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) {
      const std::wstring head = L"Accept: application/json\r\n" + (send.empty() ? std::wstring() : std::wstring(send[0] == '{' ? L"Content-Type: application/json\r\n" : L"Content-Type: application/x-www-form-urlencoded\r\n")) + headers;
      if (WinHttpSendRequest(r, head.c_str(), (DWORD)-1L, send.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)send.data(), (DWORD)send.size(), (DWORD)send.size(), 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD code = 0, len = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
        status = (int)code;
        launcher::yougame::note_server_time(r);
        if (retry_after) { DWORD ra = 0, rl = sizeof ra; *retry_after = WinHttpQueryHeaders(r, WINHTTP_QUERY_RETRY_AFTER | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &ra, &rl, WINHTTP_NO_HEADER_INDEX) ? (int)ra : 0; }
        std::string out; DWORD avail = 0;
        while (WinHttpQueryDataAvailable(r, &avail) && avail && out.size() < 4 * 1024 * 1024) {
          std::string chunk(avail, '\0'); DWORD got = 0;
          if (!WinHttpReadData(r, chunk.data(), avail, &got) || !got) break;
          out.append(chunk.data(), got);
        }
        if (body) *body = std::move(out);
      }
      WinHttpCloseHandle(r);
    }
    WinHttpCloseHandle(c);
  }
  WinHttpCloseHandle(s);
  return status;
}

// ---------------------------------------------------------------------------------------------- sign-in by code
// The device flow (sdk.md, "Signing in a game started on its own"). The client id is the game's id (production's is
// built in; another site's is asked once). The refresh token is kept encrypted for this Windows user (DPAPI).
std::string narrow_ascii(const std::wstring& w) { std::string s; for (wchar_t c : w) s += c < 128 ? (char)c : '?'; return s; }
namespace device {
constexpr const char* kProductionClient = "880b2eeb-cbba-4b73-8e53-eae3f6964031";   // GET /oauth/game-client?game=melee-unlocked
std::mutex g_mx, g_refresh_mx;
std::string g_access, g_refresh; ULONGLONG g_access_until = 0;
launcher::yglobby::CodeSignIn g_state = launcher::yglobby::CodeSignIn::kOff;
std::wstring g_user_code, g_reason; std::string g_link;   // shown, never logged
std::atomic<unsigned> g_attempt{0};
bool g_loaded = false;
std::wstring host() {
  std::wstring site = wide(launcher::yougame::site_url()); if (site.empty()) site = L"https://yougame.co";
  std::wstring h = site.substr(site.find(L"//") == std::wstring::npos ? 0 : site.find(L"//") + 2);
  if (const size_t slash = h.find(L'/'); slash != std::wstring::npos) h.resize(slash);
  return h;
}
bool production() { return host() == L"yougame.co"; }
std::filesystem::path file() {
  wchar_t* base = nullptr; std::filesystem::path p;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) p = std::filesystem::path(base) / L"Melee Unlocked" / (production() ? L"yougame-signin.bin" : L"yougame-signin-other.bin");
  CoTaskMemFree(base); return p;
}
void store(const std::string& refresh) {   // encrypted for this Windows user only; empty deletes it
  const auto p = file(); std::error_code ec;
  if (refresh.empty()) { std::filesystem::remove(p, ec); return; }
  std::filesystem::create_directories(p.parent_path(), ec);
  DATA_BLOB in{(DWORD)refresh.size(), (BYTE*)refresh.data()}, out{};
  if (!CryptProtectData(&in, L"YouGame sign-in", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return;
  { std::ofstream f(p, std::ios::binary | std::ios::trunc); f.write((const char*)out.pbData, out.cbData); }
  LocalFree(out.pbData);
}
std::string stored() {
  std::ifstream f(file(), std::ios::binary); std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (bytes.empty()) return {};
  DATA_BLOB in{(DWORD)bytes.size(), (BYTE*)bytes.data()}, out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::string s((const char*)out.pbData, out.cbData); LocalFree(out.pbData); return s;
}
void load() {   // once: a sign-in kept from before
  std::lock_guard<std::mutex> lock(g_mx);
  if (g_loaded) return; g_loaded = true;
  g_refresh = stored(); if (!g_refresh.empty()) g_state = launcher::yglobby::CodeSignIn::kSignedIn;
}
std::string form_part(const std::string& s) {
  std::string o; char b[4];
  for (unsigned char c : s) { if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; } }
  return o;
}
std::string client_id() {
  if (production()) return kProductionClient;
  static std::string other; if (!other.empty()) return other;
  std::string body; if (https_get(host(), L"/oauth/game-client?game=melee-unlocked", &body) == 200) other = json::parse(body, nullptr, false).value("client_id", std::string());
  return other;
}
int post(const wchar_t* path, const std::string& form, json* answer, int* retry_after = nullptr) {
  std::string body; const int st = https_req(L"POST", host(), path, form, std::wstring(), &body, retry_after);
  if (answer) *answer = json::parse(body, nullptr, false);
  return st;
}
void notify() { if (HWND v = g_view_for_worker.load()) PostMessageW(v, WM_APP + 1, 0, 0); if (HWND w = g_window_for_worker.load()) PostMessageW(w, WM_APP + 1, 0, 0); g_reopened.store(true); }
void take(const json& t) {   // a token answer: the new refresh token is stored before the access token is used
  const std::string access = t.value("access_token", std::string()), refresh = t.value("refresh_token", std::string());
  if (!refresh.empty()) store(refresh);
  std::lock_guard<std::mutex> lock(g_mx);
  if (!refresh.empty()) g_refresh = refresh;
  g_access = access; g_access_until = GetTickCount64() + (ULONGLONG)std::max(60, t.value("expires_in", 3600)) * 1000;
  g_state = launcher::yglobby::CodeSignIn::kSignedIn; g_user_code.clear(); g_link.clear();
}
void fail(const std::wstring& why) { std::lock_guard<std::mutex> lock(g_mx); g_state = launcher::yglobby::CodeSignIn::kFailed; g_reason = why; g_user_code.clear(); g_link.clear(); }
void open_link() {
  std::string link; { std::lock_guard<std::mutex> lock(g_mx); link = g_link; }
  if (link.rfind("https://", 0) != 0) return;
  if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT")) { if (FILE* f = std::fopen("launcher-actions.log", "ab")) { std::fprintf(f, "open the sign-in link\n"); std::fclose(f); } return; }
  ShellExecuteW(nullptr, L"open", wide(link).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
void run(unsigned attempt) {   // start, then poll until approved, refused or the code ran out
  const std::string id = client_id();
  if (id.empty()) { fail(L"YouGame didn't answer. Try again."); notify(); return; }
  json a; const int st = post(L"/oauth/device_authorization", "client_id=" + form_part(id) + "&scope=player&device_label=" + form_part("Melee Unlocked launcher"), &a);
  trace("sign-in by code: start status %d", st);
  if (st != 200 || !a.is_object()) { fail(st == 429 ? L"Too many tries. Wait a minute, then try again." : L"YouGame didn't answer. Try again."); notify(); return; }
  const std::string device_code = a.value("device_code", std::string());
  int interval = std::max(1, a.value("interval", 5));
  const ULONGLONG until = GetTickCount64() + (ULONGLONG)std::max(60, a.value("expires_in", 600)) * 1000;
  { std::lock_guard<std::mutex> lock(g_mx); g_state = launcher::yglobby::CodeSignIn::kWaiting;
    g_user_code = wide(a.value("user_code", std::string())); g_link = a.value("verification_uri_complete", a.value("verification_uri", std::string())); }
  notify(); open_link();
  while (GetTickCount64() < until && g_attempt.load() == attempt) {
    for (int i = 0; i < interval * 10 && g_attempt.load() == attempt; ++i) Sleep(100);
    if (g_attempt.load() != attempt) return;   // cancelled, or a new code asked for
    json t; int retry = 0;
    const int ts = post(L"/oauth/token", "grant_type=" + form_part("urn:ietf:params:oauth:grant-type:device_code") + "&device_code=" + form_part(device_code) + "&client_id=" + form_part(id), &t, &retry);
    if (ts == 200 && t.is_object() && t.count("access_token")) { take(t); trace("sign-in by code: signed in"); notify(); return; }
    const std::string err = t.is_object() ? t.value("error", std::string()) : std::string();
    if (err == "authorization_pending") continue;
    if (err == "slow_down") { interval = std::max(interval + 5, t.value("interval", interval + 5)); continue; }
    if (ts == 503 || ts == 0) { for (int i = 0; i < std::max(1, retry) * 10 && g_attempt.load() == attempt; ++i) Sleep(100); continue; }
    trace(err == "access_denied" ? "sign-in by code: declined" : "sign-in by code: ended");
    fail(err == "access_denied" ? L"Sign-in was declined. Try again." : L"The code ran out. Try again."); notify(); return;
  }
  if (g_attempt.load() == attempt) { fail(L"The code ran out. Try again."); notify(); }
}
// The access token for a call (refreshed when it is about to end; one refresh at a time). Empty: not signed in.
std::string token() {
  load();
  std::lock_guard<std::mutex> one(g_refresh_mx);
  std::string refresh;
  { std::lock_guard<std::mutex> lock(g_mx); if (!g_access.empty() && GetTickCount64() + 60000 < g_access_until) return g_access; refresh = g_refresh; }
  if (refresh.empty()) return {};
  const std::string id = client_id(); if (id.empty()) return {};
  json t; int retry = 0;
  const int st = post(L"/oauth/token", "grant_type=refresh_token&refresh_token=" + form_part(refresh) + "&client_id=" + form_part(id), &t, &retry);
  trace("sign-in by code: refresh status %d", st);
  if (st == 200 && t.is_object() && t.count("access_token")) { take(t); std::lock_guard<std::mutex> lock(g_mx); return g_access; }
  if (st == 400 && t.is_object() && t.value("error", std::string()) == "invalid_grant") {   // ended: sign in again
    store(std::string()); std::lock_guard<std::mutex> lock(g_mx); g_refresh.clear(); g_access.clear(); g_state = launcher::yglobby::CodeSignIn::kOff;
  }
  return {};   // 503 / 429 / no answer: kept, asked again next round
}
void expire() { std::lock_guard<std::mutex> lock(g_mx); g_access_until = 0; }   // a call answered 401: refresh next time
}  // namespace device
// The code sign-in's token for launcher_yougame (its token session, owner 11-30): force renews it.
std::string code_access_token_impl(bool force) { if (force) device::expire(); return device::token(); }

// ---------------------------------------------------------------------------------------------- pictures
std::mutex g_pic_mx;
std::map<std::string, std::shared_ptr<Gdiplus::Bitmap>> g_pics;   // url -> a round 64 px picture
std::map<std::string, ULONGLONG> g_pic_retry;   // failed URLs retry after a short backoff
std::filesystem::path pic_dir() {
  wchar_t* base = nullptr; std::filesystem::path p;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) p = std::filesystem::path(base) / L"Melee Unlocked" / L"avatars";
  CoTaskMemFree(base); return p;
}
std::shared_ptr<Gdiplus::Bitmap> round_picture(const std::string& bytes) {
  if (bytes.empty()) return nullptr;
  IStream* raw = SHCreateMemStream((const BYTE*)bytes.data(), (UINT)bytes.size()); if (!raw) return nullptr;
  // GDI+ may read lazily: keep the stream alive until the source bitmap is destroyed.
  const auto release_stream = [](IStream* stream) { stream->Release(); };
  std::unique_ptr<IStream, decltype(release_stream)> stream(raw, release_stream);
  std::unique_ptr<Gdiplus::Bitmap> src(Gdiplus::Bitmap::FromStream(stream.get()));
  if (!src || src->GetLastStatus() != Gdiplus::Ok || !src->GetWidth()) return nullptr;
  auto out = std::make_shared<Gdiplus::Bitmap>(64, 64, PixelFormat32bppPARGB);
  Gdiplus::Graphics g(out.get()); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.Clear(Gdiplus::Color(0, 0, 0, 0));
  Gdiplus::GraphicsPath circle; circle.AddEllipse(0, 0, 64, 64);
  Gdiplus::TextureBrush tb(src.get()); const float k = 64.0f / std::min(src->GetWidth(), src->GetHeight());
  tb.ScaleTransform(k, k); g.FillPath(&tb, &circle);
  return out;
}
// Successful pictures stay in memory. Transient download/decode failures retry after 30 seconds.
bool fetch_pictures(const std::vector<Player>& players, int budget) {
  bool any = false; const auto dir = pic_dir(); std::error_code ec;
  const ULONGLONG now = GetTickCount64();
  for (const auto& p : players) {
    if (budget <= 0) break;
    if (p.avatar.rfind("https://", 0) != 0) continue;
    {
      std::lock_guard<std::mutex> lock(g_pic_mx);
      if (g_pics.count(p.avatar)) continue;
      const auto retry = g_pic_retry.find(p.avatar);
      if (retry != g_pic_retry.end() && now < retry->second) continue;
    }
    --budget;
    const auto file = dir.empty() ? std::filesystem::path() : dir / (std::to_wstring(std::hash<std::string>{}(p.avatar)) + L".img");
    std::string bytes;
    std::shared_ptr<Gdiplus::Bitmap> pic;
    if (!file.empty() && std::filesystem::exists(file, ec) &&
        std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(file, ec) < std::chrono::hours(24 * 7)) {
      std::ifstream in(file, std::ios::binary); bytes.assign(std::istreambuf_iterator<char>(in), {});
      pic = round_picture(bytes);
    }
    if (!pic) {
      // A corrupt cache must not suppress a fresh download for seven days.
      if (!file.empty()) std::filesystem::remove(file, ec);
      const std::string rest = p.avatar.substr(8); const size_t slash = rest.find('/');
      const std::wstring host = wide(rest.substr(0, slash)), path = slash == std::string::npos ? L"/" : wide(rest.substr(slash));
      bytes.clear();
      const int status = https_get(host, path, &bytes);
      if (status == 200 && bytes.size() <= 1024 * 1024) pic = round_picture(bytes);
      if (pic && !file.empty()) {
        std::filesystem::create_directories(dir, ec);
        std::ofstream(file, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());
      }
      if (!pic) trace("avatar: download/decode failed (HTTP %d, %zu bytes); retry in 30 seconds", status, bytes.size());
    }
    {
      std::lock_guard<std::mutex> lock(g_pic_mx);
      if (pic) { g_pics[p.avatar] = pic; g_pic_retry.erase(p.avatar); any = true; }
      else g_pic_retry[p.avatar] = now + 30000;
    }
  }
  return any;
}

void publish_view() {
  if (HWND w = g_window_for_worker.load()) PostMessageW(w, WM_APP + 1, 0, 0);
  if (HWND v = g_view_for_worker.load()) PostMessageW(v, WM_APP + 1, 0, 0);
}
void publish(const Snapshot& l) {
  { std::lock_guard<std::mutex> lock(g_live_mx); g_live_state = l; }
  if (HWND w = g_window_for_worker.load()) PostMessageW(w, WM_APP + 1, 0, 0);
  if (HWND v = g_view_for_worker.load()) PostMessageW(v, WM_APP + 1, 0, 0);
}

// The game's YouGame page asked for the lobby (muLobbyView) lately: the worker keeps asking YouGame while the launcher
// is minimized behind the game, as while one of its own lobby views is on screen.
std::atomic<ULONGLONG> g_game_view_until{0};
std::atomic<bool> g_game_running{false};   // owner 12-04: the game's page had its lobby only a minute after it opened
void work(std::string version) {
  ULONGLONG next_round = 0, next_lobby = 0, next_friends = 0, next_app = 0, next_board = 0;
  std::map<std::string, std::string> board;   // the public rank board: username -> picture
  int lobby_misses = 0, friend_misses = 0;    // room list and player list reads that failed in a row
  while (!g_worker_quit.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    HWND w = g_window_for_worker.load(), v = g_view_for_worker.load();
    const bool page = w && IsWindowVisible(w), view = v && IsWindowVisible(v);
    maybe_visit_mains(launcher::yougame::env().id == "staging", version);
    const bool game = GetTickCount64() < g_game_view_until.load() || g_game_running.load();
    if (!game && ((!page && !view) || IsIconic(GetAncestor(page ? w : v, GA_ROOT)))) continue;   // only while a view of the lobby is in view
    const ULONGLONG now = GetTickCount64();
    if (g_reopened.exchange(false)) next_round = 0;   // the page was just opened: ask now
    if (now < next_round) continue;
    next_round = now + kEvery;
    Snapshot l; { std::lock_guard<std::mutex> lock(g_live_mx); l = g_live_state; }
    const auto acc = launcher::yougame::account();
    // History is private. Do not carry it over when the signed-in identity changes.
    if(!acc.signed_in || l.data.me.code!=wide(acc.code)) {
      l.data.results.clear();
      l.rank_known=false;
    }
    const bool rank_wanted = !l.rank_known;
    trace("round: start");
    // 1. the public lobby read
    if (now >= next_lobby) {
      const std::string base = std::string("/api/games/") + kSlug + "/social?part=";
      std::string body;
      const int st = launcher::yougame::site_public_get(base + "counts", &body);
      trace("round: public counts status %d", st);
      const json c = st == 200 ? json::parse(body, nullptr, false) : json();
      if (c.is_object()) parse_counts(c, l.data);

      std::string rows;
      int rs = acc.signed_in ? launcher::yougame::site_get(base + "rooms", &rows) : 0;
      if (rs != 200) rs = launcher::yougame::site_public_get(base + "rooms", &rows);
      trace("round: public rooms status %d", rs);
      const auto directory = rs == 200 ? json::parse(rows, nullptr, false) : json();
      const auto list = directory.is_object() ? directory.find("rooms") : directory.end();
      if (list != directory.end() && list->is_array()) {
        parse_rooms(*list, l.data); l.lobby = SRC_OK; lobby_misses = 0;
      } else {
        // One refused or dropped read is tried again soon. It used to wait five minutes, so rooms opened meanwhile were
        // missing and closed ones stayed (12-21, TheOP: "it does not always list it"; two PCs behind one address share
        // YouGame's read limit). A list nobody has confirmed for a while is not shown as current.
        next_lobby = now + (rs == 429 ? 2 * kEvery : kEvery);
        ++lobby_misses;
        if (lobby_misses >= 4 || l.lobby != SRC_OK) { l.lobby = rs == 0 ? SRC_OFFLINE : SRC_NOT_YET; l.data.rooms.clear(); }
      }
    }
    // 2. you, your rank and your friends, with the launcher's own sign-in
    trace("round: account?");
    trace("round: account signed in %d app %d", acc.signed_in, acc.app);
    if (acc.signed_in) {
      l.data.me_known = true; l.data.me.name = wide(acc.name); l.data.me.code = wide(acc.code);
      if (!acc.app) {
        std::string body;
        if (rank_wanted && launcher::yougame::site_get(std::string("/api/multiplayer/rank?slug=") + kSlug + "&mode=singles&history=1", &body) == 200)
          l.rank_known = parse_rank(json::parse(body, nullptr, false), l.data);
        if (now >= next_friends) {   // who's online (friends marked), as the signed-in player sees it
          const int st = launcher::yougame::site_get(std::string("/api/games/") + kSlug + "/social?part=players", &body);
          trace("round: signed-in players status %d", st);
          const json j = st == 200 ? json::parse(body, nullptr, false) : json();
          if (j.is_object() && j.count("players")) { parse_players(j["players"], l.data); l.friends = SRC_OK; friend_misses = 0; }
          else {   // tried again soon, as the room list: for five minutes everyone kept the status of the last read
            next_friends = now + (st == 429 ? 2 * kEvery : kEvery);
            if (++friend_misses >= 4 || l.friends != SRC_OK) {
              l.friends = SRC_NOT_YET;
              for (auto& p : l.data.players) p.in_match = false;   // not known any more
              l.data.me.in_match = false;
            }
          }
          if (l.friends == SRC_OK) {   // and your friends who are on YouGame but not in the game (the Friends tab, Invite)
            std::string fb; const int fs = launcher::yougame::site_get(std::string("/api/games/") + kSlug + "/social?part=friends", &fb);
            trace("round: friends list status %d", fs);
            if (std::getenv("MELEE_PROBE_ME")) for (const char* path : {"/api/me", "/api/auth/me", "/api/account", "/api/settings", "/api/user/settings", "/api/privacy", "/api/session", "/api/auth/session", "/api/profile"}) {
              std::string pb; const int ps = launcher::yougame::site_get(path, &pb);
              std::string s = pb.rfind("<!", 0) == 0 ? std::string("html") : pb.substr(0, 600); for (char& c : s) if (c == '%') c = '_';
              trace((std::string("probe ") + path + " %d: " + s).c_str(), ps);
            }
            if (fs == 200) merge_friends(json::parse(fb, nullptr, false), l.data);
          }
        }
      }
    } else l.data.me_known = false;
    // 2b. sign-in by code: who's online (friends marked, you named) and your rank, the app closed or not
    if (l.friends != SRC_OK || !acc.signed_in) {
      if (const std::string token = device::token(); !token.empty()) {
        const std::wstring bearer = L"Authorization: Bearer " + wide(token) + L"\r\n";
        std::string body; const int st = https_req(L"GET", device::host(), L"/api/games/" + wide(kSlug) + L"/social?part=players", std::string(), bearer, &body, nullptr);
        trace("round: players by code status %d", st);
        const json j = st == 200 ? json::parse(body, nullptr, false) : json();
        if (j.is_object() && j.count("players")) { parse_players(j["players"], l.data); l.friends = SRC_OK; }
        if (st == 401) device::expire();
        if (l.friends == SRC_OK) {
          std::string fb; const int fs = https_req(L"GET", device::host(), L"/api/games/" + wide(kSlug) + L"/social?part=friends", std::string(), bearer, &fb, nullptr);
          if (fs == 200) merge_friends(json::parse(fb, nullptr, false), l.data);
        }
        if (rank_wanted) {
          std::string rb; const int rs = https_req(L"GET", device::host(), L"/api/multiplayer/rank?slug=" + wide(kSlug) + L"&mode=singles&history=1", std::string(), bearer, &rb, nullptr);
          const json r = rs == 200 ? json::parse(rb, nullptr, false) : json();
          if (r.is_object() && r.count("me") && r["me"].is_object()) {
            l.rank_known = parse_rank(r["me"], l.data);
            if (!l.data.me_known && !str(r["me"], "name").empty()) { l.data.me_known = true; l.data.me.name = wide(str(r["me"], "name")); }
          }
        }
      }
    }
    // the public rank board: its top players' pictures (a main, when known, still shows first)
    if (now >= next_board) {
      next_board = now + kBackoff;
      std::string bb; if (https_get(device::host(), L"/api/multiplayer/rank?slug=" + wide(kSlug), &bb) == 200) {
        const json b = json::parse(bb, nullptr, false);
        if (b.is_object() && b.count("top") && b["top"].is_array()) {
          board.clear();
          l.data.leaders.clear();
          for (const auto& e : b["top"]) {
            if (!e.is_object()) continue;
            auto number=[&](const char* key) {return e.count(key) && e[key].is_number() ? (int)e[key].get<double>() : -1;};
            l.data.leaders.push_back({wide(str(e,"name")),wide(str(e,"username")),number("place"),number("rating"),number("wins"),number("matches")});
            if(l.data.leaders.size()==10) break;
          }
          for (const auto& t : b["top"]) { const std::string u = str(t, "username"), a = str(t, "avatar_url"); if (!u.empty() && a.rfind("https://", 0) == 0) board[u] = a; }
        }
      }
    }
    for (auto& pl : l.data.players) if (pl.avatar.empty()) { auto it = board.find(narrow_ascii(pl.code)); if (it != board.end()) pl.avatar = it->second; }
    // 3. the YouGame app, only when it is already running and the public read gave nothing
    const bool staging = launcher::yougame::staging_env();
    const bool players_ok = l.friends == SRC_OK;   // who's online came over HTTPS with the launcher's sign-in
    if ((l.lobby != SRC_OK || !players_ok || (acc.signed_in && acc.app && rank_wanted)) && now >= next_app && launcher::yougame::app::running(staging)) {
      std::vector<json> asks;
      if (l.lobby != SRC_OK) asks = {{{"type", "socialCounts"}}, {{"type", "socialRooms"}}};
      if (!players_ok) asks.push_back({{"type", "socialPlayers"}, {"friends", false}});
      if (rank_wanted) asks.push_back({{"type", "mpRank"}, {"mode", "singles"}, {"standing", true}, {"history", true}});
      const auto got = launcher::yougame::app::social(staging, version, asks);
      bool any = false;
      auto result = [&](const char* type) -> json {
        auto it = got.answers.find(type);
        if (it == got.answers.end() || !it->second.is_object() || !it->second.value("ok", false)) return json();
        any = true; return it->second.value("result", json());
      };
      if (const json c = result("socialCounts"); c.is_object()) parse_counts(c, l.data);
      if (const json r = result("socialRooms"); r.is_object()) parse_rooms(r.value("rooms", json()), l.data);
      if (const json q = result("socialPlayers"); q.is_object()) parse_players(q.value("players", json()), l.data);
      if (const json k = result("mpRank"); k.is_object()) l.rank_known = parse_rank(k, l.data);
      if (got.hello.state == launcher::yougame::app::Answer::kSignedIn && !l.data.me_known) {
        l.data.me_known = true; l.data.me.name = wide(got.hello.name); l.data.me.code = wide(got.hello.code);
      }
      // notHere (the app has not checked this copy yet) says when to ask again; any other refusal waits 5 minutes.
      int retry_s = 0;
      for (const auto& kv : got.answers) if (kv.second.is_object() && kv.second.value("code", std::string()) == "notHere") retry_s = std::max(retry_s, std::max(2, num(kv.second, "retryAfter", 2)));
      if (!any) next_app = now + (retry_s ? (ULONGLONG)retry_s * 1000 : kBackoff);
      if (!any && retry_s) next_round = std::min(next_round, next_app);
    }
    merge_board(l.data, version);
    merge_friend_lobbies(l.data, acc.signed_in);
#ifndef MELEE_NO_SLIPPI
    merge_friend_watches(l.data, acc);
#endif
    trace("round: publish lobby %d", l.lobby);
    maybe_visit_mains(staging, version);
    add_unlisted_rooms(l.data);
    add_shared_room_members(l.data);
    publish(l);
    if (fetch_pictures(l.data.players, 8)) publish(l);   // pictures that just loaded
  }
}

// ---------------------------------------------------------------------------------------------- state
HWND g_owner = nullptr, g_window = nullptr, g_code = nullptr;
Callbacks g_cb;
bool g_preview = false, g_elo = false;
// A list the wheel scrolls by whole rows: the players, and the rooms or live games.
struct Scroll { int skip = 0, total = 0, fit = 0; RECT area{}; };
Scroll g_players_scroll, g_list_scroll;
void scrollbar(HDC dc, const Scroll& s, int x, int top, int h);
int g_list_tab = 0;     // 0 online, 1 friends
int g_rooms_tab = 0;    // 0 public rooms, 1 live games
int g_filter = 0;       // live games: 0 all, 1 ranked, 2 unranked, 3 2v2, 4 tournament
bool g_public = true;
std::wstring g_toast; ULONGLONG g_toast_until = 0;
int g_hot = -1; int g_hot_act = -1, g_hot_arg = 0;   // the hovered item (index in the last paint's list, and which item it is)
bool g_tracking = false;

enum Act { A_TAB_ONLINE, A_TAB_FRIENDS, A_ELO, A_LIVE_WATCH, A_PLAY, A_TAB_ROOMS, A_TAB_LIVE, A_FILTER,
           A_PUBLIC, A_PRIVATE, A_HUB, A_CREATE, A_CODE_JOIN, A_ROOM, A_LIVE_ROW, A_PLAYER_WATCH, A_MY_MAIN, A_SIGN_IN,
           A_ROOM_START, A_ROOM_INVITE, A_ROOM_LEAVE, A_ROOM_COPY, A_GAME_ROOM_COPY };
struct Hit { RECT r; int act, arg; };
std::vector<Hit> g_hits;

Data data_raw() {
  if (g_preview) { Data d = preview_data(); const std::vector<int> mine = my_mains(); if (!mine.empty()) d.me.main = mine.front(); return d; }
  Data d; { std::lock_guard<std::mutex> lock(g_live_mx); d = g_live_state.data; }
  const std::vector<int> mine = my_mains(); d.me.main = mine.empty() ? -1 : mine.front();
  std::lock_guard<std::mutex> lock(g_mains_mx);
  auto low = [](const std::wstring& w) { std::string u; for (wchar_t c : w) u += (char)std::tolower((int)(c < 128 ? c : '?')); return u; };
  for (auto& p : d.players) {
    p.wii = g_wii.count(low(p.code)) != 0;
    {   // searching now (search:<user>): "Searching Ranked" on their row
      // A fresh search mark (written in the last 2 minutes, cleared when the search ends) wins over YouGame's
      // "in_match": YouGame counts a queued player whose client already holds a room (the Wii's search) as in a
      // match (owner 12-11: MtnDewBatman shown in a match while searching Unranked). A watchable Friends match stays.
      auto s = g_searching.find(low(p.code));
      if (s != g_searching.end() && p.watch_room.empty()) {
        p.searching = std::wstring(s->second.begin(), s->second.end());
        p.in_match = false;
      }
    }
    // YouGame's "in_match" covers everyone whose launcher or game holds any room, the players' shared world included: on
    // 12-21 it named 8 players while YouGame's own count of matches was 0, so people sitting in the launcher read
    // "In a match". It counts only with a sign of a match: their launcher says which character they are playing now, or
    // YouGame offers the match to watch.
    p.in_match = p.in_match && (!p.watch_room.empty() || g_playing.count(low(p.code)) != 0);
    if (p.in_match) {   // in a match: the character they are playing now, when their launcher shares it
      auto now_it = g_playing.find(low(p.code));
      if (now_it != g_playing.end()) { p.main = now_it->second; continue; }
    }
    if (p.main >= 0) continue;
    auto it = g_mains.find(low(p.code));   // their pick or last character, from their own launcher
    if (it != g_mains.end()) { p.main = it->second; continue; }
    // else their last character in your own replays, by code, then by name (owner 11-29)
    it = g_seen_mains.find(low(p.code)); if (it == g_seen_mains.end()) it = g_seen_mains.find(low(p.name));
    if (it != g_seen_mains.end()) p.main = it->second;
  }
  // Owner 12-13 (his own icon showed "H"): with no main picked, you get the same as everyone else's row: your last
  // character as your launcher shared it, else the one you play in this PC's replays. Your row in the list matches.
  if (d.me.main < 0) {
    for (const std::string& key : {low(d.me.code), low(d.me.name)}) {
      if (key.empty()) continue;
      if (auto shared = g_mains.find(key); shared != g_mains.end()) { d.me.main = shared->second; break; }
      if (auto seen = g_seen_mains.find(key); seen != g_seen_mains.end()) { d.me.main = seen->second; break; }
    }
  }
  if (d.me.main >= 0) for (auto& p : d.players) if (p.you && p.main < 0) p.main = d.me.main;
  return d;
}
// Live games most watched first everywhere: the featured match (LIVE bar, Spectate) is the one most people watch.
Data data() {
  Data d = data_raw();
  // owner 12-06: the name without YouGame's #tag everywhere it shows (list rows, your account box, chat, invites)
  auto bare = [](std::wstring& n) { const size_t h = n.find(L'#'); if (h != std::wstring::npos && h > 0) n.resize(h); };
  for (auto& p : d.players) bare(p.name);
  bare(d.me.name);
  for (auto& r : d.rooms) { bare(r.name); bare(r.host); for (auto& m : r.member_names) bare(m); }
  // Higher ranks on top, then the unranked (owner 11-29); the list keeps friends in their own group.
  std::stable_sort(d.players.begin(), d.players.end(), [](const Player& x, const Player& y) { return x.rating > y.rating; });
  std::stable_sort(d.live.begin(), d.live.end(), [](const Live& a, const Live& b) { return a.viewers > b.viewers; });
  // You, first in the Online list while signed in, with the launcher open whether or not the game is (YouGame lists
  // players only while their game is open, owner 11-27: "I want to see myself here").
  // A locally signed-in account absent from the service roster is not counted as confirmed online.
  if (d.me_known && !d.me.name.empty() && !g_preview) {
    Player you = d.me;
    // This PC knows better than YouGame's last read: no game open here, or no match being played in it, is no match
    // (12-21, TheOP: "says im in a match when im just in the launcher").
    you.in_match = you.in_match && g_game_running.load() && g_playing_mine >= 0;
    you.you = true; you.friend_ = false; you.link = 0; you.hidden = d.players_known && !d.me_listed;
    d.players.insert(d.players.begin(), you);
  }
  // The signed-in player list includes people in matches, while the public count can cover a different
  // population. The tab and section counts must describe the rows this page actually shows.
  if (d.players_known && !g_preview) { d.online = 0; for (const auto& p : d.players) d.online += !p.hidden; }
  return d;
}
int lobby_state() { if (g_preview) return SRC_OK; std::lock_guard<std::mutex> lock(g_live_mx); return g_live_state.lobby; }

// ---------------------------------------------------------------------------------------------- drawing
// The page's scale: the window's DPI, made smaller when the page is narrower or shorter than its layout needs (a small
// screen at a high Windows scale), so nothing is cut off. Set at the start of each paint. g_exact_px: draw_badge for
// the skin, which passes real pixels.
int g_fit_dpi = 0; bool g_exact_px = false;
int dpi() { return g_exact_px ? 96 : g_fit_dpi ? g_fit_dpi : g_window ? GetDpiForWindow(g_window) : 96; }
int S(int n) { return MulDiv(n, dpi(), 96); }
RECT rc(int x, int y, int w, int h) { return RECT{x, y, x + w, y + h}; }

// The navy ones take the launcher colour with the Melee look's "Color the whole launcher" (launcher_theme.h).
#define C_BG_TOP launcher::theme::surface(RGB(0x17, 0x1F, 0x30))
#define C_BG_BOT launcher::theme::surface(RGB(0x11, 0x18, 0x25))
#define C_PANEL launcher::theme::surface(RGB(0x19, 0x21, 0x31))
#define C_SEP launcher::theme::surface(RGB(0x22, 0x2B, 0x42))
#define C_DIM launcher::theme::surface(RGB(0x8D, 0x9B, 0xB5))
#define C_FAINT launcher::theme::surface(RGB(0x66, 0x74, 0x8E))
#define C_BTN launcher::theme::surface(RGB(0x21, 0x2B, 0x42))
#define C_BTN_BORDER launcher::theme::surface(RGB(0x35, 0x41, 0x5F))
#define C_BTN_HOT launcher::theme::surface(RGB(0x2A, 0x36, 0x52))
#define C_FIELD launcher::theme::surface(RGB(0x0E, 0x15, 0x22))
#define C_FIELD_BORDER launcher::theme::surface(RGB(0x2B, 0x36, 0x52))
#define C_CHIP launcher::theme::surface(RGB(0x26, 0x30, 0x4A))
const COLORREF C_TEXT = RGB(0xE7, 0xEC, 0xF5), C_OK = RGB(0x5A, 0xC8, 0x8A), C_AMBER = RGB(0xE5, 0xA8, 0x4A), C_CHIP_TEXT = RGB(0xC8, 0xD2, 0xE6), C_WATCH = RGB(0xCD, 0xB8, 0xFF), C_LIVE_BG = RGB(0x5A, 0x1F, 0x26), C_LIVE = RGB(0xFF, 0x8F, 0x8F), C_FRIEND = RGB(0x9F, 0x71, 0xF1);
const COLORREF kTierColor[6] = {RGB(0xD9, 0x90, 0x63), RGB(0xC9, 0xD2, 0xDC), RGB(0xF0, 0xC2, 0x4A),
                                RGB(0x5F, 0xD8, 0xC8), RGB(0x77, 0xBA, 0xF2), RGB(0xFF, 0xC8, 0x57)};
const wchar_t* kTierName[6] = {L"Bronze", L"Silver", L"Gold", L"Platinum", L"Diamond", L"Challenger"};
// YouGame's tiers by rating (sdk.md: Bronze under 900, Silver 900+, Gold 1100+, Platinum 1300+, Diamond 1500+;
// Challenger is a Diamond in the game's top 100, which a rating alone cannot tell). For players YouGame sends only a rating for.
int tier_of(int rating) { return rating < 0 ? -1 : rating >= 1500 ? 4 : rating >= 1300 ? 3 : rating >= 1100 ? 2 : rating >= 900 ? 1 : 0; }
int my_tier_of(const Data& d) { return d.me_tier >= 0 ? d.me_tier : tier_of(d.me.rating); }

struct Fonts { HFONT title, body, bold, sm, tiny, icon, icon_small, btn, name; int dpi = 0; } g_f;
HFONT make_font(int px, int weight, const wchar_t* face = L"Segoe UI") {
  LOGFONTW lf{}; lf.lfHeight = -S(px); lf.lfWeight = weight; lf.lfQuality = CLEARTYPE_QUALITY; wcscpy_s(lf.lfFaceName, face);
  return CreateFontIndirectW(&lf);
}
void fonts() {
  if (g_f.dpi == dpi()) return;
  for (HFONT f : {g_f.title, g_f.body, g_f.bold, g_f.sm, g_f.tiny, g_f.icon, g_f.icon_small, g_f.btn, g_f.name}) if (f) DeleteObject(f);
  g_f.dpi = dpi();
  g_f.title = make_font(21, FW_SEMIBOLD); g_f.body = make_font(12, FW_NORMAL); g_f.bold = make_font(13, FW_SEMIBOLD);
  g_f.sm = make_font(11, FW_NORMAL); g_f.name = make_font(12, FW_SEMIBOLD); g_f.tiny = make_font(10, FW_BOLD); g_f.btn = make_font(12, FW_SEMIBOLD);
  g_f.icon = make_font(15, FW_NORMAL, L"Segoe MDL2 Assets"); g_f.icon_small = make_font(12, FW_NORMAL, L"Segoe MDL2 Assets");
  if (g_code) SendMessageW(g_code, WM_SETFONT, (WPARAM)g_f.body, FALSE);   // never a deleted font
}
const wchar_t kEye[] = L"\uE890", kFriend[] = L"\uE8FA", kRules[] = L"\uE8A5", kLock[] = L"\uE72E", kPeople[] = L"\uE716";

// Rounded shapes are anti-aliased (GDI+): a rounded rectangle path in pixels.
void round_path(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
  const float d = std::min({r * 2, w, h});
  if (d <= 0.5f) { path.AddRectangle(Gdiplus::RectF(x, y, w, h)); return; }
  path.AddArc(x, y, d, d, 180, 90); path.AddArc(x + w - d, y, d, d, 270, 90);
  path.AddArc(x + w - d, y + h - d, d, d, 0, 90); path.AddArc(x, y + h - d, d, d, 90, 90); path.CloseFigure();
}
Gdiplus::Color gcolor(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
void fill(HDC dc, RECT r, COLORREF c, int radius = 0) {
  if (!radius) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); return; }
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::GraphicsPath path; round_path(path, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), (float)S(radius));
  Gdiplus::SolidBrush b(gcolor(c)); g.FillPath(&b, &path);
}
void frame(HDC dc, RECT r, COLORREF fillc, COLORREF border, int radius) {
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::GraphicsPath path; round_path(path, r.left + 0.5f, r.top + 0.5f, (float)(r.right - r.left) - 1, (float)(r.bottom - r.top) - 1, (float)S(radius));
  Gdiplus::SolidBrush b(gcolor(fillc)); g.FillPath(&b, &path);
  Gdiplus::Pen pen(gcolor(border), 1.0f); g.DrawPath(&pen, &path);
}
int width_of(HDC dc, HFONT f, const std::wstring& s) {
  if (const int w = launcher::melee_look::text_width(s, f); w >= 0) return w;
  HGDIOBJ o = SelectObject(dc, f); SIZE z{}; GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z); SelectObject(dc, o); return z.cx;
}
void text(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT fl = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX) {
  if (launcher::melee_look::text(dc, s, r, f, c, fl)) return;
  HGDIOBJ o = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
  DrawTextW(dc, s.c_str(), -1, &r, fl | DT_NOPREFIX); SelectObject(dc, o);
}
// Runs of text on one line, each its own font and colour; returns the x after the last run.
struct Run { std::wstring s; HFONT f; COLORREF c; };
int runs(HDC dc, const std::vector<Run>& rs, int x, int y, int h, int right) {
  for (const auto& r : rs) { if (x >= right) break; int w = width_of(dc, r.f, r.s); text(dc, r.s, RECT{x, y, std::min(right, x + w + 1), y + h}, r.f, r.c); x += w; }
  return x;
}

HICON stock_icon(int character, int px) {
  static std::map<int, HICON> cache;   // character * 1000 + size in pixels
  if (character < 0 || character > 25 || px <= 0) return nullptr;
  HICON& icon = cache[character * 1000 + px];
  if (!icon) icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(100 + character), IMAGE_ICON, px, px, LR_DEFAULTCOLOR);
  return icon;
}
void stock(HDC dc, int character, int x, int y, int px, const std::wstring& name = std::wstring()) {
  // No main known and a name: the name's first letter on a colour of its own (owner 11-30: rows of grey heads).
  // YouGame gives games names and usernames, never pictures (its SDK guide), so this is the picture for most players.
  if (character < 0 && !name.empty()) {
    static const COLORREF kHues[8] = {RGB(0xE0, 0x5A, 0x4E), RGB(0xE8, 0x9B, 0x3A), RGB(0xC9, 0xB0, 0x2E), RGB(0x4F, 0xB5, 0x6A),
                                      RGB(0x36, 0xA9, 0xB8), RGB(0x4C, 0x7F, 0xE0), RGB(0x8E, 0x63, 0xD9), RGB(0xD0, 0x5C, 0xA8)};
    unsigned h = 2166136261u;
    for (wchar_t c : name) h = (h ^ (unsigned)towlower(c)) * 16777619u;
    fill(dc, rc(x, y, S(px), S(px)), kHues[h % 8], px / 2);
    wchar_t first = 0;
    for (wchar_t c : name) if (iswalnum(c)) { first = towupper(c); break; }
    if (first) {
      HFONT f = make_font(std::max(9, px * 11 / 20), FW_BOLD, L"Segoe UI");
      text(dc, std::wstring(1, first), rc(x, y, S(px), S(px)), f, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE); DeleteObject(f);
    }
    return;
  }
  if (character < 0) {   // YouGame does not say who a player mains: a plain avatar
    fill(dc, rc(x, y, S(px), S(px)), RGB(0x2B, 0x36, 0x52), px / 2);
    HFONT f = make_font(std::max(9, px * 2 / 3), FW_NORMAL, L"Segoe MDL2 Assets");
    text(dc, L"\uE77B", rc(x, y, S(px), S(px)), f, RGB(0x8D, 0x9B, 0xB5), DT_CENTER | DT_VCENTER | DT_SINGLELINE); DeleteObject(f);
    return;
  }
  if (HICON i = stock_icon(character, S(px))) DrawIconEx(dc, x, y, i, S(px), S(px), 0, nullptr, DI_NORMAL);
}

void badge(HDC dc, int tier, int x, int y, int px) {
  const int side = S(px);
  if (tier < 0) {   // unranked: a dashed ring with a ?
    LOGBRUSH lb{BS_SOLID, RGB(0xAE, 0xB8, 0xC8), 0}; const DWORD dash[2] = {(DWORD)std::max(2, side / 6), (DWORD)std::max(2, side / 10)};
    HPEN p = ExtCreatePen(PS_GEOMETRIC | PS_USERSTYLE | PS_ENDCAP_FLAT, std::max(1, side / 11), &lb, 2, dash); HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const int in = std::max(1, side / 10); Ellipse(dc, x + in, y + in, x + side - in, y + side - in);
    SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(p);
    HFONT f = make_font(std::max(9, px * 11 / 20), FW_BOLD); text(dc, L"?", rc(x, y, side, side), f, RGB(0xD7, 0xDE, 0xEA), DT_CENTER | DT_VCENTER | DT_SINGLELINE); DeleteObject(f);
    return;
  }
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = kBadgeSize; bi.bmiHeader.biHeight = -kBadgeSize;
  bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC md = CreateCompatibleDC(dc); HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bm && bits) {
    memcpy(bits, kBadgeBgra[std::min(tier, kBadgeCount - 1)], kBadgeSize * kBadgeSize * 4);
    Gdiplus::Bitmap art(kBadgeSize, kBadgeSize, kBadgeSize * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    Gdiplus::Graphics g(dc);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    if (art.GetLastStatus() != Gdiplus::Ok || g.DrawImage(&art, Gdiplus::Rect(x, y, side, side), 0, 0, kBadgeSize, kBadgeSize, Gdiplus::UnitPixel) != Gdiplus::Ok) {
      HGDIOBJ o = SelectObject(md, bm);   // no GDI+: a plain blend
      BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
      AlphaBlend(dc, x, y, side, side, md, 0, 0, kBadgeSize, kBadgeSize, bf);
      SelectObject(md, o);
    }
  }
  if (bm) DeleteObject(bm); DeleteDC(md);
}

void hit(RECT r, int act, int arg = 0) { g_hits.push_back({r, act, arg}); }
bool is_hot(int act, int arg = 0) { return g_hot >= 0 && g_hot_act == act && g_hot_arg == arg; }   // any order: the list is rebuilt while painting

// A launcher button: accent for the main action, quiet otherwise. Registers its hit box.
void button(HDC dc, RECT r, const std::wstring& label, bool accent, int act, int arg = 0, const wchar_t* icon = nullptr, bool watch = false) {
  const bool hot = (hit(r, act, arg), is_hot(act, arg));
  if (launcher::melee_look::button(dc, r, accent ? (hot ? launcher::theme::glow() : launcher::theme::top()) : (hot ? C_BTN_HOT : C_BTN),
                                  accent ? launcher::theme::bottom() : (hot ? C_BTN_HOT : C_BTN),
                                  accent ? RGB(0xC7, 0xAE, 0xFC) : watch ? RGB(0x5B, 0x4A, 0x8A) : RGB(0x4D, 0x5B, 0x80))) {
  } else if (accent) {
    TRIVERTEX v[2] = {{r.left, r.top, 0, 0, 0, 0xff00}, {r.right, r.bottom, 0, 0, 0, 0xff00}};
    COLORREF t = hot ? launcher::theme::glow() : launcher::theme::top(), b = launcher::theme::bottom();
    v[0].Red = GetRValue(t) << 8; v[0].Green = GetGValue(t) << 8; v[0].Blue = GetBValue(t) << 8;
    v[1].Red = GetRValue(b) << 8; v[1].Green = GetGValue(b) << 8; v[1].Blue = GetBValue(b) << 8;
    (void)v;   // the accent's gradient, top to bottom, in an anti-aliased rounded box
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath path; round_path(path, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), (float)S(7));
    Gdiplus::LinearGradientBrush lb(Gdiplus::PointF(0, (float)r.top - 1), Gdiplus::PointF(0, (float)r.bottom + 1), gcolor(t), gcolor(b));
    g.FillPath(&lb, &path);
  } else frame(dc, r, hot ? C_BTN_HOT : C_BTN, watch ? RGB(0x5B, 0x4A, 0x8A) : C_BTN_BORDER, 7);
  const COLORREF fg = accent ? launcher::theme::on_accent() : watch ? C_WATCH : C_TEXT;
  const int iw = icon ? width_of(dc, g_f.icon_small, icon) + S(6) : 0, tw = width_of(dc, g_f.btn, label);
  int x = r.left + (r.right - r.left - iw - tw) / 2;
  if (icon) { text(dc, icon, rc(x, r.top, iw, r.bottom - r.top), g_f.icon_small, fg); x += iw; }
  text(dc, label, rc(x, r.top, tw + 2, r.bottom - r.top), g_f.btn, fg);
}
void chip(HDC dc, RECT r, const std::wstring& s, COLORREF bg, COLORREF fg, HFONT f) { fill(dc, r, bg, (r.bottom - r.top) / 2 * 96 / dpi()); text(dc, s, r, f, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
int chip_w(HDC dc, const std::wstring& s, HFONT f) { return width_of(dc, f, s) + S(14); }

// ---------------------------------------------------------------------------------------------- the page
std::wstring status_line(const std::wstring& what) {
  switch (lobby_state()) {
    case SRC_WAIT: return L"Loading " + what + L" from YouGame...";
    case SRC_OFFLINE: return L"Can't reach YouGame right now. Trying again shortly.";
    default: return L"YouGame hasn't opened " + what + L" to the launcher yet. This fills in by itself once it does.";
  }
}
void header(HDC dc, const Data& d, int W) {
  text(dc, L"Multiplayer Lobby", rc(S(22), S(20), S(260), S(36)), g_f.title, RGB(255, 255, 255));
  int x = S(22) + width_of(dc, g_f.title, L"Multiplayer Lobby") + S(12);
  if (g_preview) { chip(dc, rc(x, S(29), chip_w(dc, L"Preview", g_f.tiny), S(18)), L"Preview", C_CHIP, C_AMBER, g_f.tiny); x += chip_w(dc, L"Preview", g_f.tiny); }
  const int left = x + S(16);   // nothing on the right may reach the title
  int right = W - S(22);
  if (d.me_known) {   // you, top right: character, name and code, badge
    const int bw = S(30), nw = std::min(S(150), std::max(width_of(dc, g_f.bold, d.me.name), width_of(dc, g_f.sm, d.me.code)));
    badge(dc, my_tier_of(d), right - bw, S(23), 30); right -= bw + S(8);
    text(dc, d.me.name, rc(right - nw, d.me.code.empty() ? S(29) : S(21), nw, S(18)), g_f.bold, RGB(255, 255, 255));
    text(dc, d.me.code, rc(right - nw, S(38), nw, S(14)), g_f.sm, C_DIM); right -= nw + S(6);
    stock(dc, d.me.main, right - S(22), S(27), 22, d.me.name); hit(rc(right - S(24), S(25), S(26), S(26)), A_MY_MAIN); right -= S(22) + S(12);
    fill(dc, rc(right, S(24), 1, S(28)), C_SEP); right -= S(12);
  }
  if (d.known) {   // 128 online \u00B7 96 in game \u00B7 14 in rooms
    const std::wstring parts[3] = {std::to_wstring(d.online) + L" online", std::to_wstring(d.in_match) + L" in game", std::to_wstring(d.in_rooms) + L" in rooms"};
    int all = S(13); for (int i = 0; i < 3; ++i) all += width_of(dc, g_f.body, parts[i]) + (i ? S(14) : 0);
    const int first = right - all >= left ? 2 : right - S(13) - width_of(dc, g_f.body, parts[0]) >= left ? 0 : -1;   // narrow: only who's online, or nothing
    for (int i = first; i >= 0; --i) {
      const int w = width_of(dc, g_f.body, parts[i]); right -= w; text(dc, parts[i], rc(right, S(28), w + 1, S(18)), g_f.body, C_DIM);
      if (i == 0) { right -= S(13); fill(dc, rc(right, S(34), S(7), S(7)), C_OK, 4); } else right -= S(14);
    }
  }
}

void online_list(HDC dc, const Data& d, RECT p) {
  frame(dc, p, C_PANEL, C_SEP, 10);
  const int x0 = p.left + S(12), x1 = p.right - S(12);
  // Tabs and the Show Elo switch
  int x = x0; const int ty = p.top + S(8);
  const std::wstring tabs[2] = {L"Online" + (d.known ? L" " + std::to_wstring(d.online) : L""), L"Friends" + (d.known ? L" " + std::to_wstring(std::count_if(d.players.begin(), d.players.end(), [](const Player& q) { return q.friend_; })) : L"")};
  for (int i = 0; i < 2; ++i) {
    const int w = width_of(dc, g_f.bold, tabs[i]); RECT r = rc(x, ty, w, S(26));
    text(dc, tabs[i], r, g_f.bold, g_list_tab == i ? RGB(255, 255, 255) : C_DIM);
    if (g_list_tab == i) fill(dc, rc(x, ty + S(27), w, S(2)), launcher::theme::accent);
    hit(RECT{r.left - S(4), r.top, r.right + S(4), r.bottom + S(4)}, i == 0 ? A_TAB_ONLINE : A_TAB_FRIENDS); x += w + S(16);
  }
  {
    const int sw = S(28), sh = S(16);
    const wchar_t* label = x1 - sw - S(6) - width_of(dc, g_f.sm, L"Show Elo") < x ? L"Elo" : L"Show Elo";
    const int lw = width_of(dc, g_f.sm, label);
    RECT s = rc(x1 - sw, ty + S(5), sw, sh); fill(dc, s, g_elo ? launcher::theme::accent : C_FIELD_BORDER, 8);
    fill(dc, rc(g_elo ? s.right - S(14) : s.left + S(2), s.top + S(2), S(12), S(12)), RGB(255, 255, 255), 6);
    text(dc, label, rc(s.left - S(6) - lw, ty, lw + 1, S(26)), g_f.sm, g_elo ? C_TEXT : C_DIM);
    hit(RECT{s.left - S(6) - lw, ty, s.right, ty + S(26)}, A_ELO);
  }
  fill(dc, rc(x0, ty + S(29), x1 - x0, 1), C_SEP);
  int y = ty + S(36);
  if (!d.known) {
    text(dc, kPeople, rc(x0, y + S(40), x1 - x0, S(30)), g_f.icon, C_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT m = rc(x0 + S(8), y + S(76), x1 - x0 - S(16), S(60));
    text(dc, status_line(L"who's online"), m, g_f.body, C_DIM, DT_CENTER | DT_WORDBREAK);
    return;
  }
  auto section = [&](const std::wstring& name, int n) {
    text(dc, name, rc(x0 + S(2), y, S(120), S(20)), g_f.tiny, C_FAINT);
    text(dc, std::to_wstring(n), rc(x1 - S(60), y, S(58), S(20)), g_f.tiny, C_FAINT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    y += S(22);
  };
  auto row = [&](const Player& q, int index) {
    const int lines = q.build ? 3 : 2, h = S(lines == 3 ? 56 : 42);
    if (y + h > p.bottom - S(6)) return false;
    const int eloW = g_elo ? S(30) + S(6) : 0;
    const int badgeX = x1 - eloW - S(24), eyeX = badgeX - S(8) - S(20), nameR = eyeX - S(8);
    const int midY = y + (h - S(24)) / 2;
    if (q.main >= 0 || !draw_avatar(dc, q.avatar, x0 + S(4), midY, S(24))) stock(dc, q.main, x0 + S(4), midY, 24, q.name);
    int nx = x0 + S(38), ny = y + (lines == 3 ? S(4) : S(4));
    if (q.friend_) { text(dc, kFriend, rc(nx, ny, S(16), S(18)), g_f.icon_small, C_FRIEND); nx += S(18); }
    const std::wstring shown = q.you ? q.name + L" (you)" : q.name;
    const NameTag* tag = tag_of(q);
    const int tagW = tag ? width_of(dc, g_f.tiny, tag->word) + S(10) + (int)tag_lead(*tag, S(14)) : 0, devW = tag ? tagW + S(4) : 0;
    text(dc, shown, RECT{nx, ny, nameR - devW, ny + S(18)}, g_f.name, tag && tag->name ? tag->name : C_TEXT);
    if (tag) {   // the tag right after the name, centred on the name's line (owner 11-29)
      const int px = std::min(nx + width_of(dc, g_f.name, shown) + S(5), nameR - tagW);
      draw_tag(dc, rc(px, ny + S(2), tagW, S(14)), *tag, g_f.tiny, C_BG_BOT);
    }
    const int t = tier_of(q.rating);
    const COLORREF rank_color = t >= 0 ? kTierColor[t] : RGB(0xAE, 0xB8, 0xC8);
    const wchar_t* rank = t >= 0 ? kTierName[t] : L"No rank yet";
    if (q.hidden) text(dc, rank, RECT{x0 + S(38), ny + S(18), nameR, ny + S(34)}, g_f.sm, rank_color);
    else runs(dc, {{!q.party.empty() ? L"In a party" : q.in_match ? L"In match" : !q.searching.empty() ? L"Searching " + q.searching : L"Online", g_f.sm, !q.party.empty() ? C_OK : q.in_match ? C_AMBER : C_OK},
{L" \u00B7 ", g_f.sm, C_DIM},
                   {rank, g_f.sm, rank_color}}, x0 + S(38), ny + S(18), S(16), nameR);
    if (q.build) text(dc, kBuildName[q.build], RECT{x0 + S(38), ny + S(34), nameR, ny + S(50)}, g_f.sm, kBuildColor[q.build]);
    if (!q.watch_room.empty() && !q.you) {
      RECT e = rc(eyeX, midY, S(20), S(24)); text(dc, kEye, e, g_f.icon, C_WATCH, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      hit(e, A_PLAYER_WATCH, index);
    }
    badge(dc, t, badgeX + S(1), midY + S(1), 22);
    if (g_elo && q.rating >= 0) text(dc, std::to_wstring(q.rating), rc(x1 - S(30), midY, S(30), S(24)), g_f.btn, t >= 0 ? kTierColor[t] : C_FAINT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    y += h + S(2);
    return true;
  };
  int friends = 0; for (const auto& q : d.players) friends += q.friend_;
  std::vector<int> list;   // friends first, then everyone (Online tab)
  for (int i = 0; i < (int)d.players.size(); ++i) if (d.players[i].friend_) list.push_back(i);
  if (g_list_tab == 0) for (int i = 0; i < (int)d.players.size(); ++i) if (!d.players[i].friend_) list.push_back(i);
  if (list.empty()) {
    if (!d.players_known) hit(rc(x0, y + S(30), x1 - x0, S(40)), A_SIGN_IN);   // signs in by code
    text(dc, !d.players_known ? L"Sign in to see who's online." : g_list_tab == 1 ? L"None of your friends are online." : L"Nobody else is online right now.", rc(x0, y + S(30), x1 - x0, S(40)), g_f.body, C_DIM, DT_CENTER | DT_WORDBREAK);
    return;
  }
  Scroll& sc = g_players_scroll; sc.area = RECT{p.left, y, p.right, p.bottom}; sc.total = (int)list.size();
  sc.skip = std::clamp(sc.skip, 0, std::max(0, sc.total - 1)); sc.fit = 0;
  const int top = y; int last = -1;
  for (int k = sc.skip; k < sc.total; ++k) {
    const int sec = d.players[list[k]].friend_ ? 0 : 1;
    if (sec != last) {
      if (y + S(22 + 42) > p.bottom - S(6)) break;
      if (last == 0) y += S(4);
      if (sec == 0) section(L"FRIENDS", friends); else section(L"EVERYONE", std::max(0, d.online - friends));
      last = sec;
    }
    if (!row(d.players[list[k]], list[k])) break;
    ++sc.fit;
  }
  scrollbar(dc, sc, p.right - S(6), top + S(2), p.bottom - top - S(10));
}
void scrollbar(HDC dc, const Scroll& s, int x, int top, int h) {   // a thin thumb, only when rows are hidden
  if (s.total <= s.fit || s.total <= 0 || h < S(20)) return;
  const int th = std::max(S(24), h * s.fit / s.total), ty = top + (h - th) * s.skip / std::max(1, s.total - s.fit);
  fill(dc, rc(x, top, S(4), h), C_SEP, 2);
  fill(dc, rc(x, std::min(ty, top + h - th), S(4), th), C_DIM, 2);
}

void live_bar(HDC dc, const Data& d, RECT p) {
  frame(dc, p, C_PANEL, C_SEP, 10);
  const Live& m = d.live.front();
  int x = p.left + S(12); const int cy = p.top + (p.bottom - p.top) / 2;
  const int cw = chip_w(dc, L"\u25CF LIVE", g_f.tiny);
  chip(dc, rc(x, cy - S(10), cw, S(20)), L"\u25CF LIVE", C_LIVE_BG, C_LIVE, g_f.tiny); x += cw + S(10);
  RECT w = rc(p.right - S(12) - S(82), cy - S(14), S(82), S(28));
  const std::wstring views = std::to_wstring(m.viewers); const int vw = width_of(dc, g_f.body, views);
  const int vx = w.left - S(14) - vw;
  text(dc, views, rc(vx, cy - S(9), vw + 1, S(18)), g_f.body, C_DIM);
  text(dc, kEye, rc(vx - S(20), cy - S(9), S(16), S(18)), g_f.icon_small, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  const int namesR = vx - S(30);
  auto side = [&](const std::vector<Side>& s) { for (const auto& q : s) { stock(dc, q.main, x, cy - S(10), 20, q.name); x += S(25); const int nw = width_of(dc, g_f.bold, q.name); text(dc, q.name, RECT{x, cy - S(10), std::min(namesR, x + nw + 1), cy + S(10)}, g_f.bold, C_TEXT); x += nw + S(8); } };
  side(m.a); text(dc, L"vs", rc(x, cy - S(9), S(18), S(18)), g_f.sm, C_DIM); x += S(22); side(m.b);
  button(dc, w, L"Watch", true, A_LIVE_WATCH, 0, kEye);
}

void queues(HDC dc, const Data& d, RECT p) {
  frame(dc, p, C_PANEL, C_SEP, 10);
  const wchar_t* names[3] = {L"Play unranked", L"Play ranked", L"Play 2v2"};
  const int gap = S(8), w = (p.right - p.left - S(28) - gap * 2) / 3;
  for (int i = 0; i < 3; ++i) {
    RECT b = rc(p.left + S(14) + i * (w + gap), p.top + S(12), w, S(32));
    button(dc, b, names[i], i == 1, A_PLAY, i);
    if (d.known) text(dc, std::to_wstring(d.waiting[i]) + L" in queue \u00B7 " + std::to_wstring(d.playing[i]) + L" in game",
                      rc(b.left, b.bottom + S(4), w, S(16)), g_f.sm, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
}

void place_code(RECT r) {
  if (!g_code) return;
  RECT cur{}; GetWindowRect(g_code, &cur); MapWindowPoints(nullptr, g_window, (POINT*)&cur, 2);
  if (!EqualRect(&cur, &r)) MoveWindow(g_code, r.left, r.top, r.right - r.left, r.bottom - r.top, FALSE);
  if (!IsWindowVisible(g_code)) ShowWindow(g_code, SW_SHOWNA);
}

std::wstring lobby_rules_label(const std::string& raw) {
  const json rules = json::parse(raw, nullptr, false);
  if (!rules.is_object()) return {};
  std::wstring out;
  auto add = [&](const std::wstring& part) { if (!part.empty()) out += (out.empty() ? L"" : L" \u00B7 ") + part; };
  if (rules.value("squad", false)) add(L"Squad Strike");
  else add(rules.value("teams", false) ? L"Teams" : L"Singles");
  if (rules.value("mode", std::string()) == "time") add(std::to_wstring(rules.value("minutes", 0)) + L" min");
  else if (rules.count("stocks")) add(std::to_wstring(rules.value("stocks", 0)) + L" stocks");
  add(std::wstring(L"Friendly fire ") + (rules.value("friendlyFire", false) ? L"on" : L"off"));
  if (rules.count("pause")) add(std::wstring(L"pause ") + (rules.value("pause", false) ? L"on" : L"off"));
  return out;
}
void rooms_panel(HDC dc, const Data& d, RECT p) {
  frame(dc, p, C_PANEL, C_SEP, 10);
  const int x0 = p.left + S(14), x1 = p.right - S(14);
  const auto room = launcher::room::current();
  if (!room.code.empty() || !room.error.empty()) {
    if (g_code) ShowWindow(g_code, SW_HIDE);
    int y = p.top + S(14);
    text(dc, wide(room.name.empty() ? "Friends room" : room.name), rc(x0, y, x1-x0, S(26)), g_f.bold, C_TEXT);
    y += S(32);
    text(dc, wide(std::string("Friends room  ") + room.code),
         rc(x0, y, x1-x0, S(24)), g_f.body, C_DIM);
    y += S(36);
    for (const auto& member : room.members) {
      text(dc, wide(member.second.name + (member.first == room.host ? " (host)" : "")),
           rc(x0, y, x1-x0-S(70), S(24)), g_f.body, C_TEXT);
      text(dc, member.second.ready ? L"Ready" : L"Checking", rc(x1-S(70), y, S(70), S(24)),
           g_f.sm, member.second.ready ? C_OK : C_DIM);
      y += S(30);
    }
    const std::string status = !room.error.empty() ? room.error : room.started ? "Arena open. Players can join using this room code."
        : room.launching ? "Opening the host arena..." : room.connected ? "Waiting for players" : "Connecting to YouGame...";
    text(dc, wide(status), rc(x0, y+S(10), x1-x0, S(50)), g_f.body, room.error.empty() ? C_DIM : C_AMBER, DT_WORDBREAK);
    y += S(74);
    int x = x0;
    if (room.hosting() && !room.started) {
      button(dc, rc(x,y,S(90),S(30)), L"Start", room.can_start(), room.can_start() ? A_ROOM_START : -1);
      x += S(100);
    }
    button(dc, rc(x,y,S(90),S(30)), L"Invite", false, A_ROOM_INVITE); x += S(100);
    button(dc, rc(x,y,S(90),S(30)), L"Copy code", false, A_ROOM_COPY);
    button(dc, rc(x0,y+S(40),S(90),S(30)), L"Leave", false, A_ROOM_LEAVE);
    return;
  }
  int x = x0; const int ty = p.top + S(10);
  const std::wstring tabs[2] = {L"Friends rooms" + (d.known ? L" " + std::to_wstring(d.rooms.size()) : L""), L"Live games" + (d.known ? L" " + std::to_wstring(d.live.size()) : L"")};
  for (int i = 0; i < 2; ++i) {
    const int iw = i == 1 ? width_of(dc, g_f.icon_small, kEye) + S(7) : 0, w = iw + width_of(dc, g_f.bold, tabs[i]);
    const COLORREF c = g_rooms_tab == i ? RGB(255, 255, 255) : C_DIM;
    if (iw) text(dc, kEye, rc(x, ty + S(1), iw, S(26)), g_f.icon_small, c);
    text(dc, tabs[i], rc(x + iw, ty, w - iw + 1, S(26)), g_f.bold, c);
    if (g_rooms_tab == i) fill(dc, rc(x, ty + S(27), w, S(2)), launcher::theme::accent);
    hit(RECT{x - S(4), ty, x + w + S(4), ty + S(30)}, i == 0 ? A_TAB_ROOMS : A_TAB_LIVE); x += w + S(20);
  }
  int y = ty + S(40);
  if (g_rooms_tab == 0) {
    // Standard \u00B7 [Room code  Join] \u00B7 [Public][Private], then Create room
    x = x0;
    text(dc, L"Friends", rc(x, y, S(56), S(30)), g_f.body, C_DIM); x += S(64);
    const int segW = S(178), codeW = std::max(S(150), x1 - segW - S(10) - x);
    RECT box = rc(x, y, codeW, S(30)); frame(dc, box, C_FIELD, C_FIELD_BORDER, 7);
    RECT join = rc(box.right - S(4) - S(44), y + S(4), S(44), S(22)); button(dc, join, L"Join", false, A_CODE_JOIN);
    place_code(RECT{box.left + S(9), y + S(7), join.left - S(6), y + S(25)});
    RECT pub = rc(x1 - segW, y, (segW - S(6)) / 2, S(30)), pri = rc(pub.right + S(6), y, (segW - S(6)) / 2, S(30));
    button(dc, pub, L"Public", g_public, A_PUBLIC); button(dc, pri, L"Private", !g_public, A_PRIVATE, 0, kLock);
    y += S(38);
    // Your room in the game, on top (owner 12-01: the same lobby, the same info, in the launcher and the game), as a
    // room row in the list's own columns (owner 12-03: it looked "so much worse and not native like the public room").
    const GameLobby lobby = game_lobby();
    // owner 12-04: "3 characters": the room's short code (lobby_code.h), which the Join box and the game take too
    const std::wstring own_code = lobby.active ? wide(!lobby.short_code.empty() ? lobby.short_code : lobby_code::short_code(lobby.code)) : std::wstring();   // the same one Share copies
    if (lobby.active) {
      const int h = S(48), cy = y + h / 2;
      const int bx = x1 - S(60), sx = bx - S(8) - S(6) - S(66), mx = sx - S(8) - S(56), nx = x0 + S(56) + S(8);
      fill(dc, rc(x0 - S(4), y + S(2), x1 - x0 + S(8), h - S(4)), C_FIELD);
      int ix = x0;
      for (const auto& m : lobby.members) {
        if (ix > x0 + S(42)) break;
        const std::wstring letter = m.name.empty() ? L"?" : std::wstring(1, (wchar_t)std::toupper((unsigned char)m.name[0]));
        chip(dc, rc(ix, cy - S(8), S(14), S(16)), letter, C_CHIP, C_CHIP_TEXT, g_f.tiny);
        ix += S(15);
      }
      text(dc, lobby.name.empty() ? std::wstring(L"Your room") : wide(lobby.name), RECT{nx, cy - S(17), mx - S(8), cy}, g_f.bold, C_TEXT);
      std::vector<Run> sub;
      if (!lobby.host.empty()) sub.push_back({wide(lobby.host), g_f.sm, C_DIM});
      if (!own_code.empty()) { sub.push_back({lobby.host.empty() ? L"Code " : L" \u00B7 Code ", g_f.sm, C_DIM}); sub.push_back({own_code, g_f.sm, C_TEXT}); }
      if (!lobby.inviting.empty()) sub.push_back({L" \u00B7 Inviting " + wide(lobby.inviting), g_f.sm, C_DIM});
      runs(dc, sub, nx, cy + S(1), S(16), mx - S(8));
      const wchar_t* mode = lobby.native_mode == "squad" || lobby.mode == "squad" ? L"Squad Strike" : lobby.mode == "teams" ? L"Teams" : L"Friends";
      const int mw = chip_w(dc, mode, g_f.tiny); chip(dc, rc(mx + (S(56) - mw) / 2, cy - S(17), mw, S(17)), mode, C_CHIP, C_CHIP_TEXT, g_f.tiny);
      std::wstring short_rules;   // the column fits a word or two, as the public rows' "Standard"
      if (const auto rules = nlohmann::json::parse(lobby.rules, nullptr, false); rules.is_object())
        short_rules = rules.value("mode", std::string()) == "time" ? std::to_wstring(rules.value("minutes", 0)) + L" min"
                    : rules.count("stocks") ? std::to_wstring(rules.value("stocks", 0)) + L" stocks" : std::wstring();
      text(dc, short_rules, rc(mx - S(4), cy + S(2), S(64), S(15)), g_f.sm, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      text(dc, lobby.in_match ? L"In game" : L"Your room", rc(sx, cy - S(17), S(66), S(16)), g_f.body, lobby.in_match ? C_AMBER : C_OK);
      if (lobby.capacity > 0)
        text(dc, std::to_wstring(lobby.members.size()) + L"/" + std::to_wstring(lobby.capacity) + L" players", rc(sx, cy + S(1), S(70), S(15)), g_f.sm, C_DIM);
      if (!own_code.empty()) button(dc, rc(bx, cy - S(13), S(60), S(26)), L"Share", true, A_GAME_ROOM_COPY);
      y += h;
      fill(dc, rc(x0, y - S(1), x1 - x0, 1), C_SEP);
      y += S(6);
    }
    button(dc, rc(x0, y, S(108), S(30)), L"Create room", true, A_CREATE);
    const wchar_t* tools[] = {L"Rulesets",L"Friends",L"History",L"Alerts",L"Ranks"};
    for(int i=0;i<5;i++) {
      const int left=x0+S(116+i*78);
      if(left+S(74)<=x1) button(dc,rc(left,y,S(74),S(30)),tools[i],false,A_HUB,6+i);
    }
    y += S(40);
    if (!d.known) {
      text(dc, status_line(L"public rooms"), rc(x0, y + S(20), x1 - x0, S(60)), g_f.body, C_DIM, DT_CENTER | DT_WORDBREAK);
      return;
    }
    if (d.rooms.empty()) { text(dc, L"No public rooms right now. Create one!", rc(x0, y + S(20), x1 - x0, S(40)), g_f.body, C_DIM, DT_CENTER | DT_WORDBREAK); return; }
    Scroll& sc = g_list_scroll; sc.area = RECT{p.left, y, p.right, p.bottom}; sc.total = (int)d.rooms.size();
    sc.skip = std::clamp(sc.skip, 0, std::max(0, sc.total - 1)); sc.fit = 0;
    const int list_top = y;
    for (int i = sc.skip; i < (int)d.rooms.size(); ++i) {
      const Room& r = d.rooms[i]; const int h = S(48);
      if (y + h > p.bottom - S(8)) break;
      ++sc.fit;
      if (!own_code.empty() && r.code == wide(lobby.code)) continue;   // your room is the row above
      if (i > sc.skip) fill(dc, rc(x0, y, x1 - x0, 1), C_SEP);
      const int cy = y + h / 2;
      // columns: characters 56 | name 1fr | mode 56 | status 66 | button 60
      const int bx = x1 - S(60), sx = bx - S(8) - S(6) - S(66), mx = sx - S(8) - S(56), nx = x0 + S(56) + S(8);
      int ix = x0; for (int c : r.members) { stock(dc, c, ix, cy - S(7), 14); ix += S(14); }
      text(dc, r.name, RECT{nx, cy - S(17), mx - S(8), cy}, g_f.bold, C_TEXT);
      std::vector<Run> sub;
      if (!r.host.empty()) sub.push_back({r.host, g_f.sm, C_DIM});
      {   // Shown as its 3-character short code (owner 12-04); joining still uses the full code underneath.
        std::string full; for (wchar_t w : r.code) full += w < 128 ? (char)w : '?';
        const std::string narrow = lobby_code::short_code(full);
        if (!narrow.empty()) { sub.push_back({r.host.empty() ? L"Code " : L" \u00B7 Code ", g_f.sm, C_DIM}); sub.push_back({std::wstring(narrow.begin(), narrow.end()), g_f.sm, C_TEXT}); }
      }
      if (r.build) { sub.push_back({L" \u00B7 ", g_f.sm, C_DIM}); sub.push_back({kBuildName[r.build], g_f.sm, kBuildColor[r.build]}); }
      runs(dc, sub, nx, cy + S(1), S(16), mx - S(8));
      const wchar_t* mode = !r.supported ? L"Unsupported" : r.native_mode == L"squad" ? L"Squad Strike" :
                            r.mode == 0 ? (r.size > 2 ? L"Friends" : L"Singles") :
                            r.mode == 1 ? L"Teams" : L"FFA";
      const int mw = chip_w(dc, mode, g_f.tiny); chip(dc, rc(mx + (S(56) - mw) / 2, cy - S(17), mw, S(17)), mode, C_CHIP, C_CHIP_TEXT, g_f.tiny);
      text(dc, r.rules, rc(mx - S(4), cy + S(2), S(64), S(15)), g_f.sm, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      text(dc, r.supported ? L"Open seat" : L"Unsupported", rc(sx, cy - S(17), S(66), S(16)), g_f.body, r.supported ? C_OK : C_AMBER);
      text(dc, r.in_game ? std::to_wstring(r.viewers) + L" watching" : std::to_wstring(r.players) + L"/" + std::to_wstring(r.size) + L" players", rc(sx, cy + S(1), S(70), S(15)), g_f.sm, C_DIM);
      RECT b = rc(bx, cy - S(13), S(60), S(26));
      if (!r.supported) { frame(dc, b, C_BTN, C_BTN_BORDER, 7); text(dc, L"Unsupported", b, g_f.btn, C_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
      else if (r.in_game) button(dc, b, L"Watch", false, A_ROOM, i, nullptr, true);
      else if (r.players >= r.size) { frame(dc, b, C_BTN, C_BTN_BORDER, 7); text(dc, L"Full", b, g_f.btn, C_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
      else button(dc, b, L"Join", true, A_ROOM, i);
      y += h;
    }
    scrollbar(dc, sc, p.right - S(7), list_top + S(2), p.bottom - list_top - S(12));
  } else {
    if (g_code) ShowWindow(g_code, SW_HIDE);
    const wchar_t* filters[5] = {L"All", L"Ranked", L"Unranked", L"2v2", L"Tournament sets"};
    x = x0;
    for (int i = 0; i < 5; ++i) {
      const int w = chip_w(dc, filters[i], g_f.tiny); RECT r = rc(x, y, w, S(20));
      chip(dc, r, filters[i], g_filter == i ? RGB(0x3B, 0x2A, 0x66) : C_CHIP, g_filter == i ? RGB(255, 255, 255) : C_CHIP_TEXT, g_f.tiny);
      hit(r, A_FILTER, i); x += w + S(6);
    }
    text(dc, L"Most watched first", rc(x1 - S(120), y, S(120), S(20)), g_f.sm, C_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    y += S(30);
    if (!d.known || d.live.empty()) {
      text(dc, d.known ? L"No friends' matches are available to watch right now." : status_line(L"matches being played"), rc(x0, y + S(20), x1 - x0, S(60)), g_f.body, C_DIM, DT_CENTER | DT_WORDBREAK);
      return;
    }
    const int want[5] = {-1, 0, 1, 2, 3};
    std::vector<int> order;
    for (int i = 0; i < (int)d.live.size(); ++i) if (want[g_filter] < 0 || d.live[i].kind == want[g_filter]) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return d.live[a].viewers > d.live[b].viewers; });
    Scroll& sc = g_list_scroll; sc.area = RECT{p.left, y, p.right, p.bottom}; sc.total = (int)order.size();
    sc.skip = std::clamp(sc.skip, 0, std::max(0, sc.total - 1)); sc.fit = 0;
    const int list_top = y;
    bool first = true;
    for (int k = sc.skip; k < (int)order.size(); ++k) {
      const int i = order[k];
      const Live& m = d.live[i]; const int h = S(56);
      if (y + h > p.bottom - S(8)) break;
      ++sc.fit;
      if (!first) fill(dc, rc(x0, y, x1 - x0, 1), C_SEP); first = false;
      const int bx = x1 - S(76), vx = bx - S(10) - S(36);
      const wchar_t* kinds[4] = {L"Ranked", L"Unranked", L"2v2", L"Tournament"};
      const int kw = chip_w(dc, kinds[m.kind], g_f.tiny), kx = vx - S(10) - kw;
      int lx = x0; const int ly = y + S(9);
      auto side = [&](const std::vector<Side>& s) { for (const auto& q : s) { stock(dc, q.main, lx, ly, 18, q.name); lx += S(22); const int nw = width_of(dc, g_f.bold, q.name); text(dc, q.name, RECT{lx, ly, std::min(kx - S(8), lx + nw + 1), ly + S(18)}, g_f.bold, C_TEXT); lx += nw + S(8); } };
      side(m.a); text(dc, L"vs", rc(lx, ly, S(16), S(18)), g_f.sm, C_DIM); lx += S(20); side(m.b);
      int dx = x0; const int dy = y + S(33);
      if (m.build) { const int bw = chip_w(dc, kBuildName[m.build], g_f.tiny); chip(dc, rc(dx, dy, bw, S(16)), kBuildName[m.build], RGB(0x3A, 0x26, 0x2A), kBuildColor[m.build], g_f.tiny); dx += bw + S(6); }
      text(dc, m.what + L" \u00B7 " + m.game, RECT{dx, dy, kx - S(8), dy + S(16)}, g_f.sm, C_DIM);
      const COLORREF kbg = m.kind == 3 ? RGB(0x3A, 0x2D, 0x10) : m.kind == 0 ? RGB(0x2B, 0x23, 0x50) : C_CHIP;
      const COLORREF kfg = m.kind == 3 ? RGB(0xF0, 0xC2, 0x4A) : m.kind == 0 ? C_WATCH : C_CHIP_TEXT;
      chip(dc, rc(kx, y + (h - S(18)) / 2, kw, S(18)), kinds[m.kind], kbg, kfg, g_f.tiny);
      text(dc, kEye, rc(vx, y, S(16), h), g_f.icon_small, C_DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      text(dc, std::to_wstring(m.viewers), rc(vx + S(18), y, S(22), h), g_f.sm, C_DIM);
      button(dc, rc(bx, y + (h - S(26)) / 2, S(76), S(26)), L"Watch", false, A_LIVE_ROW, i, kEye, true);
      y += h;
    }
    scrollbar(dc, sc, p.right - S(7), list_top + S(2), p.bottom - list_top - S(12));
  }
}

void trace(const char* fmt, int a, int b, int c) {   // test runs only: what the page did, next to the launcher
  if (!std::getenv("MELEE_LAUNCHER_TEST")) return;
  if (FILE* f = std::fopen("yglobby-trace.log", "a")) { std::fprintf(f, fmt, a, b, c); std::fputc(10, f); std::fclose(f); }
}
void paint(HDC target) {
  RECT client{}; GetClientRect(g_window, &client); const int W = client.right, H = client.bottom;
  { const int real = GetDpiForWindow(g_window);
    const double f = std::min({1.0, W / (790.0 * real / 96), H / (600.0 * real / 96)});
    g_fit_dpi = std::max(48, (int)std::floor(real * f)); }
  trace("paint %d x %d visible %d", W, H, IsWindowVisible(g_window));
  HDC dc = CreateCompatibleDC(target); HBITMAP bm = CreateCompatibleBitmap(target, W, H); HGDIOBJ old = SelectObject(dc, bm);
  fonts(); g_hits.clear();
  TRIVERTEX v[2] = {{0, 0, (COLOR16)(GetRValue(C_BG_TOP) << 8), (COLOR16)(GetGValue(C_BG_TOP) << 8), (COLOR16)(GetBValue(C_BG_TOP) << 8), 0},
                    {W, H, (COLOR16)(GetRValue(C_BG_BOT) << 8), (COLOR16)(GetGValue(C_BG_BOT) << 8), (COLOR16)(GetBValue(C_BG_BOT) << 8), 0}};
  GRADIENT_RECT g{0, 1}; GradientFill(dc, v, 2, &g, 1, GRADIENT_FILL_RECT_V);
  const Data d = data();
  header(dc, d, W);
  const int top = S(68), bottom = H - S(18), leftW = S(276), gap = S(14);
  const int sidebar = W - S(22) - leftW;
  online_list(dc, d, RECT{sidebar, top, W-S(22), bottom});
  const int rx0 = S(22), rx1 = sidebar - gap;
  int y = top;
  if (d.known && !d.live.empty()) { live_bar(dc, d, RECT{rx0, y, rx1, y + S(50)}); y += S(50) + gap; }
  queues(dc, d, RECT{rx0, y, rx1, y + (d.known ? S(72) : S(56))}); y += (d.known ? S(72) : S(56)) + gap;
  rooms_panel(dc, d, RECT{rx0, y, rx1, bottom});
  if (!g_toast.empty() && GetTickCount64() < g_toast_until) {
    const int tw = width_of(dc, g_f.body, g_toast) + S(28); RECT t = rc((W - tw) / 2, H - S(56), tw, S(32));
    frame(dc, t, RGB(0x26, 0x30, 0x4A), C_BTN_BORDER, 8); text(dc, g_toast, t, g_f.body, C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  BitBlt(target, 0, 0, W, H, dc, 0, 0, SRCCOPY);
  SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc);
}

void open_yougame(const std::wstring& path) {   // production unless the launcher is set to staging
  if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT")) {   // scripted test runs: logged, not opened
    if (FILE* f = std::fopen("launcher-actions.log", "ab")) { std::fprintf(f, "open %ls\n", path.c_str()); std::fclose(f); }
    return;
  }
  std::wstring site = wide(launcher::yougame::site_url()); if (site.empty()) site = L"https://yougame.co";
  ShellExecuteW(nullptr, L"open", (site + path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
void toast(const std::wstring& s) {
  g_toast = s; g_toast_until = GetTickCount64() + 4000; SetTimer(g_window, 1, 4100, nullptr); InvalidateRect(g_window, nullptr, FALSE);
}
void act(int a, int arg) {
  const Data d = data();
  switch (a) {
    case A_TAB_ONLINE: g_list_tab = 0; g_players_scroll.skip = 0; break;
    case A_TAB_FRIENDS: g_list_tab = 1; g_players_scroll.skip = 0; break;
    case A_ELO: g_elo = !g_elo; if (g_cb.changed) g_cb.changed(); break;
    case A_TAB_ROOMS: g_rooms_tab = 0; g_list_scroll.skip = 0; break;
    case A_TAB_LIVE: g_rooms_tab = 1; g_list_scroll.skip = 0; break;
    case A_FILTER: g_filter = arg; g_list_scroll.skip = 0; break;
    case A_PUBLIC: g_public = true; break;
    case A_PRIVATE: g_public = false; break;
    case A_PLAY: if (repeat_press()) return; if (g_cb.play) g_cb.play(arg); return;
    case A_ROOM_START: launcher::room::start(); return;
    case A_ROOM_INVITE: launcher::room::invite(); return;
    case A_ROOM_LEAVE: launcher::room::leave(); return;
    case A_ROOM_COPY: {
      const auto room = launcher::room::current();
      const std::wstring value = wide(room.code);
      if (OpenClipboard(g_window)) {
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (value.size()+1)*sizeof(wchar_t));
        if (memory) { void* data = GlobalLock(memory); memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));
          GlobalUnlock(memory); EmptyClipboard(); if (!SetClipboardData(CF_UNICODETEXT,memory)) GlobalFree(memory); }
        CloseClipboard();
      }
      return;
    }
    case A_GAME_ROOM_COPY: {   // your game room's code, for a friend to type in Join
      const GameLobby lobby = game_lobby();
      const std::wstring value = wide(lobby.short_code.empty() ? lobby.code : lobby.short_code);
      if (value.empty()) { toast(L"Your room has no code yet."); return; }
      bool copied = false;
      if (OpenClipboard(g_window)) {
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (value.size()+1)*sizeof(wchar_t));
        if (memory) { void* data = GlobalLock(memory); memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));
          GlobalUnlock(memory); EmptyClipboard(); copied = SetClipboardData(CF_UNICODETEXT,memory) != nullptr; if (!copied) GlobalFree(memory); }
        CloseClipboard();
      }
      toast(copied ? L"Room code copied. Your friend types it in Join." : L"Could not copy the room code.");
      return;
    }
    case A_HUB: PostMessageW(g_owner, WM_APP + 184, arg, 0); return;
    case A_CREATE:
      if (repeat_press()) return;
      create_room(g_public); return;
    case A_CODE_JOIN: case A_ROOM: {
      std::wstring code;
      int seats = 0;
      if (a == A_ROOM && arg >= 0 && arg < (int)d.rooms.size()) {
        const Room& selected = d.rooms[arg];
        if (!selected.supported) { toast(L"This Friends room uses a seat layout this build cannot join yet."); return; }
        code = selected.code;
        seats = ::yougame::friends_room_contract::launcher_join_seats(narrow_ascii(selected.native_mode), selected.size);
      }
      if (a == A_CODE_JOIN && g_code) { wchar_t b[80] = {}; GetWindowTextW(g_code, b, 79); code = b; }
      if (code.empty()) { toast(L"Type a Friends room code or the username of someone in that room."); return; }
      join(code, seats); return;
    }
    case A_LIVE_WATCH: case A_LIVE_ROW: {
      if (repeat_press()) return;
      const int i = a == A_LIVE_WATCH ? 0 : arg;
      if (i >= 0 && i < (int)d.live.size()) toast(watch(d.live[i].code));
      return;
    }
    case A_PLAYER_WATCH:
      if (arg >= 0 && arg < (int)d.players.size() && !repeat_press())
        toast(watch(d.players[arg].watch_room));
      InvalidateRect(g_window, nullptr, FALSE); return;
    case A_MY_MAIN: { POINT p{}; GetCursorPos(&p); pick_main(g_window, p); InvalidateRect(g_window, nullptr, FALSE); return; }
    case A_SIGN_IN: if (code_sign_in(nullptr) == CodeSignIn::kWaiting) open_code_link(); else start_code_sign_in(); break;
  }
  InvalidateRect(g_window, nullptr, FALSE);
}

LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_MOUSEWHEEL: {   // three rows a notch, never past the last row
      POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)}; ScreenToClient(w, &pt);
      for (Scroll* sc : {&g_players_scroll, &g_list_scroll}) if (PtInRect(&sc->area, pt)) {
        static int acc = 0; acc += GET_WHEEL_DELTA_WPARAM(wp);
        const int rows = acc * 3 / WHEEL_DELTA; acc -= rows * WHEEL_DELTA / 3;
        const int before = sc->skip; sc->skip = std::clamp(sc->skip - rows, 0, std::max(0, sc->total - sc->fit));
        if (sc->skip != before) InvalidateRect(w, nullptr, FALSE);
        break;
      }
      return 0;
    }
    case WM_DROPFILES: return SendMessageW(GetParent(w), WM_DROPFILES, wp, lp);   // the launcher's own handler
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps); paint(dc); EndPaint(w, &ps); return 0; }
    case WM_PRINT: case WM_PRINTCLIENT: paint((HDC)wp); if (m == WM_PRINT && g_code && IsWindowVisible(g_code)) {
        RECT r{}; GetWindowRect(g_code, &r); MapWindowPoints(nullptr, w, (POINT*)&r, 2); const int s = SaveDC((HDC)wp);
        POINT o{}; GetViewportOrgEx((HDC)wp, &o); SetViewportOrgEx((HDC)wp, o.x + r.left, o.y + r.top, nullptr);
        SendMessageW(g_code, WM_PRINT, wp, PRF_CLIENT | PRF_ERASEBKGND); RestoreDC((HDC)wp, s); }
      return 0;
    case WM_TIMER: KillTimer(w, wp); InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_APP + 1: InvalidateRect(w, nullptr, FALSE); return 0;   // the worker learned something
    case WM_MOUSEMOVE: {
      // Scripted hidden test runs: only the script's moves (marked 0x4000) count; the hidden desktop's own pointer
      // sends moves of its own that would clear the hover the script set.
      if (static const bool script_run = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT"); script_run && !(wp & 0x4000)) return 0;
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)}; int hot = -1;
      for (int i = 0; i < (int)g_hits.size(); ++i) if (PtInRect(&g_hits[i].r, p)) hot = i;
      if (hot != g_hot) { g_hot = hot; g_hot_act = hot >= 0 ? g_hits[hot].act : -1; g_hot_arg = hot >= 0 ? g_hits[hot].arg : 0; InvalidateRect(w, nullptr, FALSE); }
      // Scripted hidden test runs have no real pointer over the window (leave would come at once): hover stays.
      static const bool scripted = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT");
      if (!g_tracking && !scripted) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0}; TrackMouseEvent(&t); g_tracking = true; }
      return 0;
    }
    case WM_MOUSELEAVE: g_tracking = false; if (g_hot >= 0) { g_hot = -1; g_hot_act = -1; InvalidateRect(w, nullptr, FALSE); } return 0;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        const HCURSOR h = launcher::melee_look::hand_now(g_hot >= 0, HIWORD(lp));
        if (launcher::pad::hand_shown()) { SetCursor(nullptr); return TRUE; }   // one hand: the controller's
        if (h) { SetCursor(h); return TRUE; }
      }
      if (LOWORD(lp) == HTCLIENT && g_hot >= 0) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; } break;
    case WM_LBUTTONDOWN: {
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
      for (int i = (int)g_hits.size() - 1; i >= 0; --i) if (PtInRect(&g_hits[i].r, p)) { act(g_hits[i].act, g_hits[i].arg); break; }
      return 0;
    }
    case WM_CTLCOLOREDIT: { HDC dc = (HDC)wp; SetTextColor(dc, C_TEXT); SetBkColor(dc, C_FIELD); static HBRUSH b = CreateSolidBrush(C_FIELD); return (LRESULT)b; }
    case WM_SIZE: InvalidateRect(w, nullptr, FALSE); return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}

std::vector<launcher::identity_resolver::Person> known_players() {
  Data snapshot;
  { std::lock_guard<std::mutex> lock(g_live_mx); snapshot = g_live_state.data; }
  std::map<std::string, std::string> codes, rooms;
  std::map<std::string, int> sizes;
  std::string me;
  {
    std::lock_guard<std::mutex> lock(g_mains_mx);
    codes = g_name_codes;
    rooms = g_member_lobby;
    sizes = g_member_lobby_size;
    me = g_my_username;
  }
  auto narrow = [](const std::wstring& value) {
    std::string out;
    for (wchar_t c : value) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
  };
  std::vector<launcher::identity_resolver::Person> people;
  std::set<std::string> seen;
  auto add = [&](const std::string& username, const std::string& display) {
    const std::string key = lobby_code::fold(username);
    const auto code = codes.find(key);
    if (key.empty() || code == codes.end() || code->second.empty() || !seen.insert(key).second) return;
    launcher::identity_resolver::Person person;
    person.username = username;
    person.display_name = display.empty() ? username : display;
    person.connect_code = code->second;
    if (const auto room = rooms.find(key); room != rooms.end()) person.room_code = room->second;
    if (const auto size = sizes.find(key); size != sizes.end()) person.room_size = size->second;
    people.push_back(std::move(person));
  };
  for (const Player& player : snapshot.players) add(narrow(player.code), narrow(player.name));
  if (!me.empty() && snapshot.me_known) add(me, narrow(snapshot.me.name));
  for (const auto& [username, code] : codes) { (void)code; add(username, username); }
  return people;
}

int choose_player(const std::vector<launcher::identity_resolver::Person>& people) {
  if (people.size() < 2 || people.size() > 64) return -1;
  std::vector<std::wstring> labels;
  labels.reserve(people.size());
  for (const auto& person : people)
    labels.push_back(wide(person.display_name.empty() ? person.username : person.display_name) +
                     L"  (@" + wide(person.username) + L")");
  std::vector<TASKDIALOG_BUTTON> buttons;
  buttons.reserve(people.size());
  for (size_t i = 0; i < labels.size(); ++i)
    buttons.push_back({1000 + static_cast<int>(i), labels[i].c_str()});
  TASKDIALOGCONFIG config{};
  config.cbSize = sizeof config;
  config.hwndParent = g_owner ? g_owner : g_window;
  config.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
  config.pszWindowTitle = L"Join a Friends room";
  config.pszMainIcon = TD_INFORMATION_ICON;
  config.pszMainInstruction = L"Several players match that name.";
  config.pszContent = L"Choose the YouGame account whose current public Friends room you want to join.";
  config.cButtons = static_cast<UINT>(buttons.size());
  config.pButtons = buttons.data();
  config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
  config.nDefaultButton = IDCANCEL;
  int button = IDCANCEL;
  if (FAILED(TaskDialogIndirect(&config, &button, nullptr, nullptr))) return -1;
  return button >= 1000 && static_cast<size_t>(button - 1000) < people.size() ? button - 1000 : -1;
}

}  // namespace

// What a player typed where a code goes (owner 12-01): a player code as it is; else a lobby's short code or its
// creator's name on the board; else a name or a short code from the names the launchers share (code:<user>).
// "" when nothing matches. Called from the bridge's thread (muResolve).
std::string resolve_name(const std::string& input, bool* lobby) {
  const std::string typed = lobby_code::typed_text(input);
  if (lobby) *lobby = false;
  const std::string f = lobby_code::fold(typed);
  if (f.empty()) return {};
  auto narrow = [](const std::wstring& w) { std::string o; for (wchar_t c : w) o += c < 128 ? (char)c : '?'; return o; };
  {
    std::lock_guard<std::mutex> lock(g_board_mx);
    for (const Room& r : g_board) {
      const std::string code = narrow(r.code);
      if (code.empty()) continue;
      if ((f.size() == 3 && lobby_code::short_code(code) == f) || lobby_code::fold(narrow(r.host)) == f) { if (lobby) *lobby = true; return code; }
    }
  }
  {
    const std::wstring requested = wide(typed), direct = room_code(requested);
    const Data snapshot = current();
    for (const Room& room : snapshot.rooms) if (!direct.empty() && room.code == direct) return narrow(direct);
    const Room* named = nullptr;
    for (const Room& room : snapshot.rooms) {
      if (room.code.empty()) continue;
      const bool has_name = _wcsicmp(room.name.c_str(), requested.c_str()) == 0 || _wcsicmp(room.host.c_str(), requested.c_str()) == 0;
      const bool has_room_alias = f.size() == 3 && lobby_code::short_code(narrow(room.code)) == f;
      if (!has_name && !has_room_alias) continue;
      if (named && named->code != room.code) { named = nullptr; break; }
      named = &room;
    }
    if (named) { if (lobby) *lobby = true; return narrow(named->code); }
  }
  const auto people = launcher::identity_resolver::matches(typed, known_players());
  if (people.size() == 1) {
    if (!people.front().room_code.empty()) {
      if (lobby) *lobby = true;
      return people.front().room_code;
    }
    return people.front().connect_code;
  }
  if (people.size() > 1) return {};
  std::lock_guard<std::mutex> lock(g_mains_mx);
  // Anyone in a lobby (owner 12-01): their name goes to that lobby, not to them.
  if (auto it = g_member_lobby.find(f); it != g_member_lobby.end()) { if (lobby) *lobby = true; return it->second; }
  if (auto it = g_name_codes.find(f); it != g_name_codes.end()) return it->second;
  if (f.size() == 3) {
    std::string invite_target;
    bool targets_room = false;
    for (const auto& [name, code] : g_name_codes) if (lobby_code::short_code(code) == f) {
      const auto active = g_member_lobby.find(name);
      const bool in_room = active != g_member_lobby.end();
      const std::string& target = in_room ? active->second : code;
      if (!invite_target.empty() && invite_target != target) return {};
      invite_target = target;
      targets_room = in_room;
    }
    if (!invite_target.empty()) { if (lobby) *lobby = targets_room; return invite_target; }
  }
  return lobby_code::is_connect_code(typed) ? typed : std::string();
}
std::string resolve_online_name(const std::string& typed, bool* lobby) {
  if (const auto code = resolve_name(typed, lobby); !code.empty()) return code;
  g_mains_dirty = true;
  maybe_visit_mains(launcher::yougame::env().id == "staging", g_cb.version);
  const auto until = GetTickCount64() + 10000;
  while (g_mains_busy && GetTickCount64() < until) {
    Sleep(50);
    if (const auto code = resolve_name(typed, lobby); !code.empty()) return code;
  }
  if (const std::string code = resolve_name(typed, lobby); !code.empty()) return code;
  const auto people = launcher::identity_resolver::matches(typed, known_players());
  if (people.size() > 1) {
    const int selected = choose_player(people);
    if (selected >= 0) return resolve_name(people[(size_t)selected].username, lobby);
  }
  return {};
}
std::string code_access_token(bool force) { return code_access_token_impl(force); }

void init(HWND owner, const Callbacks& callbacks) {
  g_owner = owner; g_cb = callbacks;
  if (!g_worker.joinable()) { g_worker = std::thread(work, callbacks.version); g_worker.detach(); }
  if (const char* t = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_LOBBY_STATE") : nullptr) {
    const std::string st = t;
    if (st.find("elo") != std::string::npos) g_elo = true;
    if (st.find("live") != std::string::npos) g_rooms_tab = 1;
    if (st.find("friends") != std::string::npos) g_list_tab = 1;
    if (st.find("private") != std::string::npos) g_public = false;
  }
  WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"MeleeUnlockedYouGameLobby";
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassW(&wc);
}
void open() {
  if (!g_owner) return;
  RECT client{}; GetClientRect(g_owner, &client);
  const int rail = MulDiv(190, GetDpiForWindow(g_owner), 96);
  if (!g_window) {
    g_window = CreateWindowExW(WS_EX_ACCEPTFILES, L"MeleeUnlockedYouGameLobby", L"", WS_CHILD | WS_CLIPCHILDREN, rail, 0, client.right - rail, client.bottom,
                               g_owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    g_code = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    fonts(); SendMessageW(g_code, WM_SETFONT, (WPARAM)g_f.body, FALSE);
    SendMessageW(g_code, EM_SETCUEBANNER, TRUE, (LPARAM)L"Friends room code or username");
    SendMessageW(g_code, EM_LIMITTEXT, 64, 0);
    SetWindowSubclass(g_code, [](HWND e, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
      // the launcher's dialog loop keeps Enter for itself unless the box asks for it
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_RETURN) return DLGC_WANTALLKEYS;
      if (m == WM_KEYDOWN && wp == VK_RETURN) { act(A_CODE_JOIN, 0); return 0; }
      if (m == WM_CHAR && (wp == L'\r' || wp == L'\n')) return 0;   // no beep
      return DefSubclassProc(e, m, wp, lp);
    }, 1, 0);
  }
  MoveWindow(g_window, rail, 0, client.right - rail, client.bottom, FALSE);
  trace("open client %d x %d rail %d", client.right, client.bottom, rail);
  ShowWindow(g_window, SW_SHOW); InvalidateRect(g_window, nullptr, FALSE);
  g_window_for_worker.store(g_window); g_reopened.store(true);
  { std::lock_guard<std::mutex> lock(g_live_mx); g_live_state.rank_known = false; }   // your rank: once per opening
}
void hide() { if (g_window) ShowWindow(g_window, SW_HIDE); }
void fit() {   // the launcher window changed size: the page fills the column beside the rail again
  if (!g_window || !IsWindowVisible(g_window)) return;
  RECT client{}; GetClientRect(g_owner, &client); const int rail = MulDiv(190, GetDpiForWindow(g_owner), 96);
  MoveWindow(g_window, rail, 0, client.right - rail, client.bottom, FALSE); InvalidateRect(g_window, nullptr, FALSE);
}
bool shown() { return g_window && IsWindowVisible(g_window); }
Data current() { return data(); }
void draw_badge(HDC dc, int rating, int x, int y, int px) { g_exact_px = true; badge(dc, tier_of(rating), x, y, px); g_exact_px = false; }   // px: real pixels
bool draw_avatar(HDC dc, const std::string& url, int x, int y, int px) {
  if (url.empty()) return false;
  std::shared_ptr<Gdiplus::Bitmap> pic; { std::lock_guard<std::mutex> lock(g_pic_mx); auto it = g_pics.find(url); if (it != g_pics.end()) pic = it->second; }
  if (!pic) return false;
  Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  return g.DrawImage(pic.get(), Gdiplus::Rect(x, y, px, px), 0, 0, 64, 64, Gdiplus::UnitPixel) == Gdiplus::Ok;
}
void draw_stock(HDC dc, int main, int x, int y, int px, const std::wstring& name) {
  if (main < 0 && !name.empty()) {   // the name's letter on its own colour, as stock() draws it (px is pixels here)
    static const COLORREF kHues[8] = {RGB(0xE0, 0x5A, 0x4E), RGB(0xE8, 0x9B, 0x3A), RGB(0xC9, 0xB0, 0x2E), RGB(0x4F, 0xB5, 0x6A),
                                      RGB(0x36, 0xA9, 0xB8), RGB(0x4C, 0x7F, 0xE0), RGB(0x8E, 0x63, 0xD9), RGB(0xD0, 0x5C, 0xA8)};
    unsigned h = 2166136261u;
    for (wchar_t c : name) h = (h ^ (unsigned)towlower(c)) * 16777619u;
    HBRUSH b = CreateSolidBrush(kHues[h % 8]); HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, x, y, x + px, y + px); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b);
    wchar_t first = 0;
    for (wchar_t c : name) if (iswalnum(c)) { first = towupper(c); break; }
    if (first) {
      HFONT f = CreateFontW(-std::max(9, px * 11 / 20), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
      HGDIOBJ of = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
      RECT r{x, y, x + px, y + px}; const wchar_t one[2] = {first, 0};
      DrawTextW(dc, one, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); SelectObject(dc, of); DeleteObject(f);
    }
    return;
  }
  if (main < 0) { HBRUSH b = CreateSolidBrush(RGB(0x2B, 0x36, 0x52)); HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN)); Ellipse(dc, x, y, x + px, y + px); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); return; }
  if (HICON i = stock_icon(main, px)) DrawIconEx(dc, x, y, i, px, px, 0, nullptr, DI_NORMAL);
}
int tier_of_rating(int rating) { return tier_of(rating); }
// Owner 11-29: "add dev tag to my name", "only for me, nobody can spoof my username": YouGame's own username for
// the row (unique, from YouGame's server: Player::code), never the display name a player chooses.
namespace {
enum TagStyle { TAG_RAINBOW_TEXT = 5, TAG_RAINBOW_OUTLINE = 6, TAG_SHINE = 7, TAG_RAINBOW_SOFT = 14, TAG_PURPLE_PINK = 15,
                TAG_RAINBOW_CAPSULE = 68, TAG_SPIN_BORDER = 86, TAG_RED = 100, TAG_HEART_PURPLE = 123, TAG_PURPLE_RAINBOW_GEAR = 207,
                TAG_RED_SHINE = 300, TAG_WII = 400 };
// Holders by the SHA-256 of "mu-tag:" + their lowercase YouGame username: the tag cannot be taken by a display
// name, and the public source names nobody.
struct TagHolder { const char* fingerprint; NameTag tag; };
const TagHolder kTags[] = {
  {"641a5b9b9a639d82d558c625c785cdec367c609fd1c0d0f63bae5dd980244c2b", {L"DEV", TAG_PURPLE_RAINBOW_GEAR}},   // his pick
  {"51a0828c01ca3d10770cf08e83c4efdaf718c2b2b193fa974bd4c8e7495a6cff", {L"DEV", TAG_HEART_PURPLE}},   // her pick: heart, purple
  {"4dbd726d7f4e024b9e8e0065a8ee7dfe633878f8ca7e5dc433eea5fb8135728f", {L"GOAT", TAG_RED_SHINE, RGB(0xFF, 0x4A, 0x4F)}},   // owner 12-01: red name, GOAT
  {"14a296a12614c16011ae33bf856b54c33b0234a4b6ebf634ff00a7c9f2058c0a", {L"DEV", TAG_RED}},   // owner 12-01: DEV in YouGame red
};
std::string tag_fingerprint(const std::string& username) {
  const std::string text = "mu-tag:" + username;
  BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_HASH_HANDLE hash = nullptr; std::string out;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return out;
  unsigned char bytes[32];
  if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
    if (BCryptHashData(hash, (PUCHAR)text.data(), (ULONG)text.size(), 0) >= 0 && BCryptFinishHash(hash, bytes, sizeof bytes, 0) >= 0)
      for (auto b : bytes) { out += "0123456789abcdef"[b >> 4]; out += "0123456789abcdef"[b & 15]; }
    BCryptDestroyHash(hash);
  }
  BCryptCloseAlgorithmProvider(alg, 0);
  return out;
}
std::string row_username(const Player& p) {
  std::string u;
  if (p.you) { std::lock_guard<std::mutex> lock(g_mains_mx); u = g_my_username; }
  // Your own row signed in through the YouGame app may have no saved username (owner 11-29: no DEV on his own row):
  // its name then. Only your own row, which only your own launcher shows; everyone else's by username.
  if (u.empty() && p.you) u = narrow_ascii(p.name);
  if (u.empty() && !p.you) u = narrow_ascii(p.code);
  for (auto& c : u) c = (char)std::tolower((unsigned char)c);
  return u;
}
}  // namespace
const NameTag* tag_of(const Player& p) {
  const std::string u = row_username(p);
  if (u.empty()) return nullptr;
  static std::mutex mx; static std::map<std::string, std::string> seen;   // username -> fingerprint (painted often)
  std::string fp;
  { std::lock_guard<std::mutex> lock(mx); auto it = seen.find(u); if (it != seen.end()) fp = it->second; else fp = seen[u] = tag_fingerprint(u); }
  for (const auto& t : kTags) if (fp == t.fingerprint) return &t.tag;
  // Melee for the Wii (owner 12-11: "a badge next to the name like the DEV tag, in the style of the Wii").
  static const NameTag wii{L"Wii", TAG_WII};
  if (p.wii) return &wii;
  return nullptr;
}
// Owner 12-14 ("chat colour by rank colour, mine special with the DEV tag"): a tag holder's own colour, else their rank's.
COLORREF chat_name_colour(const Player& p, COLORREF fallback) {
  if (const NameTag* t = tag_of(p)) {
    if (t->name) return t->name;
    switch (t->style) {
      case TAG_PURPLE_RAINBOW_GEAR: return RGB(0xC9, 0x8B, 0xFF);
      case TAG_HEART_PURPLE: return RGB(0xF0, 0x86, 0xFF);
      case TAG_RED: return RGB(0xFF, 0x63, 0x63);
      default: break;
    }
  }
  const int t = tier_of(p.rating);
  return t >= 0 ? kTierColor[t] : fallback;
}
bool is_dev(const Player& p) { const NameTag* t = tag_of(p); return t && std::wcscmp(t->word, L"DEV") == 0; }

// The tag's looks (owner 11-29 shortlist from the styles page, numbers as on that page). Each holder has one;
// test runs show any with MELEE_LAUNCHER_TEST_TAG_STYLE, to put them side by side.
namespace {
int tag_style(int own) {
  static const int s = [] {
    if (std::getenv("MELEE_LAUNCHER_TEST")) if (const char* t = std::getenv("MELEE_LAUNCHER_TEST_TAG_STYLE")) return std::atoi(t);
    return 0;
  }();
  return s ? s : own;
}
Gdiplus::Color argb(uint32_t rgb, int a = 255) { return Gdiplus::Color((BYTE)a, (BYTE)(rgb >> 16), (BYTE)(rgb >> 8), (BYTE)rgb); }
void tag_path(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
  const float d = std::min({r * 2, w, h});
  if (d <= 0.5f) { p.AddRectangle(Gdiplus::RectF(x, y, w, h)); return; }
  p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
  p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); p.CloseFigure();
}
// A horizontal band of colours repeating every `period` px, slid by `shift` px (the CSS flowing gradients).
std::unique_ptr<Gdiplus::LinearGradientBrush> band(const uint32_t* cols, int n, float x, float period, float shift) {
  auto br = std::make_unique<Gdiplus::LinearGradientBrush>(Gdiplus::PointF(x, 0), Gdiplus::PointF(x + period, 0), argb(cols[0]), argb(cols[n - 1]));
  std::vector<Gdiplus::Color> c(n); std::vector<Gdiplus::REAL> at(n);
  for (int i = 0; i < n; ++i) { c[i] = argb(cols[i]); at[i] = (Gdiplus::REAL)i / (n - 1); }
  br->SetInterpolationColors(c.data(), at.data(), n);
  br->SetWrapMode(Gdiplus::WrapModeTile);
  br->TranslateTransform(-shift, 0, Gdiplus::MatrixOrderAppend);
  return br;
}
const uint32_t kRainbow[] = {0xFF5F6D, 0xFFC371, 0xF9F871, 0x5EE7A0, 0x5BC0FF, 0xA17BFF, 0xFF5FD2, 0xFF5F6D};
uint32_t mixc(uint32_t a, uint32_t b, double t) {
  auto ch = [&](int s) { return (uint32_t)std::lround(((a >> s) & 255) + ((((b >> s) & 255) - (double)((a >> s) & 255)) * t)) << s; };
  return ch(16) | ch(8) | ch(0);
}
}  // namespace
bool tag_animating() { return true; }   // every shortlisted look moves
double tag_lead(const NameTag& t, double h) {
  const int s = tag_style(t.style);
  return s == TAG_HEART_PURPLE || s == TAG_PURPLE_RAINBOW_GEAR ? h * 0.72 : 0;
}
bool tag_beside_badge() {
  static const bool b = [] {
    if (std::getenv("MELEE_LAUNCHER_TEST")) if (const char* t = std::getenv("MELEE_LAUNCHER_TEST_TAG_PLACE")) return std::strcmp(t, "badge") == 0;
    return false;
  }();
  return b;
}
void draw_tag(HDC dc, RECT r, const NameTag& nt, HFONT f, COLORREF bgc) {
  using namespace Gdiplus;
  const wchar_t* tag = nt.word;
  const int style = nt.style == TAG_WII ? TAG_WII : tag_style(nt.style);
  const float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
  const double t = (double)(GetTickCount64() % 3600000ull) / 1000.0;
  const uint32_t bg = (uint32_t)GetRValue(bgc) << 16 | (uint32_t)GetGValue(bgc) << 8 | GetBValue(bgc);
  const uint32_t purple = 0x9363D6;
  const float rad = style == TAG_RAINBOW_CAPSULE ? h / 2 : h * 0.29f, edge = std::max(1.0f, h / 9.5f);
  Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetPixelOffsetMode(PixelOffsetModeHalf);
  g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  GraphicsPath outer; tag_path(outer, x, y, w, h, rad);
  GraphicsPath ring; tag_path(ring, x + edge / 2, y + edge / 2, w - edge, h - edge, std::max(0.0f, rad - edge / 2));   // an outline's centre line
  std::unique_ptr<Brush> text(new SolidBrush(argb(0xE8DCFF)));
  switch (style) {
    case TAG_RAINBOW_TEXT: {   // no box: the word itself in a flowing rainbow
      text = band(kRainbow, 8, x, w * 2, (float)std::fmod(t / 3.0, 1.0) * w * 2);
      break;
    }
    case TAG_RAINBOW_OUTLINE: case TAG_RAINBOW_CAPSULE: {
      auto br = band(kRainbow, 8, x, w * 2, (float)std::fmod(t / 3.0, 1.0) * w * 2);
      Pen pen(br.get(), edge); g.DrawPath(&pen, &ring);
      break;
    }
    case TAG_PURPLE_RAINBOW_GEAR: {
      // His pick (page 7): a purple-leaning rainbow drifting (4 s) and a turning gear. Every 45 s window may, for its
      // last 8 s, blend into page 10 (a gold flash), 5 (the soft full rainbow) or 6 (the plain purple rainbow); about
      // one window in six sweeps a shine once (owner: "an extremely rare shine", never constant).
      static const uint32_t base[8] = {0x7B4FD0, 0xA855FF, 0xFF5FD2, 0x5BC0FF, 0xA855FF, 0x7B4FD0, 0xA855FF, 0x7B4FD0};
      static const uint32_t gold[8] = {0x7B4FD0, 0xA17BFF, 0xFF5FD2, 0xFFC371, 0xFFE08A, 0xA17BFF, 0x7B4FD0, 0x7B4FD0};
      static const uint32_t soft[8] = {0xF07C86, 0xFFCE8C, 0xF5F38E, 0x83E8B4, 0x7FCBFF, 0xB497FF, 0xFF7FDB, 0xF07C86};
      static const uint32_t plain[8] = {0x7B4FD0, 0xA855FF, 0xFF5FD2, 0x5BC0FF, 0xA855FF, 0x7B4FD0, 0xA855FF, 0x7B4FD0};
      const uint64_t win = (uint64_t)(t / 45.0);
      uint64_t hsh = win * 0x9E3779B97F4A7C15ull; hsh ^= hsh >> 29; hsh *= 0xBF58476D1CE4E5B9ull; hsh ^= hsh >> 32;
      const double in_win = std::fmod(t, 45.0);
      const uint32_t* alt = (hsh % 3 == 0) ? gold : (hsh % 3 == 1) ? soft : plain;
      double k = 0;   // how far into the other look: up over 1.5 s, held, down over 1.5 s
      if (hsh % 4 != 3 && in_win >= 37.0) k = in_win < 38.5 ? (in_win - 37.0) / 1.5 : in_win > 43.5 ? (45.0 - in_win) / 1.5 : 1.0;
      uint32_t cols[8];
      for (int i = 0; i < 8; ++i) cols[i] = mixc(base[i], alt[i], k);
      auto br = band(cols, 8, x, w * 2, (float)std::fmod(t / 4.0, 1.0) * w * 2);
      g.FillPath(br.get(), &outer);
      const double ph = in_win >= 20.0 && in_win < 21.2 && (hsh >> 8) % 6 == 0 ? (in_win - 20.0) / 1.2 : -1;
      if (ph >= 0) {
        const double sweep = ph;
        const float bw = w * 0.4f, bx = x - w * 0.6f + (float)sweep * w * 1.9f;
        LinearGradientBrush shine(PointF(bx, 0), PointF(bx + bw, 0), argb(0xFFFFFF, 0), argb(0xFFFFFF, 0));
        const Color c[3] = {argb(0xFFFFFF, 0), argb(0xFFFFFF, 150), argb(0xFFFFFF, 0)}; const REAL at[3] = {0, 0.5f, 1};
        shine.SetInterpolationColors(c, at, 3);
        Region clip(&outer); g.SetClip(&clip); g.FillRectangle(&shine, bx, y, bw, h); g.ResetClip();
      }
      // The gear: one turn every 2.4 s, drawn as a glyph (Segoe UI Symbol) about its own centre.
      const float gs = h * 0.78f, gx = x + h * 0.30f + h * 0.18f, gy = y + h * 0.5f;
      // Made once per size (owner 12-15: a new font each frame made the tags lag). Never freed: GDI+ objects must not
      // outlive GdiplusShutdown as statics would.
      static std::map<int, Font*> gear_fonts;
      Font*& gf = gear_fonts[(int)std::lround(gs * 4)];
      if (!gf) { static FontFamily* sym = new FontFamily(L"Segoe UI Symbol"); gf = new Font(sym, gs, FontStyleRegular, UnitPixel); }
      Font& gear_font = *gf;
      StringFormat cf; cf.SetAlignment(StringAlignmentCenter); cf.SetLineAlignment(StringAlignmentCenter);
      const GraphicsState saved = g.Save();
      g.TranslateTransform(gx, gy); g.RotateTransform((REAL)std::fmod(t / 2.4 * 360.0, 360.0));
      SolidBrush gear_ink(argb(0x1B1424));
      g.DrawString(L"\u2699", -1, &gear_font, RectF(-gs, -gs, gs * 2, gs * 2), &cf, &gear_ink);
      g.Restore(saved);
      text.reset(new SolidBrush(argb(0x1B1424)));
      break;
    }
    case TAG_SHINE: {   // soft purple, a white sweep every 2.6 s
      SolidBrush fill(argb(mixc(bg, purple, 0.32))); g.FillPath(&fill, &outer);
      const double ph = std::fmod(t / 2.6, 1.0);
      if (ph > 0.6) {
        const float bw = w * 0.4f, bx = x - w * 0.6f + (float)((ph - 0.6) / 0.4) * w * 1.9f;
        LinearGradientBrush shine(PointF(bx, 0), PointF(bx + bw, 0), argb(0xFFFFFF, 0), argb(0xFFFFFF, 0));
        const Color c[3] = {argb(0xFFFFFF, 0), argb(0xFFFFFF, 140), argb(0xFFFFFF, 0)}; const REAL at[3] = {0, 0.5f, 1};
        shine.SetInterpolationColors(c, at, 3);
        Region clip(&outer); g.SetClip(&clip); g.FillRectangle(&shine, bx, y, bw, h); g.ResetClip();
      }
      text.reset(new SolidBrush(argb(0xD6BFFF)));
      break;
    }
    case TAG_RAINBOW_SOFT: {   // the rainbow as the fill, slow, dark text
      auto br = band(kRainbow, 8, x, w * 2, (float)std::fmod(t / 6.0, 1.0) * w * 2);
      g.FillPath(br.get(), &outer); SolidBrush veil(argb(bg, 38)); g.FillPath(&veil, &outer);
      text.reset(new SolidBrush(argb(0x1B1424)));
      break;
    }
    case TAG_PURPLE_PINK: {    // purple to pink, drifting back and forth (owner: "if it was a bit animated")
      const uint32_t pp[] = {0x7B4FD0, 0xD46BC3, 0x7B4FD0};
      auto br = band(pp, 3, x, w * 2, (float)std::fmod(t / 4.0, 1.0) * w * 2);
      g.FillPath(br.get(), &outer);
      text.reset(new SolidBrush(argb(0xFFF2FB)));
      break;
    }
    case TAG_HEART_PURPLE: {   // violet to electric purple, a pink heart that beats (1.4 s), light letters
      // Owner 12-06: a slow violet to pink shimmer drifting through (5 s), the same band as her in-game tag.
      static const uint32_t hers[8] = {0x8B5CF6, 0xA855FF, 0xD27BFF, 0xFF8FD0, 0xD27BFF, 0xA855FF, 0x8B5CF6, 0x8B5CF6};
      auto br = band(hers, 8, x, w * 2, (float)std::fmod(t / 5.0, 1.0) * w * 2);
      g.FillPath(br.get(), &outer);
      const double ph = std::fmod(t / 1.4, 1.0);
      const double k = ph < 0.15 ? 1 + 0.25 * ph / 0.15 : ph < 0.30 ? 1.25 - 0.25 * (ph - 0.15) / 0.15
                     : ph < 0.45 ? 1 + 0.15 * (ph - 0.30) / 0.15 : ph < 0.60 ? 1.15 - 0.15 * (ph - 0.45) / 0.15 : 1.0;
      const float hs = (float)(h * 0.42 * k), cx = x + h * 0.30f + h * 0.18f, cy = y + h * 0.53f;
      GraphicsPath heart;   // two lobes and a point, centred on cx, cy
      heart.AddBezier(PointF(cx, cy + hs * 0.55f), PointF(cx - hs * 0.9f, cy - hs * 0.05f), PointF(cx - hs * 0.55f, cy - hs * 0.75f), PointF(cx, cy - hs * 0.30f));
      heart.AddBezier(PointF(cx, cy - hs * 0.30f), PointF(cx + hs * 0.55f, cy - hs * 0.75f), PointF(cx + hs * 0.9f, cy - hs * 0.05f), PointF(cx, cy + hs * 0.55f));
      heart.CloseFigure();
      SolidBrush pink(argb(0xFF8FD0)); g.FillPath(&pink, &heart);
      text.reset(new SolidBrush(argb(0xFFE3F6)));
      break;
    }
    case TAG_RED_SHINE: {   // owner 12-01: red, a light sweeping across it, white letters
      LinearGradientBrush br(PointF(0, y), PointF(0, y + h), argb(0xFF5A5F), argb(0xB81E25));
      g.FillPath(&br, &outer);
      const REAL sx = x - h + (REAL)std::fmod(t * 0.6, 1.6) / 1.6f * (w + 2 * h);   // the shine's left edge
      const PointF band_pts[4] = {PointF(sx, y + h), PointF(sx + h * 0.5f, y), PointF(sx + h * 1.2f, y), PointF(sx + h * 0.7f, y + h)};
      GraphicsPath band; band.AddPolygon(band_pts, 4);
      Region clip(&outer); g.SetClip(&clip);
      SolidBrush glint(Color(110, 255, 255, 255)); g.FillPath(&glint, &band);
      g.ResetClip();
      text.reset(new SolidBrush(argb(0xFFFFFF)));
      break;
    }
    case TAG_WII: {   // the Wii menu's look: a white channel plate, its light blue edge, grey letters
      LinearGradientBrush br(PointF(0, y), PointF(0, y + h), argb(0xFFFFFF), argb(0xDDE2E6));
      g.FillPath(&br, &outer);
      Pen pen(argb(0x34BEED), edge); g.DrawPath(&pen, &ring);
      text.reset(new SolidBrush(argb(0x8A8F94)));
      break;
    }
    case TAG_RED: {   // YouGame red, dark letters
      LinearGradientBrush br(PointF(0, y), PointF(0, y + h), argb(0xF0484B), argb(0xC8262C));
      g.FillPath(&br, &outer);
      text.reset(new SolidBrush(argb(0x1F0607)));
      break;
    }
    case TAG_SPIN_BORDER: default: {   // a turning purple / pink / blue edge
      LinearGradientBrush br(RectF(x, y, w, h), argb(purple), argb(0x5BC0FF), (REAL)std::fmod(t * 120.0, 360.0));
      const Color c[4] = {argb(purple), argb(0xFF8FD0), argb(0x5BC0FF), argb(purple)}; const REAL at[4] = {0, 0.35f, 0.7f, 1};
      br.SetInterpolationColors(c, at, 4);
      Pen pen(&br, edge); g.DrawPath(&pen, &ring);
      break;
    }
  }
  Font font(dc, f);
  StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
  fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
  const float lead = (float)tag_lead(nt, h);
  g.DrawString(tag, -1, &font, RectF(x + lead, y + h * 0.04f, w - lead, h), &fmt, text.get());
}
int my_tier(const Data& d) { return my_tier_of(d); }
void draw_tier_badge(HDC dc, int tier, int x, int y, int px) { g_exact_px = true; badge(dc, tier, x, y, px); g_exact_px = false; }
int source_state() { return lobby_state(); }
// Owner 12-14 ("stock icons for EVERYONE in chat, not only friends"): anyone's character from the world keys their own
// launcher writes (main:<user>), else the last one seen in your replays; -1 when nobody knows.
std::string to_utf8(const std::wstring& w);
int main_of_user(const std::wstring& username) {
  if (username.empty()) return -1;
  std::string u = to_utf8(username); for (auto& c : u) c = (char)std::tolower((unsigned char)c);
  std::lock_guard<std::mutex> lock(g_mains_mx);
  if (const auto it = g_mains.find(u); it != g_mains.end()) return it->second;
  if (const auto it = g_seen_mains.find(u); it != g_seen_mains.end()) return it->second;
  return -1;
}
std::vector<ListingNote> listing_notes() {
  static launcher::room_sharing::ListingWatch party_watch, game_watch;
  std::vector<ListingNote> out;
  const auto party = launcher::room::current();
  const auto game = game_lobby();
  ULONGLONG at = 0; size_t size = 0;
  { std::lock_guard<std::mutex> lock(g_public_rooms_mx); at = g_public_rooms_at; size = g_public_room_codes.size(); }
  const auto look = [&](launcher::room_sharing::ListingWatch& watch, const std::string& code) {
    bool on = false;
    if (!code.empty()) {
      std::lock_guard<std::mutex> lock(g_public_rooms_mx);
      on = launcher::room_sharing::directory_confirms_public(code, g_public_room_codes, true);
    }
    auto event = watch.step(code, GetTickCount64(), at, on, size);
    if (!event.log.empty()) out.push_back({std::move(event.log), event.missing});
  };
  look(party_watch, party.hosting() && party.listed && party.members.size() < 8 ? party.code : std::string());
  look(game_watch, game.active && game.hosting && game.public_room && !game.in_match && !game.locked &&
                   (game.capacity <= 0 || (int)game.members.size() < game.capacity) ? game.code : std::string());
  // One room each: the game's while it is open (the party's own room only leads there), else the party's.
  json mine = json::array();
  if (game_watch.share)
    mine = launcher::room_sharing::make_open(game.code, 0, game.native_mode, game.capacity > 0 ? game.capacity : 6, std::max(1, (int)game.members.size()),
                                              launcher::yougame::account().code.empty() ? std::string() : ::yougame::friends_room_contract::home_room(launcher::yougame::account().code));
  else if (party_watch.share && !game_watch.listed)
    mine = launcher::room_sharing::make_open(party.code, 0, "mu-launcher", 8, std::max(1, (int)party.members.size()));
  bool changed;
  {
    std::lock_guard<std::mutex> lock(g_open_mx);
    changed = mine != g_open_mine;
    if (changed) g_open_mine = mine;
  }
  if (changed) {
    g_mains_dirty = true;   // told, or taken back, on the next round
    out.push_back({mine.empty() ? std::string("public room: no longer shown by the launcher itself") : "public room " + mine[0].get<std::string>() + ": shown to other launchers until YouGame's list has it", false});
  }
  return out;
}
bool game_running() { return g_game_running.load(); }
// The game closed: the room it wrote (lobby-now.json, trusted for ten seconds) went with it. A Start pressed at once read
// that old room and sent the whole party into it.
void game_room_gone() {
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return;
  std::error_code ec;
  std::filesystem::remove(std::filesystem::path(file.substr(0, slash + 1) + L"lobby-now.json"), ec);
}
void set_game_running(bool on) { if (on && !g_game_running.load()) g_reopened.store(true); g_game_running.store(on); }
void game_wants_view() {
  if (GetTickCount64() >= g_game_view_until.load()) g_reopened.store(true);   // first ask in a while: a round now
  g_game_view_until.store(GetTickCount64() + 15000);
}
void attach_view(HWND view) { g_view_for_worker.store(view); g_reopened.store(true); { std::lock_guard<std::mutex> lock(g_live_mx); g_live_state.rank_known = false; } }
std::wstring room_code(const std::wstring& typed) {
  std::wstring code;
  for (wchar_t c : typed) { if (c == L'-' || c == L' ' || c == L'\t') continue; if (c > 127 || !iswalnum(c)) return {}; code += (wchar_t)towlower(c); }
  return code.size() >= 6 && code.size() <= 12 ? code : std::wstring();
}
bool repeat_press() {
  static ULONGLONG last = 0; const ULONGLONG now = GetTickCount64();
  const bool repeat = last && now - last < 1000; if (!repeat) last = now; return repeat;
}
void refresh() { publish_view(); }
void refresh_history() {
  static ULONGLONG next=0;
  if(GetTickCount64()<next)return;
  next=GetTickCount64()+30000;
  {std::lock_guard<std::mutex> lock(g_live_mx);g_live_state.rank_known=false;}
  g_reopened.store(true);
}
std::vector<Reaction> reactions(const std::string& message_id) {
  std::vector<Reaction> out;
  std::lock_guard<std::mutex> lock(g_mains_mx);
  const auto it = g_reactions.find(message_id);
  if (it == g_reactions.end()) return out;
  const std::string me = lower(launcher::yougame::account().code), my_name = lower(launcher::yougame::account().name);
  for (const auto& [emoji, users] : it->second) {
    Reaction x; x.emoji = emoji;
    for (const auto& u : users) { x.users.push_back(u); if (lower(u) == me || lower(u) == my_name) x.mine = true; }
    out.push_back(std::move(x));
  }
  std::sort(out.begin(), out.end(), [](const Reaction& a, const Reaction& b) { return a.users.size() > b.users.size(); });
  return out;
}
std::string to_utf8(const std::wstring& w);
namespace {
const ChatMark* mark_by(const std::map<std::string, ChatMark>& marks, const std::string& id, const std::wstring& author) {
  const auto it = marks.find(id);
  if (it == marks.end() || author.empty() || it->second.user != lower(to_utf8(author))) return nullptr;
  return &it->second;
}
}
bool edited_body(const std::string& id, const std::wstring& author, std::wstring* body) {
  std::lock_guard<std::mutex> lock(g_mains_mx);
  const ChatMark* m = mark_by(g_edits, id, author);
  if (!m) return false;
  if (body) *body = wide(m->text);
  return true;
}
std::string reply_parent(const std::string& id, const std::wstring& author) {
  std::lock_guard<std::mutex> lock(g_mains_mx);
  const ChatMark* m = mark_by(g_replies, id, author);
  return m ? m->text : std::string();
}
void edit_message(const std::string& id, const std::wstring& body) {
  std::string utf8 = to_utf8(body);
  if (id.empty() || id.size() > 64 || utf8.empty() || utf8.size() > 2000) return;
  std::lock_guard<std::mutex> lock(g_mains_mx);
  const std::string me = lower(!g_my_username.empty() ? g_my_username : launcher::yougame::account().code);
  g_edit_ops.push_back({id, utf8});
  g_edits[id] = {me, utf8, (long long)world_now()};   // shown at once
}
void toggle_reaction(const std::string& message_id, const std::string& emoji) {
  if (message_id.empty() || message_id.size() > 64 || emoji.empty() || emoji.size() > 32) return;
  std::lock_guard<std::mutex> lock(g_mains_mx);
  g_react_ops.push_back({message_id, emoji});
  auto& users = g_reactions[message_id][emoji];   // shown at once; the next visit of the world makes it everyone's
  const std::string me = launcher::yougame::account().code;
  auto f = std::find_if(users.begin(), users.end(), [&](const std::string& u) { return lower(u) == lower(me); });
  if (f != users.end()) users.erase(f); else users.push_back(me);
  if (users.empty()) g_reactions[message_id].erase(emoji);
}
bool room_locked(const std::string& code) {
  if (code.empty()) return false;
  const std::string key = lobby_code::fold(code);
  std::lock_guard<std::mutex> lock(g_mains_mx);
  return g_locked_rooms.count(key) || g_locked_local.count(key);
}
void note_room_locked(const std::string& code) {
  if (code.empty()) return;
  std::lock_guard<std::mutex> lock(g_mains_mx);
  g_locked_local.insert(lobby_code::fold(code));
}
// The launcher's own password box (owner 12-11: it asks before the game starts): the room's name, a masked line (up to
// 24 characters, as Create room's), Join and Cancel. Tests: MELEE_LAUNCHER_TEST_ROOM_PASS answers it (cancel: Cancel).
std::string g_join_friends_pass;
static INT_PTR CALLBACK password_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_INITDIALOG) {
    SetWindowLongPtrW(dlg, DWLP_USER, lp);
    SendDlgItemMessageW(dlg, 101, EM_LIMITTEXT, 24, 0);
    RECT r{}, o{}; GetWindowRect(dlg, &r); GetWindowRect(GetParent(dlg) ? GetParent(dlg) : GetDesktopWindow(), &o);
    SetWindowPos(dlg, nullptr, (o.left + o.right - (r.right - r.left)) / 2, (o.top + o.bottom - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SetFocus(GetDlgItem(dlg, 101));
    return FALSE;
  }
  if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
    if (LOWORD(wp) == IDOK) {
      wchar_t text[32] = {};
      GetDlgItemTextW(dlg, 101, text, 25);
      std::string* out = (std::string*)GetWindowLongPtrW(dlg, DWLP_USER);
      out->clear();
      for (const wchar_t* c = text; *c; ++c) if (*c >= 32 && *c < 127) *out += (char)*c;
      if (out->empty()) { MessageBeep(MB_ICONWARNING); return TRUE; }
    }
    EndDialog(dlg, LOWORD(wp) == IDOK ? 1 : 0);
    return TRUE;
  }
  return FALSE;
}
bool ask_room_password(std::string* out) {
  if (const char* t = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_ROOM_PASS") : nullptr) {
    std::string answer = t;
    while (!answer.empty() && (unsigned char)answer.back() <= ' ') answer.pop_back();
    std::string folded = answer;
    for (char& c : folded) c = (char)std::tolower((unsigned char)c);
    const bool cancel = folded == "cancel";
    trace(cancel ? "join: the room has a password: asked (test answer: Cancel)" : "join: the room has a password: asked (test answer)");
    if (cancel) return false;
    *out = answer.substr(0, 24);
    return true;
  }
  // An in-memory dialog: a line of text, the password box, Join and Cancel (dialog units).
  std::vector<WORD> t(1024, 0);
  WORD* p = t.data();
  auto align = [&] { while ((ULONG_PTR)p % 4) ++p; };
  auto str = [&](const wchar_t* s) { while (*s) *p++ = *s++; *p++ = 0; };
  DLGTEMPLATE* d = (DLGTEMPLATE*)p;
  d->style = DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU; d->cdit = 4; d->cx = 200; d->cy = 72;
  p = (WORD*)(d + 1);
  *p++ = 0; *p++ = 0; str(L"Room password");
  *p++ = 9; str(L"Segoe UI");
  auto item = [&](DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const wchar_t* text) {
    align();
    DLGITEMTEMPLATE* it = (DLGITEMTEMPLATE*)p;
    it->style = style | WS_CHILD | WS_VISIBLE; it->x = x; it->y = y; it->cx = cx; it->cy = cy; it->id = id;
    p = (WORD*)(it + 1);
    *p++ = 0xFFFF; *p++ = cls; str(text); *p++ = 0;
  };
  item(SS_LEFT, 8, 8, 184, 10, 100, 0x0082, L"This room needs a password.");
  item(ES_PASSWORD | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 22, 184, 13, 101, 0x0081, L"");
  item(BS_DEFPUSHBUTTON | WS_TABSTOP, 86, 46, 50, 16, IDOK, 0x0080, L"Join");
  item(BS_PUSHBUTTON | WS_TABSTOP, 142, 46, 50, 16, IDCANCEL, 0x0080, L"Cancel");
  return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), d, g_owner, password_proc, (LPARAM)out) == 1;
}
static void queue_room_join(std::string code, int players, void (*feedback)(const std::wstring&)) {
  if (repeat_press()) return;
  std::string pass;
  // A room with a password (its host's mark, or the invite said so): the launcher asks first (owner 12-11), so the
  // game goes straight in with it.
  if (room_locked(code)) {
    if (!ask_room_password(&pass)) { feedback(L"Join cancelled."); return; }
    trace("join: a password for this room is passed to the game");
  }
  { std::lock_guard<std::mutex> lk(g_board_mx); g_join_friends_room = std::move(code); g_join_friends_players = players; g_join_friends_pass = std::move(pass); }
  if (g_cb.play) g_cb.play(8);
  feedback(L"Joining the Friends room...");
}

static std::string utf8_room_label(const std::wstring& value) {
  if (value.empty()) return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), (int)value.size(), nullptr, 0, nullptr, nullptr);
  if (size <= 0) return {};
  std::string bytes(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.data(), (int)value.size(), bytes.data(), size, nullptr, nullptr);
  return bytes;
}

void join_text(const std::wstring& input, void (*feedback)(const std::wstring&)) {
  namespace directory = launcher::room_directory;
  const auto say = feedback ? feedback : toast;
  const std::string typed = lobby_code::typed_text(utf8_room_label(input));
  if (typed.empty()) { say(L"Type a room name, code or invite link first."); return; }
  const std::string lower = directory::room_fold(typed);
  const bool link = lower.rfind("https://", 0) == 0 || lower.rfind("http://", 0) == 0;
  const Data snapshot = current();
  std::vector<directory::Listing> rooms;
  for (const auto& room : snapshot.rooms) {
    directory::Listing r;
    r.code = utf8_room_label(room.code); r.name = utf8_room_label(room.name);
    r.mode = narrow_ascii(room.native_mode); r.players = room.players;
    r.size = room.size; r.supported = room.supported;
    rooms.push_back(std::move(r));
  }
  const std::string own = launcher::yougame::account().code;
  // Bare, unknown text must not create a room. Exact directory titles and codes take
  // precedence over fuzzy player aliases. No URL is visited, only its room code is used.
  auto target = directory::select_join(typed, rooms, own, 0);
  if (!link && target.error == directory::JoinError::Invalid) {
    const auto normalized = room_code(wide(typed));
    if (!normalized.empty() && narrow_ascii(normalized) != lower)
      target = directory::select_join(narrow_ascii(normalized), rooms, own, 0);
  }
  if (link && target.error == directory::JoinError::Invalid) {
    const auto token = directory::select_join(typed, {}, own, 6);
    if (token.error == directory::JoinError::None) {
      const int known = room_member_join_seats(token.code);
      if (::yougame::friends_room_contract::valid_seats(known)) target = {token.code, known, directory::JoinError::None};
    }
  }
  switch (target.error) {
    case directory::JoinError::None: queue_room_join(std::move(target.code), target.seats, say); return;
    case directory::JoinError::Ambiguous: say(L"Several rooms have that name. Choose a room in the list or use its code."); return;
    case directory::JoinError::Full: say(L"That Friends room is full."); return;
    case directory::JoinError::OwnCode: say(L"That is your own code. Your friend can type it to join you."); return;
    case directory::JoinError::Unsupported: say(L"This Friends room's mode is not supported by this build yet."); return;
    case directory::JoinError::Invalid: break;
  }
  if (!link) {
    // The shared name resolver also handles friends' names and the lobby's three-letter short code.
    const auto identities = launcher::identity_resolver::matches(typed, known_players());
    if (!identities.empty() || !resolve_name(typed).empty()) { join(wide(typed), 0, say); return; }
  }
  say(link ? L"That invite does not point to a currently listed Friends room. For a private room, ask the host for their connect code."
           : L"No matching room or player. Try the room list, a connect code or an invite link.");
}

void join(const std::wstring& code_in, int players, void (*feedback)(const std::wstring&)) {
  const auto say = feedback ? feedback : toast;
  std::string typed;
  for (wchar_t c : code_in) {
    if (c > 127) { say(L"Use a YouGame username or Friends room code."); return; }
    typed += (char)c;
  }
  const auto matches = launcher::identity_resolver::matches(typed, known_players());
  if (matches.size() > 1) {
    const int selected = choose_player(matches);
    if (selected < 0) { say(L"Several players match that name. Enter a unique YouGame username or connect code."); return; }
    join(wide(matches[(size_t)selected].username), players, feedback);
    return;
  }
  bool in_room = false;
  std::string code = resolve_name(typed, &in_room);
  if (code.empty()) code = typed;
  if (code.find('#') != std::string::npos) {
    // A player's code (owner 12-03, one route): their own Friends room, the one the game opens for them
    // (friends_room_contract::home_room). Never a lookup that ends in "no room".
    std::string upper = code;
    for (char& ch : upper) ch = (char)std::toupper((unsigned char)ch);
    const std::string mine = launcher::yougame::account().code;
    std::string mine_upper = mine;
    for (char& ch : mine_upper) ch = (char)std::toupper((unsigned char)ch);
    if (!mine_upper.empty() && upper == mine_upper) { say(L"That is your own code. Your friend types it to join you."); return; }
    code = ::yougame::friends_room_contract::home_room(upper);
    players = 6;
  }
  const std::wstring normalized = room_code(wide(code));
  if (normalized.empty()) { say(L"A Friends room code is 6 to 12 letters or numbers."); return; }
  code.clear(); for (wchar_t c : normalized) code += static_cast<char>(c);
  if (!::yougame::friends_room_contract::valid_seats(players)) {
    const Data snapshot = current();
    for (const auto& room : snapshot.rooms) if (room.code == normalized) {
      if (!room.supported) { say(L"This Friends room's mode is not supported by this build yet."); return; }
      players = ::yougame::friends_room_contract::launcher_join_seats(narrow_ascii(room.native_mode), room.size);
      break;
    }
  }
  if (!::yougame::friends_room_contract::valid_seats(players))
    players = room_member_join_seats(code);
  if (!::yougame::friends_room_contract::valid_seats(players)) {
    say(L"Room details are not available yet. Choose a listed Friends room or join from the game's Friends menu.");
    return;
  }
  queue_room_join(std::move(code), players, say);
}
void set_watch(std::function<std::wstring(const std::string&)> fn) { g_cb.watch = std::move(fn); }
std::wstring watch(const std::wstring& code) {
  const std::string room = narrow_ascii(code);
  if (!::yougame::friends_room_contract::valid_code(room) || !g_cb.watch)
    return L"That match is no longer available.";
  const std::wstring failure = g_cb.watch(room);
  return failure.empty() ? L"Opening the match in Melee Unlocked..." : failure;
}
// Create a native YouGame Friends room through the same game coordinator used by game-side Friends rooms.
int g_public_want = 0;
int take_public_want() { return std::exchange(g_public_want, 0); }
std::string g_rules_want;
void set_room_rules_want(int teams, int stocks, int items) {
  g_rules_want = std::to_string(teams ? 1 : 0) + "," + std::to_string(std::clamp(stocks, 1, 99)) + "," + std::to_string(items);
}
std::string take_room_rules_want() { return std::exchange(g_rules_want, std::string()); }
std::string g_settings_want;
void set_room_settings_want(int privacy, int size, const std::string& pass) {
  static const char* hex = "0123456789abcdef";
  std::string h; for (unsigned char c : pass) { h += hex[c >> 4]; h += hex[c & 15]; }
  g_settings_want = std::to_string(privacy) + "," + std::to_string(size) + "," + (h.empty() ? std::string("-") : h);
}
std::string take_room_settings_want() { return std::exchange(g_settings_want, std::string()); }
bool room_settings_public() { return g_settings_want.rfind("0,", 0) == 0; }   // the dialog said Public (privacy 0)
void create_room(bool is_public) {
  int want = is_public ? 1 : 0;
  g_public_want = want;
  if (g_cb.play) g_cb.play(6);
}
// The Create room dialog's rules and settings belong to the party it opened: each Start of that party uses them (they were
// spent by the first), and a party opened any other way never gets them.
struct RoomOptions { std::string code, rules, settings; } g_room_options;
void bind_room_options(const std::string& code) {
  g_room_options.code = code;
  g_room_options.rules = take_room_rules_want();
  g_room_options.settings = take_room_settings_want();
}
void start_party_room(const std::string& code) {
  const bool own = !code.empty() && g_room_options.code == code;
  g_rules_want = own ? g_room_options.rules : std::string();
  g_settings_want = own ? g_room_options.settings : std::string();
  create_room(room_settings_public());
}
void play(int queue) { if (g_cb.play) g_cb.play(queue); }
void open_yougame_page() { open_yougame(L"/g/" + wide(kSlug)); }
void set_preview(bool on) { g_preview = on; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
bool preview() { return g_preview; }
void set_elo(bool on) { g_elo = on; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
void set_seen_mains(std::map<std::string, int> seen) { std::lock_guard<std::mutex> lock(g_mains_mx); g_seen_mains = std::move(seen); }
void set_playing_probe(std::function<int()> probe) { g_playing_probe = std::move(probe); }
std::string g_challenge;   // play(7): the challenged player's code
bool invite_with_rules(const std::string& user, int mode, int stocks, int items, int privacy, int seats) {
  const auto people=launcher::identity_resolver::matches(user,known_players());
  std::string code=people.size()==1 ? people.front().connect_code : resolve_name(user);
  if(code.empty() && g_preview && std::getenv("MELEE_LAUNCHER_TEST")) code=user;
  if(!g_cb.play || code.size()>16 || code.find('#')==std::string::npos ||
     code.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789#")!=std::string::npos) return false;
  {std::lock_guard<std::mutex> lock(g_board_mx);g_challenge=code;}
  set_room_rules_want(mode,stocks,items);
  set_room_settings_want(privacy,seats,"");
  g_cb.play(7);
  return true;
}
bool challenge(const std::string& username, std::wstring* say) {
  const std::string code = resolve_name(username);
  { std::lock_guard<std::mutex> lk(g_board_mx); g_challenge = code.find('#') != std::string::npos ? code : std::string(); }
  if (g_cb.play) g_cb.play(7);
  if (say) *say = code.find('#') != std::string::npos ? L"Starting the game: your lobby opens and they get an invite."
                                                      : L"Starting the game with your lobby. Their code is not known here: they type your lobby code.";
  return code.find('#') != std::string::npos;
}
std::string take_challenge() { std::lock_guard<std::mutex> lk(g_board_mx); return std::exchange(g_challenge, std::string()); }
// The Friends room this PC's game hosts now ("" otherwise): lobby-now.json, fresh, active and hosting.
std::string hosted_friends_room() {
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  const size_t slash = file.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return {};
  const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
  std::error_code ec;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
  if (ec || age > std::chrono::seconds(10)) return {};
  std::ifstream f(path);
  const json j = f ? json::parse(f, nullptr, false) : json();
  if (!j.is_object() || !j.value("active", false) || !j.value("hosting", false)) return {};
  return j.value("code", std::string());
}
GameLobby game_lobby() {
  static GameLobby cached;
  static ULONGLONG at = 0;
  if (GetTickCount64() - at < 1000) return cached;
  at = GetTickCount64();
  std::wstring file; { std::lock_guard<std::mutex> lk(g_board_mx); file = g_board_file; }
  GameLobby out;
  const size_t slash = file.find_last_of(L"\\/");
  if (slash != std::wstring::npos) {
    const std::filesystem::path path(file.substr(0, slash + 1) + L"lobby-now.json");
    std::error_code ec;
    const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, ec);
    std::ifstream f(path);
    // Older than 10 s: the game that wrote it is gone (it rewrites the file every 3 s while a lobby is open).
    const json j = f && !ec && age < std::chrono::seconds(10) ? json::parse(f, nullptr, false) : json();
    out = launcher::room_snapshot::parse(j);
  }
  cached = out;
  return cached;
}
static std::filesystem::path game_party_directory() {
  std::lock_guard<std::mutex> lk(g_board_mx);
  return std::filesystem::path(g_board_file).parent_path();
}
static json read_game_party(const std::string& code, const std::filesystem::path& directory) {
  namespace ipc = ::chat::desktop_party;
  if (code.empty() || directory.empty()) return {};
  auto state = ipc::read(directory / ipc::kState, 128 * 1024, 4);
  if (ipc::field(state, "room") != code || !ipc::session_id(ipc::field(state, "session"))) return {};
  return state;
}
room::State game_party() {
  namespace ipc = ::chat::desktop_party;
  const auto lobby = game_lobby();
  if (!lobby.active || lobby.in_match) return {};
  static ULONGLONG at = 0;
  static std::string code;
  static room::State cached;
  const auto now = GetTickCount64();
  if (code == lobby.code && now - at < 200) return cached;
  at = now; code = lobby.code; cached = {};
  const auto state = read_game_party(lobby.code, game_party_directory());
  if (state.is_null()) return cached;
  cached.connected = true;
  cached.code = "game:" + ipc::field(state, "session");
  const auto entries = state.find("lines");
  if (entries == state.end() || !entries->is_array() || entries->size() > ipc::kMaxLines) return cached;
  for (const auto& entry : *entries) {
    auto name = ipc::field(entry, "name");
    auto body = ipc::field(entry, "body");
    if (name.empty() || name.size() > 160 || body.empty() || body.size() > 480) continue;
    const auto at_ms = entry.find("at");
    const auto when = at_ms != entry.end() && at_ms->is_number_unsigned() ? at_ms->get<uint64_t>() : 0;
    cached.chat.push_back({{}, std::move(name), std::move(body), when, launcher::room_snapshot::bool_value(entry, "self")});
  }
  return cached;
}
bool game_party_send(const std::string& scope, const std::string& text) {
  namespace ipc = ::chat::desktop_party;
  if (scope.rfind("game:", 0) != 0 || text.size() > 2000) return false;
  const std::string session = scope.substr(5), body = ::chat::wire::sanitize(text);
  if (!ipc::session_id(session) || body.empty()) return false;
  const auto lobby = game_lobby();
  if (!lobby.active || lobby.in_match) return false;
  const auto directory = game_party_directory();
  if (ipc::field(read_game_party(lobby.code, directory), "session") != session) return false;
  return ipc::publish(directory / ipc::kSend, {{"session", session}, {"body", body}}, false);
}
std::string take_join_lobby() { std::lock_guard<std::mutex> lk(g_board_mx); return std::exchange(g_join_lobby, std::string()); }
// A party joined from an invite that said "(password)": its password, for the party's game (12-11).
std::map<std::string, std::string> g_party_pass;
void set_party_pass(const std::string& code, const std::string& pass) { std::lock_guard<std::mutex> lk(g_board_mx); g_party_pass[lobby_code::fold(code)] = pass; }
std::string party_pass(const std::string& code) {
  std::lock_guard<std::mutex> lk(g_board_mx);
  const auto it = g_party_pass.find(lobby_code::fold(code));
  return it == g_party_pass.end() ? std::string() : it->second;
}
std::string take_join_friends_pass() {
  std::lock_guard<std::mutex> lk(g_board_mx);
  return std::exchange(g_join_friends_pass, std::string());
}
std::string take_join_friends_room(int* players) {
  std::lock_guard<std::mutex> lk(g_board_mx);
  if (players) *players = std::exchange(g_join_friends_players, 0);
  return std::exchange(g_join_friends_room, std::string());
}
void set_sign_in(std::function<void()> f) { g_cb.sign_in = std::move(f); }
void set_board_file(const std::wstring& path) { std::lock_guard<std::mutex> lk(g_board_mx); g_board_file = path; }
void set_my_main(int character, bool picked) {
  if (picked) { launcher::lobby::save_mains(character >= 0 && character < 26 ? std::vector<int>{character} : std::vector<int>{}); g_mains_dirty = true; }
  else { const int was = g_my_main; g_my_main = character >= 0 && character < 26 ? character : -1; if (was != g_my_main) g_mains_dirty = true; }
  if (g_window) InvalidateRect(g_window, nullptr, FALSE);
}
bool main_picked() { return !launcher::lobby::saved_mains().empty(); }
int my_main() { const auto v = my_mains(); return v.empty() ? -1 : v.front(); }
// Your mains: a grid of the 26 character icons (owner 11-29: "choosable icons, up to 3, with outlines instead" of
// the text menu). A click on an icon adds it as your picture (outlined gold); a click on a picked one takes it off;
// the other picks are outlined blue. Up to 3. Saved on every click; Esc, Done or a click elsewhere closes it.
namespace mains_grid {
constexpr int kCols = 7, kCell = 48, kIcon = 34, kHead = 34, kFoot = 44, kPad = 10;
const wchar_t* const kNames[26] = {L"Captain Falcon", L"Donkey Kong", L"Fox", L"Mr. Game & Watch", L"Kirby", L"Bowser", L"Link", L"Luigi",
  L"Mario", L"Marth", L"Mewtwo", L"Ness", L"Peach", L"Pikachu", L"Ice Climbers", L"Jigglypuff", L"Samus", L"Yoshi", L"Zelda", L"Sheik",
  L"Falco", L"Young Link", L"Dr. Mario", L"Roy", L"Pichu", L"Ganondorf"};
int order[26];
std::vector<int> mains;
int hot = -1;   // grid index under the mouse; 100 Clear, 101 Done
bool changed = false, done = false;
int rows() { return (26 + kCols - 1) / kCols; }
int width() { return S(kPad * 2 + kCols * kCell); }
int height() { return S(kHead + rows() * kCell + kFoot); }
RECT cell(int k) { return rc(S(kPad + (k % kCols) * kCell), S(kHead + (k / kCols) * kCell), S(kCell), S(kCell)); }
RECT clear_box() { return rc(S(kPad), height() - S(kFoot - 6), S(84), S(28)); }
RECT done_box() { return rc(width() - S(kPad + 84), height() - S(kFoot - 6), S(84), S(28)); }
int hit_at(POINT pt) {
  for (int k = 0; k < 26; ++k) { const RECT r = cell(k); if (PtInRect(&r, pt)) return k; }
  RECT c = clear_box(); if (PtInRect(&c, pt)) return 100;
  RECT d = done_box(); if (PtInRect(&d, pt)) return 101;
  return -1;
}
void outline(HDC dc, RECT r, COLORREF c, float px) {
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::GraphicsPath path;
  const float in = px / 2;
  round_path(path, r.left + in, r.top + in, (float)(r.right - r.left) - px, (float)(r.bottom - r.top) - px, (float)S(9));
  Gdiplus::Pen pen(gcolor(c), px); g.DrawPath(&pen, &path);
}
void paint(HWND w, HDC wdc) {
  RECT all; GetClientRect(w, &all);
  HDC dc = CreateCompatibleDC(wdc); HBITMAP bm = CreateCompatibleBitmap(wdc, all.right, all.bottom); HGDIOBJ old = SelectObject(dc, bm);
  SetBkMode(dc, TRANSPARENT);
  fill(dc, all, RGB(0x1B, 0x22, 0x36));
  HFONT head = make_font(14, FW_SEMIBOLD), body_font = make_font(12, FW_NORMAL), btn = make_font(12, FW_SEMIBOLD);
  std::wstring title = L"Your mains";
  title += mains.empty() ? L"   pick up to 3" : L"   " + std::to_wstring(mains.size()) + L" of 3";
  text(dc, title, rc(S(kPad + 2), 0, width() - S(kPad * 2), S(kHead)), head, RGB(0xE6, 0xEA, 0xF2));
  const COLORREF gold = RGB(0xF5, 0xC2, 0x42), blue = RGB(0x6D, 0x7F, 0xF5);
  for (int k = 0; k < 26; ++k) {
    const int ch = order[k]; const RECT r = cell(k);
    const auto at_ = std::find(mains.begin(), mains.end(), ch);
    const bool picked = at_ != mains.end(), picture = picked && at_ == mains.begin();
    const RECT inner = rc(r.left + S(3), r.top + S(3), S(kCell - 6), S(kCell - 6));
    if (picked || hot == k) fill(dc, inner, hot == k ? RGB(0x2E, 0x39, 0x5A) : RGB(0x26, 0x30, 0x4C), 9);
    if (picked) outline(dc, inner, picture ? gold : blue, (float)S(2) + 0.5f);
    stock(dc, ch, r.left + (S(kCell) - S(kIcon)) / 2, r.top + (S(kCell) - S(kIcon)) / 2, kIcon);
  }
  const int name_of = hot >= 0 && hot < 26 ? order[hot] : (mains.empty() ? -1 : mains.front());
  const std::wstring foot = name_of < 0 ? std::wstring(L"Gold: your picture") :
      std::wstring(kNames[name_of]) + (!mains.empty() && name_of == mains.front() ? L" (your picture)" : L"");
  const RECT c = clear_box(), d = done_box();
  text(dc, foot, rc(c.right + S(8), c.top, d.left - c.right - S(16), c.bottom - c.top), body_font, RGB(0xAE, 0xB8, 0xC8),
       DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  frame(dc, c, hot == 100 ? RGB(0x34, 0x40, 0x62) : RGB(0x26, 0x30, 0x4C), RGB(0x4A, 0x56, 0x78), 6);
  text(dc, L"Clear", c, btn, mains.empty() ? RGB(0x6A, 0x74, 0x8A) : RGB(0xE6, 0xEA, 0xF2), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  frame(dc, d, hot == 101 ? RGB(0x7D, 0x8E, 0xFF) : RGB(0x63, 0x75, 0xF0), RGB(0x63, 0x75, 0xF0), 6);
  text(dc, L"Done", d, btn, RGB(0xFF, 0xFF, 0xFF), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  DeleteObject(head); DeleteObject(body_font); DeleteObject(btn);
  BitBlt(wdc, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc);
}
LRESULT CALLBACK mains_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps); paint(w, dc); EndPaint(w, &ps); return 0; }
    case WM_PRINTCLIENT: paint(w, (HDC)wp); return 0;
    case WM_TIMER:   // test runs: a picture of the grid, then it closes
      KillTimer(w, 1);
      {
        RECT r; GetClientRect(w, &r);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = r.right; bi.bmiHeader.biHeight = -r.bottom;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen); void* px = nullptr;
        HBITMAP bm = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
        if (bm && px) {
          HGDIOBJ old = SelectObject(dc, bm); paint(w, dc); GdiFlush();
          BITMAPFILEHEADER fh{}; fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER);
          fh.bfSize = fh.bfOffBits + r.right * r.bottom * 4;
          std::ofstream out("mains-grid.bmp", std::ios::binary);
          out.write((const char*)&fh, sizeof fh); out.write((const char*)&bi.bmiHeader, sizeof bi.bmiHeader);
          out.write((const char*)px, (std::streamsize)r.right * r.bottom * 4);
          SelectObject(dc, old);
        }
        if (bm) DeleteObject(bm);
        DeleteDC(dc); ReleaseDC(nullptr, screen);
      }
      done = true; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
      const int h = hit_at(POINT{(short)LOWORD(lp), (short)HIWORD(lp)});
      if (h != hot) { hot = h; InvalidateRect(w, nullptr, FALSE); }
      TRACKMOUSEEVENT te{sizeof te, TME_LEAVE, w, 0}; TrackMouseEvent(&te);
      return 0;
    }
    case WM_MOUSELEAVE: hot = -1; InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
      const int h = hit_at(POINT{(short)LOWORD(lp), (short)HIWORD(lp)});
      if (h == 101) { done = true; return 0; }
      if (h == 100) { if (!mains.empty()) { mains.clear(); changed = true; } }
      else if (h >= 0) {
        const int ch = order[h]; const auto it = std::find(mains.begin(), mains.end(), ch);
        if (it != mains.end()) mains.erase(it);                                              // one of yours: off
        else { mains.insert(mains.begin(), ch); if (mains.size() > 3) mains.resize(3); }   // new: your picture
        changed = true;
      }
      if (h >= 0) {
        launcher::lobby::save_mains(mains); g_mains_dirty = true;
        if (g_window) InvalidateRect(g_window, nullptr, FALSE);
        InvalidateRect(w, nullptr, FALSE);
      }
      return 0;
    }
    case WM_KEYDOWN: if (wp == VK_ESCAPE || wp == VK_RETURN) done = true; return 0;
    case WM_ACTIVATE: if (LOWORD(wp) == WA_INACTIVE) done = true; return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}
}  // namespace mains_grid

bool pick_main(HWND owner, POINT at) {
  using namespace mains_grid;
  for (int i = 0; i < 26; ++i) order[i] = i;
  std::sort(order, order + 26, [](int a, int b) { return wcscmp(kNames[a], kNames[b]) < 0; });
  mains = launcher::lobby::saved_mains();
  hot = -1; changed = false; done = false;
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{}; wc.lpfnWndProc = mains_proc; wc.hInstance = GetModuleHandleW(nullptr); wc.hCursor = LoadCursor(nullptr, IDC_HAND);
    wc.lpszClassName = L"MeleeUnlockedMains"; wc.style = CS_DROPSHADOW;
    RegisterClassW(&wc); registered = true;
  }
  // Under the click, kept on its monitor.
  MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
  int x = at.x - width() / 2, y = at.y + S(8);
  if (y + height() > mi.rcWork.bottom) y = at.y - height() - S(8);
  x = std::max<int>(mi.rcWork.left, std::min<int>(x, mi.rcWork.right - width()));
  y = std::max<int>(mi.rcWork.top, y);
  HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"MeleeUnlockedMains", L"Your mains", WS_POPUP | WS_BORDER,
                           x, y, width(), height(), owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!w) return false;
  ShowWindow(w, SW_SHOW); SetForegroundWindow(w); SetFocus(w);
  if (std::getenv("MELEE_LAUNCHER_TEST")) SetTimer(w, 1, 900, nullptr);   // test runs: capture_test_client after it draws
  MSG msg;
  while (!done && IsWindow(w) && GetMessageW(&msg, nullptr, 0, 0)) {
    if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
    TranslateMessage(&msg); DispatchMessageW(&msg);
  }
  if (IsWindow(w)) DestroyWindow(w);
  if (changed && g_cb.changed) g_cb.changed();
  if (g_window) InvalidateRect(g_window, nullptr, FALSE);
  return changed;
}
bool elo() { return g_elo; }
void settings_changed() { if (g_cb.changed) g_cb.changed(); }
CodeSignIn code_sign_in(std::wstring* text) {
  device::load(); std::lock_guard<std::mutex> lock(device::g_mx);
  if (text) *text = device::g_state == CodeSignIn::kWaiting ? device::g_user_code : device::g_reason;
  return device::g_state;
}
void start_code_sign_in() {
  const unsigned attempt = ++device::g_attempt;
  { std::lock_guard<std::mutex> lock(device::g_mx); device::g_state = CodeSignIn::kStarting; device::g_reason.clear(); }
  std::thread([attempt] { device::run(attempt); }).detach();
}
void open_code_link() { device::open_link(); }
#ifdef __APPLE__
// A player token can read friends and send DMs while the service requires
// approval on the website for a friend request. Keep the target with its reply.
static std::mutex friend_prompt_mutex;
static std::string friend_prompt;
std::string take_friend_prompt() {
  std::lock_guard<std::mutex> lock(friend_prompt_mutex);
  std::string user;
  user.swap(friend_prompt);
  return user;
}
#endif
void friend_action(const std::string& username, bool accept, std::function<void(const std::wstring&)> done) {
  std::thread([username, accept, done] {
    const auto finish = [&](int status, const std::string& body) {
#ifdef __APPLE__
      if (status == 403 && !username.empty() && username != "." && username != ".." &&
          username.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == std::string::npos) {
        std::lock_guard<std::mutex> lock(friend_prompt_mutex);
        friend_prompt = username;
        return;
      }
#endif
      const auto result = friend_reply::interpret(status, body, accept);
      if (result.ok) g_reopened.store(true);
      done(wide(result.message));
    };
    const std::string token = device::token();
    if (token.empty()) {
      // No code sign-in: the launcher's own YouGame sign-in sends it (YouGame's friendAction), no browser and no
      // popup (owner 11-29: "add a friend natively through the launcher, don't open Chrome").
      {   // the site's friends call with the launcher's own sign-in (the sdk route answers "not supported")
        int st = 0; std::string out, why;
        const json body{{"action", accept ? "accept" : "request"}, {"username", username}};
        if (launcher::yougame::site_call("POST", "/api/friends", body.dump(), &st, &out, &why)) {
          trace("friends: site status %d", st);
          finish(st, out);
          return;
        }
      }
      if (launcher::yougame::account().signed_in) {
        try {
          const auto r = launcher::yougame::sdk_request(json{{"type", "friendAction"}, {"action", accept ? "accept" : "add"},
                                                               {"username", username}}.dump(), g_cb.version, 15000);
          finish(200, r);
        } catch (const std::exception& e) {
          const std::string why = e.what();
          done(why.empty() ? std::wstring(L"YouGame didn't take that. Try again.") : wide(why));
        }
        return;
      }
      if (g_cb.sign_in) g_cb.sign_in();   // the launcher's own sign-in window
      done(L"Sign in to YouGame first: the sign-in window is open.");
      return;
    }
    const json body{{"action", accept ? "accept" : "request"}, {"username", username}};
    std::string out; const int st = https_req(L"POST", device::host(), L"/api/friends", body.dump(), L"Authorization: Bearer " + wide(token) + L"\r\n", &out, nullptr);
    trace("friends: status %d", st);
    if (st == 401) device::expire();
    finish(st, out);
  }).detach();
}
void sign_out_code() {
  ++device::g_attempt;
  std::string refresh; { std::lock_guard<std::mutex> lock(device::g_mx); refresh = device::g_refresh; device::g_refresh.clear(); device::g_access.clear(); device::g_state = CodeSignIn::kOff; }
  device::store(std::string());
  if (refresh.empty()) return;
  auto revoke = [refresh] {
    const std::string id = device::client_id();
    if (!id.empty()) device::post(L"/oauth/revoke", "token=" + device::form_part(refresh) + "&client_id=" + device::form_part(id), nullptr);
  };
#ifdef __APPLE__
  mac_sign_out::submit(std::move(revoke));
#else
  std::thread(std::move(revoke)).detach();
#endif
}
bool me_pending() { return !g_preview && !data().me_known && launcher::yougame::app::running(launcher::yougame::staging_env()); }

// ---- Direct messages
// A chat's name: the player's display name when the lobby lists them, else their username without YouGame's number
// ("retrokoala-6530" -> "retrokoala"); real sign-ins 12-06 showed the bare username on the window and its tab.
std::string to_utf8(const std::wstring& w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n : 0, 0);
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
std::wstring dm_display_name(const std::string& user) {
  for (const auto& p : current().players)
    if (!p.name.empty() && _wcsicmp(p.code.c_str(), wide(user).c_str()) == 0) {
      std::wstring n = p.name;   // the name, not YouGame's #tag ("RetroKoala#6530 invited you to their..." ran out of its card)
      if (const size_t hash = n.find(L'#'); hash != std::wstring::npos && hash > 0) n.resize(hash);
      return n;
    }
  std::string u = user;
  const size_t dash = u.find_last_of('-');
  if (dash != std::string::npos && dash > 0 && dash + 1 < u.size() && u.find_first_not_of("0123456789", dash + 1) == std::string::npos) u.resize(dash);
  return wide(u);
}
namespace dm {
std::mutex g_mx;
std::vector<DmChat> g_chats;
std::vector<GameInboxLine> g_inbox;   // for the game (muDmInbox): new messages while it runs
std::set<std::string> g_forwarded;                          // message ids already given to the game
std::set<std::string> g_shown_in_game;                      // users whose DMs the game took: read them on YouGame (owner 12-06)
std::string g_since;                                        // only messages newer than this (ISO time) go to the game
std::atomic<unsigned long long> g_last_ask{0};              // GetTickCount64 of the game's last muDmInbox
std::atomic<int> g_style{0};
std::atomic<bool> g_started{false};
// a repaint only (notify() also makes the lobby ask YouGame again)
void paint() { if (HWND v = g_view_for_worker.load()) PostMessageW(v, WM_APP + 1, 0, 0); if (HWND w = g_window_for_worker.load()) PostMessageW(w, WM_APP + 1, 0, 0); }
std::string path_of(const std::string& user) {
  std::string out;
  for (unsigned char c : user) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.') out += (char)c;
    else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); out += b; }
  }
  return "/api/chats/" + out + "/messages";
}
std::wstring refusal(int status, const std::string& body, const std::string& why) {
  if (status == 0) return wide(why.empty() ? std::string("Sign in to YouGame in the launcher to send messages.") : why);
#ifdef __APPLE__
  if (status == 403) return L"Check that you are friends or shared a room today before messaging.";
#endif
  const json j = json::parse(body, nullptr, false);
  const std::string err = j.is_object() && j.find("error") != j.end() && j["error"].is_string() ? j["error"].get<std::string>() : std::string();
  if (!err.empty()) return wide(err);
  if (status == 403) return L"YouGame lets you message friends and people you shared a room with today.";
  if (status == 429) return L"Too many messages for now. Try again in a bit.";
  return L"YouGame didn't take that. Try again.";
}
void load(const std::string& user, bool mark_read) {
  int status = 0; std::string body, why;
  const bool ok = launcher::yougame::site_call("GET", path_of(user) + "?limit=50" + (mark_read ? "" : "&peek=1"), "", &status, &body, &why);
  std::vector<DmMessage> got;
  const json a = ok && status == 200 ? json::parse(body, nullptr, false) : json();
  if (a.is_array())
    for (const auto& m : a) {
      if (!m.is_object()) continue;
      DmMessage x; x.from = str(m, "from"); x.text = str(m, "text"); x.at = str(m, "at");   // null or a number never throws (12-06)
      x.mine = _stricmp(x.from.c_str(), user.c_str()) != 0;
      got.push_back(std::move(x));
    }
  std::lock_guard<std::mutex> lock(g_mx);
  for (auto& c : g_chats) if (c.user == user) {
    c.loading = false;
    if (a.is_array()) { c.messages = got; c.note.clear(); if (mark_read) c.unread = 0; }
    else c.note = refusal(ok ? status : 0, body, why);
  }
}
void worker() {
  int since = 1000;
  while (!g_worker_quit.load()) {
    std::vector<std::pair<std::string, bool>> open;
    { std::lock_guard<std::mutex> lock(g_mx); for (const auto& c : g_chats) open.push_back({c.user, c.expanded}); }
    const int every = open.empty() ? 15 : 20;   // sdk.md: 15 to 30 s while a chat is open; an invite's bar shows within 15 s (owner 12-07)
    // A game this launcher did not start (adopted after a launcher restart) still asks: only a game that stopped asking
    // for 10 s starts over, or every ask counted as its first and the last public lines came again (1.0.81 report 12-14).
    if (!g_game_running.load() && GetTickCount64() - g_last_ask.load() > 10000) { std::lock_guard<std::mutex> lk(g_mx); g_since.clear(); }
    if (since >= every) {
      since = 0;
      int status = 0; std::string body, why;
      if (launcher::yougame::site_call("GET", "/api/chats/unread", "", &status, &body, &why) && status == 200) {
        const json u = json::parse(body, nullptr, false);
        if (u.is_object() && u.count("chats") && u["chats"].is_array()) {
          std::lock_guard<std::mutex> lock(g_mx);
          for (const auto& e : u["chats"]) {
            if (!e.is_object()) continue;
            const std::string from = str(e, "from");
            const int n = e.count("unread") && e["unread"].is_number() ? e["unread"].get<int>() : 0;
            bool known = false;
            for (auto& c : g_chats) if (_stricmp(c.user.c_str(), from.c_str()) == 0) {
              known = true; if (!c.expanded) c.unread = n;
              if (const std::wstring now_name = dm_display_name(from); now_name != wide(from)) c.name = now_name;   // their name once the list knows them ("retrokoala" stayed)
            }
            if (g_game_running.load() && !from.empty() && n > 0) {   // the game shows it in its chat (owner 12-04)
              int st2 = 0; std::string b2, w2;
              if (launcher::yougame::site_call("GET", path_of(from) + "?limit=5&peek=1", "", &st2, &b2, &w2) && st2 == 200) {
                const json a = json::parse(b2, nullptr, false);
                if (a.is_array()) for (const auto& m : a) {
                  if (!m.is_object()) continue;
                  const std::string id = str(m, "id"), who = str(m, "from"), at = str(m, "at");
                  if (id.empty() || _stricmp(who.c_str(), from.c_str()) != 0 || g_forwarded.count(id)) continue;
                  g_forwarded.insert(id);
                  if (!g_since.empty() && at >= g_since) g_inbox.push_back({false, who, to_utf8(dm_display_name(who)), str(m, "text")});   // the game shows "[Friend] Name"
                }
              }
            }
            if (!known && !from.empty() && n > 0) {   // someone wrote: their tab appears at the bottom, folded, with the count
              DmChat c; c.user = from; c.name = dm_display_name(from); c.expanded = false; c.unread = n; g_chats.push_back(std::move(c));
              if (g_chats.size() > 4) g_chats.erase(g_chats.begin());
            }
          }
        }
      }
      for (const auto& [user, expanded] : open) if (expanded) load(user, true);   // the open windows read (and mark read)
      // A folded chat with new lines: read them without marking them read, so a party invite in them shows as the
      // invite bar at the top of the page (owner 12-07) before the player opens the chat.
      {
        std::vector<std::string> folded;
        { std::lock_guard<std::mutex> lock(g_mx); for (const auto& c : g_chats) if (!c.expanded && c.unread > 0) folded.push_back(c.user); }
        for (const auto& user : folded) load(user, false);
      }
      dm::paint();
    }
    // The game showed these players' DMs: the same read the open window does (no peek) clears YouGame's unread count,
    // so the launcher's tab and the YouGame page stop counting them (owner 12-06: unread counts in sync). A line that
    // came in between is still given to the game first (the read below would hide it from the next unread poll).
    std::set<std::string> shown;
    { std::lock_guard<std::mutex> lock(g_mx); shown.swap(g_shown_in_game); }
    for (const auto& user : shown) {
      int st = 0; std::string body, why;
      if (!launcher::yougame::site_call("GET", path_of(user) + "?limit=5", "", &st, &body, &why) || st != 200) continue;
      const json a = json::parse(body, nullptr, false);
      std::lock_guard<std::mutex> lock(g_mx);
      if (a.is_array()) for (const auto& m : a) {
        if (!m.is_object()) continue;
        const std::string id = str(m, "id"), who = str(m, "from"), at = str(m, "at");
        if (id.empty() || _stricmp(who.c_str(), user.c_str()) != 0 || g_forwarded.count(id)) continue;
        g_forwarded.insert(id);
        if (g_game_running.load() && !g_since.empty() && at >= g_since) g_inbox.push_back({false, who, to_utf8(dm_display_name(who)), str(m, "text")});
      }
      for (auto& c : g_chats) if (_stricmp(c.user.c_str(), user.c_str()) == 0) c.unread = 0;
      trace("dm: a player's lines read on YouGame after the game showed them (%d)", (int)shown.size());
    }
    if (!shown.empty()) dm::paint();
    std::this_thread::sleep_for(std::chrono::seconds(1));
    ++since;
  }
}
void start() {
  bool no = false;
  if (!g_started.compare_exchange_strong(no, true)) return;
  // Test runs only (MELEE_LAUNCHER_TEST_API_PROBE="GET /path;POST /path {json};..."): which YouGame calls answer on
  // production (the YouGame asks table, 12-06): each call's status and the answer's top-level keys (array sizes), never
  // values (a pass's url stays out of the trace).
  if (const char* list = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_API_PROBE") : nullptr; list && *list)
    std::thread([calls = std::string(list)] {
      std::this_thread::sleep_for(std::chrono::seconds(8));
      size_t at = 0;
      while (at < calls.size()) {
        size_t end = calls.find(';', at); if (end == std::string::npos) end = calls.size();
        const std::string one = calls.substr(at, end - at); at = end + 1;
        const size_t sp = one.find(' '); if (sp == std::string::npos) continue;
        const std::string method = one.substr(0, sp), rest = one.substr(sp + 1);
        const size_t sp2 = rest.find(' ');
        const std::string path = rest.substr(0, sp2), body = sp2 == std::string::npos ? std::string() : rest.substr(sp2 + 1);
        int st = 0; std::string out, why;
        launcher::yougame::site_call(method, path, body, &st, &out, &why);
        std::string keys;
        const json j = json::parse(out, nullptr, false);
        if (j.is_object()) for (auto it = j.begin(); it != j.end(); ++it)
          keys += it.key() + (it->is_array() ? "[" + std::to_string(it->size()) + "]" : it->is_string() && (it.key() == "error" || it.key() == "code") ? "=" + it->get<std::string>() : std::string()) + " ";
        else if (j.is_array()) keys = "array[" + std::to_string(j.size()) + "]";
        const std::string line = "api probe: " + method + " " + path + " -> " + std::to_string(st) + " " + keys + (why.empty() ? std::string() : " (" + why + ")");
        if (FILE* f = std::fopen("yglobby-trace.log", "a")) { std::fputs(line.c_str(), f); std::fputc(10, f); std::fclose(f); }
      }
    }).detach();
  // Test runs only (MELEE_LAUNCHER_TEST_DM_PROBE=<user>): the chat calls' status codes and counts in the trace,
  // never a message's text, and nothing sent.
  if (const char* who = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_DM_PROBE") : nullptr; who && *who)
    std::thread([user = std::string(who)] {
      std::this_thread::sleep_for(std::chrono::seconds(3));
      int st = 0; std::string body, why;
      const bool ok = launcher::yougame::site_call("GET", "/api/chats/unread", "", &st, &body, &why);
      const json u = json::parse(body, nullptr, false);
      trace("dm probe: unread ok %d status %d total %d", ok, st, u.is_object() ? u.value("total", -1) : -2);
      body.clear();
      const bool ok2 = launcher::yougame::site_call("GET", path_of(user) + "?limit=5&peek=1", "", &st, &body, &why);
      const json a = json::parse(body, nullptr, false);
      trace("dm probe: messages ok %d status %d count %d", ok2, st, a.is_array() ? (int)a.size() : -1);
      if (!ok || !ok2) trace("dm probe: signed out or no answer (%d)", (int)why.size());
    }).detach();
  std::thread(worker).detach();
}
}  // namespace dm

std::vector<DmChat> dm_chats() {
  // Test runs only (MELEE_LAUNCHER_TEST_DM=1): two sample chats for the hidden layout captures; no YouGame calls.
  static const bool test = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_DM");
  if (test) {
    static bool filled = false;
    std::lock_guard<std::mutex> lock(dm::g_mx);
    if (!filled) {
      filled = true;
      DmChat a; a.user = "seimi"; a.name = L"Seimi"; a.code = L"SEIM#123"; a.main = 1;
      for (auto [t, mine] : std::initializer_list<std::pair<const char*, bool>>{{"you on?", false}, {"ya one sec, queueing doubles", true},
                                                                               {"bet. luna's room has 2 spots", false}, {"omw", true}, {"lol 😂😂 :fox: was cracked", false}, {"🔥🔥", true}, {":walter: :bailey: lets go", false}, {"Join my party in Melee Unlocked (party code mfseimi0001)", false}}) {
        DmMessage m; m.text = t; m.mine = mine; a.messages.push_back(m);
      }
      DmChat b; b.user = "kirbo"; b.name = L"Kirbo"; b.code = L"KIRB#42"; b.expanded = false; b.unread = 2;
      if (const char* st = std::getenv("MELEE_LAUNCHER_TEST_DM"); st && st[0] == '3') {
        SYSTEMTIME t{}; GetSystemTime(&t);
        char stamp[40];
        std::snprintf(stamp, sizeof stamp, "%04u-%02u-%02uT%02u:%02u:%02u.001Z",
                      unsigned(t.wYear), unsigned(t.wMonth), unsigned(t.wDay),
                      unsigned(t.wHour), unsigned(t.wMinute), unsigned(t.wSecond));
        a.messages.back().at = stamp;
        b.messages.push_back({"kirbo", "Join my party in Melee Unlocked (party code mfkirbo0001)", stamp, false});
        b.messages.back().at.replace(20, 3, "002");  // newest, even though its chat is second
      }
      dm::g_chats = {a, b};
      if (const char* st = std::getenv("MELEE_LAUNCHER_TEST_DM"); st && st[0] == '2') dm::g_style.store(1);
    }
    return dm::g_chats;
  }
  dm::start(); std::lock_guard<std::mutex> lock(dm::g_mx); return dm::g_chats;
}
void dm_open(const std::string& user, const std::wstring& name, const std::wstring& code, int main, const std::string& avatar) {
  if (user.empty()) return;
  dm::start();
  {
    std::lock_guard<std::mutex> lock(dm::g_mx);
    bool found = false;
    for (auto& c : dm::g_chats) if (_stricmp(c.user.c_str(), user.c_str()) == 0) {
      found = true; c.expanded = true; c.unread = 0; c.loading = true;
      if (!name.empty()) c.name = name;
      if (!code.empty()) c.code = code;
      if (main >= 0) c.main = main;
      if (!avatar.empty()) c.avatar = avatar;
    }
    if (!found) {
      DmChat c; c.user = user; c.name = name.empty() ? wide(user) : name; c.code = code; c.main = main; c.avatar = avatar; c.loading = true;
      dm::g_chats.push_back(std::move(c));
      if (dm::g_chats.size() > 4) dm::g_chats.erase(dm::g_chats.begin());   // four chats at most along the bottom
    }
  }
  std::thread([user] { dm::load(user, true); dm::paint(); }).detach();
}
void dm_close(const std::string& user) {
  std::lock_guard<std::mutex> lock(dm::g_mx);
  dm::g_chats.erase(std::remove_if(dm::g_chats.begin(), dm::g_chats.end(), [&](const DmChat& c) { return c.user == user; }), dm::g_chats.end());
}
void dm_toggle(const std::string& user) {
  bool now_open = false;
  {
    std::lock_guard<std::mutex> lock(dm::g_mx);
    for (auto& c : dm::g_chats) if (c.user == user) { c.expanded = !c.expanded; now_open = c.expanded; if (now_open) { c.unread = 0; c.loading = true; } }
  }
  if (now_open) std::thread([user] { dm::load(user, true); dm::paint(); }).detach();
}
#ifdef __APPLE__
void dm_send(const std::string& user, const std::wstring& text) { dm_send_checked(user, text, {}); }
void dm_send_checked(const std::string& user, const std::wstring& text, std::function<void(bool)> complete) {
#else
void dm_send(const std::string& user, const std::wstring& text) {
#endif
  std::string utf8;
  {
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (n > 0) { utf8.resize(n); WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), utf8.data(), n, nullptr, nullptr); }
  }
#ifdef __APPLE__
  // Do not put an undelivered DM or Join card in the conversation.
  if (utf8.empty() || utf8.size() > 2000) { if (complete) complete(false); return; }
  std::thread([user, utf8, complete] {
#else
  if (utf8.empty() || utf8.size() > 2000) return;
  {   // shown at once; YouGame's answer replaces the list
    std::lock_guard<std::mutex> lock(dm::g_mx);
    for (auto& c : dm::g_chats) if (c.user == user) { DmMessage m; m.text = utf8; m.mine = true; c.messages.push_back(m); }
  }
  dm::paint();
  std::thread([user, utf8] {
#endif
    int status = 0; std::string body, why;
    const bool ok = launcher::yougame::site_call("POST", dm::path_of(user), json{{"text", utf8}}.dump(), &status, &body, &why);
#ifdef __APPLE__
    const auto reply = json::parse(body, nullptr, false);
    const bool sent = ok && status >= 200 && status < 300 && !friend_reply::declined(reply) &&
                      (body.empty() || !reply.is_discarded());
    if (complete) complete(sent);
    if (sent) dm::load(user, true);
#else
    if (ok && status >= 200 && status < 300) dm::load(user, true);
#endif
    else { std::lock_guard<std::mutex> lock(dm::g_mx); for (auto& c : dm::g_chats) if (c.user == user) c.note = dm::refusal(ok ? status : 0, body, why); }
    dm::paint();
  }).detach();
}
namespace pubchat {
std::mutex g_mx;
PublicChat g_chat;
std::set<std::string> g_ids;
std::deque<std::string> g_id_order;
std::string g_newer;
std::string g_older;          // YouGame's cursor for the page before the oldest line kept
bool g_older_known = false, g_older_busy = false;
long long g_game_from = 0;   // public lines at or after this time (ms) go to the game; 0 the game has not asked yet
std::atomic<bool> g_started{false};
std::wstring refusal(int status, const std::string& body) {
  const json a = json::parse(body, nullptr, false);
  if (status == 401 || str(a, "code") == "sign_in") return L"Sign in to YouGame to chat.";
  if (const auto msg = launcher::friend_reply::detail(a); !msg.empty()) return wide(msg);
  if (status == 429) return L"Chat is busy. Wait a moment and try again.";
  return status ? L"YouGame didn't take that message." : L"No connection to YouGame.";
}
long long timestamp(const json& entry) {
  const auto it = entry.find("at");
  if (it == entry.end()) return 0;
  constexpr long long max_epoch = 253402300799999LL;
  if (it->is_number_unsigned()) {
    const auto n = it->get<uint64_t>(); return n <= max_epoch ? (long long)n : 0;
  }
  if (it->is_number_integer()) {
    const auto n = it->get<long long>(); return n > 0 && n <= max_epoch ? n : 0;
  }
  if (!it->is_string()) return 0;
  const auto& s = it->get_ref<const std::string&>();
  if (s.empty() || s.size() > 32) return 0;
  if (s.size() <= 15 && s.find_first_not_of("0123456789") == std::string::npos) {
    const auto n = std::stoll(s); return n <= max_epoch ? n : 0;
  }
  if (s.size() < 20 || s.back() != 'Z' || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':') return 0;
  if (s.size() > 20 && (s.size() < 22 || s[19] != '.' || s.find_first_not_of("0123456789", 20) != s.size()-1)) return 0;
  const auto number = [&s](int at, int count) {
    int n = 0;
    for (int i = at; i < at + count; ++i) { if (s[i] < '0' || s[i] > '9') return -1; n = n * 10 + s[i] - '0'; }
    return n;
  };
  const int yr = number(0,4), mo = number(5,2), day = number(8,2), hr = number(11,2), min = number(14,2), sec = number(17,2);
  if (yr < 1970 || mo < 1 || mo > 12 || day < 1 || day > 31 || hr < 0 || hr > 23 || min < 0 || min > 59 || sec < 0 || sec > 59) return 0;
  std::tm t{}; t.tm_year = yr - 1900; t.tm_mon = mo - 1; t.tm_mday = day; t.tm_hour = hr; t.tm_min = min; t.tm_sec = sec;
  const auto unix_sec = _mkgmtime64(&t);
  return t.tm_mday == day && unix_sec > 0 ? unix_sec : 0;
}
void take(const json& j, bool older_page = false) {
  if (!j.is_object() || !j.count("messages") || !j["messages"].is_array()) return;
  std::lock_guard<std::mutex> lock(g_mx);
  g_chat.loaded = true;
  if (older_page || !g_older_known) {   // the first page and each older page say what is before them
    g_older_known = true;
    const auto o = j.find("older");
    g_older = o == j.end() || o->is_null() ? std::string() : o->is_string() ? o->get<std::string>() : o->dump();
    if (g_older.size() > 128) g_older.clear();
    g_chat.more = !g_older.empty();
  }
  if (const auto cursor = j.find("newer"); cursor != j.end()) {
    if (cursor->is_string() && cursor->get_ref<const std::string&>().size() <= 128) g_newer = cursor->get<std::string>();
    else if (cursor->is_number_integer()) g_newer = cursor->dump();
  }
  for (const auto& m : j["messages"]) {
    if (!m.is_object()) continue;
    const std::string id = str(m, "id");
    const std::string body = str(m, "body");
    if (id.empty() || id.size() > 128 || body.empty() || body.size() > 2000 || g_ids.count(id)) continue;
    g_ids.insert(id);
    g_id_order.push_back(id);
    if (g_id_order.size() > 1024) { g_ids.erase(g_id_order.front()); g_id_order.pop_front(); }
    PublicLine l; l.id = id; l.body = wide(body); l.mine = launcher::room_snapshot::bool_value(m, "mine");
    l.from = wide(str(m, "from"));
    l.sender = wide(str(m, "username"));
    if (l.sender.empty()) l.sender = l.from;
    const int main = launcher::room_snapshot::int_value(m, "main", -1);
    if (main >= 0 && main < 26) l.main = main;
    std::wstring n = wide(str(m, "name").empty() ? str(m, "username") : str(m, "name"));
    if (const size_t h = n.find(L'#'); h != std::wstring::npos && h > 0) n.resize(h);
    l.name = n.empty() ? L"Player" : n;
    l.at = timestamp(m);
    // owner 12-06, one chat: what others say in public reaches the game while it runs (its own lines are already there)
    const auto millis = l.at > 0 && l.at < 100000000000LL ? l.at * 1000 : l.at;
    if (!l.mine && g_game_from && (g_game_running.load() || GetTickCount64() - dm::g_last_ask.load() < 10000) && (millis == 0 || millis >= g_game_from)) {
      std::lock_guard<std::mutex> dl(dm::g_mx);
      if (dm::g_inbox.size() < 200) dm::g_inbox.push_back({true, str(m, "from"), to_utf8(l.name), str(m, "body")});
    }
    g_chat.lines.push_back(std::move(l));
  }
  // Oldest first, by time (owner 12-09: lines from other days showed out of order). A line without a time reads as now.
  const auto ms = [](const PublicLine& l) { return l.at <= 0 ? LLONG_MAX : l.at < 100000000000LL ? l.at * 1000 : l.at; };
  std::stable_sort(g_chat.lines.begin(), g_chat.lines.end(), [&](const PublicLine& a, const PublicLine& b) { return ms(a) < ms(b); });
  // Owner 12-11 ("scroll chat up basically infinitely"): the whole history this session has seen, not the last 200.
  if (g_chat.lines.size() > 20000) g_chat.lines.erase(g_chat.lines.begin(), g_chat.lines.end() - 20000);
}
void start() {
  if (g_started.exchange(true)) return;
  std::thread([] {
    for (;;) {
      int wait = 5;
      std::string path = std::string("/api/games/") + kSlug + "/chat";
      { std::lock_guard<std::mutex> lock(g_mx); if (!g_newer.empty()) path += "?after=" + device::form_part(g_newer); }
      std::string body;
      int st = launcher::yougame::site_get(path, &body);
      if (st != 200) { body.clear(); st = launcher::yougame::site_public_get(path, &body); }
      const json j = json::parse(body, nullptr, false);
      if (st == 200) take(j);
      if (st == 200) wait = std::clamp(launcher::room_snapshot::int_value(j, "wait", 5), 2, 60);
      { std::lock_guard<std::mutex> lock(g_mx); g_chat.signed_in = launcher::yougame::account().signed_in; }
      trace("public chat: read status %d", st);
      publish_view();
      std::this_thread::sleep_for(std::chrono::seconds(wait));
    }
  }).detach();
}
}  // namespace pubchat
PublicChat public_chat() { pubchat::start(); std::lock_guard<std::mutex> lock(pubchat::g_mx); return pubchat::g_chat; }
void public_chat_more() {
  std::string cursor;
  { std::lock_guard<std::mutex> lock(pubchat::g_mx);
    if (pubchat::g_older.empty() || pubchat::g_older_busy) return;
    pubchat::g_older_busy = true; cursor = pubchat::g_older; }
  std::thread([cursor] {
    const std::string path = std::string("/api/games/") + kSlug + "/chat?before=" + device::form_part(cursor);
    std::string body;
    int st = launcher::yougame::site_get(path, &body);
    if (st != 200) { body.clear(); st = launcher::yougame::site_public_get(path, &body); }
    const json j = json::parse(body, nullptr, false);
    if (st == 200) pubchat::take(j, true);
    { std::lock_guard<std::mutex> lock(pubchat::g_mx); pubchat::g_older_busy = false; if (st != 200) pubchat::g_older.clear(); }
    trace("public chat: older page status %d", st);
    publish_view();
  }).detach();
}
void public_chat_send(const std::wstring& text, const std::string& reply_to) {
  std::string utf8 = to_utf8(text);
  const auto first = utf8.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return;
  utf8 = utf8.substr(first, utf8.find_last_not_of(" \t\r\n") - first + 1);
  if (utf8.empty() || utf8.size() > 2000) return;
  std::thread([utf8, reply_to] {
    int status = 0; std::string body, why;
    const bool ok = launcher::yougame::site_call("POST", std::string("/api/games/") + kSlug + "/chat", json{{"body", utf8}}.dump(), &status, &body, &why);
    trace("public chat: send status %d", status);
    const auto a = json::parse(body, nullptr, false);
    if (ok && status >= 200 && status < 300 && !launcher::friend_reply::declined(a) && (body.empty() || !a.is_discarded())) {
      { std::lock_guard<std::mutex> lock(pubchat::g_mx); pubchat::g_chat.note.clear(); }
      const json* sent = a.is_object() && a.count("id") ? &a : a.is_object() && a.count("message") && a["message"].is_object() ? &a["message"] : nullptr;
      if (sent) pubchat::take(json{{"messages", json::array({*sent})}});
      // A reply: its link to the parent goes to the world once YouGame has given the new line its id.
      if (sent && !reply_to.empty() && reply_to.size() <= 64) {
        const json& idv = (*sent)["id"];
        const std::string nid = idv.is_string() ? idv.get<std::string>() : idv.is_number_integer() ? idv.dump() : std::string();
        if (!nid.empty() && nid.size() <= 64) {
          std::lock_guard<std::mutex> lock(g_mains_mx);
          g_reply_ops.push_back({nid, reply_to});
          g_replies[nid] = {lower(!g_my_username.empty() ? g_my_username : launcher::yougame::account().code), reply_to, (long long)world_now()};
        }
      }
    } else { std::lock_guard<std::mutex> lock(pubchat::g_mx); pubchat::g_chat.note = pubchat::refusal(ok ? status : 0, body); }
    publish_view();
  }).detach();
}
void public_chat_delete(const std::string& id) {
  if (id.empty() || id.size() > 128 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos) return;
  std::thread([id] {
    int status = 0; std::string body, why;
    const bool ok = launcher::yougame::site_call("DELETE", std::string("/api/games/") + kSlug + "/chat?message=" + id, "", &status, &body, &why);
    trace("public chat: delete status %d", status);
    {
      std::lock_guard<std::mutex> lock(pubchat::g_mx);
      if (ok && status >= 200 && status < 300) {
        auto& v = pubchat::g_chat.lines;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const PublicLine& l) { return l.id == id; }), v.end());
        pubchat::g_chat.note.clear();
      } else pubchat::g_chat.note = pubchat::refusal(ok ? status : 0, body);
    }
    publish_view();
  }).detach();
}
std::vector<GameInboxLine> dm_take_inbox() {
  dm::start();
  dm::g_last_ask.store(GetTickCount64());
  pubchat::start();
  bool first;
  { std::lock_guard<std::mutex> lock(dm::g_mx); first = dm::g_since.empty(); }
  // The game's first ask (each time a game starts): the last public lines the launcher's Chat shows go to the game
  // too, so the chat under its panel starts the same (owner 12-11, "the same info in game and launcher"); after that
  // only new lines go.
  std::vector<GameInboxLine> recent;
  {
    std::lock_guard<std::mutex> lock(pubchat::g_mx);
    if (first || !pubchat::g_game_from) pubchat::g_game_from = (long long)world_now() * 1000 - 2000;
    if (first) {
      const auto& lines = pubchat::g_chat.lines;
      for (size_t i = lines.size() > 5 ? lines.size() - 5 : 0; i < lines.size(); ++i)
        recent.push_back({true, to_utf8(!lines[i].from.empty() ? lines[i].from : lines[i].sender.empty() ? lines[i].name : lines[i].sender), to_utf8(lines[i].name), to_utf8(lines[i].body)});
    }
  }
  std::lock_guard<std::mutex> lock(dm::g_mx);
  if (first) {   // public lines queued before this game asked are in `recent` already
    dm::g_inbox.erase(std::remove_if(dm::g_inbox.begin(), dm::g_inbox.end(), [](const GameInboxLine& l) { return l.pub; }), dm::g_inbox.end());
    dm::g_inbox.insert(dm::g_inbox.begin(), recent.begin(), recent.end());
  }
  if (dm::g_since.empty()) {   // the game's first ask: only what comes from now on
    SYSTEMTIME t; GetSystemTime(&t); char b[32];
    std::snprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    dm::g_since = b;
  }
  for (const auto& l : dm::g_inbox) if (!l.pub && !l.user.empty()) {
    dm::g_shown_in_game.insert(l.user);
    for (auto& c : dm::g_chats) if (_stricmp(c.user.c_str(), l.user.c_str()) == 0) c.unread = 0;
  }
  if (!dm::g_shown_in_game.empty()) dm::paint();
  return std::exchange(dm::g_inbox, {});
}
int dm_style() { return dm::g_style.load(); }
void set_dm_style(int style) { dm::g_style.store(style == 1 ? 1 : 0); }

}  // namespace launcher::yglobby
