// SPDX-License-Identifier: GPL-2.0-or-later
#include "GamePage.h"
#include "../MeleeText.h"
#include "../SkinPaint.h"
#include "../Theme.h"

#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace pages {
using namespace theme;

namespace {
constexpr double CX = 212, CW = 486;   // the content column
// Classic colours that Brawl Online keeps as they are (launcher.cpp bo() maps only the greys and the accent).
const QColor kClassicOk(0x5A, 0xC8, 0x8A), kClassicWarn(0xE5, 0xA8, 0x4A), kClassicBad(0xE0, 0x6B, 0x5B);
QColor field() { return darker(pal().page, 0.72); }   // C_FIELD in Brawl Online: shade(page, 0.72)
QFont font12() { return font_px(12, QFont::Normal); }
QFont font11() { return font_px(11, QFont::Normal); }

// Text in a box, vertically centred (DrawTextW DT_VCENTER), elided at the right.
void line(QPainter& p, const QString& s0, const QRectF& r, const QFont& f, const QColor& c, Qt::Alignment a = Qt::AlignLeft) {
  const QString s = L10(s0);
  p.save();
  p.setFont(f);
  p.setPen(c);
  p.drawText(r, int(a | Qt::AlignVCenter) | Qt::TextSingleLine, QFontMetricsF(f).elidedText(s, Qt::ElideRight, r.width()));
  p.restore();
}
void wrapped(QPainter& p, const QString& s0, const QRectF& r, const QFont& f, const QColor& c) {
  const QString s = L10(s0);
  p.save();
  p.setFont(f);
  p.setPen(c);
  p.drawText(r, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, s);
  p.restore();
}
// The bold labels (g_font_label, 10 px bold): Melee's font when the disc has it, cell round(10 * 1.08).
void label(QPainter& p, const QString& s, double x, double y, double h) {
  const double n = 11 / 0.78;
  melee_text::draw(p, s, x, y + (h - 11) / 2, n, pal().dim);
}
// The status rows' 8 px dot.
void row_dot(QPainter& p, double y, const QColor& c) { dot(p, CX + 4, y + 7, 8, c); }
// A tick inside a box, as the Classic checkboxes draw it (2 px pen).
void tick(QPainter& p, const QRectF& box) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(pal().accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath path;
  path.moveTo(box.x() + 3, box.y() + box.height() / 2);
  path.lineTo(box.x() + box.width() * 0.42, box.bottom() - 3.5);
  path.lineTo(box.right() - 3, box.y() + 3);
  p.drawPath(path);
  p.restore();
}
}  // namespace

PaintedPage::PaintedPage(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setMinimumSize(720 - int(kLeft), kGamePageHeight);
}

const PaintedPage::Hit* PaintedPage::hit_at(const QPointF& pos) const {
  const QPointF m(pos.x() + kLeft, pos.y());
  for (int i = hits_.size() - 1; i >= 0; --i)
    if (hits_[i].r.contains(m)) return &hits_[i];
  return nullptr;
}
void PaintedPage::mouseMoveEvent(QMouseEvent* e) {
  const Hit* h = hit_at(e->position());
  setCursor(h ? Qt::PointingHandCursor : Qt::ArrowCursor);
  const int act = h ? h->act : -1, arg = h ? h->arg : 0;
  if (act != hot_act_ || arg != hot_arg_) { hot_act_ = act; hot_arg_ = arg; update(); }
}
void PaintedPage::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  if (const Hit* h = hit_at(e->position())) { pressed_act_ = h->act; pressed_arg_ = h->arg; update(); }
}
void PaintedPage::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton || pressed_act_ < 0) return;
  const Hit* h = hit_at(e->position());
  const int act = pressed_act_, arg = pressed_arg_;
  pressed_act_ = -1;
  update();
  if (h && h->act == act && h->arg == arg && on_act_) on_act_(act, arg);   // a click: pressed and released on it
}
void PaintedPage::leaveEvent(QEvent*) {
  if (hot_act_ != -1) { hot_act_ = -1; update(); }
}

