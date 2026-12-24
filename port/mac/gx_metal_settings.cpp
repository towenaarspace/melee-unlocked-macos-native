// The PC settings panel on the Metal backend (see gx_metal_settings.h), as pc_settings_gl.cpp
// drives it on OpenGL.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "gx_metal_settings.h"
#include "pc_settings.h"
#include "pc_settings_shared.h"
#include "render_options.h"
#include "host.h"
#include "window.h"
#include <memory>

namespace gx::metal_settings {
namespace {
std::unique_ptr<SettingsState> g_state;
}

void create(void* sdl_window, const RenderOptions& options) {
  g_state = std::make_unique<SettingsState>();
  SettingsState& state = *g_state;
  const bool open = options.settings_open || settings_fills_window();
  state.open = open;
  state.panel_anim_target_open = open;
  state.panel_anim_initialized = true;
  state.panel_anim_frame = open ? 17.0f : 12.0f;
  state.panel_slide_x = open ? 0.0f : -720.0f;
  state.panel_slide_start_x = state.panel_slide_x;
  settings_context_create(sdl_window, options.settings_open);
}

bool active() { return g_state != nullptr; }

bool frame(RenderOptions& options, const Frame& frame, int client_w, int client_h, bool widenable) {
  if (!g_state) return false;
  options.fullscreen = host::window_is_fullscreen();
  settings_set_game_aspect(presented_aspect(options, client_w, client_h, widenable));
  settings_set_hud_snapshot(frame);
  const bool changed = settings_frame(*g_state, options);
  if (changed) host::window_set_fullscreen(options.fullscreen);
  return changed;
}

void destroy() {
  if (!g_state) return;
  settings_context_destroy();
  g_state.reset();
}
}  // namespace gx::metal_settings
