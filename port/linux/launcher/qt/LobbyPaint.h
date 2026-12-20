// The YouGame lobby in the Brawl Online frame (launcher_skin.cpp play_page, spectate_page, the rail's list, the toast).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "SkinPaint.h"

#include <QFont>

namespace skin {
// code_box: where the "Friends room code or username" box goes (mockup units).
// chat_box (the Beta lobby): where the chat's typing box goes, empty while it shows none.
void paint_play_lobby(Paint& c, const State& s, double bottom, QRectF* code_box, QRectF* chat_box = nullptr);
// The Beta lobby's party card on top of the rail (launcher_skin_beta.inl beta_party); returns where the list starts.
double paint_party(Paint& c, const State& s, double x0, double y);
void paint_spectate(Paint& c, const State& s, double bottom);
void paint_rail_list(Paint& c, const State& s, double x0, double top);
void paint_toast(Paint& c, const QString& text);
bool take_tag_shown();
// A name tag in its Windows look (style: launcher_tag_look.h), at the clock's moment; tag_width() is the box it needs.
void draw_tag(QPainter& p, const QRectF& r, int style, const QString& word, const QFont& f, const QColor& bg);
double tag_width(int style, const QString& word, const QFont& f, double h);   // a name tag was drawn since the last call: its animation wants the next frame
void tier_badge(QPainter& p, int tier, double x, double y, double px);
void avatar(QPainter& p, int main, double x, double y, double px, const QString& name = QString());
}  // namespace skin
