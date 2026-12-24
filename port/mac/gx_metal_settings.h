// The PC settings panel on the Metal backend: the shared panel (pc_settings.cpp) is run by
// gx_metal_settings.cpp, which sees the host's headers; gx_metal.mm draws ImGui's output with
// Dear ImGui's Metal backend. No Win32 or Objective-C types cross this header.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
namespace gx {
struct RenderOptions;
struct Frame;
namespace metal_settings {
// After ImGui's Metal backend is set up: the panel's ImGui context and state for this window.
void create(void* sdl_window, const RenderOptions& options);
// Before ImGui_ImplMetal_Init: the ImGui context exists only after create().
bool active();
// One panel frame, after ImGui_ImplMetal_NewFrame. Applies what it changed that the window owns
// (full screen); true when a render setting changed.
bool frame(RenderOptions& options, const Frame& frame, int client_w, int client_h, bool widenable);
void destroy();
}  // namespace metal_settings
}  // namespace gx
