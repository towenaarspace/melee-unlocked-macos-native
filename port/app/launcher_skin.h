// The "Brawl Online by sarahkittyy" look: the launcher laid out as that launcher is (a sidebar, the page, an
// Online/Friends rail on the right), with Melee in its place: Melee's menu font and button frame from the player's
// disc, Melee blue by default. Its Play page and Spectate page show the YouGame lobby (launcher_yglobby.h, the same
// live data and actions); its Game, Replays, Mods and Build items open those launcher pages as they are.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <functional>
#include <string>

namespace launcher::skin {

struct Callbacks {
  std::function<void()> play_offline;      // start the game (PLAY)
  std::function<void(int page)> open_page; // 0 Game (today's Play page), 1 Replays, 2 Mods, 3 Build; -1 the whole skin
  std::function<void()> settings, look_menu, send_logs, language;
  std::function<void()> rail_picture;   // clicking Bailey: pick another picture (or bring her back)
  // The status line under Play and Spectate, and what a click on each part does (0 Slippi, 1 YouGame, 2 Mods,
  // 3 the version, 4 Update, 5 the language).
  struct Status { std::wstring slippi, yougame, mods, version, update, language; bool slippi_ok = false, yougame_ok = false, mods_on = false, extension = false; };
  std::function<Status()> status;
  std::function<void(int part)> status_click;
  std::function<std::wstring()> build_name;   // the game build Play Melee starts
  std::function<void()> build_menu;           // pick another
  std::function<bool()> busy;                 // a game is starting or running: the Play buttons are dark and do nothing
};
// Bailey, or the player's own rail picture (32bpp premultiplied), drawn in the sidebar above the card.
void set_rail_art(HBITMAP bitmap, int w, int h);
// The look's parts for the launcher's own pages beside the sidebar (Mods), in that window's pixels.
struct Look { COLORREF page_top, page, raised, line, text, text2, dim, accent, ok, warn; };
Look look();
void page_background(HDC dc, HWND w, RECT client);   // the page's gradient, as behind Play
void heading(HDC dc, HWND w, const std::wstring& s, int x, int y);   // a page title: Melee's font, white, slanted
void melee_text(HDC dc, HWND w, const std::wstring& s, int x, int y, double size, COLORREF c, int max_w);
void card(HDC dc, HWND w, RECT r);   // a raised box
int melee_width(HDC dc, HWND w, const std::wstring& s, double size);   // how wide melee_text draws it, in pixels
void button(HDC dc, HWND w, RECT r, const std::wstring& label, bool accent, bool down, bool disabled);
void init(HWND main_window, const Callbacks& callbacks);
void show();   // over the whole window (the launcher sizes it to 1264x711 first)
void hide();
bool shown();
bool dismiss_create();
void repaint();   // the status line changed (a version was picked)
bool is_compact();   // only the sidebar, beside a launcher page
void fit();
void compact(int nav);   // only the sidebar, over the Classic rail, item `nav` selected (2 Game .. 5 Build)     // the launcher window changed size: cover it again
inline int edition = 1;
inline bool hide_public=false;
inline int saved_privacy=0,saved_size=6,saved_mode=0,saved_stocks=4,saved_items=0;
void nav_icon(HDC dc,HWND window,int group,int x,int y,COLORREF color);
inline bool mute_chat = false, mute_invites = false;
void set_color(COLORREF theme);   // the theme colour the palette is made from
// The lobby beta (launcher_beta.h): the Play page and rail as the owner's picks RS7 and PF2. Off: as before.
void set_beta(bool on);
bool beta();
// Owner 12-14 ("make it not have GPU, GPU acceleration an option like Discord"): off = Direct2D draws in software
// (no GPU round trip per text pass); on = the GPU. Read once at the first paint: a change shows after a restart.
bool gpu_accel();
void set_gpu_accel(bool on);
bool chat_times();
void set_chat_times(bool enabled);
// YouGame has not listed this release: the Play page's queues box offers "Play YouGame on <older>", which calls this
// with that version (the launcher switches to it, getting it first when needed). Returns the words to show.
void set_play_listed(std::function<std::wstring(const std::string& version)> handler);
// The Play button's arrow, shown while `has` says there is a mod disc to pick: `name` is the picked disc ("" normal Melee),
// `open` shows the menu under the button at that screen point (right edge, below).
void set_play_menu(std::function<bool()> has, std::function<std::wstring()> name, std::function<void(POINT)> open);
void set_busy(std::function<bool()> busy);   // Callbacks::busy, set after init
// The lobby beta's switch, under the sidebar's pages where everyone sees it (owner 12-08: "it needs to be very
// obvious"): toggle() saves the pick and starts the launcher again; set_beta says which way it reads.
void set_beta_switch(std::function<void()> toggle);
// Stage Builder's "Opponent stages" switch, right under the Beta's and drawn the same way: toggle() flips and saves
// it (launcher.cpp toggle_sb_downloads), set_sb_downloads says which way it reads.
void set_sb_downloads_switch(bool on, std::function<void()> toggle);
void set_sb_downloads(bool on);
void toast_text(const std::wstring& s);   // a short line over the page for 4 s
// The lobby beta's party: invite a player from any thread (the game's players list); the players invited and not
// in yet, with the seconds each has left (for the game's party chip).
void invite_from_game(const std::string& user, const std::string& name);
void join_from_game(const std::string& code);   // a launcher-held room the game's chat card asked to join
// M8 / M10: the rooms panel's width beside the chat (the divider), 360-478 (launcher.ini roomsplit).
int room_split();
void set_room_split(int width);
struct Invited { std::string name; int left = 0; };
std::vector<Invited> invited_now();

}  // namespace launcher::skin
