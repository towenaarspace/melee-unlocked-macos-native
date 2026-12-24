// The start screens' shared kit (title round 3 audit, section 5): one family, so a random pick
// never looks like a different game. Grade, eyebrow, the lockup's drawing, the band with the port
// chips, the runway ticks, the PRESS START plate, the F1 hint, the idle clock and the START exit are
// the same object in the same place with the same timing on every screen; a screen (title_a.inl ..
// title_e.inl) adds only its picture, its wordmark's size, place and entrance, its idle event and its
// payoff inside the 80 ms hold. Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title {

namespace mo = gx::redesigned::motion;
namespace tok = theme::tok;
using theme::Glyph;
using theme::Plane;
using theme::Role;
using ms::draw_line_clipped;
using theme::TextOpts;
using theme::Type;

// ---- The timeline (seconds) ----
// START (the same on every screen): the game changes scene on the press frame; the title's last
// state rides over the main menu. 0 to 80 ms the void blade holds and the plate is paper at 1.06
// (the hit-stop); 80 to 260 ms the blade clears left to right, its signal edge erasing the title,
// while the plate flies to the menu's selected row. Zero added input latency.
constexpr float kExitPress = 0.080f;
constexpr float kExitFly = 0.180f;
constexpr float kExitTotal = kExitPress + kExitFly;
// The idle clock: one beat 1.0 s after the first frame, then every 2.4 s. The plate's sheen follows
// each beat by 260 ms; each screen hangs its own event on the beat.
constexpr float kClockFirst = 1.0f;
constexpr float kClockPeriod = 2.4f;
constexpr float kSheenDelay = 0.26f;
constexpr float kSheenDur = 0.6f;
// Fighter and stage changes: 2.2 s after the first frame, then every 4.8 s. The game leaves the
// title after 600 frames (10 s), so a visit shows at most three.
constexpr float kChangeFirst = 2.2f;
constexpr float kChangePeriod = 4.8f;
constexpr float kFloor = 830.0f;   // the band's top: the fighters stand on it (u)

enum class Screen : uint8_t { A = 0, B, C4a, C5a, D, E, Count };
constexpr int kScreenCount = (int)Screen::Count;
inline const char* screen_code(int s) {
  static const char* const k[kScreenCount] = {"A", "B", "C4a", "C5a", "D", "E"};
  return (s >= 0 && s < kScreenCount) ? k[s] : "?";
}
// The F1 names (working names; the owner gives the final ones).
inline const char* screen_name(int s) {
  static const char* const k[kScreenCount] = {"Round 2", "Classic", "Blade cut", "Challenger", "Roster wall",
                                              "Now on stage"};
  return (s >= 0 && s < kScreenCount) ? k[s] : "?";
}

// The character select's order (Dr. Mario first), as CharacterKind.
constexpr int8_t kCssOrder[26] = {22, 8, 7, 5, 12, 17, 1, 0, 25, 20, 2, 11, 14, 4, 16, 18, 19, 6, 21, 24, 13, 15, 10, 3, 9, 23};
inline int css_slot(int ckind) {
  for (int i = 0; i < 26; ++i) if (kCssOrder[i] == ckind) return i;
  return -1;
}
// Tournament stages (stage icons): Battlefield, Dream Land, Yoshi's Story, Fountain of Dreams are
// starters; Final Destination and Pokemon Stadium counterpicks (title round 4, research 3).
constexpr int8_t kLegalStages[6] = {24, 26, 6, 8, 25, 18};
inline const char* stage_tag(int icon) { return (icon == 25 || icon == 18) ? "COUNTERPICK STAGE" : "STARTER STAGE"; }

// ---- The art a screen draws: from the disc asset bank in the game, from stand-ins in tests ----
// A picture counts only once its HD version is in (never the disc's small picture): the 512 x 640
// hero still, the 384 x 384 bust and the window-size stage render. `draw` marks it as drawn this
// frame (the bank keeps it and moves its request up); false only asks for it ahead (prewarm).
struct ArtSource {
  ImTextureData* (*still)(int ckind, bool draw) = nullptr;
  ImTextureData* (*bust)(int ckind, bool draw) = nullptr;
  ImTextureData* (*stage)(int icon, bool draw) = nullptr;
  bool (*available)() = nullptr;   // a disc and HD art: the art screens can become ready at all
};
inline ArtSource& art() { static ArtSource a; return a; }
inline ImTextureData* still(int ckind, bool draw) { return (art().still && ckind >= 0) ? art().still(ckind, draw) : nullptr; }
inline ImTextureData* bust(int ckind, bool draw) { return (art().bust && ckind >= 0) ? art().bust(ckind, draw) : nullptr; }
inline ImTextureData* stage_art(int icon, bool draw) { return (art().stage && icon >= 0) ? art().stage(icon, draw) : nullptr; }
inline bool art_available() { return art().available && art().available(); }

// A fighter's shape, read once from the still's alpha (title round 4, C4a): the bounding box of the
// opaque pixels and the left and right ends of its top 24% (the head), in the still's pixels.
struct Fit {
  float x0 = 40, y0 = 30, x1 = 472, y1 = 640, h0 = 180, h1 = 330, w = 512, h = 640;
};
inline Fit fit_of(ImTextureData* tex) {
  static std::unordered_map<const ImTextureData*, Fit> cache;
  Fit f;
  if (!tex || tex->Width <= 0 || tex->Height <= 0) return f;
  auto it = cache.find(tex);
  if (it != cache.end()) return it->second;
  f.w = (float)tex->Width;
  f.h = (float)tex->Height;
  const unsigned char* px = tex->Format == ImTextureFormat_RGBA32 ? (const unsigned char*)tex->GetPixels() : nullptr;
  if (px) {
    const int W = tex->Width, H = tex->Height;
    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int y = 0; y < H; y += 2) {   // every second pixel: one read per new still, well under 0.1 ms
      const unsigned char* row = px + (size_t)y * W * 4;
      for (int x = 0; x < W; x += 2) {
        if (row[x * 4 + 3] > 127) {
          x0 = std::min(x0, x); x1 = std::max(x1, x);
          y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
      }
    }
    if (x1 >= x0 && y1 >= y0) {
      int h0 = W, h1 = -1;
      const int head_y1 = y0 + std::max(1, (int)((y1 - y0) * 0.24f));
      for (int y = y0; y <= head_y1; y += 2) {
        const unsigned char* row = px + (size_t)y * W * 4;
        for (int x = x0; x <= x1; x += 2) {
          if (row[x * 4 + 3] > 127) { h0 = std::min(h0, x); h1 = std::max(h1, x); }
        }
      }
      f.x0 = (float)x0; f.y0 = (float)y0; f.x1 = (float)(x1 + 1); f.y1 = (float)(y1 + 1);
      f.h0 = (float)(h1 >= h0 ? h0 : x0); f.h1 = (float)(h1 >= h0 ? h1 + 1 : x1 + 1);
    }
  } else {
    const float s = f.w / 512.0f;
    f.x0 *= s; f.x1 *= s; f.h0 *= s; f.h1 *= s;
    f.y0 *= f.h / 640.0f; f.y1 = f.h;
  }
  if (cache.size() > 64) cache.clear();
  cache[tex] = f;
  return f;
}

