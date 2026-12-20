// SPDX-License-Identifier: GPL-2.0-or-later
#include "ReplaysPage.h"

#include "../MeleeText.h"
#include "../SkinPaint.h"
#include "../Theme.h"

#include <QAction>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QVBoxLayout>
#include <QUrl>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace pages {
using namespace theme;
namespace rs = launcher::replay_stats;

namespace {
constexpr double kLeft = 190;   // Windows' window x of the page's left edge: the compact sidebar
constexpr double CX = 212;      // the content column
constexpr double kRowH = 84;

// Classic colours the page keeps in Brawl Online (bo() maps only the greys and the accent; launcher_replays.inl
// paints its cards, rows and badges with these as they are).
const QColor kGold(0xF2, 0xC9, 0x4C), kCard(0x13, 0x1A, 0x2A), kCardHot(0x18, 0x21, 0x35), kCardRim(0x24, 0x2E, 0x46);
const QColor kRowA(0x16, 0x1E, 0x30), kRowB(0x1A, 0x23, 0x37), kSection(0x23, 0x2D, 0x47), kHead(0x28, 0x33, 0x50);
const QColor kChip(0x1B, 0x24, 0x38), kDetail(0xC4, 0xCD, 0xDD), kOk(0x5A, 0xC8, 0x8A), kRed(0xD9, 0x4A, 0x4A);
const QColor kRedDark(0x3A, 0x1E, 0x24), kWatchInk(0x0E, 0x15, 0x22);
QColor field() { return darker(pal().page, 0.72); }      // C_FIELD
QColor border() { return pal().line_strong; }             // C_FIELD_BORDER, C_BTN_BORDER, C_SEP
QColor rgb(uint32_t c) { return QColor(QRgb(0xFF000000u | c)); }
QColor mix(const QColor& a, const QColor& b, double t) {
  return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                          float(a.blueF() + (b.blueF() - a.blueF()) * t));
}
QString q(const std::string& s) { return QString::fromStdString(s); }

bool melee_drawable(const QString& s) {
  for (QChar c : s)
    if (c.unicode() < 32 || c.unicode() > 126) return false;
  return !s.isEmpty();
}
// Text in a box, vertically centred and cut with "..." (DrawTextW DT_VCENTER | DT_END_ELLIPSIS). In the Melee
// looks, semibold and bold text Melee's font can draw is drawn in it (launcher_melee_look.cpp melee_size: the cell
// is the font's height times 1.08).
void text(QPainter& p, const QString& s0, const QRectF& r, double px, int weight, const QColor& c,
          Qt::Alignment a = Qt::AlignLeft) {
  if (s0.isEmpty() || r.width() <= 0) return;
  const QString s = L10(s0);
  if (weight >= QFont::DemiBold && melee_drawable(s)) {
    const double cell = std::round(px * 1.08);
    melee_text::draw(p, s, r.x(), r.y() + (r.height() - cell) / 2, cell / 0.78, c, r.width(), 0, a);
    return;
  }
  const QFont f = font_px(px, weight);
  p.save();
  p.setFont(f);
  p.setPen(c);
  p.drawText(r, int(a | Qt::AlignVCenter) | Qt::TextSingleLine, QFontMetricsF(f).elidedText(s, Qt::ElideRight, r.width()));
  p.restore();
}
double text_w(const QString& s, double px, int weight) {
  if (weight >= QFont::DemiBold && melee_drawable(s)) return melee_text::width(s, std::round(px * 1.08) / 0.78);
  return text_width(font_px(px, weight), s);
}
// cell(): a stats table cell, inset 10 on the left and 6 on the right.
void cell(QPainter& p, const QString& s, const QRectF& r, const QColor& c, double px = 12, int weight = QFont::Normal) {
  text(p, s, r.adjusted(10, 0, -6, 0), px, weight, c);
}
void fill(QPainter& p, const QRectF& r, const QColor& c) { p.fillRect(r, c); }
void round_rect(QPainter& p, const QRectF& r, double radius, const QColor& fill_c, const QColor& rim) {
  fill_box(p, r.x(), r.y(), r.width(), r.height(), radius, fill_c);
  if (rim.isValid()) line_box(p, r.x(), r.y(), r.width(), r.height(), radius, rim);
}
// The play triangle of the Watch circle (U+25B6 in Segoe UI Symbol 11).
void play_glyph(QPainter& p, const QPointF& c, double s, const QColor& col) {
  QPainterPath t;
  t.moveTo(c.x() - s * 0.4, c.y() - s * 0.5);
  t.lineTo(c.x() + s * 0.55, c.y());
  t.lineTo(c.x() - s * 0.4, c.y() + s * 0.5);
  t.closeSubpath();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.fillPath(t, col);
  p.restore();
}
void crown(QPainter& p, const QRectF& r) { text(p, QString(QChar(0x265B)), r, 13, QFont::Normal, kGold, Qt::AlignCenter); }
void icon_at(QPainter& p, int character, int costume, double x, double y, double px) {
  const QImage img = stock_icon(character, costume, int(std::ceil(px * p.device()->devicePixelRatioF())));
  if (img.isNull()) return;
  p.save();
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  p.drawImage(QRectF(x, y, px, px), img);
  p.restore();
}
QString player_name(const launcher::replay::Player& pl) {
  return q(!pl.name.empty() ? pl.name : !pl.code.empty() ? pl.code : launcher::replay::character_name(pl.character));
}
// Lunar Melee's upload key: the player's own, made on their lunarmelee.com Account page (Uploads) and pasted here.
// True when a key was saved (or removed on purpose).
bool ask_lunar_key(QWidget* parent) {
  QDialog d(parent);
  d.setWindowTitle(L10(QStringLiteral("Lunar Melee upload key")));
  auto* box = new QVBoxLayout(&d);
  const QString page = QString::fromLatin1(core::lunar::key_page());
  auto* text = new QLabel(L10(QStringLiteral("Make an upload key on your Lunar Melee account page (Uploads), then paste it here. Leave it empty to remove it.")) +
                              QStringLiteral("<br><a href=\"%1\">%1</a>").arg(page), &d);
  text->setWordWrap(true);
  text->setTextFormat(Qt::RichText);
  text->setOpenExternalLinks(true);
  box->addWidget(text);
  auto* edit = new QLineEdit(&d);
  edit->setEchoMode(QLineEdit::Password);
  edit->setPlaceholderText(QStringLiteral("lunar_up_..."));
  box->addWidget(edit);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
    if (core::lunar::set_key(edit->text().toStdString())) d.accept();
    else text->setText(L10(QStringLiteral("That is not a Lunar Melee upload key: it starts with lunar_up_.")) +
                       QStringLiteral("<br><a href=\"%1\">%1</a>").arg(page));
  });
  QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  box->addWidget(buttons);
  d.resize(460, d.sizeHint().height());
  return d.exec() == QDialog::Accepted;
}
}  // namespace

// ------------------------------------------------------------------------------------------------ stock icons
namespace {
// The 64 px PNG of a Windows .ico (stock_icons/<id>.ico holds 32 and 64 px PNG images).
QImage ico_png(const QByteArray& ico) {
  auto u16 = [&](int at) { return int(uchar(ico[at])) | int(uchar(ico[at + 1])) << 8; };
  auto u32 = [&](int at) { return uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16; };
  if (ico.size() < 6 || u16(0) != 0 || u16(2) != 1) return {};
  QImage best;
  for (int i = 0, n = u16(4); i < n && 6 + i * 16 + 16 <= ico.size(); ++i) {
    const int e = 6 + i * 16;
    const uint32_t size = u32(e + 8), offset = u32(e + 12);
    if (offset >= uint32_t(ico.size()) || size > uint32_t(ico.size()) - offset) continue;
    QImage img = QImage::fromData(ico.mid(int(offset), int(size)));
    if (!img.isNull() && img.width() > best.width()) best = img;
  }
  return best;
}
// User/StockIcons/<character>-<costume>.rgba: width and height (little-endian uint32, 1..256), then straight RGBA.
QImage rgba_file(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  const QByteArray d = f.readAll();
  if (d.size() < 8) return {};
  auto u32 = [&](int at) { return uint32_t(uchar(d[at])) | uint32_t(uchar(d[at + 1])) << 8 | uint32_t(uchar(d[at + 2])) << 16 | uint32_t(uchar(d[at + 3])) << 24; };
  const uint32_t w = u32(0), h = u32(4);
  if (w < 1 || w > 256 || h < 1 || h > 256 || uint32_t(d.size()) < 8 + w * h * 4) return {};
  QImage img(reinterpret_cast<const uchar*>(d.constData()) + 8, int(w), int(h), int(w * 4), QImage::Format_RGBA8888);
  return img.copy();
}
}  // namespace

