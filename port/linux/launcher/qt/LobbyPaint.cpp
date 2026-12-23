// The YouGame lobby in the Brawl Online frame (launcher_skin.cpp play_page, spectate_page, rail and the toast), drawn
// from core::yglobby's data in Windows' mockup units. The search box and the room code box are QLineEdits the canvas
// places where these pages leave room for them.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "LobbyPaint.h"
#include "ChatText.h"
#include "MeleeText.h"
#include "Theme.h"
#include "pages/ReplaysPage.h"
#ifdef __APPLE__
#include "../../../mac/launcher/qt_lobby.h"
#endif

#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QFontMetricsF>

#include <algorithm>
#include <cmath>

#include "launcher_yglobby_badges.inc"
#include "launcher_tag_look.h"
#include <QDateTime>

namespace skin {
using namespace theme;
using core::yglobby::Data;
using core::yglobby::Player;

namespace {
const QColor kTier[6] = {QColor(0xD9, 0x90, 0x63), QColor(0xC9, 0xD2, 0xDC), QColor(0xF0, 0xC2, 0x4A),
                         QColor(0x5F, 0xD8, 0xC8), QColor(0x77, 0xBA, 0xF2), QColor(0xFF, 0xC8, 0x57)};
const QColor kBuildCol[4] = {QColor(), QColor(255, 179, 168), QColor(168, 212, 255), QColor(214, 190, 255)};
const QString kDot = QStringLiteral(" · ");
QString q(const std::string& s) { return QString::fromStdString(s); }
// The name without YouGame's #tag, as the Windows lobby shows it.
QString bare(const std::string& s) { const auto h = s.find('#'); return q(h != std::string::npos && h > 0 ? s.substr(0, h) : s); }

void mt(QPainter& p, const QString& s, double x, double y, double n, const QColor& c, double maxw = 0) {
  melee_text::draw(p, s, x, y, n, c, maxw);
}
double mw(const QString& s, double n) { return melee_text::width(s, n); }
#ifdef __APPLE__
using melee_text::draw_literal;
using melee_text::literal_width;
#else
void draw_literal(QPainter& p, const QString& s, double x, double y, double n, const QColor& c, double maxw = 0) {
  mt(p, s, x, y, n, c, maxw);
}
double literal_width(const QString& s, double n) { return mw(s, n); }
#endif

QImage badge_image(int tier) {
  static QImage cache[kBadgeCount];
  tier = std::clamp(tier, 0, kBadgeCount - 1);
  if (cache[tier].isNull())
    cache[tier] = QImage(kBadgeBgra[tier], kBadgeSize, kBadgeSize, kBadgeSize * 4, QImage::Format_ARGB32_Premultiplied).copy();
  return cache[tier];
}
}  // namespace
// A name tag in its Windows look (launcher_yglobby.cpp draw_tag, launcher_tag_look.h), moving with the clock.
namespace { bool g_tag_shown = false; }
namespace {
QColor rgb(uint32_t v, int a = 255) { return QColor((v >> 16) & 255, (v >> 8) & 255, v & 255, a); }
QLinearGradient band(const uint32_t* cols, int n, double x, double w, double t, double period) {
  const double span = w * 2, shift = std::fmod(t / period, 1.0) * span;
  QLinearGradient g(x - shift, 0, x - shift + span, 0);
  for (int i = 0; i < n; ++i) g.setColorAt((double)i / (n - 1), rgb(cols[i]));
  g.setSpread(QGradient::RepeatSpread);
  return g;
}
}  // namespace
void draw_tag(QPainter& p, const QRectF& r, int style, const QString& word, const QFont& f, const QColor& bg) {
  namespace tl = launcher::tag_look;
  g_tag_shown = true;
  const double t = double(QDateTime::currentMSecsSinceEpoch() % 3600000) / 1000.0;
  const double x = r.x(), y = r.y(), w = r.width(), h = r.height();
  const double rad = style == tl::RAINBOW_CAPSULE ? h / 2 : h * 0.29, edge = std::max(1.0, h / 9.5);
  QPainterPath outer; outer.addRoundedRect(r, rad, rad);
  QPainterPath ring; ring.addRoundedRect(r.adjusted(edge / 2, edge / 2, -edge / 2, -edge / 2), std::max(0.0, rad - edge / 2), std::max(0.0, rad - edge / 2));
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  QBrush text(rgb(tl::ink(style)));
  auto sweep = [&](double ph, int alpha, double width) {   // a white light crossing the tag
    const double bw = w * width, bx = x - w * 0.6 + ph * w * 1.9;
    QLinearGradient s(bx, 0, bx + bw, 0);
    s.setColorAt(0, QColor(255, 255, 255, 0)); s.setColorAt(0.5, QColor(255, 255, 255, alpha)); s.setColorAt(1, QColor(255, 255, 255, 0));
    p.save(); p.setClipPath(outer); p.fillRect(QRectF(bx, y, bw, h), s); p.restore();
  };
  switch (style) {
    case tl::RAINBOW_TEXT: text = QBrush(band(tl::kRainbow, 8, x, w, t, 3.0)); break;
    case tl::RAINBOW_OUTLINE: case tl::RAINBOW_CAPSULE:
      p.setPen(QPen(QBrush(band(tl::kRainbow, 8, x, w, t, 3.0)), edge)); p.setBrush(Qt::NoBrush); p.drawPath(ring); break;
    case tl::PURPLE_RAINBOW_GEAR: {
      uint32_t cols[8]; bool shine = false; double at = 0;
      tl::gear_colours(t, cols, &shine, &at);
      p.fillPath(outer, band(cols, 8, x, w, t, 4.0));
      if (shine) sweep(at, 150, 0.4);
      const double gs = h * 0.78 * 0.86, gx = x + h * 0.48, gy = y + h * 0.5;   // the gear, one turn every 2.4 s
      p.save(); p.translate(gx, gy); p.rotate(std::fmod(t / 2.4 * 360.0, 360.0));
      theme::icon(p, theme::I_GEAR, -gs / 2, -gs / 2, gs, rgb(0x1B1424)); p.restore();
      break;
    }
    case tl::SHINE: {
      p.fillPath(outer, rgb(tl::mix((uint32_t)bg.rgb() & 0xFFFFFF, 0x9363D6, 0.32)));
      const double ph = std::fmod(t / 2.6, 1.0);
      if (ph > 0.6) sweep((ph - 0.6) / 0.4, 140, 0.4);
      break;
    }
    case tl::RAINBOW_SOFT: p.fillPath(outer, band(tl::kRainbow, 8, x, w, t, 6.0)); p.fillPath(outer, QColor(bg.red(), bg.green(), bg.blue(), 38)); break;
    case tl::PURPLE_PINK: p.fillPath(outer, band(tl::kPurplePink, 3, x, w, t, 4.0)); break;
    case tl::HEART_PURPLE: {
      p.fillPath(outer, band(tl::kHers, 8, x, w, t, 5.0));
      const double hs = h * 0.42 * tl::heart_scale(t), cx = x + h * 0.48, cy = y + h * 0.53;
      QPainterPath heart; heart.moveTo(cx, cy + hs * 0.55);
      heart.cubicTo(cx - hs * 0.9, cy - hs * 0.05, cx - hs * 0.55, cy - hs * 0.75, cx, cy - hs * 0.30);
      heart.cubicTo(cx + hs * 0.55, cy - hs * 0.75, cx + hs * 0.9, cy - hs * 0.05, cx, cy + hs * 0.55);
      p.fillPath(heart, rgb(0xFF8FD0));
      break;
    }
    case tl::RED_SHINE: {
      QLinearGradient g(0, y, 0, y + h); g.setColorAt(0, rgb(0xFF5A5F)); g.setColorAt(1, rgb(0xB81E25)); p.fillPath(outer, g);
      const double sx = x - h + std::fmod(t * 0.6, 1.6) / 1.6 * (w + 2 * h);
      QPainterPath glint; glint.moveTo(sx, y + h); glint.lineTo(sx + h * 0.5, y); glint.lineTo(sx + h * 1.2, y); glint.lineTo(sx + h * 0.7, y + h); glint.closeSubpath();
      p.save(); p.setClipPath(outer); p.fillPath(glint, QColor(255, 255, 255, 110)); p.restore();
      break;
    }
    case tl::WII: {
      QLinearGradient g(0, y, 0, y + h); g.setColorAt(0, rgb(0xFFFFFF)); g.setColorAt(1, rgb(0xDDE2E6)); p.fillPath(outer, g);
      p.setPen(QPen(rgb(0x34BEED), edge)); p.setBrush(Qt::NoBrush); p.drawPath(ring);
      break;
    }
    case tl::RED: { QLinearGradient g(0, y, 0, y + h); g.setColorAt(0, rgb(0xF0484B)); g.setColorAt(1, rgb(0xC8262C)); p.fillPath(outer, g); break; }
    case tl::SPIN_BORDER: default: {   // a turning purple / pink / blue edge
      QConicalGradient g(r.center(), std::fmod(t * 120.0, 360.0));
      g.setColorAt(0, rgb(0x9363D6)); g.setColorAt(0.35, rgb(0xFF8FD0)); g.setColorAt(0.7, rgb(0x5BC0FF)); g.setColorAt(1, rgb(0x9363D6));
      p.setPen(QPen(QBrush(g), edge)); p.setBrush(Qt::NoBrush); p.drawPath(ring);
      break;
    }
  }
  const double lead = tl::lead(style, h);
  p.setPen(QPen(text, 1)); p.setFont(f);
  p.drawText(QRectF(x + lead, y + h * 0.04, w - lead, h), Qt::AlignCenter, word);
  p.restore();
}
double tag_width(int style, const QString& word, const QFont& f, double h) {
  return text_width(f, word) + 10 + launcher::tag_look::lead(style, h);
}
bool take_tag_shown() { const bool s = g_tag_shown; g_tag_shown = false; return s; }

// The rank badge (launcher_yglobby.cpp badge()): the baked art, or a dashed ring with a ? when unranked.
void tier_badge(QPainter& p, int tier, double x, double y, double px) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  if (tier < 0) {
    QPen pen(QColor(0xAE, 0xB8, 0xC8), std::max(1.0, px / 11));
    pen.setDashPattern({std::max(2.0, px / 6) / pen.widthF(), std::max(2.0, px / 10) / pen.widthF()});
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const double in = std::max(1.0, px / 10);
    p.drawEllipse(QRectF(x + in, y + in, px - 2 * in, px - 2 * in));
    p.setFont(font_px(std::max(9.0, px * 11 / 20), QFont::Bold));
    p.setPen(QColor(0xD7, 0xDE, 0xEA));
    p.drawText(QRectF(x, y, px, px), Qt::AlignCenter, QStringLiteral("?"));
  } else {
    p.drawImage(QRectF(x, y, px, px), badge_image(tier));
  }
  p.restore();
}

