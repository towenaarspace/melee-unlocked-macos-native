// The Brawl Online sidebar (launcher_skin.cpp sidebar()): title, pages, the Beta switch, Bailey, your card and the
// tools row. sw: its width (216, or 190 beside a launcher page: "compact").
// SPDX-License-Identifier: GPL-2.0-or-later
#include "MeleeText.h"
#include "SkinPaint.h"
#include "LobbyPaint.h"
#include "Theme.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace skin {
using namespace theme;

void frame_button(Paint& c, double x, double y, double w, double h, const QString& label, double n, int act, int arg, bool dark) {
  const auto& P = pal();
  const bool hot = !dark && c.hot(act, arg);
  const QColor top = dark ? darker(P.accent, 0.45) : hot ? P.accent_hi : P.accent;
  const QColor bot = dark ? darker(P.accent2, 0.45) : P.accent2;
  const QColor rim = dark ? darker(P.rim, 0.6) : P.rim;
  melee_text::frame(c.p, QRectF(x, y, w, h), top, bot, rim);
  melee_text::draw(c.p, label, x, y + (h - n * 0.78) / 2, n, dark ? QColor(150, 150, 160) : Qt::white, w, 0, Qt::AlignHCenter);
  if (!dark) c.hit(QRectF(x, y, w, h), act, arg);
}

void button(QPainter& p, const QRectF& r, const QString& label, bool accent, bool down, bool disabled) {
  const auto& P = pal();
  const bool on = accent && !disabled;
  const QColor top = on ? (down ? P.accent2 : P.accent) : (down ? P.page : P.raised);
  const QColor bottom = on ? P.accent2 : (down ? P.page : P.raised);
  const QColor rim = on ? P.rim : disabled ? P.soft_page : P.line_strong;
  melee_text::frame(p, r, top, bottom, rim);
  const double n = std::min(accent ? 36.0 : 20.0, r.height() * 0.68);
  const double pad = std::min(10.0, r.width() * 0.05);
  melee_text::draw(p, label, r.x() + pad, r.y() + (r.height() - n * 0.78) / 2, n,
                   disabled ? P.dim : accent ? QColor(Qt::white) : P.text, r.width() - 2 * pad, 0, Qt::AlignHCenter);
}

namespace {
// avatar() without a picture: a circle in one of eight hues from the name, with its first letter.
void initial_avatar(QPainter& p, const QString& name, double x, double y, double px) {
  static const QRgb hues[8] = {0xE05A4E, 0xE89B3A, 0xC9B02E, 0x4FB56A, 0x36A9B8, 0x4C7FE0, 0x8E63D9, 0xD05CA8};
  uint32_t h = 2166136261u;   // FNV-1a over the lowercased name
  for (QChar ch : name.toLower()) for (char b : QString(ch).toUtf8()) { h ^= uint8_t(b); h *= 16777619u; }
  dot(p, x + px / 2, y + px / 2, px, QColor(hues[h % 8]));
  QChar first;
  for (QChar ch : name) if (ch.isLetterOrNumber()) { first = ch.toUpper(); break; }
  if (first.isNull()) return;
  p.save();
  p.setFont(font_px(std::max(9.0, px * 11 / 20), QFont::Bold));
  p.setPen(Qt::white);
  p.drawText(QRectF(x, y, px, px), Qt::AlignCenter, QString(first));
  p.restore();
}
}  // namespace

