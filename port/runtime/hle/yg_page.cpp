// SPDX-License-Identifier: GPL-2.0-or-later
#include "yg_page.h"
#include "yg_carousel.h"
#include "chat.h"
#include "native_practice.h"
#include "../../app/launcher_room_directory.h"
#include "slippi_online.h"
#include "yougame_link.h"
#include "../abi/mu_yg_menu_layout.h"
#include "../host/host.h"
#include "../host/lobby_beta.h"
#include "../host/test_env.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <atomic>
#include <cmath>
#include <chrono>
#include <mutex>
#include <thread>

namespace yg_page {
namespace {
std::mutex g_mx;
yg_panel::Model g_model;
yg_panel::Image g_img[3];
yg_panel::Image g_join;   // the Melee style's Join box over the panel (picture 5)
uint32_t g_serial = 0;
std::string g_view;                 // the last muLobbyView answer
std::string g_chat_key;             // what the chat lines were when the images were made
bool g_dirty = true;
bool g_list_dirty = false;          // only the players list changed (its cursor): only it is drawn again
uint32_t g_list_serial = 1;
std::atomic<bool> g_worker{false};
yg_carousel::Spring g_spin;
uint32_t g_car_serial = 0;
yg_panel::Image g_car;
yg_panel::Image g_list;              // NC3's list, while open
std::atomic<int64_t> g_asked_ms{0};
std::string g_join_typed;             // Enter on the Join bar: what to join (taken by join_typed)
int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The model as the panel has it (tests: MELEE_TEST_LOBBY_DUMP), one tab-separated line per item.
std::string model_text(const yg_panel::Model& m) {
  std::string s = "online\t" + std::to_string(m.online) + "\tknown\t" + std::to_string(m.known ? 1 : 0) + "\tparty_size\t" + std::to_string(m.party_size) + "\n";
  for (const auto& f : m.friends)
    s += "friend\t" + f.name + "\t" + f.where + "\t" + std::to_string(f.in_match ? 1 : 0) + "\t" + f.code + "\t" + f.room + "\t" + std::to_string(f.main) + "\n";
  for (const auto& r : m.rooms)
    s += "room\t" + r.name + "\t" + r.code + "\t" + r.host + "\t" + std::to_string(r.players) + "\t" + std::to_string(r.size) + "\t" + r.card_line +
         "\t" + std::to_string(r.by_friend ? 1 : 0) + "\t" + std::to_string(r.in_game ? 1 : 0) + "\t" + std::to_string(r.supported ? 1 : 0) + "\n";
  for (const auto& p : m.party) s += "party\t" + p.name + "\t" + std::to_string(p.invited ? 1 : 0) + "\t" + std::to_string(p.main) + "\n";
  for (const auto& p : m.players) s += "player\t" + p.name + "\t" + p.where + "\t" + std::to_string(p.is_friend ? 1 : 0) + "\n";
  return s;
}
std::string friend_key(const yg_panel::Friend& f) { return f.code.empty() ? "name:" + f.name : "code:" + f.code; }

void apply_view(const std::string& view) {
  std::vector<std::string> before, after;
  for (const auto& f : g_model.friends) before.push_back(friend_key(f));
  const int old_front = yg_panel::carousel_front(g_model);
  const int old_target = yg_carousel::front((int)before.size(), g_spin.target);
  yg_panel::read_view(view, &g_model);

  // Presence refreshes can sort the same friends differently. Keep the ring order
  // for existing cards, then append newcomers in service order.
  auto& friends = g_model.friends;
  for (const auto& f : friends) after.push_back(friend_key(f));
  if (before != after) {
    size_t kept = 0;
    for (const auto& key : before) {
      const auto first = after.begin() + kept;
      const auto match = std::find(first, after.end(), key);
      if (match == after.end()) continue;
      const size_t i = match - after.begin();
      std::rotate(first, match, match + 1);
      std::rotate(friends.begin() + kept, friends.begin() + i, friends.begin() + i + 1);
      ++kept;
    }
    if (before == after) return;  // A data-only update must not stop a turn in flight.
    const auto new_index = [&](int previous) {
      if (previous < 0) return -1;
      const auto it = std::find(after.begin(), after.end(), before[previous]);
      return it == after.end() ? -1 : (int)(it - after.begin());
    };
    g_spin.rebase((int)before.size(), (int)after.size(), old_front, new_index(old_front), new_index(old_target), g_model.spin);
  }
}

void worker() {
  int last_log = -1;
  while (now_ms() - g_asked_ms.load() < 5000) {
    // Hidden runs: MELEE_TEST_LOBBY_VIEW=<file> answers in the launcher's place (the same JSON muLobbyView gives).
    std::string view;
    if (const char* f = host::test_env::getenv("MELEE_TEST_LOBBY_VIEW"); f && *f) {
      std::ifstream in(f); view.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    } else view = yougame::lobby_view_json();
    {
      std::lock_guard<std::mutex> lock(g_mx);
      if (!view.empty() && view != g_view) { g_view = view; apply_view(view); g_dirty = true; test_dump("view.json", view); test_dump("model.txt", model_text(g_model)); }
      const int rooms = (int)g_model.rooms.size();
      static int last_known = -1;
      if ((int)g_model.known != last_known) { last_known = (int)g_model.known; host::log("yougame page (beta): the launcher's lobby is %s", g_model.known ? "live" : "not known yet"); }
      if (rooms != last_log) { host::log("yougame page (beta): the launcher's lobby: %d online, %zu friends, %d rooms", g_model.online, g_model.friends.size(), rooms); last_log = rooms; }
    }
    for (int i = 0; i < 30 && now_ms() - g_asked_ms.load() < 5000; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  g_worker = false;
}
// The game's chat lines (oldest first) as the panel shows them, and a key that changes when they do.
std::vector<yg_panel::ChatLine> chat_lines(std::string* key) {
  std::vector<yg_panel::ChatLine> out;
  const chat::View v = chat::view();
  for (const auto& l : v.lines) {
    yg_panel::ChatLine c;
    // YouGame's public chat is "[All]", as the launcher's Chat box and the NF4 mockup say it ("[Public]" ran out of
    // its place: "[Publi..", 12-11 picture)
    c.tag = l.system ? "Note" : l.dm ? l.dm_with : l.pub ? "All" : l.party ? "Party" : l.team ? "Team" : "All";
    c.channel = l.system ? 0 : l.team ? 1 : 0;
    c.name = l.system ? std::string() : l.name;
    c.text = l.text;
    out.push_back(c);
    *key += c.tag + c.name + ":" + c.text + "\n";
  }
  return out;
}
}  // namespace

bool on() { return host::lobby_beta(); }
void test_dump(const char* name, const std::string& text) {
  const char* dir = host::test_env::getenv("MELEE_TEST_LOBBY_DUMP");
  if (!dir || !*dir || !name) return;
  const std::string path = std::string(dir) + "/" + name, part = path + ".part";
  { std::ofstream out(part, std::ios::binary | std::ios::trunc); out << text; }
  std::remove(path.c_str());
  std::rename(part.c_str(), path.c_str());
}

uint32_t poll(bool main_menu) {
  if (!on()) return 0;
  chat::set_lobby_page(true);
  g_asked_ms = now_ms();
  if (!g_worker.exchange(true)) std::thread(worker).detach();
  std::string key;
  std::vector<yg_panel::ChatLine> lines = chat_lines(&key);
  // The main menu's panel is the chat there: the line being typed shows in it, never in a box of its own (owner 12-11).
  bool typing_on = false; std::string typing;
  // Owner 12-11 (Online Play page screenshot): the panel is the chat wherever it shows, not only on the main menu.
  {
    chat::note_inline_panel();
    const chat::View cv = chat::view();
    for (const auto& t : cv.typers)
      if (t.open && !t.capture && !t.join_capture) { typing_on = true; typing = t.text; break; }
  }
  const bool can_chat = chat::hud_shows(chat::kHudChat) &&
                        (chat::available() || host::test_env::getenv("MELEE_TEST_LOBBY_VIEW") != nullptr);
  std::lock_guard<std::mutex> lock(g_mx);
  if (key != g_chat_key) { g_chat_key = key; g_model.chat = std::move(lines); g_dirty = true; test_dump("panel_chat.txt", key); }
  if (const std::string locked = yougame::locked_room(); locked != g_model.join_password_room) {   // the Join box asks for it
    g_model.join_password_room = locked; g_dirty = true;
  }
  // The launcher chat connection can arrive after the first panel image and before any message.
  if (g_model.typing_on != typing_on || g_model.typing != typing) { g_model.typing_on = typing_on; g_model.typing = typing; g_dirty = true; }
  if (g_model.show_chat != can_chat || g_model.main_menu != main_menu) {
    g_model.show_chat = can_chat; g_model.main_menu = main_menu; g_dirty = true;
  }
  {   // a HUD switch changed in Settings: the pictures again
    const int hud = (chat::hud_shows(chat::kHudPanel) ? 1 : 0) | (chat::hud_shows(chat::kHudPlayers) ? 2 : 0) | (chat::hud_shows(chat::kHudParty) ? 4 : 0) |
                    (chat::hud_shows(chat::kHudCards) ? 8 : 0) | (chat::hud_shows(chat::kHudChat) ? 16 : 0) | (chat::settings().face_plates ? 32 : 0) | (chat::settings().panel_skin << 6) | (chat::settings().room_seats ? 512 : 0);
    static int last = -1;
    if (hud != last) { last = hud; g_dirty = true; }
  }
  {   // The Join bar shares its draft between PC input and the controller's mini keyboard.
    if (g_model.area == 5) {
      static bool test_typed = false;   // hidden runs: MELEE_TEST_JOIN_TYPE, a code typed into the box and Enter
      if (const char* t = host::test_env::getenv("MELEE_TEST_JOIN_TYPE"); t && *t && !test_typed) {
        test_typed = true; chat::capture_open(t);
        host::log("yougame page (beta): test typed \"%s\" into the Join box", t);
      }
      const std::string typed = chat::capture_text();
      if (test_typed && !typed.empty() && host::test_env::getenv("MELEE_TEST_JOIN_TYPE") && g_join_typed.empty()) {
        static bool entered = false;
        if (!entered) { entered = true; g_model.join_text = typed; g_join_typed = typed; }
      }
      if (typed != g_model.join_text) { g_model.join_text = typed; g_dirty = true; }
      std::string done;
      const int ev = chat::capture_event(&done);
      if (ev == 1 && !done.empty()) {
        g_join_typed = done;   // joined outside this lock (the poll's caller)
        chat::capture_open(done);
      } else if (ev == 1) chat::capture_open(std::string());
      else if (ev == 2) { g_model.area = 0; g_model.focus = -1; g_dirty = true; }
      else if (ev == 4) chat::capture_open(done);   // B dismisses the modal, without navigating away
      else if (ev == 3) {
        const int rooms = (int)yg_panel::tab_rooms(g_model).size();
        if (rooms > 0) { g_model.area = 2; g_model.focus = 0; } else chat::capture_open(g_model.join_text);
        g_dirty = true;
      }
    }
  }
  if (g_list_dirty && !g_dirty) {
    g_list_dirty = false;
    g_list = yg_panel::players_list(g_model);
    if (++g_list_serial == 0) g_list_serial = 1;
  }
  if (g_dirty) {
    g_dirty = false;
    g_list_dirty = false;
    if (++g_list_serial == 0) g_list_serial = 1;
    // Settings > Online > Online HUD: a hidden piece is no picture (the page then shows as without the beta)
    g_model.show_cards = chat::hud_shows(chat::kHudCards);
    g_model.plates = chat::settings().face_plates;
    g_model.seats_look = chat::settings().room_seats;
    g_model.skin = chat::settings().panel_skin == 1 ? 1 : 0;
    g_model.layout = chat::settings().panel_skin == 2 ? 1 : 0;   // the YouGame style (OJ1F)
    g_img[0] = chat::hud_shows(chat::kHudPanel) ? yg_panel::panel(g_model) : yg_panel::Image{};
    g_img[1] = chat::hud_shows(chat::kHudPlayers) ? yg_panel::top_line(g_model) : yg_panel::Image{};
    g_img[2] = !chat::hud_shows(chat::kHudParty) || g_model.layout == 1 ? yg_panel::Image{} : yg_panel::party_chip(g_model);   // OJ1F has no party chip
    g_join = chat::hud_shows(chat::kHudPanel) && g_model.layout == 0 ? yg_panel::join_strip(g_model) : yg_panel::Image{};
    g_car = chat::hud_shows(chat::kHudPanel) ? yg_panel::carousel(g_model) : yg_panel::Image{};
    if (++g_car_serial == 0) g_car_serial = 1;
    g_list = yg_panel::players_list(g_model);   // NC3, while open
    if (++g_serial == 0) g_serial = 1;
  }
  // The carousel's spring (critically damped, a 60 Hz step): a turn glides and settles on a friend.
  if (yg_panel::carousel_on(g_model) && g_spin.advance(g_model.spin, (int)g_model.friends.size())) {
    g_car = chat::hud_shows(chat::kHudPanel) ? yg_panel::carousel(g_model) : yg_panel::Image{};
    if (++g_car_serial == 0) g_car_serial = 1;
  }
  return g_serial;
}
uint32_t carousel_serial() { std::lock_guard<std::mutex> lock(g_mx); return g_car.gx.empty() ? 0 : g_car_serial; }
int area() { std::lock_guard<std::mutex> lock(g_mx); return g_model.area; }
int panel_enter() {
  std::lock_guard<std::mutex> lock(g_mx);
  const int rooms = (int)yg_panel::tab_rooms(g_model).size();
  if (g_model.layout == 1) {   // the YouGame style: the lobbies, else the Join bar
    g_model.area = rooms > 0 ? 2 : 5; g_model.focus = rooms > 0 ? 0 : -1;
    if (g_model.area == 5) chat::capture_open(g_model.join_text);
    g_dirty = true;
    return g_model.area;
  }
  // Owner 12-17 ("I can't highlight the Join button with the controller"): a room shown in the chat's Join card is
  // where the panel lands first, on that room, so A joins it.
  {
    const int card = yg_panel::join_card_room(g_model);
    const std::vector<int> list = yg_panel::tab_rooms(g_model);
    for (int i = 0; card >= 0 && i < (int)list.size(); ++i)
      if (list[i] == card) { g_model.area = 2; g_model.focus = i; g_dirty = true; return g_model.area; }
  }
  // owner 12-05: Right lands in the panel: friends, else rooms, else its Join box (never the players-online line)
  g_model.area = !g_model.friends.empty() ? 1 : rooms > 0 ? 2 : 5;
  g_model.focus = g_model.area == 2 ? 0 : -1;
  if (g_model.area == 5) chat::capture_open(g_model.join_text);
  g_dirty = true;
  return g_model.area;
}
int panel_up() {
  std::lock_guard<std::mutex> lock(g_mx);
  if (g_model.layout == 1) {   // the YouGame style: above the first lobby is the Join bar
    if (g_model.area == 2 && g_model.focus > 0) --g_model.focus;
    else if (g_model.area == 2) { g_model.area = 5; g_model.focus = -1; chat::capture_open(g_model.join_text); }
    g_dirty = true;
    return g_model.area;
  }
  if (g_model.area == 3) { if (g_model.pick > 0) --g_model.pick; g_list_dirty = true; return g_model.area; }
  // the Melee style: over the friends is the Join box (owner 12-04), over it the players-online line
  if (g_model.area == 5) { chat::capture_close(); g_model.area = 4; g_dirty = true; return g_model.area; }
  if (g_model.area == 2 && g_model.focus == -2 && !g_model.friends.empty()) { g_model.area = 1; g_model.focus = -1; g_dirty = true; return g_model.area; }
  if (g_model.area == 1 || (g_model.area == 2 && g_model.focus <= 0 && g_model.friends.empty())) {
    g_model.area = 5; g_model.focus = -1; chat::capture_open(g_model.join_text); g_dirty = true; return g_model.area;
  }
  if (g_model.area == 2 && g_model.focus > 0) --g_model.focus;
  else if (g_model.area == 2 && !g_model.friends.empty()) { g_model.area = 1; g_model.focus = -1; }
  g_dirty = true;
  return g_model.area;
}
int panel_down() {
  std::lock_guard<std::mutex> lock(g_mx);
  const int rooms = (int)yg_panel::tab_rooms(g_model).size();
  if (g_model.layout == 1) {
    if (g_model.area == 5 && rooms > 0) { chat::capture_close(); g_model.area = 2; g_model.focus = 0; }
    else if (g_model.area == 2 && g_model.focus + 1 < rooms) ++g_model.focus;
    g_dirty = true;
    return g_model.area;
  }
  if (g_model.area == 3) { if (g_model.pick + 1 < (int)g_model.players.size()) ++g_model.pick; g_list_dirty = true; return g_model.area; }
  if (g_model.area == 4) { g_model.area = 5; g_model.focus = -1; chat::capture_open(g_model.join_text); g_dirty = true; return g_model.area; }
  if (g_model.area == 5) {
    chat::capture_close();
    g_model.area = g_model.friends.empty() ? 2 : 1; g_model.focus = g_model.area == 2 ? (rooms > 0 ? 0 : -2) : -1;
    if (g_model.area == 5) chat::capture_open(g_model.join_text);
    g_dirty = true; return g_model.area;
  }
  if (g_model.area == 1) { g_model.area = 2; g_model.focus = rooms > 0 ? 0 : -2; }
  else if (g_model.area == 2 && g_model.focus + 1 < rooms) ++g_model.focus;
  g_dirty = true;
  return g_model.area;
}
bool panel_turn(int step) {
  std::lock_guard<std::mutex> lock(g_mx);
  const int n = (int)g_model.friends.size();
  if (g_model.area != 1 || n == 0) return false;
  if (n == 1) return step >= 0;   // solo face stays put; Left returns to the menu's rows
  if (yg_panel::carousel_on(g_model)) g_spin.turn(step);
  else {   // two faces remain visible at all times; wrap the outline without duplicating either one
    g_spin.snap((float)yg_carousel::wrap(yg_panel::carousel_front(g_model) + step, n), g_model.spin);
    g_dirty = true;
  }
  return true;
}
// A on the players-online line opens the list; A in the list joins that player's game (their room, else theirs by code).
bool players_open() { std::lock_guard<std::mutex> lock(g_mx); if (g_model.area != 4) return false; g_model.area = 3; g_model.pick = 0; g_dirty = true; return true; }
bool players_close() { std::lock_guard<std::mutex> lock(g_mx); if (g_model.area != 3) return false; g_model.area = 4; g_dirty = true; return true; }
bool join_player() {
  std::string target, name;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    if (g_model.area != 3 || g_model.pick < 0 || g_model.pick >= (int)g_model.players.size()) return false;
    const yg_panel::Player& p = g_model.players[g_model.pick];
    target = !p.room.empty() ? p.room : !p.code.empty() ? p.code : p.name; name = p.name;
  }
  if (target.empty()) return false;
  // owner 12-04: a name in the list invites them to your party ("Invited to party!"), never opens a game
  std::string user;
  { std::lock_guard<std::mutex> lock(g_mx); user = g_model.players[g_model.pick].code; }
  if (user.empty()) user = name;
  host::log("yougame page (beta): inviting %s to the party", name.c_str());
  std::thread([user, name] { yougame::party_invite(user, name); }).detach();
  return true;
}
static bool join_visible_friend(const std::string& expected) {
  std::string room, code, name, where, watch_room;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    if (g_model.area != 1 || g_model.friends.empty()) return false;
    // Use the displayed centre, not a spring step that has been requested but is not visible yet.
    const int i = yg_panel::carousel_front(g_model);
    if (i < 0) return false;
    const yg_panel::Friend& f = g_model.friends[i];
    if (!expected.empty() && friend_key(f) != expected) return false;
    room = f.room; code = f.code; name = f.name; where = f.where; watch_room = f.watch_room;
  }
  // Joining a running match is not possible. The permission-filtered feed tells us whether to Watch instead.
  if (!watch_room.empty()) {
    yougame::set_launcher_session(true);
    if (slippi::online::start_watching_room(watch_room, "YouGame friend card")) return true;
  }
  // Otherwise, their room (its host can put us in next), or look up their code/name.
  const std::string target = !room.empty() ? room : !code.empty() ? code : name;
  if (target.empty()) return false;
  host::log("yougame page (beta): joining %s (%s): %s", name.c_str(), where.c_str(), target.c_str());
  yougame::set_launcher_session(true);   // the YouGame page: a YouGame choice, as its rows are
  return slippi::online::join_friends_typed(target);
}
bool join_friend() { return join_visible_friend({}); }
bool friend_info(const std::string& key, std::string* name, bool* in_match, std::string* room, std::string* user) {
  const auto fold = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
  const std::string k = fold(key);
  if (k.empty()) return false;
  std::lock_guard<std::mutex> lock(g_mx);
  const auto take = [&](const std::string& n, const std::string& c, const std::string& r, bool m) {
    if (fold(c) != k && fold(n) != k) return false;
    if (name) *name = n;
    if (in_match) *in_match = m;
    if (room) *room = r;
    if (user) *user = c;
    return true;
  };
  for (const auto& f : g_model.friends) if (take(f.name, f.code, f.room, f.in_match)) return true;
  for (const auto& p : g_model.players) if (take(p.name, p.code, p.room, p.in_match)) return true;
  return false;
}
const yg_panel::Image& image(int which) { static const yg_panel::Image none; return which == 5 ? g_join : which == 4 ? g_list : which == 3 ? g_car : which >= 0 && which < 3 ? g_img[which] : none; }
static void set_tab_locked(int to);
void tab(int to) {
  std::lock_guard<std::mutex> lock(g_mx);
  // A physical L/R press turns a focused carousel (NC1). L/R still choose the tabs from
  // the stock rows or Rooms, and clicking the on-screen tabs always changes that filter (tab_clicked).
  if (yg_carousel::trigger_turns(to, g_model.area, (int)g_model.friends.size(), g_model.layout)) {
    g_spin.turn(to ? 1 : -1);
    return;
  }
  set_tab_locked(to);
}
// A click on a tab pill: that tab (-1: the other one), wherever the cursor is.
static void tab_clicked(int to) { std::lock_guard<std::mutex> lock(g_mx); set_tab_locked(to); }
static void set_tab_locked(int to) {
  const int t = to < 0 ? 1 - g_model.tab : (to ? 1 : 0);
  if (t != g_model.tab) {
    g_model.tab = t; g_dirty = true;
    // in the room list it stays there, on the tab's first room, or on the empty tab's Create a room (12-11 test: it
    // went to the friends or the menu's rows, where L then turned the carousel and B left the menu: stuck on the tab)
    const int rooms = (int)yg_panel::tab_rooms(g_model).size();
    if (g_model.area == 2) g_model.focus = rooms > 0 ? 0 : -2;
    else g_model.focus = -1;
  }
}
int focus_set(int f) {
  std::lock_guard<std::mutex> lock(g_mx);
  if (f < 0) { if (g_model.area == 5) chat::capture_close(); if (g_model.area != 0) g_dirty = true; g_model.area = 0; }
  const int n = (int)yg_panel::tab_rooms(g_model).size();
  const int v = n == 0 ? -1 : std::max(-1, std::min(f, n - 1));
  if (v != g_model.focus) { g_model.focus = v; g_dirty = true; }
  return g_model.focus;
}
int focus_step(int step) { int f; { std::lock_guard<std::mutex> lock(g_mx); f = g_model.focus; } return focus_set(std::max(0, f + step)); }
int focus() { std::lock_guard<std::mutex> lock(g_mx); return g_model.focus; }
int rooms_shown() { std::lock_guard<std::mutex> lock(g_mx); return (int)yg_panel::tab_rooms(g_model).size(); }
namespace directory_join = launcher::room_directory;

static directory_join::Listing listed_room(const yg_panel::Room& room) {
  directory_join::Listing r;
  r.code = room.code;
  r.name = room.name;
  r.mode = room.native_mode;
  r.players = room.players;
  r.size = room.size;
  r.supported = room.supported;
  return r;
}

static bool listed_join_result(const directory_join::JoinTarget& target) {
  using directory_join::JoinError;
  const char* note = nullptr;
  switch (target.error) {
    case JoinError::None:
      yougame::set_launcher_session(true);
      if (!(yougame::session() || slippi::online::static_yougame_friends())) {
        note = "Sign in to YouGame in the launcher to join a Friends room.";
        break;
      }
      host::log("yougame page (beta): dispatching listed Friends room %s (%d seats)", target.code.c_str(), target.seats);
      slippi::native_practice::submit_launcher_friends_join(target.code, target.seats);
      return true;
    case JoinError::Ambiguous: note = "Several rooms have that name. Pick a room in the list or use its code."; break;
    case JoinError::Full: note = "That Friends room is full."; break;
    case JoinError::OwnCode: note = "That is your own connect code. Share it with your friend."; break;
    case JoinError::Unsupported: note = "This build does not support that Friends room."; break;
    case JoinError::Invalid: break;
  }
  if (note) { host::log("yougame page (beta): Join: %s", note); chat::system_note(note); }
  return false;
}

static bool create_room_here() {   // the empty rooms' Create a room (owner 12-08): your own room, Friends privacy
  host::log("yougame page (beta): Create a room from the empty room list");
  yougame::set_launcher_session(true);
  yougame::set_friends_room_settings(1, 6, std::string());   // 12-18: six seats, so 3v3 fits (Hjalmar: "lobby gets full after 4")
  slippi::native_practice::submit_launcher_friends_create(false, true);
  return true;
}
bool create_room() { return create_room_here(); }
static bool join_chosen(const yg_panel::Room& chosen);
static bool join_room_at(int clicked_card) {
  yg_panel::Room chosen;
  bool make = false;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    const std::vector<int> list = yg_panel::tab_rooms(g_model);
    if (clicked_card == -2 || (clicked_card < 0 && g_model.area == 2 && g_model.focus == -2 && list.empty())) {
      g_model.area = 0; g_model.focus = -1; g_dirty = true; make = true;
    } else {
    int room = clicked_card;
    if (room < 0) {
      if (g_model.focus < 0 || g_model.focus >= (int)list.size()) {
        room = yg_panel::join_card_room(g_model);   // no row picked: the room in the chat's Join card (owner 12-17)
        if (room < 0) return false;
      } else room = list[g_model.focus];
    } else if (room != yg_panel::join_card_room(g_model)) return false;
    chosen = g_model.rooms[room];
    }
  }
  if (make) return create_room_here();
  return join_chosen(chosen);
}
// Joining one room of the launcher's list (the panel's card or row, the Lobbies page's A).
static bool join_chosen(const yg_panel::Room& chosen) {
  if (chosen.in_game || chosen.players >= chosen.size || !chosen.supported) {
    if (chosen.in_game && chosen.players < chosen.size && chosen.supported) {
      chat::system_note("That room is in a match. Watch a friend or join between games.");
      return false;
    }
    return listed_join_result({{}, 0, chosen.supported ? directory_join::JoinError::Full : directory_join::JoinError::Unsupported});
  }
  const auto code = chosen.code.empty() ? chosen.host : chosen.code;
  if (code.empty()) return false;
  host::log("yougame page (beta): joining \"%s\" (%s)", chosen.name.c_str(), code.c_str());
  if (!chosen.native_mode.empty() && directory_join::valid_code(chosen.code)) {
    const auto target = directory_join::select_join(chosen.code, {listed_room(chosen)}, {}, 0);
    if (target.error != directory_join::JoinError::Invalid) return listed_join_result(target);
  }
  // Never a click that does nothing (1.0.81 report 12-14: a listed room clicked five times, no line, no join).
  if (chosen.native_mode == "mu-launcher") {
    // Owner 12-17 ("it says join through the launcher"): the launcher joins it for this player now.
    if (yougame::party_join_launcher(code)) {
      host::log("yougame page (beta): Join: the launcher joined room %s", code.c_str());
      chat::system_note("Joined " + chosen.name + "'s room. The host's Start brings everyone into the match.");
      return true;
    }
    const char* note = "Join this room in the launcher's room list: its Start opens everyone's game together.";
    host::log("yougame page (beta): Join: %s", note); chat::system_note(note);
    return false;
  }
  yougame::set_launcher_session(true);
  if (slippi::online::join_friends_typed(code)) return true;
  const char* note = !(yougame::session() || slippi::online::static_yougame_friends())
      ? "Sign in to YouGame in the launcher to join a Friends room."
      : "Couldn't join that room from here. Join it from the launcher's room list.";
  host::log("yougame page (beta): Join %s refused (mode \"%s\", %d/%d, app channel %d): %s", code.c_str(), chosen.native_mode.c_str(),
            chosen.players, chosen.size, yougame::friends_flow() ? 1 : 0, note);
  chat::system_note(note);
  return false;
}
bool join_focus() { return join_room_at(-1); }
// The Lobbies page (owner 12-10, picture "Play with friends"): the launcher's rooms, friends' first, from the same
// model the panel draws; asking keeps the model fresh while the page shows.
std::vector<yg_panel::Room> lobby_rooms(std::vector<yg_panel::Member>* party, std::vector<yg_panel::Friend>* friends) {
  if (!on()) return {};
  g_asked_ms = now_ms();
  if (!g_worker.exchange(true)) std::thread(worker).detach();
  std::lock_guard<std::mutex> lock(g_mx);
  std::vector<yg_panel::Room> out = g_model.rooms;
  std::stable_sort(out.begin(), out.end(), [](const yg_panel::Room& a, const yg_panel::Room& b) { return a.by_friend && !b.by_friend; });
  if (party) *party = g_model.party;
  if (friends) *friends = g_model.friends;
  return out;
}
void test_nav(const char* what) {
  const char* dir = host::test_env::getenv("MELEE_TEST_LOBBY_DUMP");
  if (!dir || !*dir) return;
  std::string line;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    const int front = yg_panel::carousel_front(g_model);
    line = std::string(what) + "\t" + std::to_string(g_model.area) + "\t" + std::to_string(g_model.focus) + "\t" + std::to_string(g_model.tab) + "\t" +
           (front >= 0 && front < (int)g_model.friends.size() ? g_model.friends[front].name : std::string()) + "\t" +
           std::to_string(yg_panel::tab_rooms(g_model).size());
    const int target = yg_carousel::front((int)g_model.friends.size(), g_spin.target);   // where the turn is going
    line += "\t" + (target >= 0 && target < (int)g_model.friends.size() ? g_model.friends[target].name : std::string()) + "\n";
  }
  std::ofstream(std::string(dir) + "/panel_nav.txt", std::ios::binary | std::ios::app) << line;
}
int party_size() {
  std::lock_guard<std::mutex> lock(g_mx);
  return g_model.party_size > 0 ? g_model.party_size : 6;   // the launcher's card: "1/6" before a room
}
bool join_room_code(const std::string& code) {
  yg_panel::Room chosen;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    const auto it = std::find_if(g_model.rooms.begin(), g_model.rooms.end(), [&](const yg_panel::Room& r) { return r.code == code; });
    if (it == g_model.rooms.end()) return false;
    chosen = *it;
  }
  return join_chosen(chosen);
}
void closed() {
  g_asked_ms = 0;
  chat::set_lobby_page(false);
  std::lock_guard<std::mutex> lock(g_mx);
  if (g_model.area == 5) chat::capture_close();   // only this panel's Join field owns a capture
  g_model.area = 0;
  g_model.focus = -1;
  g_join_typed.clear();
  g_dirty = true;
}
uint8_t list_serial() { std::lock_guard<std::mutex> lock(g_mx); return (uint8_t)g_list_serial; }
int layout() { std::lock_guard<std::mutex> lock(g_mx); return g_model.layout; }
// A on the Join bar (a controller), or Enter on it: the typed name, code or link, by the typed-code route.
bool join_typed() {
  std::string text;
  std::vector<directory_join::Listing> rooms;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    text = g_join_typed.empty() ? g_model.join_text : g_join_typed;
    g_join_typed.clear();
    for (const auto& r : g_model.rooms) if (directory_join::valid_code(r.code)) rooms.push_back(listed_room(r));
  }
  // A room refused this player for its password: what is typed now is that password, as typed (owner 12-08).
  if (const std::string locked = yougame::locked_room(); !locked.empty() && !text.empty()) {
    yougame::set_room_join_password(locked, text);
    host::log("yougame page (beta): joining room %s again with its password", locked.c_str());
    yougame::set_launcher_session(true);
    return slippi::online::join_friends_typed(locked);
  }
  text = lobby_code::typed_text(text);
  if (text.empty()) return false;
  const std::string folded = directory_join::room_fold(text);
  const bool link = folded.rfind("https://", 0) == 0 || folded.rfind("http://", 0) == 0;
  if (!lobby_code::is_connect_code(text)) {
    const auto target = directory_join::select_join(text, rooms, {}, 0);
    if (target.error != directory_join::JoinError::Invalid) return listed_join_result(target);
  }
  if (link) {
    // A private invite may not be listed. Preserve its existing admission path,
    // but never pass URL syntax, trailing slash, or query/fragment to matchmaking.
    const auto token = directory_join::select_join(text, {}, {}, 6);
    if (token.error != directory_join::JoinError::None) {
      chat::system_note("That is not a Friends room invite link.");
      return false;
    }
    text = token.code;
  }
  host::log("yougame page (beta): joining \"%s\" from the Join bar", text.c_str());
  yougame::set_launcher_session(true);
  return slippi::online::join_friends_typed(text);
}