QImage stock_icon(int character, int costume, int px) {
  if (character < 0 || character > 25 || px <= 0) return {};
  static QHash<int, QImage> source;   // (character, costume): tried once, failures included
  const int key = character * 16 + std::clamp(costume, 0, 15);
  auto it = source.find(key);
  if (it == source.end()) {
    QImage img;
    if (costume >= 1 && costume <= 5)
      img = rgba_file(q(core::settings::exe_dir()) + L10a(QStringLiteral("/User/StockIcons/%1-%2.rgba")).arg(character).arg(costume));
    if (img.isNull()) {
      QFile f(L10a(QStringLiteral(":/stock/%1.ico")).arg(character));
      if (f.open(QIODevice::ReadOnly)) img = ico_png(f.readAll());
    }
    it = source.insert(key, img.convertToFormat(QImage::Format_ARGB32_Premultiplied));
  }
  if (it->isNull()) return {};
  static QHash<qint64, QImage> scaled;
  const qint64 skey = qint64(key) << 16 | px;
  auto s = scaled.find(skey);
  if (s == scaled.end()) s = scaled.insert(skey, it->scaled(px, px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
  return *s;
}

// ------------------------------------------------------------------------------------------------ the list
ReplayList::ReplayList(QWidget* parent) : QAbstractScrollArea(parent) {
  setFrameShape(QFrame::NoFrame);
  setMouseTracking(true);
  viewport()->setMouseTracking(true);
  viewport()->setAutoFillBackground(false);
  setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setFocusPolicy(Qt::StrongFocus);
  verticalScrollBar()->setSingleStep(28);
  viewport()->setCursor(Qt::PointingHandCursor);
}

void ReplayList::set_rows(std::vector<core::replays::Row> rows, int select_index) {
  rows_ = std::move(rows);
  queue_ = core::replays::queue();
  selected_ = rows_.empty() ? -1 : 0;
  for (size_t i = 0; i < rows_.size(); ++i)
    if (int(rows_[i].index) == select_index) selected_ = int(i);
  if (hot_row_ >= int(rows_.size())) hot_row_ = -1;
  armed_ = -1;
  update_range();
  viewport()->update();
}

void ReplayList::select(int row) {
  if (row < 0 || row >= int(rows_.size())) return;
  selected_ = row;
  ensure_visible(row);
  viewport()->update();
  if (on_changed) on_changed(row);
}

void ReplayList::update_range() {
  const int total = int(rows_.size() * kRowH);
  verticalScrollBar()->setPageStep(viewport()->height());
  verticalScrollBar()->setRange(0, std::max(0, total - viewport()->height()));
}
void ReplayList::resizeEvent(QResizeEvent* e) {
  QAbstractScrollArea::resizeEvent(e);
  update_range();
}
void ReplayList::ensure_visible(int row) {
  const int top = int(row * kRowH), y = verticalScrollBar()->value();
  if (top < y) verticalScrollBar()->setValue(top);
  else if (top + kRowH > y + viewport()->height()) verticalScrollBar()->setValue(int(top + kRowH - viewport()->height()));
}

// card_zones(): the card and its right-hand controls, in viewport coordinates.
ReplayList::Zones ReplayList::zones(int row) const {
  Zones z;
  const double y = row * kRowH - verticalScrollBar()->value();
  z.card = QRectF(4, y + 4, viewport()->width() - 12, kRowH - 8);
  const double R = z.card.right(), T = z.card.top();
  z.watch = QRectF(R - 46, T + 12, 30, 30);
  const double sw = std::max(62.0, text_w(L10(QStringLiteral("Stats")), 11, QFont::DemiBold) + 20);
  z.stats = QRectF(R - 56 - sw, T + 14, sw, 26);
  z.queue = QRectF(z.stats.left() - 38, T + 13, 28, 28);
  const double dw = std::max(56.0, std::max(text_w(L10(QStringLiteral("Delete")), 11, QFont::DemiBold),
                                            text_w(L10(QStringLiteral("Sure?")), 11, QFont::DemiBold)) + 20);
  z.del = QRectF(z.queue.left() - 10 - dw, T + 14, dw, 26);
  return z;
}
void ReplayList::at(const QPoint& pos, int* row, int* zone) const {
  *row = -1;
  *zone = -1;
  const int r = int((pos.y() + verticalScrollBar()->value()) / kRowH);
  if (pos.y() < 0 || r < 0 || r >= int(rows_.size())) return;
  const Zones z = zones(r);
  *row = r;
  *zone = z.stats.contains(pos) ? Z_STATS : z.watch.contains(pos) ? Z_WATCH : z.queue.contains(pos) ? Z_QUEUE
        : z.del.contains(pos) ? Z_DELETE : Z_CARD;
}

void ReplayList::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  p.setRenderHint(QPainter::TextAntialiasing);
  const auto& P = pal();
  queue_ = core::replays::queue();
  const int first = verticalScrollBar()->value() / int(kRowH);
  for (int i = first; i < int(rows_.size()); ++i) {
    const Zones z = zones(i);
    if (z.card.top() > viewport()->height()) break;
    const auto& row = rows_[i];
    fill(p, QRectF(0, z.card.top() - 4, viewport()->width(), kRowH), P.page);   // C_CONTENT_BOT
    const bool hot = i == hot_row_, sel = i == selected_;
    // The card: navy into the stage's tint (hgrad: not mapped by bo(), so the same in every look), radius 8.
    const QColor tint = rgb(rs::stage_tint(row.stage_id));
    QLinearGradient g(z.card.topLeft(), z.card.topRight());
    g.setColorAt(0, hot ? kCardHot : kCard);
    g.setColorAt(1, mix(kCard, tint, hot ? 0.75 : 0.60));
    QPainterPath path;
    path.addRoundedRect(z.card.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillPath(path, g);
    p.restore();
    line_box(p, z.card.x(), z.card.y(), z.card.width(), z.card.height(), 8, sel ? P.accent : hot ? border() : kCardRim);

    // Players: stock icon, then the code (or name) in the port's pill; the winner's crown; "vs" between two.
    const double cy = z.card.top() + 28;
    double x = z.card.left() + 16;
    p.save();
    p.setClipRect(QRectF(0, z.card.top(), z.del.left() - 8, z.card.height()));
    if (row.sides.empty()) {
      text(p, QFileInfo(q(row.file_name)).completeBaseName(), QRectF(x, cy - 12, z.del.left() - 8 - x, 24), 13,
           QFont::DemiBold, P.text);
    }
    for (size_t s = 0; s < row.sides.size(); ++s) {
      const auto& side = row.sides[s];
      if (s) {
        text(p, row.sides.size() == 2 ? QStringLiteral("vs") : QString(QChar(0xB7)), QRectF(x + 4, cy - 10, 26, 20), 12,
             QFont::DemiBold, P.text2, Qt::AlignCenter);
        x += 34;
      }
      icon_at(p, side.character, side.costume, x, cy - 12, 24);
      x += 28;
      const QString tag = q(!side.code.empty() ? side.code : side.name);
      const double w = text_w(tag, 12, QFont::Bold) + 22;
      const QColor pc = rgb(rs::port_color(side.port));
      const QRectF pill(x, cy - 11, w, 22);
      round_rect(p, pill, 11, mix(kCard, pc, 0.45), pc);
      text(p, tag, pill, 12, QFont::Bold, P.text, Qt::AlignCenter);
      if (side.winner) crown(p, QRectF(pill.right() - 9, pill.top() - 12, 18, 16));
      x += w;
    }
    p.restore();

    // The detail line and the file name.
    QString detail = q(row.date);
    if (!row.duration.empty()) detail += QStringLiteral("     ") + QChar(0x23F1) + QLatin1Char(' ') + q(row.duration);
    if (!row.stage.empty()) detail += QStringLiteral("     ") + QChar(0x25B2) + QLatin1Char(' ') + q(row.stage);
    const QRectF dl(z.card.left() + 16, z.card.top() + 48, z.card.width() - 216, z.card.height() - 56);
    text(p, detail, dl, 12, QFont::Normal, kDetail);
    // Lunar Melee: a mark right of the file name while it waits, once Lunar has it, or when Lunar refused it.
    QString lunar_mark;
    QColor lunar_color = P.text2;
    switch (core::lunar::state(row.path)) {
      case core::lunar::State::Queued: lunar_mark = L10(QStringLiteral("Lunar: waiting")); break;
      case core::lunar::State::Uploading: lunar_mark = QString(QChar(0x2191)) + QLatin1Char(' ') + L10(QStringLiteral("Lunar")); lunar_color = P.accent; break;
      case core::lunar::State::Sent:
      case core::lunar::State::InLunar: lunar_mark = QString(QChar(0x2713)) + QLatin1Char(' ') + L10(QStringLiteral("Lunar")); lunar_color = kOk; break;
      case core::lunar::State::Rejected: lunar_mark = QString(QChar(0x2717)) + QLatin1Char(' ') + L10(QStringLiteral("Lunar")); lunar_color = kRed; break;
      default: break;
    }
    const double mark_w = lunar_mark.isEmpty() ? 0 : text_w(lunar_mark, 11, QFont::DemiBold) + 12;
    if (mark_w > 0)
      text(p, lunar_mark, QRectF(z.card.right() - 16 - mark_w, dl.y(), mark_w, dl.height()), 11, QFont::DemiBold, lunar_color, Qt::AlignRight);
    text(p, q(row.file_name), QRectF(z.card.right() - 260, dl.y(), 244 - mark_w, dl.height()), 11, QFont::Normal, P.text2,
         Qt::AlignRight);

    // Delete (armed: "Sure?"), the queue badge, Stats, Watch.
    const bool armed = armed_ == i;
    const bool del_hot = hot && hot_zone_ == Z_DELETE;
    round_rect(p, z.del, 13, armed ? kRed : del_hot ? kRedDark : kChip, armed || del_hot ? kRed : border());
    text(p, armed ? L10(QStringLiteral("Sure?")) : L10(QStringLiteral("Delete")), z.del, 11, QFont::DemiBold,
         armed ? P.text : del_hot ? kRed : P.text2, Qt::AlignCenter);

    const auto qit = std::find(queue_.begin(), queue_.end(), row.path);
    const bool q_hot = hot && hot_zone_ == Z_QUEUE;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (qit != queue_.end()) {
      QLinearGradient qg(z.queue.topLeft(), z.queue.bottomLeft());
      qg.setColorAt(0, P.accent);
      qg.setColorAt(1, darker(P.accent, 0.8));
      p.setBrush(qg);
      p.setPen(q_hot ? QPen(P.text, 1) : Qt::NoPen);
      p.drawEllipse(z.queue.adjusted(0.5, 0.5, -0.5, -0.5));
      p.restore();
      text(p, QString::number(int(qit - queue_.begin()) + 1), z.queue, 12, QFont::Bold, Qt::white, Qt::AlignCenter);
    } else {
      p.setBrush(kChip);
      p.setPen(QPen(q_hot ? P.accent : border(), 1));
      p.drawEllipse(z.queue.adjusted(0.5, 0.5, -0.5, -0.5));
      p.restore();
      text(p, QStringLiteral("+"), z.queue, 14, QFont::DemiBold, q_hot ? P.text : P.text2, Qt::AlignCenter);
    }

    const bool s_hot = hot && hot_zone_ == Z_STATS;
    round_rect(p, z.stats, 13, s_hot ? P.raised : kChip, s_hot ? P.accent : border());
    text(p, L10(QStringLiteral("Stats")), z.stats, 11, QFont::DemiBold, P.text, Qt::AlignCenter);

    const bool w_hot = hot && hot_zone_ == Z_WATCH;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(w_hot ? kOk : kChip);
    p.setPen(QPen(kOk, 1));
    p.drawEllipse(z.watch.adjusted(0.5, 0.5, -0.5, -0.5));
    p.restore();
    play_glyph(p, z.watch.center() + QPointF(1.5, 0), 11, w_hot ? kWatchInk : kOk);
  }
}

void ReplayList::mouseMoveEvent(QMouseEvent* e) {
  int row, zone;
  at(e->position().toPoint(), &row, &zone);
  if (row != hot_row_ || zone != hot_zone_) {
    hot_row_ = row;
    hot_zone_ = zone;
    viewport()->update();
  }
}
void ReplayList::leaveEvent(QEvent*) {
  hot_row_ = hot_zone_ = -1;
  armed_ = -1;
  viewport()->update();
}
void ReplayList::mousePressEvent(QMouseEvent* e) {
  setFocus();
  if (e->button() != Qt::RightButton) return;
  int row, zone;
  at(e->position().toPoint(), &row, &zone);
  if (row < 0) return;
  select(row);
  if (on_menu) on_menu(row, e->globalPosition().toPoint());
}
void ReplayList::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  int row, zone;
  at(e->position().toPoint(), &row, &zone);
  if (row < 0) return;
  const bool was_armed = armed_ == row;
  if (zone != Z_DELETE) armed_ = -1;
  select(row);
  switch (zone) {
    case Z_WATCH:
      if (on_watch) on_watch(row);
      break;
    case Z_QUEUE:
      core::replays::toggle_queue(rows_[row].path);
      viewport()->update();
      if (on_changed) on_changed(row);
      break;
    case Z_DELETE:
      if (!was_armed) { armed_ = row; viewport()->update(); break; }
      armed_ = -1;
      {
        std::string why;
        const std::string name = rows_[row].file_name;
        if (!core::replays::remove(rows_[row].path, &why))
          core::status::set(name + " could not be moved to the trash: " + why + ".");
      }
      break;
    default:
      if (on_stats) on_stats(row);
  }
}
void ReplayList::keyPressEvent(QKeyEvent* e) {
  const int page = std::max(1, int(viewport()->height() / kRowH));
  int to = selected_;
  switch (e->key()) {
    case Qt::Key_Up: to = selected_ - 1; break;
    case Qt::Key_Down: to = selected_ + 1; break;
    case Qt::Key_PageUp: to = selected_ - page; break;
    case Qt::Key_PageDown: to = selected_ + page; break;
    case Qt::Key_Home: to = 0; break;
    case Qt::Key_End: to = int(rows_.size()) - 1; break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      if (selected_ >= 0 && on_stats) on_stats(selected_);
      return;
    case Qt::Key_Menu:
      if (selected_ >= 0 && on_menu) on_menu(selected_, mapToGlobal(QPoint(20, 20)));
      return;
    default: QAbstractScrollArea::keyPressEvent(e); return;
  }
  if (!rows_.empty()) select(std::clamp(to, 0, int(rows_.size()) - 1));
}

// ------------------------------------------------------------------------------------------------ the stats view
StatsPanel::StatsPanel(QWidget* parent) : QAbstractScrollArea(parent) {
  setFrameShape(QFrame::NoFrame);
  setMouseTracking(true);
  viewport()->setMouseTracking(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setFocusPolicy(Qt::StrongFocus);
  verticalScrollBar()->setSingleStep(40);
}
void StatsPanel::set_stats(const core::replays::Stats& s) {
  const bool other = s.path != st_.path;
  st_ = s;
  hover_bin_ = -1;
  if (other) verticalScrollBar()->setValue(0);
  viewport()->update();
}
void StatsPanel::resizeEvent(QResizeEvent* e) {
  QAbstractScrollArea::resizeEvent(e);
  verticalScrollBar()->setPageStep(viewport()->height());
  verticalScrollBar()->setRange(0, std::max(0, int(height_) - viewport()->height()));
}

void StatsPanel::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  p.setRenderHint(QPainter::TextAntialiasing);
  fill(p, viewport()->rect(), pal().page);   // C_CONTENT_BOT
  p.translate(0, -verticalScrollBar()->value());
  const double h = draw(p, viewport()->width());
  if (std::abs(h - height_) > 0.5) {
    height_ = h;
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, int(h) - viewport()->height()));
  }
}