void paint_sidebar(Paint& c, const State& s, double sw, bool compact, const QImage& art) {
  QPainter& p = c.p;
  const auto& P = pal();
  const double o = sw - kSidebar;
  p.fillRect(QRectF(0, 0, sw, c.H), P.shell);
  p.fillRect(QRectF(sw - 1, 0, 1, c.H), P.soft_shell);
  melee_text::draw(p, QStringLiteral("Melee Unlocked"), 22, 17, 25, QColor(242, 242, 242));

  static const Icon icons[6] = {I_PLAY, I_EYE, I_RULES, I_FILM, I_MODS, I_BUILD};
  static const char* names[6] = {"Play", "Spectate", "Game", "Replays", "Mods", "Build"};
  for (int i = 0; i < 6; ++i) {
    const double y = 52.5 + 40 * i;
    const QRectF r(12, y, 191 + o, 40);
    const bool sel = i == s.nav;
    if (sel) {
      fill_box(p, 12, y, 191 + o, 40, 7, P.raised);
      melee_text::frame(p, r, P.raised, P.raised, P.accent);
    } else if (c.hot(A_NAV, i)) {
      fill_box(p, 12, y, 191 + o, 40, 7, P.raised);
    }
    c.hit(r, A_NAV, i);
    icon(p, icons[i], 24, y + 10, 20, sel ? QColor(Qt::white) : P.text2);
    melee_text::draw(p, QString::fromLatin1(names[i]), 56, y + 11.8, 21, sel ? QColor(Qt::white) : QColor(201, 201, 201), 120 + o);
  }
  double beta_h = 0;
  if (s.beta_switch) {
    frame_button(c, 12, 52.5 + 40 * 6 + 8, 191 + o, 34, s.beta ? QStringLiteral("Leave the Beta") : QStringLiteral("Try the Beta lobby"), 16, A_BETA);
    beta_h = 34 + 8;
  }
  // Stage Builder: "Opponent stages", right under the Beta button and drawn the same way (Windows: launcher_skin.cpp).
  frame_button(c, 12, 52.5 + 40 * 6 + 8 + beta_h, 191 + o, 34,
               s.sb_downloads ? QStringLiteral("Opponent stages: On") : QStringLiteral("Opponent stages: Off"), 16, A_SB_DOWNLOADS);
  beta_h += 34 + 8;

  const double my = c.H - 88.5;   // your card
  // Bailey (or the player's picture) above the card, centred, never past her own pixels.
  if (!art.isNull()) {
    const double top = 302.5 + beta_h, bottom = my - 10, bw = 175 + o, bh = bottom - 14 - top;
    if (bh >= 56) {
      const double native = art.devicePixelRatio();
      // owner 12-18 ("make Bailey smaller"): at most 150 tall and 130 wide, still never past her own pixels
      const double k = std::min({std::min(bw, 130.0) / (art.width() / native), std::min(bh, 150.0) / (art.height() / native), 1.0});
      const double dw = art.width() / native * k, dh = art.height() / native * k;
      const QRectF dst(12 + (191 + o) / 2 - dw / 2, bottom - 14 - dh, dw, dh);
      p.save();
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawImage(dst, art);
      p.restore();
      c.hit(dst, A_RAIL_ART);
    }
  }

  fill_box(p, 12, my, 191 + o, 50.5, 9, P.raised);
  if (s.me.signed_in) {
    c.hit(QRectF(12, my, 191 + o, 50.5), A_ME);   // the card: your YouGame page; the picture on it: your mains
    if (s.lobby.me_known) {
      avatar(p, s.lobby.me.main, 22, my + 10.2, 30, s.me.name.isEmpty() ? s.me.code : s.me.name);
      c.hit(QRectF(22, my + 10.2, 30, 30), A_MY_MAIN);
      tier_badge(p, s.lobby.me_tier >= 0 ? s.lobby.me_tier : core::yglobby::tier_of_rating(s.lobby.me.rating), 163 + o, my + 10.2, 30);
    } else {
      initial_avatar(p, s.me.name.isEmpty() ? s.me.code : s.me.name, 22, my + 10.2, 30);
    }
    const double ny = s.me.code.isEmpty() ? my + (50.5 - 15.6) / 2 : my + 10.9;
#ifdef __APPLE__
    melee_text::draw_literal(p, s.me.name.isEmpty() ? s.me.code : s.me.name, 61, ny, 20, Qt::white, 96 + o);
    if (!s.me.code.isEmpty()) melee_text::draw_literal(p, s.me.code, 61, my + 27, 18, P.dim, 96 + o);
#else
    melee_text::draw(p, s.me.name.isEmpty() ? s.me.code : s.me.name, 61, ny, 20, Qt::white, 96 + o);
    if (!s.me.code.isEmpty()) tx(p, s.me.code, 61, my + 26.5, font(Face::F12), P.dim, 96 + o);
#endif
  } else {
    icon(p, I_PEOPLE, 22, my + 12, 26, P.dim);
    if (s.me.busy && !s.me.message.isEmpty()) {   // the code to type at yougame.co/link, or "Getting a code..."
      melee_text::draw(p, QStringLiteral("Sign in"), 61, my + 10.9, 19, Qt::white, 120 + o);
      tx(p, s.me.message, 61, my + 26.5, font(Face::F12), P.dim, 130 + o);
    } else {
      melee_text::draw(p, QStringLiteral("Sign in"), 61, my + 10.9, 19, Qt::white, 120 + o);
      if (!s.me.message.isEmpty()) tx(p, s.me.message, 61, my + 26.5, font(Face::F12), kAmber, 130 + o);
#ifdef __APPLE__
      else melee_text::draw(p, QStringLiteral("with a YouGame code"), 61, my + 27, 18, P.dim, 130 + o);
#else
      else tx(p, QStringLiteral("with a YouGame code"), 61, my + 26.5, font(Face::F12), P.dim, 130 + o);
#endif
    }
    c.hit(QRectF(12, my, 191 + o, 50.5), A_SIGN_IN);
  }

  // Tools: settings, look and colour, send logs, Discord.
  static const Icon tools[4] = {I_GEAR, I_PALETTE, I_BUG, I_DISCORD};
  const double ty = my + 60.5;
  for (int i = 0; i < 4; ++i) {
    const double x = 12 + (i + 0.5) * (191 + o) / 4 - 9;
    const QRectF r(x - 7, ty - 5, 32, 28);
    if (c.hot(A_TOOL, i)) fill_box(p, r.x(), r.y(), r.width(), r.height(), 6, P.raised);
    icon(p, tools[i], x, ty, 18, P.dim);
    c.hit(r, A_TOOL, i);
  }
  (void)compact;
}

}  // namespace skin
