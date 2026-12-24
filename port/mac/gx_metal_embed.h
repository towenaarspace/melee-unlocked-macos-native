// The embedded-panel hooks gx_metal.mm calls, for the game's own window. The Metal backend never
// runs inside the YouGame app's panel (main.cpp keeps that on OpenGL), so: no Retina override, no
// view to hand over, SDL's own drawable size, and no app screenshot requests.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
struct SDL_Window;
namespace mac_embed {
inline bool retina_size(SDL_Window*, int*, int*) { return false; }
inline void attach_metal_view(SDL_Window*, void*) {}
inline bool drawable_size(SDL_Window*, int*, int*) { return false; }
inline bool screenshot_take_requested() { return false; }
inline uint64_t screenshot_take() { return 0; }
inline void screenshot_failed(uint64_t) {}
template <class... Args> inline void screenshot_submit(Args&&...) {}
}  // namespace mac_embed