// A player's picture (launcher_skin.cpp avatar()): their main's stock icon, else the name's letter on its own colour,
// else a plain avatar.
void avatar(QPainter& p, int main, double x, double y, double px, const QString& name) {
  if (main >= 0) {
    const QImage icon = pages::stock_icon(main, 0, int(std::lround(px * 2)));
    if (!icon.isNull()) {
      p.save();
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawImage(QRectF(x, y, px, px), icon);
      p.restore();
      return;
    }
  }
  if (!name.isEmpty()) {
    static const QColor kHues[8] = {QColor(0xE0, 0x5A, 0x4E), QColor(0xE8, 0x9B, 0x3A), QColor(0xC9, 0xB0, 0x2E), QColor(0x4F, 0xB5, 0x6A),
                                    QColor(0x36, 0xA9, 0xB8), QColor(0x4C, 0x7F, 0xE0), QColor(0x8E, 0x63, 0xD9), QColor(0xD0, 0x5C, 0xA8)};
    unsigned h = 2166136261u;
    for (QChar c : name) h = (h ^ unsigned(c.toLower().unicode())) * 16777619u;
    dot(p, x + px / 2, y + px / 2, px, kHues[h % 8]);
    QChar first;
    for (QChar c : name) if (c.isLetterOrNumber()) { first = c.toUpper(); break; }
    if (!first.isNull()) {
      p.save();
      p.setFont(font_px(std::max(9.0, px * 11 / 20), QFont::Bold));
      p.setPen(Qt::white);
      p.drawText(QRectF(x, y, px, px), Qt::AlignCenter, QString(first));
      p.restore();
    }
    return;
  }
  dot(p, x + px / 2, y + px / 2, px, pal().raised);
  icon(p, I_PERSON, x + px * 0.2, y + px * 0.2, px * 0.6, pal().dim);
}

// The outlined small button (.obtn): Join in the accent, Watch with an eye.
void outline_button(Paint& c, double x, double y, double w, double h, const QString& label, bool accent, bool eye, int act, int arg) {
  QPainter& p = c.p;
  const auto& P = pal();
  c.hit(QRectF(x, y, w, h), act, arg);
  if (c.hot(act, arg)) fill_box(p, x, y, w, h, 6, P.raised);
  line_box(p, x, y, w, h, 6, accent ? P.accent : P.line_strong);
  const QColor col = accent ? P.accent : P.text;
  const QFont f13 = font(Face::F13);
#ifdef __APPLE__
  // Prefer a complete action label to the optional eye on narrow rows.
  if (text_width(f13, label) + 19 > w - 6) eye = false;
  if (text_width(f13, label) > w - 6) {
    melee_text::draw(p, label, x + 3, y + (h - 14) / 2, 18, col, w - 6, 0, Qt::AlignHCenter);
    return;
  }
#endif
  const double tw = text_width(f13, label), cw = (eye ? 19 : 0) + tw, cx = x + (w - cw) / 2;
  if (eye) icon(p, I_EYE, cx, y + (h - 14) / 2, 14, col);
  tx(p, label, cx + (eye ? 19 : 0), y + (h - 17) / 2, f13, col);
}

QString lobby_status(const char* what) { return q(core::yglobby::status_line(what)); }

