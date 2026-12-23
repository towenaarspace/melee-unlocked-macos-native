// Which keys the Mac game window hands to chat (runtime/host/mac_chat_keys.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "mac_chat_keys.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace host::mac_chat_keys;

static Press key(int vk) { Press p; p.vk = vk; return p; }
static Press cmd(int vk, bool shift = false, bool repeat = false) {
  Press p = key(vk); p.command = true; p.shift = shift; p.repeat = repeat; return p;
}
static bool is(Result r, Route route, bool ctrl = false) { return r.route == route && r.ctrl == ctrl; }

int main() {
  // Closed: plain keys are offered to chat (it decides on Y and U), Command chords are not.
  assert(is(route(key('Y'), false, false), Route::Chat));
  for (int vk : {int('Y'), int('U'), int('V'), int('E'), int('M'), int('H'), int('Q'), int('W'), kComma, kPeriod}) assert(is(route(cmd(vk), false, false), Route::Pass));
  assert(is(route(cmd('H', true), false, false), Route::Chat, true));
  assert(is(route(cmd('H', true, true), false, false), Route::Swallow));   // held: it folds once
  // The settings panel has the keyboard: typing Y in its search never opens chat.
  assert(is(route(key('Y'), false, true), Route::Pass));
  assert(is(route(cmd('H', true), false, true), Route::Pass));
  // Open: typing and chat's own chords.
  assert(is(route(key('Q'), true, false), Route::Chat));
  assert(is(route(key(kReturn), true, false), Route::Chat));
  assert(is(route(cmd('V'), true, false), Route::Paste));
  assert(is(route(cmd('E'), true, false), Route::Chat, true));
  assert(is(route(cmd('E', false, true), true, false), Route::Swallow));
  assert(is(route(cmd('M', true), true, false), Route::Chat, true));
  // macOS's own chords do nothing in the line and never reach the game.
  for (int vk : {'M', 'H', 'Q', 'W', 'A', 'Y'}) assert(is(route(cmd(vk), true, false), Route::Swallow));
  // Settings and full screen work while typing.
  assert(is(route(cmd(kComma), true, false), Route::Pass) && is(route(cmd(kPeriod), true, false), Route::Pass));
  Press full = key(kReturn); full.option = true;
  assert(is(route(full, true, false), Route::Pass) && is(route(full, false, false), Route::Pass));
  // Ctrl as on Windows.
  Press c = key('V'); c.ctrl = true;
  assert(is(route(c, true, false), Route::Paste) && is(route(c, false, false), Route::Chat, true));
  c.vk = 'E'; assert(is(route(c, true, false), Route::Chat, true));
  c.vk = 'H'; assert(is(route(c, false, false), Route::Chat, true));
  std::puts("Mac chat keys: typing, chords, settings and full screen");
}
