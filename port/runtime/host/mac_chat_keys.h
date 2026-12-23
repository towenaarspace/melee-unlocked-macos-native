// Chat's keys in the Mac game window (window_sdl.inl), kept free of SDL so they can be tested alone.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace host::mac_chat_keys {

enum class Route {
  Pass,     // not chat's: the window's other shortcuts, ImGui and the game's bindings see it
  Swallow,  // chat is being typed in: the key does nothing and never reaches the game
  Paste,
  Chat,     // chat::key_down, with `ctrl` as below
};
struct Result { Route route; bool ctrl; };

struct Press {
  int vk = 0;   // a letter by the layout ('A'..'Z'), any other key as its Windows code
  bool command = false, ctrl = false, option = false, shift = false, repeat = false;
};

constexpr int kReturn = 0x0D, kComma = 0xBC, kPeriod = 0xBE;

// Chat's own shortcuts are written for Ctrl (chat.cpp). Command does the same here, but macOS keeps Command+H (hide)
// and Command+M (minimize), so those two take Shift as well. Ctrl keeps working as on Windows.
// `open`: a line is being typed. `menu`: the settings panel has the keyboard, so nothing may open chat.
inline Result route(const Press& k, bool open, bool menu) {
  if (!open && menu) return {Route::Pass, false};
  if (k.command) {
    const bool plain = !k.ctrl && !k.option && !k.shift, shifted = k.shift && !k.ctrl && !k.option;
    if (shifted && k.vk == 'H' && !open) return {k.repeat ? Route::Swallow : Route::Chat, !k.repeat};
    if (!open) return {Route::Pass, false};
    if (plain && k.vk == 'V') return {Route::Paste, false};
    if ((plain && k.vk == 'E') || (shifted && k.vk == 'M')) return {k.repeat ? Route::Swallow : Route::Chat, !k.repeat};
    if (plain && (k.vk == kComma || k.vk == kPeriod)) return {Route::Pass, false};   // Settings
    return {Route::Swallow, false};
  }
  if (k.option && k.vk == kReturn) return {Route::Pass, false};   // full screen
  if (open && k.ctrl && k.vk == 'V') return {Route::Paste, false};
  return {Route::Chat, k.ctrl};
}

}  // namespace host::mac_chat_keys
