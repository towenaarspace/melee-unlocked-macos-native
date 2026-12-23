// SPDX-License-Identifier: GPL-2.0-or-later
#include "ChatText.h"
#include "Theme.h"
#include "pages/ReplaysPage.h"

#include <QFontMetricsF>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QLabel>
#include <QPainter>
#include <QScrollBar>
#include <QTextBoundaryFinder>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using theme::L10;

namespace chat_text {

namespace {
// runtime/hle/chat_wire.h icon_codes(): the :name: codes a line may carry and the fighter each draws.
const std::vector<Fighter>& fighters() {
  static const std::vector<Fighter> k = {
      {QStringLiteral("falcon"), 0}, {QStringLiteral("dk"), 1}, {QStringLiteral("fox"), 2}, {QStringLiteral("gnw"), 3},
      {QStringLiteral("kirby"), 4}, {QStringLiteral("bowser"), 5}, {QStringLiteral("link"), 6}, {QStringLiteral("luigi"), 7},
      {QStringLiteral("mario"), 8}, {QStringLiteral("marth"), 9}, {QStringLiteral("mewtwo"), 10}, {QStringLiteral("ness"), 11},
      {QStringLiteral("peach"), 12}, {QStringLiteral("pikachu"), 13}, {QStringLiteral("ics"), 14}, {QStringLiteral("puff"), 15},
      {QStringLiteral("samus"), 16}, {QStringLiteral("yoshi"), 17}, {QStringLiteral("zelda"), 18}, {QStringLiteral("sheik"), 19},
      {QStringLiteral("falco"), 20}, {QStringLiteral("ylink"), 21}, {QStringLiteral("doc"), 22}, {QStringLiteral("roy"), 23},
      {QStringLiteral("pichu"), 24}, {QStringLiteral("ganon"), 25}};
  return k;
}
// The fighter of the :code: starting at s[i] (its length in *len), -1 when there is none (chat_wire.h icon_at).
int icon_at(const std::string& s, size_t i, size_t* len) {
  if (i >= s.size() || s[i] != ':') return -1;
  const size_t end = s.find(':', i + 1);
  if (end == std::string::npos || end - i - 1 > 8 || end == i + 1) return -1;
  const QString name = QString::fromStdString(s.substr(i + 1, end - i - 1));
  for (const auto& f : fighters())
    if (name == f.code) { *len = end - i + 1; return f.character; }
  return -1;
}
double em(const QFont& f) { return f.pixelSize() > 0 ? f.pixelSize() : f.pointSizeF() * 96.0 / 72.0; }
QImage icon_image(const Piece& p, int px) {
  if (p.emote >= 0) return emote(p.emote, px);
  return pages::stock_icon(p.fighter, 0, px);
}
}  // namespace

const std::vector<Fighter>& picker_fighters() { return fighters(); }

const std::vector<QString>& picker_emoji() {
  // launcher_skin_beta.inl kPickEmoji
  static const std::vector<QString> k = {
      QStringLiteral("\U0001F602"), QStringLiteral("\U0001F923"), QStringLiteral("\U0001F62D"), QStringLiteral("\U0001F605"),
      QStringLiteral("\U0001F60E"), QStringLiteral("\U0001F525"), QStringLiteral("\U0001F44D"), QStringLiteral("\U0001F44E"),
      QStringLiteral("\U0001F44F"), QStringLiteral("\U0001F64F"), QStringLiteral("\U0001F480"), QStringLiteral("\U0001F621"),
      QStringLiteral("\U0001F62E"), QStringLiteral("\U0001F914"), QStringLiteral("\U0001F60F"), QStringLiteral("\U0001F634"),
      QStringLiteral("❤️"), QStringLiteral("\U0001F4AF"), QStringLiteral("\U0001F389"), QStringLiteral("\U0001F440"),
      QStringLiteral("\U0001F633"), QStringLiteral("\U0001F91D"), QStringLiteral("\U0001F624"), QStringLiteral("\U0001F9C2")};
  return k;
}

QImage emote(int which, int px) {
  if (which < 0 || which > 1 || px <= 0) return {};
  static QImage source[2];
  if (source[which].isNull())
    source[which] = QImage(which == 0 ? QStringLiteral(":/emotes/walter.png") : QStringLiteral(":/emotes/bailey.png"))
                        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
  if (source[which].isNull()) return {};
  static QHash<int, QImage> scaled;
  const int key = which << 16 | px;
  auto it = scaled.find(key);
  if (it == scaled.end()) it = scaled.insert(key, source[which].scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  return *it;
}

std::vector<Piece> pieces(const std::string& utf8) {
  std::vector<Piece> out;
  std::string run;
  auto flush = [&] { if (!run.empty()) { out.push_back({QString::fromStdString(run)}); run.clear(); } };
  for (size_t i = 0; i < utf8.size();) {
    if (utf8.compare(i, 8, ":walter:") == 0 || utf8.compare(i, 8, ":bailey:") == 0) {
      flush();
      Piece p; p.emote = utf8.compare(i, 8, ":walter:") == 0 ? 0 : 1;
      out.push_back(p);
      i += 8;
      continue;
    }
    size_t len = 0;
    if (const int f = icon_at(utf8, i, &len); f >= 0) {
      flush();
      Piece p; p.fighter = f;
      out.push_back(p);
      i += len;
      continue;
    }
    run += utf8[i++];
  }
  flush();
  return out;
}

Laid lay(const std::string& utf8, const QFont& f, double maxw) {
  Laid out;
  const QFontMetricsF fm(f);
  const double icon = std::round(em(f) * 1.35), line_h = std::max(fm.height(), icon);
  double x = 0, y = 0;
  auto newline = [&] { y += line_h; x = 0; };
  auto place = [&](const Piece& p, double w) {
    if (x > 0 && x + w > maxw) newline();
    out.at.push_back({p, x, y});
    x += w;
    out.w = std::max(out.w, x);
  };
  for (const Piece& p : pieces(utf8)) {
    if (p.fighter >= 0 || p.emote >= 0) { place(p, icon + 2); continue; }
    // words, each with the spaces after it, so a long line wraps
    int a = 0;
    while (a < p.text.size()) {
      int b = int(p.text.indexOf(QLatin1Char(' '), a));
      b = b < 0 ? int(p.text.size()) : b + 1;
      const QString word = p.text.mid(a, b - a);
      const double ww = fm.horizontalAdvance(word);
      if (ww <= maxw || maxw <= 0) {
        place({word}, ww);
      } else {   // longer than a line: by letters (whole graphemes, so an emoji is never cut)
        QTextBoundaryFinder g(QTextBoundaryFinder::Grapheme, word);
        int from = 0;
        while (from < word.size()) {
          int to = from, fit = from;
          g.setPosition(from);
          while ((to = int(g.toNextBoundary())) > 0 && fm.horizontalAdvance(word.mid(from, to - from)) <= maxw - x) fit = to;
          if (fit == from) {
            if (x > 0) { newline(); continue; }
            g.setPosition(from);
            fit = std::max(from + 1, int(g.toNextBoundary()));   // one grapheme wider than the line: alone
          }
          const QString chunk = word.mid(from, fit - from);
          place({chunk}, fm.horizontalAdvance(chunk));
          from = fit;
          if (from < word.size()) newline();
        }
      }
      a = b;
    }
  }
  out.h = y + line_h;
  return out;
}

void draw(QPainter& p, const Laid& l, double x0, double y0, const QFont& f, const QColor& c) {
  const QFontMetricsF fm(f);
  const double icon = std::round(em(f) * 1.35), line_h = std::max(fm.height(), icon);
  const double text_dy = (line_h - fm.height()) / 2;
  p.save();
  p.setFont(f);
  p.setPen(c);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  const double dpr = std::max(1.0, p.device() ? p.device()->devicePixelRatioF() * p.worldTransform().m11() : 1.0);
  for (const auto& a : l.at) {
    if (a.piece.fighter >= 0 || a.piece.emote >= 0) {
      const QImage im = icon_image(a.piece, int(std::lround(icon * dpr)));
      if (!im.isNull()) p.drawImage(QRectF(x0 + a.x, y0 + a.y + (line_h - icon) / 2, icon, icon), im);
      continue;
    }
    p.drawText(QPointF(x0 + a.x, y0 + a.y + text_dy + fm.ascent()), a.piece.text);
  }
  p.restore();
}

// ------------------------------------------------------------------------------------------------ the DM view
QString ChatView::html(const std::string& utf8) {
  QString out;
  for (const Piece& p : pieces(utf8)) {
    if (p.emote >= 0) out += QStringLiteral("<img src='mu:emote/%1' width='18' height='18'>").arg(p.emote);
    else if (p.fighter >= 0) out += QStringLiteral("<img src='mu:fighter/%1' width='18' height='18'>").arg(p.fighter);
    else out += p.text.toHtmlEscaped();
  }
  return out;
}

QVariant ChatView::loadResource(int type, const QUrl& name) {
  if (type == QTextDocument::ImageResource && name.scheme() == QLatin1String("mu")) {
    const QStringList parts = name.path().split(QLatin1Char('/'));
    if (parts.size() == 2) {
      const int n = parts[1].toInt();
      const int px = int(std::lround(18 * std::max(1.0, devicePixelRatioF())));
      QImage im = parts[0] == QLatin1String("emote") ? emote(n, px) : pages::stock_icon(n, 0, px);
      if (!im.isNull()) { im.setDevicePixelRatio(px / 18.0); return im; }
    }
    return {};
  }
  return QTextBrowser::loadResource(type, name);
}

// ------------------------------------------------------------------------------------------------ the picker
void open_picker(QWidget* parent, const QPoint& anchor, std::function<void(const QString&)> insert) {
  const auto& P = theme::pal();
  auto* panel = new QFrame(parent, Qt::Popup);
  panel->setAttribute(Qt::WA_DeleteOnClose);
  panel->setObjectName(QStringLiteral("picker"));
  panel->setAccessibleName(L10(QStringLiteral("Emoji")));
  panel->setStyleSheet(QStringLiteral(
      "#picker { background: %1; border: 1px solid %2; border-radius: 10px; }"
      "QLabel { color: %3; background: transparent; }"
      "QToolButton { background: transparent; border: none; border-radius: 6px; color: white; }"
      "QToolButton:hover { background: %4; }")
      .arg(P.raised.name(), P.accent.name(), P.dim.name(), P.soft_page.name()));
  auto* col = new QVBoxLayout(panel);
  col->setContentsMargins(8, 6, 8, 8);
  col->setSpacing(2);
  constexpr int kCell = 28, kPerRow = 8;
  auto heading = [&](const QString& t) {
    auto* l = new QLabel(L10(t), panel);
    l->setFont(theme::font(theme::Face::F11));
    col->addWidget(l);
  };
  auto grid = [&] {
    auto* g = new QGridLayout;
    g->setSpacing(2);
    g->setContentsMargins(0, 0, 0, 4);
    col->addLayout(g);
    return g;
  };
  auto cell = [&](QGridLayout* g, int i, const QString& tip, const QString& add) {
    auto* b = new QToolButton(panel);
    b->setFixedSize(kCell, kCell);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setAutoRaise(true);
    QObject::connect(b, &QToolButton::clicked, panel, [insert, add] { if (insert) insert(add); });
    g->addWidget(b, i / kPerRow, i % kPerRow);
    return b;
  };
  heading(QStringLiteral("Melee Unlocked"));   // Walter and Bailey
  {
    QGridLayout* g = grid();
    const char* names[2] = {"walter", "bailey"};
    for (int i = 0; i < 2; ++i) {
      QToolButton* b = cell(g, i, QStringLiteral(":%1:").arg(QLatin1String(names[i])), QStringLiteral(":%1:").arg(QLatin1String(names[i])));
      QImage im = emote(i, 48);
      im.setDevicePixelRatio(2);
      b->setIcon(QPixmap::fromImage(im));
      b->setIconSize(QSize(22, 22));
    }
  }
  heading(QStringLiteral("Emoji"));
  {
    QGridLayout* g = grid();
    QFont f = panel->font();
    f.setPixelSize(17);
    const auto& list = picker_emoji();
    for (int i = 0; i < int(list.size()); ++i) {
      QToolButton* b = cell(g, i, list[size_t(i)], list[size_t(i)]);
      b->setText(list[size_t(i)]);
      b->setFont(f);
    }
  }
  heading(QStringLiteral("Fighters"));
  {
    QGridLayout* g = grid();
    const auto& list = fighters();
    for (int i = 0; i < int(list.size()); ++i) {
      const QString code = QStringLiteral(":%1:").arg(list[size_t(i)].code);
      QToolButton* b = cell(g, i, code, code);
      QImage im = pages::stock_icon(list[size_t(i)].character, 0, 44);
      im.setDevicePixelRatio(2);
      b->setIcon(QPixmap::fromImage(im));
      b->setIconSize(QSize(22, 22));
    }
  }
  panel->adjustSize();
  // Above the button, its right edge on the button's, kept on the window's screen.
  QPoint at(anchor.x() - panel->width(), anchor.y() - panel->height() - 8);
  if (parent) {
    const QRect win(parent->window()->mapToGlobal(QPoint(0, 0)), parent->window()->size());
    at.setX(std::clamp(at.x(), win.left() + 4, std::max(win.left() + 4, win.right() - panel->width() - 4)));
    if (at.y() < win.top() + 4) at.setY(anchor.y() + 32);
  }
  panel->move(at);
  panel->show();
}

}  // namespace chat_text
