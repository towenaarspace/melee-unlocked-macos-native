// The lobby beta's YouGame page images (yg_panel.h). Layout measured from the owner's pick NF4 (mockup display pixels
// times 1.613, the panel's 305 display pixels to its 492 texels): Friends (three faces with where they are), Rooms with
// the L / R tabs and up to three room cards (compact rows past three), Chat with the newest lines and a join card.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "yg_panel.h"
#include "yg_carousel.h"
#include "room_attributes.h"
#include "room_theme.h"
#include "menu_label_art.h"
#include "../host/cosmetic_mods.h"
#include "../host/host.h"
#include "../host/stock_icon_cache.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>

namespace yg_panel {
namespace {
struct RGBA { float r, g, b, a; };
RGBA rgb(int hex, float a = 1.0f) { return {((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a}; }
// NF4, measured on the owner's mockup pixel by pixel (12-04): panel #362960 to #221b3d with a #776ad4 edge; room cards
// flat #3a2c66 with a 2 px #8f80ff border; the join card #4e3c8c with the same border and a #5a4ea4 line inside its top;
// pills #8a7bff; dividers #6154b1; gold headers; green counts and rooms, orange matches.
// These are the purple look (skin 1). The default look (skin 0, owner 12-04: "this one looks better") is NF1 / NF3,
// Melee's own: a dark plate (14, 12, 24 at 228) with a white edge, gold headers, the warm highlight (255, 196, 80),
// room cards (34, 26, 16) edged (150, 110, 50), the join card (70, 46, 10) with an orange Join (255, 144, 0), from
// the mockups' generator (friends-mockups/nb4final.py STY[1]). use_skin() sets the set a picture is drawn with.
RGBA kTop = rgb(0x362960), kBottom = rgb(0x221B3D), kEdge = rgb(0x776AD4), kPill = rgb(0x8A7BFF), kGold = rgb(0xFFC83C),
     kWhite = rgb(0xFFFFFF), kSoft = rgb(0xD2CBF0), kDim = rgb(0x9A94B8), kRow = rgb(0x3A2C66), kRowEdge = rgb(0x8F80FF),
     kRowInner = rgb(0x4C3D89), kCard = rgb(0x4E3C8C), kCardLine = rgb(0x5A4EA4), kDivider = rgb(0x6154B1), kPillText = rgb(0x9D8FFF),
     kMenus = rgb(0xD8D4E8), kHot = rgb(0x4E3C8C),
     kGreen = rgb(0x7FE08C), kAmber = rgb(0xFFA94D), kPink = rgb(0xFF7C9C), kBlue = rgb(0x7CB8FF), kRoomName = rgb(0x7FE08C),
     kPillOn = rgb(0xFFFFFF), kCardEdge = rgb(0x8F80FF), kJoin = rgb(0x8A7BFF), kJoinText = rgb(0xFFFFFF), kHotText = rgb(0xFFFFFF),
     kHotInfo = rgb(0xFFFFFF);
void use_skin(int skin, int theme) {
  if (skin == 1 || theme != room_theme::kReference) {
    const auto accent = [=](int color) { return rgb(room_theme::tint(color, theme)); };
    kTop = accent(0x362960); kBottom = accent(0x221B3D); kEdge = accent(0x776AD4); kPill = accent(0x8A7BFF); kGold = rgb(0xFFC83C);
    kSoft = accent(0xD2CBF0); kDim = accent(0x9A94B8); kRow = accent(0x3A2C66); kRowEdge = accent(0x8F80FF); kRowInner = accent(0x4C3D89);
    kCard = accent(0x4E3C8C); kCardLine = accent(0x5A4EA4); kDivider = accent(0x6154B1); kPillText = accent(0x9D8FFF); kMenus = rgb(0xD8D4E8);
    kHot = accent(0x4E3C8C); kGreen = rgb(0x7FE08C); kAmber = rgb(0xFFA94D); kPink = rgb(0xFF7C9C);
    kPillOn = rgb(0xFFFFFF); kCardEdge = accent(0x8F80FF); kJoin = accent(0x8A7BFF); kJoinText = rgb(0xFFFFFF); kHotText = rgb(0xFFFFFF);
    kHotInfo = rgb(0xFFFFFF);
    return;
  }
  kTop = kBottom = rgb(0x0E0C18, 228 / 255.0f); kEdge = rgb(0xECECF0); kPill = rgb(0xFFC450); kGold = rgb(0xF6CE5C);
  kSoft = rgb(0xC8BEFF); kDim = rgb(0xAAAAB9); kRow = rgb(0x221A10); kRowEdge = rgb(0x966E32); kRowInner = rgb(0x221A10);
  kCard = rgb(0x462E0A); kCardLine = rgb(0x462E0A); kDivider = rgb(0x5A566E); kPillText = rgb(0xFFC450); kMenus = rgb(0xC8C8D2);
  kHot = rgb(0x221A10); kGreen = rgb(0x96E696); kAmber = rgb(0xFFBE5A); kPink = rgb(0xFF6E6E);
  kPillOn = rgb(0x140C06); kCardEdge = rgb(0xFFC450); kJoin = rgb(0xFF9000); kJoinText = rgb(0x140C06); kHotText = rgb(0x140C06);
  kHotInfo = rgb(0x3C1E00);
}

struct Canvas {
  int w, h; std::vector<RGBA> px;
  Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_, RGBA{0, 0, 0, 0}) {}
  void blend(int x, int y, RGBA c, float cover) {
    if (x < 0 || y < 0 || x >= w || y >= h || cover <= 0) return;
    const float a = std::min(1.0f, c.a * cover);
    RGBA& d = px[(size_t)y * w + x];
    const float out = a + d.a * (1 - a);
    if (out <= 0) return;
    d.r = (c.r * a + d.r * d.a * (1 - a)) / out; d.g = (c.g * a + d.g * d.a * (1 - a)) / out; d.b = (c.b * a + d.b * d.a * (1 - a)) / out;
    d.a = out;
  }
};
// Coverage of a rounded box at a pixel (1 inside, a soft edge of one pixel).
float rbox(float x, float y, float bx, float by, float bw, float bh, float r) {
  const float cx = std::clamp(x, bx + r, bx + bw - r), cy = std::clamp(y, by + r, by + bh - r);
  const float d = std::hypot(x - cx, y - cy) - r;
  return std::clamp(0.5f - d, 0.0f, 1.0f);
}
void fill_box(Canvas& c, float bx, float by, float bw, float bh, float r, RGBA top, RGBA bottom) {
  for (int y = std::max(0, (int)by); y < std::min(c.h, (int)std::ceil(by + bh)); ++y) {
    const float t = bh > 1 ? std::clamp((y + 0.5f - by) / bh, 0.0f, 1.0f) : 0.0f;
    const RGBA col{top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t, top.b + (bottom.b - top.b) * t, top.a + (bottom.a - top.a) * t};
    for (int x = std::max(0, (int)bx); x < std::min(c.w, (int)std::ceil(bx + bw)); ++x) c.blend(x, y, col, rbox(x + 0.5f, y + 0.5f, bx, by, bw, bh, r));
  }
}
void fill_box(Canvas& c, float bx, float by, float bw, float bh, float r, RGBA col) { fill_box(c, bx, by, bw, bh, r, col, col); }
void line_box(Canvas& c, float bx, float by, float bw, float bh, float r, float t, RGBA col) {
  for (int y = std::max(0, (int)by - 1); y < std::min(c.h, (int)std::ceil(by + bh) + 1); ++y)
    for (int x = std::max(0, (int)bx - 1); x < std::min(c.w, (int)std::ceil(bx + bw) + 1); ++x) {
      const float outer = rbox(x + 0.5f, y + 0.5f, bx, by, bw, bh, r), inner = rbox(x + 0.5f, y + 0.5f, bx + t, by + t, bw - 2 * t, bh - 2 * t, std::max(0.0f, r - t));
      c.blend(x, y, col, outer - inner);
    }
}
void hline(Canvas& c, float x, float y, float w, RGBA col) { for (int i = (int)x; i < (int)(x + w); ++i) c.blend(i, (int)y, col, 1.0f); }
void disc(Canvas& c, float cx, float cy, float d, RGBA col) { fill_box(c, cx - d / 2, cy - d / 2, d, d, d / 2, col); }

// ---- text in the game's font: `cell` pixels a 32-texel cell, from its top-left, a soft dark shadow under it
std::string ascii(const std::string& s) { std::string o; for (unsigned char ch : s) o += ch >= 32 && ch < 127 ? (char)ch : ' '; return o; }
float text_w(const std::string& s0, float cell) { float w = 0; for (char ch : ascii(s0)) w += menu_label_art::advance_of(ch); return w * cell / 32.0f; }
std::string fit(const std::string& s0, float cell, float maxw) {
  std::string s = ascii(s0);
  if (maxw <= 0 || text_w(s, cell) <= maxw) return s;
  while (!s.empty() && text_w(s + "..", cell) > maxw) s.pop_back();
  return s + "..";
}
std::string friend_activity(const Friend& f, float cell, float width) {
  if (!f.watch_room.empty()) return "A Watch";
  if (f.where.empty()) return "Menus";
  if (text_w(f.where, cell) <= width) return f.where;
  // Keep the queue name legible in the narrow card without shrinking the type.
  if (f.where == "Searching Ranked") return fit("Ranked queue", cell, width);
  if (f.where == "Searching Unranked") return fit("Unranked queue", cell, width);
  if (f.where == "Searching Doubles") return fit("Doubles queue", cell, width);
  if (f.where == "Searching Ranked Doubles") return fit("Ranked Doubles", cell, width);
  return fit(f.where, cell, width);
}
float text(Canvas& c, const std::string& s0, float x, float y, float cell, RGBA col, float maxw = 0, bool right = false) {
  const std::string s = fit(s0, cell, maxw);
  const float k = cell / 32.0f, w = text_w(s, cell);
  if (right) x -= w;
  for (int pass = 0; pass < 2; ++pass) {   // the shadow, then the letters
    const float ox = pass == 0 ? std::max(1.0f, cell / 22.0f) : 0, oy = ox;
    const RGBA ink = pass == 0 ? RGBA{0.05f, 0.03f, 0.12f, 0.55f * col.a} : col;
    float pen = x;
    for (char ch : s) {
      if (ch != ' ') {
        const float gx0 = pen - menu_label_art::left_of(ch) * k + ox, gy0 = y + oy;
        for (int py = std::max(0, (int)gy0); py < std::min(c.h, (int)(gy0 + cell) + 1); ++py)
          for (int qx = std::max(0, (int)gx0); qx < std::min(c.w, (int)(gx0 + cell) + 1); ++qx) {
            float a = 0;
            for (int sy = 0; sy < 2; ++sy) for (int sx = 0; sx < 2; ++sx)
              a += menu_label_art::coverage(ch, (qx + 0.25f + 0.5f * sx - gx0) / k, (py + 0.25f + 0.5f * sy - gy0) / k);
            c.blend(qx, py, ink, std::min(1.0f, a / 4.0f * 1.15f));
          }
      }
      pen += menu_label_art::advance_of(ch) * k;
    }
  }
  return w;
}

// ---- stock icons from the disc (24 x 24), scaled into a square
std::mutex g_icon_mutex;
const std::vector<uint8_t>& icon_of(int main) {
  static const std::vector<uint8_t> empty;
  static std::map<int, std::vector<uint8_t>> icons;
  static std::array<host::stock_icon_cache::Retry, 26> retries;
  if (main < 0 || main >= (int)retries.size()) return empty;
  std::lock_guard<std::mutex> lock(g_icon_mutex);
  auto it = icons.find(main);
  if (it != icons.end()) return it->second;
  if (!retries[main].try_now()) return empty;
  std::vector<uint8_t> rgba; int w = 0, h = 0;
  if (!host::cosmetics::standard_stock_icon(main, 0, &rgba, &w, &h) || w != 24 || h != 24 || rgba.size() != 24u * 24u * 4u) return empty;
  return icons.emplace(main, std::move(rgba)).first->second;
}
void stock(Canvas& c, int main, float x, float y, float side, const std::string& name) {
  const auto& p = icon_of(main);
  if (p.empty()) {   // no icon: the name's first letter on a disc, as the launcher draws it
    disc(c, x + side / 2, y + side / 2, side, kPill);
    const std::string l = name.empty() ? std::string("?") : std::string(1, (char)std::toupper((unsigned char)name[0]));
    const float cell = side * 0.72f;
    text(c, l, x + (side - text_w(l, cell)) / 2, y + side * 0.16f, cell, kWhite);
    return;
  }
  for (int py = std::max(0, (int)y); py < std::min(c.h, (int)(y + side)); ++py)
    for (int qx = std::max(0, (int)x); qx < std::min(c.w, (int)(x + side)); ++qx) {
      const float u = (qx + 0.5f - x) / side * 24 - 0.5f, v = (py + 0.5f - y) / side * 24 - 0.5f;
      const int u0 = std::clamp((int)std::floor(u), 0, 23), v0 = std::clamp((int)std::floor(v), 0, 23), u1 = std::min(23, u0 + 1), v1 = std::min(23, v0 + 1);
      const float fu = std::clamp(u - u0, 0.0f, 1.0f), fv = std::clamp(v - v0, 0.0f, 1.0f);
      float ch[4];
      for (int k = 0; k < 4; ++k) {
        auto at = [&](int a, int b) { return p[((size_t)b * 24 + a) * 4 + k] / 255.0f; };
        ch[k] = at(u0, v0) * (1 - fu) * (1 - fv) + at(u1, v0) * fu * (1 - fv) + at(u0, v1) * (1 - fu) * fv + at(u1, v1) * fu * fv;
      }
      c.blend(qx, py, RGBA{ch[0], ch[1], ch[2], 1.0f}, ch[3]);
    }
}

// ---- the character select's own icons (the head with its name strip, 64 x 56), from the player's disc
// MnSlChr.usd holds them as CI8 images with RGB5A3 palettes; the first 25 of that size, in file order, are the grid's
// icons (Mario .. Dr. Mario; Sheik shares Zelda's). A disc that differs (fewer than 25) keeps the stock icons.
std::mutex g_css_mutex;
bool g_css_tried = false;
std::vector<std::vector<uint8_t>> g_css;   // 25 RGBA images, 64 x 56, rows from the top
uint32_t be32v(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint16_t be16v(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
void css_load() {
  g_css_tried = true;
  uint32_t off = 0, size = 0;
  if (!host::disc_find_file("MnSlChr.usd", &off, &size) || size < 0x40 || size > 16u << 20) return;
  std::vector<uint8_t> file(size);
  if (!host::disc_read(off, file.data(), size)) return;
  const uint8_t* body = file.data() + 0x20;
  const uint32_t dsz = std::min<uint32_t>(be32v(file.data() + 4), size - 0x20);
  std::vector<std::pair<uint32_t, uint32_t>> descs;   // (image desc offset, pixels offset)
  for (uint32_t o = 0; o + 12 <= dsz; o += 4) {
    const uint32_t px = be32v(body + o);
    if (px % 32 == 0 && px > 0 && px + 64 * 56 <= dsz && be16v(body + o + 4) == 64 && be16v(body + o + 6) == 56 && be32v(body + o + 8) == 9)
      descs.push_back({o, px});
  }
  if (descs.size() < 25) return;
  std::map<uint32_t, uint32_t> tlut;   // image desc -> its palette desc (a texture object holds both, side by side)
  std::map<uint32_t, bool> want;
  for (const auto& d : descs) want[d.first] = true;
  for (uint32_t t = 0; t + 8 <= dsz; t += 4) {
    const uint32_t v = be32v(body + t);
    if (want.count(v) && !tlut.count(v)) { const uint32_t q = be32v(body + t + 4); if (q > 0 && q + 14 <= dsz) tlut[v] = q; }
  }
  auto c5 = [](uint32_t v, int bits) { return (uint8_t)(v * 255 / ((1u << bits) - 1)); };
  std::vector<std::vector<uint8_t>> out;
  for (const auto& d : descs) {
    if (out.size() == 25) break;
    const auto it = tlut.find(d.first);
    if (it == tlut.end()) continue;
    const uint32_t pal = be32v(body + it->second), fmt = be32v(body + it->second + 4);
    const uint16_t count = be16v(body + it->second + 12);
    if (fmt != 2 || count == 0 || pal + 2u * count > dsz) continue;   // RGB5A3
    std::vector<uint8_t> rgba(64 * 56 * 4, 0);
    size_t at = d.second;
    for (int ty = 0; ty < 56; ty += 4)
      for (int tx = 0; tx < 64; tx += 8)
        for (int y = 0; y < 4; ++y)
          for (int x = 0; x < 8; ++x) {
            const uint8_t idx = body[at++];
            if (idx >= count) continue;
            const uint16_t v = be16v(body + pal + 2 * idx);
            uint8_t* o = &rgba[((size_t)(ty + y) * 64 + tx + x) * 4];
            if (v & 0x8000) { o[0] = c5((v >> 10) & 31, 5); o[1] = c5((v >> 5) & 31, 5); o[2] = c5(v & 31, 5); o[3] = 255; }
            else { o[0] = (uint8_t)(((v >> 8) & 15) * 17); o[1] = (uint8_t)(((v >> 4) & 15) * 17); o[2] = (uint8_t)((v & 15) * 17); o[3] = c5((v >> 12) & 7, 3); }
          }
    out.push_back(std::move(rgba));
  }
  if (out.size() == 25) g_css = std::move(out);
}
// The grid's order (Mario, Luigi, Bowser, Peach, Yoshi, DK, Falcon, Fox, Ness, ICs, Kirby, Samus, Zelda, Link, Pikachu,
// Jigglypuff, Mewtwo, G&W, Marth, Roy, Pichu, Young Link, Falco, Ganondorf, Dr. Mario) for each character number.
const int kCssOf[26] = {6, 5, 7, 17, 10, 2, 13, 1, 0, 18, 16, 8, 3, 14, 9, 15, 11, 4, 12, 12, 22, 21, 24, 19, 20, 23};
// The select icon of `main` in a box (64:56) at x, y, w wide; false when this disc has none (draw the stock icon then).
bool css_icon(Canvas& c, int main, float x, float y, float w) {
  const std::vector<uint8_t>* p = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_css_mutex);
    if (!g_css_tried) css_load();
    if (main >= 0 && main < 26 && !g_css.empty()) p = &g_css[kCssOf[main]];
  }
  if (!p) return false;
  const float h = w * 56.0f / 64.0f;
  for (int py = std::max(0, (int)y); py < std::min(c.h, (int)std::ceil(y + h)); ++py)
    for (int qx = std::max(0, (int)x); qx < std::min(c.w, (int)std::ceil(x + w)); ++qx) {
      const float u = (qx + 0.5f - x) / w * 64 - 0.5f, v = (py + 0.5f - y) / h * 56 - 0.5f;
      const int u0 = std::clamp((int)std::floor(u), 0, 63), v0 = std::clamp((int)std::floor(v), 0, 55), u1 = std::min(63, u0 + 1), v1 = std::min(55, v0 + 1);
      const float fu = std::clamp(u - u0, 0.0f, 1.0f), fv = std::clamp(v - v0, 0.0f, 1.0f);
      float ch[4];
      for (int k = 0; k < 4; ++k) {
        auto at = [&](int a, int b) { return (*p)[((size_t)b * 64 + a) * 4 + k] / 255.0f; };
        ch[k] = at(u0, v0) * (1 - fu) * (1 - fv) + at(u1, v0) * fu * (1 - fv) + at(u0, v1) * (1 - fu) * fv + at(u1, v1) * fu * fv;
      }
      c.blend(qx, py, RGBA{ch[0], ch[1], ch[2], 1.0f}, ch[3]);
    }
  return true;
}
// A face: the select icon when the disc has the grid, else the stock icon (square, centred in the box).
void face(Canvas& c, int main, float x, float y, float w, const std::string& name) {
  if (css_icon(c, main, x, y, w)) return;
  const float h = w * 56.0f / 64.0f, s = std::min(w, h);
  stock(c, main, x + (w - s) / 2, y + (h - s) / 2, s, name);
}
// A friend's face in a w x h box: the select icon with its name plate (Settings, on by default), else the head alone
// at 78% of the box's short side, as the owner's C2 mockup draws it (carousel1204.py card()).
void friend_face(Canvas& c, int main, float x, float y, float w, float h, const std::string& name, bool plates) {
  if (plates) { face(c, main, x, y + (h - w * 56.0f / 64.0f) / 2, w, name); return; }
  const float s = std::min(w, h) * 0.78f;
  stock(c, main, x + (w - s) / 2, y + (h - s) / 2, s, name);
}


Image to_gx(const Canvas& c) {
  Image out; out.w = c.w; out.h = c.h; out.gx.assign((size_t)c.w * c.h * 4, 0);
  const int tiles_x = c.w / 4;
  for (int y = 0; y < c.h; ++y)
    for (int x = 0; x < c.w; ++x) {
      const RGBA& p = c.px[(size_t)y * c.w + x];
      auto b = [](float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
      uint8_t* t = &out.gx[((size_t)(y / 4) * tiles_x + x / 4) * 64];
      const int at = (y % 4) * 4 + x % 4;
      t[at * 2] = b(p.a); t[at * 2 + 1] = b(p.r); t[32 + at * 2] = b(p.g); t[32 + at * 2 + 1] = b(p.b);
    }
  return out;
}
RGBA channel_colour(int channel) { return channel == 2 ? kGreen : channel == 1 ? kBlue : channel == 3 ? kAmber : kSoft; }
}  // namespace

std::vector<int> tab_rooms(const Model& m) {
  std::vector<int> out;
  for (int i = 0; i < (int)m.rooms.size(); ++i) if (m.tab == 0 || m.rooms[i].by_friend) out.push_back(i);
  return out;
}


int join_card_room(const Model& m) {
  if (!m.show_cards || m.layout != 0) return -1;
  auto joinable = [](const Room& r) {
    return r.supported && !r.in_game && r.players < r.size && (!r.code.empty() || !r.host.empty());
  };
  if (m.area == 2 && m.focus >= 0) {
    const auto rooms = tab_rooms(m);
    if (m.focus < (int)rooms.size() && joinable(m.rooms[rooms[m.focus]])) return rooms[m.focus];
  }
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = (int)m.rooms.size() - 1; i >= 0; --i) {
      const auto& r = m.rooms[i];
      if ((pass || r.by_friend) && joinable(r)) return i;
    }
  }
  return -1;
}

namespace {
// A rule word's colour, as the launcher's rooms and the owner's OM5R / OJ mockups colour them: the mode purple, seats and
// formats cyan, 20XX orange, items green, tap jump blue, stocks pink.
RGBA rule_colour(const std::string& w0) {
  std::string w; for (char ch : w0) w += (char)std::tolower((unsigned char)ch);
  auto has = [&](const char* t) { return w.find(t) != std::string::npos; };
  if (has("20xx")) return rgb(0xFFB35C);
  if (has("item")) return rgb(0x8FE39C);
  if (has("tap")) return rgb(0x8FB4FF);
  if (has("stock")) return rgb(0xFF9EC4);
  if (has("seat") || has("bo3") || has("bo5") || has("best of") || has("triples") || has("winner") || has("turns")) return rgb(0x7FE0E8);
  if (w == "1v1") return rgb(0xA09AFF);
  return rgb(0xC9A8FF);
}
constexpr float kRuleFont = 21, kRuleLeading = 23, kNfRoomTop = 204, kNfChatMinimum = 388, kNfFooter = 652;
constexpr float kOjRoomTop = 118, kOjFooter = 559;
constexpr float kNfRuleFont = 20, kNfRuleLeading = 20, kNfRuleRight = 469;
constexpr float kNfRowShort = 48, kNfRowWrapped = 68;
constexpr float kNfRoomMinimum = kNfRoomTop + kNfRowWrapped * 3 + 10;
using RuleRows = std::vector<std::vector<std::string>>;

RuleRows rule_rows(const std::string& input, float width, float font = kRuleFont, float next_width = 0) {
  RuleRows rows;
  float used = 0;
  const float gap = text_w(" / ", font);
  for (size_t start = 0; start < input.size();) {
    const size_t end = input.find(" . ", start);
    const auto token = input.substr(start, end - start);
    if (!token.empty()) {
      const float w = text_w(token, font);
      if (rows.empty() || (used && used + gap + w > (rows.size() > 1 && next_width > 0 ? next_width : width))) {
        rows.emplace_back();
        used = 0;
      }
      used += (used ? gap : 0) + w;
      rows.back().push_back(token);
    }
    if (end == std::string::npos) break;
    start = end + 3;
  }
  return rows;
}

void draw_room_rules(Canvas& c, const std::string& line, float x, float y, float right,
                     float font = kRuleFont, float leading = kRuleLeading, size_t max_rows = 0, float next_x = -1) {
  auto rows = rule_rows(line, right - x, font, next_x < 0 ? 0 : right - next_x);
  if (max_rows && rows.size() > max_rows) {
    size_t hidden = 0;
    for (size_t i = max_rows; i < rows.size(); ++i) hidden += rows[i].size();
    rows.resize(max_rows);
    auto& last = rows.back();
    auto suffix = [&] { return "+" + std::to_string(hidden); };
    auto would_use = [&] {
      float w = text_w(suffix(), font);
      const float sep = text_w(" / ", font);
      for (const auto& word : last) w += text_w(word, font) + sep;
      return w;
    };
    while (!last.empty() && would_use() > right - (next_x < 0 || max_rows == 1 ? x : next_x)) { last.pop_back(); ++hidden; }
    last.push_back(suffix());
  }
  for (const auto& row : rows) {
    float px = x;
    for (const auto& word : row) {
      if (px > x) px += text(c, " / ", px, y, font, kDim);
      if (right - px >= 15) px += text(c, word, px, y, font, rule_colour(word), right - px);
    }
    y += leading;
    if (next_x >= 0) x = next_x;
  }
}

int room_icons(const Room& room) { return std::clamp((int)room.members.size(), 1, 2); }
float room_title_x(const Room& room) { return 28 + 34.f * room_icons(room); }
void room_stock(Canvas& c, int main, float x, float y, float size) {
  if (!icon_of(main).empty()) stock(c, main, x, y, size, "");
  else disc(c, x + size / 2, y + size / 2, size * .45f, kSoft);
}

}  // namespace

RoomPanelLayout room_panel_layout(const Model& m) {
  RoomPanelLayout result;
  const auto list = tab_rooms(m);
  const bool oj = m.layout == 1;
  const int count = (int)list.size();
  const float top = oj ? kOjRoomTop : kNfRoomTop;
  result.join_room = join_card_room(m);
  if (result.join_room >= 0)
    result.card_height = 61 + kRuleLeading * (int)rule_rows(m.rooms[result.join_room].card_line, 428).size();
  const float limit = oj ? 366 : kNfRoomMinimum;
  const int capacity = oj ? 4 : 3;
  auto measure = [&](int first) {
    result.rows.clear();
    result.bottom = top;
    for (int i = first; i < count && (int)result.rows.size() < capacity; ++i) {
      const int room = list[i];
      const auto& r = m.rooms[room];
      const int lines = oj ? (int)rule_rows(r.line, 428).size()
                          : (int)rule_rows(r.line, kNfRuleRight - room_title_x(r), kNfRuleFont).size();
      const bool wide = oj || lines > 1;
      const float height = oj ? std::max(59.f, 38.f + kRuleLeading * lines)
                              : (wide || m.seats_look ? kNfRowWrapped : kNfRowShort);
      if (result.bottom + height > limit && !result.rows.empty()) break;
      result.rows.push_back({room, i, result.bottom, height, wide});
      result.bottom += height + 5;
    }
  };
  int first = 0;
  measure(first);
  while (!result.rows.empty() && m.focus > result.rows.back().focus && first + 1 < count) measure(++first);
  result.remaining = count - (int)result.rows.size();
  result.chat_top = std::max(oj ? 367.f : kNfChatMinimum, result.bottom + 7);
  if (result.join_room >= 0) {
    const float latest_y = kNfFooter - result.card_height - 6;
    result.card_y = std::min(result.chat_top + (m.show_chat && !m.chat.empty() ? 69.f : 39.f), latest_y);
    result.join_button_y = result.card_y + result.card_height - 29;
  }
  return result;
}

namespace {
// Owner 12-11 ("stupid .. in lobby, I hate that, no .. ever"): a chat line is never cut. The tag and the name are
// whole and the words wrap onto the rows under them (a word wider than a row splits between letters).
constexpr float kChatCell = 22, kChatIndent = 16;
int chat_main(const Model& m, const std::string& name) {
  for (const auto& f : m.friends) if (f.name == name) return f.main;
  for (const auto& p : m.players) if (p.name == name) return p.main;
  return -1;
}
struct ChatRows { float text_x = 0; std::vector<std::string> rows; };
ChatRows chat_rows(const Model& m, const ChatLine& line, float left, float right) {
  ChatRows out;
  float x = left + text_w("[" + line.tag + "] ", kChatCell);
  if (!line.name.empty()) x += (chat_main(m, line.name) >= 0 ? 25 : 0) + text_w(line.name + ": ", kChatCell);
  out.text_x = x;
  std::string row;
  float width = right - x;
  if (width < kChatCell * 2) { out.rows.push_back(""); width = right - left - kChatIndent; }
  auto flush = [&]() { out.rows.push_back(row); row.clear(); width = right - left - kChatIndent; };
  size_t at = 0;
  const std::string& t = line.text;
  while (at < t.size()) {
    size_t end = t.find(' ', at); if (end == std::string::npos) end = t.size();
    const std::string word = t.substr(at, end - at);
    const std::string joined = row.empty() ? word : row + " " + word;
    if (text_w(joined, kChatCell) <= width) row = joined;
    else if (!row.empty() && text_w(word, kChatCell) <= right - left - kChatIndent) { flush(); row = word; }
    else {   // a word wider than a row: as many letters as fit, then the next row (never cut short)
      std::string rest = row.empty() ? word : " " + word;
      while (!rest.empty()) {
        size_t n = 1;
        while (n < rest.size() && text_w(row + rest.substr(0, n + 1), kChatCell) <= width) ++n;
        while (n < rest.size() && (rest[n] & 0xC0) == 0x80) ++n;   // whole UTF-8 characters
        row += rest.substr(0, n); rest.erase(0, n);
        if (!rest.empty()) flush();
      }
    }
    at = end + 1;
  }
  if (!row.empty() || out.rows.empty()) out.rows.push_back(row);
  return out;
}
int lobby_chat_rows(const Model& m, const ChatLine& line, float left, float right) {
  return (int)chat_rows(m, line, left, right).rows.size();
}
int lobby_chat_line(Canvas& c, const Model& m, const ChatLine& line, float left, float right, float y, float step) {
  float x = left;
  x += text(c, "[" + line.tag + "] ", x, y, kChatCell, line.channel == 0 ? kSoft : channel_colour(line.channel));
  if (!line.name.empty()) {
    const int main = chat_main(m, line.name);
    if (main >= 0) { face(c, main, x, y + 2, 21, line.name); x += 25; }
    x += text(c, line.name + ": ", x, y, kChatCell, kAmber);
  }
  const ChatRows r = chat_rows(m, line, left, right);
  for (size_t i = 0; i < r.rows.size(); ++i)
    text(c, r.rows[i], i == 0 ? r.text_x : left + kChatIndent, y + step * (float)i, kChatCell, kWhite);
  return (int)r.rows.size();
}
// The first line to show so the newest lines' rows fill `budget` rows.
int chat_first_line(const Model& m, int total, int budget, float left, float right) {
  int first = total, used = 0;
  while (first > 0) {
    const int rows = lobby_chat_rows(m, m.chat[first - 1], left, right);
    if (used + rows > budget) break;
    used += rows; --first;
  }
  return first;
}
// OJ1F / OJ2F (owner 12-04, "YouGame style: one screen, lobby list + chat"), from its generator's numbers
// (friends-mockups/onemenu1204.py oj1fit: a 400 x 484 panel; here 1.23 times that): the Join bar on top, the lobbies
// (four, each with its rules in colour), the chat under them.
Image panel_oj(const Model& m) {
  use_skin(0, m.theme_rgb);
  const float k = 492.0f / 400.0f, f = 1.15f;   // places, and the font's cell for the mockup's sizes
  Canvas c(492, 596);
  fill_box(c, 0, 0, 492, 596, 12 * k, rgb(0x0E0C18, 240 / 255.0f));
  line_box(c, 0, 0, 492, 596, 12 * k, 3 * k * 0.8f, rgb(0xECECF0));
  const RGBA warm = rgb(0xFFC450), gold = rgb(0xF8D81C);
  {   // the Join bar
    const bool on = m.area == 5;
    const float x0 = 6 * k, y0 = 6 * k, w = 492 - 12 * k, h = 40 * k;
    fill_box(c, x0, y0, w, h, 8 * k, on ? rgb(0x3C280C) : rgb(0x1E1814));
    line_box(c, x0, y0, w, h, 8 * k, 2 * k, warm);
    text(c, "Join", x0 + 12 * k, y0 + 8 * k, 22 * f, warm);
    const float tx = x0 + 72 * k;
    if (!m.join_text.empty() || on) {
      const std::string shown = fit(m.join_text, 18 * f, w - 72 * k - 30 * k);
      const float tw = text(c, shown, tx, y0 + 10 * k, 18 * f, kWhite);
      if (on) fill_box(c, tx + tw + 3 * k, y0 + 30 * k, 14 * k, 2 * k, 0, kWhite);   // the caret
    } else text(c, "name, code or invite link", tx, y0 + 11 * k, 16 * f, rgb(0xB4AA96), w - 72 * k - 12 * k);
  }
  const float L = 14 * k, R = 492 - 14 * k;
  float y = 50 * k;
  text(c, "Lobbies", L, y + 10 * k, 24 * f, gold);
  {
    const std::string n = m.known ? std::to_string(m.rooms.size()) + " open" : std::string("...");
    text(c, n, R, y + 16 * k, 14 * f, rgb(0xBEBEC8), 0, true);
  }
  y += 46 * k;
  const auto layout = room_panel_layout(m);
  if (layout.rows.empty()) text(c, m.known ? "No lobbies open right now." : "Connecting to YouGame...", L + 4, y + 14 * k, 21, kDim);
  for (const auto& row : layout.rows) {
    const Room& r = m.rooms[row.room];
    const bool hot = m.area == 2 && row.focus == m.focus;
    fill_box(c, 10, row.y, 472, row.height, 7, rgb(0x1A1622));
    line_box(c, 10, row.y, 472, row.height, 7, 2.4f, hot ? warm : rgb(0x46425A));
    const std::string count = std::to_string(r.players) + "/" + std::to_string(r.size);
    text(c, r.name, 22, row.y + 6, 24, kWhite, 365);
    text(c, count, 464, row.y + 7, 23, r.players >= r.size || r.in_game ? kAmber : kGreen, 0, true);
    draw_room_rules(c, r.line, 22, row.y + 31, 450);
  }
  const float chat_top = layout.chat_top;
  hline(c, 8 * k, chat_top, 492 - 16 * k, rgb(0x787887));
  text(c, "Chat", 12 * k, chat_top + 12 * k, 20 * f, gold);
  float ly = chat_top + 42;
  const int max_lines = std::max(0, (int)((kOjFooter - ly) / 27));
  const int from = !m.show_chat ? (int)m.chat.size() : chat_first_line(m, (int)m.chat.size(), max_lines, L, R);
  for (int i = from; i < (int)m.chat.size(); ++i) ly += 27.0f * (float)lobby_chat_line(c, m, m.chat[i], L, R, ly, 27);
  if (m.show_chat && m.chat.empty() && max_lines > 0) text(c, "Y to chat", L, ly, 21, kDim);
  hline(c, 10 * k, 596 - 30 * k, 492 - 20 * k, rgb(0x787887));
  text(c, "Y / Enter: chat", 12 * k, 596 - 26 * k, 14 * f, rgb(0xAAAAB9));
  return to_gx(c);
}
}  // namespace

Image panel(const Model& m) {
  if (!menu_label_art::font_ready()) return {};
  if (m.layout == 1) return panel_oj(m);
  use_skin(m.skin, m.theme_rgb);
  Canvas c(492, 700);
  // NF4's panel is 450 x 637 pixels; this picture 492 x 700: every place measured there, scaled here.
  auto X = [](float v) { return v * 492.0f / 450.0f; };
  auto Y = [](float v) { return v * 700.0f / 637.0f; };
  fill_box(c, 0, 0, 492, 700, 10, kTop, kBottom);
  // NF4 measured on screen: ~3 px edges at the mockup's size; this picture shows at 290 px (x0.59), so its edges are
  // drawn ~4 px here to read the same, with the darker inner line under each card's border.
  line_box(c, 0, 0, 492, 700, 10, 4.2f, kEdge);
  const float L = X(15), R = X(434);
  // ---- Friends: three faces in frames the colour of where they are, the name, then where
  text(c, "Friends", L, Y(13), 24.5f, kGold);
  text(c, std::to_string(m.friends.size()) + " online", R, Y(17), 17, m.skin == 1 ? kWhite : kGreen, 0, true);
  if (!m.known) text(c, "Connecting to YouGame...", L + 4, Y(62), 19, kDim);
  else if (m.friends.empty()) text(c, "No friends online right now.", L + 4, Y(62), 19, kDim);
  // owner 12-04: one or two friends sit in the middle, not on the left
  const int shown_f = std::min<int>(3, (int)m.friends.size());
  const float cols[3] = {shown_f == 1 ? X(225) : shown_f == 2 ? X(155) : X(85), shown_f == 2 ? X(295) : X(225), X(364)};
  for (int i = 0; i < (int)m.friends.size() && i < 3 && !carousel_on(m); ++i) {
    const Friend& f = m.friends[i];
    const bool menus = f.where == "Menus" || f.where.empty();
    const RGBA where_col = f.in_match ? kAmber : menus ? kMenus : kGreen;
    const float w = X(60), h = Y(52), x = cols[i] - w / 2, y = Y(44);
    fill_box(c, x - 2, y - 2, w + 4, h + 4, 5, rgb(0x1A1433));
    friend_face(c, f.main, x, y, w, h, f.name, m.plates);
    const bool picked = m.area == 1 && i == carousel_front(m);   // the cursor on this face: the menu's gold
    // the cursor: a white inner edge inside a thick gold frame and a gold name, so it never reads as "In a match" (amber)
    if (picked) { line_box(c, x - 6, y - 6, w + 12, h + 12, 8, 4.5f, kGold); line_box(c, x - 2, y - 2, w + 4, h + 4, 5, 1.5f, kWhite); }
    else line_box(c, x - 3, y - 3, w + 6, h + 6, 6, 2.5f, where_col);
    const std::string n = fit(f.name, 17.5f, X(130)), wh = friend_activity(f, 14.5f, X(135));
    // owner 12-05: the name 4 px under the cursor's thick gold frame (at Y(99) it touched the frame's bottom)
    text(c, n, cols[i] - text_w(n, 17.5f) / 2, Y(105.5f), 17.5f, picked ? kGold : kWhite);
    text(c, wh, cols[i] - text_w(wh, 14.5f) / 2, Y(124.5f), 14.5f, where_col);
  }
  hline(c, L, Y(145), R - L, kDivider);   // owner 12-05: 4 px under the carousel's "where" line (Y(141) touched it)
  // ---- Rooms: L [All] [Friends'] R, then the tab's rooms as cards
  text(c, "Rooms", L, Y(154), 24.5f, kGold);
  const std::vector<int> list = tab_rooms(m);
  int open = 0; for (int i : list) open += !m.rooms[i].in_game && m.rooms[i].players < m.rooms[i].size;
  const std::string open_text = std::to_string(open) + " open";
  {   // owner 12-04: L [All] [Friends'] R as one group, centred between "Rooms" and "N open", equal gaps, the letters
      // centred in their pills and on the pills' middle line
    const char* tabs[2] = {"All", "Friends"};   // owner 12-04: no apostrophe
    const float pad = X(11), gap = X(8), ph = Y(29), py = Y(151), mid = py + ph / 2;   // owner 12-05: 4 px over and under the letters (Y(27): 3)
    const float tw[2] = {text_w(tabs[0], 17) + 2 * pad, text_w(tabs[1], 17) + 2 * pad};
    const float lw = text_w("L", 16), rw = text_w("R", 16);
    const float group = lw + gap + tw[0] + gap + tw[1] + gap + rw;
    const float left = L + text_w("Rooms", 24.5f) + X(10), right = R - text_w(open_text, 17) - X(10);
    float x = (left + right) / 2 - group / 2;
    const float letter_y = mid - 16 * 0.78f / 2 - 1, pill_letter_y = mid - 17 * 0.78f / 2 - 1;
    text(c, "L", x, letter_y, 16, kDim); x += lw + gap;
    for (int t = 0; t < 2; ++t) {
      if (m.tab == t) fill_box(c, x, py, tw[t], ph, ph / 2, kPill);
      else line_box(c, x, py, tw[t], ph, ph / 2, 3.4f, kPill);
      text(c, tabs[t], x + pad, pill_letter_y, 17, m.tab == t ? kPillOn : kPillText);
      x += tw[t] + gap;
    }
    text(c, "R", x, letter_y, 16, kDim);
    text(c, open_text, R, pill_letter_y, 17, kGreen, 0, true);
  }
  const auto layout = room_panel_layout(m);
  if (layout.rows.empty()) {
    text(c, m.tab == 1 ? "No rooms from friends right now." : m.known ? "No rooms open right now." : "Connecting to YouGame...",
         L + 6, kNfRoomTop + 15, 21, kDim, R-L-12);
    if (m.known) {   // owner 12-08: with none open, make one (the launcher's Create room, in your own room)
      const bool on = m.area == 2 && m.focus == -2;
      const float pw = text_w("Create a room", 21) + 34, px = L + 6, py = kNfRoomTop + 48;
      if (on) fill_box(c, px, py, pw, 32, 16, kGold);
      else line_box(c, px, py, pw, 32, 16, 2.2f, kGold);
      text(c, "Create a room", px + 17, py + 4, 21, on ? rgb(0x1A1433) : kGold);
    }
  }
  for (const auto& row : layout.rows) {
    const Room& r = m.rooms[row.room];
    const bool hot = row.focus == m.focus;
    const float y = row.y, rh = row.height;
    const auto count = std::to_string(r.players) + "/" + std::to_string(r.size);
    fill_box(c, L, y, R-L, rh, 8, hot ? kHot : kRow);
    line_box(c, L, y, R-L, rh, 8, 2.6f, hot ? kGold : kRowEdge);
    if (m.seats_look && !row.wide_rules) {
      const float name_w = text(c, r.name, L + 12, y + 6, 23, kWhite, 192);
      const float rules_x = L + std::min(name_w + 27, 235.f);
      if (text_w(r.line, 20) <= R - 11 - rules_x)
        draw_room_rules(c, r.line, rules_x, y + 8, R - 11, 20);
      else text(c, r.line, rules_x, y + 8, 20, kSoft, R-11-rules_x);
      float sx = L+12;
      const int known = std::min((int)r.members.size(), std::min(2, r.players));
      for (int n = 0; n < known; ++n, sx += 28) room_stock(c, r.members[n], sx, y + 30, 24);
      for (int n = known; n < std::min(r.size, 6); ++n, sx += 23)
        if (n < r.players) disc(c, sx+8, y+42, 13, r.in_game ? kAmber : kGreen);
        else line_box(c, sx+1, y+35.5f, 13, 13, 6.5f, 1.8f, kSoft);
      if (hot && r.supported && !r.in_game && r.players < r.size) text(c, "A Join", R-10, y+32, 20, kGold, 0, true);
      continue;
    }
    float ix = L + 10;
    for (int n = 0; n < room_icons(r); ++n, ix += 34.f)
      room_stock(c, r.members.empty() ? -1 : r.members[n], ix, y + 7, 30);
    const float tx = room_title_x(r);
    text(c, r.name, tx, y + 4, 23, kWhite, R - 76 - tx);
    text(c, count, R - 12, y + 5, 23, r.in_game ? kAmber : kGreen, 0, true);
    draw_room_rules(c, r.line, tx, y + 25, kNfRuleRight, kNfRuleFont, kNfRuleLeading, 2, L + 11);
  }

  const float chat_top = layout.chat_top;
  hline(c, L, chat_top, R-L, kDivider);
  text(c, "Chat", L, chat_top + 8, 27, kGold);
  if (layout.remaining > 0) text(c, "+" + std::to_string(layout.remaining) + " rooms", R, chat_top + 12, 20, kDim, 0, true);
  constexpr float chat_step = 28;
  float ly = chat_top + 39;
  const bool has_card = layout.join_room >= 0;
  const int pre = std::max(0, (int)(((has_card ? layout.card_y : kNfFooter - 4) - ly) / chat_step));
  const int post = has_card ? std::max(0, (int)((kNfFooter - 12 - layout.card_y - layout.card_height) / chat_step)) : 0;
  const int total = m.show_chat ? (int)m.chat.size() : 0;
  int line = chat_first_line(m, total, pre + post, L, R);
  for (int used = 0; line < total; ++line) {   // rows before the card, then the rest after it
    const int rows = lobby_chat_rows(m, m.chat[line], L, R);
    if (used + rows > pre) break;
    lobby_chat_line(c, m, m.chat[line], L, R, ly, chat_step); ly += chat_step * (float)rows; used += rows;
  }
  if (has_card) {
    const Room& r = m.rooms[layout.join_room];
    const float cy = layout.card_y, ch = layout.card_height, by = layout.join_button_y;
    const bool themed = m.skin == 1 || m.theme_rgb != room_theme::kReference;
    const auto tone = [&](int hex) { return rgb(room_theme::tint(hex, m.theme_rgb)); };
    fill_box(c, L + 1, cy + 3, R-L, ch, 8, rgb(0x08061D, .45f));
    fill_box(c, L, cy, R-L, ch, 8, themed ? tone(0x493888) : kCard, themed ? tone(0x282044) : kRow);
    line_box(c, L, cy, R-L, ch, 8, 2.0f, themed ? tone(0x8272E2) : kCardEdge);
    float x = L + 13;
    if (r.host.empty()) x += text(c, "Public room open  ", x, cy + 7, 23, kAmber);   // YouGame names no host
    else {
      x += text(c, r.host, x, cy + 7, 23, kAmber, 132);
      x += text(c, " is hosting ", x, cy + 7, 23, kWhite);
    }
    if (R - 13 - x > 20) text(c, r.name, x, cy + 7, 23, kWhite, R - 13 - x);
    draw_room_rules(c, r.card_line, L + 13, cy + 35, L + 441);
    // Codex's room cards: each seat as a face. A taken seat shows its player's shared main (a blank face when it is
    // not known), an open seat an outline, laid right to left from the Join button.
    {
      const int seats = std::clamp(r.size, 0, 6);
      const float face = 20, step = 22, x0 = 395 - 10 - step * seats;
      for (int i = 0; i < seats; ++i) {
        const float fx = x0 + step * i;
        if (i < r.players) room_stock(c, i < (int)r.members.size() ? r.members[i] : -1, fx, by + 1.5f, face);
        else line_box(c, fx + 3, by + 4.5f, face - 6, face - 6, 5, 1.5f, kSoft);
      }
    }
    fill_box(c, 395, by, 72, 23, 6, themed ? tone(0x473275) : kCard, themed ? tone(0x30224E) : kRow);
    line_box(c, 395, by, 72, 23, 6, 1.7f, themed ? tone(0x9C62F9) : kCardEdge);
    const float jw = text_w("A Join", 21);
    text(c, "A Join", 395 + (72-jw)/2, by + 2, 21, themed ? tone(0xE1D2FF) : kGold);
    ly = cy + ch + 7;
    for (; line < total; ++line) ly += chat_step * (float)lobby_chat_line(c, m, m.chat[line], L, R, ly, chat_step);
  }
  if (m.show_chat && !total && !has_card) text(c, "Y to chat", L, ly, 21, kDim);
  hline(c, L, kNfFooter, R-L, kDivider);
  const int front = m.area == 1 && carousel_on(m) ? carousel_front(m) : -1;
  const char* hint = m.focus >= 0 ? "A: join. B: back to the menu." :
                     front >= 0 ? (!m.friends[front].watch_room.empty() ? "L/R: turn   A: watch   B: back" : "L/R: turn   A: join   B: back") :
                     m.main_menu && m.area == 0 ? (m.show_chat ? (join_card_room(m) >= 0 ? "X then A: join the room   Y: chat" : "X: Lobbies   Y: chat") : "X: Lobbies") :
                     m.show_chat ? "Y: chat" : "Chat unavailable";
  if (m.typing_on) {   // the line being typed, in the panel itself (owner 12-11): Enter sends, Esc closes
    const std::string line = "You: " + m.typing + "_";
    const float w = text_w(line, 22);
    text(c, line, w > R - L ? R - w : L, kNfFooter + 12, 22, kWhite, R-L);
  } else {
    text(c, hint, L, kNfFooter + 12, 22, kSoft, R-L);
  }
  return to_gx(c);
}


bool carousel_on(const Model& m) { return yg_carousel::active((int)m.friends.size(), m.layout); }
int tab_at(const Model& m, float x) {
  // panel()'s Rooms row: the same measures (NF4 450 x 637 scaled to 492 x 700)
  auto X = [](float v) { return v * 492.0f / 450.0f; };
  const float L = X(15), R = X(434);
  const char* tabs[2] = {"All", "Friends"};
  const std::vector<int> list = tab_rooms(m);
  int open = 0; for (int i : list) open += !m.rooms[i].in_game && m.rooms[i].players < m.rooms[i].size;
  const std::string open_text = std::to_string(open) + " open";
  const float pad = X(11), gap = X(8);
  const float tw[2] = {text_w(tabs[0], 17) + 2 * pad, text_w(tabs[1], 17) + 2 * pad};
  const float lw = text_w("L", 16), rw = text_w("R", 16);
  const float group = lw + gap + tw[0] + gap + tw[1] + gap + rw;
  const float left = L + text_w("Rooms", 24.5f) + X(10), right = R - text_w(open_text, 17) - X(10);
  float at = (left + right) / 2 - group / 2 + lw + gap;
  for (int t = 0; t < 2; ++t) {
    if (x >= at - gap / 2 && x < at + tw[t] + gap / 2) return t;
    at += tw[t] + gap;
  }
  return -1;
}
int carousel_front(const Model& m) {
  return yg_carousel::front((int)m.friends.size(), m.spin);
}

namespace {
// A 3x3 projective map from the unit square's corners to four points (and its inverse by solving), for the cards.
struct Homography { double h[9]; };
bool solve8(double a[8][9]) {
  for (int c = 0; c < 8; ++c) {
    int p = c;
    for (int r = c + 1; r < 8; ++r) if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
    if (std::fabs(a[p][c]) < 1e-12) return false;
    for (int k = 0; k < 9; ++k) std::swap(a[c][k], a[p][k]);
    for (int r = 0; r < 8; ++r) {
      if (r == c) continue;
      const double f = a[r][c] / a[c][c];
      for (int k = c; k < 9; ++k) a[r][k] -= f * a[c][k];
    }
  }
  return true;
}
// Maps output (x, y) to source (u, v) with u, v in 0..1: from the projected corners (top-left, top-right, bottom-right, bottom-left).
bool inverse_map(const float px[4][2], Homography* out) {
  const double src[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  double a[8][9];
  for (int i = 0; i < 4; ++i) {
    const double x = px[i][0], y = px[i][1], u = src[i][0], v = src[i][1];
    double r1[9] = {x, y, 1, 0, 0, 0, -u * x, -u * y, u}, r2[9] = {0, 0, 0, x, y, 1, -v * x, -v * y, v};
    for (int k = 0; k < 9; ++k) { a[2 * i][k] = r1[k]; a[2 * i + 1][k] = r2[k]; }
  }
  if (!solve8(a)) return false;
  for (int k = 0; k < 8; ++k) out->h[k] = a[k][8] / a[k][k];
  out->h[8] = 1;
  return true;
}
}  // namespace

Image carousel(const Model& m) {
  if (!menu_label_art::font_ready() || !carousel_on(m)) return {};
  use_skin(m.skin, m.theme_rgb);
  const int n = (int)m.friends.size();
  Canvas c((int)yg_carousel::kWidth, (int)yg_carousel::kHeight);
  // C2, the Ring: cards on a circle of radius 192 facing out, 33 degrees apart, a camera 460 away; the far ones dim and
  // turn away; a soft reflection under each. Endless: every friend is at its nearest place to the front.
  // Measured on the owner's C2 (carousel1204.py at the panel's 492 / 450 scale): the ring's centre 37 under the
  // picture's top, radius 192, camera 460; a card 66 square (60 there), the name 23 and where 16.4 tall (21 and 15).
  const float cx = yg_carousel::kCx, cy = yg_carousel::kCy;
  const int CW = m.plates ? 70 : 66, CH = m.plates ? 64 : 66;   // a card: the select icon (64:56) in its frame, or C2's square
  struct Face { yg_carousel::Card projection; int i; };
  std::vector<Face> cards;
  for (int i = 0; i < n; ++i) {
    const auto card = yg_carousel::project(i, n, m.spin, m.plates);
    if (card.alpha > 0) cards.push_back({card, i});
  }
  std::sort(cards.begin(), cards.end(), [](const Face& a, const Face& b) { return std::fabs(a.projection.off) > std::fabs(b.projection.off); });
  const int front = carousel_front(m);
  for (const Face& k : cards) {
    const Friend& fr = m.friends[k.i];
    const bool menus = fr.where == "Menus" || fr.where.empty();
    const RGBA frame = fr.in_match ? kAmber : menus ? kMenus : kGreen;
    // the card face, flat: frame and icon
    Canvas card(CW, CH);
    const bool picked = m.area == 1 && k.i == front;
    if (m.plates) {
      fill_box(card, 0, 0, 70, 64, 6, rgb(0x1A1433));
      face(card, fr.main, 4, 4 + (56 - 62.0f * 56 / 64) / 2, 62, fr.name);
      line_box(card, 0.5f, 0.5f, 69, 63, 6, 2.5f, picked ? kGold : frame);
    } else {   // C2: the dark tile, a gold rim, the head at 78%
      fill_box(card, 0, 0, 66, 66, 7, rgb(0x1A1433));
      stock(card, fr.main, 66 * 0.11f, 66 * 0.11f, 66 * 0.78f, fr.name);
      line_box(card, 0.5f, 0.5f, 65, 65, 7, picked ? 3.5f : 2.2f, kGold);
    }
    const auto& pts = k.projection.corner;
    Homography hm;
    if (!inverse_map(pts, &hm)) continue;
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (auto& p : pts) { minx = std::min(minx, p[0]); maxx = std::max(maxx, p[0]); miny = std::min(miny, p[1]); maxy = std::max(maxy, p[1]); }
    auto sample = [&](float u, float v, RGBA* o) {
      if (u < 0 || v < 0 || u >= 1 || v >= 1) return false;
      const int sx = std::min(CW - 1, (int)(u * CW)), sy = std::min(CH - 1, (int)(v * CH));
      *o = card.px[(size_t)sy * CW + sx];
      return o->a > 0;
    };
    // In C2 the reflected stock head fades nearly a full card height into the background.
    const float reflection_end = std::min((float)c.h, maxy + (maxy - miny) * 0.9f);
    // the reflection first (under the card), then the card
    for (int pass = 0; pass < 2; ++pass) {
      const float y0 = pass == 0 ? maxy : miny, y1 = pass == 0 ? reflection_end : maxy;
      for (int py = std::max(0, (int)y0); py < std::min(c.h, (int)std::ceil(y1)); ++py)
        for (int qx = std::max(0, (int)minx); qx < std::min(c.w, (int)std::ceil(maxx)); ++qx) {
          const double x = qx + 0.5, y = pass == 0 ? 2 * maxy - (py + 0.5) : py + 0.5;
          const double w = hm.h[6] * x + hm.h[7] * y + hm.h[8];
          const double u = (hm.h[0] * x + hm.h[1] * y + hm.h[2]) / w, v = (hm.h[3] * x + hm.h[4] * y + hm.h[5]) / w;
          RGBA s;
          if (!sample((float)u, (float)v, &s)) continue;
          s.r *= k.projection.shade; s.g *= k.projection.shade; s.b *= k.projection.shade;
          s.a *= k.projection.alpha;
          if (pass == 0) { const float fade = 1 - (py + 0.5f - maxy) / std::max(1.0f, reflection_end - maxy); s.a *= 0.22f * std::clamp(fade, 0.0f, 1.0f); }
          c.blend(qx, py, RGBA{s.r, s.g, s.b, 1}, s.a);
        }
    }
  }
  // The caption stays under the ring's center and eases out and in with the front face.
  if (front >= 0) {
    const Friend& fr = m.friends[front];
    const float fade = yg_carousel::caption_opacity(yg_carousel::offset(front, (int)m.friends.size(), m.spin));
    const bool menus = fr.where == "Menus" || fr.where.empty();
    const RGBA wc = fr.in_match ? kAmber : menus ? kMenus : m.skin == 1 ? kSoft : kGreen;
    const std::string nm = fit(fr.name, 23, 260), wh = friend_activity(fr, 16.4f, 300);
    // Center both lines beneath the front card, even as the visible faces move.
    text(c, nm, cx - text_w(nm, 23) / 2, 74, 23, RGBA{1, 1, 1, fade});
    text(c, wh, cx - text_w(wh, 16.4f) / 2, 98, 16.4f, RGBA{wc.r, wc.g, wc.b, fade});
  }
  // the arrows at the row's ends: L or R, the stick or the wheel turn it
  for (int side = 0; side < 2; ++side) {
    const float ax = yg_carousel::arrow_x(side != 0), ay = cy;
    for (int py = (int)ay - 8; py <= (int)ay + 8; ++py)
      for (int qx = (int)ax - 1; qx <= (int)ax + 10; ++qx) {
        const float t = side ? 1 - (qx - ax) / 10.0f : (qx - ax) / 10.0f;   // 0 at the point: left points left, right points right
        if (std::fabs(py - ay) <= t * 8) c.blend(qx, py, kPill, 1.0f);
      }
  }
  return to_gx(c);
}

Image players_list(const Model& m) {
  use_skin(m.skin, m.theme_rgb);
  if (!menu_label_art::font_ready() || m.area != 3) return {};
  Canvas c(424, 464);
  fill_box(c, 0, 0, 424, 464, 10, kTop, kBottom);
  line_box(c, 0, 0, 424, 464, 10, 2.5f, kEdge);
  const float L = 14, R = 410;
  text(c, "Players online . " + std::to_string(m.players.size()), L, 12, 22, kGold);   // the list's own count (owner 12-05: said 5, showed 4: it counted you)
  const int rows = 7, n = (int)m.players.size();
  const float row_h = 52, top = 46;
  const int first = std::max(0, std::min(m.pick - rows / 2, n - rows));
  if (n == 0) text(c, m.known ? "Nobody else is online right now." : "Connecting to YouGame...", L, top + 16, 17, kDim);
  for (int k = 0; k < rows && first + k < n; ++k) {
    const Player& p = m.players[first + k];
    const float y = top + k * row_h;
    if (first + k == m.pick) fill_box(c, 6, y + 2, 412, row_h - 4, 6, rgb(0x5A4CB0));
    face(c, p.main, L, y + 8, 40, p.name);
    text(c, p.name, L + 50, y + 6, 18, kWhite, R - 90 - (L + 50));
    const bool menus = p.where == "Online" || p.where == "Menus";
    const RGBA wc = p.in_match ? kAmber : menus ? kMenus : kGreen;
    float x = L + 50;
    x += text(c, p.where, x, y + 28, 14, wc, 200);
    text(c, " . " + p.rank, x, y + 28, 14, wc, R - 10 - x);
    if (p.is_friend) text(c, "Friend", R - 6, y + 10, 13, kSoft, 0, true);
  }
  if (n > rows) {   // a thin bar: where the list is
    const float h = 7 * row_h * rows / (float)n, ty = top + (7 * row_h - h) * first / (float)std::max(1, n - rows);
    fill_box(c, 416, top, 3, 7 * row_h, 1.5f, rgb(0x2A2150));
    fill_box(c, 416, ty, 3, h, 1.5f, kPill);
  }
  text(c, "A: invite to your party.   B: close", L, 438, 14.5f, kSoft);
  return to_gx(c);
}

Image top_line(const Model& m) {
  use_skin(m.skin, m.theme_rgb);
  if (!menu_label_art::font_ready()) return {};
  Canvas c(448, 40);
  if (!m.known) {   // owner 12-04: the line always shows in its place (top left), even before YouGame answers
    disc(c, 10, 20, 11, kSoft);
    text(c, "Connecting to YouGame...", 24, 9, 22, kSoft, 420);
    return to_gx(c);
  }
  disc(c, 10, 20, 11, kGreen);
  int friends = (int)m.friends.size();
  float x = 24;
  if (m.area == 4) line_box(c, 1, 1, 446, 38, 8, 2.5f, kGold);   // the cursor: A opens the list (NC3)
  x += text(c, std::to_string(m.online) + " playing", x, 9, 22, m.area == 4 ? kGold : kWhite);
  if (friends > 0) { x += text(c, " . ", x, 9, 22, kSoft); text(c, std::to_string(friends) + (friends == 1 ? " friend online" : " friends online"), x, 9, 22, kWhite, 448 - x); }
  return to_gx(c);
}

// The Melee style's Join box (owner 12-04: "connect to other users with a connect code right from the same dialog"):
// its own strip directly over the panel, the panel's colours; typed on the PC keyboard or picked with the controller.
Image join_strip(const Model& m) {
  use_skin(m.skin, m.theme_rgb);
  if (!menu_label_art::font_ready()) return {};
  // owner 12-06: players could not find how to join a friend; a heading that says so and a bigger field, its own box
  Canvas c(492, 112);
  const bool on = m.area == 5;
  fill_box(c, 0, 0, 492, 112, 10, kTop, kBottom);
  line_box(c, 0, 0, 492, 112, 10, 2.5f, on ? kGold : kEdge);
  const bool pass = !m.join_password_room.empty();   // owner 12-08: a room with a password asked for it
  text(c, pass ? "Room password" : "Join a friend", 16, 9, 25, kGold);
  const char* hint = on ? "A: type   START: join" : m.area == 0 ? "X / click: select" : "Up / click: select";
  text(c, hint, 476, 13, 17, kSoft, 220, true);
  const float tx = 26, w = 492 - tx - 26;
  fill_box(c, 14, 46, 464, 54, 9, rgb(0x0A0814, 0.85f));
  if (on) line_box(c, 14, 46, 464, 54, 9, 2.0f, kPill);
  if (!m.join_text.empty() || on) {
    const std::string shown = fit(m.join_text, 23, w - 24);
    const float tw = text(c, shown, tx, 58, 23, kWhite);
    if (on) fill_box(c, tx + tw + 3, 87, 16, 3, 0, kWhite);   // the caret
  } else text(c, pass ? "Type the room's password" : "Type their code or name", tx, 60, 21, kSoft, w - 12);
  return to_gx(c);
}

Image party_chip(const Model& m) {
  use_skin(m.skin, m.theme_rgb);
  if (!menu_label_art::font_ready()) return {};   // owner 12-04: always at the top right, open places when alone
  Canvas c(372, 56);
  const int members = (int)m.party.size(), open = std::max(0, std::min(2, (m.party_size > 0 ? m.party_size : 4) - members));
  const float side = 38, step = side + 8, w = 22 + text_w("Party", 25) + 14 + std::min(members, 4) * step + std::max(open, 1) * step + 6;
  const float x0 = 372 - w;
  fill_box(c, x0, 2, w, 52, 8, rgb(0x1A1433, 0.85f));
  line_box(c, x0, 2, w, 52, 8, 2.5f, kGold);
  float x = x0 + 14 + text(c, "Party", x0 + 14, 15, 25, kGold) + 12;
  for (int i = 0; i < members && i < 4; ++i, x += step) {
    fill_box(c, x, 9, side, side, 4, rgb(0x241D40));
    stock(c, m.party[i].main, x + 2, 11, side - 4, m.party[i].name);
    if (m.party[i].invited) {   // invited, not in yet: greyed, its seconds left at the bottom
      fill_box(c, x, 9, side, side, 4, rgb(0x0E0B1C, 0.62f));
      const std::string t = std::to_string(m.party[i].left / 60) + ":" + (m.party[i].left % 60 < 10 ? "0" : "") + std::to_string(m.party[i].left % 60);
      text(c, t, x + (side - text_w(t, 15)) / 2, 30, 15, kGold);
    }
    line_box(c, x, 9, side, side, 4, 1.5f, m.party[i].invited ? kGold : kSoft);
  }
  for (int i = 0; i < std::max(open, 1); ++i, x += step) {   // the open places: "+", the menu's gold
    line_box(c, x, 9, side, side, 6, 2, kGold);
    text(c, "+", x + (side - text_w("+", 28)) / 2, 14, 28, kGold);
  }
  return to_gx(c);
}

void read_view(const std::string& text_json, Model* m) {
  const nlohmann::json j = nlohmann::json::parse(text_json, nullptr, false);
  if (!j.is_object() || !m) return;
  m->known = j.value("known", false);
  const auto theme = j.find("theme_rgb");
  m->theme_rgb = theme != j.end() && theme->is_number_integer() && theme->get<double>() >= 0 && theme->get<double>() <= 0xFFFFFF
                   ? theme->get<int>() : room_theme::kReference;
  m->online = j.value("online", 0);
  m->friends.clear(); m->rooms.clear(); m->party.clear();
  for (const auto& f : j.value("friends", nlohmann::json::array()))
    if (f.is_object()) {
      // A friend in a room with a password (the launcher's lock, 12-11): the place says so.
      std::string where = f.value("where", std::string());
      if (f.value("locked", false) && !f.value("in_match", false) && !where.empty() && where != "Menus") where += " (password)";
      m->friends.push_back({f.value("name", std::string()), where, f.value("code", std::string()),
                            f.value("room", std::string()), f.value("main", -1), f.value("in_match", false), f.value("watch_room", std::string())});
    }
  for (const auto& r : j.value("rooms", nlohmann::json::array())) {
    if (!r.is_object()) continue;
    Room room;
    room.name = r.value("name", std::string()); room.code = r.value("code", std::string()); room.host = r.value("host", std::string());
    room.players = r.value("players", 0); room.size = r.value("size", 2); room.in_game = r.value("in_game", false); room.by_friend = r.value("friend", false);
    // At most six; anything that is not a fighter (bad data) reads as unknown (Codex's room cards).
    if (r.count("members") && r["members"].is_array()) for (const auto& x : r["members"]) {
      if (room.members.size() == 6) break;
      const int main = x.is_number_integer() ? x.get<int>() : -1;
      room.members.push_back(main >= 0 && main < 26 ? main : -1);
    }
    const std::string mode = r.value("mode", std::string());
    room.native_mode = r.value("native_mode", std::string());
    room.supported = r.value("supported", true);
    if (room.native_mode.empty()) {
      if (mode == "1v1") room.native_mode = "singles";
      else if (mode == "FFA") room.native_mode = "ffa";
      else if (mode == "3v3" || mode == "Teams") room.native_mode = "ffa";
      else if (mode == "Squad Strike") room.native_mode = "squad";
    }
    std::string rules = r.value("rules", std::string());
    if (rules == "Standard" || rules == mode) rules.clear();
    if (r.value("locked", false)) rules = rules.empty() ? std::string("Password") : "Password, " + rules;   // 12-11: a lock
    for (size_t at; (at = rules.find(", ")) != std::string::npos;) rules.replace(at, 2, " . ");
    const auto attrs = r.find("room_attributes");
    if (attrs != r.end() && attrs->is_number_integer() && attrs->get<double>() >= 0 && attrs->get<double>() <= MU_ROOM_RULE_FLAGS)
      room.attributes = attrs->get<int>();
    bool first_permission = true;
    auto labels = room_attributes::labels(room.attributes);
    std::stable_partition(labels.begin(), labels.end(), [](const std::string& label) {
      return label.size() > 8 && label.compare(label.size() - 8, 8, " allowed") == 0;
    });
    for (const auto& label : labels) {
      const auto short_label = label.size() > 8 && label.compare(label.size() - 8, 8, " allowed") == 0
                             ? label.substr(0, label.size() - 8) : label;
      if (rules.find(label) != std::string::npos) continue;
      if (!rules.empty()) rules += " . ";
      if (short_label != label && first_permission) { rules += "Allows "; first_permission = false; }
      rules += short_label;
    }
    room.card_line = room.line = rules.empty() ? mode : mode.empty() ? rules : mode + " . " + rules;
    m->rooms.push_back(room);
  }
  // A party member's main: from the friends the launcher lists (you and strangers show their letter).
  for (const auto& p : j.value("party", nlohmann::json::array())) {
    if (!p.is_object()) continue;
    Member mem{p.value("name", std::string()), p.value("main", -1), p.value("invited", false), p.value("left", 0)};
    if (mem.main < 0) for (const auto& f : m->friends) if (f.name == mem.name) mem.main = f.main;
    m->party.push_back(mem);
  }
  m->players.clear();
  for (const auto& p : j.value("players", nlohmann::json::array()))
    if (p.is_object())
      m->players.push_back({p.value("name", std::string()), p.value("where", std::string()), p.value("rank", std::string()),
                            p.value("code", std::string()), p.value("room", std::string()), p.value("main", -1), p.value("in_match", false),
                            p.value("friend", false)});
  if (m->pick >= (int)m->players.size()) m->pick = std::max(0, (int)m->players.size() - 1);
  m->party_size = j.value("party_size", 0);
  // Chat lines in the view (a hidden run's sample; the launcher's public chat once YouGame has one). The game's own
  // chat lines replace them as soon as there are any (yg_page.cpp).
  if (j.count("chat") && j["chat"].is_array()) {
    m->chat.clear();
    for (const auto& l : j["chat"]) if (l.is_object())
      m->chat.push_back({l.value("tag", std::string("All")), l.value("name", std::string()), l.value("text", std::string()), l.value("channel", 0)});
  }
  const int count = (int)tab_rooms(*m).size();
  if (m->focus >= count) m->focus = count - 1;
}
}  // namespace yg_panel
