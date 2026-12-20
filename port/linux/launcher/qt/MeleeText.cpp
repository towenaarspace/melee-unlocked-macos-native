// SPDX-License-Identifier: GPL-2.0-or-later
#include "MeleeText.h"
#include "Theme.h"
#include "launcher_core.h"

#include <QFontMetricsF>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <list>
#include <memory>

namespace melee_text {
namespace {

std::shared_ptr<const core::look::MeleeArt> g_art;
const core::look::MeleeArt& art() {
  if (!g_art) g_art = core::look::melee_art();
  return *g_art;
}
// The font sheet tinted to one colour, premultiplied (white glyphs with alpha, as on the disc).
const QImage& sheet(const QColor& c) {
  static QHash<QRgb, QImage> cache;
  static const void* cached_for = nullptr;
  if (cached_for != g_art.get()) { cache.clear(); cached_for = g_art.get(); }
  auto it = cache.find(c.rgb());
  if (it != cache.end()) return *it;
  const auto& im = art().font_sheet;
  QImage out(im.w, im.h, QImage::Format_ARGB32_Premultiplied);
  auto* px = reinterpret_cast<uint32_t*>(out.bits());
  for (size_t i = 0; i < im.bgra.size(); ++i) {
    const uint32_t a = im.bgra[i] >> 24;
    px[i] = a << 24 | (uint32_t)(c.red() * a / 255) << 16 | (uint32_t)(c.green() * a / 255) << 8 | (uint32_t)(c.blue() * a / 255);
  }
  return *cache.insert(c.rgb(), out);
}
bool drawable(const QString& s) {
  const auto& a = art();
  if (!a.font_ok || s.isEmpty()) return false;
  for (QChar ch : s) {
    const ushort u = ch.unicode();
    if (u == ' ') continue;
    if (u >= 127 || u < 32 || a.glyph[u].index < 0) return false;
  }
  return true;
}
double advance(ushort c, double cell) {
  const double s = cell / 32.0;
  if (c == ' ') return 9 * s;
  const auto& g = art().glyph[c];
  return (32 - g.left - g.right + 1) * s;
}
double line_width(const QString& s, double cell) {
  double w = 0;
  for (QChar ch : s) w += advance(ch.unicode(), cell);
  return w;
}
double cell_of(double n) { return std::max(6.0, n * 0.78); }
QFont fallback_font(double n) { return theme::font_px(n * 0.62, QFont::DemiBold); }
double fallback_width(const QString& s, double n) { return QFontMetricsF(fallback_font(n)).horizontalAdvance(s); }

}  // namespace

void refresh() { g_art.reset(); }

double width(const QString& s0, double n) {
#ifdef __APPLE__
  return literal_width(theme::L10(s0), n);
}
double literal_width(const QString& s, double n) {
#else
  const QString s = theme::L10(s0);
#endif
  if (drawable(s)) return std::ceil(line_width(s, cell_of(n)));
  return fallback_width(s, n);
}

void draw(QPainter& p, const QString& s0, double x, double y, double n, const QColor& c, double maxw, double skew,
          Qt::Alignment align) {
#ifdef __APPLE__
  draw_literal(p, theme::L10(s0), x, y, n, c, maxw, skew, align);
}
void draw_literal(QPainter& p, const QString& s, double x, double y, double n, const QColor& c, double maxw,
                  double skew, Qt::Alignment align) {
  const auto width = literal_width;
#else
  const QString s = theme::L10(s0);
#endif
  // Too long for its room: smaller (down to 60%, centred where it was) before it is ever cut short.
  if (maxw > 0 && width(s, n) > maxw) {
    double k = n;
    const double floor_n = n * 0.6;
    while (k - 0.5 >= floor_n && width(s, k) > maxw) k -= 0.5;
    y += (n - k) * 0.78 / 2;
    n = k;
  }
  const double cell = cell_of(n);
  const double room = maxw > 0 ? maxw : width(s, n) + 2;
  if (!drawable(s)) {
    const QFont f = fallback_font(n);
    const QFontMetricsF fm(f);
    p.save();
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(x, y, room, cell), int(align | Qt::AlignVCenter) | Qt::TextSingleLine,
               fm.elidedText(s, Qt::ElideRight, room));
    p.restore();
    return;
  }
  QString shown = s;
  if (line_width(shown, cell) > room) {   // cut with "..." to fit
    while (!shown.isEmpty() && line_width(shown + QStringLiteral("..."), cell) > room) shown.chop(1);
    shown += QStringLiteral("...");
  }
  const double w = line_width(shown, cell);
  double gx = x;
  if (align & Qt::AlignHCenter) gx = x + (room - w) / 2;
  else if (align & Qt::AlignRight) gx = x + room - w;
  const QImage& sh = sheet(c);
  const auto& a = art();
  p.save();
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  if (skew != 0) {
    // A slanted title: each row slides right by its height over the baseline.
    const double lean = std::tan(skew * 3.14159265358979 / 180.0);
    p.translate(0, y + cell);
    p.setTransform(QTransform(1, 0, -lean, 1, 0, 0), true);
    p.translate(0, -(y + cell));
  }
  for (QChar ch : shown) {
    const ushort u = ch.unicode();
    if (u != ' ') {
      const auto& g = a.glyph[u];
      const QRectF src((g.index % 32) * 32 + g.left, (g.index / 32) * 32, 32 - g.left - g.right, 32);
      p.drawImage(QRectF(gx, y, src.width() * cell / 32.0, cell), sh, src);
    }
    gx += advance(u, cell);
  }
  p.restore();
}

