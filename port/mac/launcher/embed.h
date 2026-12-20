// The Mac style's chat inside the Windows style (port/linux/launcher/qt, Apple only): the SwiftUI chat panel and
// conversation windows as NSViews the Qt window hosts. The Qt window keeps driving the core; these only read it
// (bridge.h) and send the chat's actions. Main thread only. Views are NSView pointers, retained until released.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

// The look's colours (0xRRGGBB): the accent, the page, the raised boxes, the lines. Call before making views.
void mu_embed_style(unsigned accent, unsigned page, unsigned raised, unsigned line);
// The chat panel: its channels (All, Party, each conversation), the conversation, the typing box. rail: the compact
// one at the bottom of the rail (the chat tabs style).
void* mu_embed_chat(int rail);
// The same complete settings window in the Qt style.
void* mu_embed_settings(void);
// One conversation as a window docked along the bottom (open), or its tab (folded); it follows the core's state.
void* mu_embed_dm(const char* user);
void mu_embed_release(void* view);
// The rail's chat panel shows this conversation (a player's Message, with the chat tabs in the rail).
void mu_embed_open_channel(const char* user);
// After each Qt tick: the views read the core again.
void mu_embed_refresh(void);
// A conversation window's header was dragged by (dx, dy) points since the last call; ended: the drag is over.
// double_click: put it back in its place.
void mu_embed_set_drag(void (*drag)(const char* user, double dx, double dy, int ended, int double_click));
// What the chat says (a refused send, a watch): the Qt window's toast.
void mu_embed_set_toast(void (*toast)(const char* text));

#ifdef __cplusplus
}
#endif
