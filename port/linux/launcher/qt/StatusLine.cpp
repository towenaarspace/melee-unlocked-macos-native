// The status line under Play and Spectate (launcher_skin.cpp status_line_bar(), style A): Slippi, YouGame, mods and the
// version on the left; "Launch with YouGame extension", the language and the update on the right. Each part is a
// click target (A_STATUS with the Windows part numbers: 0 Slippi, 1 YouGame, 2 Mods, 3 version, 4 update,
// 5 language, 6 extension).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "MeleeText.h"
#include "SkinPaint.h"
#include "Theme.h"

#include <QPainter>

#include <algorithm>

namespace skin {
using namespace theme;

void paint_status_line(Paint& c, const State& st, double bottom) {
  QPainter& p = c.p;
  const auto& P = pal();
  const Status& s = st.status;
  constexpr double n = 16;
  const double y = bottom - 31, h = 24, top = y + (h - n * 0.78) / 2;
  const QString extension = QStringLiteral("Launch with YouGame extension");
  const double language_w = melee_text::width(s.language, n);
  const double update_w = s.update.isEmpty() ? 0.0 : melee_text::width(s.update, n);
  const double language_x = c.R - 4 - language_w   // the page's right edge (960 in the 1264 px window)
                           - (update_w > 0 ? update_w + 16 : 0);
  const double extension_w = melee_text::width(extension, n) + 20;
  const double extension_x = language_x - 34 - extension_w;
  const double content_right = extension_x - 12;
  double x = 248;
  auto part = [&](int id, bool dotted, const QColor& dot_c, const QString& label, const QString& value, const QColor& value_c, double limit) {
    const double x0 = x;
    const bool hot = c.hot(A_STATUS, id);
    const double right = limit > 0 ? std::min(content_right, x0 + limit) : content_right;
    if (right <= x0 + 12) return;
    if (dotted) { dot(p, x + 3.5, y + h / 2, 7, dot_c); x += 12; }
    if (!label.isEmpty()) { melee_text::draw(p, label, x, top, n, P.dim); x += melee_text::width(label, n) + 6; }
    const double available = std::max(1.0, right - x);
    melee_text::draw(p, value, x, top, n, hot ? QColor(Qt::white) : value_c, available);
    x += std::min(melee_text::width(value, n), available);
    if (hot) hline(p, x0 + (dotted ? 12 : 0), y + 20, x - x0 - (dotted ? 12 : 0), P.dim);
    c.hit(QRectF(x0 - 4, y, x - x0 + 8, h), A_STATUS, id);
    x += 10;
  };
  part(0, true, s.slippi_ok ? kOk : P.dim, QStringLiteral("Slippi"), s.slippi, P.text2, 126);
  part(1, true, s.yougame_ok ? kOk : P.dim, QStringLiteral("YouGame"), s.yougame, s.yougame_ok ? P.text2 : P.accent, 134);
  // Mods, shortened to "N on" (or "0") when the full list does not fit beside the version.
  QString mods = s.mods;
  const int prefix = mods.indexOf(QStringLiteral(": "));
  if (prefix >= 0) mods.remove(0, prefix + 2);
  const double mods_limit = std::max(0.0, content_right - x - (melee_text::width(s.version, n) + 12));
  const double label_w = melee_text::width(QStringLiteral("Mods"), n);
  if (melee_text::width(mods, n) > mods_limit - 12 - label_w - 6) {
    mods = s.mods_on ? L10a(QStringLiteral("%1 on")).arg(mods.count(QLatin1Char(',')) + 1) : QStringLiteral("0");
    if (melee_text::width(mods, n) > mods_limit - 12 - label_w - 6) mods.clear();
  }
  if (!mods.isEmpty()) part(2, true, s.mods_on ? kOk : P.dim, QStringLiteral("Mods"), mods, P.text2, mods_limit);
  part(3, false, QColor(), QString(), s.version, P.text2, 0);

  {   // the extension checkbox
    const bool hot = c.hot(A_STATUS, 6);
    line_box(p, extension_x, y + 6, 12, 12, 3, hot ? P.accent : P.dim);
    if (s.extension) fill_box(p, extension_x + 2, y + 8, 8, 8, 1, P.accent);
    melee_text::draw(p, extension, extension_x + 19, top, n, hot ? QColor(Qt::white) : P.text2);
    c.hit(QRectF(extension_x - 4, y, extension_w + 8, h), A_STATUS, 6);
  }
  {   // the language
    const bool hot = c.hot(A_STATUS, 5);
    icon(p, I_GLOBE, language_x - 20, y + 4, 15, hot ? QColor(Qt::white) : P.dim);
    melee_text::draw(p, s.language, language_x, top, n, hot ? QColor(Qt::white) : P.text2);
    c.hit(QRectF(language_x - 24, y, language_w + 28, h), A_STATUS, 5);
  }
  if (update_w > 0) {   // the update
    const bool hot = c.hot(A_STATUS, 4);
    const double ux = language_x + language_w + 16;
    melee_text::draw(p, s.update, ux, top, n, hot ? QColor(Qt::white) : P.accent);
    if (hot) hline(p, ux, y + 20, update_w, P.dim);
    c.hit(QRectF(ux - 4, y, update_w + 8, h), A_STATUS, 4);
  }
}

}  // namespace skin