double StatsPanel::draw_trace(QPainter& p, double x, double width, double y) {
  const auto& view = st_.trace;
  const auto& P = pal();
  plot_ = QRectF();
  if (!view.present) return 0;
  text(p, L10(QStringLiteral("Network and timing")), QRectF(x, y, width, 28), 20, QFont::DemiBold, P.text);
  if (!view.error.empty()) {
    cell(p, q(view.error), QRectF(x, y + 32, width, 40), P.text2);
    return 90;
  }
  if (view.bins.empty()) return 40;
  cell(p, QString::asprintf("%.1f seconds   %zu waits   %zu rollbacks   %zu shed   %zu advanced   %zu marks", view.seconds,
                            view.waits, view.rollbacks, view.sheds, view.advances,
                            view.marks[0] + view.marks[1] + view.marks[2] + view.marks[3]),
       QRectF(x, y + 30, width, 26), P.text2);
  const double px = x + 10, pw = std::max(1.0, width - 20);
  const double ty = y + 64, th = 90, ry = y + 160, rh = 24, my = y + 190;
  plot_ = QRectF(px, ty, pw, my + 18 - ty);
  fill(p, QRectF(px, ty, pw, th), field());
  fill(p, QRectF(px, ry, pw, rh), field());
  const QColor interval(90, 110, 140), work(120, 220, 140), wait(230, 70, 70), roll(255, 150, 60), ping(0, 220, 220);
  const QColor shed = kGold, advance(120, 200, 255);
  const QColor marks[4] = {P.text, QColor(220, 130, 255), QColor(100, 180, 255), QColor(240, 130, 180)};
  const uint8_t mark_flags[4] = {net_trace::kMark, net_trace::kMarkVisual, net_trace::kMarkInput, net_trace::kMarkAudio};
  const size_t n = view.bins.size();
  QPainterPath ping_line;
  bool previous = false;
  for (size_t i = 0; i < n; ++i) {
    const auto& b = view.bins[i];
    const double bx = std::floor(px + double(i) * pw / n);
    const double end = std::max(bx + 1, std::floor(px + double(i + 1) * pw / n));
    const double bw = end - bx;
    if (b.waits) fill(p, QRectF(bx, ty, bw, th), wait);
    const double ih = std::floor(th * std::clamp(b.interval_ms / 50.0, 0.0, 1.0));
    const double wh = std::floor(th * std::clamp(double(b.work_ms) / 50.0, 0.0, 1.0));
    fill(p, QRectF(bx, ty + th - ih, bw, ih), b.interval_ms > 25 ? kGold : interval);
    fill(p, QRectF(bx, ty + th - wh, bw, wh), work);
    if (b.sheds) fill(p, QRectF(bx, ty, bw, 4), shed);
    if (b.advances) fill(p, QRectF(bx, ty + 5, bw, 4), advance);
    if (b.rollbacks) {
      const double h = std::max(2.0, std::floor(rh * std::min<unsigned>(b.depth, 7) / 7));
      fill(p, QRectF(bx, ry + rh - h, bw, h), roll);
    }
    for (int m = 0; m < 4; ++m)
      if (b.flags & mark_flags[m]) fill(p, QRectF(bx, my + m * 4, std::max(bw, 2.0), 3), marks[m]);
    if (b.ticks) {
      const QPointF pt(bx, ty + th - std::floor(th * std::min<unsigned>(b.ping_ms, 200) / 200));
      if (previous) ping_line.lineTo(pt);
      else ping_line.moveTo(pt);
      previous = true;
    } else previous = false;
  }
  p.save();
  p.setPen(QPen(ping, 1));
  p.setBrush(Qt::NoBrush);
  p.drawPath(ping_line);
  p.restore();
  fill(p, QRectF(px, ty + th - std::floor(th * (1000.0 / 60.0) / 50), pw, 1), P.dim);
  cell(p, QStringLiteral("0:00"), QRectF(px - 10, y + 212, pw / 2 + 10, 20), P.text2);
  const int seconds = int(std::min(view.seconds, 1e9));
  text(p, QString::asprintf("%d:%02d elapsed", seconds / 60, seconds % 60), QRectF(px + pw / 2, y + 212, pw / 2, 20), 12,
       QFont::Normal, P.text2, Qt::AlignRight);
  struct Key { const char* label; QColor color; };
  const Key keys[] = {{"Frame (top: 50 ms)", interval}, {"Work", work}, {"Wait", wait}, {"Rollback (top: 7)", roll},
                      {"Ping (top: 200 ms)", ping}, {"Shed", shed}, {"Advanced", advance}, {"Mark", marks[0]},
                      {"Visual", marks[1]}, {"Input", marks[2]}, {"Audio", marks[3]}};
  double kx = px, ky = y + 236;
  for (const auto& key : keys) {
    const QString label = QString::fromLatin1(key.label);
    const double kw = 18 + text_w(label, 11, QFont::Normal);
    if (kx > px && kx + kw > px + pw) { kx = px; ky += 20; }
    fill(p, QRectF(kx, ky + 5, 7, 7), key.color);
    text(p, label, QRectF(kx + 10, ky, kw, 18), 11, QFont::Normal, P.text2);
    kx += kw + 8;
  }
  const double detail_y = ky + 25;
  if (hover_bin_ >= 0 && hover_bin_ < int(n)) {
    const auto& b = view.bins[size_t(hover_bin_)];
    fill(p, QRectF(std::floor(px + double(hover_bin_) * pw / n), ty, 1, my + 18 - ty), P.text);
    cell(p, QString::asprintf("%.1f s   peak frame %.1f ms   work %.1f ms   ping %u ms", view.seconds * hover_bin_ / n,
                              b.interval_ms, double(b.work_ms), unsigned(b.ping_ms)),
         QRectF(x, detail_y, width, 22), P.text);
    cell(p, QString::asprintf("%u ticks   %u waits   %u rollbacks (depth %u)   %u shed   %u advanced", b.ticks, b.waits,
                              b.rollbacks, unsigned(b.depth), b.sheds, b.advances),
         QRectF(x, detail_y + 22, width, 22), P.text2);
  } else {
    cell(p, L10(QStringLiteral("Move over the graph to inspect a time range.")), QRectF(x, detail_y, width, 22), P.text2);
    if (view.skipped)
      cell(p, QString::asprintf("%zu incomplete or invalid timing records skipped.", view.skipped),
           QRectF(x, detail_y + 22, width, 22), P.text2);
  }
  return detail_y + 58 - y;
}