// ---------------------------------------------------------------- the Play page: queues, your rank, public rooms
void paint_beta_split(Paint& c, const State& s, double bottom, QRectF* code_box, QRectF* chat_box);
void paint_play_lobby(Paint& c, const State& s, double bottom, QRectF* code_box, QRectF* chat_box) {
  if (chat_box) *chat_box = QRectF();
  QPainter& p = c.p;
  const auto& P = pal();
  const Data& d = s.lobby;
  const QFont f12 = font(Face::F12), f13 = font(Face::F13), f13b = font(Face::F13b), f15 = font(Face::F15), f30 = font(Face::F30);
  if (d.known) {
    const double tx0 = 244 + mw(QStringLiteral("Play"), 46) + 14;
    dot(p, tx0 + 3.5, 45, 7, kOk);
    tx(p, (d.online == 1 ? L10a(QStringLiteral("%1 player in-game")) : L10a(QStringLiteral("%1 players in-game"))).arg(d.online), tx0 + 13, 36.5, f13, P.text2);
  }
  if (d.preview) {   // lobbypreview=1: sample data, marked as Windows marks it
    const double x = 244 + mw(QStringLiteral("Play"), 46) + 14 + (d.known ? text_width(f13, L10a(QStringLiteral("%1 players in-game")).arg(d.online)) + 26 : 0);
    const double w = text_width(font(Face::F11b), QStringLiteral("Preview")) + 14;
    fill_box(p, x, 37, w, 18, 9, P.raised);
    tx(p, QStringLiteral("Preview"), x + 7, 38.5, font(Face::F11b), kAmber);
  }
  // The queues and your rank: the card and the list below it follow the page's right edge (c.R).
  const double dx = c.R - 964;
  fill_box(p, 244, 80, 720 + dx, 130, 10, P.raised);
  const QString qn[3] = {QStringLiteral("Play unranked"), QStringLiteral("Play ranked"), QStringLiteral("Play 2v2")};
  for (int i = 0; i < 3; ++i) {
    const double y = 92 + 37 * i;
    frame_button(c, 264, y, 190, 32, qn[i], 21, A_QUEUE, i, s.busy);
    if (d.known) {
      icon(p, i == 2 ? I_FRIEND : I_PEOPLE, 468, y + 8.5, 15, P.text2);
      tx(p, L10a(QStringLiteral("%1 in queue")).arg(d.waiting[i]), 488, y + 7.5, f13, P.text2);
    }
  }
  {
    const int t = d.me_known ? d.me_tier : -1;
    QString l1, l3;
    QColor c1 = P.text2;
    bool big = false;
    if (!d.me_known) { l1 = QStringLiteral("Not signed in"); l3 = QStringLiteral("Sign in on YouGame to see your rank"); }
    else if (t >= 0) {
      const QString tier = core::yglobby::tier_name(t);
      l1 = q(d.me_label).startsWith(tier) ? q(d.me_label) : tier;
      c1 = kTier[t];
      big = true;
      if (d.me_matches >= 0) l3 = (d.me_matches == 1 ? L10a(QStringLiteral("%1 ranked match")) : L10a(QStringLiteral("%1 ranked matches"))).arg(d.me_matches);
      if (d.me_wins >= 0 && d.me_losses >= 0)
        l3 = L10a(QStringLiteral("%1 ranked sets")).arg(d.me_matches) + kDot + QStringLiteral("%1W-%2L").arg(d.me_wins).arg(d.me_losses);
    } else { l1 = QStringLiteral("Unranked"); l3 = d.me_label.empty() ? QStringLiteral("Play ranked to place") : q(d.me_label); }
    const bool spark = big && d.me_history.size() >= 2;
    const double tw = std::max({140.0, text_width(f15, l1), text_width(f12, l3)});
    const double h = big ? (spark ? 101.5 : 72) : 40, top = 80 + (130 - std::max(76.0, h)) / 2 + std::max(0.0, (76 - h) / 2);
    const double bx = 944 + dx - tw - 16 - 76, by = 80 + (130 - 76) / 2.0;
    tier_badge(p, t, bx, by, 76);
    const double x = bx + 92;
    tx(p, l1, x, top, f15, c1);
    if (big) {
      tx(p, QString::number(d.me.rating), x, top + 17, f30, P.text);
      if (!l3.isEmpty()) tx(p, l3, x, top + 54.5, f12, P.dim, tw);
    } else {
      tx(p, l3, x, top + 24, f12, P.dim, tw);
    }
    if (spark) {   // your ratings as this launcher saw them
      const auto& v = d.me_history;
      const int lo = *std::min_element(v.begin(), v.end()), hi = *std::max_element(v.begin(), v.end());
      QPainterPath path;
      for (size_t i = 0; i < v.size(); ++i) {
        const QPointF pt(x + double(i) / (v.size() - 1) * 140, top + 76.5 + 22 - 2 - double(v[i] - lo) / std::max(1, hi - lo) * (22 - 4));
        if (i == 0) path.moveTo(pt); else path.lineTo(pt);
      }
      p.save();
      p.setRenderHint(QPainter::Antialiasing);
      p.setPen(QPen(c1, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawPath(path);
      p.restore();
    }
  }
  if (s.beta) { paint_beta_split(c, s, bottom, code_box, chat_box); return; }   // the lobby beta: rooms beside the chat
  // Public rooms.
  const double rt = 226, rb = bottom - 50;
  line_box(p, 244, rt, 720 + dx, rb - rt, 10, P.line_strong);
  mt(p, QStringLiteral("Public rooms"), 261, 247, 23, Qt::white);
  const QString room_label = QStringLiteral("Create room");
  const double cw = mw(room_label, 20) + 32, cx = 947 + dx - cw;
  frame_button(c, cx, 239, cw, 34, room_label, 20, A_CREATE);
  const double kx = cx - 10 - 200;
  line_box(p, kx, 239, 200, 34, 7, P.line_strong);
  {
    const double jw = text_width(f13b, QStringLiteral("Join")) + 20, jx = kx + 200 - 5 - jw;
    c.hit(QRectF(jx, 243, jw, 26), A_JOIN_CODE);
    if (c.hot(A_JOIN_CODE)) fill_box(p, jx, 243, jw, 26, 5, P.raised);
    tx(p, QStringLiteral("Join"), jx + 10, 247.5, f13b, P.accent);
    if (code_box) *code_box = QRectF(kx + 11, 248, jx - 4 - (kx + 11), 17);
  }
  {
    const double sw = text_width(f13, QStringLiteral("Standard")), sx = kx - 10 - sw;
    tx(p, QStringLiteral("Standard"), sx, 247.5, f13, P.text2);
    icon(p, I_RULES, sx - 5 - 17, 247.5, 17, P.text2);
  }
  hline(p, 245, 285, 718 + dx, P.soft_page);
  double y = 286;
  if (!d.known || d.rooms.empty()) {
    tx_wrap(p, d.known ? QStringLiteral("No public rooms right now. Create one!") : lobby_status("public rooms"),
            QRectF(264, y + 30, 680 + dx, 60), f13, P.dim);
    return;
  }
  const int skip = std::clamp(s.list_skip, 0, std::max(0, int(d.rooms.size()) - 1));
  for (int i = skip; i < int(d.rooms.size()); ++i) {
    const auto& r = d.rooms[size_t(i)];
    if (y + 54 > rb - 2) break;
    if (i > skip) hline(p, 245, y - 1, 718 + dx, P.soft_page);
    double ix = 261;
    for (int m : r.members) { if (ix > 340) break; avatar(p, m, ix, y + 15.5, 22); ix += 24; }
    if (r.members.empty())
      for (int k = 0; k < std::max(1, r.players) && ix <= 340; ++k, ix += 24)
        avatar(p, -1, ix, y + 15.5, 22, k == 0 ? bare(r.host.empty() ? r.name : r.host) : QString());
    draw_literal(p, bare(r.name), 365, y + 10.8, 19, QColor(240, 240, 240), 380 + dx);
    double sx = 365;
    const double sy = y + 29.6;
    sx += tx(p, r.host.empty() ? q(r.code) : bare(r.host), sx, sy, f12, P.dim);
    if (r.build > 0 && r.build < 4) {
      sx += tx(p, kDot, sx, sy, f12, P.dim);
      sx += tx(p, core::yglobby::build_name(r.build), sx, sy, f12, kBuildCol[r.build]);
    }
    sx += tx(p, kDot + (r.native_mode == "squad" ? QStringLiteral("Squad Strike") : r.mode == 1 ? QStringLiteral("Teams") : r.mode == 2 ? QStringLiteral("FFA") : QStringLiteral("1v1")),
             sx, sy, f12, P.dim);
    if (!r.rules.empty()) {
      sx += tx(p, kDot, sx, sy, f12, P.dim);
      icon(p, I_RULES, sx, sy + 2, 11, P.dim);
      tx(p, QStringLiteral(" ") + q(r.rules), sx + 11, sy, f12, P.dim, std::max(1.0, 740 + dx - sx - 11));
    }
    tx(p, QStringLiteral("%1/%2").arg(r.players).arg(r.size), 759 + dx, y + 18, f13, P.text2, 32, Qt::AlignRight);
    tx(p, r.in_game ? QStringLiteral("In game") : QStringLiteral("Waiting"), 803 + dx, y + 18, f13, r.in_game ? kAmber : kOk);
#ifdef __APPLE__
    if (!r.supported) tx(p, QStringLiteral("Unsupported"), 876 + dx, y + 18, f12, P.dim, 78, Qt::AlignHCenter);
    else
#endif
    if (r.in_game) outline_button(c, 883 + dx, y + 11.5, 64, 30, QStringLiteral("Watch"), false, true, A_ROOM, i);
    else if (r.players >= r.size) {
      line_box(p, 883 + dx, y + 11.5, 64, 30, 6, P.line_strong);
      tx(p, QStringLiteral("Full"), 883 + dx, y + 18, f13, P.dim, 64, Qt::AlignHCenter);
    } else outline_button(c, 883 + dx, y + 11.5, 64, 30, QStringLiteral("Join"), true, false, A_ROOM, i);
    y += 54;
  }
}

// ---------------------------------------------------------------- the Spectate page: the featured match, then the rest
void paint_spectate(Paint& c, const State& s, double bottom) {
  QPainter& p = c.p;
  const auto& P = pal();
  const Data& d = s.lobby;
  const QFont f12 = font(Face::F12), f13 = font(Face::F13);
  const double dx = c.R - 964;   // the page's right edge past the 1264 px window's
  if (!d.live.empty()) {
    const double tx0 = 244 + mw(QStringLiteral("Spectate"), 46) + 14;
#ifdef __APPLE__
    if (tx0 < 457) {
#endif
    dot(p, tx0 + 3.5, 45, 7, kLiveRed);
    tx(p, QStringLiteral("%1 %2").arg(d.live.size()).arg(d.live.size() == 1 ? QStringLiteral("live match") : QStringLiteral("live matches")),
       tx0 + 13, 36.5, f13, P.text2);
#ifdef __APPLE__
    }
#endif
  }
  if (!d.known || d.live.empty()) {
    tx_wrap(p, d.known ? QStringLiteral("No friends' matches are available to watch right now.") : lobby_status("matches being played"),
            QRectF(264, 140, 680 + dx, 60), f13, P.dim);
    return;
  }
  const auto& top = d.live.front();
  fill_box(p, 244, 80, 720 + dx, 164, 10, P.raised);
  fill_box(p, 266, 98, 47, 20, 9, QColor(0x5A, 0x1F, 0x26));
  tx(p, QStringLiteral("● Live"), 274, 100, f12, QColor(0xFF, 0x8F, 0x8F));
  tx(p, q(top.what) + (top.game.empty() ? QString() : kDot + q(top.game)), 323.1, 100, f12, P.dim, 500 + dx);
  if (top.viewers >= 0) {
    const QString n = QString::number(top.viewers);
    const double nw = text_width(f13, n);
    tx(p, n, 942 + dx - nw, 99.5, f13, P.text2);
    icon(p, I_EYE, 942 + dx - nw - 5 - 15, 100.5, 15, P.text2);
  }
  {
    auto side_w = [&](const std::vector<core::yglobby::Side>& v) {
      double w = 0;
      for (const auto& x : v) w += (w ? 8 : 0) + 52 + 8 + literal_width(bare(x.name), 21);
      return w;
    };
    const bool two = !top.a.empty() && !top.b.empty();
    const double vsw = mw(QStringLiteral("vs"), 26), total = side_w(top.a) + (two ? 52 + vsw : 0) + side_w(top.b);
#ifdef __APPLE__
    if (total > 670) {
      auto team = [&](const auto& players, double x) {
        if (players.empty()) return;
        const double slot = std::min(32., 64. / players.size());
        double y = 156 - slot * players.size() / 2;
        for (const auto& member : players) {
          avatar(p, member.main, x, y, slot - 2, bare(member.name));
          draw_literal(p, bare(member.name), x + slot + 5, y + 3, std::min(21., slot - 3), Qt::white, 254);
          y += slot;
        }
      };
      team(top.a, 268);
      if (two) mt(p, QStringLiteral("vs"), 604 - vsw / 2, 146, 26, P.dim);
      team(top.b, 640);
    } else {
#endif
    double x = 604 + dx / 2 - total / 2;
    const double cy = 156;
    for (const auto& x2 : top.a) { avatar(p, x2.main, x, cy - 26, 52); x += 60; draw_literal(p, bare(x2.name), x, cy - 8.2, 21, Qt::white); x += literal_width(bare(x2.name), 21) + 8; }
    if (two) { x += 18; mt(p, QStringLiteral("vs"), x, cy - 10.1, 26, P.dim); x += vsw + 26; }
    for (const auto& x2 : top.b) { draw_literal(p, bare(x2.name), x, cy - 8.2, 21, Qt::white); x += literal_width(bare(x2.name), 21) + 8; avatar(p, x2.main, x, cy - 26, 52); x += 60; }
#ifdef __APPLE__
    }
#endif
  }
  frame_button(c, 494 + dx / 2, 194, 220, 32, QStringLiteral("Watch"), 21, A_WATCH_LIVE, 0);
  if (d.live.size() == 1) return;
  const double lt = 260, lb = bottom - 50;
  line_box(p, 244, lt, 720 + dx, lb - lt, 10, P.line_strong);
  mt(p, QStringLiteral("Live now"), 261, 273, 23, Qt::white);
  hline(p, 245, 302.9, 718 + dx, P.soft_page);
  double y = 303.9;
  const int skip = std::clamp(s.list_skip, 0, std::max(0, int(d.live.size()) - 2));
  for (int i = 1 + skip; i < int(d.live.size()); ++i) {
    const auto& m = d.live[size_t(i)];
    if (y + 54 > lb - 2) break;
    if (i > 1 + skip) hline(p, 245, y - 1, 718 + dx, P.soft_page);
    double x = 261;
    auto side = [&](const std::vector<core::yglobby::Side>& v) {
      for (const auto& x2 : v) {
        if (x > 600 + dx) return;
        avatar(p, x2.main, x, y + 15, 24, bare(x2.name));
        draw_literal(p, bare(x2.name), x + 30, y + 19.1, 19, QColor(240, 240, 240), std::min(140.0, 630 + dx - x));
        x += 30 + std::min(140.0, literal_width(bare(x2.name), 19)) + 10;
      }
    };
    side(m.a);
    if (!m.a.empty() && !m.b.empty()) x += tx(p, QStringLiteral("vs"), x, y + 18.5, f12, P.dim) + 10;
    side(m.b);
    tx(p, q(m.what) + (m.game.empty() ? QString() : kDot + q(m.game)), 645 + dx, y + 18.5, f12, P.dim, 170);
    if (m.viewers >= 0) { icon(p, I_EYE, 827 + dx, y + 19.5, 14, P.text2); tx(p, QString::number(m.viewers), 846 + dx, y + 18, f13, P.text2); }
    outline_button(c, 883 + dx, y + 11.5, 64, 30, QStringLiteral("Watch"), false, true, A_WATCH_LIVE, i);
    y += 54;
  }
}

// ---------------------------------------------------------------- the rail's list (launcher_skin.cpp rail())
void paint_rail_list(Paint& c, const State& s, double x0, double top) {
  QPainter& p = c.p;
  const auto& P = pal();
  const Data& d = s.lobby;
  const QFont f11b = font(Face::F11b), f12 = font(Face::F12), f13 = font(Face::F13);
  double y = top;
  const double bottom = c.H - s.rail_chat_h;   // the chat tabs in the rail stand below the list
  if (!d.known || d.players.empty()) {
    const QRectF r(x0 + 8, y + 60, 231, 80);
    const QString msg = !d.known ? lobby_status("who's online") : !d.players_known ? QStringLiteral("Sign in to see who's online.")
                                                                                    : QStringLiteral("Nobody else is online right now.");
    if (d.known && !d.players_known) c.hit(r, A_SIGN_IN);
    tx_wrap(p, msg, r, f13, P.dim);
    return;
  }
#ifdef __APPLE__
  const QString filter = s.search.trimmed();
  auto matches = [&](const Player& pl) {
    return filter.isEmpty() || q(pl.name).contains(filter, Qt::CaseInsensitive) || q(pl.code).contains(filter, Qt::CaseInsensitive);
  };
#else
  const QString filter = s.search.toLower();
  auto matches = [&](const Player& pl) { return filter.isEmpty() || bare(pl.name).toLower().contains(filter); };
#endif
  int friends = 0, others = 0;
  for (const auto& pl : d.players) if (matches(pl)) (pl.friend_ ? friends : others)++;
  if (s.rail_tab == 1) others = 0;
  if (!friends && !others) {
    const QString msg = !filter.isEmpty() ? L10a(QStringLiteral("No one here matches “%1”.")).arg(s.search)
                        : s.rail_tab == 1 ? QStringLiteral("None of your friends are online.") : QStringLiteral("Nobody else is online right now.");
    tx_wrap(p, msg, QRectF(x0 + 8, y + 40, 231, 60), f13, P.dim);
    if (!filter.isEmpty()) {
      const QString add = L10a(QStringLiteral("Add “%1” as a friend")).arg(s.search);
      tx(p, add, x0 + 8, y + 100, f13, c.hot(A_ADD_TYPED) ? QColor(Qt::white) : P.accent, 231, Qt::AlignHCenter);
      c.hit(QRectF(x0 + 8, y + 96, 231, 24), A_ADD_TYPED);
    }
    return;
  }
  std::vector<int> list;
  for (int i = 0; i < int(d.players.size()); ++i) if (d.players[size_t(i)].friend_ && matches(d.players[size_t(i)]) && friends) list.push_back(i);
  for (int i = 0; i < int(d.players.size()); ++i) if (!d.players[size_t(i)].friend_ && matches(d.players[size_t(i)]) && others) list.push_back(i);
  const int skip = std::clamp(s.rail_skip, 0, std::max(0, int(list.size()) - 1));
  int last = -1;
  for (int k = skip; k < int(list.size()); ++k) {
    const int index = list[size_t(k)];
    const Player& pl = d.players[size_t(index)];
    const int sec = pl.friend_ ? 0 : 1;
    if (sec != last) {
      if (y + 26 + 45 > bottom - 4) break;
      tx(p, sec == 0 ? QStringLiteral("Friends") : QStringLiteral("Everyone"), x0 + 6, y + 8, f12, P.dim);
      y += 26;
      last = sec;
    }
    const bool build = pl.build > 0 && pl.build < 4;
    const double block = 13.26 + 3 + 16 + (build ? 16 : 0), content = std::max({33.0, block, s.elo ? 40.0 : 0.0}), h = content + 12;
    if (y + h > bottom - 4) break;
    if (!pl.you) c.hit(QRectF(x0, y, 247, h), A_PLAYER, index);
    if (c.hot(A_PLAYER, index)) fill_box(p, x0, y + 1, 247, h - 2, 7, P.raised);
    const double ay = y + (h - 33) / 2;
    avatar(p, pl.main, x0 + 6, ay, 30, bare(pl.name));
    if (!pl.hidden) { dot(p, x0 + 33, ay + 30, 10, P.shell); dot(p, x0 + 33, ay + 30, 6, pl.in_match ? kAmber : kOk); }
    const double ty = y + 6 + (content - block) / 2;
    double nx = x0 + 42;
    if (pl.friend_) { icon(p, I_FRIEND, nx, ty + 0.6, 12, P.accent); nx += 18; }
    {
      const QString shown = pl.you ? bare(pl.name) + QStringLiteral(" (you)") : bare(pl.name);
      const QString tag = q(pl.tag);
      const double tw = tag.isEmpty() ? 0 : text_width(f11b, tag) + 10 + launcher::tag_look::lead(pl.tag_look, 14);
      const double room = x0 + 177 - nx - (tag.isEmpty() ? 0 : tw + 5);
      draw_literal(p, shown, nx, ty, 17, pl.tag_name ? QColor((pl.tag_name >> 16) & 255, (pl.tag_name >> 8) & 255, pl.tag_name & 255) : QColor(240, 240, 240), room);
      if (!tag.isEmpty()) {   // the tag after the name (the Windows look's colours are animated; Qt shows it plainly)
        const double px = nx + std::min(literal_width(shown, 17), room) + 5, py = ty + (17 * 0.78 - 14) / 2;
        // the Windows look (owner 12-17: "DEV tags animated the same way"); a plain Wii tag without a look of its own
        draw_tag(p, QRectF(px, py, tw, 14), pl.tag_look ? pl.tag_look : (pl.wii ? launcher::tag_look::WII : launcher::tag_look::SPIN_BORDER),
                 tag, f11b, P.shell);
      }
    }
    const int t = core::yglobby::tier_of_rating(pl.rating);
    double sx = x0 + 42;
    const double sy = ty + 16.26;
    const bool watchable = !pl.watch_room.empty() && !pl.you;
    if (!pl.hidden) {
      const QString state = watchable ? QStringLiteral("In match") : !pl.party.empty() ? (pl.party_locked ? QStringLiteral("In a party (password)") : QStringLiteral("In a party")) : pl.in_match ? QStringLiteral("In match")
                            : !pl.searching.empty() ? QStringLiteral("Searching ") + q(pl.searching) : QStringLiteral("Online");
      const QColor col = watchable ? kAmber : !pl.party.empty() ? kOk : pl.in_match ? kAmber : !pl.searching.empty() ? kOk : P.dim;
      sx += tx(p, state, sx, sy, f12, col);
    }
    if (!s.elo || t < 0) {
      if (!pl.hidden) sx += tx(p, kDot, sx, sy, f12, P.dim);
      tx(p, t >= 0 ? QString(core::yglobby::tier_name(t)) : QStringLiteral("No rank yet"), sx, sy, f12, t >= 0 ? kTier[t] : P.dim);
    }
    if (build) tx(p, core::yglobby::build_name(pl.build), x0 + 42, sy + 16, f12, kBuildCol[pl.build], 135);
    if (watchable) {
      const bool hot = c.hot(A_WATCH_PLAYER, index);
      if (hot) fill_box(p, x0 + 178, y + (h - 26) / 2, 28, 26, 5, P.soft_page);
      icon(p, I_EYE, x0 + 184, y + (h - 16) / 2, 16, hot ? P.text : P.accent);
      c.hit(QRectF(x0 + 178, y + (h - 26) / 2, 28, 26), A_WATCH_PLAYER, index);
    }
    const double by = s.elo ? y + 6 + (content - 40) / 2 : y + (h - 22) / 2;
    tier_badge(p, t, x0 + 213, by, 22);
    if (s.elo) tx(p, pl.rating >= 0 ? QString::number(pl.rating) : QStringLiteral("–"), x0 + 207, by + 23, f11b, t >= 0 ? kTier[t] : P.dim, 34, Qt::AlignHCenter);
    y += h;
  }
}

// The toast at the top of the page column (owner 12-05: never over the chats on the bottom edge), for four seconds.

// ---------------------------------------------------------------- the Beta lobby (launcher_skin_beta.inl)
// beta_play_page: Public rooms on the left and Chat on the right (Windows' default split, 425 and 283 wide).
void paint_beta_split(Paint& c, const State& s, double bottom, QRectF* code_box, QRectF* chat_box) {
  QPainter& p = c.p;
  const auto& P = pal();
  const Data& d = s.lobby;
  const QFont f11 = font(Face::F11), f12 = font(Face::F12), f13 = font(Face::F13), f13b = font(Face::F13b);
#ifdef __APPLE__
  const double rt = 226, rb = bottom - 50, RL = 244, RW = mac_lobby::room_width(s.rooms_width, p.worldTransform().m11());
  const double CL = RL + RW + 12, CW = c.W - kRail - 28 - CL;
  fill_box(p, RL + RW + 4, (rt + rb) / 2 - 22, 4, 44, 2, P.line_strong);
#else
  const double rt = 226, rb = bottom - 50, RL = 244, RW = 425, CL = RL + RW + 12, CW = c.R - CL;   // the chat takes a wider window
#endif
  // Public rooms
  line_box(p, RL, rt, RW, rb - rt, 10, P.line_strong);
#ifndef __APPLE__
  mt(p, QStringLiteral("Public rooms"), 261, rt + 21, 23, Qt::white);
#else
  double title_space = RW - 34;
#endif
  const bool in_room = s.party.active;
  bool listed = false;
  for (const auto& r : d.rooms) listed |= in_room && r.code == s.party.code;
  if (!in_room || listed) {
    const QString label = in_room ? QStringLiteral("Leave room") : QStringLiteral("Create room");
#ifdef __APPLE__
    const double cw = std::min(RW * .48, mw(label, 21) + 30), cx = RL + RW - 18 - cw;
    title_space = cx - 271;
#else
    const double cw = mw(label, 21) + 30, cx = RL + RW - 18 - cw;
#endif
    frame_button(c, cx, rt + 14, cw, 32, label, 21, in_room ? A_LEAVE_ROOM : A_CREATE);
  } else if (s.party.hosting) {
#ifdef __APPLE__
    const double cw = std::min(RW * .48, mw(QStringLiteral("Create room"), 21) + 30), cx = RL + RW - 18 - cw;
    title_space = cx - 271;
#else
    const double cw = mw(QStringLiteral("Create room"), 21) + 30, cx = RL + RW - 18 - cw;
#endif
    frame_button(c, cx, rt + 14, cw, 32, QStringLiteral("Create room"), 21, A_PARTY_START, 0, !s.party.can_start);
    if (!s.party.can_start) c.hit(QRectF(cx, rt + 14, cw, 32), A_PARTY_START);   // dark still says why
  }
#ifdef __APPLE__
  mt(p, QStringLiteral("Public rooms"), 261, rt + 21, 23, Qt::white, title_space);
#endif
  hline(p, RL + 1, rt + 59, RW - 2, P.soft_page);
  const double jy = rt + 69, jx = RL + RW - 77;
  fill_box(p, RL + 15, jy, RW - 30, 32, 7, P.page);
  line_box(p, RL + 15, jy, RW - 30, 32, 7, P.line_strong);
  frame_button(c, jx, jy + 3, 57, 26, QStringLiteral("Join"), 15, A_JOIN_CODE);
  if (code_box) *code_box = QRectF(RL + 25, jy + 8, jx - 7 - (RL + 25), 17);
  double y = rt + 110;
  if (!d.known || d.rooms.empty()) {
    tx_wrap(p, d.known ? QStringLiteral("No public rooms right now. Create one!") : lobby_status("public rooms"),
            QRectF(RL + 20, y + 30, RW - 40, 60), f13, P.dim);
  } else {
    const double right = RL + RW;
    const int skip = std::clamp(s.list_skip, 0, std::max(0, int(d.rooms.size()) - 1));
    for (int i = skip; i < int(d.rooms.size()); ++i) {
      const auto& r = d.rooms[size_t(i)];
      if (y + 57.5 > rb - 2) break;
      if (i > skip) hline(p, RL + 1, y - 1, RW - 2, P.soft_page);
      const QString status = r.in_game ? QStringLiteral("In game") : r.players >= r.size ? QStringLiteral("Full") : QStringLiteral("Waiting");
#ifdef __APPLE__
      const double action_w = !r.supported ? 74 :
          std::clamp(text_width(f13, r.in_game ? QStringLiteral("Watch") : QStringLiteral("Join")) + 12., 52., 86.);
      const double stw = text_width(f13, status), st_x = right - 23 - action_w - stw, cnt_r = st_x - 8, info_r = cnt_r - 42;
#else
      const double stw = text_width(f13, status), st_x = right - 75 - stw, cnt_r = st_x - 8, info_r = cnt_r - 42;
#endif
      draw_literal(p, bare(r.name), 261, y + 11, 19, QColor(240, 240, 240), info_r - 261);
      double sx = 261;
      for (int k = 0; k < std::clamp(r.size, 1, 6); ++k, sx += 10) dot(p, sx + 3, y + 37, 6, k < r.players ? kOk : P.line_strong);
      sx += 6;
      sx += tx(p, r.host.empty() ? q(r.code) : bare(r.host), sx, y + 30, f12, P.dim, std::max(1.0, info_r - sx));
      if (r.build > 0 && r.build < 4 && sx < info_r - 40) {
        sx += tx(p, kDot, sx, y + 30, f12, P.dim);
        sx += tx(p, core::yglobby::build_name(r.build), sx, y + 30, f12, kBuildCol[r.build], std::max(1.0, info_r - sx));
      }
      if (!r.rules.empty() && sx < info_r - 40) tx(p, kDot + q(r.rules), sx, y + 30, f12, P.dim, std::max(1.0, info_r - sx));
      tx(p, QStringLiteral("%1/%2").arg(r.players).arg(r.size), cnt_r - 34, y + 18.75, f13, P.text2, 34, Qt::AlignRight);
      tx(p, status, st_x, y + 18.75, f13, r.in_game ? kAmber : r.players >= r.size ? P.dim : kOk);
#ifdef __APPLE__
      if (!r.supported) tx(p, QStringLiteral("Unsupported"), right - 15 - action_w, y + 20, f11, P.dim, action_w, Qt::AlignHCenter);
      else if (r.in_game || r.players < r.size)
        outline_button(c, right - 15 - action_w, y + 15.75, action_w, 26, r.in_game ? QStringLiteral("Watch") : QStringLiteral("Join"),
                       !r.in_game, false, A_ROOM, i);
#else
      if (r.in_game) outline_button(c, right - 67, y + 15.75, 52, 26, QStringLiteral("Watch"), false, false, A_ROOM, i);
      else if (r.players < r.size) outline_button(c, right - 67, y + 15.75, 52, 26, QStringLiteral("Join"), true, false, A_ROOM, i);
#endif
      y += 57.5;
    }
  }
  // Chat: YouGame's public chat for the game, newest at the bottom, the typing box under it.
  line_box(p, CL, rt, CW, rb - rt, 10, P.line_strong);
  mt(p, QStringLiteral("Chat"), CL + 16, rt + 21, 23, Qt::white);
  if (d.known) {
    const double x = CL + 16 + mw(QStringLiteral("Chat"), 23) + 10;
    tx(p, L10a(QStringLiteral("%1 online")).arg(d.online), x, rt + 23, f12, P.dim, CL + CW - 14 - x);
  }
  hline(p, CL + 1, rt + 59, CW - 2, P.soft_page);
  if (s.chat_embedded) {   // the Mac app's SwiftUI chat (SwiftChat.h) fills the panel under its head
    if (chat_box) *chat_box = QRectF(CL + 2, rt + 61, CW - 4, rb - rt - 63);
    return;
  }
  const auto& pc = s.chat;
  const double iy = rb - 8, line_h = 34;
  fill_box(p, CL + 11, iy - line_h, CW - 22, line_h - 2, (line_h - 2) / 2, P.page);   // a rounded pill (Windows 12-12 look)
  line_box(p, CL + 11, iy - line_h, CW - 22, line_h - 2, (line_h - 2) / 2, P.line_strong);
  if (pc.signed_in) {
    const double lw = tx(p, QStringLiteral("[All]"), CL + 21, iy - line_h + 8, f13b, P.text) + 8;
    if (chat_box) *chat_box = QRectF(CL + 21 + lw, iy - line_h + 8, CW - 42 - lw - 28, 17);
    // the emoji and fighter picker (launcher_skin_beta.inl picker_button)
    const QRectF pick(CL + CW - 11 - 28, iy - line_h + 3, 24, 24);
    if (c.hot(A_PICK)) fill_box(p, pick.x(), pick.y(), 24, 24, 12, P.raised);
    p.save();
    p.setFont(font_px(15, QFont::Normal));
    p.setPen(P.dim);
    p.drawText(pick, Qt::AlignCenter, QStringLiteral("\U0001F642"));
    p.restore();
    c.hit(pick, A_PICK);
    c.pick_button = pick;
  } else {
    tx(p, QStringLiteral("Sign in to YouGame to chat with everyone."), CL + 21, iy - line_h + 8, f13, P.dim, CW - 42);
  }
  double bottom_y = iy - line_h - 6;
  if (!pc.note.empty()) { tx(p, q(pc.note), CL + 18, bottom_y - 18, f12, kAmber, CW - 36); bottom_y -= 22; }
  const double top = rt + 68, left = CL + 18, right = CL + CW - 18;
  c.chat_area = QRectF(left, top, right - left, bottom_y - top);
  if (pc.lines.empty()) {
    tx_wrap(p, pc.loaded ? QStringLiteral("No messages yet. Say hi to everyone playing Melee Unlocked.") : QStringLiteral("Loading the chat..."),
            QRectF(left, top + 20, CW - 36, 120), f13, P.dim);
    return;
  }
  // Newest at the bottom; the wheel scrolls back as far as there is history (Windows g_pub_scroll), asking YouGame for
  // the page before once the oldest line is on screen.
  p.save();
  p.setClipRect(QRectF(left, top, right - left, bottom_y - top));
  double yy = bottom_y + s.chat_scroll;
  bool reached_oldest = true;
  for (auto it = pc.lines.rbegin(); it != pc.lines.rend(); ++it) {
    if (yy <= top) { reached_oldest = false; break; }
    const QString name = bare(it->name);
    // Walter, Melee Unlocked's helper: his own picture and a BOT tag, by his exact YouGame username (as on Windows,
    // launcher_skin_beta.inl is_walter_account), so a player who takes his name never passes as him.
    const bool walter = it->sender == "retrokoala-6530";
    const QFont f11b = font(Face::F11b);
    const double tag_w = walter ? text_width(f11b, QStringLiteral("BOT")) + 10 : 0;
    const double nx = left + 21, nw = std::min(104.0, text_width(f13b, name));
    const double bx = nx + nw + 6 + (walter ? tag_w + 4 : 0);
    // the body after the name when it fits on that line, else wrapped under it (emoji, :walter: and :fox: as icons)
    const chat_text::Laid one = chat_text::lay(it->body, f13, right - bx);
    const bool inline_body = one.h <= QFontMetricsF(f13).height() * 1.6;
    const chat_text::Laid laid = inline_body ? one : chat_text::lay(it->body, f13, right - left);
    const double h = inline_body ? std::max(21.0, laid.h + 4) : 21 + laid.h + 2;
    yy -= h;
    if (yy > bottom_y) continue;   // scrolled back past it
    if (walter) p.drawImage(QRectF(left, yy + 2.5, 16, 16), chat_text::emote(0, 48));
    else avatar(p, it->main, left, yy + 2.5, 16, name);
    tx(p, name, nx, yy + 2, f13b, it->mine ? kOk : P.accent, nw + 2);
    if (walter) {
      fill_box(p, nx + nw + 5, yy + 3, tag_w, 15, 4, QColor(0x58, 0x65, 0xF2));
      tx(p, QStringLiteral("BOT"), nx + nw + 5, yy + 4, f11b, Qt::white, tag_w, Qt::AlignHCenter);
    }
    if (inline_body) chat_text::draw(p, laid, bx, yy + 1, f13, P.text);
    else chat_text::draw(p, laid, left, yy + 20, f13, P.text);
  }
  p.restore();
  if (reached_oldest) {   // the oldest line is on screen: no further back than its top; ask for the page before
    c.chat_scroll_max = std::max(0.0, s.chat_scroll - (yy - top));
    if (pc.more) core::yglobby::public_chat_more();
  } else {
    c.chat_scroll_max = s.chat_scroll + 100000;
  }
  if (s.chat_scroll > 0) {   // scrolled back: a button to the newest lines
    const double bw = 86, bx = CL + CW / 2 - bw / 2, by = bottom_y - 30;
    fill_box(p, bx, by, bw, 24, 12, c.hot(A_CHAT_NEWEST) ? P.soft_page : P.raised);
    line_box(p, bx, by, bw, 24, 12, P.accent);
    tx(p, QStringLiteral("\u2193 ") + L10(QStringLiteral("Newest")), bx, by + 4, f12, P.text, bw, Qt::AlignHCenter);
    c.hit(QRectF(bx, by, bw, 24), A_CHAT_NEWEST);
  }
  (void)f11;
}

// beta_party: you and your party on top of the rail (in place of the search box), Invite in the open seat.
double paint_party(Paint& c, const State& s, double x0, double y) {
  QPainter& p = c.p;
  const auto& P = pal();
  const Data& d = s.lobby;
  const auto& party = s.party;
  if (!party.active && !d.me_known) return y;
  const QFont f11 = font(Face::F11), f12 = font(Face::F12), f13b = font(Face::F13b), f15 = font(Face::F15);
  const double bx = x0, bw = 247, bh = 122, my = y + 44;
  {
    QLinearGradient g(bx, y, bx, y + bh);
    g.setColorAt(0, QColor(0x38, 0x2B, 0x64));
    g.setColorAt(1, QColor(0x2A, 0x21, 0x4C));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0x6C, 0x5F, 0xC0), 1));
    p.setBrush(g);
    p.drawRoundedRect(QRectF(bx + .5, y + .5, bw - 1, bh - 1), 12, 12);
    p.restore();
  }
  const int cap = party.active ? party.capacity : 6;
  const int count = party.active ? int(party.members.size()) : 1;
  tx(p, QStringLiteral("Your party"), bx + 13, y + 15, f13b, kOk);
  tx(p, QStringLiteral("%1/%2").arg(count).arg(cap), bx + 13 + text_width(f13b, QStringLiteral("Your party")) + 6, y + 16, f11, P.dim);
  if (party.active) outline_button(c, bx + bw - 76, y + 9, 64, 24, QStringLiteral("Leave"), false, false, A_LEAVE_ROOM, 0);
  auto find = [&](const std::string& name, int* main, QString* who) {
    auto same = [&](const std::string& a) { return bare(a).compare(bare(name), Qt::CaseInsensitive) == 0; };
    if (d.me_known && (same(d.me.name) || same(d.me.code))) { *main = d.me.main; *who = bare(d.me.name); return; }
    for (const auto& pl : d.players) if (same(pl.name) || same(pl.code)) { *main = pl.main; *who = bare(pl.name); return; }
  };
  struct Slot { QString name, under; int main = -1; QColor under_col; bool dim = false, star = false; };
  std::vector<Slot> seats_shown;
  if (!party.active) seats_shown.push_back({bare(d.me.name), QStringLiteral("Leader"), d.me.main, kOk, false, false});
  for (const auto& m : party.members) {
    if (seats_shown.size() == 3) break;
    Slot sl; sl.name = bare(m.name);
    find(m.name, &sl.main, &sl.name);
    const bool leader = !party.host.empty() && m.name == party.host;
    sl.star = leader;
    sl.under = leader ? QStringLiteral("Leader") : party.in_match ? QStringLiteral("In a match") : m.ready ? QStringLiteral("Ready") : QStringLiteral("Waiting");
    sl.under_col = leader || m.ready ? kOk : kAmber;
    seats_shown.push_back(sl);
  }
  for (const auto& inv : party.invited) {
    if (seats_shown.size() == 4) break;
    Slot sl; sl.name = bare(inv.name); sl.dim = true; sl.under_col = kAmber;
    for (const auto& pl : d.players) if (pl.code == inv.user) sl.main = pl.main;
    const int left = std::max(0, inv.seconds_left);
    sl.under = L10a(QStringLiteral("Invited %1:%2")).arg(left / 60).arg(left % 60, 2, 10, QLatin1Char('0'));
    seats_shown.push_back(sl);
  }
  const bool open = seats_shown.size() < 4 && count < cap;
  const int n = int(seats_shown.size()) + (open ? 1 : 0);
  const double sw = std::min(76.0, (bw - 20) / std::max(1, n));
  double mx = bx + 10;
  for (const auto& sl : seats_shown) {
    if (sl.dim) p.setOpacity(0.45);
    avatar(p, sl.main, mx + (sw - 32) / 2, my, 32, sl.name);
    p.setOpacity(1);
    if (sl.star) tx(p, QStringLiteral("★"), mx + (sw + 32) / 2 - 4, my - 6, f12, kTier[2]);
    tx(p, sl.name, mx - 2, my + 36, f12, sl.dim ? P.dim : P.text, sw + 4, Qt::AlignHCenter);
    tx(p, sl.under, mx - 4, my + 52, f11, sl.under_col, sw + 8, Qt::AlignHCenter);
    mx += sw;
  }
  if (open) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(P.accent, 1.2, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QRectF(mx + (sw - 32) / 2 + .5, my + .5, 31, 31));
    p.restore();
    tx(p, QStringLiteral("+"), mx + (sw - 32) / 2, my + 6, f15, P.accent, 32, Qt::AlignHCenter);
    tx(p, QStringLiteral("Invite"), mx, my + 36, f12, P.accent, sw, Qt::AlignHCenter);
    c.hit(QRectF(mx + 4, my - 2, sw - 8, 54), A_PARTY_INVITE);
  }
  return y + bh + 10;
}

void paint_toast(Paint& c, const QString& text) {
  if (text.isEmpty()) return;
  QPainter& p = c.p;
  const auto& P = pal();
  const QFont f13 = font(Face::F13);
  const double tw = text_width(f13, text) + 28, tl = 216 + (c.W - 488 - tw) / 2, tt = 12;
  fill_box(p, tl, tt, tw, 34, 8, P.raised);
  line_box(p, tl, tt, tw, 34, 8, P.line_strong);
  tx(p, text, tl, tt + 8.5, f13, P.text, tw, Qt::AlignHCenter);
}

}  // namespace skin