void PaintedPage::paint_build_row(QPainter& p, double label_y, double seg_y) {
  label(p, L10(QStringLiteral("GAME BUILD")), CX, label_y, 19);
  // Source Port and Vanilla. The Static Recomp is a Windows build, so Linux leaves its segment out.
  const QString names[2] = {L10(QStringLiteral("Source Port")), L10(QStringLiteral("Vanilla"))};
  const int on = state_.vanilla ? 1 : 0;
  for (int i = 0; i < 2; ++i) {
    const QRectF r(296 + i * (156 + 6) + 3, seg_y, 156 - 6, 28);
    skin::button(p, r, names[i], i == on, down(G_SEGMENT, i), false);
    hit(r, G_SEGMENT, i);
  }
}

void PaintedPage::paint_own_code(QPainter& p, double y) {
  // vanilla_check_rect: 212, y, 330, 22; the 16 px box at +1, +3.
  const QRectF box(CX + 1, y + 3, 16, 16);
  fill_box(p, box.x(), box.y(), 16, 16, 3, field());
  line_box(p, box.x(), box.y(), 16, 16, 3, pal().line_strong);
  if (state_.own_code) tick(p, box);
  line(p, L10(QStringLiteral("Game's own code only (no UCF, nothing unlocked)")), QRectF(CX + 24, y, 306, 22), font11(), pal().text2);
  hit(QRectF(CX, y, 330, 22), G_OWN_CODE);
}