double StatsPanel::draw(QPainter& p, double width) {
  const auto& P = pal();
  const auto& r = st_.info;
  const double X0 = 4, W = width - 8;
  double y = 0;
  if (st_.path.empty()) return 0;
  if (!st_.loading) y += draw_trace(p, X0, W, y);
  auto note = [&](const QString& s) {
    text(p, s, QRectF(X0, y + 40, W, 40), 14, QFont::Normal, P.text2, Qt::AlignCenter);
    return y + 120;
  };
  if (st_.loading) return note(L10(QStringLiteral("Reading the match...")));
  if (!r.valid) return note(L10(QStringLiteral("This file has no readable match data.")));
  if (r.players.size() != 2) return note(L10(QStringLiteral("Detailed stats are shown for one-on-one matches.")));
  if (!r.stats_loaded) return note(L10(QStringLiteral("Reading the match...")));

  auto player_header = [&](const QRectF& box, const launcher::replay::Player& pl) {
    fill(p, box, kHead);
    icon_at(p, pl.character, pl.costume, box.x() + 10, box.y() + (box.height() - 22) / 2, 22);
    const QString name = player_name(pl);
    double size = 14;
    const double room = box.width() - 48;
    while (size > 10 && text_w(name, size, QFont::DemiBold) > room) size -= 1;
    text(p, name, QRectF(box.x() + 40, box.y(), room, box.height()), size, QFont::DemiBold, P.text);
  };

  // Overall.
  text(p, L10(QStringLiteral("Overall")), QRectF(X0, y + 8, W, 32), 20, QFont::DemiBold, P.text);
  y += 48;
  const double c0 = std::floor(W * 43 / 100), cw = std::floor((W - c0) / 2);
  fill(p, QRectF(X0, y, W, 40), kHead);
  for (int i = 0; i < 2; ++i) {
    const double x = X0 + c0 + i * cw;
    const auto& pl = r.players[size_t(i)];
    icon_at(p, pl.character, pl.costume, x + 10, y + 9, 22);
    const QString name = player_name(pl);
    double size = 14;
    while (size > 10 && text_w(name, size, QFont::DemiBold) > cw - 44) size -= 1;
    text(p, name, QRectF(x + 38, y, cw - 44, 40), size, QFont::DemiBold, P.text);
  }
  y += 40;
  int n = 0;
  for (const auto& row : rs::overall_rows(r)) {
    const double h = row.section ? 28 : 34;
    const QRectF line(X0, y, W, h);
    if (row.section) {
      fill(p, line, kSection);
      cell(p, q(row.label), line, P.text, 12, QFont::Bold);
    } else {
      fill(p, line, (n++ & 1) ? kRowB : kRowA);
      const QString label = q(row.label);
      double size = 13;
      while (size > 10 && text_w(label, size, QFont::Normal) > c0 - 18) size -= 1;
      cell(p, label, QRectF(X0, y, c0, h), P.text, size);
      for (int i = 0; i < 2; ++i) {
        const double x = X0 + c0 + i * cw;
        fill(p, QRectF(x, y, 1, h), border());
        const bool best = row.better == i;
        cell(p, q(row.value[i]), QRectF(x, y, cw, h), best ? kGold : P.text, 13, best ? QFont::Bold : QFont::Normal);
      }
    }
    y += h;
  }
  y += 26;

  // Kills: each table lists the opponent's stocks and how they ended.
  const double half = std::floor((W - 14) / 2);
  text(p, L10(QStringLiteral("Kills")), QRectF(X0, y, W, 32), 20, QFont::DemiBold, P.text);
  y += 40;
  double end_y = y;
  for (int i = 0; i < 2; ++i) {
    const double x = X0 + i * (half + 14);
    double ty = y;
    player_header(QRectF(x, ty, half, 38), r.players[size_t(i)]);
    ty += 38;
    const double col[5] = {0, std::floor(half * 13 / 100), std::floor(half * 26 / 100), std::floor(half * 56 / 100),
                           std::floor(half * 80 / 100)};
    const char* names[5] = {"Start", "End", "Kill Move", "Direction", "Percent"};
    auto at = [&](int c, double h) { return QRectF(x + col[c], ty, (c < 4 ? col[c + 1] : half) - col[c], h); };
    fill(p, QRectF(x, ty, half, 28), kSection);
    for (int c = 0; c < 5; ++c) cell(p, QString::fromLatin1(names[c]), at(c, 28), P.text, 12, QFont::DemiBold);
    ty += 28;
    const auto& stocks = r.players[size_t(1 - i)].stock_list;
    const QString dash(QChar(0x2013));
    for (size_t s = 0; s < stocks.size(); ++s) {
      const auto& st = stocks[s];
      fill(p, QRectF(x, ty, half, 32), (s & 1) ? kRowB : kRowA);
      cell(p, s == 0 ? dash : q(rs::clock(st.start_frame)), at(0, 32), P.text);
      cell(p, st.end_frame < 0 ? dash : q(rs::clock(st.end_frame)), at(1, 32), P.text);
      cell(p, st.end_frame < 0 ? dash : q(launcher::replay::move_name(st.kill_move)), at(2, 32), P.text);
      static const char16_t arrows[4] = {0x2193, 0x2190, 0x2192, 0x2191};
      if (st.end_frame >= 0 && st.direction >= 0 && st.direction < 4)
        cell(p, QString(QChar(arrows[st.direction])), at(3, 32), kOk, 15, QFont::Bold);
      else cell(p, dash, at(3, 32), P.text);
      cell(p, q(rs::pct_trunc(st.percent)), at(4, 32), P.text);
      ty += 32;
    }
    end_y = std::max(end_y, ty);
  }
  y = end_y + 26;

  // Openings & Conversions: each player's punishes, with the opponent's stocks after every kill.
  text(p, L10(QStringLiteral("Openings & Conversions")), QRectF(X0, y, W, 32), 20, QFont::DemiBold, P.text);
  y += 40;
  end_y = y;
  for (int i = 0; i < 2; ++i) {
    const double x = X0;
    double ty = end_y + (i ? 18 : 0);
    player_header(QRectF(x, ty, W, 38), r.players[size_t(i)]);
    ty += 38;
    const double col[6] = {0, std::floor(W * 11 / 100), std::floor(W * 22 / 100), std::floor(W * 36 / 100),
                           std::floor(W * 62 / 100), std::floor(W * 76 / 100)};
    const char* names[6] = {"Start", "End", "Damage", "Range", "Moves", "Opening"};
    auto at = [&](int c, double h) { return QRectF(x + col[c], ty, (c < 5 ? col[c + 1] : W) - col[c], h); };
    fill(p, QRectF(x, ty, W, 28), kSection);
    for (int c = 0; c < 6; ++c) cell(p, QString::fromLatin1(names[c]), at(c, 28), P.text, 12, QFont::DemiBold);
    ty += 28;
    const auto& opp = r.players[size_t(1 - i)];
    int lost = 0, row = 0;
    for (const auto& c : r.players[size_t(i)].conversions) {
      fill(p, QRectF(x, ty, W, 32), (row++ & 1) ? kRowB : kRowA);
      const float dmg = float(int(c.end_percent - c.start_percent));
      const QColor dc = dmg >= 70 ? QColor(0xF0, 0x6A, 0x55) : dmg >= 30 ? kGold : kOk;
      cell(p, q(rs::clock(c.start_frame)), at(0, 32), P.text);
      cell(p, c.end_frame < 0 ? QString(QChar(0x2013)) : q(rs::clock(c.end_frame)), at(1, 32), P.text);
      cell(p, q(rs::pct_trunc(dmg)), at(2, 32), dc, 12, dmg >= 30 ? QFont::Bold : QFont::Normal);
      cell(p, q("(" + rs::pct_trunc(c.start_percent) + " - " + rs::pct_trunc(c.end_percent) + ")"), at(3, 32), P.text2);
      cell(p, QString::number(c.moves), at(4, 32), P.text);
      const char* open = c.opening == launcher::replay::Opening::CounterHit ? "Counter Hit"
                       : c.opening == launcher::replay::Opening::Trade      ? "Trade"
                                                                            : "Neutral";
      cell(p, QString::fromLatin1(open), at(5, 32), P.text);
      ty += 32;
      if (c.killed) {
        ++lost;
        fill(p, QRectF(x, ty, W, 30), kSection);
        for (int s = 0; s < std::max(opp.start_stocks, lost); ++s) {
          const QRectF ic(x + 10 + s * 22, ty + 6, 18, 18);
          icon_at(p, opp.character, opp.costume, ic.x(), ic.y(), 18);
          if (s >= opp.start_stocks - lost) fill(p, ic, QColor(kSection.red(), kSection.green(), kSection.blue(), 170));
        }
        ty += 30;
      }
    }
    if (r.players[size_t(i)].conversions.empty()) {
      fill(p, QRectF(x, ty, W, 32), kRowA);
      cell(p, L10(QStringLiteral("No openings")), QRectF(x, ty, W, 32), P.text2);
      ty += 32;
    }
    end_y = std::max(end_y, ty);
  }
  return end_y + 24;
}

