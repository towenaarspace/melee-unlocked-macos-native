// What launcher_core.cpp and lobby_core.cpp share inside the core. Not for front ends: they use launcher_core.h.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>
#include <vector>

namespace core::internal {
struct LaunchBuild { std::string version, library; };
LaunchBuild launch_build(const std::string& exe);
extern std::string g_dir;
std::string release_dir();   // the release's read-only files (the Mac bundle's Resources)
extern bool g_restart_self;
extern std::string g_iso;
void status(const std::string& text);
bool playing();
void play(const std::vector<std::string>& extra = {});
void open_settings(const std::string& tab = std::string());
void set_game_disc(const std::string& iso);   // a 1.02 disc unpacked from an image becomes the game disc (saved)
void wake();
// mods_core.cpp
#ifdef __APPLE__
void append_mac_look(std::vector<std::string>& args);
#endif
void mods_init();
void mods_tick();          // the UI thread: applies a game disc an install unpacked          // the windowed start: the catalog fetch and the first scan
std::string mods_summary();
// launcher.ini lines this launcher does not read itself, kept in place: key=value, "" when absent. An empty value
// removes the line. Saved at once.
std::string ini_extra(const std::string& key);
void set_ini_extra(const std::string& key, const std::string& value);
bool hand_friends_room_to_game(bool join, const std::string& code, int seats, bool public_room, const std::string& pass_hex = {});
void yglobby_init();
void apply_language();   // lang_core.cpp: after launcher.ini is read
void yglobby_tick();
std::string lobby_view_json();   // the game's YouGame page (muLobbyView), yglobby_core.cpp   // on the UI thread: party room starts
void move_codeflow_signin();
void party_game_closed();   // yglobby_core.cpp: this player's game closed, the party may Start again
std::string room_disc(int variant);   // mods_core.cpp
// The lobby's sign-in by code (launcher_yglobby, yglobby_core.cpp), for files that cannot include its header.
std::string lobby_token(bool force);
void lobby_start_sign_in();
int lobby_sign_in_state(std::string* text);   // 0 off, 1 starting, 2 waiting (text: the code), 3 signed in, 4 failed (text: why)
void lobby_sign_out();
void yglobby_settings();   // "Mods: none active" / "Mod (1) active: ACE"
// lunar_core.cpp: Lunar Melee uploads
void lunar_init();
void lunar_tick();
void lunar_shutdown();
// lobby_core.cpp
void lobby_tick();       // the peer lobby's tick and the matches it accepted
void lobby_shutdown();
}  // namespace core::internal