// ---- One frame of one screen ----
struct Frame {
  ImDrawList* dl = nullptr;
  const theme::Fonts* fonts = nullptr;
  theme::SwissGrid g{};
  const MuRedesignedUiSnapshot* snap = nullptr;
  TitleVisit* visit = nullptr;
  const char* start_key = nullptr;
  ImVec2 pic_min{}, pic_max{};
  float age = 10.0f;      // the visit's clock (seconds since its first frame; frozen at the press in the exit)
  float dt = 0.0f;
  float exit = -1.0f;     // < 0: live; else seconds since the main menu's first frame
  bool live = true;
  bool pressed = false;   // the press look (the exit, Full and Reduced)
  bool hold = false;      // inside the 80 ms hold (Full)
  float alpha = 1.0f;     // Reduced: the entrance's (and the exit's) one 80 ms fade
  float edge_x = -1e9f;   // the exit's wipe edge at mid height: the title shows only right of it
  float u = 1.0f;
  bool narrow = false;

  // The entrance of one element: Full per its delay and duration, Reduced the one fade, Off at rest.
  float in(float delay, float dur) const {
    if (!live || mo::off()) return 1.0f;
    if (mo::reduced()) return alpha;
    return mo::clamp01((age - delay) / std::max(0.001f, dur));
  }
  float in_snap(float delay, float dur) const {
    if (!live || !mo::full()) return 1.0f;
    return mo::snap(mo::clamp01((age - delay) / std::max(0.001f, dur)));
  }
  // A 16:9 x (u, from the safe frame's left), or its 4:3 value on a narrow picture.
  float X(float x16, float x43) const { return g.ux(narrow ? x43 : x16); }
  float Y(float y) const { return g.uy(y); }
  float mid() const { return g.uy(540.0f); }
  // The slant's x shift at screen height y (edges lean right going up), for an edge given at y 540.
  float T(float y) const { return (mid() - y) * theme::kTanSlant; }
};

// The idle clock's beat: seconds into the current beat, or -1 before the first and outside Full.
inline float beat(const Frame& f) {
  if (!mo::full() || f.age < kClockFirst) return -1.0f;
  return std::fmod(f.age - kClockFirst, kClockPeriod);
}

// The change slot at `age`: 0 before 2.2 s, then 1, 2 every 4.8 s (Off: always 0).
inline int change_slot(float age) {
  if (mo::off() || age < kChangeFirst) return 0;
  return std::min(2, 1 + (int)((age - kChangeFirst) / kChangePeriod));
}
// Moves a visit to its next fighter or stage on the clock. A picture that is not in when its slot
// comes is skipped, not shown late (no pop); `ready(i)` says whether picture i is in.
template <class Ready>
inline void step_changes(TitleVisit& v, float age, Ready&& ready) {
  const int slot = change_slot(age);
  while (v.considered < slot) {
    ++v.considered;
    if (ready(v.considered)) {
      v.prev = v.shown;
      v.shown = v.considered;
      v.change_at = kChangeFirst + (float)(v.considered - 1) * kChangePeriod;
    }
  }
}
// 0..1 through the change to `v.shown` over `dur` (1: at rest). Reduced: an 80 ms cross-fade.
inline float change_k(const Frame& f, float dur, float delay = 0.0f) {
  if (f.visit->shown == f.visit->prev || mo::off()) return 1.0f;
  const float t = f.age - f.visit->change_at - delay;
  if (mo::reduced()) return mo::clamp01((f.age - f.visit->change_at) / mo::kReducedFade);
  return mo::clamp01(t / std::max(0.001f, dur));
}