void StatsPanel::mouseMoveEvent(QMouseEvent* e) {
  const QPointF pos = e->position() + QPointF(0, verticalScrollBar()->value());
  int bin = -1;
  if (!plot_.isNull() && plot_.contains(pos) && !st_.trace.bins.empty())
    bin = std::clamp(int((pos.x() - plot_.x()) * st_.trace.bins.size() / plot_.width()), 0, int(st_.trace.bins.size()) - 1);
  if (bin != hover_bin_) {
    hover_bin_ = bin;
    viewport()->update();
  }
}
void StatsPanel::leaveEvent(QEvent*) {
  if (hover_bin_ < 0) return;
  hover_bin_ = -1;
  viewport()->update();
}
void StatsPanel::keyPressEvent(QKeyEvent* e) {
  switch (e->key()) {
    case Qt::Key_Escape:
    case Qt::Key_Backspace: if (on_back) on_back(); return;
    case Qt::Key_Left: if (on_prev) on_prev(); return;
    case Qt::Key_Right: if (on_next) on_next(); return;
    default: QAbstractScrollArea::keyPressEvent(e);
  }
}

// ------------------------------------------------------------------------------------------------ the page
ReplaysPage::ReplaysPage(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAccessibleName(L10(QStringLiteral("Replays")));
  search_ = new QLineEdit(this);
  search_->setFrame(false);
  search_->setMaxLength(200);
  search_->setPlaceholderText(L10(QStringLiteral("Search players, characters, stages, files")));
  search_->setFocusPolicy(Qt::ClickFocus);
  search_->setFont(font_px(13, QFont::Normal));
  QPalette sp = search_->palette();
  sp.setColor(QPalette::Base, field());
  sp.setColor(QPalette::Text, pal().text);
  sp.setColor(QPalette::PlaceholderText, pal().dim);
  search_->setPalette(sp);
  connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(false); });

  list_ = new ReplayList(this);
  list_->on_watch = [this](int row) { watch(row); };
  list_->on_stats = [this](int row) { open_stats(row); };
  list_->on_changed = [this](int) { update(); };
  list_->on_menu = [this](int row, QPoint g) { context_menu(row, g); };

  stats_ = new StatsPanel(this);
  stats_->hide();
  stats_->on_back = [this] { close_stats(); };
  stats_->on_prev = [this] { step(-1); };
  stats_->on_next = [this] { step(1); };
}