bool join_typed_pending() { std::lock_guard<std::mutex> lock(g_mx); return !g_join_typed.empty(); }

// ---- The mouse on the page (Beta, owner 12-04 "full mouse control"). Places are those of a 1440 x 1080 capture, where
// the shim draws each picture (sourceport/game/shim/mu_yg_panel.inc yg_img), and inside the pictures yg_panel's own.
namespace {
enum HitKind { kHitNone, kHitParty, kHitTop, kHitListRow, kHitList, kHitFace, kHitCarLeft, kHitCarRight, kHitCarFront,
               kHitCarSide, kHitCarRow, kHitTabs, kHitRoom, kHitPanel, kHitJoin, kHitJoinCard };
struct Hit { HitKind kind = kHitNone; int index = -1; float x = 0; };   // x: the panel's own texels (the tab pills)
constexpr float kTopX = 108, kTopY = 32, kTopW = 409, kTopH = 36.5f;         // yg_img[1]
constexpr float kListX = 104, kListY = 234, kListW = 423, kListH = 463;      // yg_img[4]
constexpr float kPartyX = 987, kPartyY = 26, kPartyW = 336, kPartyH = 50.6f;  // yg_img[2]

Hit hit_at(const yg_panel::Model& m, bool panel_shown, bool top_shown, float cx, float cy, bool main_menu) {
  Hit h;
  const MuYgMenuLayout placed = mu_yg_menu_layout(main_menu, m.layout);
  cx = mu_yg_menu_pointer_x(main_menu, cx);
  if (m.area == 3 && cx >= kListX && cx < kListX + kListW && cy >= kListY && cy < kListY + kListH) {   // NC3, over the rows
    const float ly = (cy - kListY) * 464.0f / kListH;
    const int rows = 7, n = (int)m.players.size();
    const int first = std::max(0, std::min(m.pick - rows / 2, n - rows));
    const int k = (int)std::floor((ly - 46.0f) / 52.0f);
    if (ly >= 46.0f && k < rows && first + k < n) { h.kind = kHitListRow; h.index = first + k; }
    else h.kind = kHitList;
    return h;
  }
  // the party chip (top right): its own click (owner 12-04: it fell through to the menu's row and opened a select)
  if (cx >= kPartyX && cx < kPartyX + kPartyW && cy >= kPartyY && cy < kPartyY + kPartyH) { h.kind = kHitParty; return h; }
  if (panel_shown && m.layout == 0 && mu_yg_menu_contains(placed.join, cx, cy)) { h.kind = kHitJoin; return h; }
  const float top_y = m.layout == 1 ? 198.0f : kTopY;   // the shim's place for the line in the YouGame style
  if (top_shown && cx >= kTopX && cx < kTopX + kTopW && cy >= top_y && cy < top_y + kTopH) { h.kind = kHitTop; return h; }
  if (!panel_shown || !mu_yg_menu_contains(placed.panel, cx, cy)) return h;
  if (m.layout == 1) {   // OJ1F: 492 x 596 texels over 413 x 500 (mu_yg_panel.inc), its places 1.23 times the mockup's
    const float k = 492.0f / 400.0f, ty = (cy - placed.panel.y) * 596.0f / placed.panel.h;
    h.kind = kHitPanel;
    if (ty >= 6 * k && ty < 46 * k) { h.kind = kHitJoin; return h; }
    const auto layout = yg_panel::room_panel_layout(m);
    for (const auto& room : layout.rows) {
      if (ty >= room.y && ty < room.y + room.height) { h.kind = kHitRoom; h.index = room.focus; break; }
    }
    return h;
  }
  // inside the panel, in its own texels (492 x 700), and NF4's measures (450 x 637) as panel() uses them
  const float tx = (cx - placed.panel.x) * 492.0f / placed.panel.w, ty = (cy - placed.panel.y) * 700.0f / placed.panel.h;
  auto X = [](float v) { return v * 492.0f / 450.0f; };
  auto Y = [](float v) { return v * 700.0f / 637.0f; };
  h.kind = kHitPanel;
  if (yg_panel::carousel_on(m)) {
    const float row_y = ty - yg_carousel::kTop;
    if (row_y >= 0 && row_y < yg_carousel::kHeight) {
      h.index = yg_carousel::hit((int)m.friends.size(), m.spin, m.plates, tx, row_y);
      h.kind = h.index == yg_carousel::kPrev ? kHitCarLeft : h.index == yg_carousel::kNext ? kHitCarRight :
               h.index < 0 ? kHitCarRow : h.index == yg_panel::carousel_front(m) ? kHitCarFront : kHitCarSide;
    }
  } else if (ty >= Y(40) && ty < Y(145)) {
    const int shown_f = std::min<int>(3, (int)m.friends.size());   // as yg_panel draws them (centred when fewer)
    const float cols[3] = {shown_f == 1 ? X(225) : shown_f == 2 ? X(155) : X(85), shown_f == 2 ? X(295) : X(225), X(364)};
    for (int i = 0; i < (int)m.friends.size() && i < 3; ++i)
      if (std::fabs(tx - cols[i]) < X(68)) { h.kind = kHitFace; h.index = i; }
  }
  if (h.kind != kHitPanel) return h;
  if (ty >= Y(150) && ty < Y(181)) { h.kind = kHitTabs; h.x = tx; return h; }
  const auto layout = yg_panel::room_panel_layout(m);
  for (const auto& room : layout.rows)
    if (ty >= room.y && ty < room.y + room.height && tx >= X(15) && tx < X(434))
      { h.kind = kHitRoom; h.index = room.focus; break; }
  if (h.kind == kHitPanel && layout.rows.empty() && m.known && ty >= 252 && ty < 284 && tx >= 6 && tx < 260)
    { h.kind = kHitRoom; h.index = -2; }   // the Create a room pill (yg_panel: L + 6, kNfRoomTop + 48)
  if (h.kind == kHitPanel && layout.join_room >= 0 && tx >= 395 && tx < 467 &&
      ty >= layout.join_button_y && ty < layout.join_button_y + 23)
    { h.kind = kHitJoinCard; h.index = layout.join_room; }
  return h;
}
}  // namespace