// ---- Drawing helpers that honour the clip planes (the exit's wipe clips everything but the plate) ----
inline void rect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col) { theme::rect_m(dl, theme::Affine{}, a, b, col); }
// A slanted quad: left and right edges at xa, xb (given at y 540) from y top to y bottom.
inline void slant_quad(const Frame& f, float xa, float xb, float yt, float yb, ImU32 col) {
  const ImVec2 p[4] = {ImVec2(xa + f.T(yt), yt), ImVec2(xb + f.T(yt), yt), ImVec2(xb + f.T(yb), yb), ImVec2(xa + f.T(yb), yb)};
  theme::poly_n(f.dl, p, 4, col);
}
inline void slant_planes(const Frame& f, float xa, float xb, float yt, float yb, Plane out[4]) {
  out[0] = theme::keep_right_of_slant(xa, f.mid());
  out[1] = theme::keep_left_of_slant(xb, f.mid());
  out[2] = theme::keep_below(yt);
  out[3] = theme::keep_above(yb);
}
// A filled convex polygon whose colour runs down from `top` (at y0) through `midc` (at ym) to `bot` (at y1).
inline void grad_poly(ImDrawList* dl, const ImVec2* pts, int n, float y0, float ym, float y1, ImU32 top, ImU32 midc,
                      ImU32 bot) {
  theme::ClipVert in[8];
  for (int i = 0; i < n && i < 8; ++i) in[i] = theme::ClipVert{pts[i], ImVec2()};
  theme::ClipVert out[24];
  const int m = theme::clip_planes().empty() ? n : theme::clip_convex(in, n, out, 24);
  if (theme::clip_planes().empty()) for (int i = 0; i < n; ++i) out[i] = in[i];
  if (m < 3) return;
  auto col_at = [&](float y) {
    if (y <= ym) return theme::lerp_color(top, midc, mo::clamp01((y - y0) / std::max(1.0f, ym - y0)));
    return theme::lerp_color(midc, bot, mo::clamp01((y - ym) / std::max(1.0f, y1 - ym)));
  };
  const ImVec2 w = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve((m - 2) * 3, m);
  const ImDrawIdx first = (ImDrawIdx)dl->_VtxCurrentIdx;
  for (int i = 0; i < m; ++i) dl->PrimWriteVtx(out[i].p, w, col_at(out[i].p.y));
  for (int i = 1; i + 1 < m; ++i) {
    dl->PrimWriteIdx(first);
    dl->PrimWriteIdx((ImDrawIdx)(first + i));
    dl->PrimWriteIdx((ImDrawIdx)(first + i + 1));
  }
}
// The fighter field (title round 3): blueprint to ink-700 down a slanted blade, halftone at its top.
// `dim`: the side blades' field, ink-600 to ink-800.
inline void field(const Frame& f, float xa, float xb, float yt, float yb, bool dim, float a = 1.0f) {
  if (a <= 0.001f || xb <= xa) return;
  const ImVec2 p[4] = {ImVec2(xa + f.T(yt), yt), ImVec2(xb + f.T(yt), yt), ImVec2(xb + f.T(yb), yb), ImVec2(xa + f.T(yb), yb)};
  if (dim) grad_poly(f.dl, p, 4, yt, (yt + yb) * 0.5f, yb, tok::ink600(a), theme::lerp_color(tok::ink600(a), tok::ink800(a), 0.5f), tok::ink800(a));
  else grad_poly(f.dl, p, 4, yt, yt + (yb - yt) * 0.6f, yb, tok::blueprint(a), theme::hex(0x2B338F, a), tok::ink700(a));
  Plane pl[4];
  slant_planes(f, xa, xb, yt, yb, pl);
  theme::ClipScope sc(pl, 4);
  const float x_lo = std::min(xa + f.T(yb), xa + f.T(yt)), x_hi = std::max(xb + f.T(yt), xb + f.T(yb));
  theme::halftone(f.dl, ImVec2(x_lo, yt), ImVec2(x_hi, yt + (yb - yt) * 0.5f), f.u, (dim ? 0.30f : 0.42f) * a, true);
}
// A texture quad through the clip planes.
inline void image(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b, ImU32 tint, ImVec2 uv0 = ImVec2(0, 0),
                  ImVec2 uv1 = ImVec2(1, 1)) {
  if (!tex || theme::alpha_of(tint) <= 0.0f) return;
  const ImVec2 p[4] = {a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y)};
  const ImVec2 uv[4] = {uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y)};
  dl->PushTexture(tex->GetTexRef());
  theme::prim_quad_uv_clipped(dl, p, uv, tint);
  dl->PopTexture();
}
// A fighter standing on the floor: the still drawn `h_u` tall for its 640 px (1:1 at 1080p), its
// opaque box centred on `cx`, its lowest opaque pixel on `floor_y`. Returns the box on screen.
struct Figure { ImVec2 a, b; ImVec2 box_a, box_b; float head0 = 0, head1 = 0, head_y = 0; };
inline Figure figure_at(const Frame& f, ImTextureData* tex, float cx, float h_u, float floor_y) {
  const Fit ft = fit_of(tex);
  const float s = h_u * f.u / ft.h;
  Figure fg;
  const float left = cx - (ft.x0 + ft.x1) * 0.5f * s, top = floor_y - ft.y1 * s;
  fg.a = ImVec2(left, top);
  fg.b = ImVec2(left + ft.w * s, top + ft.h * s);
  fg.box_a = ImVec2(left + ft.x0 * s, top + ft.y0 * s);
  fg.box_b = ImVec2(left + ft.x1 * s, top + ft.y1 * s);
  fg.head0 = left + ft.h0 * s;
  fg.head1 = left + ft.h1 * s;
  fg.head_y = fg.box_a.y + 0.12f * (fg.box_b.y - fg.box_a.y);
  return fg;
}
// The name block over a fighter or stage: "NN / 26 · SERIES" (mono 18u) above the name (BC 900,
// paper, hard void shadow). `right`: right-aligned at x. `wipe` 0..1 reveals the name left to right
// (right to left when right-aligned). `line_back` (0: none): a slanted backing blade behind the mono
// line, 12u past its ends and 10u above and below, so it reads over bright art (E: 4.5:1 or better).
// Returns the name's left edge.
inline float name_block(const Frame& f, float x, float top, float px, const char* line, ImU32 line_hi, const char* hi,
                        const char* name, ImU32 name_col, float a, float wipe, bool right = false, float max_w = 0.0f,
                        ImU32 line_back = 0) {
  if (a <= 0.001f) return x;
  const float u = f.u;
  const Type mt = theme::role(*f.fonts, Role::MonoL, u, 18.0f);
  TextOpts mo_opts;
  mo_opts.tracking = mt.tracking;
  mo_opts.upper = true;
  const float mcap = theme::cap_height(mt.font, mt.px);
  const float lbase = std::round(top + mcap);
  // The line: `hi` in its colour, then the rest in mist.
  float lw = (hi && *hi) ? ms::measure_type(mt, hi, mo_opts) : 0.0f;
  const float rest_w = ms::measure_type(mt, line, mo_opts);
  float lx = right ? x - lw - rest_w : x;
  if (line_back) {
    const float y0 = lbase - mcap - 10.0f * u, y1 = lbase + 10.0f * u;
    theme::blade(f.dl, ImVec2(std::round(lx - 12.0f * u), y0), ImVec2(std::round(lx + lw + rest_w + 12.0f * u), y1),
                 theme::mul_alpha(line_back, a), (y0 + y1) * 0.5f);
  }
  if (hi && *hi) lx += theme::draw_text(f.dl, mt, ImVec2(std::round(lx), lbase), theme::mul_alpha(line_hi, a), hi, mo_opts);
  theme::draw_text(f.dl, mt, ImVec2(std::round(lx), lbase), tok::mist(a), line, mo_opts);
  Type nt = theme::role(*f.fonts, Role::DisplayXXL, u, px);
  nt.tracking = 0.01f * nt.em;
  TextOpts no;
  no.tracking = nt.tracking;
  no.upper = true;
  float nw = ms::measure_type(nt, name, no);
  if (max_w > 0.0f && nw > max_w) {   // a long name (MR. GAME & WATCH) steps down to fit, never cut
    const float k = max_w / nw;
    nt.px = std::floor(nt.px * k);
    nt.em = std::floor(nt.em * k);
    no.tracking *= k;
    nw = ms::measure_type(nt, name, no);
  }
  const float ncap = theme::cap_height(nt.font, nt.px);
  const float nbase = std::round(lbase + 10.0f * u + ncap + 6.0f * u);
  const float nx = std::round(right ? x - nw - ncap * theme::kTanSlant : x);
  if (wipe <= 0.0f) return nx;
  const float sh = std::round(px / 18.0f) * u;
  Plane wp;
  if (right) wp = theme::keep_right_of_slant(nx + nw + ncap * theme::kTanSlant + 20.0f * u - (nw + 40.0f * u) * wipe, nbase);
  else wp = theme::keep_left_of_slant(nx - 20.0f * u + (nw + ncap * theme::kTanSlant + 40.0f * u) * wipe, nbase);
  theme::ClipScope sc(&wp, wipe < 1.0f ? 1 : 0);
  theme::draw_text(f.dl, nt, ImVec2(nx + sh, nbase + sh), tok::void_(0.9f * a), name, no);
  theme::draw_text(f.dl, nt, ImVec2(nx, nbase), theme::mul_alpha(name_col, a), name, no);
  return nx;
}

