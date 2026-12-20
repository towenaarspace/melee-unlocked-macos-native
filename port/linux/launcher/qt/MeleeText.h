// Melee's menu font and button frame from the player's disc, as the Windows launcher draws them in its Melee looks
// (launcher_melee_look.cpp draw_line, width_cell, button; launcher_skin.cpp mt, mw, frame_button). Without a 1.02 disc,
// or for text Melee's font cannot draw, the text falls back to a semibold face at 0.62 of the size, as on Windows.
// Sizes are the skin's "n": the glyph cell is n * 0.78 mockup pixels.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QColor>
#include <QRectF>
#include <QString>

class QPainter;

namespace melee_text {

void refresh();   // the disc may have changed: read the art again on next use
// The width mt() would draw `s` at size n.
double width(const QString& s, double n);
#ifdef __APPLE__
// Names can coincide with a translated control caption. Keep their text and
// measured width independent of the chosen launcher language.
double literal_width(const QString& s, double n);
void draw_literal(QPainter& p, const QString& s, double x, double y, double n, const QColor& c,
                  double maxw = 0, double skew = 0, Qt::Alignment align = Qt::AlignLeft);
#endif
// mt(): text from (x, y) at size n. With maxw, it shrinks (to 60%) before it is cut with "...", and aligns inside
// maxw. skew: degrees of slant (page titles use 12).
void draw(QPainter& p, const QString& s, double x, double y, double n, const QColor& c, double maxw = 0, double skew = 0,
          Qt::Alignment align = Qt::AlignLeft);
// melee_look::button(): the rules box frame filled with a top-to-bottom gradient, its rim in `rim` (css_mask: the rim's
// alpha only). Without disc art, the clipped-corner frame Windows draws during first-run setup.
void frame(QPainter& p, const QRectF& r, const QColor& top, const QColor& bottom, const QColor& rim);

}  // namespace melee_text