MouseResult mouse(float cx, float cy, bool have, bool moved, int left, int right, int wheel, bool main_menu) {
  MouseResult r;
  Hit h;
  std::string picked_friend;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    h = have ? hit_at(g_model, !g_img[0].gx.empty(), !g_img[1].gx.empty(), cx, cy, main_menu) : Hit{};
    if (h.kind == kHitFace || h.kind == kHitCarFront || h.kind == kHitCarSide) picked_friend = friend_key(g_model.friends[h.index]);
    // hover: the cursor follows the hand (only when the mouse moved, so a controller keeps its place)
    const bool car = h.kind == kHitCarLeft || h.kind == kHitCarRight || h.kind == kHitCarFront || h.kind == kHitCarSide || h.kind == kHitCarRow;
    if (moved || ((car || h.kind == kHitFace) && (left || wheel))) {
      const int area_was = g_model.area, focus_was = g_model.focus, pick_was = g_model.pick;
      const float spin_was = g_model.spin;
      switch (h.kind) {
        case kHitTop: if (g_model.area != 3) g_model.area = 4; break;
        case kHitListRow: g_model.pick = h.index; break;
        case kHitFace: g_model.area = 1; g_model.focus = -1; g_spin.snap((float)h.index, g_model.spin); break;
        case kHitCarLeft: case kHitCarRight: case kHitCarFront: case kHitCarSide: case kHitCarRow:
          g_model.area = 1; g_model.focus = -1; break;
        case kHitRoom: g_model.area = 2; g_model.focus = h.index; break;
        case kHitJoin: break;   // a click puts the cursor on the bar
        case kHitNone:
          if (g_model.area != 0 && g_model.area != 3 && g_model.area != 5) { g_model.area = 0; g_model.focus = -1; }
          break;
        default: break;
      }
      if (area_was == 5 && g_model.area != 5) chat::capture_close();
      // owner 12-04 (the list was laggy): a move inside the players list draws the list again, nothing else
      if (g_model.area != area_was || g_model.focus != focus_was) { g_dirty = true; r.sound = 1; }
      else if (g_model.pick != pick_was) { g_list_dirty = true; r.sound = 1; }
      else if (spin_was != g_model.spin) g_dirty = true;
    }
  }
  // the wheel: the carousel turns, the rooms and the players list scroll; elsewhere the menu's Up / Down
  for (; wheel != 0; wheel += wheel > 0 ? -1 : 1) {
    const int step = wheel > 0 ? -1 : 1;
    if (h.kind == kHitCarLeft || h.kind == kHitCarRight || h.kind == kHitCarFront || h.kind == kHitCarSide ||
        h.kind == kHitCarRow || h.kind == kHitFace) { if (panel_turn(step)) r.sound = 1; }
    else if (h.kind == kHitRoom || h.kind == kHitTabs) { focus_step(step); r.sound = 1; }
    else if (h.kind == kHitListRow || h.kind == kHitList) { if (step < 0) panel_up(); else panel_down(); r.sound = 1; }
    else if (h.kind == kHitNone) r.wheel += wheel > 0 ? 1 : -1;
  }
  for (; right > 0; --right) {   // B: the list closes first; in the panel, out of it; else the menu's own B
    if (players_close()) { r.sound = 3; continue; }
    if (h.kind != kHitNone) { focus_set(-1); r.sound = 3; continue; }
    ++r.right;
  }
  for (; left > 0; --left) {
    bool ok = false;
    switch (h.kind) {
      case kHitTop: case kHitParty: {   // invite: everyone online
        { std::lock_guard<std::mutex> lock(g_mx); if (g_model.area == 5) chat::capture_close(); g_model.area = 4; }
        ok = players_open(); r.joined = 4; break;
      }
      case kHitListRow: ok = join_player(); r.joined = 3; break;
      case kHitList: continue;
      case kHitFace: case kHitCarFront: ok = join_visible_friend(picked_friend); r.joined = 1; break;
      case kHitCarSide: {
        std::lock_guard<std::mutex> lock(g_mx);
        for (int i = 0, n = (int)g_model.friends.size(); i < n; ++i) if (friend_key(g_model.friends[i]) == picked_friend) {
          g_spin.select(i, n, g_model.spin); r.sound = 1; break;
        }
        continue;
      }
      case kHitCarLeft: panel_turn(-1); r.sound = 1; continue;
      case kHitCarRight: panel_turn(1); r.sound = 1; continue;
      case kHitCarRow: continue;
      case kHitTabs: {   // the pill clicked, not the other one (12-11 test: a click on the tab already shown switched away)
        int t = -1;
        { std::lock_guard<std::mutex> lock(g_mx); t = yg_panel::tab_at(g_model, h.x); }
        host::log("yougame page (beta): a click on the Rooms tabs at %.0f: %s", h.x, t == 0 ? "All" : t == 1 ? "Friends" : "the other tab");
        tab_clicked(t);   // -1 (the L or R letter, a gap): the other tab, as before
        r.sound = 1; continue;
      }
      case kHitRoom: ok = h.index == -2 ? join_room_at(-2) : join_focus(); r.joined = 2; break;
      case kHitJoinCard: ok = join_room_at(h.index); r.joined = 2; break;
      case kHitJoin: {   // the Join bar: the cursor goes there and the keyboard types into it
        std::lock_guard<std::mutex> lock(g_mx);
        if (g_model.area != 5) { g_model.area = 5; g_model.focus = -1; chat::capture_open(g_model.join_text); g_dirty = true; }
        r.sound = 1;
        continue;
      }
      case kHitPanel: continue;
      case kHitNone:
        if (players_close()) { r.sound = 3; continue; }   // a click beside the open list closes it
        {   // on the menu's rows: the click is theirs, so the panel's cursor leaves first
          std::lock_guard<std::mutex> lock(g_mx);
          if (g_model.area != 0) { g_model.area = 0; g_model.focus = -1; g_dirty = true; }
        }
        ++r.left;
        continue;
    }
    r.sound = ok ? 2 : 3;
    if (!ok) r.joined = -1;
  }
  return r;
}
}  // namespace yg_page