// ---- The grade over the game's tunnel (title audit 6.1): every layer an alpha layer, no shader ----
// Base (scrim and radial wash) first; a screen's background goes between it and the top.
inline void grade_base(ImDrawList* dl, ImVec2 pic_min, ImVec2 pic_max) {
  const float W = pic_max.x - pic_min.x, H = pic_max.y - pic_min.y;
  dl->AddRectFilled(pic_min, pic_max, tok::ink900(0.44f));
  ms::draw_radial_wash(dl, ImVec2(pic_min.x + W * 0.50f, pic_min.y + H * 0.44f), W * 0.70f, H * 0.80f,
                       theme::hex(0x1C2268, 0.16f), theme::hex(0x0F1334, 0.50f), tok::ink900(0.92f));
}
// Top: the main menu's own grid, vignette and registration marks, so the frame is the same on both
// sides of the cut. The vignette spans the whole picture, not the 4:3 grid box (in Auto aspect a
// box-sized vignette leaves a hard step at its top and bottom edges).
inline void grade_top(ImDrawList* dl, const theme::SwissGrid& g, ImVec2 pic_min, ImVec2 pic_max) {
  theme::blueprint_grid(dl, pic_min, pic_max, g.pic_min, g.u, 0.55f);
  ms::draw_vignette(dl, pic_min, pic_max);
  theme::registration_marks(dl, ImVec2(g.safe_x0, g.pic_min.y), ImVec2(g.safe_x1, g.pic_max.y), g.u, 1.0f);
}

// ---- The lockup: SUPER SMASH BROS. / MELEE / UNLOCKED. One object; size and place per screen ----
struct LockupSpec {
  bool left = false;          // left-aligned at x (else centred on the safe frame)
  float x = 0.0f;             // left: the word's left edge (u from the safe frame's left)
  float eyebrow_top = 222.0f; // the eyebrow's cap top (u)
  float eyebrow_px = 44.0f;
  float word_px = 320.0f;
  float baseline = 548.0f;
  float tag_x = 120.0f;       // left: from the safe frame's left; centred: from the centre
  float tag_top = 530.0f, tag_h = 60.0f, tag_px = 40.0f;
  float s1 = 10.0f, s2 = 20.0f;   // the word's two hard shadows (blueprint, then void 55%)
};
// B: centred, 320u flat (as built and approved).
inline LockupSpec lockup_centre(bool narrow) {
  LockupSpec L;
  L.eyebrow_top = narrow ? 248.0f : 222.0f;
  L.eyebrow_px = narrow ? 40.0f : 44.0f;
  L.word_px = narrow ? 280.0f : 320.0f;
  L.tag_x = narrow ? 96.0f : 120.0f;
  return L;
}
// The art screens (C4a, C5a, D, E): left, 292u (236u on 4:3), so the right half carries the picture.
inline LockupSpec lockup_left(bool narrow) {
  LockupSpec L;
  L.left = true;
  L.x = narrow ? 64.0f : 100.0f;
  L.eyebrow_top = narrow ? 255.0f : 239.0f;
  L.eyebrow_px = narrow ? 30.0f : 38.0f;
  L.word_px = narrow ? 236.0f : 292.0f;
  L.baseline = narrow ? 499.0f : 535.0f;
  L.tag_x = narrow ? 380.0f : 500.0f;
  L.tag_top = narrow ? 482.0f : 512.0f;
  L.tag_h = narrow ? 48.0f : 56.0f;
  L.tag_px = narrow ? 32.0f : 37.0f;
  L.s1 = narrow ? 7.0f : 9.0f;
  L.s2 = narrow ? 15.0f : 18.0f;
  return L;
}

// The word's type and its letters' pens on screen.
struct WordBox {
  Type t{};
  TextOpts o{};
  float x0 = 0, x1 = 0, base = 0, cap = 0, w = 0;
  float pen[6] = {};
};
inline WordBox word_box(const Frame& f, const LockupSpec& L) {
  WordBox wb;
  wb.t = theme::role(*f.fonts, Role::DisplayXXL, f.u, L.word_px);
  wb.t.tracking = 0.01f * wb.t.em;
  wb.o.tracking = wb.t.tracking;
  const char* word = "MELEE";
  wb.w = ms::measure_type(wb.t, word, wb.o);
  wb.cap = theme::cap_height(wb.t.font, wb.t.px);
  wb.base = std::round(f.Y(L.baseline));
  wb.x0 = L.left ? std::round(f.g.ux(L.x)) : std::round(f.g.cx - (wb.w + wb.cap * theme::kTanSlant) * 0.5f);
  wb.x1 = wb.x0 + wb.w + wb.cap * theme::kTanSlant;
  char prefix[8];
  for (int i = 0; i < 5; ++i) {
    float pen = wb.x0;
    if (i > 0) {
      std::snprintf(prefix, sizeof prefix, "%.*s", i, word);
      pen += ms::measure_type(wb.t, prefix, wb.o) + wb.o.tracking;
    }
    wb.pen[i] = pen;
  }
  wb.pen[5] = wb.x0 + wb.w;
  return wb;
}
inline void draw_letter(const Frame& f, const WordBox& wb, int i, float dx, float dy, ImU32 col) {
  static const char* const kLetters[5] = {"M", "E", "L", "E", "E"};
  theme::draw_text(f.dl, wb.t, ImVec2(wb.pen[i] + dx, wb.base + dy), col, kLetters[i], wb.o);
}

