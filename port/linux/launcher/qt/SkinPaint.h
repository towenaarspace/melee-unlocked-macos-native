// One paint of the Brawl Online frame: the painter in mockup units, and the click targets it lays down, rebuilt
// every paint as launcher_skin.cpp's hit list is. Sidebar.cpp, FriendsRail.cpp and StatusLine.cpp draw into it.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../core/launcher_core.h"

#include <QImage>
#include <QRectF>
#include <QString>
#include <QVector>

#include <algorithm>

class QPainter;

namespace skin {

enum Act { A_NAV, A_BETA, A_RAIL_ART, A_ME, A_SIGN_IN, A_TOOL, A_STATUS, A_RAIL_TAB, A_PLAY_OFFLINE,
           // the YouGame lobby (LobbyPaint.cpp)
           A_QUEUE, A_CREATE, A_JOIN_CODE, A_ROOM, A_WATCH_LIVE, A_WATCH_PLAYER, A_ELO, A_PLAYER, A_ADD_TYPED,
           // the Beta lobby: the party card
           A_PARTY_INVITE, A_LEAVE_ROOM, A_PARTY_START,
           A_MY_MAIN,        // the picture on your card: your mains
           A_SB_DOWNLOADS,   // the Stage Builder's custom stages button, under the Beta button
           // the Beta lobby's public chat: "Newest" when scrolled back, and the emoji and fighter picker's button
           A_CHAT_NEWEST, A_PICK };
struct Hit { QRectF r; int act, arg; };
// A_TOOL's args past the tools row (0 settings, 1 look, 2 logs, 3 Discord): the sidebar's links, as Windows numbers them.
constexpr int kToolFriends = 7, kToolLeaderboard = 10;

// What the frame shows, gathered from core once per tick (not per paint: some of it reads files).
struct Status {
  QString slippi, yougame, mods, version, update, language;
  bool slippi_ok = false, yougame_ok = false, mods_on = false, extension = false;
};
struct Me {
  bool signed_in = false, busy = false;
  QString name, code, message;
};
struct State {
  int nav = 0;               // 0 Play, 1 Spectate, 2 Game, 3 Replays, 4 Mods, 5 Build, 6 Leaderboard
  bool beta_switch = false;  // launcher::beta::kShips: the sidebar's Beta button
  bool beta = false;         // lobbybeta
  bool sb_downloads = false; // sbdownloads: Stage Builder's "Opponent stages" button, under the Beta's
  bool busy = false;         // the game is running: the Play buttons are dark
  Me me;
  Status status;
  int rail_tab = 0;          // 0 Online, 1 Friends
  core::yglobby::Data lobby; // YouGame's lobby, by value each tick
  bool elo = false;          // lobbyelo: the rating beside each badge
  QString search;            // the rail's search box
  QString toast;             // shown at the top for four seconds (empty: none)
  int rail_skip = 0, list_skip = 0;   // the wheel: whole rows skipped in the rail and in the page's list
  double chat_scroll = 0;    // the Beta's public chat: mockup units up from the newest line (the wheel over it)
  // The Beta lobby (lobbybeta=1): your party, the public chat
  core::yglobby::Party party;
  core::yglobby::PublicChat chat;
  bool chat_embedded = false;   // the Mac app: the chat is the SwiftUI one (SwiftChat.h); the page leaves its room
  double rail_chat_h = 0;       // the chat tabs in the rail (dmstyle=1): the rail's list stops this far above the bottom
#ifdef __APPLE__
  int rooms_width = 425;
#endif
  bool party_card() const { return beta && lobby.me_known; }   // the party card stands where the search box was
};

struct Paint {
  QPainter& p;
  double W, H;               // the client in mockup units
  int hot_act = -1, hot_arg = 0;
  QVector<Hit> hits;
  // The Play page's right edge: 964 in the 1264 px window, and up to the rail (its 28 px gap) in a wider one, so the
  // page fills a maximised window and the chat grows with it (Windows page_right()).
  double R = 964;
  // What the Beta's public chat left for the canvas: where the wheel scrolls it, how far back it can go, and where its
  // emoji button is (all empty or 0 while it shows none).
  QRectF chat_area, pick_button;
  double chat_scroll_max = 0;
  bool hot(int act, int arg = 0) const { return hot_act == act && hot_arg == arg; }
  void hit(const QRectF& r, int act, int arg = 0) { hits.push_back({r, act, arg}); }
};

constexpr double kSidebar = 216, kCompactSidebar = 190, kRail = 272;
inline double page_right(double W) { return std::max(964.0, W - 300); }   // W: the client in mockup units

void paint_sidebar(Paint& c, const State& s, double sw, bool compact, const QImage& art);
void paint_rail(Paint& c, const State& s);
void paint_status_line(Paint& c, const State& s, double bottom);
// frame_button(): the accent Melee frame with its label; dark = busy (no click target then).
void frame_button(Paint& c, double x, double y, double w, double h, const QString& label, double n, int act, int arg = 0,
                  bool dark = false);
// skin::button(): the launcher pages' buttons in Brawl Online. accent: PLAY and the picked segment. The label is
// Melee's font at min(accent ? 36 : 20, h * 0.68).
void button(QPainter& p, const QRectF& r, const QString& label, bool accent, bool down, bool disabled);

}  // namespace skin