namespace {
struct Frame {
  int w, h; QRgb top, bottom, rim; bool disc_art; QImage image;
};
std::list<Frame> g_frames;
const void* g_frames_for = nullptr;
}  // namespace

void frame(QPainter& p, const QRectF& r, const QColor& top, const QColor& bottom, const QColor& rim) {
  // Rendered at device pixels, as Windows does, so the rim stays sharp at any scale.
  const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
  const QTransform t = p.worldTransform();
  const double sx = std::hypot(t.m11(), t.m12()) * dpr;
  const int w = int(std::lround(r.width() * sx)), h = int(std::lround(r.height() * sx));
  if (w < 8 || h < 8) return;
  const auto& a = art();
  if (g_frames_for != g_art.get()) { g_frames.clear(); g_frames_for = g_art.get(); }
  const auto& ri = a.button_rim; const auto& fi = a.button_fill;
  const bool disc_art = ri.w && fi.w;
  Frame* fr = nullptr;
  for (auto it = g_frames.begin(); it != g_frames.end(); ++it)
    if (it->w == w && it->h == h && it->top == top.rgb() && it->bottom == bottom.rgb() && it->rim == rim.rgb() && it->disc_art == disc_art) {
      g_frames.splice(g_frames.begin(), g_frames, it);
      fr = &g_frames.front();
      break;
    }
  if (!fr) {
    Frame f{w, h, top.rgb(), bottom.rgb(), rim.rgb(), disc_art, QImage(w, h, QImage::Format_ARGB32_Premultiplied)};
    // A 9-slice of the 48x32 rules box: its 10 px border kept at about 9 px, the middle stretched.
    const int src_b = 10;
    const int dst_b = std::min({int(std::lround(9 * sx)), w / 2 - 1, h / 2 - 1});
    auto map = [&](int d, int dst_len, int src_len) {
      if (d < dst_b) return double(d) * src_b / dst_b;
      if (d >= dst_len - dst_b) return src_len - double(dst_len - d) * src_b / dst_b;
      return src_b + double(d - dst_b) * (src_len - 2 * src_b) / std::max(1, dst_len - 2 * dst_b);
    };
    // Bilinear alpha (css_mask: the art's alpha only, as frame_button asks for).
    auto sample = [](const core::look::Image& im, double x, double y) {
      x -= 0.5; y -= 0.5;
      const int x0 = std::clamp(int(std::floor(x)), 0, im.w - 1), y0 = std::clamp(int(std::floor(y)), 0, im.h - 1);
      const int x1 = std::min(x0 + 1, im.w - 1), y1 = std::min(y0 + 1, im.h - 1);
      const double fx = std::clamp(x - std::floor(x), 0.0, 1.0), fy = std::clamp(y - std::floor(y), 0.0, 1.0);
      auto one = [&](int px, int py) { return (im.bgra[size_t(py) * im.w + px] >> 24) / 255.0; };
      return (one(x0, y0) * (1 - fx) + one(x1, y0) * fx) * (1 - fy) + (one(x0, y1) * (1 - fx) + one(x1, y1) * fx) * fy;
    };
    auto* px = reinterpret_cast<uint32_t*>(f.image.bits());
    for (int y = 0; y < h; ++y) {
      const double tt = h > 1 ? double(y) / (h - 1) : 0;
      const double fr_ = top.red() + (bottom.red() - top.red()) * tt, fg = top.green() + (bottom.green() - top.green()) * tt,
                   fb = top.blue() + (bottom.blue() - top.blue()) * tt;
      for (int x = 0; x < w; ++x) {
        double fa, ra;
        if (disc_art) {
          const double mx = map(x, w, ri.w) + 0.5, my = map(y, h, ri.h) + 0.5;
          fa = sample(fi, mx, my);
          ra = sample(ri, mx, my);
        } else {
          const double dx = std::min(x, w - 1 - x) + 0.5, dy = std::min(y, h - 1 - y) + 0.5;
          const double unit = dst_b / 9.0;
          const double outer = std::clamp(dx + dy - 3.5 * unit, 0.0, 1.0);
          const double inner = std::clamp(std::min({dx - 1.8 * unit, dy - 3.2 * unit, dx + dy - 7.2 * unit}), 0.0, 1.0);
          fa = inner;
          ra = outer * (1 - inner);
        }
        const double al = ra + fa * (1 - ra);
        const double R = rim.red() * ra + fr_ * fa * (1 - ra), G = rim.green() * ra + fg * fa * (1 - ra),
                     B = rim.blue() * ra + fb * fa * (1 - ra);
        px[size_t(y) * w + x] = uint32_t(std::lround(al * 255)) << 24 | uint32_t(std::lround(R)) << 16 |
                                uint32_t(std::lround(G)) << 8 | uint32_t(std::lround(B));
      }
    }
    f.image.setDevicePixelRatio(sx);
    g_frames.push_front(std::move(f));
    fr = &g_frames.front();
    while (g_frames.size() > 64) g_frames.pop_back();
  }
  p.drawImage(r.topLeft(), fr->image);
}

}  // namespace melee_text
