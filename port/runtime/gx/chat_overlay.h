// Chat on screen (hle/chat.h), drawn in the game's own font and plates: on the online select under the
// player's name (or in the bar beside the picture when several play on this PC), in a match in the
// bottom-right corner of a 1v1 (the bar beside the picture, or the top right, when the HUD fills the
// bottom), with the input line, the controller keyboards, the emoji and fighter picker and the mute list.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "../host/controls.h"

#include <string>
#include <utility>
#include <vector>

namespace chat_overlay {

struct Frame {
  float display_w = 0, display_h = 0;
  float game_x0 = 0, game_y0 = 0, game_x1 = 0, game_y1 = 0;   // the picture's 4:3 area on screen
  bool css = false;          // the online character select is on screen
  bool css_user_block = true;   // it shows the "User <name>" block (Slippi's selects; YouGame's have none)
  bool ranked = false;       // Ranked's select (its rank block sits under the name)
  bool six_doors = false;
  int menu_door = -1, menu_row = 0; bool menu_host = false;   // KP2's door menu, while open
  unsigned char door_waiting = 0;   // MeleeVS rotation: doors whose person waits for the next game (green team): "Next game"
  unsigned char door_ready = 0;   // the beta: doors whose player locked a fighter in (bit per door): "Ready" on the card
  unsigned char open_doors = 0;   // IV2: drawn doors with nobody in them (bit per door)
  int own_door = -1;          // this player's door on a room's select (PZ2's mark), -1 none
  bool menu_own = false;
  int menu_kind = 0;         // 0 KP2, 1 PC1, 2 IN1, 3 IN2
  std::vector<std::pair<std::string, std::string>> invite_friends;   // IN2: name, status     // it is this player's own door: the controller panel (PC1 / CM9v1)
  bool own_tap_off = false, own_rumble = true, own_tilt = false, own_locked = false;
  bool own_room_options = false;
  unsigned own_movement = 0, room_modifiers = 0;   // its values; locked: vanilla
  // LS2: the Lobby settings panel while open (the select's bytes, chat_overlay.cpp), privacy and host from the room
  bool settings_open = false, settings_public = false, settings_host = false;
  unsigned char settings[11] = {};    // that select has six doors (a six-seat room): the doors' overlays place by six
  controls::CssLine room_consent;
  std::string consent_peer;
  struct RoomWait {
    std::string title, note, selection, next;
    std::vector<std::pair<int, std::string>> playing;  // Slippi stock icon id and name, as seated in the ring
    bool picked = false, locked = false;
  } room_wait;
  bool many_doors = false;   // Melee's 4-door select (the Friends lobby): no place under a name
  std::string user_name;     // a YouGame select: the signed-in name, drawn as Slippi's "User" block
  bool in_match = false;     // a match is on screen
  bool wide = false;         // True 16:9: the picture is widened; the select's pieces keep their place from its middle
  double time = 0;           // seconds, for the caret's blink
  // Each port's P1-P4 tag over its fighter, in Melee's 640x480 screen units (the speech bubbles).
  struct Tag { bool on = false; float x = 0, y = 0; } tags[4];
};
void frame(const Frame& f);
// The Friends lobby's select: a voice icon on the door of each player with voice on (VM1 badge or VM2 mic chip).
void door_voice_icons(const Frame& f);
void door_menu(const Frame& f);
void door_ready(const Frame& f);
void own_door_mark(const Frame& f);
void select_top_buttons(const Frame& f);   // Rules (L) and Lobby (R), Brawl's top bar (12-08)
void open_door_bars(const Frame& f);   // IV2: Invite on the dark bar of each open door (beta)   // PZ2: the Z mark + Controls on this player's door (beta)   // the beta: "Ready" across a locked-in player's card (owner 12-05)
void settings_panel(const Frame& f);   // LS2: the Lobby settings panel (R on the select)   // KP2: Message / Promote / Kick on another person's door
void room_select_status(const Frame& f);

}  // namespace chat_overlay