double ReplaysPage::right() const { return kLeft + width() - 20; }
double ReplaysPage::bottom() const { return std::max(560.0, double(height())); }

void ReplaysPage::place_children() {
  const double R = right(), B = bottom();
  search_->setGeometry(int(222 - kLeft), 96, 300, 18);
  list_->setGeometry(int(CX - kLeft), 128, int(R - CX), std::max(84, int(B - 90 - 128)));
  stats_->setGeometry(int(CX - kLeft), 112, int(R + 8 - CX), std::max(84, int(B - 38 - 112)));
}
void ReplaysPage::resizeEvent(QResizeEvent*) { place_children(); }

void ReplaysPage::shown() {
  if (core::replays::total() == 0 && !core::replays::scanning()) core::replays::refresh();
  rebuild();
}

const core::replays::Row* ReplaysPage::current() const {
  const int s = in_stats_ ? stats_row_ : list_->selected();
  return s >= 0 && s < int(list_->rows().size()) ? &list_->rows()[size_t(s)] : nullptr;
}

void ReplaysPage::rebuild(bool keep_selection) {
  const auto o = core::settings::options();
  const auto* cur = current();
  const int keep = keep_selection && cur ? int(cur->index) : -1;
  list_->set_rows(core::replays::snapshot(search_->text().toStdString(), o.replay_hide_short,
                                          core::replays::Sort(std::clamp(o.replay_sort, 0, 3))),
                  keep);
  if (!keep_selection) list_->verticalScrollBar()->setValue(0);
  if (status_is_count_) count_status();
  update();
}

void ReplaysPage::count_status() {
  const size_t all = core::replays::total(), shown = list_->rows().size();
  if (core::replays::scanning() && all == 0) status_ = L10(QStringLiteral("Loading replays..."));
  else if (all == 0) status_ = L10(QStringLiteral("Choose a Slippi replay to get started."));
  else if (shown == all) status_ = L10a(QStringLiteral("%1 replays")).arg(all);
  else status_ = L10a(QStringLiteral("%1 of %2 replays")).arg(shown).arg(all);
  status_is_count_ = true;
}

void ReplaysPage::refresh() {
  // A message from core (a replay that could not start, the queue, live watching) replaces the count until the list
  // changes again.
  const QString core_status = q(core::status::text());
  if (core_status != last_core_status_) {
    last_core_status_ = core_status;
    if (!core_status.isEmpty()) { status_ = core_status; status_is_count_ = false; }
  }
  const bool scanning = core::replays::scanning();
  const auto batch = core::replays::batch();
  const size_t total = core::replays::total();
  if ((was_scanning_ && !scanning) || total != last_total_) {
    last_total_ = total;
    if (!scanning) status_is_count_ = status_is_count_ || status_.startsWith(L10(QStringLiteral("Loading")));
    rebuild();
  } else if (scanning && status_is_count_) count_status();
  was_scanning_ = scanning;
  if (batch.running) {
    status_ = L10a(QStringLiteral("%1 replays: %2 of %3"))
                  .arg(batch.compress ? L10(QStringLiteral("Compressing")) : L10(QStringLiteral("Uncompressing")))
                  .arg(batch.done)
                  .arg(batch.total);
    status_is_count_ = false;
  }
  was_batch_ = batch.running;
  // Lunar Melee marks on the cards change as uploads go: repaint them while any run, and once after.
  static bool lunar_was_busy = false;
  const bool lunar_busy = core::lunar::busy();
  if (lunar_busy || lunar_was_busy) list_->viewport()->update();
  lunar_was_busy = lunar_busy;
  if (in_stats_) {
    const auto st = core::replays::stats();
    if (st.path == stats_path_ && (was_stats_loading_ != st.loading)) stats_->set_stats(st);
    was_stats_loading_ = st.loading;
  }
  update();
}

void ReplaysPage::open_stats(int row) {
  if (row < 0 || row >= int(list_->rows().size())) return;
  stats_row_ = row;
  stats_path_ = list_->rows()[size_t(row)].path;
  core::replays::load_stats(stats_path_);
  was_stats_loading_ = true;
  stats_->set_stats(core::replays::stats());
  in_stats_ = true;
  list_->hide();
  search_->hide();
  stats_->show();
  stats_->setFocus();
  update();
}
void ReplaysPage::close_stats() {
  in_stats_ = false;
  stats_->hide();
  list_->show();
  search_->show();
  if (stats_row_ >= 0) list_->select(stats_row_);
  list_->setFocus();
  update();
}
void ReplaysPage::step(int delta) {
  const int n = int(list_->rows().size());
  if (!in_stats_ || n == 0) return;
  const int to = std::clamp(stats_row_ + delta, 0, n - 1);
  if (to != stats_row_) open_stats(to);
}

void ReplaysPage::watch(int row) {
  if (row < 0 || row >= int(list_->rows().size())) return;
  if (core::replays::start(list_->rows()[size_t(row)].path) == core::replays::Start::Started) window()->showMinimized();
}