void GamePage::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.translate(-kLeft, 0);
  hits_.clear();
  const auto& P = pal();
  const GameState& s = state_;

  // play_layout(), 24 px rows.
  const double version_y = 210, slippi_y = 234;
  const double slippi_h = !s.slippi_ok && !s.vanilla ? 34 : 17;
  double y = slippi_y + slippi_h + 7;
  double yg_y = 0, ext_y = 0;
  if (!s.vanilla) { yg_y = y; ext_y = y + 24; y += 48; }
  const double mods_y = y, sep_y = mods_y + 25, note_y = sep_y + 9, buttons_y = note_y + 40;

  // The disc.
  label(p, L10(QStringLiteral("MELEE NTSC 1.02 DISC IMAGE")), CX, 32, 18);
  fill_box(p, CX, 58, 380, 34, 7, field());
  line_box(p, CX, 58, 380, 34, 7, P.line_strong);
  {
    const QFont f = font12();
    p.save();
    p.setFont(f);
    p.setPen(P.text);
    p.drawText(QRectF(222, 66, 360, 18), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(f).elidedText(s.iso, Qt::ElideLeft, 360));
    p.restore();
    hit(QRectF(CX, 58, 380, 34), G_BROWSE);
  }
  skin::button(p, QRectF(602, 58, 96, 34), L10(QStringLiteral("Browse...")), false, down(G_BROWSE, 1), false);
  hit(QRectF(602, 58, 96, 34), G_BROWSE, 1);
  if (s.beta_switch) {
    const QRectF r(554, 22, 144, 28);
    skin::button(p, r, s.beta ? L10(QStringLiteral("Leave the Beta")) : L10(QStringLiteral("Try the Beta lobby")), false, down(G_BETA), false);
    hit(r, G_BETA);
  }

  paint_build_row(p, 102, 98);

  // PLAY.
  {
    const QRectF r(CX, 134, CW, 62);
#ifdef __APPLE__
    // First run uses the same Play button to open the disc picker.
    const bool can = !s.playing;
#else
    const bool can = !s.iso.isEmpty() && !s.playing;
#endif
    skin::button(p, r, s.playing ? L10(QStringLiteral("Running")) : L10(QStringLiteral("PLAY")), true, down(G_PLAY), !can);
    if (can) hit(r, G_PLAY);
  }

  // Version, with the update button at the right.
  row_dot(p, version_y, s.version_dot);
  auto row = [&](double ry, const QString& words, const QString& link, double most, int link_act) {
    const QFont f = font12();
    const QString bar = QStringLiteral("   |   ");
    const double link_w = link.isEmpty() ? 0 : text_width(f, bar) + text_width(f, link);
    const double words_w = std::min(text_width(f, words), std::max(40.0, most - link_w));
    line(p, words, QRectF(CX + 15, ry, words_w + 1, 17), f, P.text2);
    if (link.isEmpty()) return;
    const double bx = CX + 15 + words_w;
    line(p, bar, QRectF(bx, ry, text_width(f, bar) + 1, 17), f, P.dim);
    const double lx = bx + text_width(f, bar);
    line(p, link, QRectF(lx, ry, text_width(f, link) + 1, 17), f, hot(link_act) ? QColor(Qt::white) : P.text);
    if (link_act == G_YG_OPEN) hit(QRectF(lx, ry, text_width(f, link), 17), link_act);
  };
  row(version_y, s.version_words, s.version_link, 319, G_WHATS_NEW);
  if (!s.version_link.isEmpty()) hit(QRectF(CX + 15, version_y, 319, 17), G_WHATS_NEW);
  {
    const QRectF r(554, version_y - 4, 144, 25);
    skin::button(p, r, s.update_label, false, down(G_UPDATE), !s.update_enabled);
    if (s.update_enabled) hit(r, G_UPDATE);
  }

  if (s.vanilla) {
    paint_own_code(p, slippi_y);
  } else {
    // Slippi.
    row_dot(p, slippi_y, s.slippi_ok ? kClassicOk : kClassicWarn);
    wrapped(p, s.slippi_line, QRectF(CX + 15, slippi_y, 319, slippi_h + 2), font12(), P.text2);
    if (!s.slippi_ok) {
      const QRectF r(554, slippi_y + 2, 144, 30);
      skin::button(p, r, L10(QStringLiteral("Get Slippi Launcher")), false, down(G_GET_SLIPPI), false);
      hit(r, G_GET_SLIPPI);
    }
    // YouGame: the account, then Connect or Disconnect, then Open YouGame (paint_yougame_line).
    if (s.yg_coming_soon) {
      row_dot(p, yg_y, P.dim);
      line(p, L10(QStringLiteral("YouGame online: coming soon")), QRectF(CX + 15, yg_y, 471, 17), font12(), P.text2);
    } else {
      row_dot(p, yg_y, s.yg_signed_in ? kClassicOk : P.dim);
      const QString account = s.yg_signed_in ? L10a(QStringLiteral("YouGame: %1 (%2)")).arg(s.yg_name, s.yg_code)
                              : s.yg_busy ? L10(QStringLiteral("YouGame: connecting...")) : L10(QStringLiteral("YouGame: not connected"));
      const QFont f = font12();
      const QString bar = QStringLiteral("   |   ");
      const QString link0 = s.yg_signed_in ? L10(QStringLiteral("Disconnect")) : L10(QStringLiteral("Connect"));
      const QString link1 = L10(QStringLiteral("Open YouGame"));
      const double links_w = 2 * text_width(f, bar) + text_width(f, link0) + text_width(f, link1);
      const double words_w = std::min(text_width(f, account), std::max(40.0, 471 - links_w));
      double x = CX + 15;
      line(p, account, QRectF(x, yg_y, words_w + 1, 17), f, P.text2);
      x += words_w;
      for (int i = 0; i < 2; ++i) {
        line(p, bar, QRectF(x, yg_y, text_width(f, bar) + 1, 17), f, P.dim);
        x += text_width(f, bar);
        const QString& link = i ? link1 : link0;
        const int act = i ? G_YG_OPEN : G_YG_CONNECT;
        line(p, link, QRectF(x, yg_y, text_width(f, link) + 1, 17), f, hot(act) ? QColor(Qt::white) : P.text);
        hit(QRectF(x, yg_y, text_width(f, link), 17), act);
        x += text_width(f, link);
      }
      // Launch with YouGame extension.
      const QRectF box(CX - 2, ext_y + 1, 12, 12);
      fill_box(p, box.x(), box.y(), 12, 12, 3, field());
      line_box(p, box.x(), box.y(), 12, 12, 3, s.extension ? P.accent : P.line_strong);
      if (s.extension) tick(p, box);
      const QString ext = L10(QStringLiteral("Launch with YouGame extension"));
      line(p, ext, QRectF(CX + 15, ext_y, 471, 17), f, s.extension ? P.text : P.text2);
      hit(QRectF(CX - 2, ext_y, 17 + text_width(f, ext), 17), G_EXTENSION);
    }
  }

  // Mods.
  row_dot(p, mods_y, s.mods == L10(QStringLiteral("Mods: none active")) ? P.dim : kClassicOk);
  row(mods_y, s.mods, L10(QStringLiteral("Open Mods folder")), 361, G_MODS_FOLDER);
  hit(QRectF(CX, mods_y, CW - 110, 17), G_MODS_FOLDER);

  hline(p, CX, sep_y, CW, P.line_strong);
  // The note: no disc, a missing game file, or the keyboard hint.
  {
    QString note = L10(QStringLiteral("F1 opens settings in game. GameCube adapters work automatically.\nKeyboard: arrows, IJKL, Z X C V, Enter, Q W E."));
    QColor c = P.dim;
    if (s.iso.isEmpty()) {
      note = L10(QStringLiteral("No Melee disc chosen yet: press Browse and pick your Melee NTSC 1.02 ISO. A disc in the Mods folder only loads as a mod."));
      c = kClassicWarn;
    } else if (s.game_missing) {
#ifdef __APPLE__
      note = L10(QStringLiteral("The game is missing from this app. Extract the full release archive again."));
#else
      note = QStringLiteral("melee_source is missing from the game folder, so the Source Port cannot start. Extract the whole release archive again.");
#endif
      c = kClassicWarn;
    }
    wrapped(p, note, QRectF(CX, note_y, CW, 32), font11(), c);
  }

  // The bottom row. Language and the look are in the sidebar's Look menu.
  {
    const QRectF a(CX, buttons_y, 174, 32), b(392, buttons_y, 150, 32);
    skin::button(p, a, L10(QStringLiteral("Choose version...")), false, down(G_CHOOSE_VERSION), false);
    skin::button(p, b, L10(QStringLiteral("Send recent game logs")), false, down(G_SEND_LOGS), false);
    hit(a, G_CHOOSE_VERSION);
    hit(b, G_SEND_LOGS);
  }
  line(p, s.status, QRectF(CX, buttons_y + 38, CW, 18), font11(), s.status_bad ? kClassicBad : P.text2);
}