// Eyebrow: SUPER SMASH BROS., BC 700, tracking 0.24em (from 0.34em as it fades in), mist, signal rules.
inline void draw_eyebrow(const Frame& f, const LockupSpec& L) {
  const float a = f.in(0.120f, mo::kBase) * f.alpha;
  if (a <= 0.001f) return;
  const float u = f.u;
  Type et = theme::role(*f.fonts, Role::Heading, u, L.eyebrow_px);
  et.slant = false;
  const float trk = 0.24f + 0.10f * (1.0f - f.in_snap(0.120f, mo::kBase));
  et.tracking = trk * et.em;
  TextOpts eo;
  eo.tracking = et.tracking;
  const char* eyebrow = "SUPER SMASH BROS.";
  const float ew = ms::measure_type(et, eyebrow, eo);
  const float ecap = theme::cap_height(et.font, et.px);
  const float base = std::round(f.Y(L.eyebrow_top) + ecap);
  const float rmid = base - ecap * 0.5f, rh = std::max(1.0f, 3.0f * u), rw = 56.0f * u, gap = 22.0f * u;
  const float ry0 = std::round(rmid - rh * 0.5f);
  float ex0;
  if (L.left) {
    const float rx0 = std::round(f.g.ux(L.x));
    rect(f.dl, ImVec2(rx0, ry0), ImVec2(rx0 + rw, ry0 + rh), tok::signal(a));
    ex0 = std::round(rx0 + rw + gap);
  } else {
    ex0 = std::round(f.g.cx - ew * 0.5f);
    rect(f.dl, ImVec2(std::round(ex0 - gap - rw), ry0), ImVec2(std::round(ex0 - gap), ry0 + rh), tok::signal(a));
    rect(f.dl, ImVec2(std::round(ex0 + ew + gap), ry0), ImVec2(std::round(ex0 + ew + gap + rw), ry0 + rh), tok::signal(a));
  }
  theme::draw_text(f.dl, et, ImVec2(ex0, base), tok::mist(a), eyebrow, eo);
}

// The flat wordmark (B and the art screens): paper face, blueprint and void shadows; each letter
// rises out of a baseline clip, 24 ms apart (slow, snap). On the press its first shadow is signal.
inline void draw_word_flat(const Frame& f, const LockupSpec& L) {
  const float a = f.alpha;
  if (a <= 0.001f) return;
  const WordBox wb = word_box(f, L);
  const float u = f.u;
  const ImU32 sh1 = f.pressed ? tok::signal(a) : tok::blueprint(a);
  const ImU32 sh2 = tok::void_(tok::kHardShadow * a);
  const float s1 = L.s1 * u, s2 = L.s2 * u;
  for (int i = 0; i < 5; ++i) {
    float k = 1.0f;
    if (f.live && mo::full()) k = mo::snap(mo::clamp01((f.age - mo::stagger(i)) / mo::kSlow));
    if (k <= 0.0f) continue;
    const float dy = 30.0f * u * (1.0f - k);
    const float clip_bottom = wb.base + s2 + 2.0f * u;
    const Plane lp[2] = {theme::keep_above(clip_bottom), theme::keep_below(clip_bottom - k * (wb.cap + s2 + 34.0f * u))};
    theme::ClipScope sc(lp, k < 1.0f ? 2 : 0);
    draw_letter(f, wb, i, s2, dy + s2, sh2);
    draw_letter(f, wb, i, s1, dy + s1, sh1);
    draw_letter(f, wb, i, 0.0f, dy, tok::paper(a));
  }
}

// Tag: UNLOCKED, BC 800, tracking 0.16em, ink-900 on a paper blade with a hard void shadow; it wipes in
// from its left edge (base, snap) from `delay`.
inline void draw_tag(const Frame& f, const LockupSpec& L, float delay = 0.240f) {
  const float k = f.in_snap(delay, mo::kBase);
  const float a = f.alpha;
  if (k <= 0.0f || a <= 0.001f) return;
  const float u = f.u;
  Type tt = theme::role(*f.fonts, Role::Title, u, L.tag_px);
  tt.font = theme::pick_font(f.fonts->bc800);
  tt.tracking = 0.16f * tt.em;
  TextOpts to;
  to.tracking = tt.tracking;
  const char* tag = "UNLOCKED";
  const float tw = ms::measure_type(tt, tag, to);
  const float tcap = theme::cap_height(tt.font, tt.px);
  const float pad = L.tag_h * 0.5f * u;
  const float x0 = std::round(L.left ? f.g.ux(L.tag_x) : f.g.cx + L.tag_x * u);
  const float y0 = std::round(f.Y(L.tag_top)), y1 = y0 + std::round(L.tag_h * u), mid = (y0 + y1) * 0.5f;
  const float x1 = x0 + std::round(pad + tw + 26.0f * u);
  const Plane wipe = theme::keep_left_of_slant(x0 + (x1 - x0 + 10.0f * u) * k, mid);
  theme::ClipScope sc(&wipe, k < 1.0f ? 1 : 0);
  theme::blade_shadowed(f.dl, ImVec2(x0, y0), ImVec2(x1, y1), tok::paper(a), ImVec2(8.0f * u, 8.0f * u),
                        tok::void_(tok::kHardShadow * a), mid);
  const float tx = std::round(x0 + pad - tcap * 0.5f * theme::kTanSlant);
  theme::draw_text(f.dl, tt, ImVec2(tx, std::round(mid + tcap * 0.5f)), tok::ink900(a), tag, to);
}

// ---- The plate's place (600 x 104u, 520u on 4:3, centred, y 800 to 904) ----
inline void plate_rest(const Frame& f, float* x0, float* y0, float* x1, float* y1) {
  const float w = (f.narrow ? 520.0f : 600.0f) * f.u;
  *x0 = f.g.cx - w * 0.5f;
  *x1 = *x0 + w;
  *y0 = f.Y(800.0f);
  *y1 = f.Y(904.0f);
}

// The port chips' state (draw thread): a chip whose presence changed is paper for 80 ms.
struct ChipState {
  uint8_t mask = 0;
  bool seeded = false;
  float since[4] = {9.0f, 9.0f, 9.0f, 9.0f};
};
inline ChipState& chip_state() { static ChipState s; return s; }

