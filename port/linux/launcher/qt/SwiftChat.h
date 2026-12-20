// The Mac app's Windows style hosts the Mac style's SwiftUI chat (port/mac/launcher/Embed.swift, embed.h): the chat
// panel beside the rooms or at the bottom of the rail, and each conversation window docked along the bottom. Apple
// only; elsewhere the Qt chat (LobbyPaint.cpp, ChatWindows.cpp) stays.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <functional>
#include <string>

class QWidget;

namespace swift_chat {
// The Mac app on screen (Qt's cocoa platform); offscreen test runs keep the Qt chat.
bool available();
#ifdef __APPLE__
QWidget* settings(QWidget* parent);
#endif
void style();                                          // the look's colours, from theme::pal()
QWidget* panel(QWidget* parent, bool rail);            // the chat panel
QWidget* conversation(QWidget* parent, const std::string& user);   // one docked conversation (window or tab)
void refresh();                                        // after each tick
void open_channel(const std::string& user);           // the rail's panel shows this conversation
// A conversation's header was dragged by (dx, dy); double_click: put it back.
void on_drag(std::function<void(const std::string& user, double dx, double dy, bool double_click)> fn);
void on_toast(std::function<void(const std::string& text)> fn);
}  // namespace swift_chat