void BuildPage::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.translate(-kLeft, 0);
  hits_.clear();
  const auto& P = pal();
  melee_text::draw(p, L10(QStringLiteral("Build")), CX - 4, 24.1, 46, Qt::white, 0, 12);
  paint_build_row(p, 102, 98);
  wrapped(p, state_.vanilla
                 ? QStringLiteral("Vanilla starts the Source Port as the retail game: the disc's own boot and menus, with "
                                  "gameplay mods, codes and training packs off for the session, and saves on their own card.")
                 : L10(QStringLiteral("The Source Port: Melee Unlocked with its online menus, mods and settings.")),
          QRectF(CX, 140, CW, 48), font12(), P.text2);
  if (state_.vanilla) paint_own_code(p, 196);
  hline(p, CX, 240, CW, P.line_strong);
#ifdef __APPLE__
  line(p, state_.version_words, QRectF(CX, 250, CW, 20), font12(), state_.version_dot);
  const QRectF update(CX, 280, 180, 32), notes(CX + 190, 280, 138, 32), versions(CX + 338, 280, 148, 32);
  skin::button(p, update, state_.update_label, false, down(G_UPDATE), !state_.update_enabled);
  skin::button(p, notes, L10(QStringLiteral("What's new")), false, down(G_WHATS_NEW), false);
  skin::button(p, versions, L10(QStringLiteral("Choose version...")), false, down(G_CHOOSE_VERSION), false);
  if (state_.update_enabled) hit(update, G_UPDATE);
  hit(notes, G_WHATS_NEW);
  hit(versions, G_CHOOSE_VERSION);
  const QRectF automatic(CX + 1, 330, 16, 16);
  fill_box(p, automatic.x(), automatic.y(), 16, 16, 3, field());
  line_box(p, automatic.x(), automatic.y(), 16, 16, 3, P.line_strong);
  if (state_.auto_update) tick(p, automatic);
  line(p, L10(QStringLiteral("Install updates automatically")), QRectF(CX + 24, 327, CW - 24, 22), font12(), P.text);
  hit(QRectF(CX, 327, CW, 22), G_AUTO_UPDATE);
  line(p, state_.status, QRectF(CX, 365, CW, 22), font11(), P.text2);
#else
  wrapped(p, L10(QStringLiteral("The Static Recomp (Legacy) and its Build tools are part of the Windows launcher only.")),
          QRectF(CX, 252, CW, 32), font11(), P.dim);
#endif
}

}  // namespace pages