// ---- Band: y 830 to 874, ink-900 92%, wiping in left to right (0 to 180 ms). Left: MELEE UNLOCKED and
// the version; right: the port chips P1 to P4 and the online state ----
inline void draw_band(const Frame& f) {
  const float u = f.u;
  const theme::SwissGrid& g = f.g;
  const float reveal = f.in_snap(0.0f, mo::kBase);
  const float ba = f.alpha;
  if (reveal <= 0.001f || ba <= 0.001f) return;
  const float by0 = f.Y(830.0f), by1 = f.Y(874.0f), bmid = (by0 + by1) * 0.5f;
  const float bx1 = g.pic_min.x + (g.pic_max.x - g.pic_min.x) * reveal;
  const Plane cut = theme::keep_left_of_slant(bx1 + 40.0f * u, bmid);   // the entrance wipe
  theme::ClipScope sc(&cut, reveal < 1.0f ? 1 : 0);
  rect(f.dl, ImVec2(g.pic_min.x, by0 + 6.0f * u), ImVec2(g.pic_max.x, by1 + 6.0f * u), tok::void_(tok::kHardShadow * ba));
  rect(f.dl, ImVec2(g.pic_min.x, by0), ImVec2(g.pic_max.x, by1), tok::ink900(0.92f * ba));
  rect(f.dl, ImVec2(g.pic_min.x, by0), ImVec2(g.pic_max.x, by0 + g.stroke(1.0f)), tok::paper(0.10f * ba));

  const Type mt = theme::role(*f.fonts, Role::MonoL, u, 18.0f);
  TextOpts mo_opts;
  mo_opts.tracking = mt.tracking;
  mo_opts.upper = true;
  const float mcap = theme::cap_height(mt.font, mt.px);
  const float mbase = std::round(bmid + mcap * 0.5f);

  // Left at the margin: "MELEE UNLOCKED" - version
  float lx = std::round(g.safe_x0 + g.menu_margin);
  lx += theme::draw_text(f.dl, mt, ImVec2(lx, mbase), tok::paper(ba), "MELEE UNLOCKED", mo_opts);
  lx += 14.0f * u;
  const float rh = g.stroke(1.0f);
  rect(f.dl, ImVec2(std::round(lx), std::round(bmid - rh * 0.5f)), ImVec2(std::round(lx + 18.0f * u), std::round(bmid - rh * 0.5f) + rh),
       tok::ink500(ba));
  lx += 18.0f * u + 14.0f * u;
  theme::draw_text(f.dl, mt, ImVec2(std::round(lx), mbase), tok::haze(ba), ms::version_str(), mo_opts);

  // Right at the margin: the online state (not signed in reads as a state, not a fault). On 4:3 the
  // words drop for the chips; the diamond stays.
  const MuRedesignedUiSnapshot& snap = *f.snap;
  float rx = std::round(g.safe_x1 - g.menu_margin);
  const bool online = snap.menu_online_connected != 0;
  const bool signed_in = online || snap.menu_online_tag[0] != '\0';
  if (!f.narrow) {
    if (online && snap.menu_online_tag[0] != '\0') {
      char tag_up[48];
      ms::upper_ascii(tag_up, sizeof tag_up, snap.menu_online_tag);
      rx -= ms::measure_type(mt, tag_up, mo_opts);
      theme::draw_text(f.dl, mt, ImVec2(std::round(rx), mbase), tok::haze(ba), tag_up, mo_opts);
      rx -= 22.0f * u;
    }
    const char* state_str = online ? "ONLINE" : (signed_in ? "OFFLINE" : "NOT SIGNED IN");
    rx -= ms::measure_type(mt, state_str, mo_opts);
    theme::draw_text(f.dl, mt, ImVec2(std::round(rx), mbase), online ? tok::paper(ba) : tok::haze(ba), state_str, mo_opts);
  }
  const float dsz = 8.0f * u;
  if (online || signed_in) {
    const ImVec2 dc(std::round(rx - 8.0f * u - dsz * 0.5f), bmid);
    const ImVec2 d[4] = {ImVec2(dc.x, dc.y - dsz * 0.5f), ImVec2(dc.x + dsz * 0.5f, dc.y), ImVec2(dc.x, dc.y + dsz * 0.5f),
                         ImVec2(dc.x - dsz * 0.5f, dc.y)};
    theme::poly_n(f.dl, d, 4, online ? tok::ok(ba) : tok::haze(0.75f * ba));
    rx -= 8.0f * u + dsz;
  }

  // Port chips (round 2 spec 2.2): four slanted blades 46 x 26u, 8u apart; the fourth ends 18u left of
  // the online state. Present: the port's colour, void label; absent: ink-600, haze label. A chip whose
  // presence changed is paper for 80 ms; the port that pressed START is paper for the hold. Not drawn
  // until the game reports the ports (no invented state).
  if (!(snap.title_pad_mask & MU_RUI_TITLE_PADS_VALID)) return;
  ChipState& cs = chip_state();
  const uint8_t mask = snap.title_pad_mask & 0x0Fu;
  if (f.live) {
    if (!cs.seeded) { cs.mask = mask; cs.seeded = true; }
    for (int p = 0; p < 4; ++p) {
      if (((cs.mask ^ mask) >> p) & 1u) cs.since[p] = 0.0f;
      else cs.since[p] += std::max(0.0f, f.dt);
    }
    cs.mask = mask;
  }
  const float cw = 46.0f * u, ch = 26.0f * u, cgap = 8.0f * u;
  float cx1 = rx - 18.0f * u;
  const float cx0 = std::round(cx1 - 4.0f * cw - 3.0f * cgap);
  Type ct = theme::role(*f.fonts, Role::Title, u, 20.0f);
  ct.font = theme::pick_font(f.fonts->bc800);
  ct.tracking = 0.04f * ct.em;
  ct.slant = false;
  TextOpts co;
  co.tracking = ct.tracking;
  const float ccap = theme::cap_height(ct.font, ct.px);
  for (int p = 0; p < 4; ++p) {
    const float x0 = cx0 + p * (cw + cgap);
    const float y0 = std::round(bmid - ch * 0.5f), y1 = y0 + std::round(ch);
    const bool present = (mask >> p) & 1u;
    const bool flash = (f.live && mo::full() && cs.since[p] < mo::kMicro) || (f.pressed && f.visit && f.visit->start_port == p);
    ImU32 fill = present ? theme::port_bright(p, -1, false, ba) : tok::ink600(ba);
    if (flash) fill = tok::paper(ba);
    theme::blade(f.dl, ImVec2(x0, y0), ImVec2(x0 + cw, y1), fill, (y0 + y1) * 0.5f);
    char lab[4] = {'P', (char)('1' + p), 0, 0};
    const float lw = ms::measure_type(ct, lab, co);
    theme::draw_text(f.dl, ct, ImVec2(std::round(x0 + (cw - lw) * 0.5f), std::round((y0 + y1) * 0.5f + ccap * 0.5f)),
                     (present || flash) ? tok::void_(ba) : tok::haze(ba), lab, co);
  }
}