void ReplaysPage::folder_menu() {
  QMenu m(this);
  const QString dir = q(core::replays::replay_dir());
  const bool is_default = core::settings::options().replay_folder.empty();
  m.addAction(L10(QStringLiteral("Choose folder...")), this, [this, dir] {
    const QString picked = QFileDialog::getExistingDirectory(this, L10(QStringLiteral("Replay folder")), dir);
    if (picked.isEmpty()) return;
    core::settings::set_replay_folder(picked.toStdString());
    core::replays::refresh();
  });
  m.addAction(L10(QStringLiteral("Open ")) + dir, this, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
  QAction* def = m.addAction(L10(QStringLiteral("Use the Replays folder next to the launcher")), this, [] {
    core::settings::set_replay_folder(std::string());
    core::replays::refresh();
  });
  def->setCheckable(true);
  def->setChecked(is_default);
  def->setEnabled(!is_default);
  for (const Hit& h : hits_)
    if (h.act == R_FOLDER) { m.exec(mapToGlobal(QPoint(int(h.r.left() - kLeft), int(h.r.bottom())))); return; }
}

void ReplaysPage::sort_menu() {
  QMenu m(this);
  const int cur = std::clamp(core::settings::options().replay_sort, 0, 3);
  for (int i = 0; i < 4; ++i) {
    QAction* a = m.addAction(QString::fromLatin1(rs::kSorts[i]), this, [this, i] {
      auto o = core::settings::options();
      o.replay_sort = i;
      core::settings::set_options(o);
      rebuild(false);
    });
    a->setCheckable(true);
    a->setChecked(i == cur);
  }
  for (const Hit& h : hits_)
    if (h.act == R_SORT) { m.exec(mapToGlobal(QPoint(int(h.r.left() - kLeft), int(h.r.bottom())))); return; }
}

void ReplaysPage::context_menu(int row, QPoint global) {
  if (row < 0 || row >= int(list_->rows().size())) return;
  const auto r = list_->rows()[size_t(row)];
  const auto o = core::settings::options();
  const bool batch = core::replays::batch().running;
  QMenu m(this);
  m.addAction(L10(QStringLiteral("Show in folder")), this, [r] { core::replays::show_in_folder(r.path); });
  // The replay plays once into a video file (MP4) in the Videos folder; the status line shows how far it is.
  m.addAction(L10(QStringLiteral("Export video (MP4)")), this, [r] { core::replays::export_video(r.path); })
      ->setEnabled(!core::replays::exporting_video() && !core::game::playing());
  // The export plays in a hidden window, so it is stopped from here.
  if (core::replays::rendering_video())
    m.addAction(L10(QStringLiteral("Cancel video export")), this, [] { core::replays::cancel_video_export(); });
  m.addAction(L10(QStringLiteral("Delete (to the Trash)")), this, [r] {
    std::string why;
    if (!core::replays::remove(r.path, &why)) core::status::set(r.file_name + " could not be moved to the trash: " + why + ".");
  });
  // Lunar Melee: with auto-upload off, one replay at a time; greyed once Lunar has it.
  {
    const auto ls = core::lunar::state(r.path);
    const bool have = ls == core::lunar::State::Sent || ls == core::lunar::State::InLunar;
    // While Lunar has paused the uploads (403, 404, ...), a waiting replay can be sent by hand: that asks again now.
    const bool retry = ls == core::lunar::State::Queued && core::lunar::paused();
    const bool waiting = (ls == core::lunar::State::Queued && !retry) || ls == core::lunar::State::Uploading;
    if (have) m.addAction(L10(QStringLiteral("In Lunar Melee")) + QStringLiteral(" ") + QChar(0x2713))->setEnabled(false);
    else if (waiting) m.addAction(L10(QStringLiteral("Uploading to Lunar Melee...")))->setEnabled(false);
    else if (!core::lunar::auto_upload() || retry || ls == core::lunar::State::Rejected || ls == core::lunar::State::Failed)
      m.addAction(L10(QStringLiteral("Upload to Lunar Melee")), this, [this, r] {
        if (core::lunar::has_key() || ask_lunar_key(this)) core::lunar::upload(r.path);
      });
    if (ls == core::lunar::State::Rejected) {
      const std::string why = core::lunar::reason(r.path);
      if (!why.empty()) m.addAction(L10(QStringLiteral("Lunar refused it: {reason}")).replace(QStringLiteral("{reason}"), q(why)))->setEnabled(false);
    }
    m.addAction(L10(QStringLiteral("Lunar Melee upload key...")), this, [this] { ask_lunar_key(this); });
  }
  m.addSeparator();
  QAction* keep = m.addAction(L10(QStringLiteral("Keep replays compressed (.slpz)")), this, [] {
    auto o2 = core::settings::options();
    o2.compress_replays = !o2.compress_replays;
    core::settings::set_options(o2);
  });
  keep->setCheckable(true);
  keep->setChecked(o.compress_replays);
  m.addAction(L10(QStringLiteral("Compress all replays now (.slpz)")), this, [] { core::replays::start_batch(true); })->setEnabled(!batch);
  if (r.compressed)
    m.addAction(L10(QStringLiteral("Uncompress this replay (.slp)")), this, [r] { core::replays::uncompress(r.path); });
  m.addAction(L10(QStringLiteral("Uncompress all replays now (.slp)")), this, [] {
    auto o2 = core::settings::options();
    o2.compress_replays = false;
    core::settings::set_options(o2);
    core::replays::start_batch(false);
  })->setEnabled(!batch);
  if (batch) m.addAction(L10(QStringLiteral("Stop compressing")), this, [] { core::replays::cancel_batch(); });
  m.exec(global);
}

void ReplaysPage::act(int a) {
  auto o = core::settings::options();
  switch (a) {
    case R_FOLDER: folder_menu(); break;
    case R_SORT: sort_menu(); break;
    case R_HIDE_SHORT:
      o.replay_hide_short = !o.replay_hide_short;
      core::settings::set_options(o);
      rebuild(false);
      break;
    case R_SAVE:
      o.save_replays = !o.save_replays;
      core::settings::set_options(o);
      break;
    case R_LUNAR:
      core::lunar::set_auto_upload(!core::lunar::auto_upload());
      // Turned on without a key: ask for it now (Cancel keeps it on; the page says a key is needed).
      if (core::lunar::auto_upload() && !core::lunar::has_key()) ask_lunar_key(this);
      list_->viewport()->update();
      break;
    case R_AS_PLAYED:
      o.replay_as_played = !o.replay_as_played;
      core::settings::set_options(o);
      break;
    case R_BROWSE: {
      const QString picked = QFileDialog::getOpenFileName(this, L10(QStringLiteral("Open replay")), q(core::replays::replay_dir()),
                                                          L10(QStringLiteral("Slippi replays (*.slp *.slpz)")));
      if (picked.isEmpty()) break;
      core::replays::browse(picked.toStdString());
      status_ = L10(QStringLiteral("Loading replays..."));
      status_is_count_ = true;
      break;
    }
    case R_REFRESH:
      core::replays::refresh();
      status_ = L10(QStringLiteral("Loading replays..."));
      status_is_count_ = true;
      break;
    case R_LIVE: core::replays::live_toggle(); break;
    case R_WATCH:
      if (in_stats_) {
        if (stats_row_ >= 0 && core::replays::start(stats_path_) == core::replays::Start::Started) window()->showMinimized();
      } else watch(list_->selected());
      break;
    case R_CLEAR_QUEUE: core::replays::clear_queue(); list_->viewport()->update(); break;
    case R_WATCH_QUEUE:
      core::replays::play_queue();
      if (core::game::playing()) window()->showMinimized();
      break;
    case R_BACK: close_stats(); break;
    case R_PREV: step(-1); break;
    case R_NEXT: step(1); break;
  }
  update();
}

// The page's buttons (skin::button) and tick boxes (Windows' owner-drawn checkboxes).
void ReplaysPage::push(QPainter& p, const QRectF& r, const QString& label, bool enabled, int act) {
  skin::button(p, r, label, false, enabled && pressed_ == act && hot_ == act, !enabled);
  hits_.push_back({r, act, enabled});
}
void ReplaysPage::tick_box(QPainter& p, const QRectF& r, const QString& label, bool on, bool enabled, int act) {
  const auto& P = pal();
  const QRectF box(r.x() + 1, r.y() + 5, 16, 16);
  round_rect(p, box, 3, field(), border());
  if (on) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(enabled ? P.accent : P.dim, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(box.left() + 3, box.top() + 8);
    path.lineTo(box.left() + 7, box.bottom() - 4);
    path.lineTo(box.right() - 3, box.top() + 3);
    p.drawPath(path);
    p.restore();
  }
  text(p, label, QRectF(r.x() + 24, r.y(), r.width() - 24, r.height()), 12, QFont::Normal, enabled ? P.text2 : P.dim);
  hits_.push_back({r, act, enabled});
}

void ReplaysPage::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::TextAntialiasing);
  p.translate(-kLeft, 0);
  hits_.clear();
  const auto& P = pal();
  const auto o = core::settings::options();
  const double R = right(), B = bottom();
  const bool idle = !core::game::playing();
  const auto* cur = current();
  const bool live = core::replays::live_watching();

  if (!in_stats_) {
    melee_text::draw(p, L10(QStringLiteral("Replays")), CX - 4, 24.1, 46, Qt::white, 0, 12);
    const QString status = status_.isEmpty() ? L10(QStringLiteral("Relive your matches and see the details that matter.")) : status_;
    text(p, status, QRectF(214, 58, R - 214 - 6, 22), 13, QFont::Normal, live ? P.text : P.text2);
    push(p, QRectF(R - 152, 26, 150, 30), L10(QStringLiteral("Replay folder...")), true, R_FOLDER);
    round_rect(p, QRectF(CX, 90, 320, 30), 7, field(), border());
    push(p, QRectF(542, 90, 200, 30),
         L10(QStringLiteral("Sort: ")) + QString::fromLatin1(rs::kSorts[std::clamp(o.replay_sort, 0, 3)]) + QStringLiteral("  ") + QChar(0x25BE),
         true, R_SORT);
    tick_box(p, QRectF(754, 93, 206, 24), L10(QStringLiteral("Hide short games")), o.replay_hide_short, true, R_HIDE_SHORT);

    // The empty state, while nothing is listed.
    if (list_->rows().empty()) {
      list_->hide();
      const QRectF frame(CX, 128, R - CX, B - 90 - 128);
      round_rect(p, frame, 12, field(), border());
      const size_t total = core::replays::total();
      const bool loading = status_.startsWith(L10(QStringLiteral("Loading")));
      const QString head = total ? L10(QStringLiteral("No replays match"))
                         : loading ? L10(QStringLiteral("Loading replays..."))
                                   : L10(QStringLiteral("No replays yet"));
      const double mid = frame.center().y();
      text(p, head, QRectF(CX, mid - 53, frame.width(), 34), 20, QFont::DemiBold, P.text, Qt::AlignCenter);
      if (total)
        text(p, L10(QStringLiteral("Try another search, or untick Hide short games.")), QRectF(CX, mid - 15, frame.width(), 28), 13,
             QFont::Normal, P.text2, Qt::AlignCenter);
      else if (!loading)
        text(p, L10(QStringLiteral("Play a match or browse for a .slp file.")), QRectF(CX, mid - 15, frame.width(), 28), 13,
             QFont::Normal, P.text2, Qt::AlignCenter);
    } else if (list_->isHidden()) {
      list_->show();
    }

    push(p, QRectF(212, B - 78, 120, 34), L10(QStringLiteral("Browse...")), true, R_BROWSE);
    push(p, QRectF(340, B - 78, 100, 34), L10(QStringLiteral("Refresh")), true, R_REFRESH);
    tick_box(p, QRectF(456, B - 73, 200, 24), L10(QStringLiteral("Save replays")), o.save_replays, true, R_SAVE);
    {
      // Lunar Melee auto-upload: on the bottom row, right of "Show it as it was played" (drawn below, its label's width).
      const double x = 212 + 24 + text_w(L10(QStringLiteral("Show it as it was played (uses the .trace file)")), 12, QFont::Normal) + 28;
      const QString label = L10(QStringLiteral("Upload to Lunar Melee"));
      tick_box(p, QRectF(x, B - 32, 24 + text_w(label, 12, QFont::Normal) + 8, 24), label, core::lunar::auto_upload(), true, R_LUNAR);
    }
    push(p, QRectF(R - 296, B - 78, 136, 34), live ? L10(QStringLiteral("Stop watching live")) : L10(QStringLiteral("Watch live")), true, R_LIVE);
    push(p, QRectF(R - 152, B - 78, 150, 34), L10(QStringLiteral("Watch Replay")), idle && cur, R_WATCH);
    const auto queue = core::replays::queue();
    if (!queue.empty()) {
      push(p, QRectF(R - 262, B - 38, 102, 30), L10(QStringLiteral("Clear queue")), true, R_CLEAR_QUEUE);
      push(p, QRectF(R - 152, B - 38, 150, 30), L10a(QStringLiteral("Watch queue (%1)")).arg(queue.size()), idle, R_WATCH_QUEUE);
    }
  } else {
    // The stats view's header: Back, the players, the date line, Watch replay, previous and next.
    push(p, QRectF(212, 26, 36, 34), QString(QChar(0x2190)), true, R_BACK);
    push(p, QRectF(R - 160, 22, 158, 38), L10(QStringLiteral("Watch replay")), idle, R_WATCH);
    push(p, QRectF(R - 160, 68, 30, 26), QString(QChar(0x2039)), stats_row_ > 0, R_PREV);
    push(p, QRectF(R - 32, 68, 30, 26), QString(QChar(0x203A)), stats_row_ + 1 < int(list_->rows().size()), R_NEXT);
    const auto st = core::replays::stats();
    const auto& info = st.info;
    std::vector<core::replays::Side> sides = cur ? cur->sides : std::vector<core::replays::Side>{};
    const int count = int(sides.size());
    const bool four = count >= 3;
    text(p, QStringLiteral("%1 / %2").arg(stats_row_ + 1).arg(list_->rows().size()),
         four ? QRectF(R - 130, 80, 98, 22) : QRectF(R - 130, 68, 98, 26), 12, QFont::DemiBold, P.text, Qt::AlignCenter);
    fill(p, QRectF(212, 104, R + 12 - 212, 2), darker(P.accent, 0.8));
    const int cols = std::min(2, std::max(1, count));
    const double available = (R - 170) - 262 - 34 * (cols - 1) - 84 * cols;
    double x = 262;
    for (int i = 0; i < count; ++i) {
      const auto& s = sides[size_t(i)];
      const double cy = !four ? 42 : i < 2 ? 29 : 61;
      if (i == 2) x = 262;
      if (i & 1) {
        text(p, count == 2 ? QStringLiteral("vs") : QString(QChar(0xB7)), QRectF(x, cy - 12, 30, 24), 14, QFont::DemiBold,
             P.text2, Qt::AlignCenter);
        x += 34;
      }
      icon_at(p, s.character, s.costume, x, cy - 16, 32);
      x += 38;
      const QString name = q(!s.name.empty() ? s.name : !s.code.empty() ? s.code : launcher::replay::character_name(s.character));
      const double cap = std::max(38.0, available / cols);
      double size = 15;
      while (size > 12 && text_w(name, size, QFont::DemiBold) + 3 > cap) size -= 1;
      const double nw = std::min(text_w(name, size, QFont::DemiBold) + 3, cap);
      text(p, name, QRectF(x, cy - 18, nw, 20), size, QFont::DemiBold, P.text);
      const QRectF tag(x + nw + 6, cy - 15, 26, 14);
      round_rect(p, tag, 7, rgb(rs::port_color(s.port)), QColor());
      text(p, QStringLiteral("P%1").arg(s.port), tag, 10, QFont::Bold, P.text, Qt::AlignCenter);
      if (s.winner) crown(p, QRectF(tag.right() + 2, tag.top() - 2, 18, tag.height() + 2));
      if (!s.name.empty() && !s.code.empty())
        text(p, q(s.code), QRectF(x, cy + 2, nw + 40, 16), 11, QFont::Normal, P.text2);
      x += nw + 46;
    }
    if (cur) {
      QString detail = q(cur->date);
      if (!cur->duration.empty()) detail += QStringLiteral("      ") + QChar(0x23F1) + QLatin1Char(' ') + q(cur->duration);
      if (!cur->stage.empty()) detail += QStringLiteral("      ") + QChar(0x25B2) + QLatin1Char(' ') + q(cur->stage);
      if (!st.loading && st.path == cur->path && !info.played_on.empty()) detail += QStringLiteral("      ") + q(info.played_on);
      text(p, detail, four ? QRectF(214, 83, 600, 18) : QRectF(214, 70, 600, 24), 12, QFont::Normal, kDetail);
    }
  }
  // Both views: "Show it as it was played", only for a replay with a .trace beside it.
  const bool trace = cur && core::replays::has_trace(cur->path);
  tick_box(p, QRectF(212, B - 32, 470, 24), L10(QStringLiteral("Show it as it was played (uses the .trace file)")),
           o.replay_as_played, trace, R_AS_PLAYED);
}

const ReplaysPage::Hit* ReplaysPage::hit_at(const QPointF& window_pos) const {
  for (const Hit& h : hits_)
    if (h.enabled && h.r.contains(window_pos)) return &h;
  return nullptr;
}
void ReplaysPage::mouseMoveEvent(QMouseEvent* e) {
  const Hit* h = hit_at(e->position() + QPointF(kLeft, 0));
  const int a = h ? h->act : -1;
  if (a != hot_) {
    hot_ = a;
    setCursor(a >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
  }
}
void ReplaysPage::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const Hit* h = hit_at(e->position() + QPointF(kLeft, 0));
  pressed_ = h ? h->act : -1;
  update();
}
void ReplaysPage::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const Hit* h = hit_at(e->position() + QPointF(kLeft, 0));
  const int a = pressed_;
  pressed_ = -1;
  if (h && h->act == a) act(a);
  else update();
}
void ReplaysPage::leaveEvent(QEvent*) {
  hot_ = -1;
  update();
}

}  // namespace pages