// ---- Runway ticks (round 2 spec 2.2): four slanted blades each side of the plate (three on 4:3),
// 10 x 28u in the band, pitch 24u. The lit tick steps toward the plate every 300 ms; on the press all
// eight are signal. Reduced and Off: static, the nearest lit ----
inline void draw_ticks(const Frame& f) {
  const float u = f.u;
  float px0, py0, px1, py1;
  plate_rest(f, &px0, &py0, &px1, &py1);
  const int n = f.narrow ? 3 : 4;
  const float ty0 = f.Y(838.0f), ty1 = f.Y(866.0f), tmid = (ty0 + ty1) * 0.5f;
  const int step = (f.live && mo::full()) ? ((int)std::floor(std::max(0.0f, f.age) / 0.3f)) % n : -1;
  for (int side = 0; side < 2; ++side) {
    for (int i = 0; i < n; ++i) {
      const float x = side == 0 ? px0 - 44.0f * u - 24.0f * u * i : px1 + 34.0f * u + 24.0f * u * i;
      float a = f.alpha;
      if (f.live && mo::full()) a *= mo::clamp01((f.age - (0.180f + 0.024f * (n - 1 - i))) / 0.060f);
      if (a <= 0.001f) continue;
      ImU32 col = tok::ink500(a);
      if (f.pressed) col = tok::signal(a);
      else if (step < 0) col = i == 0 ? tok::signal(a) : tok::ink500(a);
      else if ((n - 1 - i) == step) col = tok::signal(a);
      else if ((n - 1 - i) == (step + n - 1) % n) col = tok::signal_deep(a);
      theme::blade(f.dl, ImVec2(std::round(x), ty0), ImVec2(std::round(x + 10.0f * u), ty1), col, tmid);
    }
  }
}

// ---- Hint: (F1) PC SETTINGS, LabelL 18u mist at (64, 944 centre). No legal line on screen. ----
#ifdef __APPLE__
inline constexpr auto kSettingsKey = "Esc";
inline constexpr auto kSettingsLabel = "SETTINGS";
#else
inline constexpr auto kSettingsKey = "F1";
inline constexpr auto kSettingsLabel = "PC SETTINGS";
#endif
inline void draw_hint(const Frame& f) {
  float a = f.in(0.300f, mo::kMicro) * f.alpha;
  const float u = f.u;
  const float hx0 = std::round(f.g.safe_x0 + f.g.menu_margin);
  if (!f.live && f.edge_x > hx0 - 200.0f * u) a = 0.0f;   // the key glyph is not plane-clipped: it goes with the edge
  if (a <= 0.001f) return;
  const float cy = std::round(f.Y(944.0f));
  float hx = hx0;
  hx += theme::draw_glyph(f.dl, *f.fonts, Glyph::Key, ImVec2(hx, cy), u, a, kSettingsKey) + 10.0f * u;
  const Type lt = theme::role(*f.fonts, Role::LabelL, u, 18.0f);
  TextOpts lo;
  lo.tracking = lt.tracking;
  lo.upper = true;
  const float lcap = theme::cap_height(lt.font, lt.px);
  theme::draw_text(f.dl, lt, ImVec2(std::round(hx), std::round(cy + lcap * 0.5f)), tok::mist(a), kSettingsLabel, lo);
}

// ---- Signal plate: PRESS START in BC 800 68u. Entrance: scales X from 20% (base, snap, 40 ms late),
// at full opacity from frame 0. Idle: the sheen 260 ms after each beat. START: paper at 1.06 for the
// hold, then back to signal while it flies to the menu's selected row (whose words turn signal-ink
// where the plate covers them, DIRECTION 4.7) ----
inline void draw_plate(const Frame& f, const MenuRowDraw* dest, ImVec2* rest_min, ImVec2* rest_max, ImVec2* now_min,
                       ImVec2* now_max) {
  const float u = f.u;
  float rx0, ry0, rx1, ry1;
  plate_rest(f, &rx0, &ry0, &rx1, &ry1);
  const float plate_w = rx1 - rx0;
  if (rest_min) *rest_min = ImVec2(rx0, ry0);
  if (rest_max) *rest_max = ImVec2(rx1, ry1);
  float plate_a = f.live ? 1.0f : f.alpha;
  if (plate_a <= 0.001f) return;
  float px0 = rx0, py0 = ry0, px1 = rx1, py1 = ry1;
  float text_a = 1.0f, recolour = 0.0f, fly = 0.0f;
  float sheen_t = -1.0f;
  if (f.live) {
    const mo::Entrance plate_e = mo::enter_value(f.age, mo::kBase, mo::kSnap, 0.04f);
    px1 = px0 + plate_w * (mo::full() ? std::max(0.20f, plate_e.t) : 1.0f);
    const float b = beat(f);
    if (b >= kSheenDelay && b < kSheenDelay + kSheenDur) sheen_t = mo::swift((b - kSheenDelay) / kSheenDur);
  } else if (mo::full()) {
    const float press_scale = 1.0f + 0.06f * mo::punch(mo::clamp01(f.exit / mo::kFast));
    fly = mo::swift(mo::clamp01((f.exit - kExitPress) / kExitFly));
    const float early = mo::clamp01((f.exit - kExitPress) / mo::kMicro);
    text_a = 1.0f - early;
    recolour = early;
    const float cx = (px0 + px1) * 0.5f, cy = (py0 + py1) * 0.5f;
    const float hw = plate_w * 0.5f * press_scale, hh = (py1 - py0) * 0.5f * press_scale;
    ImVec2 a0(cx - hw, cy - hh), a1(cx + hw, cy + hh);
    if (dest && dest->valid && fly > 0.0f) {
      a0 = ImVec2(a0.x + (dest->plate_min.x - a0.x) * fly, a0.y + (dest->plate_min.y - a0.y) * fly);
      a1 = ImVec2(a1.x + (dest->plate_max.x - a1.x) * fly, a1.y + (dest->plate_max.y - a1.y) * fly);
    }
    px0 = a0.x; py0 = a0.y; px1 = a1.x; py1 = a1.y;
  }
  const float pmid = (py0 + py1) * 0.5f;
  if (now_min) *now_min = ImVec2(px0, py0);
  if (now_max) *now_max = ImVec2(px1, py1);
  ms::PlateLook look;
  look.sheen_w_u = 56.0f;
  look.sheen_alpha = 0.55f;
  if (f.pressed) {
    look.fill = theme::lerp_color(tok::paper(), tok::signal(), recolour);
    look.shadow = theme::lerp_color(tok::signal(), tok::signal_deep(), recolour);
  }
  ms::draw_signal_plate(f.dl, px0, py0, px1, py1, u, plate_a, sheen_t, look);

  const Plane pclip[4] = {
    theme::keep_below(py0), theme::keep_above(py1),
    theme::keep_right_of_slant(px0, pmid), theme::keep_left_of_slant(px1, pmid),
  };
  if (text_a > 0.001f) {
    theme::ClipScope sc(pclip, 4);
    Type pt = theme::role(*f.fonts, Role::DisplayL, u, f.narrow ? 60.0f : 68.0f);
    pt.tracking = 0.06f * pt.em;
    TextOpts po;
    po.tracking = pt.tracking;
    po.upper = true;
    // A keyboard player has no Start button: the prompt names the bound key.
    char cta[48];
    if (f.start_key && f.start_key[0]) std::snprintf(cta, sizeof cta, "PRESS %s", f.start_key);
    else std::snprintf(cta, sizeof cta, "PRESS START");
    char fitted[48];
    Type pf = pt;
    pf.px = theme::fit_text(pt, cta, po, plate_w - 30.0f * u - 72.0f * u, fitted, sizeof fitted, 0.7f);
    TextOpts pfo = po;
    pfo.tracking = po.tracking * pf.px / pt.px;
    const float tw = ms::measure_type(pf, fitted, pfo);
    const float cap = theme::cap_height(pf.font, pf.px);
    const float text_cx = px0 + (px1 - px0 - 30.0f * u) * 0.5f;
    const float tx = std::round(text_cx - tw * 0.5f - cap * 0.5f * theme::kTanSlant);
    const float ty = std::round(pmid + cap * 0.5f);
    theme::draw_text(f.dl, pf, ImVec2(tx, ty), tok::signal_ink(text_a * plate_a), fitted, pfo);
  }
  if (!f.live && f.pressed && dest && dest->valid && fly > 0.0f) {
    theme::ClipScope sc(pclip, 4);
    TextOpts io;
    io.tracking = dest->idx_type.tracking;
    io.tabular = true;
    theme::draw_text(f.dl, dest->idx_type, dest->idx_pos, tok::signal_ink(), dest->idx, io);
    TextOpts no;
    no.tracking = dest->name_type.tracking;
    theme::draw_text(f.dl, dest->name_type, dest->name_pos, tok::signal_ink(), dest->name, no);
  }
}

// ---- The exit's wipe ----
// The void blade's leading edge at mid height, exactly as ms::draw_screen_sweep draws it with the
// title's hold and duration (redesigned_ui.cpp), so the title is erased by the blade's own edge.
inline float exit_edge_x(ImVec2 pic_min, ImVec2 pic_max, float exit) {
  const float p = mo::clamp01((exit - kExitPress) / std::max(0.001f, kExitFly));
  const float h = pic_max.y - pic_min.y;
  const float lean = h * 0.5f * theme::kTanSlant + 40.0f;
  const float w = (pic_max.x - pic_min.x) + 2.0f * lean;
  return pic_min.x - lean + w * mo::snap(p);
}
constexpr float kEdgeStripe = 22.0f, kEdgeHair = 5.0f;   // the edge's signal stripe and paper hairline (u)
// The blade's leading edge carries a 22u signal stripe with a 5u paper hairline on its right side.
inline void draw_exit_edge(const Frame& f) {
  if (f.live || !mo::full() || f.exit < kExitPress || f.exit >= kExitTotal) return;
  const float u = f.u;
  const float mid = (f.pic_min.y + f.pic_max.y) * 0.5f;
  theme::blade(f.dl, ImVec2(f.edge_x, f.pic_min.y), ImVec2(f.edge_x + kEdgeStripe * u, f.pic_max.y), tok::signal(), mid);
  theme::blade(f.dl, ImVec2(f.edge_x + kEdgeStripe * u, f.pic_min.y),
               ImVec2(f.edge_x + (kEdgeStripe + kEdgeHair) * u, f.pic_max.y), tok::paper(), mid);
}

// Only the main menu's own plate is skipped while this holds (the title's plate is on its way there).
inline bool plate_in_flight(const MenuAnimState& anim) {
  return mo::full() && anim.title_exit_age < kExitTotal && anim.ms_row.valid;
}

// Gutters (title audit 6.1 item 3): where the window is wider or taller than the picture (Auto aspect,
// 4:3 on a wide window), the window around the picture is ink-900 with the menus' grid, and a 1u
// ink-500 line marks each picture edge, instead of pure black.
inline void draw_gutters(ImDrawList* dl, ImVec2 win_min, ImVec2 win_max, ImVec2 pic_min, ImVec2 pic_max) {
  const bool wider = pic_min.x > win_min.x + 0.5f || pic_max.x < win_max.x - 0.5f;
  const bool taller = pic_min.y > win_min.y + 0.5f || pic_max.y < win_max.y - 0.5f;
  if (!wider && !taller) return;
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float w = std::max(1.0f, g.u);
  dl->PushClipRect(win_min, win_max, false);
  const ImVec2 pieces[4][2] = {
    {win_min, ImVec2(pic_min.x, win_max.y)},
    {ImVec2(pic_max.x, win_min.y), win_max},
    {ImVec2(pic_min.x, win_min.y), ImVec2(pic_max.x, pic_min.y)},
    {ImVec2(pic_min.x, pic_max.y), ImVec2(pic_max.x, win_max.y)},
  };
  for (const auto& p : pieces) {
    if (p[1].x - p[0].x < 0.5f || p[1].y - p[0].y < 0.5f) continue;
    dl->AddRectFilled(p[0], p[1], tok::ink900());
    theme::blueprint_grid(dl, p[0], p[1], g.pic_min, g.u, 0.55f);
  }
  const ImU32 edge = tok::ink500();
  if (pic_min.x > win_min.x + 0.5f) dl->AddRectFilled(ImVec2(pic_min.x - w, pic_min.y), ImVec2(pic_min.x, pic_max.y), edge);
  if (pic_max.x < win_max.x - 0.5f) dl->AddRectFilled(ImVec2(pic_max.x, pic_min.y), ImVec2(pic_max.x + w, pic_max.y), edge);
  if (pic_min.y > win_min.y + 0.5f) dl->AddRectFilled(ImVec2(pic_min.x, pic_min.y - w), ImVec2(pic_max.x, pic_min.y), edge);
  if (pic_max.y < win_max.y - 0.5f) dl->AddRectFilled(ImVec2(pic_min.x, pic_max.y), ImVec2(pic_max.x, pic_max.y + w), edge);
  dl->PopClipRect();
}

// ---- What one screen adds (title round 3 audit, section 5: "a new title screen may change only
// these rows") ----
struct ScreenDef {
  Screen id = Screen::B;
  LockupSpec (*lockup)(bool narrow) = nullptr;
  void (*background)(Frame&) = nullptr;   // over the grade's scrim and wash, under its grid (live only)
  void (*art)(Frame&) = nullptr;          // in front of the grade, behind the lockup (live and exit)
  void (*word)(Frame&, const LockupSpec&) = nullptr;   // the wordmark (null: the flat one with the rise)
  void (*front)(Frame&) = nullptr;        // over the band (A's shards on START)
  bool (*ready)(TitleVisit&) = nullptr;   // the visit's first picture is in (null: always ready)
  void (*warm)(const TitleVisit&) = nullptr;   // asks for the visit's art ahead of its first frame
  float tag_delay = 0.240f;
};

}  // namespace title
