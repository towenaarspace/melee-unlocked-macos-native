// Main Stage Title Screen (6.2), Main Menu & Submenus (6.3), Online Menu (6.4),
// Character Select & Online CSS (6.5-6.6), Stage Select & Loading Band (6.7, 6.1).
// Pure Main Stage tokens, blades, sheared/outlined/tabular typography, and motion curves
// (zero legacy_theme.inl dependencies). Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "online_identity.h"

namespace gx::redesigned::menus {

// The live 3D fighter in door 1 on the last drawn select frame (live-3d.md; test and budget line only).
struct LiveDoorDebug {
  bool shown = false;              // the model, not the portrait, was drawn
  int kind = -1;                   // the door's fighter in the snapshot
  int state = 0;                   // snapshot live_state
  uint32_t age = ~0u;              // the view's age in game frames
  int view_kind = -1;              // the fighter the view's tag says it shows
  int view_seq = -1;               // the sequence byte of the view's tag
  int anim = -1;                   // snapshot live_anim: 1 playing, 0 a still model
  uint64_t texture = 0;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // the model rectangle, screen pixels (whole numbers)
};
inline LiveDoorDebug& live_door_debug() { static LiveDoorDebug d; return d; }

// The game's corner (shim/mu_live3d.c L3_W x L3_H): the view keeps its shape.
constexpr float kLiveAspect = 320.0f / 400.0f;

// The model rectangle for a portrait rectangle: the view at its own shape, as large as fits, standing
// on the rectangle's bottom edge, centred. Snapped to whole screen pixels at scale fb (live-3d.md 3.1 C).
inline void live_rect(ImVec2 a, ImVec2 b, float fb, ImVec2* out_a, ImVec2* out_b, int px[4]) {
  fb = fb > 0.0f ? fb : 1.0f;
  const float ax = a.x * fb, ay = a.y * fb, bx = b.x * fb, by = b.y * fb;
  const float rw = bx - ax, rh = by - ay;
  float w = rw, h = rh;
  if (rw / std::max(rh, 1.0f) > kLiveAspect) w = rh * kLiveAspect;
  else h = rw / kLiveAspect;
  (void)ay;
  const int x0 = (int)std::floor(ax + (rw - w) * 0.5f);
  const int y1 = (int)std::floor(by);
  const int iw = std::max(0, (int)std::floor(w)), ih = std::max(0, (int)std::floor(h));
  px[0] = x0; px[1] = y1 - ih; px[2] = x0 + iw; px[3] = y1;
  *out_a = ImVec2((float)px[0] / fb, (float)px[1] / fb);
  *out_b = ImVec2((float)px[2] / fb, (float)px[3] / fb);
}

// When the door shows the live view rather than the portrait (live-3d.md 3.1 C and 7.4).
inline bool live_view_current(bool locked, const MuRuiCssLive& lv, int char_kind, int costume,
                              const gx::live_view::View& view, bool have) {
  return locked && have && view.texture != 0 && lv.live_state == MU_RUI_LIVE_READY && lv.live_kind == char_kind &&
         lv.live_costume == costume && view.kind == char_kind && view.costume == costume &&
         view.seq == (uint8_t)lv.live_seq && (lv.live_anim == 0 || view.age <= 2);
}

// The main menu's selected row as it was last drawn: where the selection plate rests and the row's
// words, so the title's START exit (DIRECTION 6.2) can land its plate there and ink the words it covers.
struct MenuRowDraw {
  bool valid = false;
  ImVec2 plate_min{}, plate_max{};   // the plate's resting blade (layout space, sheared about its middle)
  theme::Type idx_type{}, name_type{};
  ImVec2 idx_pos{}, name_pos{};      // baselines
  char idx[8] = {};
  char name[44] = {};
};

// One visit of the start screen (title_pick.inl): the screen and its picks, chosen before the visit
// and kept for its START exit, which runs on the screen that was shown even if the next pick is made.
struct TitleVisit {
  uint8_t screen = 1;                 // title::Screen (1: B)
  int8_t fighter[3] = {-1, -1, -1};   // C4a, C5a: the fighters in the order they show (CharacterKind)
  int8_t tile[8] = {};                // D: the cursor's tiles (character select order)
  int8_t stage[3] = {-1, -1, -1};     // E: the stages in the order they show (stage icon)
  int shown = 0;                      // C4a, C5a, E: the fighter or stage on screen
  int prev = 0;                       // the one before the last change
  int considered = 0;                 // the last change slot looked at (a late picture skips its slot)
  float change_at = -10.0f;           // the visit's age at the last change
  int start_port = -1;                // the port that pressed START (the exit lights its chip)
};

struct MenuAnimState {
  // Main Stage Title Screen (DIRECTION 6.2)
  float title_age = 10.0f;
  bool title_active = false;
  TitleVisit title_visit{};
  // START exit: the title's last state rides over the main menu's first frames (6.2 / title audit 6.3).
  float title_exit_age = 10.0f;     // seconds since the main menu replaced the title (10: no exit)
  ImVec2 title_plate_min{}, title_plate_max{};   // the plate's resting rect on the title's last frame
  ImVec2 title_exit_plate_min{}, title_exit_plate_max{};   // the exit's plate as last drawn
  bool title_exit_drawn = false;    // the exit drew on the last frame (tests)
  MenuRowDraw ms_row{};             // the main menu's selected row, written by draw_main_menu

  // Main Stage Main Menu, Submenus & Online Menu (DIRECTION 6.3, 6.4)
  bool menu_active = false;
  int ms_menu_kind = -1;
  int ms_online_page = -1;
  int ms_sel_item = -1;
  float ms_enter_age = 10.0f;
  float ms_page_age = 10.0f;
  float ms_sel_age = 10.0f;
  float ms_opp_age = 10.0f;
  bool ms_opp_found = false;
  motion::Spring ms_plate_row;
  motion::Spring ms_mm_height;

  // Main Stage Character Select Screen & Online CSS (DIRECTION 6.5, 6.6)
  bool css_active = false;
  float css_enter_age = 10.0f;
  float css_ready_age = 10.0f;
  bool css_was_ready = false;
  uint8_t css_last_locked[4] = {};
  float css_lock_flash_age[4] = {10.0f, 10.0f, 10.0f, 10.0f};
  // Online CSS 700ms rating roll & chat feed (DIRECTION 6.6)
  float css_rating_from = 0.0f;
  float css_rating_to = 0.0f;
  float css_rating_roll_age = 10.0f;
  bool css_rating_init = false;
  char css_last_chat[64] = {};
  struct ChatEntry {
    char text[64] = {};
    int port = 0;
    float age = 10.0f;
  };
  ChatEntry css_chat_log[3]{};
  int css_chat_count = 0;

  // Main Stage Stage Select Screen & Loading Band (DIRECTION 6.7, 6.1)
  bool sss_active = false;
  float sss_enter_age = 10.0f;
  int sss_last_hovered = -1;
  float sss_schem_age = 10.0f;
  float sss_random_cycle_age = 0.0f;
  uint32_t sss_last_struck_mask = 0;
  float sss_strike_age[30] = {};
  bool sss_was_loading = false;
  float sss_confirm_age = 10.0f;
  int sss_confirmed_icon = -1;
  bool loading_active = false;
  float loading_age = 10.0f;
};

// ============================================================================================
// MAIN STAGE SHARED PRIMITIVES, MENUS, ONLINE, CSS, SSS & LOADING (DIRECTION.md 6.1-6.7)
// ============================================================================================
namespace ms {

namespace mo = gx::redesigned::motion;
using theme::Affine;
using theme::Glyph;
using theme::Role;
using theme::TextOpts;
using theme::Type;
namespace tok = theme::tok;

constexpr float kPi = 3.14159265f;
constexpr float kCos58 = 0.52991926f;
constexpr float kSin58 = 0.84804810f;

#ifdef MELEE_PORT_VERSION
inline const char* version_str() { return "V" MELEE_PORT_VERSION; }
#else
inline const char* version_str() { return "V1.0.30"; }
#endif

inline void upper_ascii(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  size_t i = 0;
  for (; src && src[i] && i + 1 < cap; ++i) {
    const unsigned char c = (unsigned char)src[i];
    dst[i] = (c < 0x80u) ? (char)std::toupper(c) : (char)c;
  }
  dst[i] = '\0';
}

inline void trim_copy(char* dst, size_t cap, const char* start, const char* end) {
  if (!dst || cap == 0) return;
  while (start < end && (*start == ' ' || *start == '\t')) ++start;
  while (end > start && (*(end - 1) == ' ' || *(end - 1) == '\t')) --end;
  const size_t n = std::min<size_t>((size_t)(end - start), cap - 1);
  if (n > 0) std::memcpy(dst, start, n);
  dst[n] = '\0';
}

inline bool contains_ci(const char* haystack, const char* needle) {
  if (!haystack || !needle || !*needle) return false;
  for (const char* p = haystack; *p; ++p) {
    const char* a = p;
    const char* b = needle;
    while (*a && *b) {
      char ca = *a, cb = *b;
      if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
      if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
      if (ca != cb) break;
      ++a;
      ++b;
    }
    if (!*b) return true;
  }
  return false;
}

inline float measure_type(const Type& t, const char* text, TextOpts o = {}) {
  if (o.tracking == 0.0f) o.tracking = t.tracking;
  return theme::text_width(t.font, t.px, text, o);
}

// Draws upright word-wrapped text using Main Stage Type metrics; returns total height used.
inline float draw_wrapped_text(ImDrawList* dl, const Type& t, ImVec2 top_left, float max_w,
                               float line_h, int max_lines, ImU32 col, const char* text) {
  if (!text || !*text || max_w <= 8.0f || max_lines <= 0 || theme::alpha_of(col) <= 0.0f) return 0.0f;
  TextOpts o;
  o.tracking = t.tracking;
  const float asc = theme::ascent(t.font, t.px);
  const char* p = text;
  int lines = 0;
  char line[160];
  while (*p && lines < max_lines) {
    while (*p == ' ') ++p;
    if (!*p) break;
    size_t len = 0;
    line[0] = '\0';
    const char* word_start = p;
    bool placed_any = false;
    while (*p) {
      if (*p == '\n') {
        ++p;
        break;
      }
      while (*p == ' ') ++p;
      if (!*p || *p == '\n') break;
      word_start = p;
      while (*p && *p != ' ' && *p != '\n') ++p;
      const size_t wlen = (size_t)(p - word_start);
      char trial[160];
      size_t tlen = len;
      if (tlen > 0 && tlen + 1 < sizeof trial) {
        std::memcpy(trial, line, tlen);
        trial[tlen++] = ' ';
      } else if (tlen > 0) {
        std::memcpy(trial, line, tlen);
      }
      const size_t copy_n = std::min<size_t>(wlen, sizeof(trial) - 1 - tlen);
      if (copy_n > 0) std::memcpy(trial + tlen, word_start, copy_n);
      tlen += copy_n;
      trial[tlen] = '\0';
      if (placed_any && measure_type(t, trial, o) > max_w) {
        p = word_start;
        break;
      }
      std::memcpy(line, trial, tlen + 1);
      len = tlen;
      placed_any = true;
      if (len + 2 >= sizeof line) break;
    }
    if (len > 0) {
      // Ellipsize final line only if text remains beyond max_lines.
      if (lines + 1 == max_lines && *p != '\0') {
        while (len > 3) {
          char el[160];
          const size_t k = std::min<size_t>(len, sizeof(el) - 4);
          std::memcpy(el, line, k);
          std::memcpy(el + k, "...", 4);
          if (measure_type(t, el, o) <= max_w) {
            std::memcpy(line, el, k + 4);
            break;
          }
          --len;
        }
      }
      const float base_y = std::round(top_left.y + (float)lines * line_h + asc);
      if (dl) theme::draw_text(dl, t, ImVec2(std::round(top_left.x), base_y), col, line, o);
      ++lines;
    }
  }
  return (float)lines * line_h;
}

// Smooth 2-ring radial backdrop spotlight (DIRECTION Principle 7: gradients allowed in backdrops).
// The two rings alone (no base fill), for a wash laid over something else (the title's tunnel): centre
// `col_in`, the 54% ring `col_mid`, the ellipse's edge `col_edge`. 73 vertices.
inline void draw_radial_wash(ImDrawList* dl, ImVec2 center, float rx, float ry,
                             ImU32 col_in, ImU32 col_mid, ImU32 col_edge) {
  constexpr int kSegs = 36;
  const int vtx_count = 1 + 2 * kSegs;
  const int idx_count = kSegs * 9;
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve(idx_count, vtx_count);
  const ImDrawIdx c_idx = (ImDrawIdx)dl->_VtxCurrentIdx;
  dl->PrimWriteVtx(center, uv, col_in);
  for (int i = 0; i < kSegs; ++i) {
    const float a = (float)i * (2.0f * kPi / (float)kSegs);
    const float ca = std::cos(a), sa = std::sin(a);
    dl->PrimWriteVtx(ImVec2(center.x + ca * rx * 0.54f, center.y + sa * ry * 0.54f), uv, col_mid);
  }
  for (int i = 0; i < kSegs; ++i) {
    const float a = (float)i * (2.0f * kPi / (float)kSegs);
    const float ca = std::cos(a), sa = std::sin(a);
    dl->PrimWriteVtx(ImVec2(center.x + ca * rx, center.y + sa * ry), uv, col_edge);
  }
  const ImDrawIdx r1 = (ImDrawIdx)(c_idx + 1);
  const ImDrawIdx r2 = (ImDrawIdx)(c_idx + 1 + kSegs);
  for (int i = 0; i < kSegs; ++i) {
    const int next = (i + 1) % kSegs;
    dl->PrimWriteIdx(c_idx); dl->PrimWriteIdx((ImDrawIdx)(r1 + i)); dl->PrimWriteIdx((ImDrawIdx)(r1 + next));
    dl->PrimWriteIdx((ImDrawIdx)(r1 + i)); dl->PrimWriteIdx((ImDrawIdx)(r2 + i)); dl->PrimWriteIdx((ImDrawIdx)(r2 + next));
    dl->PrimWriteIdx((ImDrawIdx)(r1 + i)); dl->PrimWriteIdx((ImDrawIdx)(r2 + next)); dl->PrimWriteIdx((ImDrawIdx)(r1 + next));
  }
}

inline void draw_radial_backdrop(ImDrawList* dl, ImVec2 pic_min, ImVec2 pic_max,
                                 ImVec2 center, float rx, float ry,
                                 ImU32 col_in, ImU32 col_mid, ImU32 col_base) {
  dl->AddRectFilled(pic_min, pic_max, col_base);
  draw_radial_wash(dl, center, rx, ry, col_in, col_mid, theme::with_alpha(col_base, 0.0f));
}

// Subtle 4-edge framing vignette (matches .vignette in _system.css).
inline void draw_vignette(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float sx = w * 0.16f, sy = h * 0.16f;
  const ImU32 dark = tok::void_(0.48f);
  const ImU32 clear = tok::void_(0.0f);
  dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + sy), dark, dark, clear, clear);
  dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - sy), p1, clear, clear, dark, dark);
  dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + sx, p1.y), dark, clear, clear, dark);
  dl->AddRectFilledMultiColor(ImVec2(p1.x - sx, p0.y), p1, clear, dark, dark, clear);
}

// The iconic Main Stage signal plate (6.2 Title, 6.3 Main Menu, 6.4 Online Menu):
// signal yellow blade, (10, 10) signal-deep hard shadow, two signal-ink vertical bars at right,
// optional clipped sheen sweep along the slant. The sheen passes under the bars (and under any text
// drawn afterwards), so it never washes them out. `fill` / `shadow` recolour the blade (0: signal and
// signal-deep), and `bars` = false leaves the bars off.
struct PlateLook {
  ImU32 fill = 0, shadow = 0;
  float shadow_u = 10.0f;
  float sheen_w_u = 40.0f, sheen_alpha = 0.35f;
  bool bars = true;
};
inline void draw_signal_plate(ImDrawList* dl, float x0, float y0, float x1, float y1,
                              float u, float alpha, float sheen_t = -1.0f, const PlateLook& look = {}) {
  if (alpha <= 0.0f || x1 <= x0 || y1 <= y0) return;
  const float mid = (y0 + y1) * 0.5f;
  const ImVec2 sh(look.shadow_u * u, look.shadow_u * u);
  theme::blade_shadowed(dl, ImVec2(x0, y0), ImVec2(x1, y1),
                        look.fill ? theme::mul_alpha(look.fill, alpha) : tok::signal(alpha), sh,
                        look.shadow ? theme::mul_alpha(look.shadow, alpha) : tok::signal_deep(alpha), mid);
  // Optional idle sheen bar clipped strictly to the plate's slanted edges (6.2).
  if (sheen_t >= 0.0f && sheen_t <= 1.0f) {
    const theme::Plane clip[4] = {
      theme::keep_below(y0),
      theme::keep_above(y1),
      theme::keep_right_of_slant(x0, mid),
      theme::keep_left_of_slant(x1, mid),
    };
    theme::ClipScope sc(clip, 4);
    const float bar_w = look.sheen_w_u * u;
    const float sx = (x0 - bar_w - 20.0f * u) + ((x1 - x0) + bar_w * 2.0f + 40.0f * u) * sheen_t;
    theme::blade(dl, ImVec2(sx, y0), ImVec2(sx + bar_w, y1), tok::paper(look.sheen_alpha * alpha), mid);
  }
  // Two vertical signal-ink bars near the right end (4u at right-46u, 10u at right-32u).
  if (look.bars && x1 - x0 > 64.0f * u) {
    theme::blade(dl, ImVec2(x1 - 46.0f * u, y0), ImVec2(x1 - 42.0f * u, y1), tok::signal_ink(alpha), mid);
    theme::blade(dl, ImVec2(x1 - 32.0f * u, y0), ImVec2(x1 - 22.0f * u, y1), tok::signal_ink(alpha), mid);
  }
}

// Top chrome for menu-class screens: breadcrumb left, online status + tag + version right.
inline void draw_top_chrome(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g,
                            const MuRedesignedUiSnapshot& snap, const char* breadcrumb,
                            const char* tag_override, bool show_tag_on_narrow, bool hide_tag = false) {
  const float u = g.u;
  const Type mt = theme::role(f, Role::Mono, u);
  TextOpts mo_opts;
  mo_opts.tracking = mt.tracking;
  mo_opts.upper = true;
  const float cap = theme::cap_height(mt.font, mt.px);
  const float base_y = std::round(g.uy(44.0f) + cap);
  const float mid_y = std::round(base_y - cap * 0.5f);
  const float rule_w = 18.0f * u, rule_h = g.stroke(1.0f), gap = 14.0f * u;

  // Left: MELEE UNLOCKED: [path segments...]
  float x = std::round(g.safe_x0 + g.menu_margin);
  x += theme::draw_text(dl, mt, ImVec2(x, base_y), tok::paper(), "MELEE UNLOCKED", mo_opts);
  if (breadcrumb && *breadcrumb) {
    const char* p = breadcrumb;
    while (*p) {
      const char* seg_start = p;
      while (*p && *p != '/') ++p;
      char seg[40];
      trim_copy(seg, sizeof seg, seg_start, p);
      if (*p == '/') ++p;
      if (!seg[0]) continue;
      x += gap;
      dl->AddRectFilled(ImVec2(std::round(x), std::round(mid_y - rule_h * 0.5f)),
                        ImVec2(std::round(x + rule_w), std::round(mid_y + rule_h * 0.5f)), tok::ink500());
      x += rule_w + gap;
      x += theme::draw_text(dl, mt, ImVec2(std::round(x), base_y), tok::haze(), seg, mo_opts);
    }
  }

  // Right: [diamond] ONLINE/OFFLINE   TAG   V1.0.30
  float rx = std::round(g.safe_x1 - g.menu_margin);
  const float item_gap = 22.0f * u;
  const char* ver = version_str();
  const float ver_w = measure_type(mt, ver, mo_opts);
  rx -= ver_w;
  theme::draw_text(dl, mt, ImVec2(std::round(rx), base_y), tok::haze(), ver, mo_opts);

  const char* tag = (tag_override && tag_override[0]) ? tag_override : snap.menu_online_tag;
  if (!hide_tag && tag && tag[0] && (!g.is_narrow || show_tag_on_narrow)) {
    char clean_tag[36];
    upper_ascii(clean_tag, sizeof clean_tag, tag);
    const float tw = measure_type(mt, clean_tag, mo_opts);
    rx -= item_gap + tw;
    theme::draw_text(dl, mt, ImVec2(std::round(rx), base_y), tok::haze(), clean_tag, mo_opts);
  }

  const bool online = (snap.menu_online_connected != 0);
  const char* st_word = online ? "ONLINE" : "OFFLINE";
  const float sw = measure_type(mt, st_word, mo_opts);
  rx -= item_gap + sw;
  theme::draw_text(dl, mt, ImVec2(std::round(rx), base_y), tok::haze(), st_word, mo_opts);
  const float dsz = 8.0f * u;
  const ImVec2 dc(std::round(rx - 8.0f * u - dsz * 0.5f), mid_y);
  if (online) theme::diamond(dl, dc, dsz, tok::ok());
  else theme::diamond_outline(dl, dc, dsz, tok::haze(0.75f), g.stroke(1.5f));
}

struct FooterPrompt {
  Glyph g1 = Glyph::A;
  bool has_g2 = false;
  Glyph g2 = Glyph::R;
  const char* key_text = nullptr;
  const char* label = nullptr;
  float alpha = 1.0f;
};

inline void draw_footer_bar(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g,
                            const FooterPrompt* prompts, int count, const char* right_mono) {
  const float u = g.u;
  const float x0 = g.safe_x0 + g.menu_margin;
  const float x1 = g.safe_x1 - g.menu_margin;
  const float rule_y = std::round(g.uy(1004.0f));
  dl->AddRectFilled(ImVec2(x0, rule_y), ImVec2(x1, rule_y + g.stroke(1.0f)), tok::paper(0.14f));

  const float cy = std::round(g.uy(1028.0f));
  const Type lt = theme::role(f, Role::Label, u, 16.0f);
  TextOpts lo;
  lo.tracking = lt.tracking;
  lo.upper = true;
  const float lcap = theme::cap_height(lt.font, lt.px);
  float x = x0;
  for (int i = 0; i < count; ++i) {
    const FooterPrompt& p = prompts[i];
    if (!p.label || !*p.label) continue;
    const float a = p.alpha;
    x += theme::draw_glyph(dl, f, p.g1, ImVec2(x, cy), u, a, p.key_text);
    if (p.has_g2) {
      x += 6.0f * u;
      x += theme::draw_glyph(dl, f, p.g2, ImVec2(x, cy), u, a);
    }
    x += 10.0f * u;
    x += theme::draw_text(dl, lt, ImVec2(std::round(x), std::round(cy + lcap * 0.5f)),
                          tok::mist(a), p.label, lo);
    x += 28.0f * u;
  }

  if (right_mono && *right_mono) {
    const Type mt = theme::role(f, Role::Mono, u);
    TextOpts mo_opts;
    mo_opts.tracking = mt.tracking;
    mo_opts.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float rw = measure_type(mt, right_mono, mo_opts);
    if (x1 - rw > x + 16.0f * u) {
      theme::draw_text(dl, mt, ImVec2(std::round(x1 - rw), std::round(cy + mcap * 0.5f)),
                       tok::haze(), right_mono, mo_opts);
    }
  }
}

// ============================================================================================
// Perspective Floor (DIRECTION 3.6, menu tree only)
// ============================================================================================
inline ImVec2 project_floor(const theme::SwissGrid& g, float x_f, float z_f) {
  constexpr float kPersp = 700.0f;
  const float depth = z_f * kSin58;
  const float sc = kPersp / std::max(60.0f, kPersp + depth);
  return ImVec2(g.cx + x_f * sc * g.u, g.pic_max.y - (z_f * kCos58 * sc) * g.u);
}

inline void draw_perspective_floor(ImDrawList* dl, const theme::SwissGrid& g, float t) {
  const float z_drift = mo::full() ? std::fmod(std::max(0.0f, t) * 9.0f, 128.0f) : 0.0f;
  const float z_max = 352.0f;   // 82% of 430u plane height
  const float w_line = std::max(1.0f, 1.5f * g.u);
  // Longitudinal lines (every 128u across -1536..+1536) in 3 fading segments.
  static constexpr float kZStops[4] = {0.0f, 118.0f, 236.0f, 352.0f};
  static constexpr float kSegAlpha[3] = {0.32f, 0.20f, 0.09f};
  for (int ix = -12; ix <= 12; ++ix) {
    const float xf = (float)ix * 128.0f;
    for (int s = 0; s < 3; ++s) {
      const ImVec2 a = project_floor(g, xf, kZStops[s]);
      const ImVec2 b = project_floor(g, xf, kZStops[s + 1]);
      dl->AddLine(a, b, tok::blueprint(kSegAlpha[s]), w_line);
    }
  }
  // Transverse lines drifting toward the viewer (z decreasing).
  for (float z = 46.0f - z_drift; z <= z_max; z += 128.0f) {
    if (z < 0.0f) continue;
    const float fade = std::clamp(1.0f - (z / z_max), 0.0f, 1.0f);
    const ImVec2 a = project_floor(g, -1536.0f, z);
    const ImVec2 b = project_floor(g, 1536.0f, z);
    dl->AddLine(a, b, tok::blueprint(0.34f * fade), w_line);
  }
}


// ============================================================================================
// Hollow Condensed Vector Ghost Word (DIRECTION 3.6 & 6.3)
// Zero font-atlas cost (no 580px glyph rasterization/repack!), razor-sharp hollow 2u blueprint
// stroke sheared at 10 degrees forward, matching Barlow Condensed Black silhouettes.
// ============================================================================================
struct VecContour {
  int count;
  float pts[32][2];   // normalized (x in [0..w], y in [0..1], y=0 top, y=1 bottom)
};

struct VecGlyph {
  float width;
  int contours;
  VecContour c[3];
};

inline const VecGlyph* ghost_glyph(char ch) {
  if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
  // Condensed grotesk proportions: width ~0.48..0.56, stroke ~0.18..0.20, height 1.0.
  static const VecGlyph kV = {0.54f, 1, {{
    7, {{0.00f,0.00f},{0.19f,0.00f},{0.27f,0.68f},{0.35f,0.00f},{0.54f,0.00f},{0.37f,1.00f},{0.17f,1.00f}}
  }}};
  static const VecGlyph kS = {0.50f, 1, {{
    30, {
      {0.02f,0.72f},{0.19f,0.72f},{0.19f,0.79f},{0.23f,0.84f},{0.27f,0.84f},{0.31f,0.79f},{0.31f,0.66f},
      {0.08f,0.49f},{0.03f,0.39f},{0.02f,0.30f},{0.02f,0.16f},{0.08f,0.05f},{0.16f,0.00f},{0.34f,0.00f},
      {0.42f,0.05f},{0.48f,0.16f},{0.48f,0.28f},{0.31f,0.28f},{0.31f,0.20f},{0.27f,0.16f},{0.23f,0.16f},
      {0.19f,0.20f},{0.19f,0.32f},{0.42f,0.49f},{0.48f,0.63f},{0.48f,0.84f},{0.42f,0.95f},{0.34f,1.00f},
      {0.16f,1.00f},{0.08f,0.95f}
    }
  }}};
  static const VecGlyph kDot = {0.22f, 1, {{
    4, {{0.02f,0.80f},{0.20f,0.80f},{0.20f,1.00f},{0.02f,1.00f}}
  }}};
  static const VecGlyph kDash = {0.32f, 1, {{
    4, {{0.02f,0.44f},{0.30f,0.44f},{0.30f,0.60f},{0.02f,0.60f}}
  }}};
  static const VecGlyph k1 = {0.36f, 1, {{
    6, {{0.03f,0.16f},{0.18f,0.00f},{0.34f,0.00f},{0.34f,1.00f},{0.15f,1.00f},{0.15f,0.22f}}
  }}};
  static const VecGlyph kP = {0.50f, 2, {
    {8, {{0.00f,0.00f},{0.37f,0.00f},{0.49f,0.12f},{0.49f,0.47f},{0.37f,0.59f},{0.19f,0.59f},{0.19f,1.00f},{0.00f,1.00f}}},
    {4, {{0.19f,0.16f},{0.31f,0.16f},{0.31f,0.43f},{0.19f,0.43f}}}
  }};
  static const VecGlyph kO = {0.52f, 2, {
    {8, {{0.12f,0.00f},{0.40f,0.00f},{0.52f,0.12f},{0.52f,0.88f},{0.40f,1.00f},{0.12f,1.00f},{0.00f,0.88f},{0.00f,0.12f}}},
    {4, {{0.19f,0.16f},{0.33f,0.16f},{0.33f,0.84f},{0.19f,0.84f}}}
  }};
  static const VecGlyph kT = {0.48f, 1, {{
    8, {{0.00f,0.00f},{0.48f,0.00f},{0.48f,0.17f},{0.33f,0.17f},{0.33f,1.00f},{0.15f,1.00f},{0.15f,0.17f},{0.00f,0.17f}}
  }}};
  static const VecGlyph kD = {0.52f, 2, {
    {6, {{0.00f,0.00f},{0.38f,0.00f},{0.52f,0.14f},{0.52f,0.86f},{0.38f,1.00f},{0.00f,1.00f}}},
    {4, {{0.19f,0.16f},{0.33f,0.16f},{0.33f,0.84f},{0.19f,0.84f}}}
  }};
  static const VecGlyph kA = {0.54f, 2, {
    {9, {{0.16f,0.00f},{0.38f,0.00f},{0.54f,1.00f},{0.35f,1.00f},{0.32f,0.78f},{0.22f,0.78f},{0.19f,1.00f},{0.00f,1.00f},{0.16f,0.00f}}},
    {3, {{0.27f,0.26f},{0.31f,0.62f},{0.23f,0.62f}}}
  }};
  static const VecGlyph kR = {0.52f, 2, {
    {11, {{0.00f,0.00f},{0.37f,0.00f},{0.50f,0.12f},{0.50f,0.44f},{0.39f,0.55f},{0.52f,1.00f},{0.32f,1.00f},{0.22f,0.58f},{0.19f,0.58f},{0.19f,1.00f},{0.00f,1.00f}}},
    {4, {{0.19f,0.16f},{0.31f,0.16f},{0.31f,0.42f},{0.19f,0.42f}}}
  }};
  static const VecGlyph kE = {0.46f, 1, {{
    12, {{0.00f,0.00f},{0.46f,0.00f},{0.46f,0.17f},{0.19f,0.17f},{0.19f,0.41f},{0.41f,0.41f},{0.41f,0.58f},{0.19f,0.58f},{0.19f,0.83f},{0.46f,0.83f},{0.46f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kM = {0.64f, 1, {{
    13, {{0.00f,0.00f},{0.21f,0.00f},{0.32f,0.48f},{0.43f,0.00f},{0.64f,0.00f},{0.64f,1.00f},{0.46f,1.00f},{0.46f,0.38f},{0.37f,0.78f},{0.27f,0.78f},{0.18f,0.38f},{0.18f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kL = {0.44f, 1, {{
    6, {{0.00f,0.00f},{0.19f,0.00f},{0.19f,0.83f},{0.44f,0.83f},{0.44f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kN = {0.54f, 1, {{
    10, {{0.00f,0.00f},{0.19f,0.00f},{0.35f,0.54f},{0.35f,0.00f},{0.54f,0.00f},{0.54f,1.00f},{0.35f,1.00f},{0.19f,0.46f},{0.19f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kI = {0.22f, 1, {{
    4, {{0.01f,0.00f},{0.21f,0.00f},{0.21f,1.00f},{0.01f,1.00f}}
  }}};
  static const VecGlyph kC = {0.50f, 1, {{
    14, {{0.12f,0.00f},{0.38f,0.00f},{0.50f,0.12f},{0.50f,0.32f},{0.31f,0.32f},{0.31f,0.17f},{0.19f,0.17f},{0.19f,0.83f},{0.31f,0.83f},{0.31f,0.68f},{0.50f,0.68f},{0.50f,0.88f},{0.38f,1.00f},{0.12f,1.00f}}
  }}};
  static const VecGlyph kG = {0.52f, 1, {{
    18, {{0.12f,0.00f},{0.40f,0.00f},{0.52f,0.12f},{0.52f,0.30f},{0.33f,0.30f},{0.33f,0.17f},{0.19f,0.17f},{0.19f,0.83f},{0.33f,0.83f},{0.33f,0.62f},{0.25f,0.62f},{0.25f,0.46f},{0.52f,0.46f},{0.52f,0.88f},{0.40f,1.00f},{0.12f,1.00f},{0.00f,0.88f},{0.00f,0.12f}}
  }}};
  static const VecGlyph kH = {0.52f, 1, {{
    12, {{0.00f,0.00f},{0.19f,0.00f},{0.19f,0.41f},{0.33f,0.41f},{0.33f,0.00f},{0.52f,0.00f},{0.52f,1.00f},{0.33f,1.00f},{0.33f,0.58f},{0.19f,0.58f},{0.19f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kU = {0.52f, 1, {{
    10, {{0.00f,0.00f},{0.19f,0.00f},{0.19f,0.83f},{0.33f,0.83f},{0.33f,0.00f},{0.52f,0.00f},{0.52f,0.88f},{0.40f,1.00f},{0.12f,1.00f},{0.00f,0.88f}}
  }}};
  static const VecGlyph kY = {0.52f, 1, {{
    9, {{0.00f,0.00f},{0.20f,0.00f},{0.26f,0.38f},{0.32f,0.00f},{0.52f,0.00f},{0.35f,0.60f},{0.35f,1.00f},{0.17f,1.00f},{0.17f,0.60f}}
  }}};
  static const VecGlyph kF = {0.46f, 1, {{
    10, {{0.00f,0.00f},{0.46f,0.00f},{0.46f,0.17f},{0.19f,0.17f},{0.19f,0.42f},{0.40f,0.42f},{0.40f,0.59f},{0.19f,0.59f},{0.19f,1.00f},{0.00f,1.00f}}
  }}};
  static const VecGlyph kB = {0.52f, 3, {
    {10, {{0.00f,0.00f},{0.37f,0.00f},{0.49f,0.11f},{0.49f,0.41f},{0.40f,0.49f},{0.51f,0.58f},{0.51f,0.89f},{0.38f,1.00f},{0.00f,1.00f},{0.00f,0.00f}}},
    {4, {{0.19f,0.15f},{0.31f,0.15f},{0.31f,0.41f},{0.19f,0.41f}}},
    {4, {{0.19f,0.57f},{0.32f,0.57f},{0.32f,0.84f},{0.19f,0.84f}}}
  }};
  static const VecGlyph kX = {0.52f, 1, {{
    12, {{0.00f,0.00f},{0.20f,0.00f},{0.26f,0.33f},{0.32f,0.00f},{0.52f,0.00f},{0.37f,0.50f},{0.52f,1.00f},{0.32f,1.00f},{0.26f,0.67f},{0.20f,1.00f},{0.00f,1.00f},{0.15f,0.50f}}
  }}};
  static const VecGlyph k3 = {0.50f, 1, {{
    18, {{0.02f,0.12f},{0.14f,0.00f},{0.38f,0.00f},{0.50f,0.12f},{0.50f,0.41f},{0.40f,0.49f},{0.50f,0.58f},{0.50f,0.88f},{0.38f,1.00f},{0.13f,1.00f},{0.02f,0.88f},{0.02f,0.72f},{0.20f,0.72f},{0.20f,0.83f},{0.31f,0.83f},{0.31f,0.57f},{0.14f,0.57f},{0.14f,0.41f}}
  }}};
  switch (ch) {
    case 'V': return &kV;
    case 'S': return &kS;
    case '.': return &kDot;
    case '-': return &kDash;
    case '1': return &k1;
    case 'P': return &kP;
    case 'O': case '0': return &kO;
    case 'T': return &kT;
    case 'D': return &kD;
    case 'A': return &kA;
    case 'R': return &kR;
    case 'E': return &kE;
    case 'M': return &kM;
    case 'L': return &kL;
    case 'N': return &kN;
    case 'I': return &kI;
    case 'C': return &kC;
    case 'G': return &kG;
    case 'H': return &kH;
    case 'U': return &kU;
    case 'Y': return &kY;
    case 'F': return &kF;
    case 'B': return &kB;
    case 'X': return &kX;
    case '3': return &k3;
    default: return nullptr;
  }
}

inline void draw_ghost_word(ImDrawList* dl, const theme::SwissGrid& g, const char* word,
                            float right_x, float top_y, float height_u, float max_w_u, float alpha,
                            bool bottom_anchor = false) {
  if (!word || !*word || alpha <= 0.0f) return;
  const float gap_n = 0.055f;
  float total_n = 0.0f;
  int n_chars = 0;
  for (const char* p = word; *p; ++p) {
    if (*p == ' ') { total_n += 0.22f; continue; }
    const VecGlyph* vg = ghost_glyph(*p);
    if (!vg) continue;
    if (n_chars > 0) total_n += gap_n;
    total_n += vg->width;
    ++n_chars;
  }
  if (total_n <= 0.01f) return;
  // Cap height matches ~0.72 of CSS font-size (580px em -> ~420u cap height).
  float cap_u = height_u * 0.72f;
  if (max_w_u > 0.0f && total_n * cap_u > max_w_u) {
    cap_u = max_w_u / total_n;
  }
  const float h_px = cap_u * g.u;
  const float w_px = total_n * h_px;
  const float y0 = bottom_anchor ? top_y - h_px : top_y;   // bottom_anchor: top_y is the baseline
  const float y1 = y0 + h_px;
  const float x0 = right_x - w_px;
  const Affine shear = Affine::shear_about(y1);
  const ImU32 col = tok::blueprint(0.24f * alpha);
  const float sw = g.stroke(2.0f);

  float cx = x0;
  bool first = true;
  for (const char* p = word; *p; ++p) {
    if (*p == ' ') { cx += 0.22f * h_px; continue; }
    const VecGlyph* vg = ghost_glyph(*p);
    if (!vg) continue;
    if (!first) cx += gap_n * h_px;
    first = false;
    for (int ci = 0; ci < vg->contours; ++ci) {
      const VecContour& c = vg->c[ci];
      ImVec2 pts[32];
      for (int k = 0; k < c.count; ++k) {
        pts[k] = shear(ImVec2(cx + c.pts[k][0] * h_px, y0 + c.pts[k][1] * h_px));
      }
      dl->AddPolyline(pts, c.count, col, ImDrawFlags_Closed, sw);
    }
    cx += vg->width * h_px;
  }
}

// ============================================================================================
// Menu Metadata: Short Ghost Words
// ============================================================================================
// The selected row's own word, never the name of the menu it stands in (6.3): the real word when it
// has five glyphs or fewer, else its first three or four letters; a consonant skeleton only where
// players already use it (HRC, MMM, HP). One code never stands for two words. Out of range: nothing.
// ghost_glyph draws A-I, L-P, R-V, X, Y, 0 1 3, dot and dash only (no J K Q W Z).
inline const char* ghost_word_for(int menu_kind, int item_idx) {
  switch (menu_kind) {
    case 0: { static const char* k[] = {"1-P", "VS.", "TROP", "OPT", "DATA"}; return (item_idx >= 0 && item_idx < 5) ? k[item_idx] : ""; }
    case 1: { static const char* k[] = {"REG", "EVENT", "NET", "STAD", "TRAIN"}; return (item_idx >= 0 && item_idx < 5) ? k[item_idx] : ""; }
    case 2: { static const char* k[] = {"MELEE", "TOUR", "SPC", "RULES", "TAG"}; return (item_idx >= 0 && item_idx < 5) ? k[item_idx] : ""; }
    case 3: { static const char* k[] = {"GAL", "LOT", "", "COL"}; return (item_idx >= 0 && item_idx < 4) ? k[item_idx] : ""; }
    case 4: { static const char* k[] = {"RUMB", "SOUND", "SCR", "PC", "LANG", "ERASE"}; return (item_idx >= 0 && item_idx < 6) ? k[item_idx] : ""; }
    case 5: { static const char* k[] = {"SNAP", "ARC", "SOUND", "REC", "MOVIE"}; return (item_idx >= 0 && item_idx < 5) ? k[item_idx] : ""; }
    case 6: { static const char* k[] = {"CLS", "ADV", "ALL"}; return (item_idx >= 0 && item_idx < 3) ? k[item_idx] : ""; }
    case 9: { static const char* k[] = {"TGT", "HRC", "MMM"}; return (item_idx >= 0 && item_idx < 3) ? k[item_idx] : ""; }
    case 12: { static const char* k[] = {"CAM", "HP", "300", "BIG", "TINY", "INV", "FIX", "1-B"}; return (item_idx >= 0 && item_idx < 8) ? k[item_idx] : ""; }
    default: return "";
  }
}



// ============================================================================================
// Online Helpers: Identity Parsing, Slider Value Extraction, Player Card & Matchmaking Console
// ============================================================================================
inline void extract_active_slider_token(const char* raw, char* out, size_t cap) {
  if (!out || cap == 0) return;
  out[0] = '\0';
  if (!raw || !*raw) return;
  const char* first_s = nullptr;
  const char* first_e = nullptr;
  const char* p = raw;
  while (*p) {
    const char* s = p;
    while (*p && *p != '|') ++p;
    const char* e = p;
    if (*p == '|') ++p;
    while (s < e && *s == ' ') ++s;
    while (e > s && *(e - 1) == ' ') --e;
    if (s >= e) continue;
    if (!first_s) { first_s = s; first_e = e; }
    if (e - s >= 2 && *s == '[' && *(e - 1) == ']') {
      trim_copy(out, cap, s + 1, e - 1);
      upper_ascii(out, cap, out);
      return;
    }
  }
  if (first_s) {
    trim_copy(out, cap, first_s, first_e);
    upper_ascii(out, cap, out);
  }
}

using online_identity::OnlineIdentity;

inline OnlineIdentity parse_online_identity(const MuRedesignedUiSnapshot& snap) {
  return online_identity::parse(snap.menu_online_tag, snap.css_online_local_tag, snap.css_online_rank);
}

// Neutral bust stand-in avatar in a 10-degree slanted blade mask, no caption (DIRECTION 3.8 & 6.4).
inline void draw_online_avatar(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float u, float alpha) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float mid = (p0.y + p1.y) * 0.5f;
  const float sh = h * 0.5f * theme::kTanSlant;
  const ImVec2 corners[4] = {
    ImVec2(p0.x + sh, p0.y), ImVec2(p1.x + sh, p0.y),
    ImVec2(p1.x - sh, p1.y), ImVec2(p0.x - sh, p1.y)
  };
  const ImU32 top_c = theme::hex(0x2B3170, alpha);
  const ImU32 bot_c = theme::hex(0x151938, alpha);
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve(6, 4);
  const ImDrawIdx idx = (ImDrawIdx)dl->_VtxCurrentIdx;
  dl->PrimWriteVtx(corners[0], uv, top_c);
  dl->PrimWriteVtx(corners[1], uv, top_c);
  dl->PrimWriteVtx(corners[2], uv, bot_c);
  dl->PrimWriteVtx(corners[3], uv, bot_c);
  dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 1)); dl->PrimWriteIdx((ImDrawIdx)(idx + 2));
  dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 2)); dl->PrimWriteIdx((ImDrawIdx)(idx + 3));

  const float cx = (p0.x + p1.x) * 0.5f;
  // Head circle
  dl->AddCircleFilled(ImVec2(cx, p0.y + h * 0.31f), w * 0.17f, tok::paper(0.20f * alpha), 28);
  // Shoulders clipped to the slanted blade
  const theme::Plane clip[4] = {
    theme::keep_below(p0.y), theme::keep_above(p1.y),
    theme::keep_right_of_slant(p0.x, mid), theme::keep_left_of_slant(p1.x, mid),
  };
  {
    theme::ClipScope sc(clip, 4);
    const ImVec2 bust[6] = {
      ImVec2(cx - w * 0.24f, p1.y),
      ImVec2(cx - w * 0.20f, p0.y + h * 0.65f),
      ImVec2(cx - w * 0.09f, p0.y + h * 0.56f),
      ImVec2(cx + w * 0.09f, p0.y + h * 0.56f),
      ImVec2(cx + w * 0.20f, p0.y + h * 0.65f),
      ImVec2(cx + w * 0.24f, p1.y),
    };
    theme::poly_n(dl, bust, 6, tok::paper(0.16f * alpha));
  }
}

inline ImU32 ping_threshold_color(int ping_ms, float alpha = 1.0f) {
  if (ping_ms <= 0) return tok::paper(alpha);
  if (ping_ms <= 45) return tok::ok(alpha);
  if (ping_ms <= 85) return tok::warn(alpha);
  return tok::danger(alpha);
}

inline void draw_online_player_card(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g,
                                    const MuRedesignedUiSnapshot& snap, const char* sel_label,
                                    float slide_x, float alpha,
                                    const gx::redesigned_ui::NetTelemetry& net = {}) {
  if (alpha <= 0.0f) return;
  const float u = g.u;
  const float cx0 = (g.is_narrow ? g.ux(810.0f) : g.ux(1010.0f)) + slide_x;
  const float cw = (g.is_narrow ? 570.0f : 846.0f) * u;
  const float cy0 = g.uy(150.0f);
  // The plate is as tall as what it holds (6.4): identity alone, plus the rank block, plus the facts.
  // Signed out keeps the full plate. The height snaps, no spring.
  const bool signed_in = snap.menu_online_connected != 0;
  const OnlineIdentity id = signed_in ? parse_online_identity(snap) : OnlineIdentity{};
  const bool has_rank = signed_in && (id.tier[0] != '\0' || id.rating[0] != '\0');
  const bool has_facts = signed_in;   // live telemetry, else the queue overview (both true facts)
  const float ch_u = signed_in ? (g.is_narrow ? 180.0f : 218.0f) + (has_rank ? 192.0f : 0.0f) + (has_facts ? 140.0f : 0.0f)
                               : 550.0f;
  const float ch = ch_u * u;
  const float cx1 = cx0 + cw;
  const float cy1 = cy0 + ch;
  const float pad = (g.is_narrow ? 24.0f : 32.0f) * u;
  const float ix0 = cx0 + pad, ix1 = cx1 - pad, iw = ix1 - ix0;

  // Plate with (10, 10) hard shadow and 1u paper 10% inner top line.
  theme::plate(dl, ImVec2(cx0 + 10.0f * u, cy0 + 10.0f * u), ImVec2(cx1 + 10.0f * u, cy1 + 10.0f * u),
               tok::void_(tok::kHardShadow * alpha));
  theme::plate(dl, ImVec2(cx0, cy0), ImVec2(cx1, cy1), tok::ink800(0.92f * alpha));
  dl->AddRectFilled(ImVec2(cx0, cy0), ImVec2(cx1, cy0 + g.stroke(1.0f)), tok::paper(0.10f * alpha));

  const Type mt = theme::role(f, Role::Mono, u);
  TextOpts mo_opts;
  mo_opts.tracking = mt.tracking;
  mo_opts.upper = true;
  const Type bt = theme::role(f, Role::Body, u);

  if (!signed_in) {
    // Signed out state (DIRECTION 6.4): one plate. No "SIGNED OUT" label: the top bar says OFFLINE.
    const float top_y = cy0 + 44.0f * u;

    const Type ht = theme::role(f, Role::DisplayL, u, g.is_narrow ? 54.0f : 72.0f);
    char fitted[48];
    Type hf = ht;
    hf.px = theme::fit_text(ht, "SIGN IN TO PLAY ONLINE", TextOpts{}, iw, fitted, sizeof fitted);
    const float hbase = std::round(top_y + theme::cap_height(hf.font, hf.px));
    theme::draw_text(dl, hf, ImVec2(std::round(ix0), hbase), tok::paper(alpha), fitted);

    const float ry = std::round(hbase + 28.0f * u);
    dl->AddRectFilled(ImVec2(ix0, ry), ImVec2(ix0 + 120.0f * u, ry + g.stroke(2.0f)), tok::paper(alpha));
    dl->AddRectFilled(ImVec2(ix0 + 120.0f * u, ry), ImVec2(ix1, ry + g.stroke(2.0f)), tok::paper(0.14f * alpha));

    const char* msg = snap.menu_notice[0]
                          ? snap.menu_notice
                          : "Sign in with your YouGame or Slippi account to play Ranked, Unranked, Teams, and Direct matches.";
    draw_wrapped_text(dl, bt, ImVec2(ix0, ry + 26.0f * u), iw, 28.0f * u, 4, tok::mist(alpha), msg);

    const float gy = cy1 - 54.0f * u;
    float gx = ix0;
    gx += theme::draw_glyph(dl, f, Glyph::A, ImVec2(gx, gy), u, alpha) + 12.0f * u;
    const Type lt = theme::role(f, Role::LabelL, u);
    const float lcap = theme::cap_height(lt.font, lt.px);
    theme::draw_text(dl, lt, ImVec2(std::round(gx), std::round(gy + lcap * 0.5f)), tok::signal(alpha), "OPEN SIGN IN");
    return;
  }

  // Signed in player card (DIRECTION 6.4, mockups/online.html).
  const float av_sz = (g.is_narrow ? 112.0f : 150.0f) * u;
  const ImVec2 av0(ix0 + 8.0f * u, cy0 + 34.0f * u);
  const ImVec2 av1(av0.x + av_sz, av0.y + av_sz);
  draw_online_avatar(dl, av0, av1, u, alpha);

  const float id_x = av1.x + (g.is_narrow ? 22.0f : 30.0f) * u;
  const float id_w = std::max(80.0f * u, ix1 - id_x);
  const Type tag_t = theme::role(f, Role::DisplayXL, u, g.is_narrow ? 84.0f : 116.0f);
  char tag_fit[44];
  Type tag_f = tag_t;
  TextOpts tag_o;
  tag_o.kern = true;
  tag_f.px = theme::fit_text(tag_t, id.name, tag_o, id_w, tag_fit, sizeof tag_fit);
  const float tag_base = std::round(av1.y - 34.0f * u);
  theme::draw_text(dl, tag_f, ImVec2(std::round(id_x), tag_base), tok::paper(alpha), tag_fit, tag_o);

  // Connect code line below tag: [ok diamond] CODE, only when there is a code that is not the name.
  if (id.code[0] && std::strcmp(id.code, id.name) != 0) {
    const Type ml = theme::role(f, Role::MonoL, u);
    TextOpts mlo;
    mlo.tracking = ml.tracking;
    const float ml_cap = theme::cap_height(ml.font, ml.px);
    const float code_base = std::round(av1.y - 4.0f * u);
    const float dsz = 8.0f * u;
    theme::diamond(dl, ImVec2(id_x + dsz * 0.5f, code_base - ml_cap * 0.5f), dsz, tok::ok(alpha));
    float cx = id_x + dsz + 12.0f * u;
    cx += theme::draw_text(dl, ml, ImVec2(std::round(cx), code_base), tok::mist(alpha), id.code, mlo);
    if (cx + 90.0f * u < ix1) {
      theme::draw_text(dl, ml, ImVec2(std::round(cx + 12.0f * u), code_base), tok::haze(alpha), "· SIGNED IN", mlo);
    }
  }

  // Two-tone divider rule, only when something sits under it
  const float ry = std::round(av1.y + 30.0f * u);
  if (has_rank || has_facts) {
    dl->AddRectFilled(ImVec2(ix0, ry), ImVec2(ix0 + 120.0f * u, ry + g.stroke(2.0f)), tok::paper(alpha));
    dl->AddRectFilled(ImVec2(ix0 + 120.0f * u, ry), ImVec2(ix1, ry + g.stroke(2.0f)), tok::paper(0.14f * alpha));
  }

  const float mcap = theme::cap_height(mt.font, mt.px);
  // Rank block, only with a real tier or rating. Big left: the tier, else the rating; the rating on
  // the right only beside a tier.
  if (has_rank) {
    const float sec_y = ry + 26.0f * u;
    theme::draw_text(dl, mt, ImVec2(std::round(ix0), std::round(sec_y + mcap)), tok::haze(alpha), "RANK", mo_opts);

    const char* big_left = id.tier[0] ? id.tier : id.rating;
    const Type tier_t = theme::role(f, Role::DisplayL, u, g.is_narrow ? 62.0f : 80.0f);
    char tier_fit[36];
    Type tier_f = tier_t;
    const float left_max = id.tier[0] && id.rating[0] ? iw * 0.48f : iw * 0.65f;
    tier_f.px = theme::fit_text(tier_t, big_left, TextOpts{}, left_max, tier_fit, sizeof tier_fit);
    const float tier_base = std::round(sec_y + 22.0f * u + theme::cap_height(tier_f.font, tier_f.px));
    theme::draw_text(dl, tier_f, ImVec2(std::round(ix0), tier_base), tok::paper(alpha), tier_fit);

    if (id.tier[0] && id.rating[0]) {
      float right_cursor = ix1;
      if (net.valid && net.has_last_rating_delta) {
        const bool pos = net.last_rating_delta >= 0.0f;
        char d_str[20];
        std::snprintf(d_str, sizeof d_str, "%+.1f", net.last_rating_delta);
        const float ls_w = measure_type(mt, "LAST SET", mo_opts);
        if (!g.is_narrow) {
          right_cursor -= ls_w;
          theme::draw_text(dl, mt, ImVec2(std::round(right_cursor), tier_base - 4.0f * u),
                           tok::haze(alpha), "LAST SET", mo_opts);
          right_cursor -= 12.0f * u;
        }
        Type dt_f = theme::role(f, Role::Title, u, 24.0f);
        dt_f.font = theme::pick_font(f.bc800);
        TextOpts dto; dto.tabular = true;
        const float dw = measure_type(dt_f, d_str, dto) + 20.0f * u;
        const float dh = 32.0f * u;
        right_cursor -= dw;
        theme::blade(dl, ImVec2(right_cursor, tier_base - dh), ImVec2(right_cursor + dw, tier_base),
                     pos ? tok::ok(alpha) : tok::danger(alpha), tier_base - dh * 0.5f);
        const float dcap = theme::cap_height(dt_f.font, dt_f.px);
        theme::draw_text(dl, dt_f,
                         ImVec2(std::round(right_cursor + 10.0f * u), std::round(tier_base - (dh - dcap) * 0.5f)),
                         tok::void_(alpha), d_str, dto);
        right_cursor -= 14.0f * u;
      }
      Type rt = theme::role(f, Role::DisplayL, u, g.is_narrow ? 56.0f : 78.0f);
      TextOpts ro;
      ro.tabular = true;
      const float rw = measure_type(rt, id.rating, ro);
      theme::draw_text(dl, rt, ImVec2(std::round(right_cursor - rw), tier_base), tok::paper(alpha), id.rating, ro);
    }

    // Progress track (uses live net.rank_progress when published; never a hardcoded guess when telemetry says unknown)
    const float trk_y = tier_base + 26.0f * u;
    const float trk_h = 10.0f * u;
    {
      // The track only with live progress: an empty track says nothing.
      const bool has_prog = (net.valid && net.rank_progress >= 0.0f);
      if (has_prog) {
        const float prog = std::clamp(net.rank_progress, 0.0f, 1.0f);
        theme::blade(dl, ImVec2(ix0, trk_y), ImVec2(ix1, trk_y + trk_h), tok::ink600(alpha), trk_y + trk_h * 0.5f);
        const float fill_x = ix0 + iw * prog;
        if (fill_x > ix0 + 2.0f * u) {
          theme::blade(dl, ImVec2(ix0, trk_y), ImVec2(fill_x, trk_y + trk_h), tok::paper(alpha), trk_y + trk_h * 0.5f);
        }
        theme::blade(dl, ImVec2(fill_x - 2.0f * u, trk_y - 5.0f * u),
                     ImVec2(fill_x + 2.0f * u, trk_y + trk_h + 5.0f * u), tok::signal(alpha), trk_y + trk_h * 0.5f);
      }
      // The captions under the bar only when the service named the tiers: no stand-in text.
      const float cap_y = std::round(trk_y + trk_h + 12.0f * u + mcap);
      if (net.valid && !net.rank_floor_label.empty()) {
        theme::draw_text(dl, mt, ImVec2(std::round(ix0), cap_y), tok::haze(alpha), net.rank_floor_label.c_str(), mo_opts);
      }
      if (net.valid && !net.rank_ceil_label.empty()) {
        const char* rcap = net.rank_ceil_label.c_str();
        theme::draw_text(dl, mt, ImVec2(std::round(ix1 - measure_type(mt, rcap, mo_opts)), cap_y),
                         tok::haze(alpha), rcap, mo_opts);
      }
    }
  }

  // Bottom 4-column facts (DIRECTION 6.4). With live telemetry: PING, INPUT DELAY, SETS TODAY, REGION.
  // Without it: the queue overview (SERVICE, NETCODE, MODE of the highlighted row, STATUS), all true.
  if (!has_facts) return;
  const float net_y = cy1 - 96.0f * u;
  const float col_gap = (g.is_narrow ? 14.0f : 24.0f) * u;
  const float col_w = (iw - 3.0f * col_gap) * 0.25f;
  char val_buf[4][32] = {};
  const char* keys[4] = {"PING", "INPUT DELAY", "SETS TODAY", "REGION"};
  ImU32 vcols[4] = {tok::paper(alpha), tok::paper(alpha), tok::paper(alpha), tok::paper(alpha)};

  if (net.valid && (net.ping_ms >= 0 || net.input_delay_frames >= 0 || !net.region.empty())) {
    if (net.ping_ms >= 0) {
      std::snprintf(val_buf[0], sizeof val_buf[0], "%d MS", net.ping_ms);
      vcols[0] = ping_threshold_color(net.ping_ms, alpha);
    } else {
      std::snprintf(val_buf[0], sizeof val_buf[0], "-- MS");
      vcols[0] = tok::haze(alpha);
    }
    if (net.input_delay_frames >= 0) {
      std::snprintf(val_buf[1], sizeof val_buf[1], "%d F", net.input_delay_frames);
    } else {
      std::snprintf(val_buf[1], sizeof val_buf[1], "--");
      vcols[1] = tok::haze(alpha);
    }
    if (net.sets_won_today >= 0 && net.sets_lost_today >= 0) {
      std::snprintf(val_buf[2], sizeof val_buf[2], "%d - %d", net.sets_won_today, net.sets_lost_today);
    } else {
      std::snprintf(val_buf[2], sizeof val_buf[2], "--");
      vcols[2] = tok::haze(alpha);
    }
    if (!net.region.empty()) {
      upper_ascii(val_buf[3], sizeof val_buf[3], net.region.c_str());
    } else {
      std::snprintf(val_buf[3], sizeof val_buf[3], "--");
      vcols[3] = tok::haze(alpha);
    }
  } else {
    char q_val[24];
    upper_ascii(q_val, sizeof q_val, (sel_label && sel_label[0]) ? sel_label : "RANKED");
    const char* q_short = q_val;
    if (std::strncmp(q_short, "YOUGAME ", 8) == 0) q_short += 8;
    else if (std::strncmp(q_short, "SLIPPI ", 7) == 0) q_short += 7;
    keys[0] = "SERVICE";  std::snprintf(val_buf[0], sizeof val_buf[0], "%s", snap.menu_online_page == 1 ? "SLIPPI" : "YOUGAME");
    keys[1] = "NETCODE";  std::snprintf(val_buf[1], sizeof val_buf[1], "ROLLBACK");
    keys[2] = "MODE";     std::snprintf(val_buf[2], sizeof val_buf[2], "%s", q_short);
    keys[3] = "STATUS";   std::snprintf(val_buf[3], sizeof val_buf[3], "%s",
                                        snap.css_online_opp_tag[0] ? "FOUND" : (snap.css_online_searching ? "QUEUE" : "READY"));
    vcols[3] = snap.css_online_opp_tag[0] ? tok::ok(alpha) : (snap.css_online_searching ? tok::signal(alpha) : tok::ok(alpha));
  }

  const Type vt = theme::role(f, Role::Heading, u, g.is_narrow ? 28.0f : 36.0f);
  TextOpts vo; vo.tabular = true;
  for (int i = 0; i < 4; ++i) {
    const float fx = ix0 + (float)i * (col_w + col_gap);
    dl->AddRectFilled(ImVec2(fx, net_y), ImVec2(fx + col_w, net_y + g.stroke(1.0f)), tok::paper(0.22f * alpha));
    theme::draw_text(dl, mt, ImVec2(std::round(fx), std::round(net_y + 10.0f * u + mcap)),
                     tok::haze(alpha), keys[i], mo_opts);
    char vf_txt[28];
    Type vf = vt;
    vf.px = theme::fit_text(vt, val_buf[i], vo, col_w, vf_txt, sizeof vf_txt);
    const float vbase = std::round(net_y + 32.0f * u + theme::cap_height(vf.font, vf.px));
    theme::draw_text(dl, vf, ImVec2(std::round(fx), vbase), vcols[i], vf_txt, vo);
  }
}

// Reusable Matchmaking Console inside an explicit rect [cx0, cx1] anchored at bottom `cy1`.
// Used by BOTH Online Menu (DIRECTION 6.4) and Online Character Select (DIRECTION 6.6).
inline void draw_matchmaking_console_box(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g,
                                         MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                                         float cx0, float cx1, float cy1, float t, float dt, float alpha,
                                         const gx::redesigned_ui::NetTelemetry& net = {}) {
  if (alpha <= 0.0f || cx1 <= cx0 + 40.0f) return;
  const float u = g.u;
  const bool opp_found = (snap.css_online_opp_tag[0] != '\0');
  const bool searching = (!opp_found && snap.css_online_searching != 0);
  const bool has_status = (!opp_found && !searching && snap.css_online_status[0] != '\0');
  const bool is_error = has_status && (contains_ci(snap.css_online_status, "error") ||
                                       contains_ci(snap.css_online_status, "lost") ||
                                       contains_ci(snap.css_online_status, "fail") ||
                                       contains_ci(snap.css_online_status, "disconnect"));

  if (opp_found && !anim.ms_opp_found) {
    anim.ms_opp_found = true;
    anim.ms_opp_age = 0.0f;
  } else if (!opp_found) {
    anim.ms_opp_found = false;
    anim.ms_opp_age = 10.0f;
  } else {
    anim.ms_opp_age += std::max(0.0f, dt);
  }

  const float target_h_u = opp_found ? 216.0f : 150.0f;
  const float cur_h_u = anim.ms_mm_height.step(target_h_u, dt, mo::kSpringHeavy);
  const float cy0 = cy1 - cur_h_u * u;
  const bool compact_w = ((cx1 - cx0) < 680.0f * u);
  const float pad_l = (compact_w ? 26.0f : 38.0f) * u;
  const float pad_r = (compact_w ? 22.0f : 32.0f) * u;
  const float ix0 = cx0 + pad_l, ix1 = cx1 - pad_r, iw = ix1 - ix0;

  // The shim sets menu_online_connected on the online menu only; the online character select shares
  // this box, and a player there is signed in.
  const bool conn = snap.menu_online_connected != 0 || snap.css_is_online != 0;
  const ImU32 edge_col = opp_found ? tok::ok(alpha)
                       : is_error  ? tok::danger(alpha)
                       : searching ? tok::signal(alpha)
                       : (conn ? tok::blueprint(alpha) : tok::warn(alpha));

  theme::plate(dl, ImVec2(cx0 + 10.0f * u, cy0 + 10.0f * u), ImVec2(cx1 + 10.0f * u, cy1 + 10.0f * u),
               tok::void_(tok::kHardShadow * alpha));
  theme::plate(dl, ImVec2(cx0, cy0), ImVec2(cx1, cy1), tok::ink800(0.94f * alpha));
  dl->AddRectFilled(ImVec2(cx0, cy0), ImVec2(cx1, cy0 + g.stroke(1.0f)), tok::paper(0.10f * alpha));
  dl->AddRectFilled(ImVec2(cx0, cy0), ImVec2(cx0 + 6.0f * u, cy1), edge_col);

  const Type mt = theme::role(f, Role::Mono, u);
  TextOpts mo_opts;
  mo_opts.tracking = mt.tracking;
  mo_opts.upper = true;
  const float mcap = theme::cap_height(mt.font, mt.px);

  char elapsed_buf[32] = {};
  if (net.valid && net.queue_elapsed_sec >= 0) {
    std::snprintf(elapsed_buf, sizeof elapsed_buf, "IN %d:%02d",
                  net.queue_elapsed_sec / 60, net.queue_elapsed_sec % 60);
  } else if (snap.css_online_status[0]) {
    std::snprintf(elapsed_buf, sizeof elapsed_buf, "%s", snap.css_online_status);
  }

  if (opp_found) {
    const float l1_y = cy0 + 20.0f * u;
    const float dsz = 8.0f * u;
    theme::diamond(dl, ImVec2(ix0 + dsz * 0.5f, l1_y + mcap * 0.5f), dsz, tok::ok(alpha));
    float x = ix0 + dsz + 10.0f * u;
    x += theme::draw_text(dl, mt, ImVec2(std::round(x), std::round(l1_y + mcap)), tok::ok(alpha), "OPPONENT FOUND", mo_opts);
    if (elapsed_buf[0]) {
      theme::draw_text(dl, mt, ImVec2(std::round(x + 14.0f * u), std::round(l1_y + mcap)),
                       tok::haze(alpha), elapsed_buf, mo_opts);
    }
    // Right: (B) CANCEL
    {
      const Type lt = theme::role(f, Role::Label, u, 14.0f);
      TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
      const float lw = measure_type(lt, "CANCEL", lo);
      const float gw = theme::glyph_width(f, Glyph::B, u);
      const float bx = ix1 - gw - 10.0f * u - lw;
      const float mid = l1_y + mcap * 0.5f;
      theme::draw_glyph(dl, f, Glyph::B, ImVec2(bx, mid), u, alpha);
      theme::draw_text(dl, lt, ImVec2(std::round(bx + gw + 10.0f * u),
                       std::round(mid + theme::cap_height(lt.font, lt.px) * 0.5f)),
                       tok::mist(alpha), "CANCEL", lo);
    }

    // Line 2: VS [OPPONENT TAG] + [RANK BLADE + RATING / CODE] + [PING TO OPPONENT]
    const mo::Entrance opp_e = mo::enter_value(anim.ms_opp_age, mo::kBase, mo::kSnap);
    const float opp_dx = 60.0f * u * opp_e.travel;
    const float opp_base = std::round(cy0 + 136.0f * u);
    const Type vst = theme::role(f, Role::Heading, u, compact_w ? 30.0f : 40.0f);
    float ox = ix0 + opp_dx;
    ox += theme::draw_text(dl, vst, ImVec2(std::round(ox), opp_base - 6.0f * u), tok::haze(alpha), "VS") + 16.0f * u;

    // Reserve right width for ping readout if present
    float right_lim = ix1;
    if (net.valid && net.opp_ping_ms >= 0 && !compact_w) {
      char pstr[16];
      std::snprintf(pstr, sizeof pstr, "%d MS", net.opp_ping_ms);
      const Type pt = theme::role(f, Role::Heading, u, 36.0f);
      TextOpts pto; pto.tabular = true;
      const float pw = std::max(measure_type(mt, "PING TO OPPONENT", mo_opts), measure_type(pt, pstr, pto));
      const float px = ix1 - pw;
      theme::draw_text(dl, mt, ImVec2(std::round(ix1 - measure_type(mt, "PING TO OPPONENT", mo_opts)),
                       std::round(opp_base - 44.0f * u)), tok::haze(alpha), "PING TO OPPONENT", mo_opts);
      theme::draw_text(dl, pt, ImVec2(std::round(ix1 - measure_type(pt, pstr, pto)), opp_base - 2.0f * u),
                       ping_threshold_color(net.opp_ping_ms, alpha), pstr, pto);
      right_lim = px - 20.0f * u;
    }

    // Reserve optional opponent rank/code block width
    const bool has_opp_meta = net.valid && (!net.opp_rank_label.empty() || !net.opp_code.empty());
    const float meta_w = (has_opp_meta && !compact_w) ? 210.0f * u : 0.0f;

    char opp_upper[40];
    upper_ascii(opp_upper, sizeof opp_upper, snap.css_online_opp_tag);
    const Type ot = theme::role(f, Role::DisplayL, u, compact_w ? 64.0f : 96.0f);
    char opp_fit[40];
    Type of = ot;
    const float name_max = std::max(100.0f * u, right_lim - ox - meta_w - 16.0f * u);
    of.px = theme::fit_text(ot, opp_upper, TextOpts{}, name_max, opp_fit, sizeof opp_fit);
    const float nw = theme::draw_text(dl, of, ImVec2(std::round(ox), opp_base), tok::paper(alpha), opp_fit);

    if (has_opp_meta && !compact_w) {
      float mx = ox + nw + 22.0f * u;
      if (!net.opp_rank_label.empty()) {
        char rl[28];
        upper_ascii(rl, sizeof rl, net.opp_rank_label.c_str());
        const float cw = theme::draw_chip(dl, f, rl, ImVec2(mx, opp_base - 30.0f * u), u,
                                          tok::paper(alpha), tok::void_(alpha), 28.0f, 20.0f);
        if (net.has_opp_rating) {
          char rnum[16];
          std::snprintf(rnum, sizeof rnum, "%.1f", net.opp_rating);
          Type rt = theme::role(f, Role::Title, u, 28.0f);
          TextOpts rto; rto.tabular = true;
          theme::draw_text(dl, rt, ImVec2(std::round(mx + cw + 12.0f * u), opp_base - 34.0f * u),
                           tok::paper(alpha), rnum, rto);
        }
      }
      if (!net.opp_code.empty()) {
        const Type ml = theme::role(f, Role::MonoL, u);
        theme::draw_text(dl, ml, ImVec2(std::round(mx), opp_base - 4.0f * u),
                         tok::mist(alpha), net.opp_code.c_str());
      }
    }

    // Line 3: full ok bar
    const float bar_y = cy0 + 156.0f * u;
    theme::blade(dl, ImVec2(ix0, bar_y), ImVec2(ix1, bar_y + 8.0f * u), tok::ok(alpha), bar_y + 4.0f * u);

    // Line 4: 4-step strip
    const float step_y = std::round(bar_y + 22.0f * u + mcap);
    const char* steps[4] = {"QUEUE", "OPPONENT FOUND", "CONNECTING", "CHARACTER SELECT"};
    const ImU32 scols[4] = {tok::paper(alpha), tok::paper(alpha), tok::signal(alpha), tok::haze(alpha)};
    float sx = ix0;
    for (int i = 0; i < 4; ++i) {
      const float sw = measure_type(mt, steps[i], mo_opts);
      if (sx + sw > ix1 + 4.0f * u) break;
      sx += theme::draw_text(dl, mt, ImVec2(std::round(sx), step_y), scols[i], steps[i], mo_opts) + 22.0f * u;
    }
    return;
  }

  if (searching) {
    const Type st_t = theme::role(f, Role::Heading, u, compact_w ? 38.0f : 54.0f);
    const float st_base = std::round(cy0 + 22.0f * u + theme::cap_height(st_t.font, st_t.px));
    float sx = ix0;
    sx += theme::draw_text(dl, st_t, ImVec2(std::round(sx), st_base), tok::paper(alpha), "SEARCHING");
    if (elapsed_buf[0]) {
      theme::draw_text(dl, mt, ImVec2(std::round(sx + 18.0f * u), st_base - 6.0f * u),
                       tok::signal(alpha), elapsed_buf, mo_opts);
    }
    {
      const Type lt = theme::role(f, Role::Label, u, 14.0f);
      TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
      const float lw = measure_type(lt, "CANCEL", lo);
      const float gw = theme::glyph_width(f, Glyph::B, u);
      const float bx = ix1 - gw - 10.0f * u - lw;
      const float mid = st_base - 18.0f * u;
      theme::draw_glyph(dl, f, Glyph::B, ImVec2(bx, mid), u, alpha);
      theme::draw_text(dl, lt, ImVec2(std::round(bx + gw + 10.0f * u),
                       std::round(mid + theme::cap_height(lt.font, lt.px) * 0.5f)),
                       tok::mist(alpha), "CANCEL", lo);
    }
    const float bar_y = cy0 + 88.0f * u;
    const float bar_h = 8.0f * u;
    const float bmid = bar_y + bar_h * 0.5f;
    theme::blade(dl, ImVec2(ix0, bar_y), ImVec2(ix1, bar_y + bar_h), tok::ink600(alpha), bmid);
    const float phase = mo::full() ? mo::swift(std::fmod(std::max(0.0f, t), 1.4f) / 1.4f) : 0.44f;
    const float seg_w = iw * 0.26f;
    const float seg_x = ix0 - seg_w + (iw + seg_w) * phase;
    const theme::Plane bclip[4] = {
      theme::keep_below(bar_y), theme::keep_above(bar_y + bar_h),
      theme::keep_right_of_slant(ix0, bmid), theme::keep_left_of_slant(ix1, bmid),
    };
    {
      theme::ClipScope sc(bclip, 4);
      theme::blade(dl, ImVec2(seg_x, bar_y), ImVec2(seg_x + seg_w, bar_y + bar_h), tok::signal(alpha), bmid);
    }
    const float step_y = std::round(bar_y + 24.0f * u + mcap);
    const char* steps[4] = {"QUEUE", "OPPONENT FOUND", "CONNECTING", "CHARACTER SELECT"};
    const ImU32 scols[4] = {tok::signal(alpha), tok::haze(alpha), tok::haze(alpha), tok::haze(alpha)};
    float tx = ix0;
    for (int i = 0; i < 4; ++i) {
      const float sw = measure_type(mt, steps[i], mo_opts);
      if (tx + sw > ix1 + 4.0f * u) break;
      tx += theme::draw_text(dl, mt, ImVec2(std::round(tx), step_y), scols[i], steps[i], mo_opts) + 22.0f * u;
    }
    return;
  }

  if (has_status) {
    const float l1_y = cy0 + 20.0f * u;
    const char* hdr = is_error ? "CONNECTION ERROR" : "MATCHMAKING STATUS";
    theme::draw_text(dl, mt, ImVec2(std::round(ix0), std::round(l1_y + mcap)),
                     is_error ? tok::danger(alpha) : tok::signal(alpha), hdr, mo_opts);
    draw_wrapped_text(dl, theme::role(f, Role::BodyS, u), ImVec2(ix0, l1_y + 28.0f * u), iw, 22.0f * u, 3,
                      tok::paper(alpha), snap.css_online_status);
    const float bar_y = cy1 - 24.0f * u;
    theme::blade(dl, ImVec2(ix0, bar_y), ImVec2(ix1, bar_y + 6.0f * u), tok::ink600(alpha), bar_y + 3.0f * u);
    return;
  }

  const float l1_y = cy0 + 20.0f * u;
  theme::draw_text(dl, mt, ImVec2(std::round(ix0), std::round(l1_y + mcap)), tok::haze(alpha), "MATCHMAKING CONSOLE", mo_opts);
  const char* svc = snap.menu_online_page == 1 ? "SLIPPI NETPLAY" : "YOUGAME NETPLAY";
  theme::draw_text(dl, mt, ImVec2(std::round(ix1 - measure_type(mt, svc, mo_opts)), std::round(l1_y + mcap)),
                   tok::blueprint(alpha), svc, mo_opts);

  const Type ht = theme::role(f, Role::Heading, u, compact_w ? 30.0f : 40.0f);
  const char* state_title = conn ? "READY TO QUEUE" : "SIGN IN REQUIRED";
  const float hbase = std::round(l1_y + 24.0f * u + theme::cap_height(ht.font, ht.px));
  theme::draw_text(dl, ht, ImVec2(std::round(ix0), hbase), tok::paper(alpha), state_title);

  const char* sub = snap.menu_notice[0]
                        ? snap.menu_notice
                        : (conn
                               ? "Select a queue on the left to enter matchmaking."
                               : "Connect your account to enable online matchmaking.");
  draw_wrapped_text(dl, theme::role(f, Role::BodyS, u), ImVec2(ix0, hbase + 12.0f * u), iw, 22.0f * u, 2,
                    tok::mist(0.85f * alpha), sub);
}

inline void draw_matchmaking_console(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g,
                                     MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                                     float t, float dt, float slide_x, float alpha,
                                     const gx::redesigned_ui::NetTelemetry& net = {}) {
  const float u = g.u;
  const float cx0 = (g.is_narrow ? g.ux(810.0f) : g.ux(1010.0f)) + slide_x;
  const float cw = (g.is_narrow ? 570.0f : 846.0f) * u;
  // Signed out and idle: the card already says to sign in, so no console (6.4). Checked here, not in
  // the shared box: on the online character select menu_online_connected is always 0.
  if (!snap.menu_online_connected && snap.css_online_opp_tag[0] == '\0' && !snap.css_online_searching &&
      snap.css_online_status[0] == '\0') {
    return;
  }
  draw_matchmaking_console_box(dl, f, g, anim, snap, cx0, cx0 + cw, g.uy(940.0f), t, dt, alpha, net);
}

// ============================================================================================
// Shared Main Stage Helpers for CSS (6.5/6.6), SSS (6.7), Loading (6.1), Results (6.12), Ranked (6.8)
// ============================================================================================

inline const char* difficulty_name(uint8_t d) {
  switch (d) {
    case 0: return "VERY EASY";
    case 1: return "EASY";
    case 2: return "NORMAL";
    case 3: return "HARD";
    case 4: return "VERY HARD";
    default: return "NORMAL";
  }
}

inline void format_css_mode_title(const MuRedesignedUiSnapshot& snap, char* out, size_t cap) {
  if (snap.css_is_online || snap.is_online) {
    if (snap.css_online_mode[0] != '\0') {
      if (std::strncmp(snap.css_online_mode, "ONLINE", 6) == 0)
        std::snprintf(out, cap, "%s", snap.css_online_mode);
      else
        std::snprintf(out, cap, "ONLINE %s", snap.css_online_mode);
      return;
    }
    switch (snap.online_mode) {
      case 0: std::snprintf(out, cap, "ONLINE RANKED"); return;
      case 1: std::snprintf(out, cap, "ONLINE UNRANKED"); return;
      case 2: std::snprintf(out, cap, "ONLINE DIRECT"); return;
      case 3: std::snprintf(out, cap, "ONLINE TEAMS"); return;
      case 4: std::snprintf(out, cap, "ONLINE PARTY"); return;
      default: std::snprintf(out, cap, "ONLINE PLAY"); return;
    }
  }
  switch (snap.css_mode_kind) {
    case MU_RUI_CSS_MODE_1P_CLASSIC:   std::snprintf(out, cap, "1-P CLASSIC"); return;
    case MU_RUI_CSS_MODE_1P_ADVENTURE: std::snprintf(out, cap, "1-P ADVENTURE"); return;
    case MU_RUI_CSS_MODE_1P_ALLSTAR:   std::snprintf(out, cap, "1-P ALL-STAR"); return;
    case MU_RUI_CSS_MODE_TRAINING:     std::snprintf(out, cap, "TRAINING"); return;
    case MU_RUI_CSS_MODE_TARGET_TEST:  std::snprintf(out, cap, "TARGET TEST"); return;
    case MU_RUI_CSS_MODE_HOMERUN:      std::snprintf(out, cap, "HOME-RUN"); return;
    case MU_RUI_CSS_MODE_MULTIMAN:     std::snprintf(out, cap, "MULTI-MAN"); return;
    case MU_RUI_CSS_MODE_ONLINE:       std::snprintf(out, cap, "ONLINE PLAY"); return;
    case MU_RUI_CSS_MODE_EVENT:        std::snprintf(out, cap, "EVENT MATCH"); return;
    case MU_RUI_CSS_MODE_TOURNAMENT:   std::snprintf(out, cap, "TOURNAMENT"); return;
    case MU_RUI_CSS_MODE_VS:
    default:
      std::snprintf(out, cap, (snap.is_training || snap.css_match_type == 1) ? "TRAINING" : "MELEE");
      return;
  }
}

// Finds mnStageSel icon index (0..28) from external Melee stage_kind; returns -1 if unknown.
inline int stage_icon_from_stkind(uint8_t stkind) {
  for (int i = 0; i < 29; ++i) {
    if (theme::stage_info_by_icon(i).stkind == stkind) return i;
  }
  return -1;
}

// Smooth 168-degree port gradient fill inside an axis-aligned rectangle (matches _select.css).
inline void draw_port_gradient_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 bright, ImU32 deep) {
  const ImU32 tl = bright;
  const ImU32 tr = theme::lerp_color(bright, deep, 0.14f);
  const ImU32 bl = theme::lerp_color(bright, deep, 0.86f);
  const ImU32 br = deep;
  dl->AddRectFilledMultiColor(a, b, tl, tr, br, bl);
}

// Smooth port gradient fill on a slanted blade, respecting ClipScope.
inline void draw_port_gradient_blade(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 bright, ImU32 deep, float origin_y) {
  const Affine sh = Affine::shear_about(origin_y);
  const ImVec2 pts[4] = {sh(p0), sh(ImVec2(p1.x, p0.y)), sh(p1), sh(ImVec2(p0.x, p1.y))};
  const ImU32 cols[4] = {bright, theme::lerp_color(bright, deep, 0.14f), deep, theme::lerp_color(bright, deep, 0.86f)};
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve(6, 4);
  const ImDrawIdx idx = (ImDrawIdx)dl->_VtxCurrentIdx;
  for (int i = 0; i < 4; ++i) dl->PrimWriteVtx(pts[i], uv, cols[i]);
  dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 1)); dl->PrimWriteIdx((ImDrawIdx)(idx + 2));
  dl->PrimWriteIdx(idx); dl->PrimWriteIdx((ImDrawIdx)(idx + 2)); dl->PrimWriteIdx((ImDrawIdx)(idx + 3));
}

// Cover-cropped texture draw that honors active theme::ClipScope slanted half-planes!
inline void draw_image_clipped_cover(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b,
                                     ImU32 tint, float anchor_y = 0.5f,
                                     float src_v0 = 0.0f, float src_v1 = 1.0f) {
  if (!tex || tex->Width <= 0 || tex->Height <= 0 || theme::alpha_of(tint) <= 0.0f) return;
  const float rw = b.x - a.x, rh = b.y - a.y;
  if (rw <= 1.0f || rh <= 1.0f) return;
  const float sub_h = (float)tex->Height * std::max(0.1f, src_v1 - src_v0);
  const float ta = (float)tex->Width / sub_h;
  const float ra = rw / rh;
  ImVec2 uv0(0.0f, src_v0), uv1(1.0f, src_v1);
  if (ta > ra) {
    const float keep = ra / ta;
    const float pad = (1.0f - keep) * 0.5f;
    uv0.x = pad; uv1.x = 1.0f - pad;
  } else if (ta < ra) {
    const float keep = (ta / ra) * (src_v1 - src_v0);
    const float excess = (src_v1 - src_v0) - keep;
    uv0.y = src_v0 + excess * anchor_y;
    uv1.y = uv0.y + keep;
  }
  const ImVec2 p[4] = {a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y)};
  const ImVec2 uv[4] = {uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y)};
  dl->PushTexture(tex->GetTexRef());
  theme::prim_quad_uv_clipped(dl, p, uv, tint);
  dl->PopTexture();
}

// A thick straight stroke that honors the active theme::ClipScope (the stage-strike slash stays
// inside its slanted card instead of crossing into the gap and the next card).
inline void draw_line_clipped(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thick) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.001f || theme::alpha_of(col) <= 0.0f) return;
  const float nx = -dy / len * thick * 0.5f, ny = dx / len * thick * 0.5f;
  const ImVec2 p[4] = {ImVec2(a.x + nx, a.y + ny), ImVec2(b.x + nx, b.y + ny), ImVec2(b.x - nx, b.y - ny),
                       ImVec2(a.x - nx, a.y - ny)};
  const ImVec2 w = dl->_Data->TexUvWhitePixel;
  const ImVec2 uv[4] = {w, w, w, w};
  theme::prim_quad_uv_clipped(dl, p, uv, col);
}

// Draws a 512x640 transparent fighter portrait (or disc fallback) anchored to bottom of [a, b],
// with a hard (shadow_u, shadow_u) void 45% silhouette drop shadow (DIRECTION 6.5 / 6.8 / 6.12).
// `uv0`/`uv1` select one cell of an animated sprite sheet (the whole texture by default).
inline void draw_fighter_portrait_shadowed(ImDrawList* dl, ImTextureData* tex, ImVec2 a, ImVec2 b,
                                           float u, float alpha, float shadow_u = 8.0f,
                                           ImU32 rim_col = 0, ImVec2 uv0 = ImVec2(0, 0),
                                           ImVec2 uv1 = ImVec2(1, 1)) {
  if (alpha <= 0.01f) return;
  const float rw = b.x - a.x, rh = b.y - a.y;
  if (rw <= 4.0f || rh <= 4.0f) return;
  if (tex && tex->Width > 0 && tex->Height > 0) {
    // Art that just became ready cross-fades in over the still or stand-in the door showed before
    ImTextureData* from = nullptr;
    const float fade = assets::art_fade(tex, &from);
    if (fade < 1.0f) {
      draw_fighter_portrait_shadowed(dl, from, a, b, u, alpha * (1.0f - fade), shadow_u, rim_col);
      alpha *= fade;
      if (alpha <= 0.01f) return;
    }
    const float sub_w = (float)tex->Width * std::max(1e-3f, std::fabs(uv1.x - uv0.x));
    const float sub_h = (float)tex->Height * std::max(1e-3f, std::fabs(uv1.y - uv0.y));
    const float ta = sub_w / sub_h;
    const float ra = rw / rh;
    float dw = rw, dh = rh;
    if (ta > ra) dh = rw / ta;
    else dw = rh * ta;
    const float ox = a.x + (rw - dw) * 0.5f;
    const float oy = b.y - dh;   // stand cleanly on the bottom bar
    const ImVec2 pa(ox, oy), pb(ox + dw, oy + dh);
    if (shadow_u > 0.0f) {
      const float off = shadow_u * u;
      dl->AddImage(tex->GetTexRef(), ImVec2(pa.x + off, pa.y + off), ImVec2(pb.x + off, pb.y + off),
                   uv0, uv1, tok::void_(0.45f * alpha));
    }
    dl->AddImage(tex->GetTexRef(), pa, pb, uv0, uv1,
                 IM_COL32(255, 255, 255, (int)std::lround(255.0f * std::clamp(alpha, 0.0f, 1.0f))));
    return;
  }
  // Clean Main Stage faceted silhouette stand-in when no disc is mounted (matches mockups/character-select.html).
  const float cx = a.x + rw * 0.54f;
  const float sh = shadow_u * u;
  auto poly_sh = [&](const ImVec2* pts, int n, ImU32 fill) {
    if (shadow_u > 0.0f) {
      ImVec2 sp[8];
      for (int i = 0; i < n; ++i) sp[i] = ImVec2(pts[i].x + sh, pts[i].y + sh);
      dl->AddConvexPolyFilled(sp, n, tok::void_(0.35f * alpha));
    }
    dl->AddConvexPolyFilled(pts, n, fill);
  };
  const ImU32 lit = theme::hex(0xE6E9F8, alpha);
  const ImU32 dark = theme::hex(0x4A5090, alpha);
  const ImU32 rim = rim_col ? theme::mul_alpha(rim_col, alpha) : tok::paper(0.65f * alpha);
  const float head_r = rh * 0.115f;
  const float hy = a.y + rh * 0.21f;
  const ImVec2 torso_l[4] = {ImVec2(cx - rw * 0.22f, a.y + rh * 0.36f), ImVec2(cx, a.y + rh * 0.34f),
                             ImVec2(cx, b.y), ImVec2(cx - rw * 0.26f, b.y)};
  const ImVec2 torso_r[4] = {ImVec2(cx, a.y + rh * 0.34f), ImVec2(cx + rw * 0.24f, a.y + rh * 0.37f),
                             ImVec2(cx + rw * 0.28f, b.y), ImVec2(cx, b.y)};
  const ImVec2 rim_s[4] = {ImVec2(cx + rw * 0.22f, a.y + rh * 0.37f), ImVec2(cx + rw * 0.26f, a.y + rh * 0.38f),
                           ImVec2(cx + rw * 0.30f, b.y), ImVec2(cx + rw * 0.26f, b.y)};
  poly_sh(torso_l, 4, lit);
  poly_sh(torso_r, 4, dark);
  dl->AddConvexPolyFilled(rim_s, 4, rim);
  if (shadow_u > 0.0f) dl->AddCircleFilled(ImVec2(cx + sh, hy + sh), head_r, tok::void_(0.35f * alpha), 24);
  dl->AddCircleFilled(ImVec2(cx, hy), head_r, lit, 24);
}

// The fighter's looping idle (host-baked sheet, one whole loop at the game's speed) when Motion is
// Full and `animate` holds; the still HD portrait otherwise, and while the sheet bakes off-thread
// (never waits on it). A long loop's sheet plays under 24 fps: the next frame is laid over the current
// one as the clock moves towards it, so the figure moves on every display frame, not in steps.
// The live GPU fighter (live_fighter.h) in the portrait's place: the same 4:5 picture standing on the
// bottom of (a, b), its texture made at the picture's own pixel size, and posed for this very frame.
// False when there is none to show yet (the caller draws the still).
inline bool draw_fighter_live(ImDrawList* dl, assets::DiscAssetBank& bank, int owner, int ckind, int costume,
                              ImVec2 a, ImVec2 b, float u, float alpha, float shadow_u) {
  const float rw = b.x - a.x, rh = b.y - a.y;
  if (rw <= 4.0f || rh <= 4.0f || alpha <= 0.01f) return false;
  const float ta = 256.0f / 320.0f;   // the portrait's (and the loop's camera's) aspect
  float dw = rw, dh = rh;
  if (ta > rw / rh) dh = rw / ta;
  else dw = rh * ta;
  const float fb = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
  const int pw = (int)std::lround(dw * fb), ph = (int)std::lround(dh * fb);
  const int x0 = (int)std::lround((a.x + (rw - dw) * 0.5f) * fb), y1 = (int)std::lround(b.y * fb);
  gx::live_fighter::View view;
  if (!gx::live_fighter::acquire(owner, ckind, costume, pw, ph, ImGui::GetTime(), bank.live_fighter_loader(ckind, costume),
                                 &view)) {
    return false;
  }
  // Texel for pixel: the picture lands on whole framebuffer pixels
  const ImVec2 pa((float)x0 / fb, (float)(y1 - view.h) / fb), pb((float)(x0 + view.w) / fb, (float)y1 / fb);
  const ImTextureRef ref((ImTextureID)view.texture);
  if (shadow_u > 0.0f) {
    const float off = std::round(shadow_u * u * fb) / fb;
    dl->AddImage(ref, ImVec2(pa.x + off, pa.y + off), ImVec2(pb.x + off, pb.y + off), ImVec2(0, 0), ImVec2(1, 1),
                 tok::void_(0.45f * alpha));
  }
  dl->AddImage(ref, pa, pb, ImVec2(0, 0), ImVec2(1, 1),
               IM_COL32(255, 255, 255, (int)std::lround(255.0f * std::clamp(alpha, 0.0f, 1.0f))));
  return true;
}

inline void draw_fighter_animated_shadowed(ImDrawList* dl, assets::DiscAssetBank& bank, int ckind, int costume,
                                           ImVec2 a, ImVec2 b, float u, float alpha, float shadow_u = 8.0f,
                                           ImU32 rim_col = 0, bool animate = true, bool large = false,
                                           int live_owner = -1) {
  // Motion Full on a backend that draws them: the live GPU fighter, posed every presented frame; the
  // still portrait while it is built (no sheet is baked). Elsewhere the sheets play as before.
  if (animate && mo::full() && live_owner >= 0 && bank.live_fighters_available()) {
    if (draw_fighter_live(dl, bank, live_owner, ckind, costume, a, b, u, alpha, shadow_u)) return;
    animate = false;
  }
  ImVec2 uv0(0, 0), uv1(1, 1);
  assets::DiscAssetBank::AnimNextFrame next;
  ImTextureData* tex = bank.animated_portrait(ckind, costume, (float)ImGui::GetTime(), &uv0, &uv1,
                                              animate && mo::full(), large, &next);
  // A big figure whose 3D still is not in yet shows nothing (not the stand-in): it appears as 3D.
  if (large && !tex && bank.has_source()) return;
  draw_fighter_portrait_shadowed(dl, tex, a, b, u, alpha, shadow_u, rim_col, uv0, uv1);
  if (tex && next.blend > 0.004f && assets::art_fade(tex, nullptr) >= 1.0f) {
    draw_fighter_portrait_shadowed(dl, tex, a, b, u, alpha * next.blend, 0.0f, rim_col, next.uv0, next.uv1);
  }
}

// The door's slanted fighter name (78u, 66u narrow) shrunk until the whole name fits the door:
// 22u in from the door's edge, with room on the far side for the slant's lean at the cap height
// and the (5, 5)u hard shadow. A fighter's name is never cut (MR. GAME & WATCH on a quarter-width
// door): it goes down to a third of its size before an ellipsis could show. `out` gets the text
// to draw; the returned type's tracking is scaled with its size, so measure_type matches the draw.
inline Type door_name_type(const theme::Fonts& f, float u, bool narrow, float door_w, const char* name, char* out,
                           size_t out_sz) {
  Type ct = theme::role(f, Role::DisplayM, u, narrow ? 66.0f : 78.0f);
  ct.font = theme::pick_font(f.bc800);
  const float lean = ct.slant ? theme::cap_height(ct.font, ct.px) * theme::kTanSlant : 0.0f;
  const float max_w = std::max(80.0f * u, door_w - 44.0f * u - 5.0f * u - lean);
  Type cf = ct;
  cf.px = theme::fit_text(ct, name, TextOpts{}, max_w, out, out_sz, 0.34f);
  if (cf.px != ct.px && ct.px > 0.0f) {
    cf.tracking = ct.tracking * cf.px / ct.px;
    cf.em = ct.em * cf.px / ct.px;
  }
  return cf;
}

// Downward small control caret (5x6u) used on HMN/CPU/N/A and nametag controls in CSS doors.
inline void draw_small_caret(ImDrawList* dl, ImVec2 center, float u, ImU32 col) {
  const float hw = 5.0f * u, hh = 3.0f * u;
  dl->AddTriangleFilled(ImVec2(center.x - hw, center.y - hh),
                        ImVec2(center.x + hw, center.y - hh),
                        ImVec2(center.x, center.y + hh), col);
}

// Reusable Main Stage Port Door (DIRECTION 6.5 & 6.8): top bar (46u), field (304u or scaled), bottom bar (54u).
// Supports HMN choosing/locked, CPU with 9 level blades (and expanded slider), Handicap, Teams, Open Slot,
// Nametag dropdown, HD 3D portrait + live 3D fighter view, and 80ms paper lock-in flash.
inline void draw_port_door(ImDrawList* dl, const theme::Fonts& f, assets::DiscAssetBank& bank,
                           const theme::SwissGrid& g, const MuRedesignedUiSnapshot& snap,
                           int port_idx, const MuRuiCssPort& cp, ImVec2 d0, ImVec2 d1,
                           float flash_alpha, float enter_alpha, bool is_ranked_face = false,
                           bool ranked_active_edge = false, const char* ranked_rank_badge = nullptr,
                           const char* ranked_code = nullptr, bool flip_fighter_left = false) {
  if (enter_alpha <= 0.01f) return;
  const float u = g.u;
  const float dw = d1.x - d0.x;
  const float dh = d1.y - d0.y;
  const bool is_open = (cp.kind == 3);
  const bool is_cpu = (cp.kind == 1);
  const int team = snap.css_is_teams ? (int)cp.team : -1;
  const ImU32 p_bright = theme::port_bright(port_idx, team, is_cpu, enter_alpha);
  const ImU32 p_deep = theme::port_deep(port_idx, team, is_cpu, enter_alpha);
  const int ckind = (!is_open && cp.char_kind < 26) ? (int)cp.char_kind : -1;

  const float top_h = 46.0f * u;
  const float bot_h = (is_cpu && cp.cpu_slider_open) ? 72.0f * u : 54.0f * u;
  // Offline the hand reaches the game's own team button through a straight door map
  // (css_door_warp_px), so the team chip is drawn on that button: from its left edge, as a fraction
  // of the door. The costume pips give it the right of the bar (a team sets the costume's colour).
  float team_frac = -1.0f;
  if (snap.css_is_teams && !snap.css_is_online && port_idx >= 0 && port_idx < 4) {
    const MuRuiCssDoorRects& zr = snap.css_door_zones[port_idx];
    const float zw = zr.door[1] - zr.door[0];
    if (zw > 1.0f && zr.team[1] > zr.team[0]) team_frac = std::clamp((zr.team[0] - zr.door[0]) / zw, 0.0f, 0.9f);
  }
  const ImVec2 f0(d0.x, d0.y + top_h);
  const ImVec2 f1(d1.x, d1.y - bot_h);

  // Outer backing
  theme::plate(dl, d0, d1, tok::ink800(enter_alpha));

  // ---- TOP BAR (46u, ink-900) ----
  theme::plate(dl, d0, ImVec2(d1.x, f0.y), tok::ink900(enter_alpha));
  {
    const float tmid = (d0.y + f0.y) * 0.5f;
    char ptok[8];
    std::snprintf(ptok, sizeof ptok, "P%d", port_idx + 1);
    float tx = d0.x + 14.0f * u;
    if (is_open) {
      // Outlined ghost port chip
      Type ct = theme::role(f, Role::Title, u, 20.0f);
      ct.font = theme::pick_font(f.bc800);
      const float tw = theme::text_width(ct.font, ct.px, ptok);
      const float cw = tw + 22.0f * u, ch = 28.0f * u;
      theme::blade_outline(dl, ImVec2(tx, tmid - ch * 0.5f), ImVec2(tx + cw, tmid + ch * 0.5f),
                           tok::ink500(enter_alpha), g.stroke(1.5f), tmid);
      const float ccap = theme::cap_height(ct.font, ct.px);
      theme::draw_text(dl, ct, ImVec2(std::round(tx + 11.0f * u), std::round(tmid + ccap * 0.5f)),
                       tok::haze(enter_alpha), ptok);
      tx += cw + 12.0f * u;
    } else {
      const float cw = theme::draw_chip(dl, f, ptok, ImVec2(tx, tmid + 14.0f * u), u,
                                        p_bright, tok::void_(enter_alpha), 28.0f, 20.0f);
      tx += cw + 12.0f * u;
    }

    if (is_ranked_face && ranked_rank_badge && ranked_rank_badge[0]) {
      theme::draw_chip(dl, f, ranked_rank_badge, ImVec2(tx, tmid + 13.0f * u), u,
                       tok::paper(enter_alpha), tok::void_(enter_alpha), 26.0f, 17.0f);
    } else {
      // A CPU door that plays as a pro (the player-type list) names the pro in place of "CPU".
      const char* type_name = (port_idx >= 0 && port_idx < 4) ? snap.css_type_name[port_idx] : "";
      const char* kind_s = is_open ? "N/A" : (is_cpu ? (type_name[0] ? type_name : "CPU") : "HMN");
      Type kt = theme::role(f, Role::Title, u, 20.0f);
      kt.tracking = 0.08f * kt.em;
      const float kcap = theme::cap_height(kt.font, kt.px);
      const float kw = theme::draw_text(dl, kt, ImVec2(std::round(tx), std::round(tmid + kcap * 0.5f)),
                                        is_open ? tok::haze(enter_alpha) : tok::paper(enter_alpha), kind_s,
                                        TextOpts{kt.tracking}, Affine{}, nullptr, true, false);
      draw_small_caret(dl, ImVec2(tx + kw + 10.0f * u, tmid + 1.0f * u), u, tok::haze(enter_alpha));
      tx += kw + 24.0f * u;

      // Teams color-cycle blade in top bar (DIRECTION 6.5)
      if (!is_open && snap.css_is_teams) {
        static const char* kTeamNames[3] = {"RED", "BLUE", "GRN"};
        const char* tn = (team >= 0 && team < 3) ? kTeamNames[team] : "TEAM";
        const float chip_x = team_frac >= 0.0f ? std::max(tx, std::round(d0.x + team_frac * dw + 8.0f * u)) : tx;
        theme::draw_chip(dl, f, tn, ImVec2(chip_x, tmid + 12.0f * u), u,
                         p_bright, tok::void_(enter_alpha), 24.0f, 15.0f);
      }
    }

    // Costume pips right-aligned (16x8u slanted blades)
    if (!is_open && ckind >= 0 && !is_ranked_face && team_frac < 0.0f) {
      const int n_cost = (cp.costume_count > 0 && cp.costume_count <= 6)
                             ? (int)cp.costume_count
                             : theme::default_costume_count(ckind);
      const float pip_w = 16.0f * u, pip_h = 8.0f * u, pip_g = 5.0f * u;
      float px = d1.x - 14.0f * u - pip_w;
      for (int c = n_cost - 1; c >= 0; --c) {
        const bool cur = (c == (int)cp.costume);
        theme::blade(dl, ImVec2(px, tmid - pip_h * 0.5f), ImVec2(px + pip_w, tmid + pip_h * 0.5f),
                     cur ? tok::paper(enter_alpha) : tok::ink600(enter_alpha), tmid);
        px -= pip_w + pip_g;
      }
    } else if (is_ranked_face && ranked_code && ranked_code[0]) {
      const Type mt = theme::role(f, Role::Mono, u);
      const float mcap = theme::cap_height(mt.font, mt.px);
      const float cw = measure_type(mt, ranked_code);
      theme::draw_text(dl, mt, ImVec2(std::round(d1.x - 14.0f * u - cw), std::round(tmid + mcap * 0.5f)),
                       tok::haze(enter_alpha), ranked_code);
    }
  }

  // ---- FIELD (304u) ----
  dl->PushClipRect(f0, f1, true);
  if (is_open) {
    // Open Slot (DIRECTION 6.5): ink-500 outline, diagonal hatch 22%, ghost numeral 14%. No words: the
    // header's N/A control is the door's label, and how to add a player is said once, in the seam.
    theme::hatch(dl, f0, f1, 1.5f * u, 23.0f * u, tok::ink500(0.22f * enter_alpha), (f0.y + f1.y) * 0.5f);
    dl->AddRect(f0, f1, tok::ink500(enter_alpha), 0.0f, 0, g.stroke(1.0f));
    char num_s[4];
    std::snprintf(num_s, sizeof num_s, "%d", port_idx + 1);
    Type nt = theme::role(f, Role::DisplayXXL, u, 300.0f);
    theme::draw_text(dl, nt, ImVec2(f0.x + 6.0f * u, f0.y + theme::ascent(nt.font, nt.px) - 34.0f * u),
                     tok::haze(0.14f * enter_alpha), num_s);
    // Centre mark (owner, 2026-12-05): an outlined diamond with a plus, drawn as shapes (the font has no
    // usable "+"). It says "a player can join here" without words; ink-500 like the outline.
    {
      const ImVec2 c(std::round((f0.x + f1.x) * 0.5f), std::round((f0.y + f1.y) * 0.5f));
      const float r = 34.0f * u, arm = 13.0f * u, sw = g.stroke(2.0f);
      dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y),
                        tok::ink800(0.85f * enter_alpha));
      dl->AddQuad(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y),
                  tok::ink500(enter_alpha), sw);
      dl->AddRectFilled(ImVec2(c.x - arm, c.y - sw * 0.5f), ImVec2(c.x + arm, c.y + sw * 0.5f),
                        tok::haze(enter_alpha));
      dl->AddRectFilled(ImVec2(c.x - sw * 0.5f, c.y - arm), ImVec2(c.x + sw * 0.5f, c.y + arm),
                        tok::haze(enter_alpha));
    }
  } else {
    // Active Door Field: 1. gradient -> 2. halftone -> 3. ghost numeral -> 4. fighter + shadow -> 5. series+name -> 6. flash
    draw_port_gradient_rect(dl, f0, f1, p_bright, p_deep);
    theme::halftone(dl, f0, f1, u, 0.48f * enter_alpha, true);

    // Ghost port numeral (300u sheared BC 900, void 20%)
    char num_s[4];
    std::snprintf(num_s, sizeof num_s, "%d", port_idx + 1);
    Type nt = theme::role(f, Role::DisplayXXL, u, 300.0f);
    const float num_x = flip_fighter_left ? (f1.x - 140.0f * u) : (f0.x + 6.0f * u);
    theme::draw_text(dl, nt, ImVec2(num_x, f0.y + theme::ascent(nt.font, nt.px) - 34.0f * u),
                     tok::void_(0.20f * enter_alpha), num_s);

    // Fighter window (300 x 304u, 10u in from right edge on 16:9, 0u on 4:3, bottom on bottom bar)
    if (ckind >= 0) {
      const float fw = std::min(300.0f * u, dw * 0.88f);
      const float fh = f1.y - f0.y;
      const float pad_side = g.is_narrow ? 0.0f : 10.0f * u;
      const ImVec2 wa = flip_fighter_left ? ImVec2(f0.x + pad_side, f0.y) : ImVec2(f1.x - pad_side - fw, f0.y);
      const ImVec2 wb = ImVec2(wa.x + fw, f0.y + fh);
      const float fig_alpha = (cp.locked ? 1.0f : 0.55f) * enter_alpha;

      // Live 3D fighter path (all 4 doors when MU_RUI_FLAG_LIVE3D active; preserves slot 0 debug for tests)
      bool live_shown = false;
      if (!is_ranked_face && (snap.active_flags & MU_RUI_FLAG_LIVE3D) && snap.snapshot_version >= 5 &&
          port_idx >= 0 && port_idx < gx::live_view::kSlots) {
        const float fb = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
        ImVec2 la, lb;
        int px[4];
        live_rect(wa, wb, fb, &la, &lb, px);
        gx::live_view::request(port_idx, px[2] - px[0], px[3] - px[1]);
        const MuRuiCssLive& lv = snap.css_live[port_idx];
        gx::live_view::expect(port_idx, lv.live_state == MU_RUI_LIVE_READY, lv.live_kind, lv.live_costume, (uint8_t)lv.live_seq);
        gx::live_view::View view;
        const bool have = gx::live_view::get(port_idx, &view);
        if (port_idx == 0) {
          auto& dbg = live_door_debug();
          dbg.kind = ckind; dbg.state = lv.live_state; dbg.age = have ? view.age : ~0u;
          dbg.view_kind = have ? (int)view.kind : -1; dbg.texture = have ? view.texture : 0;
          dbg.view_seq = have ? (int)view.seq : -1; dbg.anim = lv.live_anim;
          dbg.x0 = (float)px[0]; dbg.y0 = (float)px[1]; dbg.x1 = (float)px[2]; dbg.y1 = (float)px[3];
        }
        if (live_view_current(cp.locked != 0, lv, cp.char_kind, cp.costume, view, have)) {
          const float off_px = std::round(8.0f * u * fb) / fb;
          dl->AddImage(ImTextureRef((ImTextureID)view.texture), ImVec2(la.x + off_px, la.y + off_px),
                       ImVec2(lb.x + off_px, lb.y + off_px), ImVec2(0, 0), ImVec2(1, 1), tok::void_(0.45f * fig_alpha));
          dl->AddImage(ImTextureRef((ImTextureID)view.texture), la, lb, ImVec2(0, 0), ImVec2(1, 1),
                       IM_COL32(255, 255, 255, (int)std::lround(255.0f * fig_alpha)));
          live_shown = true;
        }
        if (port_idx == 0) live_door_debug().shown = live_shown;
      }

      if (!live_shown) {
        // The still portrait by default. With "Live 3D fighters" on (MU_RUI_FLAG_LIVE3D), locked fighters
        // loop their idle (Motion Full); a hovering cursor keeps the still, so sweeping the roster never
        // queues a bake per fighter passed over.
        // Also where the game's own view is not offered (Direct3D 11, Vulkan, DLSS, frame generation, path tracing, a
        // Friends room): the host's GPU fighter animates on every backend (owner 12-20: no setting to explain).
        const bool live_on = (snap.active_flags & MU_RUI_FLAG_LIVE3D) != 0 ||
                             (gx::redesigned_ui::live3d_wanted() && bank.live_fighters_available());
        // X / Y: the new costume's HD portrait takes a few frames to load. Until it is in, the door
        // keeps the costume it showed (the slot would show the disc's small picture in between).
        constexpr int kDoors = 6;   // up to six ports (Triples)
        static int held_ck[kDoors] = {-1, -1, -1, -1, -1, -1}, held_cost[kDoors] = {};
        int show_cost = cp.costume;
        if (port_idx >= 0 && port_idx < kDoors) {
          if (held_ck[port_idx] == ckind && held_cost[port_idx] != (int)cp.costume &&
              bank.csp_portrait_pending(ckind, cp.costume)) {
            show_cost = held_cost[port_idx];
            bank.prefetch_fighter_costumes(ckind);   // the next X / Y finds its costume ready
          } else {
            held_ck[port_idx] = ckind;
            held_cost[port_idx] = cp.costume;
          }
        }
        draw_fighter_animated_shadowed(dl, bank, ckind, show_cost, wa, wb, u, fig_alpha, 8.0f, p_bright,
                                       cp.locked != 0 && live_on, false, port_idx);
        // Locked in: bake the other costumes' portraits and swatches now, so X/Y cycling is instant
        if (cp.locked) {
          bank.prefetch_fighter_costumes(ckind);
          bank.prefetch_rendered_still(ckind, cp.costume);   // the VS splash's 3D figure, ready on its first frame
        }
      }

      // Series eyebrow + 78u slanted character name IN FRONT of fighter (DIRECTION 6.5)
      const auto& fi = theme::fighter_info(ckind);
      char name_fit[40];
      const Type cf = door_name_type(f, u, g.is_narrow, dw, fi.upper_name, name_fit, sizeof name_fit);
      const float nw = measure_type(cf, name_fit);
      const float ccap = theme::cap_height(cf.font, cf.px);
      const float nx = flip_fighter_left ? std::round(f1.x - 22.0f * u - nw) : std::round(f0.x + 22.0f * u);
      const float nbase = std::round(f1.y - 16.0f * u);

      // Series eyebrow (Label 14u void 78%, upright)
      const Type st = theme::role(f, Role::Label, u, 14.0f);
      TextOpts so; so.tracking = st.tracking; so.upper = true;
      const float sw = measure_type(st, fi.series_name, so);
      const float sx = flip_fighter_left ? std::round(f1.x - 22.0f * u - sw) : nx;
      theme::draw_text(dl, st, ImVec2(sx, std::round(nbase - ccap - 10.0f * u)),
                       tok::void_(0.78f * enter_alpha), fi.series_name, so);

      // Hard (5, 5)u void 55% shadow + crisp paper name
      theme::draw_text(dl, cf, ImVec2(nx + 5.0f * u, nbase + 5.0f * u),
                       tok::void_(0.55f * enter_alpha), name_fit);
      theme::draw_text(dl, cf, ImVec2(nx, nbase), tok::paper(enter_alpha), name_fit);
    } else if (cp.sel_icon == 25) {
      Type ct = theme::role(f, Role::DisplayM, u, g.is_narrow ? 56.0f : 72.0f);
      ct.font = theme::pick_font(f.bc800);
      const float nx = std::round(f0.x + 22.0f * u);
      const float nbase = std::round(f1.y - 16.0f * u);
      theme::draw_text(dl, ct, ImVec2(nx + 5.0f * u, nbase + 5.0f * u), tok::void_(0.55f * enter_alpha), "RANDOM");
      theme::draw_text(dl, ct, ImVec2(nx, nbase), tok::paper(enter_alpha), "RANDOM");
    } else {
      const Type mt = theme::role(f, Role::Mono, u);
      theme::draw_text(dl, mt, ImVec2(std::round(f0.x + 22.0f * u), std::round(f1.y - 24.0f * u)),
                       tok::void_(0.72f * enter_alpha), "SELECT FIGHTER");
    }

    // 80ms micro paper flash on lock-in (DIRECTION 6.5)
    if (flash_alpha > 0.01f) {
      theme::plate(dl, f0, f1, tok::paper(0.65f * flash_alpha * enter_alpha));
    }
  }
  dl->PopClipRect();

  // ---- BOTTOM BAR (54u, or 72u while CPU slider open; ink-900 + 3u port top edge) ----
  theme::plate(dl, ImVec2(d0.x, f1.y), d1, tok::ink900(enter_alpha));
  theme::plate(dl, ImVec2(d0.x, f1.y), ImVec2(d1.x, f1.y + 3.0f * u),
               is_open ? tok::ink600(enter_alpha) : p_bright);
  {
    const float bmid = (f1.y + 3.0f * u + d1.y) * 0.5f;
    const Type mt = theme::role(f, Role::Mono, u);
    TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);

    if (is_open) {
      // No words in an open door's bar (6.5). The branch stays so an open door never takes the HMN one.
    } else if ((is_cpu || cp.handicap_active != 0) && !is_ranked_face) {
      const bool is_hc = (cp.handicap_active != 0);
      const int val = std::clamp<int>(is_hc ? cp.handicap_level : cp.cpu_level, 1, 9);
      const bool expanded = (is_cpu && cp.cpu_slider_open != 0);
      const Type lt = theme::role(f, Role::Label, u, 13.0f);
      TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
      const float lcap = theme::cap_height(lt.font, lt.px);
      float lx = d0.x + 14.0f * u;
      lx += theme::draw_text(dl, lt, ImVec2(std::round(lx), std::round(bmid + lcap * 0.5f)),
                             tok::haze(enter_alpha), is_hc ? "HANDICAP" : "LEVEL", lo) + 10.0f * u;
      const float bw = (expanded ? 20.0f : (g.is_narrow ? 10.0f : 12.0f)) * u;
      const float bh = (expanded ? 28.0f : 18.0f) * u;
      const float bg = 3.0f * u;
      for (int k = 0; k < 9; ++k) {
        theme::blade(dl, ImVec2(lx, bmid - bh * 0.5f), ImVec2(lx + bw, bmid + bh * 0.5f),
                     (k < val) ? tok::paper(enter_alpha) : tok::ink600(enter_alpha), bmid);
        lx += bw + bg;
      }
      char vs[6];
      std::snprintf(vs, sizeof vs, "%d", val);
      const Type vt = theme::role(f, Role::Title, u, expanded ? 32.0f : 26.0f);
      const float vcap = theme::cap_height(vt.font, vt.px);
      theme::draw_text(dl, vt, ImVec2(std::round(lx + 6.0f * u), std::round(bmid + vcap * 0.5f)),
                       tok::paper(enter_alpha), vs, TextOpts{0.0f, true}, Affine{}, nullptr, true, false);
      // Right: [ok diamond] LOCKED (diamond only on 4:3 per 6.5)
      if (cp.locked && !expanded) {
        if (g.is_narrow) {
          theme::diamond(dl, ImVec2(d1.x - 18.0f * u, bmid), 8.0f * u, tok::ok(enter_alpha));
        } else {
          const float lw = measure_type(mt, "LOCKED", mo_o);
          const float sx = d1.x - 16.0f * u - lw;
          theme::diamond(dl, ImVec2(sx - 12.0f * u, bmid), 8.0f * u, tok::ok(enter_alpha));
          theme::draw_text(dl, mt, ImVec2(std::round(sx), std::round(bmid + mcap * 0.5f)),
                           tok::ok(enter_alpha), "LOCKED", mo_o);
        }
      }
    } else {
      // HMN bottom bar: nametag + caret left, LOCKED / CHOOSING right
      char tag_s[32];
      if (cp.nametag[0]) upper_ascii(tag_s, sizeof tag_s, cp.nametag);
      else if (snap.css_is_online && port_idx == 0 && snap.css_online_local_tag[0]) upper_ascii(tag_s, sizeof tag_s, snap.css_online_local_tag);
      else if (snap.css_is_online && port_idx == 1 && snap.css_online_opp_tag[0]) upper_ascii(tag_s, sizeof tag_s, snap.css_online_opp_tag);
      else std::snprintf(tag_s, sizeof tag_s, "PLAYER %d", port_idx + 1);

      const char* st_word = cp.locked ? "LOCKED" : "CHOOSING";
      const float st_w = is_ranked_face ? 0.0f : (measure_type(mt, st_word, mo_o) + 24.0f * u);
      const float max_tw = std::max(60.0f * u, dw - 48.0f * u - st_w);
      Type tt = theme::role(f, Role::Title, u, 28.0f);
      tt.tracking = 0.05f * tt.em;
      char tag_fit[32];
      Type tf = tt;
      tf.px = theme::fit_text(tt, tag_s, TextOpts{tt.tracking}, max_tw, tag_fit, sizeof tag_fit);
      const float tcap = theme::cap_height(tf.font, tf.px);
      const float tw = theme::draw_text(dl, tf, ImVec2(std::round(d0.x + 16.0f * u), std::round(bmid + tcap * 0.5f)),
                                        tok::paper(enter_alpha), tag_fit, TextOpts{tt.tracking},
                                        Affine{}, nullptr, true, false);
      if (!is_ranked_face) {
        draw_small_caret(dl, ImVec2(d0.x + 16.0f * u + tw + 11.0f * u, bmid + 1.0f * u), u, tok::haze(enter_alpha));
        const float sw = measure_type(mt, st_word, mo_o);
        const float sx = d1.x - 16.0f * u - sw;
        if (cp.locked) {
          theme::diamond(dl, ImVec2(sx - 12.0f * u, bmid), 8.0f * u, tok::ok(enter_alpha));
          theme::draw_text(dl, mt, ImVec2(std::round(sx), std::round(bmid + mcap * 0.5f)),
                           tok::ok(enter_alpha), st_word, mo_o);
        } else {
          theme::draw_text(dl, mt, ImVec2(std::round(sx), std::round(bmid + mcap * 0.5f)),
                           tok::haze(enter_alpha), st_word, mo_o);
        }
      }
    }
  }

  // Ranked Set active-turn 6u signal edge (DIRECTION 6.8)
  if (ranked_active_edge) {
    const float ew = 6.0f * u;
    dl->AddRect(d0, d1, tok::signal(enter_alpha), 0.0f, 0, ew);
  }

  // Name tag dropdown plate growing upward from bottom bar (DIRECTION 6.5)
  if (!is_open && !is_ranked_face && cp.tag_dropdown_open != 0) {
    const int cnt = std::clamp<int>(cp.tag_dropdown_count, 0, 8);
    if (cnt > 0) {
      const float row_h = 34.0f * u;
      const float hdr_h = 28.0f * u;
      const float drop_w = std::min(dw, std::max(220.0f * u, dw * 0.65f));
      const float drop_h = hdr_h + (float)cnt * row_h + 8.0f * u;
      const ImVec2 pa(d0.x, f1.y - drop_h);
      const ImVec2 pb(d0.x + drop_w, f1.y);
      theme::plate(dl, ImVec2(pa.x + 8.0f * u, pa.y + 8.0f * u), ImVec2(pb.x + 8.0f * u, pb.y + 8.0f * u),
                   tok::void_(tok::kHardShadow));
      theme::plate(dl, pa, pb, tok::ink900(0.97f));
      dl->AddRect(pa, pb, tok::ink500(), 0.0f, 0, g.stroke(1.0f));
      const Type mt = theme::role(f, Role::Mono, u);
      theme::draw_text(dl, mt, ImVec2(std::round(pa.x + 14.0f * u), std::round(pa.y + 19.0f * u)),
                       tok::haze(), "NAME TAG");
      dl->AddRectFilled(ImVec2(pa.x, pa.y + hdr_h), ImVec2(pb.x, pa.y + hdr_h + g.stroke(1.0f)), tok::paper(0.14f));
      const Type rt = theme::role(f, Role::Title, u, 26.0f);
      const float rcap = theme::cap_height(rt.font, rt.px);
      for (int r = 0; r < cnt; ++r) {
        const float ry0 = pa.y + hdr_h + 4.0f * u + (float)r * row_h;
        const float ry1 = ry0 + row_h;
        const bool sel = (r == (int)cp.tag_dropdown_sel);
        if (sel) theme::plate(dl, ImVec2(pa.x + 4.0f * u, ry0), ImVec2(pb.x - 8.0f * u, ry1), p_bright);
        const char* entry = cp.tag_dropdown_entries[r][0] ? cp.tag_dropdown_entries[r] : "---";
        theme::draw_text(dl, rt, ImVec2(std::round(pa.x + 14.0f * u), std::round((ry0 + ry1) * 0.5f + rcap * 0.5f)),
                         sel ? tok::void_() : tok::paper(), entry, TextOpts{}, Affine{}, nullptr, true, false);
      }
      // 3u scroll rail on right
      theme::plate(dl, ImVec2(pb.x - 5.0f * u, pa.y + hdr_h + 4.0f * u), ImVec2(pb.x - 2.0f * u, pb.y - 4.0f * u),
                   tok::ink600());
    }
  }
}

// ============================================================================================
// Stage Metadata, Hand-Verified Legal Facts/Schematics & Auto-Parsed 29-Stage Blueprint Drawer
// ============================================================================================
struct LegalStageFacts {
  int icon_idx;
  const char* legality;       // "STARTER", "COUNTERPICK"
  const char* legal_sub;      // "TOURNAMENT LEGAL · 02 OF 06"
  const char* origin_game;
  const char* origin_sub;
  float ledge_to_ledge;
  int platforms;
  float ceiling;
  float side_blast;
  // Section outline (world units, floor at y=0, x=0 centre) from the retail GrXx.dat coll_data (neutral
  // Pokemon Stadium form): the top surface from left ledge to right ledge (top_n points), then around
  // the underside. Platforms are {x0, x1, y}.
  const float* outline;
  int outline_n;              // point count (x, y pairs)
  int top_n;
  int plat_n;
  float plats[3][3];
  bool plats_move;            // Fountain of Dreams: side platforms start here and then rise and sink
};

namespace legal_outline {
// clang-format off
inline constexpr float kFD[] = {-85.57f, 0.0f, 85.57f, 0.0f, 85.57f, -10.5f, 65.80f, -20.45f, 65.84f, -31.34f,
  61.42f, -47.37f, 53.77f, -54.26f, 47.46f, -55.39f, -47.46f, -55.39f, -53.77f, -54.26f, -61.42f, -47.37f,
  -65.84f, -31.34f, -65.80f, -20.45f, -85.57f, -10.5f};
inline constexpr float kBF[] = {-68.4f, 0.0f, 68.4f, 0.0f, 64.98f, -6.0f, 35.6f, -18.0f, 38.0f, -21.2f, 32.8f, -24.8f,
  30.4f, -28.8f, 29.2f, -34.8f, 10.4f, -40.0f, 10.32f, -31.26f, -10.32f, -31.26f, -10.4f, -40.0f, -29.2f, -34.8f,
  -30.4f, -28.8f, -32.8f, -24.8f, -38.0f, -21.2f, -35.6f, -18.0f, -64.98f, -6.0f};
inline constexpr float kYS[] = {-56.0f, -3.5f, -39.2f, 0.0f, 39.2f, 0.0f, 56.0f, -3.5f, 56.0f, -6.65f, 54.95f, -7.7f, 53.72f, -10.5f,
  52.67f, -12.25f, 52.67f, -26.95f, 53.72f, -28.0f, 53.72f, -29.75f, 52.67f, -30.8f, 52.67f, -46.2f, 53.72f, -47.25f,
  53.72f, -90.0f, -54.6f, -90.0f, -54.6f, -47.25f, -52.67f, -45.33f, -52.67f, -30.8f, -53.72f, -29.75f, -53.72f, -28.0f,
  -52.67f, -26.95f, -52.67f, -12.25f, -53.72f, -10.5f, -54.95f, -7.7f, -56.0f, -6.65f};
inline constexpr float kDL[] = {-77.27f, 0.0f, 77.27f, 0.0f, 76.34f, -11.04f, 65.76f, -35.76f, -65.76f, -35.76f,
  -76.34f, -11.04f};
inline constexpr float kFoD[] = {-63.35f, 0.62f, -53.58f, 0.62f, -51.26f, 0.0f, 51.26f, 0.0f, 53.58f, 0.62f,
  63.35f, 0.62f, 63.26f, -4.4f, 59.48f, -14.66f, 56.87f, -19.55f,
  54.93f, -26.12f, 51.91f, -32.21f, 47.6f, -37.48f, 41.18f, -41.91f, 30.56f, -45.16f, 18.91f, -48.67f, 12.96f, -54.28f,
  10.17f, -61.97f, 8.68f, -71.83f, 8.5f, -90.0f, -8.5f, -90.0f, -8.68f, -71.83f, -10.17f, -61.97f, -12.96f, -54.28f,
  -18.91f, -48.67f, -30.56f, -45.16f, -41.18f, -41.91f, -47.6f, -37.48f, -51.91f, -32.21f, -54.93f, -26.12f,
  -56.87f, -19.55f, -59.48f, -14.66f, -63.26f, -4.4f};
inline constexpr float kPS[] = {-87.75f, 0.0f, 87.75f, 0.0f, 87.75f, -4.0f, 73.75f, -15.0f, 73.75f, -17.5f, 60.0f, -17.5f,
  60.0f, -38.0f, 15.0f, -60.0f, 15.0f, -90.0f, -15.0f, -90.0f, -15.0f, -60.0f, -60.0f, -38.0f, -60.0f, -17.5f,
  -73.75f, -17.5f, -73.75f, -15.0f, -87.75f, -4.0f};
// clang-format on
}  // namespace legal_outline

template <size_t N>
constexpr int kPts(const float (&)[N]) { return (int)(N / 2); }

inline const LegalStageFacts* legal_stage_facts(int icon_idx) {
  namespace lo = legal_outline;
  // Facts and geometry checked against the disc's coll_data, map_head blast-zone joints and
  // yakumono_param (Fountain of Dreams' side platforms start at 0.75 * (20 + 1.5) and 0.75 * (28 + 1.5)).
  static const LegalStageFacts kLegal[6] = {
    {25, "STARTER",     "TOURNAMENT LEGAL · 01 OF 06", "SUPER SMASH BROS. MELEE", "SPECIAL STAGES",
     171.1f, 0, 188.0f, 246.0f, lo::kFD, kPts(lo::kFD), 2, 0, {}, false},
    {24, "STARTER",     "TOURNAMENT LEGAL · 02 OF 06", "SUPER SMASH BROS. MELEE", "SPECIAL STAGES",
     136.8f, 3, 200.0f, 224.0f, lo::kBF, kPts(lo::kBF), 2, 3, {{-57.6f, -20.0f, 27.2f}, {20.0f, 57.6f, 27.2f}, {-18.8f, 18.8f, 54.4f}}, false},
    { 6, "STARTER",     "TOURNAMENT LEGAL · 03 OF 06", "YOSHI'S STORY",           "NINTENDO 64",
     112.0f, 3, 168.0f, 175.7f, lo::kYS, kPts(lo::kYS), 4, 3, {{-59.5f, -28.0f, 23.45f}, {28.0f, 59.5f, 23.45f}, {-15.75f, 15.75f, 42.0f}}, false},
    {26, "STARTER",     "TOURNAMENT LEGAL · 04 OF 06", "SUPER SMASH BROS.",       "PAST STAGES",
     154.5f, 3, 250.0f, 255.0f, lo::kDL, kPts(lo::kDL), 2, 3, {{-61.39f, -31.73f, 30.14f}, {31.70f, 63.07f, 30.24f}, {-19.02f, 19.02f, 51.43f}}, false},
    { 8, "STARTER",     "TOURNAMENT LEGAL · 05 OF 06", "KIRBY'S ADVENTURE",       "NES",
     126.7f, 3, 202.5f, 198.75f, lo::kFoD, kPts(lo::kFoD), 6, 3, {{-49.5f, -21.0f, 16.125f}, {21.0f, 49.5f, 22.125f}, {-14.25f, 14.25f, 42.75f}}, true},
    {18, "COUNTERPICK", "TOURNAMENT LEGAL · 06 OF 06", "POKEMON STADIUM",         "NINTENDO 64",
     175.5f, 2, 180.0f, 230.0f, lo::kPS, kPts(lo::kPS), 2, 2, {{-55.0f, -25.0f, 25.0f}, {25.0f, 55.0f, 25.0f}, {0, 0, 0}}, false},
  };
  for (const auto& f : kLegal) {
    if (f.icon_idx == icon_idx) return &f;
  }
  return nullptr;
}

// Poke Floats and Icicle Mountain scroll: no single section describes them.
inline bool scrolling_stage(int icon_idx) { return icon_idx == 19 || icon_idx == 22; }

// Draws a partial stroke polyline revealing [0..progress] of its total arc length (700ms swift draw-on).
inline void draw_polyline_reveal(ImDrawList* dl, const ImVec2* pts, int n, float progress, ImU32 col, float thick) {
  if (n < 2 || progress <= 0.001f) return;
  if (progress >= 0.999f) {
    dl->AddPolyline(pts, n, col, 0, thick);
    return;
  }
  float total = 0.0f;
  for (int i = 0; i + 1 < n; ++i) {
    const float dx = pts[i + 1].x - pts[i].x, dy = pts[i + 1].y - pts[i].y;
    total += std::sqrt(dx * dx + dy * dy);
  }
  if (total <= 0.01f) return;
  float rem = total * progress;
  for (int i = 0; i + 1 < n && rem > 0.0f; ++i) {
    const float dx = pts[i + 1].x - pts[i].x, dy = pts[i + 1].y - pts[i].y;
    const float seg = std::sqrt(dx * dx + dy * dy);
    if (seg <= 0.001f) continue;
    if (rem >= seg) {
      dl->AddLine(pts[i], pts[i + 1], col, thick);
      rem -= seg;
    } else {
      const float f = rem / seg;
      dl->AddLine(pts[i], ImVec2(pts[i].x + dx * f, pts[i].y + dy * f), col, thick);
      rem = 0.0f;
    }
  }
}

// Stage Select animated blueprint section schematic (DIRECTION 6.7):
// Uses auto-parsed 29-stage GrXx.dat collision data from DiscAssetBank::stage_schematic when available,
// with hand-verified legal Melee decomp data fallback!
inline void draw_stage_schematic(ImDrawList* dl, const theme::Fonts& f, assets::DiscAssetBank& bank,
                                 const theme::SwissGrid& g, ImVec2 s0, ImVec2 s1, int icon_idx,
                                 float draw_age, float random_cycle_age, bool hover_valid, float alpha) {
  if (alpha <= 0.01f || !hover_valid) return;   // 6.7: no hover, no schematic
  const float u = g.u;
  const float sw = s1.x - s0.x, sh = s1.y - s0.y;
  const float world_scale = (g.is_narrow ? 1.2f : 1.6f) * u;

  // Panel backing + 1u blueprint border + quarter grid
  theme::plate(dl, s0, s1, tok::ink900(0.72f * alpha));
  dl->AddRect(s0, s1, tok::blueprint(0.60f * alpha), 0.0f, 0, g.stroke(1.0f));
  const ImU32 grid_c = tok::ink500(0.75f * alpha);
  const float gw = g.stroke(1.0f);
  dl->AddLine(ImVec2(s0.x, s0.y + sh * 0.5f), ImVec2(s1.x, s0.y + sh * 0.5f), grid_c, gw);
  for (int k = 1; k <= 3; ++k) {
    const float gx = s0.x + sw * (0.25f * (float)k);
    dl->AddLine(ImVec2(gx, s0.y), ImVec2(gx, s1.y), grid_c, gw);
  }

  // Label type for the marks inside the drawing. No caption and no scale note (6.7).
  const Type mt = theme::role(f, Role::Mono, u, 12.0f);
  TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
  const float mcap = theme::cap_height(mt.font, mt.px);

  // Random cycles the 6 legal stage outlines every 400ms with no tween (DIRECTION 6.7), drawn dim and
  // without heights or dimension lines (they would read as one stage's facts), under a "?" and the pool name.
  static constexpr int kLegalOrder[6] = {25, 24, 6, 26, 8, 18};
  const bool random_pool = (icon_idx == 29);
  int effective_icon = icon_idx;
  float reveal = 1.0f;
  if (random_pool) {
    const int step = (int)std::floor(std::max(0.0f, random_cycle_age) / 0.400f) % 6;
    effective_icon = kLegalOrder[step];
  } else {
    reveal = mo::full() ? mo::swift(mo::clamp01(draw_age / mo::kSignature)) : 1.0f;
  }
  const float geo_a = random_pool ? 0.35f * alpha : alpha;

  const LegalStageFacts* legal = legal_stage_facts(effective_icon);
  const host::hsd_render::StageSchematic* auto_s = (effective_icon >= 0 && effective_icon < 29)
                                                       ? bank.stage_schematic(effective_icon)
                                                       : nullptr;
  const bool scrolling = scrolling_stage(effective_icon);
  const bool use_auto = (auto_s && auto_s->valid && !auto_s->segments.empty() && !legal && !scrolling);

  dl->PushClipRect(ImVec2(s0.x + 2.0f, s0.y + 2.0f), ImVec2(s1.x - 2.0f, s1.y - 2.0f), true);
  const float cx = (s0.x + s1.x) * 0.5f;
  const float floor_y = s0.y + sh * 0.66f;

  if (legal) {
    auto to_px = [&](float wx, float wy) {
      return ImVec2(cx + wx * world_scale, floor_y - wy * world_scale);
    };
    // Real section outline: blueprint 18% fill + 3u paper stroke (the underside runs off the panel).
    ImVec2 body[40];
    const int bn = std::min(legal->outline_n, 39);
    for (int i = 0; i < bn; ++i) body[i] = to_px(legal->outline[i * 2], legal->outline[i * 2 + 1]);
    if (reveal > 0.15f) {
      dl->AddConcavePolyFilled(body, bn, tok::blueprint(0.18f * std::min(1.0f, (reveal - 0.15f) / 0.5f) * geo_a));
    }
    body[bn] = body[0];
    draw_polyline_reveal(dl, body, bn + 1, reveal, tok::paper(geo_a), std::max(2.0f, 3.0f * u));
    const ImVec2 ledge_l = body[0], ledge_r = body[std::max(1, legal->top_n - 1)];

    // Platforms in 4u signal yellow
    for (int i = 0; i < legal->plat_n; ++i) {
      const ImVec2 p[2] = {to_px(legal->plats[i][0], legal->plats[i][2]),
                           to_px(legal->plats[i][1], legal->plats[i][2])};
      draw_polyline_reveal(dl, p, 2, reveal, tok::signal(geo_a), std::max(2.5f, 4.0f * u));
    }

    // Dimension line to the right side platform, height labels for the others
    if (legal->plat_n >= 2 && !random_pool) {
      const float py_side = to_px(0.0f, legal->plats[1][2]).y;
      const float dim_x = std::max(ledge_r.x, to_px(legal->plats[1][1], 0.0f).x) + 18.0f * u;
      if (dim_x + 48.0f * u < s1.x) {
        dl->AddLine(ImVec2(dim_x, py_side), ImVec2(dim_x + 24.0f * u, py_side), tok::haze(alpha), gw);
        dl->AddLine(ImVec2(dim_x, floor_y), ImVec2(dim_x + 24.0f * u, floor_y), tok::haze(alpha), gw);
        dl->AddLine(ImVec2(dim_x + 12.0f * u, py_side), ImVec2(dim_x + 12.0f * u, floor_y), tok::haze(alpha), gw);
        char ds[16];
        std::snprintf(ds, sizeof ds, "%.1f", legal->plats[1][2]);
        theme::draw_text(dl, mt, ImVec2(std::round(dim_x + 30.0f * u), std::round((py_side + floor_y) * 0.5f + mcap * 0.5f)),
                         tok::haze(alpha), ds, mo_o);
      }
      if (std::fabs(legal->plats[0][2] - legal->plats[1][2]) > 0.05f) {
        char ls[16];
        std::snprintf(ls, sizeof ls, "%.1f", legal->plats[0][2]);
        const ImVec2 pl = to_px(legal->plats[0][0], legal->plats[0][2]);
        const float lw = measure_type(mt, ls, mo_o);
        theme::draw_text(dl, mt, ImVec2(std::round(pl.x - 8.0f * u - lw), std::round(pl.y + mcap * 0.5f)),
                         tok::haze(alpha), ls, mo_o);
      }
    }
    if (legal->plat_n >= 3 && !random_pool) {
      const ImVec2 top_r = to_px(legal->plats[2][1], legal->plats[2][2]);
      char ts[16];
      std::snprintf(ts, sizeof ts, "%.1f", legal->plats[2][2]);
      theme::draw_text(dl, mt, ImVec2(std::round(top_r.x + 8.0f * u), std::round(top_r.y + mcap * 0.5f)),
                       tok::signal(alpha), ts, mo_o);
    }
    if (legal->plats_move && !random_pool) {
      theme::draw_text(dl, mt, ImVec2(std::round(s0.x + 14.0f * u), std::round(s0.y + 18.0f * u + mcap * 2.0f)),
                       tok::haze(alpha), "SIDE PLATFORMS MOVE", mo_o);
    }
    // Ledge dots (paper)
    if (reveal > 0.05f) {
      const float lr = 4.5f * u;
      dl->AddCircleFilled(ledge_l, lr, tok::paper(geo_a), 16);
      dl->AddCircleFilled(ledge_r, lr, tok::paper(geo_a), 16);
    }
  } else if (use_auto) {
    // Auto-parsed GrXx.dat collision schematic for all 23 casual stages!
    const float bw = std::max(20.0f, auto_s->bounds_max_x - auto_s->bounds_min_x);
    const float bh = std::max(12.0f, auto_s->bounds_max_y - auto_s->bounds_min_y);
    const float fit_x = (sw - 48.0f * u) / bw;
    const float fit_y = (sh - 46.0f * u) / bh;
    const float sc = std::min(world_scale, std::min(fit_x, fit_y));
    const float mid_wx = 0.5f * (auto_s->bounds_min_x + auto_s->bounds_max_x);
    const float mid_wy = 0.5f * (auto_s->bounds_min_y + auto_s->bounds_max_y);
    const float mid_py = s0.y + sh * 0.56f;
    auto to_px = [&](float wx, float wy) {
      return ImVec2(cx + (wx - mid_wx) * sc, mid_py - (wy - mid_wy) * sc);
    };
    const int n_seg = (int)auto_s->segments.size();
    const int show_n = std::max(1, (int)std::ceil((float)n_seg * reveal));
    for (int i = 0; i < show_n && i < n_seg; ++i) {
      const auto& seg = auto_s->segments[(size_t)i];
      const ImVec2 a = to_px(seg.x0, seg.y0), b = to_px(seg.x1, seg.y1);
      if (seg.kind == 1) {
        dl->AddLine(a, b, tok::signal(alpha), std::max(2.0f, 3.5f * u));
      } else if (seg.kind == 0) {
        dl->AddLine(a, b, tok::paper(alpha), std::max(2.0f, 3.0f * u));
      } else {
        dl->AddLine(a, b, tok::paper(0.55f * alpha), std::max(1.2f, 1.8f * u));
      }
      if (seg.is_ledge) {
        // The grab point is the segment's outer end (away from the stage's middle).
        const bool a_outer = std::fabs(seg.x0 - mid_wx) >= std::fabs(seg.x1 - mid_wx);
        dl->AddCircleFilled(a_outer ? a : b, 3.8f * u, tok::paper(alpha), 12);
      }
    }
  } else {
    // Fallback when no disc is mounted on a casual stage (DIRECTION 6.7), or a stage with no layout
    // to draw: its floats or ice climb scroll past, so the archive's parts all sit on top of each other.
    const char* msg = scrolling ? "SCROLLING STAGE" : "NO SCHEMATIC";
    const float mw = measure_type(mt, msg, mo_o);
    theme::draw_text(dl, mt, ImVec2(std::round(cx - mw * 0.5f), std::round(s0.y + sh * 0.55f + mcap * 0.5f)),
                     tok::haze(0.85f * alpha), msg, mo_o);
  }
  if (random_pool) {
    const theme::Type qt = theme::role(f, Role::DisplayXXL, u, 72.0f);
    const float qw = measure_type(qt, "?");
    const float qcap = theme::cap_height(qt.font, qt.px);
    const float qcy = s0.y + sh * 0.50f;
    theme::draw_text(dl, qt, ImVec2(std::round(cx - qw * 0.5f + 4.0f * u), std::round(qcy + qcap * 0.5f + 4.0f * u)),
                     tok::void_(0.55f * alpha), "?");
    theme::draw_text(dl, qt, ImVec2(std::round(cx - qw * 0.5f), std::round(qcy + qcap * 0.5f)), tok::paper(alpha), "?");
    const char* pool = "LEGAL POOL";
    const float pw = measure_type(mt, pool, mo_o);
    theme::draw_text(dl, mt, ImVec2(std::round(s1.x - 14.0f * u - pw), std::round(s1.y - 12.0f * u)),
                     tok::haze(alpha), pool, mo_o);
  }
  dl->PopClipRect();
}

// Reusable Main Stage Loading Band Screen (DIRECTION 6.1 & mockups/loading.html).
// Uses the EXACT READY banner geometry (y 440..640, 200u, 2u paper edges, 220u port end-caps)
// so confirming a stage hands over seamlessly to Match READY without jumping or resizing!
inline void draw_loading_band_screen(ImDrawList* dl, const theme::Fonts& f, assets::DiscAssetBank& bank,
                                     const MuRedesignedUiSnapshot& snap, int stage_icon_idx,
                                     float band_age, float t, ImVec2 pic_min, ImVec2 pic_max) {
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;

  // Full-bleed stationary HD stage picture (no breathe during load) + void 58% scrim + 35% blueprint grid
  dl->AddRectFilled(pic_min, pic_max, tok::ink900());
  if (stage_icon_idx >= 0 && stage_icon_idx < 29) {
    ImTextureData* stex = bank.stage_preview(stage_icon_idx);
    if (stex) {
      assets::draw_image_cover(dl, stex, pic_min, pic_max, IM_COL32_WHITE, 0.45f);
    } else {
      assets::draw_stage_card_art(dl, pic_min, pic_max, stage_icon_idx, nullptr, 0.85f, true);
    }
  }
  dl->AddRectFilled(pic_min, pic_max, tok::void_(tok::kScrimOverGame));
  theme::blueprint_grid(dl, pic_min, pic_max, pic_min, u, 0.35f);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, 1.0f);

  // Player tags above the band at y = 392u (DIRECTION 6.1)
  int active_ports[4];
  int n_active = 0;
  for (int i = 0; i < 4; ++i) {
    if (snap.css_ports[i].kind != 3 && snap.css_ports[i].char_kind < 26) {
      active_ports[n_active++] = i;
    } else if (snap.hud_players[i].present) {
      active_ports[n_active++] = i;
    }
  }
  // max_w: the room the tag has (0: as wide as its text). Three or four tags share the row, and a long
  // fighter name (MR. GAME & WATCH) ran under the next tag: the name shrinks, then shortens, to fit.
  auto draw_who_tag = [&](int port, bool align_right, float x_anchor, float max_w) {
    const bool from_css = (snap.css_ports[port].kind != 3 && snap.css_ports[port].char_kind < 26);
    const int ckind = from_css ? (int)snap.css_ports[port].char_kind : (int)snap.hud_players[port].char_kind;
    const bool is_cpu = from_css ? (snap.css_ports[port].kind == 1) : (snap.hud_players[port].is_cpu != 0);
    const int team = (from_css ? snap.css_is_teams : snap.match_is_teams)
                         ? (from_css ? (int)snap.css_ports[port].team : (int)snap.hud_players[port].team)
                         : -1;
    const char* raw_tag = from_css ? snap.css_ports[port].nametag : snap.hud_players[port].name;
    char tag_s[28];
    if (raw_tag && raw_tag[0]) upper_ascii(tag_s, sizeof tag_s, raw_tag);
    else std::snprintf(tag_s, sizeof tag_s, is_cpu ? "CPU" : "PLAYER %d", port + 1);
    char char_s[40];
    std::snprintf(char_s, sizeof char_s, "%s", (ckind >= 0 && ckind < 26) ? theme::fighter_info(ckind).upper_name : "");

    char ptok[8];
    std::snprintf(ptok, sizeof ptok, "P%d", port + 1);
    const ImU32 pcol = theme::port_bright(port, team, is_cpu);
    const Type tt = theme::role(f, Role::Title, u, 24.0f);
    Type lt = theme::role(f, Role::Label, u, 14.0f);
    TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
    const float chip_w = 42.0f * u;
    const float tw = measure_type(tt, tag_s);
    if (max_w > 0.0f && char_s[0]) {
      const float room = max_w - (chip_w + 14.0f * u + tw + 16.0f * u) - 12.0f * u;
      if (room < 24.0f * u) {
        char_s[0] = 0;
      } else {
        char fitted[40];
        lt.px = theme::fit_text(lt, char_s, lo, room, fitted, sizeof fitted);
        lo.tracking = lt.tracking * lt.px / theme::role(f, Role::Label, u, 14.0f).px;
        std::snprintf(char_s, sizeof char_s, "%s", fitted);
      }
    }
    const float cw = char_s[0] ? (12.0f * u + measure_type(lt, char_s, lo)) : 0.0f;
    const float total_w = chip_w + 14.0f * u + tw + cw + 16.0f * u;
    const float ty0 = g.uy(392.0f), ty1 = ty0 + 32.0f * u, tmid = (ty0 + ty1) * 0.5f;
    const float tx0 = align_right ? (x_anchor - total_w) : x_anchor;
    const float tx1 = tx0 + total_w;
    theme::plate(dl, ImVec2(tx0 + 6.0f * u, ty0 + 6.0f * u), ImVec2(tx1 + 6.0f * u, ty1 + 6.0f * u),
                 tok::void_(tok::kHardShadow));
    theme::plate(dl, ImVec2(tx0, ty0), ImVec2(tx1, ty1), tok::ink900());
    const float chip_x0 = align_right ? (tx1 - chip_w) : tx0;
    theme::plate(dl, ImVec2(chip_x0, ty0), ImVec2(chip_x0 + chip_w, ty1), pcol);
    Type pt = theme::role(f, Role::Title, u, 22.0f); pt.font = theme::pick_font(f.bc800);
    const float pw = measure_type(pt, ptok);
    theme::draw_text(dl, pt, ImVec2(std::round(chip_x0 + (chip_w - pw) * 0.5f),
                     std::round(tmid + theme::cap_height(pt.font, pt.px) * 0.5f)),
                     tok::void_(), ptok, TextOpts{}, Affine{}, nullptr, true, false);
    if (!align_right) {
      float x = tx0 + chip_w + 14.0f * u;
      x += theme::draw_text(dl, tt, ImVec2(std::round(x), std::round(tmid + theme::cap_height(tt.font, tt.px) * 0.5f)),
                            tok::paper(), tag_s, TextOpts{}, Affine{}, nullptr, true, false) + 12.0f * u;
      if (char_s[0]) {
        theme::draw_text(dl, lt, ImVec2(std::round(x), std::round(tmid + theme::cap_height(lt.font, lt.px) * 0.5f)),
                         tok::haze(), char_s, lo);
      }
    } else {
      float x = tx0 + 14.0f * u;
      if (char_s[0]) {
        x += theme::draw_text(dl, lt, ImVec2(std::round(x), std::round(tmid + theme::cap_height(lt.font, lt.px) * 0.5f)),
                              tok::haze(), char_s, lo) + 12.0f * u;
      }
      theme::draw_text(dl, tt, ImVec2(std::round(x), std::round(tmid + theme::cap_height(tt.font, tt.px) * 0.5f)),
                       tok::paper(), tag_s, TextOpts{}, Affine{}, nullptr, true, false);
    }
  };
  const float tags_x0 = g.safe_x0 + g.select_margin, tags_x1 = g.safe_x1 - g.select_margin;
  if (n_active == 2) {
    const float half = (tags_x1 - tags_x0 - 20.0f * u) * 0.5f;
    draw_who_tag(active_ports[0], false, tags_x0, half);
    draw_who_tag(active_ports[1], true, tags_x1, half);
  } else if (n_active > 0) {
    // Each tag its share of the row (it was 280u apart whatever the names and the picture's width)
    const float stride = (tags_x1 - tags_x0 + 20.0f * u) / (float)n_active;
    for (int i = 0; i < n_active; ++i) {
      draw_who_tag(active_ports[i], false, tags_x0 + (float)i * stride, stride - 20.0f * u);
    }
  }

  // Band at y 440..640 (EXACT READY banner geometry!) wiping in from the left on the slant
  const mo::Entrance band_e = mo::enter_value(band_age, mo::kBase, mo::kSnap);
  const float reveal = mo::full() ? band_e.t : 1.0f;
  const float y0 = g.uy(440.0f), y1 = g.uy(640.0f), mid = (y0 + y1) * 0.5f;
  const float x0 = pic_min.x - 80.0f * u, x1 = pic_max.x + 80.0f * u;
  const float lean = (y1 - y0) * 0.5f * theme::kTanSlant + 2.0f * u;
  const float wipe_x = (pic_min.x - lean) + ((pic_max.x + lean) - (pic_min.x - lean)) * reveal;
  const theme::Plane wipe_plane = theme::keep_left_of_slant(wipe_x, mid);
  {
    theme::ClipScope sc(&wipe_plane, reveal < 0.999f ? 1 : 0);
    const float edge = g.stroke(2.0f);
    theme::blade(dl, ImVec2(x0, y0), ImVec2(x1, y1), tok::ink900(0.90f), mid);
    theme::blade(dl, ImVec2(x0, y0), ImVec2(x1, y0 + edge), tok::paper(), mid);
    theme::blade(dl, ImVec2(x0, y1 - edge), ImVec2(x1, y1), tok::paper(), mid);
    // 220u striped end-caps in P1 / P2 port colours (matching banners::draw_band)
    const ImU32 lcol = (n_active == 2) ? theme::port_bright(active_ports[0]) : tok::paper();
    const ImU32 rcol = (n_active == 2) ? theme::port_bright(active_ports[1]) : tok::paper();
    const float cw = 220.0f * u;
    theme::blade(dl, ImVec2(x0, y0 + edge), ImVec2(x0 + 0.60f * cw, y1 - edge), lcol, mid);
    theme::blade(dl, ImVec2(x0 + 0.68f * cw, y0 + edge), ImVec2(x0 + 0.76f * cw, y1 - edge), lcol, mid);
    theme::blade(dl, ImVec2(x1 - 0.60f * cw, y0 + edge), ImVec2(x1, y1 - edge), rcol, mid);
    theme::blade(dl, ImVec2(x1 - 0.76f * cw, y0 + edge), ImVec2(x1 - 0.68f * cw, y1 - edge), rcol, mid);

    // Stage name left at x 196u (DisplayXL 150u paper, (12, 12) shadow)
    const char* st_name = (stage_icon_idx >= 0 && stage_icon_idx < 30)
                              ? theme::stage_info_by_icon(stage_icon_idx).name
                              : "STAGE";
    const float name_x = g.safe_x0 + (g.is_narrow ? 140.0f : 196.0f) * u;
    const float right_x = g.safe_x1 - (g.is_narrow ? 120.0f : 196.0f) * u;
    const float bar_w = (g.is_narrow ? 240.0f : 320.0f) * u;
    const float name_max = std::max(200.0f * u, (right_x - bar_w - 48.0f * u) - name_x);
    Type nt = theme::role(f, Role::DisplayXL, u, g.is_narrow ? 116.0f : 150.0f);
    char nfit[48];
    Type nf = nt;
    TextOpts no; no.kern = true;
    nf.px = theme::fit_text(nt, st_name, no, name_max, nfit, sizeof nfit, 0.4f);  // shrink, never cut
    const float ncap = theme::cap_height(nf.font, nf.px);
    const float nbase = std::round(mid + ncap * 0.5f);
    theme::draw_text(dl, nf, ImVec2(name_x + 12.0f * u, nbase + 12.0f * u), tok::void_(0.55f), nfit, no);
    theme::draw_text(dl, nf, ImVec2(name_x, nbase), tok::paper(), nfit, no);

    // Right: "LOADING STAGE" + legality word + 320x8u indeterminate signal scan bar
    const float lx0 = right_x - bar_w;
    const Type mt = theme::role(f, Role::Mono, u);
    TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float ly = std::round(g.uy(520.0f) + mcap);
    theme::draw_text(dl, mt, ImVec2(std::round(lx0), ly), tok::paper(), "LOADING STAGE", mo_o);
    const LegalStageFacts* lf = legal_stage_facts(stage_icon_idx);
    const char* leg = lf ? lf->legality : "CASUAL";
    theme::draw_text(dl, mt, ImVec2(std::round(right_x - measure_type(mt, leg, mo_o)), ly), tok::haze(), leg, mo_o);

    const float sy0 = ly + 14.0f * u, sh_bar = 8.0f * u, smid = sy0 + sh_bar * 0.5f;
    theme::blade(dl, ImVec2(lx0, sy0), ImVec2(right_x, sy0 + sh_bar), tok::ink600(), smid);
    const float phase = mo::full() ? mo::swift(std::fmod(std::max(0.0f, t), 1.4f) / 1.4f) : 0.44f;
    const float seg_w = bar_w * 0.26f;
    const float seg_x = lx0 - seg_w + (bar_w + seg_w) * phase;
    const theme::Plane bclip[4] = {
      theme::keep_below(sy0), theme::keep_above(sy0 + sh_bar),
      theme::keep_right_of_slant(lx0, smid), theme::keep_left_of_slant(right_x, smid),
    };
    {
      theme::ClipScope bsc(bclip, 4);
      theme::blade(dl, ImVec2(seg_x, sy0), ImVec2(seg_x + seg_w, sy0 + sh_bar), tok::signal(), smid);
    }
  }

  // Bottom rules mono line at y = 664u (DIRECTION 6.1)
  {
    const Type mt = theme::role(f, Role::Mono, u);
    TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float ry = std::round(g.uy(664.0f) + theme::cap_height(mt.font, mt.px));
    const char* mode_l = snap.is_online ? "ONLINE PLAY · ROLLBACK NETPLAY" : "VS. MODE · MELEE";
    theme::draw_text(dl, mt, ImVec2(std::round(g.safe_x0 + g.select_margin), ry), tok::haze(), mode_l, mo_o);
    char rules_r[80];
    const unsigned st = snap.css_stocks ? snap.css_stocks : 4u;
    const unsigned tm = snap.css_time_minutes ? snap.css_time_minutes : 8u;
    std::snprintf(rules_r, sizeof rules_r, "%u STOCK · %u:00 · %s", st, tm,
                  snap.css_items_enabled ? "ITEMS ON" : "ITEMS OFF");
    theme::draw_text(dl, mt, ImVec2(std::round(g.safe_x1 - g.select_margin - measure_type(mt, rules_r, mo_o)), ry),
                     tok::haze(), rules_r, mo_o);
  }
}

// ============================================================================================
// Screen Transition Void Blade Sweep (DIRECTION 4.4)
// ============================================================================================
// `hold` keeps the blade full-frame for that long before it clears over `dur` (the title's START exit
// holds it 80 ms, then clears in 180 ms: the same 260 ms in all).
inline void draw_screen_sweep(ImDrawList* dl, ImVec2 pic_min, ImVec2 pic_max, float age_sec,
                              float hold = 0.0f, float dur = mo::kSlow) {
  if (mo::off()) return;
  if (mo::reduced()) {
    if (age_sec >= mo::kReducedFade) return;
    const float a = 1.0f - mo::clamp01(age_sec / mo::kReducedFade);
    dl->AddRectFilled(pic_min, pic_max, tok::void_(0.55f * a));
    return;
  }
  if (age_sec < 0.0f || age_sec >= hold + dur) return;
  const float p = mo::clamp01((age_sec - hold) / std::max(0.001f, dur));
  const float h = pic_max.y - pic_min.y;
  const float lean = h * 0.5f * theme::kTanSlant + 40.0f;
  const float w = (pic_max.x - pic_min.x) + 2.0f * lean;
  // Tail of the sweep clears left-to-right across the newly entered screen.
  const float lead_x = pic_min.x - lean + w * mo::snap(p);
  const float right_x = pic_max.x + lean;
  if (lead_x < right_x) {
    theme::blade(dl, ImVec2(lead_x, pic_min.y), ImVec2(right_x, pic_max.y),
                 tok::void_(0.96f * (1.0f - p * 0.35f)), (pic_min.y + pic_max.y) * 0.5f);
  }
}

// The character select's roster tiles (vanilla 9 / 9 / 7 + Random) on this picture. The widest row
// is nine tiles; on a picture narrower than 4:3 (Melee's own 73:60, the default Auto aspect) nine
// 4:3-sized tiles ran past the picture's right edge and Ganondorf, Young Link and Random were cut
// off, so the tiles shrink, keeping their shape, to the room between the select's margins.
struct CssRoster {
  float tw, tg, th, row_inset, x0, x1;
};
inline CssRoster css_roster(const theme::SwissGrid& g) {
  const float u = g.u;
  CssRoster r{};
  r.tw = (g.is_narrow ? 140.0f : 180.0f) * u;
  r.tg = (g.is_narrow ? 7.0f : 10.0f) * u;
  r.th = 128.0f * u;
  r.row_inset = (g.is_narrow ? 74.0f : 95.0f) * u;
  r.x0 = g.safe_x0 + g.select_margin + (g.is_narrow ? 2.0f : 0.0f) * u;
  const float room = (g.safe_x1 - g.select_margin) - r.x0;
  const float want = 9.0f * r.tw + 8.0f * r.tg;
  if (want > room && room > 0.0f) {
    const float k = room / want;
    r.tw *= k;
    r.tg *= k;
    r.th *= k;
    r.row_inset *= k;
  }
  r.x1 = r.x0 + 9.0f * r.tw + 8.0f * r.tg;
  return r;
}

// The hand below the roster (CSS doors). The game hit-tests the hand against its own vanilla door
// zones (toggle, team, name tag, CPU slider), which it publishes in css_door_zones. The doors here
// sit somewhere else, so below the roster the hand is drawn through a door map: each vanilla door
// rectangle lands on its drawn door, and the gap between two vanilla doors on the gap between the
// drawn ones. The map is straight in each door (owner 2026-12-05): one speed across a door and one
// down it, and moving straight down never moves the hand sideways. (A per-zone map before this
// crawled over the gap between the HMN and team buttons, then ran at twice the speed, and leaned
// as it went down.) The drawn controls follow the zones instead: the HMN toggle is the left 48% of
// the top bar, the team chip (Teams) is drawn on the game's team button, and the name tag and the
// CPU slider sit in the bottom bar where the zones land. The roster tests the coin point (hand +
// MU_RUI_CSS_HAND_TO_TIP), where the arrow tip is drawn; the door zones test the hand point itself,
// so in the doors the tip is drawn where the hand maps. A band under the roster blends the two
// maps, so the arrow never jumps.
struct CssDoorWarp {
  bool valid = false;
  int n = 0;
  float dx0[4]{}, dx1[4]{};
  float dy0 = 0.0f, dy1 = 0.0f;
  MuRuiCssDoorRects z[4]{};
};

// Piecewise-linear through increasing knots xs -> ys, the end slopes carried on past both ends.
inline float css_pwl(float x, const float* xs, const float* ys, int n) {
  int i = 0;
  while (i < n - 2 && x > xs[i + 1]) ++i;
  const float span = xs[i + 1] - xs[i];
  return ys[i] + (x - xs[i]) * (span > 1e-4f ? (ys[i + 1] - ys[i]) / span : 0.0f);
}

constexpr float kCssRosterBottomWy = -1.0f;   // vanilla roster's last row bottom (ICONROWHT_BTM_BTM)
constexpr float kCssWarpBlendWy = 0.8f;       // tip travel under the roster over which the maps blend

// (wx, wy) is the hand; roster_px is where the roster map puts the tip (hand + HAND_TO_TIP).
inline ImVec2 css_door_warp_px(const CssDoorWarp& w, float wx, float wy, ImVec2 roster_px) {
  const float tip_wy = wy + MU_RUI_CSS_HAND_TO_TIP_Y;
  if (!w.valid || w.n <= 0 || tip_wy >= kCssRosterBottomWy) return roster_px;
  // x: through every door's two edges, so a door and the gap after it each have one speed.
  float xs[8], xv[8];
  for (int k = 0; k < w.n; ++k) {
    xs[2 * k] = w.z[k].door[0];
    xs[2 * k + 1] = w.z[k].door[1];
    xv[2 * k] = w.dx0[k];
    xv[2 * k + 1] = w.dx1[k];
  }
  const float px = css_pwl(wx, xs, xv, 2 * w.n);
  // y: the vanilla door's top and bottom (the same for every door) on the drawn door's.
  const MuRuiCssDoorRects& z = w.z[0];
  const float py = w.dy0 + (z.door[2] - wy) / std::max(1.0f, z.door[2] - z.door[3]) * (w.dy1 - w.dy0);

  const float s = std::clamp((kCssRosterBottomWy - tip_wy) / kCssWarpBlendWy, 0.0f, 1.0f);
  const float e = s * s * (3.0f - 2.0f * s);
  return ImVec2(roster_px.x + (px - roster_px.x) * e, roster_px.y + (py - roster_px.y) * e);
}


// ============================================================================
// Character select hand cursor (6.5): a modern pointing glove, built from convex rounded boxes so every
// piece is one AddConvexPolyFilled. Local frame: the index finger points up (-y), its tip is the hotspot
// at (0, 0), 1 unit = 1u before the scale. The whole hand is turned (negative leans it left).
// ============================================================================
struct HandBox {
  float cx, cy, hx, hy, rot_deg, r;   // centre, half size, own turn, corner radius (local units)
};

// The glove: index finger, back of the hand, knuckle ridge, thumb, wrist; the cuff is index 5.
inline const HandBox* hand_boxes(int* n) {
  static const HandBox k[] = {
    {0.0f, 21.0f, 7.0f, 21.5f, 0.0f, 7.0f},      // 0 index finger (tip at y -0.5)
    {11.5f, 53.0f, 19.5f, 17.0f, 0.0f, 12.0f},   // 1 back of the hand
    {19.5f, 40.0f, 12.0f, 7.5f, 4.0f, 7.0f},     // 2 knuckle ridge (the three curled fingers)
    {-7.5f, 52.0f, 6.0f, 11.5f, -24.0f, 6.0f},   // 3 thumb, tucked along the left side
    {11.0f, 70.0f, 15.0f, 4.0f, 0.0f, 3.0f},     // 4 wrist
    {11.0f, 77.5f, 18.0f, 5.5f, 0.0f, 2.5f},     // 5 cuff
  };
  *n = (int)(sizeof k / sizeof k[0]);
  return k;
}

struct HandXf {
  ImVec2 tip;
  float s, c, sn;   // scale; cos and sin of the hand's turn
  ImVec2 map(float x, float y) const { return ImVec2(tip.x + (x * c - y * sn) * s, tip.y + (x * sn + y * c) * s); }
};

inline HandXf css_hand_xf(ImVec2 tip, float u, bool holding) {
  const float ang = (holding ? -42.0f : -36.0f) * 0.017453293f;
  return HandXf{tip, 0.78f * u * (holding ? 0.95f : 1.0f), std::cos(ang), std::sin(ang)};
}

// One box, grown by `grow` units, moved by `off` (screen px), corner radius times `round_k` (1 round,
// small values chamfer). Writes up to 36 points.
inline int hand_box_points(const HandBox& b, const HandXf& xf, float grow, float round_k, ImVec2 off, ImVec2* out) {
  const float hx = b.hx + grow, hy = b.hy + grow;
  const float r = std::min(std::min(hx, hy), std::max(0.0f, b.r * round_k + grow));
  const float br = b.rot_deg * 0.017453293f, bc = std::cos(br), bs = std::sin(br);
  const ImVec2 cn[4] = {ImVec2(hx - r, -hy + r), ImVec2(hx - r, hy - r), ImVec2(-hx + r, hy - r), ImVec2(-hx + r, -hy + r)};
  const float a0[4] = {-1.5707963f, 0.0f, 1.5707963f, 3.1415927f};
  const int seg = r > 0.5f ? 8 : 1;
  int n = 0;
  for (int q = 0; q < 4; ++q) {
    for (int i = 0; i <= seg; ++i) {
      const float a = a0[q] + 1.5707963f * (float)i / (float)seg;
      const float lx = cn[q].x + std::cos(a) * r, ly = cn[q].y + std::sin(a) * r;
      const ImVec2 sp = xf.map(b.cx + lx * bc - ly * bs, b.cy + lx * bs + ly * bc);
      out[n++] = ImVec2(sp.x + off.x, sp.y + off.y);
    }
  }
  return n;
}

inline void hand_fill(ImDrawList* dl, const HandXf& xf, int first, int last, float grow, float round_k,
                      ImVec2 off, ImU32 col) {
  int n = 0;
  const HandBox* k = hand_boxes(&n);
  ImVec2 pts[40];
  for (int i = first; i <= last && i < n; ++i) {
    const int m = hand_box_points(k[i], xf, grow, round_k, off, pts);
    dl->AddConvexPolyFilled(pts, m, col);
  }
}

inline void hand_line(ImDrawList* dl, const HandXf& xf, float x0, float y0, float x1, float y1, ImU32 col, float w) {
  dl->AddLine(xf.map(x0, y0), xf.map(x1, y1), col, w);
}

// Creases: the finger against the curled fingers, between the knuckles, the thumb's fold.
inline void hand_creases(ImDrawList* dl, const HandXf& xf, ImU32 col, float w) {
  hand_line(dl, xf, 7.0f, 34.0f, 7.0f, 44.5f, col, w);      // finger against the ridge
  hand_line(dl, xf, 15.5f, 34.0f, 15.8f, 38.5f, col, w);    // middle | ring
  hand_line(dl, xf, 23.5f, 34.6f, 23.6f, 38.8f, col, w);    // ring | little
  hand_line(dl, xf, -3.0f, 45.0f, 0.5f, 58.0f, col, w);     // thumb against the palm
}

// Styles: 1 Glove (paper, void outline, port cuff), 2 Line (dark fill, paper rim), 3 Facet (chamfered,
// bevel light), 4 Port (port-colour glove, paper rim). 0 is the old arrow and is drawn by the caller.
inline void draw_css_hand(ImDrawList* dl, int style, ImVec2 tip, float u, bool holding, ImU32 pcol, ImU32 pdeep) {
  const HandXf xf = css_hand_xf(tip, u, holding);
  const float px1 = 1.0f / xf.s;               // one screen px in local units
  const ImVec2 none(0.0f, 0.0f), shadow(5.0f * u, 6.0f * u);
  const float cw = std::max(1.0f, 1.6f * u);
  switch (style) {
    case 2: {   // Line: a dark glove with a paper rim; reads as line art and sits light over the art
      hand_fill(dl, xf, 0, 5, 6.0f * u * px1, 1.0f, shadow, tok::void_(0.40f));
      hand_fill(dl, xf, 0, 5, 6.0f * u * px1, 1.0f, none, tok::void_());
      hand_fill(dl, xf, 0, 5, 3.0f * u * px1, 1.0f, none, tok::paper());
      hand_fill(dl, xf, 0, 4, 0.0f, 1.0f, none, tok::ink900());
      hand_fill(dl, xf, 5, 5, 0.0f, 1.0f, none, pcol);
      hand_creases(dl, xf, tok::paper(0.75f), cw);
      break;
    }
    case 3: {   // Facet: chamfered boxes, a hard bevel lit from the top left
      const float k = 0.12f;
      const ImVec2 lift(-1.8f * u, -2.0f * u);
      hand_fill(dl, xf, 0, 5, 4.0f * u * px1, k, shadow, tok::void_(0.45f));
      hand_fill(dl, xf, 0, 5, 4.0f * u * px1, k, none, tok::void_());
      hand_fill(dl, xf, 0, 4, 0.0f, k, none, tok::mist());
      hand_fill(dl, xf, 0, 4, -2.6f * u * px1, k, lift, tok::paper());
      hand_fill(dl, xf, 5, 5, 0.0f, k, none, pdeep);
      hand_fill(dl, xf, 5, 5, -2.6f * u * px1, k, lift, pcol);
      hand_creases(dl, xf, tok::void_(0.55f), cw);
      break;
    }
    case 4: {   // Port: the glove itself in the port colour, paper rim, void cuff
      hand_fill(dl, xf, 0, 5, 6.0f * u * px1, 1.0f, shadow, tok::void_(0.40f));
      hand_fill(dl, xf, 0, 5, 6.0f * u * px1, 1.0f, none, tok::void_());
      hand_fill(dl, xf, 0, 5, 3.0f * u * px1, 1.0f, none, tok::paper());
      hand_fill(dl, xf, 0, 4, 0.0f, 1.0f, none, pcol);
      hand_fill(dl, xf, 5, 5, 0.0f, 1.0f, none, tok::void_());
      hand_creases(dl, xf, tok::void_(0.45f), cw);
      break;
    }
    default: {  // 1 Glove: the vanilla white glove, outlined, lit from the top left, port colour cuff
      const ImVec2 lift(-1.1f * u, -1.3f * u);
      hand_fill(dl, xf, 0, 5, 4.0f * u * px1, 1.0f, shadow, tok::void_(0.45f));
      hand_fill(dl, xf, 0, 5, 4.0f * u * px1, 1.0f, none, tok::void_());
      hand_fill(dl, xf, 0, 4, 0.0f, 1.0f, none, tok::mist());
      hand_fill(dl, xf, 0, 4, -1.8f * u * px1, 1.0f, lift, tok::paper());
      hand_fill(dl, xf, 5, 5, 0.0f, 1.0f, none, pdeep);
      hand_fill(dl, xf, 5, 5, -1.8f * u * px1, 1.0f, lift, pcol);
      hand_creases(dl, xf, tok::void_(0.38f), cw);
      break;
    }
  }
}

// Where the port chip parks for a hand: right of the cuff and low, so it stays off the tile name bars.
inline ImVec2 css_hand_chip_lb(ImVec2 tip, float u, bool holding) {
  const ImVec2 c = css_hand_xf(tip, u, holding).map(30.0f, 82.0f);
  return ImVec2(std::round(c.x + 4.0f * u), std::round(c.y + 14.0f * u));
}

// ============================================================================
// Hand options E to H (styles 5 to 8). Each is drawn from smooth paths: a path is a polygon whose corners
// are rounded by tangent arcs (true curves, convex and concave) and filled with AddConcavePolyFilled. The
// outline is a strip grown outward from the path, so a hand has one clean silhouette and no box joins.
// Same local frame as above: the finger points up, the fingertip is the hotspot at (0, 0).
// ============================================================================
struct HandPt { float x, y, r; };   // a corner and its radius (local units)
constexpr int kHandPathCap = 400;

// Rounds every corner of `v` and maps the result to the screen. The result runs clockwise.
inline int hand_path(const HandXf& xf, const HandPt* v, int nv, ImVec2 off, ImVec2* out) {
  int n = 0;
  auto put = [&](float lx, float ly) {
    const ImVec2 m = xf.map(lx, ly);
    const ImVec2 q(m.x + off.x, m.y + off.y);
    if (n > 0 && std::fabs(q.x - out[n - 1].x) + std::fabs(q.y - out[n - 1].y) < 0.02f) return;
    if (n < kHandPathCap) out[n++] = q;
  };
  for (int i = 0; i < nv; ++i) {
    const HandPt& p = v[(i + nv - 1) % nv];
    const HandPt& c = v[i];
    const HandPt& q = v[(i + 1) % nv];
    float ax = p.x - c.x, ay = p.y - c.y, bx = q.x - c.x, by = q.y - c.y;
    const float la = std::sqrt(ax * ax + ay * ay), lb = std::sqrt(bx * bx + by * by);
    if (la < 1e-4f || lb < 1e-4f) { put(c.x, c.y); continue; }
    ax /= la; ay /= la; bx /= lb; by /= lb;
    const float th = std::acos(std::clamp(ax * bx + ay * by, -1.0f, 1.0f));   // inner angle of the corner
    float r = c.r;
    if (r <= 0.01f || th < 0.02f || th > 3.12f) { put(c.x, c.y); continue; }
    float t = r / std::tan(th * 0.5f);                                        // corner to tangent point
    const float tmax = std::min(la, lb) * 0.5f;
    if (t > tmax) { t = tmax; r = t * std::tan(th * 0.5f); }
    float mx = ax + bx, my = ay + by;
    const float ml = std::sqrt(mx * mx + my * my);
    mx /= ml; my /= ml;
    const float d = r / std::sin(th * 0.5f);
    const float ox = c.x + mx * d, oy = c.y + my * d;                         // centre of the arc
    const float a0 = std::atan2(c.y + ay * t - oy, c.x + ax * t - ox);
    float da = std::atan2(c.y + by * t - oy, c.x + bx * t - ox) - a0;
    while (da > kPi) da -= 2.0f * kPi;
    while (da < -kPi) da += 2.0f * kPi;
    const int seg = std::clamp((int)(std::fabs(da) * r * xf.s / 1.25f) + 1, 2, 14);
    for (int j = 0; j <= seg; ++j) {
      const float a = a0 + da * (float)j / (float)seg;
      put(ox + std::cos(a) * r, oy + std::sin(a) * r);
    }
  }
  if (n > 1 && std::fabs(out[0].x - out[n - 1].x) + std::fabs(out[0].y - out[n - 1].y) < 0.02f) --n;
  float area = 0.0f;   // the fill and the outline both want a clockwise path
  for (int i = 0; i < n; ++i) area += out[i].x * out[(i + 1) % n].y - out[(i + 1) % n].x * out[i].y;
  if (area < 0.0f) std::reverse(out, out + n);
  return n;
}

// Outward unit normal at every point of a clockwise closed path, and the miter length there (capped).
inline void hand_normals(const ImVec2* p, int n, ImVec2* nrm, float* miter) {
  for (int i = 0; i < n; ++i) {
    const ImVec2& a = p[(i + n - 1) % n];
    const ImVec2& b = p[i];
    const ImVec2& c = p[(i + 1) % n];
    float e0x = b.x - a.x, e0y = b.y - a.y, e1x = c.x - b.x, e1y = c.y - b.y;
    const float l0 = std::sqrt(e0x * e0x + e0y * e0y), l1 = std::sqrt(e1x * e1x + e1y * e1y);
    if (l0 > 1e-5f) { e0x /= l0; e0y /= l0; }
    if (l1 > 1e-5f) { e1x /= l1; e1y /= l1; }
    const float nx = e0y + e1y, ny = -(e0x + e1x);
    const float d = std::sqrt(nx * nx + ny * ny);
    if (d < 1e-3f) { nrm[i] = ImVec2(e0y, -e0x); miter[i] = 1.0f; continue; }
    nrm[i] = ImVec2(nx / d, ny / d);
    miter[i] = std::min(2.0f / d, 1.5f);
  }
}

// The band from a path out to `w` px beyond it, with a 1 px soft edge. `tuck` px of it reach under the fill.
inline void hand_ring(ImDrawList* dl, const ImVec2* p, int n, float w, ImU32 col, float tuck) {
  if (n < 3 || (col & IM_COL32_A_MASK) == 0) return;
  ImVec2 nrm[kHandPathCap];
  float miter[kHandPathCap];
  hand_normals(p, n, nrm, miter);
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  const ImU32 clear = col & ~IM_COL32_A_MASK;
  dl->PrimReserve(n * 12, n * 3);
  const unsigned int base = dl->_VtxCurrentIdx;
  for (int i = 0; i < n; ++i) {
    const ImVec2 m(nrm[i].x * miter[i], nrm[i].y * miter[i]);
    dl->PrimWriteVtx(ImVec2(p[i].x - m.x * tuck, p[i].y - m.y * tuck), uv, col);
    dl->PrimWriteVtx(ImVec2(p[i].x + m.x * (w - 0.5f), p[i].y + m.y * (w - 0.5f)), uv, col);
    dl->PrimWriteVtx(ImVec2(p[i].x + m.x * (w + 0.5f), p[i].y + m.y * (w + 0.5f)), uv, clear);
  }
  for (int i = 0; i < n; ++i) {
    const unsigned int a = base + 3u * (unsigned int)i, b = base + 3u * (unsigned int)((i + 1) % n);
    dl->PrimWriteIdx((ImDrawIdx)a);       dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
    dl->PrimWriteIdx((ImDrawIdx)a);       dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
    dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(a + 2)); dl->PrimWriteIdx((ImDrawIdx)(b + 2));
    dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 2)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
  }
}

// A shape grown by `w` px: the outline under a face, or (moved, at part alpha) its hard shadow.
inline void hand_grown(ImDrawList* dl, const HandXf& xf, const HandPt* v, int nv, ImVec2 off, float w, ImU32 col) {
  ImVec2 pts[kHandPathCap];
  const int n = hand_path(xf, v, nv, off, pts);
  if (n < 3) return;
  dl->AddConcavePolyFilled(pts, n, col);
  hand_ring(dl, pts, n, w, col, theme::alpha_of(col) > 0.99f ? 1.0f : 0.0f);
}

inline void hand_face(ImDrawList* dl, const HandXf& xf, const HandPt* v, int nv, ImU32 col) {
  ImVec2 pts[kHandPathCap];
  const int n = hand_path(xf, v, nv, ImVec2(0.0f, 0.0f), pts);
  if (n >= 3) dl->AddConcavePolyFilled(pts, n, col);
}

// A face pulled in by up to `px` on the sides that look away from the light (`away`, a screen direction).
// Drawn over the same shape in a darker tone it leaves a hard-edged shade, never a blur.
inline void hand_face_lit(ImDrawList* dl, const HandXf& xf, const HandPt* v, int nv, ImVec2 away, float px, ImU32 col) {
  ImVec2 pts[kHandPathCap], nrm[kHandPathCap];
  float miter[kHandPathCap];
  const int n = hand_path(xf, v, nv, ImVec2(0.0f, 0.0f), pts);
  if (n < 3) return;
  hand_normals(pts, n, nrm, miter);
  for (int i = 0; i < n; ++i) {
    const float k = std::max(0.0f, nrm[i].x * away.x + nrm[i].y * away.y) * px;
    pts[i] = ImVec2(pts[i].x - nrm[i].x * k, pts[i].y - nrm[i].y * k);
  }
  dl->AddConcavePolyFilled(pts, n, col);
}

// A face with a straight two-colour run between two local points (vertex colours, so the edge stays crisp).
inline void hand_face_grad(ImDrawList* dl, const HandXf& xf, const HandPt* v, int nv,
                           float x0, float y0, float x1, float y1, ImU32 c0, ImU32 c1) {
  ImVec2 pts[kHandPathCap];
  const int n = hand_path(xf, v, nv, ImVec2(0.0f, 0.0f), pts);
  if (n < 3) return;
  const int v0 = dl->VtxBuffer.Size;
  dl->AddConcavePolyFilled(pts, n, IM_COL32_WHITE);
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, xf.map(x0, y0), xf.map(x1, y1), c0, c1);
}

// A crease: a round-capped stroke through local points (x0, y0, x1, y1, ...), `w` px wide.
inline void hand_stroke(ImDrawList* dl, const HandXf& xf, const float* xy, int npts, ImU32 col, float w) {
  ImVec2 pts[8];
  npts = std::min(npts, 8);
  for (int i = 0; i < npts; ++i) pts[i] = xf.map(xy[2 * i], xy[2 * i + 1]);
  dl->AddPolyline(pts, npts, col, ImDrawFlags_None, w);
  dl->AddCircleFilled(pts[0], w * 0.5f, col, 12);
  dl->AddCircleFilled(pts[npts - 1], w * 0.5f, col, 12);
}

// A finger bone: a capsule from (x0, y0), width w0, to (x1, y1), width w1. Its round ends are centred there.
inline void hand_capsule(float x0, float y0, float x1, float y1, float w0, float w1, HandPt* out) {
  float dx = x1 - x0, dy = y1 - y0;
  const float l = std::max(1e-4f, std::sqrt(dx * dx + dy * dy));
  dx /= l; dy /= l;
  const float nx = -dy, ny = dx, h0 = w0 * 0.5f, h1 = w1 * 0.5f;
  const float ax = x0 - dx * h0, ay = y0 - dy * h0, bx = x1 + dx * h1, by = y1 + dy * h1;
  out[0] = HandPt{ax + nx * h0, ay + ny * h0, h0 - 0.01f};
  out[1] = HandPt{ax - nx * h0, ay - ny * h0, h0 - 0.01f};
  out[2] = HandPt{bx - nx * h1, by - ny * h1, h1 - 0.01f};
  out[3] = HandPt{bx + nx * h1, by + ny * h1, h1 - 0.01f};
}

inline HandXf css_hand_r3_xf(int style, ImVec2 tip, float u, bool holding) {
  float deg = -33.0f, k = 0.84f;
  switch (style) {
    case 5: case 9: deg = holding ? -38.0f : -33.0f; k = holding ? 0.81f : 0.84f; break;    // E Contour
    case 6: deg = -30.0f; break;                                                    // F Pinch: the pose is the cue
    case 7: deg = holding ? -34.0f : -32.0f; k = 0.84f; break;                      // G Polygon
    default: deg = holding ? -27.0f : -22.0f; k = holding ? 0.81f : 0.84f; break;   // H Band
  }
  const float ang = deg * 0.017453293f;
  return HandXf{tip, k * u, std::cos(ang), std::sin(ang)};
}

// Styles 5 to 8. Returns where the port chip parks (its left bottom corner): right of the wrist and low,
// so it stays off the tile name bars.
//   5 E Contour: the classic glove as one smooth silhouette, hard shade, port-colour cuff.
//   6 F Pinch:   points when free; closes thumb and finger on the coin while it holds one.
//   7 G Polygon: a low-polygon glove, straight edges and flat planes in four tones.
//   8 H Band:    a compact glove, tapered finger, port-colour strap over the back of the hand, soft tone run.
inline ImVec2 draw_css_hand_r3(ImDrawList* dl, int style, ImVec2 tip, float u, bool holding, ImU32 pcol, ImU32 pdeep) {
  const HandXf xf = css_hand_r3_xf(style, tip, u, holding);
  const ImVec2 none(0.0f, 0.0f), shadow(5.0f * u, 6.0f * u);
  const float ow = std::max(2.0f, 3.5f * u);   // outline, px
  const float cw = std::max(1.5f, 2.4f * u);   // creases, px
  const ImU32 ink = tok::void_(), shade = tok::void_(0.45f);
  auto chip_at = [&](float lx, float ly) {
    const ImVec2 c = xf.map(lx, ly);
    return ImVec2(std::round(c.x + 4.0f * u), std::round(c.y + 14.0f * u));
  };
  static const HandPt kCuff[] = {{-8.5f, 64.5f, 3.0f}, {34.5f, 64.5f, 3.0f}, {36.5f, 78.5f, 3.0f}, {-10.5f, 78.5f, 3.0f}};
  static const HandPt kCuffLow[] = {{-9.64f, 72.5f, 0.0f}, {35.64f, 72.5f, 0.0f}, {36.5f, 78.5f, 3.0f}, {-10.5f, 78.5f, 3.0f}};

  switch (style) {
    case 5: case 9: {   // E Contour (9: the same glove with a slimmer index finger)
      static const HandPt kGloveWide[] = {
        {-8.0f, 0.0f, 8.0f}, {8.0f, 0.0f, 8.0f}, {8.8f, 27.0f, 2.5f},                                                   // finger
        {15.0f, 24.5f, 4.0f}, {19.5f, 25.5f, 1.5f}, {24.0f, 25.5f, 4.0f}, {28.5f, 27.5f, 1.5f}, {33.0f, 28.5f, 4.5f},   // three knuckles
        {37.5f, 36.0f, 6.0f}, {36.0f, 60.0f, 7.0f}, {30.0f, 66.0f, 6.0f}, {-4.0f, 66.0f, 6.0f}, {-9.0f, 60.0f, 5.0f},   // back of the hand, wrist
        {-20.0f, 50.0f, 7.0f}, {-19.0f, 36.5f, 5.5f}, {-10.5f, 33.5f, 3.0f}, {-8.2f, 30.0f, 2.0f},                      // thumb
      };
      static const HandPt kGloveSlim[] = {
        {-6.5f, 0.0f, 6.5f}, {6.5f, 0.0f, 6.5f}, {7.4f, 27.0f, 2.5f},                                                   // finger
        {13.8f, 24.8f, 4.0f}, {19.5f, 25.5f, 1.5f}, {24.0f, 25.5f, 4.0f}, {28.5f, 27.5f, 1.5f}, {33.0f, 28.5f, 4.5f},   // three knuckles
        {37.5f, 36.0f, 6.0f}, {36.0f, 60.0f, 7.0f}, {30.0f, 66.0f, 6.0f}, {-4.0f, 66.0f, 6.0f}, {-9.0f, 60.0f, 5.0f},   // back of the hand, wrist
        {-20.0f, 50.0f, 7.0f}, {-19.0f, 36.5f, 5.5f}, {-9.5f, 33.5f, 3.0f}, {-6.9f, 30.0f, 2.0f},                       // thumb
      };
      const bool slim = (style == 9);
      const HandPt* kGlove = slim ? kGloveSlim : kGloveWide;
      static const float c0w[] = {8.8f, 27.0f, 9.2f, 41.0f}, c0s[] = {7.4f, 27.0f, 7.8f, 41.0f};
      const float* c0 = slim ? c0s : c0w;
      static const float c1[] = {19.5f, 26.5f, 19.8f, 35.5f},
                         c2[] = {28.5f, 28.5f, 28.6f, 36.5f}, c3[] = {-9.5f, 35.0f, -6.5f, 45.5f, 0.5f, 52.5f};
      const int ng = IM_ARRAYSIZE(kGloveWide);
      hand_grown(dl, xf, kGlove, ng, shadow, ow, shade);
      hand_grown(dl, xf, kCuff, 4, shadow, ow, shade);
      hand_grown(dl, xf, kGlove, ng, none, ow, ink);
      hand_grown(dl, xf, kCuff, 4, none, ow, ink);
      hand_face(dl, xf, kGlove, ng, tok::mist());
      hand_face_lit(dl, xf, kGlove, ng, ImVec2(0.64f, 0.77f), 3.0f * u, tok::paper());
      hand_face(dl, xf, kCuff, 4, pcol);
      hand_face(dl, xf, kCuffLow, 4, pdeep);
      hand_stroke(dl, xf, c0, 2, ink, cw);
      hand_stroke(dl, xf, c1, 2, ink, cw);
      hand_stroke(dl, xf, c2, 2, ink, cw);
      hand_stroke(dl, xf, c3, 3, ink, cw);
      return chip_at(36.0f, 82.0f);
    }
    case 6: {   // F Pinch
      static const HandPt kFist[] = {{2.0f, 30.0f, 6.0f}, {27.0f, 28.0f, 8.0f}, {37.0f, 36.0f, 7.0f}, {35.5f, 60.0f, 7.0f},
                                     {30.0f, 66.0f, 2.0f}, {-4.0f, 66.0f, 2.0f}, {-9.0f, 58.0f, 6.0f}, {-8.0f, 38.0f, 6.0f}};
      static const HandPt kFistHold[] = {{-2.0f, 35.0f, 6.0f}, {29.0f, 28.0f, 8.0f}, {38.5f, 36.0f, 7.0f}, {36.0f, 60.0f, 7.0f},
                                         {30.0f, 66.0f, 2.0f}, {-4.0f, 66.0f, 2.0f}, {-10.0f, 58.0f, 6.0f}, {-10.0f, 42.0f, 6.0f}};
      HandPt bone[4][4];
      const HandPt* part[6];
      int count[6], parts = 0;
      auto add = [&](const HandPt* p, int n) { part[parts] = p; count[parts] = n; ++parts; };
      if (!holding) {
        hand_capsule(0.0f, 7.5f, 0.0f, 40.0f, 15.0f, 16.5f, bone[0]);       // index finger, straight
        hand_capsule(-13.0f, 41.0f, -9.0f, 56.0f, 12.0f, 13.0f, bone[1]);   // thumb, tucked
        add(bone[0], 4); add(kFist, IM_ARRAYSIZE(kFist)); add(bone[1], 4);
      } else {
        // The pinch: the finger bends in and the thumb comes up to meet it. The finger still ends at (0, 0).
        hand_capsule(2.98f, 5.2f, 12.0f, 21.0f, 12.0f, 15.0f, bone[0]);
        hand_capsule(12.0f, 21.0f, 16.0f, 42.0f, 15.0f, 16.5f, bone[1]);
        hand_capsule(-11.0f, 52.0f, -20.0f, 32.0f, 13.5f, 12.5f, bone[2]);
        hand_capsule(-20.0f, 32.0f, -8.6f, 11.6f, 12.5f, 10.5f, bone[3]);
        add(bone[0], 4); add(bone[1], 4); add(kFistHold, IM_ARRAYSIZE(kFistHold)); add(bone[2], 4); add(bone[3], 4);
      }
      add(kCuff, 4);
      for (int i = 0; i < parts; ++i) hand_grown(dl, xf, part[i], count[i], shadow, ow, shade);
      for (int i = 0; i < parts; ++i) hand_grown(dl, xf, part[i], count[i], none, ow, ink);
      for (int i = 0; i + 1 < parts; ++i) hand_face(dl, xf, part[i], count[i], tok::paper());
      hand_face(dl, xf, kCuff, 4, pcol);
      if (!holding) {
        static const float c0[] = {8.6f, 27.0f, 9.0f, 41.0f}, c1[] = {19.0f, 27.5f, 19.3f, 36.0f},
                           c2[] = {28.3f, 29.5f, 28.4f, 37.0f}, c3[] = {-6.5f, 37.0f, -3.5f, 48.0f, 2.0f, 54.0f};
        hand_stroke(dl, xf, c0, 2, ink, cw);
        hand_stroke(dl, xf, c1, 2, ink, cw);
        hand_stroke(dl, xf, c2, 2, ink, cw);
        hand_stroke(dl, xf, c3, 3, ink, cw);
      } else {
        static const float c1[] = {24.5f, 28.5f, 24.8f, 37.0f}, c2[] = {32.0f, 31.0f, 32.1f, 38.5f};
        hand_stroke(dl, xf, c1, 2, ink, cw);
        hand_stroke(dl, xf, c2, 2, ink, cw);
      }
      return chip_at(36.0f, 82.0f);
    }
    case 7: {   // G Polygon
      constexpr float e = 0.6f;   // just enough to keep the corners from spiking
      static const HandPt kSil[] = {{-4.0f, 0.0f, e}, {4.0f, 0.0f, e}, {8.0f, 5.5f, e}, {8.6f, 25.0f, e}, {14.0f, 21.5f, e},
                                    {31.5f, 24.0f, e}, {38.0f, 32.0f, e}, {37.0f, 57.0f, e}, {31.0f, 65.0f, e}, {-4.0f, 65.0f, e},
                                    {-9.5f, 58.5f, e}, {-20.5f, 50.0f, e}, {-20.5f, 39.0f, e}, {-14.0f, 33.0f, e}, {-8.4f, 33.5f, e},
                                    {-8.0f, 5.5f, e}};
      static const HandPt kCuffG[] = {{-9.5f, 65.0f, e}, {35.5f, 65.0f, e}, {37.5f, 78.0f, e}, {-11.5f, 78.0f, e}};
      static const HandPt kCuffGLow[] = {{13.0f, 65.0f, 0.0f}, {35.5f, 65.0f, e}, {37.5f, 78.0f, e}, {-11.5f, 78.0f, e}};
      static const HandPt kFingerSide[] = {{1.8f, 0.0f, 0.0f}, {4.0f, 0.0f, e}, {8.0f, 5.5f, e}, {8.6f, 25.0f, 0.0f}, {8.8f, 35.0f, 0.0f}, {3.0f, 33.0f, 0.0f}};
      static const HandPt kCurl[] = {{8.6f, 25.0f, 0.0f}, {14.0f, 21.5f, e}, {31.5f, 24.0f, e}, {38.0f, 32.0f, e}, {37.7f, 37.0f, 0.0f}, {8.8f, 35.0f, 0.0f}};
      static const HandPt kSide[] = {{31.5f, 24.0f, e}, {38.0f, 32.0f, e}, {37.0f, 57.0f, e}, {31.0f, 65.0f, e}, {23.0f, 65.0f, 0.0f}, {30.5f, 48.0f, 0.0f}, {32.0f, 33.0f, 0.0f}};
      static const HandPt kHollow[] = {{-8.4f, 33.5f, 0.0f}, {-7.6f, 45.0f, 0.0f}, {-2.5f, 53.0f, 0.0f}, {4.0f, 57.0f, 0.0f}, {1.0f, 45.0f, 0.0f}, {-3.0f, 36.0f, 0.0f}};
      static const HandPt kThumbLow[] = {{-20.5f, 44.5f, 0.0f}, {-20.5f, 50.0f, e}, {-9.5f, 58.5f, e}, {-4.0f, 65.0f, e}, {5.0f, 65.0f, 0.0f}, {-2.5f, 53.0f, 0.0f}, {-12.0f, 51.0f, 0.0f}};
      const ImU32 low = theme::lerp_color(tok::mist(), tok::haze(), 0.5f), half = theme::lerp_color(tok::paper(), tok::mist(), 0.55f);
      if (holding) {
        // Holding the coin: a closed fist that grips it. No finger: the index curls into the knuckle row. The hand stays where it was, so the coin under the hotspot
        // sits against the knuckles.
        static const HandPt kFist[] = {{-7.8f, 24.5f, e}, {-3.0f, 19.0f, e}, {6.0f, 18.0f, e}, {9.8f, 21.0f, e}, {14.0f, 21.5f, e},
                                       {31.5f, 24.0f, e}, {38.0f, 32.0f, e}, {37.0f, 57.0f, e}, {31.0f, 65.0f, e}, {-4.0f, 65.0f, e},
                                       {-9.5f, 58.5f, e}, {-20.5f, 50.0f, e}, {-20.5f, 39.0f, e}, {-14.0f, 33.0f, e}, {-8.4f, 33.5f, e}};
        static const HandPt kKnuckles[] = {{-7.8f, 24.5f, e}, {-3.0f, 19.0f, e}, {6.0f, 18.0f, e}, {9.8f, 21.0f, e}, {14.0f, 21.5f, e},
                                           {31.5f, 24.0f, e}, {38.0f, 32.0f, e}, {37.7f, 37.0f, 0.0f}, {-8.0f, 33.5f, 0.0f}};
        static const HandPt kIndexSide[] = {{6.0f, 18.0f, e}, {9.8f, 21.0f, e}, {9.0f, 34.5f, 0.0f}, {4.5f, 34.0f, 0.0f}};
        const int nf = IM_ARRAYSIZE(kFist);
        hand_grown(dl, xf, kFist, nf, shadow, ow, shade);
        hand_grown(dl, xf, kCuffG, 4, shadow, ow, shade);
        hand_grown(dl, xf, kFist, nf, none, ow, ink);
        hand_grown(dl, xf, kCuffG, 4, none, ow, ink);
        hand_face(dl, xf, kFist, nf, tok::paper());
        hand_face(dl, xf, kKnuckles, IM_ARRAYSIZE(kKnuckles), half);              // the curled fingers' first joints
        hand_face(dl, xf, kIndexSide, IM_ARRAYSIZE(kIndexSide), tok::mist());     // the index knuckle's right face
        hand_face(dl, xf, kSide, IM_ARRAYSIZE(kSide), tok::mist());               // the hand's right side
        hand_face(dl, xf, kThumbLow, IM_ARRAYSIZE(kThumbLow), low);               // under the thumb's root
        hand_face(dl, xf, kCuffG, 4, pcol);
        hand_face(dl, xf, kCuffGLow, 4, pdeep);
        return chip_at(37.0f, 82.0f);
      }
      const int ns = IM_ARRAYSIZE(kSil);
      hand_grown(dl, xf, kSil, ns, shadow, ow, shade);
      hand_grown(dl, xf, kCuffG, 4, shadow, ow, shade);
      hand_grown(dl, xf, kSil, ns, none, ow, ink);
      hand_grown(dl, xf, kCuffG, 4, none, ow, ink);
      hand_face(dl, xf, kSil, ns, tok::paper());
      hand_face(dl, xf, kFingerSide, IM_ARRAYSIZE(kFingerSide), tok::mist());   // the finger's right face
      hand_face(dl, xf, kCurl, IM_ARRAYSIZE(kCurl), half);                      // first joints of the curled fingers
      hand_face(dl, xf, kSide, IM_ARRAYSIZE(kSide), tok::mist());               // the hand's right side
      hand_face(dl, xf, kHollow, IM_ARRAYSIZE(kHollow), tok::mist());           // the hollow beside the thumb
      hand_face(dl, xf, kThumbLow, IM_ARRAYSIZE(kThumbLow), low);               // under the thumb
      hand_face(dl, xf, kCuffG, 4, pcol);
      hand_face(dl, xf, kCuffGLow, 4, pdeep);
      return chip_at(37.0f, 82.0f);
    }
    default: {  // 8 H Band
      static const HandPt kGlove[] = {
        {-5.8f, 0.0f, 5.8f}, {5.8f, 0.0f, 5.8f}, {9.4f, 28.5f, 2.5f},                                                   // finger, wider at its base
        {16.0f, 25.5f, 4.0f}, {20.5f, 26.8f, 1.5f}, {25.5f, 26.5f, 4.0f}, {30.0f, 28.6f, 1.5f}, {34.5f, 29.5f, 4.5f},   // three knuckles
        {39.5f, 37.0f, 6.0f}, {38.6f, 60.0f, 5.0f}, {33.5f, 65.0f, 5.0f}, {-3.0f, 65.0f, 5.0f}, {-9.0f, 60.0f, 5.0f},   // back of the hand, wrist
        {-21.0f, 50.5f, 7.0f}, {-20.5f, 38.0f, 6.0f}, {-12.0f, 34.5f, 3.5f}, {-9.2f, 30.0f, 2.0f},                      // thumb
      };
      static const HandPt kBand[] = {{-5.6f, 43.0f, 0.0f}, {39.25f, 42.0f, 0.0f}, {38.8f, 54.5f, 0.0f}, {1.0f, 55.5f, 0.0f}};
      static const HandPt kBandLow[] = {{-1.0f, 51.4f, 0.0f}, {38.9f, 50.4f, 0.0f}, {38.8f, 54.5f, 0.0f}, {1.0f, 55.5f, 0.0f}};
      static const float b0[] = {-5.6f, 43.0f, 39.25f, 42.0f}, b1[] = {1.0f, 55.5f, 38.8f, 54.5f},
                         c0[] = {9.4f, 29.0f, 9.8f, 37.5f}, c1[] = {20.5f, 27.8f, 20.7f, 35.5f}, c2[] = {30.0f, 29.6f, 30.1f, 36.0f},
                         c3[] = {-11.0f, 35.5f, -5.6f, 43.0f, 1.0f, 55.5f, 3.5f, 59.0f};
      const float bw = std::max(1.5f, 2.0f * u);
      const int ng = IM_ARRAYSIZE(kGlove);
      hand_grown(dl, xf, kGlove, ng, shadow, ow, shade);
      hand_grown(dl, xf, kGlove, ng, none, ow, ink);
      hand_face_grad(dl, xf, kGlove, ng, 0.0f, 22.0f, 12.0f, 64.0f, tok::paper(),
                     theme::lerp_color(tok::paper(), tok::mist(), 0.85f));
      hand_face(dl, xf, kBand, 4, pcol);
      hand_face(dl, xf, kBandLow, 4, pdeep);
      hand_stroke(dl, xf, b0, 2, ink, bw);
      hand_stroke(dl, xf, b1, 2, ink, bw);
      hand_stroke(dl, xf, c3, 4, ink, cw);
      hand_stroke(dl, xf, c0, 2, ink, cw);
      hand_stroke(dl, xf, c1, 2, ink, cw);
      hand_stroke(dl, xf, c2, 2, ink, cw);
      return chip_at(37.0f, 68.0f);
    }
  }
}

}  // namespace ms

// ============================================================================================
// 1. TITLE SCREEN (DIRECTION 6.2 & mockups/title.html: the name on the main stage)
// ============================================================================================
// A set of start screens, one picked at random per visit (title_pick.inl). They share one kit
// (title_kit.inl: grade, lockup, band, port chips, runway ticks, plate, F1 hint, the idle clock and
// the START exit); each screen adds only its own picture and motion, in its own file.
#include "title_kit.inl"
#include "title_a.inl"
#include "title_b.inl"
#include "title_c4a.inl"
#include "title_c5a.inl"
#include "title_d.inl"
#include "title_e.inl"
#include "title_pick.inl"

// ============================================================================================
// 2. MAIN MENU, SUBMENUS & ONLINE MENU (DIRECTION 6.3 & 6.4, mockups/main-menu.html & online.html)
// ============================================================================================
inline bool draw_main_menu(ImDrawList* dl, const theme::Fonts& fonts, MenuAnimState& anim,
                           const MuRedesignedUiSnapshot& snap, ImVec2 pic_min, ImVec2 pic_max,
                           float u_legacy, float t, float dt,
                           const gx::redesigned_ui::NetTelemetry& net = {}) {
  (void)u_legacy;
  anim.ms_row.valid = false;
  // 6.3: Unsupported menu kinds (menu_supported == 0): vanilla, whole screen.
  if (!snap.menu_supported) {
    anim.menu_active = false;
    return false;
  }
  const auto* def = theme::menu_def(snap.menu_kind, (int)snap.menu_online_page);
  if (!def) {
    anim.menu_active = false;
    return false;
  }

  namespace mo = gx::redesigned::motion;
  namespace tok = theme::tok;
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const bool is_online_menu = (snap.menu_kind == 8);

  // Build visible row list (prefer dynamic v2 snap.menu_row_* when populated).
  const bool has_dyn = (snap.menu_row_count > 0);
  int max_items = has_dyn ? std::min<int>((int)snap.menu_row_count, 8) : def->count;
  if (!has_dyn && snap.menu_item_count > 0 && (int)snap.menu_item_count < max_items) {
    max_items = (int)snap.menu_item_count;
  }

  int shown_idx[8];
  int visible_count = 0;
  for (int i = 0; i < max_items && i < 8; ++i) {
    const char* lbl = nullptr;
    if (has_dyn && snap.menu_row_labels[i][0] != '\0') lbl = snap.menu_row_labels[i];
    else if (i < def->count && def->items[i] && def->items[i][0] != '\0') lbl = def->items[i];
    if (!lbl || !lbl[0]) continue;
    if (!has_dyn && snap.menu_item_mask != 0u && (((snap.menu_item_mask >> i) & 1u) == 0u) &&
        i != (int)snap.menu_selection) {
      continue;
    }
    shown_idx[visible_count++] = i;
  }
  if (visible_count == 0) {
    shown_idx[0] = 0;
    visible_count = 1;
  }

  int sel_row = 0;
  for (int r = 0; r < visible_count; ++r) {
    if (shown_idx[r] == (int)snap.menu_selection) {
      sel_row = r;
      break;
    }
  }
  const int sel_item = shown_idx[sel_row];

  // Track screen / submenu / online-page / selection transitions cleanly.
  const bool kind_changed = (!anim.menu_active || anim.ms_menu_kind != (int)snap.menu_kind);
  const bool page_changed = (!kind_changed && is_online_menu && anim.ms_online_page != (int)snap.menu_online_page);
  if (kind_changed) {
    anim.menu_active = true;
    anim.ms_menu_kind = (int)snap.menu_kind;
    anim.ms_online_page = (int)snap.menu_online_page;
    anim.ms_sel_item = sel_item;
    anim.ms_enter_age = 0.0f;
    anim.ms_page_age = 10.0f;
    anim.ms_sel_age = 0.0f;
    anim.ms_plate_row.snap_to((float)sel_row);
    anim.ms_mm_height.snap_to(snap.css_online_opp_tag[0] ? 216.0f : 150.0f);
    anim.ms_opp_found = (snap.css_online_opp_tag[0] != '\0');
    anim.ms_opp_age = 10.0f;
  } else if (page_changed) {
    anim.ms_online_page = (int)snap.menu_online_page;
    anim.ms_sel_item = sel_item;
    anim.ms_page_age = 0.0f;
    anim.ms_sel_age = 0.0f;
    anim.ms_plate_row.snap_to((float)sel_row);
  }
  if (anim.ms_sel_item != sel_item) {
    anim.ms_sel_item = sel_item;
    anim.ms_sel_age = 0.0f;
  }
  const float safe_dt = std::max(0.0f, dt);
  anim.ms_enter_age += safe_dt;
  anim.ms_page_age += safe_dt;
  anim.ms_sel_age += safe_dt;

  // Selected row label & description
  const char* sel_label = (has_dyn && snap.menu_row_labels[sel_item][0] != '\0')
                              ? snap.menu_row_labels[sel_item]
                              : ((sel_item < def->count && def->items[sel_item]) ? def->items[sel_item] : "");
  const char* sel_desc = "";
  if (has_dyn && snap.menu_row_descs[sel_item][0] != '\0') sel_desc = snap.menu_row_descs[sel_item];
  else if (sel_item >= 0 && sel_item < def->count && def->descs[sel_item]) sel_desc = def->descs[sel_item];

  // ---- LAYER 0: Arena Backdrop, Blueprint Grid, Perspective Floor, Ghost Word ----
  if (is_online_menu) {
    ms::draw_radial_backdrop(dl, g.pic_min, g.pic_max,
                             ImVec2(g.pic_min.x + g.W * 0.74f, g.pic_min.y + g.H * 0.42f),
                             g.W * 0.70f, g.H * 0.80f,
                             theme::hex(0x14285E), theme::hex(0x0E1436), tok::ink900());
  } else {
    ms::draw_radial_backdrop(dl, g.pic_min, g.pic_max,
                             ImVec2(g.pic_min.x + g.W * 0.74f, g.pic_min.y + g.H * 0.46f),
                             g.W * 0.70f, g.H * 0.80f,
                             theme::hex(0x1C2268), theme::hex(0x0F1334), tok::ink900());
  }
  theme::blueprint_grid(dl, g.pic_min, g.pic_max, g.pic_min, u, 0.55f);

  if (!is_online_menu) {
    ms::draw_perspective_floor(dl, g, t);
    // Ghost word (6.3, option C1): the row's short name outlined on the floor, 16:9 only. Right edge x 1790,
    // bottom on y 952, fitted to a 480u box (about 460u type for "1-P", less for longer words).
    if (!g.is_narrow) {
      const char* gw = ms::ghost_word_for((int)snap.menu_kind, sel_item);
      ms::draw_ghost_word(dl, g, gw, g.ux(1790.0f), g.uy(952.0f), 460.0f, 480.0f, 1.0f, true);
    }
  }
  ms::draw_vignette(dl, g.pic_min, g.pic_max);
  theme::registration_marks(dl, ImVec2(g.safe_x0, g.pic_min.y), ImVec2(g.safe_x1, g.pic_max.y), u, 1.0f);

  // ---- LAYER 1: Top Chrome (Breadcrumb + Status): Frame 0, never animates ----
  char crumb[96];
  // The trail behind you (6.3): parents only, never this menu's own name (the eyebrow says it).
  if (snap.menu_breadcrumb[0] != '\0') {
    std::snprintf(crumb, sizeof crumb, "%s", snap.menu_breadcrumb);
  } else {
    std::snprintf(crumb, sizeof crumb, "%s", snap.menu_kind == 0 ? "" : "MAIN MENU");
  }
  // The online menu shows no tag in the status: its card does (6.3).
  ms::draw_top_chrome(dl, fonts, g, snap, crumb, nullptr, true, is_online_menu);

  // ---- LAYER 2: Eyebrow & Online Service Segment Tab ----
  const float x_margin = g.safe_x0 + g.menu_margin;
  const float eyebrow_y = g.uy(is_online_menu ? 150.0f : 196.0f);
  {
    const theme::Type et = theme::role(fonts, theme::Role::LabelL, u);
    theme::TextOpts eo;
    eo.tracking = et.tracking;
    eo.upper = true;
    const float ecap = theme::cap_height(et.font, et.px);
    const float emid = eyebrow_y + ecap * 0.5f;
    dl->AddRectFilled(ImVec2(x_margin, std::round(emid - g.stroke(1.0f))),
                      ImVec2(x_margin + 56.0f * u, std::round(emid + g.stroke(1.0f))), tok::signal());
    theme::draw_text(dl, et, ImVec2(std::round(x_margin + 72.0f * u), std::round(eyebrow_y + ecap)),
                     tok::haze(), is_online_menu ? "ONLINE PLAY" : def->heading, eo);
  }

  if (is_online_menu) {
    // Two-segment blade tab at y = 186u (52u high): YOUGAME | SLIPPI + [Z] SWITCH SERVICE (6.4)
    const float ty0 = g.uy(186.0f), th = 52.0f * u, ty1 = ty0 + th, tmid = ty0 + th * 0.5f;
    theme::Type st = theme::role(fonts, theme::Role::Title, u, 26.0f);
    st.tracking = 0.06f * st.em;
    theme::TextOpts so;
    so.tracking = st.tracking;
    so.upper = true;
    const float scap = theme::cap_height(st.font, st.px);
    const char* seg_names[2] = {"YOUGAME", "SLIPPI"};
    float sx = x_margin + th * 0.5f * theme::kTanSlant;
    for (int i = 0; i < 2; ++i) {
      const bool active = (i == (int)snap.menu_online_page);
      const float tw = ms::measure_type(st, seg_names[i], so);
      const float sw = tw + 48.0f * u;
      if (active) {
        theme::blade(dl, ImVec2(sx, ty0), ImVec2(sx + sw, ty1), tok::paper(), tmid);
      } else {
        theme::blade(dl, ImVec2(sx, ty0), ImVec2(sx + sw, ty1), tok::ink800(0.92f), tmid);
        theme::blade_outline(dl, ImVec2(sx, ty0), ImVec2(sx + sw, ty1), tok::ink500(), g.stroke(1.0f), tmid);
      }
      const float tx = std::round(sx + 24.0f * u - scap * 0.5f * theme::kTanSlant);
      theme::draw_text(dl, st, ImVec2(tx, std::round(tmid + scap * 0.5f)),
                       active ? tok::void_() : tok::haze(), seg_names[i], so);
      sx += sw;
    }
    // [Z] SWITCH SERVICE beside the segment tab: Z turns the page (mu_slippi_menu.c); L and R step
    // the selected row's slider.
    float lx = sx + 18.0f * u;
    lx += theme::draw_glyph(dl, fonts, theme::Glyph::Z, ImVec2(lx, tmid), u) + 10.0f * u;
    const theme::Type lt = theme::role(fonts, theme::Role::Label, u, 14.0f);
    theme::TextOpts lo;
    lo.tracking = lt.tracking;
    lo.upper = true;
    const float lcap = theme::cap_height(lt.font, lt.px);
    theme::draw_text(dl, lt, ImVec2(std::round(lx), std::round(tmid + lcap * 0.5f)),
                     tok::haze(), "SWITCH SERVICE", lo);
  }

  // ---- LAYER 3: Menu List + Travelling Signal Plate ----
  const float list_top_u = is_online_menu ? 272.0f : 240.0f;
  float row_h_u = 112.0f;
  if (is_online_menu) {
    row_h_u = (visible_count <= 5) ? 100.0f : 84.0f;
  } else if (visible_count >= 8) {
    row_h_u = 84.0f;
  } else if (visible_count >= 7) {
    row_h_u = 100.0f;
  }
  const float list_top = g.uy(list_top_u);
  const float row_h = row_h_u * u;
  const float plate_row = anim.ms_plate_row.step((float)sel_row, dt, mo::kSpringUi);

  const mo::Entrance plate_in = mo::enter_value(anim.ms_enter_age, mo::kBase, mo::kSnap);
  const mo::Entrance page_in = mo::enter_value(anim.ms_page_age, mo::kFast, mo::kSnap);
  const float page_slide = -28.0f * u * page_in.travel;

  const float plate_rest_x1 = g.safe_x0 + (g.is_narrow ? 760.0f : 820.0f) * u;
  const float plate_x0 = g.pic_min.x - 80.0f * u;
  const float plate_w_full = plate_rest_x1 - plate_x0;
  const float plate_x1 = plate_x0 + plate_w_full * (mo::full() ? std::max(0.15f, plate_in.t) : 1.0f);
  const float plate_y0 = list_top + plate_row * row_h;
  const float plate_y1 = plate_y0 + row_h;
  const float plate_mid = (plate_y0 + plate_y1) * 0.5f;

  // Where the plate rests on the selected row: the title's START plate lands here (title::draw_layers).
  anim.ms_row.valid = true;
  anim.ms_row.plate_min = ImVec2(plate_x0, list_top + (float)sel_row * row_h);
  anim.ms_row.plate_max = ImVec2(plate_rest_x1, list_top + (float)(sel_row + 1) * row_h);
  // While the title's plate is on its way here the menu draws none of its own (it lands at 260 ms).
  const bool title_plate_flying = title::plate_in_flight(anim);

  if (!title_plate_flying) ms::draw_signal_plate(dl, plate_x0, plate_y0, plate_x1, plate_y1, u, 1.0f);

  // Plate convex clip planes for the split-colour cursor rule (DIRECTION 4.7, round 2)
  const theme::Plane plate_planes[3] = {
    theme::keep_below(plate_y0),
    theme::keep_above(plate_y1),
    theme::keep_left_of_slant(plate_x1, plate_mid),
  };

  // Row typography sizes scaled cleanly to row height
  const float sel_name_u = (row_h_u >= 110.0f) ? 92.0f : ((row_h_u >= 96.0f) ? 82.0f : 68.0f);
  const float idle_name_u = (row_h_u >= 110.0f) ? 72.0f : ((row_h_u >= 96.0f) ? 64.0f : 54.0f);
  const float idx_x = x_margin;
  const float name_x = x_margin + 68.0f * u;
  const float tail_right = plate_rest_x1 - 74.0f * u;   // clears the two signal-ink bars cleanly

  for (int r = 0; r < visible_count; ++r) {
    const int idx = shown_idx[r];
    const bool selected = (r == sel_row);
    const char* raw_lbl = (has_dyn && snap.menu_row_labels[idx][0] != '\0')
                              ? snap.menu_row_labels[idx]
                              : ((idx < def->count && def->items[idx]) ? def->items[idx] : "");
    char lbl[40];
    ms::upper_ascii(lbl, sizeof lbl, raw_lbl);
    const bool disabled = (((snap.menu_row_disabled_mask >> idx) & 1u) != 0u) ||
                          (!has_dyn && snap.menu_item_mask != 0u && (((snap.menu_item_mask >> idx) & 1u) == 0u));
    const bool coming_soon = (((snap.menu_row_coming_soon_mask >> idx) & 1u) != 0u);
    const bool has_slider = (snap.menu_row_has_slider[idx] != 0) && (snap.menu_row_slider_text[idx][0] != '\0');
    // 6.4: the tab names the service, so a row drops its service prefix. "BOTH " goes only when the
    // row's slider chip carries the value.
    const char* lbl_show = lbl;
    if (is_online_menu) {
      if (std::strncmp(lbl_show, "YOUGAME ", 8) == 0) lbl_show += 8;
      else if (std::strncmp(lbl_show, "SLIPPI ", 7) == 0) lbl_show += 7;
      else if (has_slider && std::strncmp(lbl_show, "BOTH ", 5) == 0) lbl_show += 5;
    }

    const mo::Entrance row_e = mo::enter(anim.ms_enter_age, mo::kBase, mo::kSnap, mo::stagger(r));
    // 4.7 round 2: selected row and all rows in Reduced/Off are at full opacity on frame 0.
    const float row_a = (selected || !mo::full()) ? 1.0f : row_e.alpha;
    const float row_dx = -28.0f * u * row_e.travel + page_slide;
    const float ry0 = list_top + (float)r * row_h;
    const float ry1 = ry0 + row_h;
    const float rmid = (ry0 + ry1) * 0.5f;

    char idx_str[8];
    std::snprintf(idx_str, sizeof idx_str, "%02d", r + 1);

    // Reserve space for trailing element (slider / coming soon / ENTER A) so name shrinks before colliding.
    float tail_w = 0.0f;
    char slider_val[36] = {};
    if (has_slider) {
      ms::extract_active_slider_token(snap.menu_row_slider_text[idx], slider_val, sizeof slider_val);
      theme::Type svt = theme::role(fonts, theme::Role::Title, u, 22.0f);
      svt.tracking = 0.10f * svt.em;
      theme::TextOpts svo; svo.tracking = svt.tracking;
      tail_w = ms::measure_type(svt, slider_val, svo) + 28.0f * u + 2.0f * (11.0f + 10.0f) * u;
    } else if (coming_soon) {
      theme::Type cst = theme::role(fonts, theme::Role::Title, u, 16.0f);
      cst.tracking = 0.12f * cst.em;
      theme::TextOpts cso; cso.tracking = cst.tracking;
      tail_w = ms::measure_type(cst, "COMING SOON", cso) + 20.0f * u;
    } else if (selected && !disabled && !is_online_menu) {
      theme::Type gt = theme::role(fonts, theme::Role::LabelL, u, 18.0f);
      gt.font = theme::pick_font(fonts.b700);
      gt.tracking = 0.14f * gt.em;
      theme::TextOpts go; go.tracking = gt.tracking;
      tail_w = ms::measure_type(gt, "ENTER", go) + 12.0f * u + 28.0f * u;
    }

    const float name_max_w = std::max(120.0f * u, (tail_right - tail_w - 22.0f * u) - name_x);
    theme::Type nt = selected ? theme::role(fonts, theme::Role::DisplayL, u, sel_name_u)
                              : theme::role(fonts, theme::Role::DisplayM, u, idle_name_u);
    char name_fit[44];
    theme::Type nf = nt;
    theme::TextOpts no;
    no.tracking = nt.tracking;
    nf.px = theme::fit_text(nt, lbl_show, no, name_max_w, name_fit, sizeof name_fit);
    const float ncap = theme::cap_height(nf.font, nf.px);
    const float nbase = std::round(rmid + ncap * 0.5f);

    if (selected) {
      // The selected row's words as the plate shows them (the title's flying plate inks these).
      MenuRowDraw& rd = anim.ms_row;
      rd.idx_type = theme::role(fonts, theme::Role::Mono, u);
      rd.idx_type.font = theme::pick_font(fonts.jb700);
      const float icap = theme::cap_height(rd.idx_type.font, rd.idx_type.px);
      rd.idx_pos = ImVec2(std::round(idx_x + row_dx), std::round(rmid + icap * 0.5f));
      std::snprintf(rd.idx, sizeof rd.idx, "%s", idx_str);
      rd.name_type = nf;
      rd.name_type.tracking = no.tracking;
      rd.name_pos = ImVec2(std::round(name_x + row_dx), nbase);
      std::snprintf(rd.name, sizeof rd.name, "%s", name_fit);
    }

    auto draw_row_pass = [&](bool on_plate) {
      // Index ("01"..)
      theme::Type it = theme::role(fonts, theme::Role::Mono, u);
      if (on_plate) it.font = theme::pick_font(fonts.jb700);
      theme::TextOpts io;
      io.tracking = it.tracking;
      io.tabular = true;
      const float icap = theme::cap_height(it.font, it.px);
      const ImU32 icol = on_plate ? tok::signal_ink((disabled ? 0.50f : 1.0f) * row_a)
                                  : tok::haze((disabled ? 0.35f : 1.0f) * row_a);
      theme::draw_text(dl, it, ImVec2(std::round(idx_x + row_dx), std::round(rmid + icap * 0.5f)),
                       icol, idx_str, io);

      // Row name
      const float name_mul = disabled ? (on_plate ? 0.40f : 0.28f) : (on_plate ? 1.0f : 0.78f);
      const ImU32 ncol = on_plate ? tok::signal_ink(name_mul * row_a) : tok::mist(name_mul * row_a);
      theme::draw_text(dl, nf, ImVec2(std::round(name_x + row_dx), nbase), ncol, name_fit, no);

      // Trailing element
      const float tr_x = tail_right + row_dx;
      if (has_slider && slider_val[0]) {
        theme::Type svt = theme::role(fonts, theme::Role::Title, u, 22.0f);
        svt.tracking = 0.10f * svt.em;
        theme::TextOpts svo; svo.tracking = svt.tracking;
        const float svw = ms::measure_type(svt, slider_val, svo);
        const float bw = svw + 28.0f * u;
        const float bh = 36.0f * u;
        const float aw = 11.0f * u, ah = 16.0f * u, ag = 10.0f * u;
        const float rx_arrow = tr_x;
        const float bx1 = rx_arrow - aw - ag;
        const float bx0 = bx1 - bw;
        const float lx_arrow = bx0 - ag;
        const ImU32 acol = on_plate ? tok::signal_ink(row_a) : tok::haze(0.80f * row_a);
        const ImVec2 lt_pts[3] = {ImVec2(lx_arrow - aw, rmid), ImVec2(lx_arrow, rmid - ah * 0.5f), ImVec2(lx_arrow, rmid + ah * 0.5f)};
        const ImVec2 rt_pts[3] = {ImVec2(rx_arrow, rmid), ImVec2(rx_arrow - aw, rmid - ah * 0.5f), ImVec2(rx_arrow - aw, rmid + ah * 0.5f)};
        theme::poly_n(dl, lt_pts, 3, acol);
        theme::poly_n(dl, rt_pts, 3, acol);
        if (on_plate) {
          theme::blade(dl, ImVec2(bx0, rmid - bh * 0.5f), ImVec2(bx1, rmid + bh * 0.5f), tok::signal_ink(row_a), rmid);
        } else {
          theme::blade(dl, ImVec2(bx0, rmid - bh * 0.5f), ImVec2(bx1, rmid + bh * 0.5f), tok::ink700(0.92f * row_a), rmid);
          theme::blade_outline(dl, ImVec2(bx0, rmid - bh * 0.5f), ImVec2(bx1, rmid + bh * 0.5f), tok::ink500(row_a), g.stroke(1.0f), rmid);
        }
        const float svcap = theme::cap_height(svt.font, svt.px);
        theme::draw_text(dl, svt,
                         ImVec2(std::round(bx0 + 14.0f * u - svcap * 0.5f * theme::kTanSlant), std::round(rmid + svcap * 0.5f)),
                         on_plate ? tok::signal(row_a) : tok::mist(row_a), slider_val, svo);
      } else if (coming_soon) {
        theme::Type cst = theme::role(fonts, theme::Role::Title, u, 16.0f);
        cst.tracking = 0.12f * cst.em;
        theme::TextOpts cso; cso.tracking = cst.tracking;
        const float csw = ms::measure_type(cst, "COMING SOON", cso);
        const float bw = csw + 20.0f * u;
        const float bh = 26.0f * u;
        const float bx0 = tr_x - bw;
        theme::blade_outline(dl, ImVec2(bx0, rmid - bh * 0.5f), ImVec2(tr_x, rmid + bh * 0.5f),
                             on_plate ? tok::signal_ink(0.55f * row_a) : tok::ink500(row_a), g.stroke(1.0f), rmid);
        const float cscap = theme::cap_height(cst.font, cst.px);
        theme::draw_text(dl, cst,
                         ImVec2(std::round(bx0 + 10.0f * u - cscap * 0.5f * theme::kTanSlant), std::round(rmid + cscap * 0.5f)),
                         on_plate ? tok::signal_ink(0.70f * row_a) : tok::haze(row_a), "COMING SOON", cso);
      } else if (selected && !disabled && !is_online_menu && on_plate) {
        // "ENTER (A)" inside the signal plate (main-menu.html: .go)
        theme::Type gt = theme::role(fonts, theme::Role::LabelL, u, 18.0f);
        gt.font = theme::pick_font(fonts.b700);
        gt.tracking = 0.14f * gt.em;
        theme::TextOpts go; go.tracking = gt.tracking;
        const float gw = ms::measure_type(gt, "ENTER", go);
        const float cr = 14.0f * u;
        const float cx_btn = tr_x - cr;
        const float gcap = theme::cap_height(gt.font, gt.px);
        theme::draw_text(dl, gt, ImVec2(std::round(cx_btn - cr - 12.0f * u - gw), std::round(rmid + gcap * 0.5f)),
                         tok::signal_ink(row_a), "ENTER", go);
        dl->AddCircleFilled(ImVec2(cx_btn, rmid), cr, tok::signal_ink(row_a), 28);
        theme::Type at = theme::role(fonts, theme::Role::Label, u, 15.0f);
        at.font = theme::pick_font(fonts.b700);
        at.tracking = 0.0f;
        const float aw = ms::measure_type(at, "A");
        const float acap = theme::cap_height(at.font, at.px);
        theme::draw_text(dl, at, ImVec2(std::round(cx_btn - aw * 0.5f), std::round(rmid + acap * 0.5f)),
                         tok::signal(row_a), "A");
      }
    };

    // Fast path when plate is wholly outside or wholly covering this row; split-colour draw during travel!
    const bool plate_outside = title_plate_flying || (ry1 <= plate_y0 + 0.5f || ry0 >= plate_y1 - 0.5f);
    const bool plate_full_cover = (!plate_outside && plate_y0 <= ry0 + 0.5f && plate_y1 >= ry1 - 0.5f &&
                                   plate_x1 >= plate_rest_x1 - 1.0f);
    if (plate_outside) {
      draw_row_pass(false);
    } else if (plate_full_cover) {
      draw_row_pass(true);
    } else {
      theme::draw_split(plate_planes, 3, draw_row_pass);
    }
  }

  // ---- LAYER 4: Right-Side Surface (Online Player Card + Console OR the Row Caption) ----
  const mo::Entrance right_e = mo::enter(anim.ms_enter_age, mo::kSlow, mo::kSnap, 0.06f);
  const float right_a = mo::full() ? right_e.alpha : 1.0f;
  const float right_dx = 36.0f * u * right_e.travel;

  if (is_online_menu) {
    // Description under the left list at (margin, 804u)
    if (sel_desc && sel_desc[0]) {
      const theme::Type bt = theme::role(fonts, theme::Role::Body, u);
      const float dw = std::min(700.0f * u, plate_rest_x1 - x_margin - 40.0f * u);
      ms::draw_wrapped_text(dl, bt, ImVec2(x_margin, g.uy(804.0f)), dw, 28.0f * u, 3, tok::mist(), sel_desc);
    }
    ms::draw_online_player_card(dl, fonts, g, snap, sel_label, right_dx, right_a, net);
    ms::draw_matchmaking_console(dl, fonts, g, anim, snap, t, dt, right_dx, right_a, net);
  } else {
    // Caption (6.3, option C1): the selected row's description beside the row, no title, no counter,
    // no child list. It is at the new row on frame 0; the lead rule wipes out of the plate side.
    const float cap_x = plate_rest_x1 + (g.is_narrow ? 80.0f : 160.0f) * u + right_dx;
    const float cap_w = 330.0f * u;
    const float rule_x0 = plate_rest_x1 + (g.is_narrow ? 24.0f : 88.0f) * u + right_dx;
    const float rule_x1 = plate_rest_x1 + (g.is_narrow ? 64.0f : 144.0f) * u + right_dx;
    const float sel_mid = list_top + ((float)sel_row + 0.5f) * row_h;
    const theme::Type bt = theme::role(fonts, theme::Role::Body, u);
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    const float line_h = 28.0f * u;
    const bool row_disabled = ((snap.menu_row_disabled_mask >> sel_item) & 1u) != 0u;
    const char* disabled_str = "UNAVAILABLE IN CURRENT STATE";
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float desc_h = (sel_desc && sel_desc[0])
                             ? ms::draw_wrapped_text(nullptr, bt, ImVec2(0.0f, 0.0f), cap_w, line_h, 3,
                                                     tok::paper(), sel_desc)
                             : 0.0f;
    const float dis_h = row_disabled ? (desc_h > 0.0f ? 12.0f * u : 0.0f) + mcap : 0.0f;
    const float block_h = desc_h + dis_h;
    const float top = std::round(sel_mid - block_h * 0.5f);
    float py = top;
    if (desc_h > 0.0f) {
      ms::draw_wrapped_text(dl, bt, ImVec2(cap_x, top), cap_w, line_h, 3, tok::paper(right_a), sel_desc);
      py += desc_h;
    }
    if (row_disabled) {
      if (desc_h > 0.0f) py += 12.0f * u;
      theme::TextOpts mo_opts;
      mo_opts.tracking = mt.tracking;
      theme::draw_text(dl, mt, ImVec2(std::round(cap_x), std::round(py + mcap)), tok::haze(right_a),
                       disabled_str, mo_opts);
      py += mcap;
    }
    // Lead rule: 2u signal on the centre of the first line; same mark as the eyebrow rule over the list.
    if (block_h > 0.0f) {
      const float first_mid = (desc_h > 0.0f)
                                  ? top + theme::ascent(bt.font, bt.px) - theme::cap_height(bt.font, bt.px) * 0.5f
                                  : top + mcap * 0.5f;
      const mo::Entrance wipe = mo::enter_value(anim.ms_sel_age, mo::kFast, mo::kSnap);
      const float wt = mo::full() ? wipe.t : 1.0f;
      const float rh = g.stroke(2.0f);
      const float ry = std::round(first_mid - rh * 0.5f);
      dl->AddRectFilled(ImVec2(std::round(rule_x0), ry),
                        ImVec2(std::round(rule_x0 + (rule_x1 - rule_x0) * wt), ry + rh), tok::signal(right_a));
    }

    // Optional notice plate (6.3: warn-edged plate under the caption, body-s), kept above y 940.
    if (snap.menu_notice[0] != '\0') {
      const float nw = 560.0f * u;
      const float nh = 64.0f * u;
      const float ny0 = std::min(py + 20.0f * u, g.uy(940.0f) - nh);
      const float nx = cap_x;
      theme::plate(dl, ImVec2(nx + 6.0f * u, ny0 + 6.0f * u), ImVec2(nx + nw + 6.0f * u, ny0 + nh + 6.0f * u),
                   tok::void_(tok::kHardShadow * right_a));
      theme::plate(dl, ImVec2(nx, ny0), ImVec2(nx + nw, ny0 + nh), tok::ink800(0.92f * right_a));
      dl->AddRectFilled(ImVec2(nx, ny0), ImVec2(nx + 4.0f * u, ny0 + nh), tok::warn(right_a));
      dl->AddRectFilled(ImVec2(nx, ny0), ImVec2(nx + nw, ny0 + g.stroke(1.0f)), tok::paper(0.10f * right_a));
      ms::draw_wrapped_text(dl, theme::role(fonts, theme::Role::BodyS, u),
                            ImVec2(nx + 18.0f * u, ny0 + 11.0f * u), nw - 32.0f * u, 21.0f * u, 2,
                            tok::paper(right_a), snap.menu_notice);
    }
  }

  // ---- LAYER 5: Footer Hint Bar (Frame 0, never animates) ----
  ms::FooterPrompt prompts[4];
  int pcount = 0;
  if (is_online_menu) {
    const bool in_queue = (snap.css_online_searching != 0 || snap.css_online_opp_tag[0] != '\0');
    if (in_queue) {
      prompts[pcount++] = {theme::Glyph::B, false, theme::Glyph::A, nullptr, "CANCEL SEARCH", 1.0f};
    } else {
      prompts[pcount++] = {theme::Glyph::A, false, theme::Glyph::A, nullptr, "SELECT", 1.0f};
      prompts[pcount++] = {theme::Glyph::B, false, theme::Glyph::A, nullptr, "BACK", 1.0f};
      if (snap.menu_row_has_slider[sel_item] && snap.menu_row_slider_text[sel_item][0]) {
        prompts[pcount++] = {theme::Glyph::StickLR, false, theme::Glyph::A, nullptr, "SWITCH", 1.0f};
      }
    }
#ifdef __APPLE__
    ms::draw_footer_bar(dl, fonts, g, prompts, pcount, "ROLLBACK NETPLAY · ESC SETTINGS");
#else
    ms::draw_footer_bar(dl, fonts, g, prompts, pcount, "ROLLBACK NETPLAY · F1 PC SETTINGS");
#endif
  } else {
    prompts[pcount++] = {theme::Glyph::A, false, theme::Glyph::A, nullptr, "SELECT", 1.0f};
    prompts[pcount++] = {theme::Glyph::B, false, theme::Glyph::A, nullptr, "BACK", 1.0f};
    prompts[pcount++] = {theme::Glyph::Key, false, theme::Glyph::A, title::kSettingsKey, title::kSettingsLabel, 1.0f};
    if (snap.menu_row_has_slider[sel_item] && snap.menu_row_slider_text[sel_item][0]) {
      prompts[pcount++] = {theme::Glyph::StickLR, false, theme::Glyph::A, nullptr, "SWITCH", 1.0f};
    }
    char rules_buf[64];
    if (snap.css_stocks > 0 && snap.css_time_minutes > 0) {
      std::snprintf(rules_buf, sizeof rules_buf, "RULES · %u STOCK · %u:00",
                    (unsigned)snap.css_stocks, (unsigned)snap.css_time_minutes);
    } else {
      std::snprintf(rules_buf, sizeof rules_buf, "RULES · 4 STOCK · 8:00 · ITEMS OFF");
    }
    ms::draw_footer_bar(dl, fonts, g, prompts, pcount, rules_buf);
  }
  return true;
}

// ============================================================================================
// 3. MAIN STAGE CHARACTER SELECT & ONLINE CSS (DIRECTION 6.5 & 6.6)
// Vanilla 9/9/7+Random slanted roster tiles mapped from published css_icon_rect[26][4],
// 4 Production Port Doors (410x404u), seam-mounted signal READY TO FIGHT band, and
// full Online CSS Matchmaking Console + Opponent Card + Chat Toasts + Rating Roll.
// ============================================================================================
inline void draw_css(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                     MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                     ImVec2 pic_min, ImVec2 pic_max, float u_legacy, float t, float dt,
                     const gx::redesigned_ui::NetTelemetry& net = {}) {
  (void)u_legacy;
  // 6.5: MEX builds fall back to vanilla whole screen.
  if (snap.css_is_mex != 0) {
    anim.css_active = false;
    return;
  }

  namespace mo = gx::redesigned::motion;
  namespace tok = theme::tok;
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float safe_dt = mo::clamp_dt(dt);

  if (!anim.css_active) {
    anim.css_active = true;
    anim.css_enter_age = 0.0f;
    anim.css_was_ready = (snap.css_ready_to_fight != 0);
    anim.css_ready_age = anim.css_was_ready ? 10.0f : 10.0f;
    for (int i = 0; i < 4; ++i) {
      anim.css_last_locked[i] = snap.css_ports[i].locked;
      anim.css_lock_flash_age[i] = 10.0f;
    }
  }
  anim.css_enter_age += safe_dt;

  const bool is_ready = (snap.css_ready_to_fight != 0);
  if (is_ready && !anim.css_was_ready) {
    anim.css_ready_age = 0.0f;
  }
  anim.css_was_ready = is_ready;
  if (is_ready) anim.css_ready_age += safe_dt;

  for (int i = 0; i < 4; ++i) {
    if (snap.css_ports[i].locked && !anim.css_last_locked[i]) {
      anim.css_lock_flash_age[i] = 0.0f;
    }
    anim.css_last_locked[i] = snap.css_ports[i].locked;
    if (anim.css_lock_flash_age[i] < 10.0f) anim.css_lock_flash_age[i] += safe_dt;
  }

  // Online CSS quick-chat feed capture (DIRECTION 6.6)
  if (snap.css_is_online) {
    for (int i = 0; i < anim.css_chat_count; ++i) anim.css_chat_log[i].age += safe_dt;
    if (snap.css_online_chat[0] != '\0' && std::strcmp(snap.css_online_chat, anim.css_last_chat) != 0) {
      std::snprintf(anim.css_last_chat, sizeof anim.css_last_chat, "%s", snap.css_online_chat);
      const int shift = std::min(anim.css_chat_count, 2);
      for (int i = shift; i > 0; --i) anim.css_chat_log[i] = anim.css_chat_log[i - 1];
      std::snprintf(anim.css_chat_log[0].text, sizeof anim.css_chat_log[0].text, "%s", snap.css_online_chat);
      anim.css_chat_log[0].port = 1;
      anim.css_chat_log[0].age = 0.0f;
      anim.css_chat_count = std::min(3, anim.css_chat_count + 1);
    }
  }

  // Exact door count: 1 -> 1, 2 -> 2, else 4
  const int doors = (snap.css_door_count == 1) ? 1 : ((snap.css_door_count == 2) ? 2 : 4);

  // ---- LAYER 0: Arena Radial Backdrop + 50% Blueprint Grid + Vignette + Registration Marks ----
  ms::draw_radial_backdrop(dl, pic_min, pic_max,
                           ImVec2(g.cx, pic_min.y + g.H * 0.30f),
                           g.W * 0.68f, g.H * 0.70f,
                           theme::hex(0x171C56), theme::hex(0x0D1130), tok::ink900());
  theme::blueprint_grid(dl, pic_min, pic_max, pic_min, u, 0.50f);
  ms::draw_vignette(dl, pic_min, pic_max);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, 1.0f);

  const float M = g.select_margin;
  const float x_left = g.safe_x0 + M;
  const float x_right = g.safe_x1 - M;
  const float cw = x_right - x_left;

  // ---- World-to-Screen Single Affine Transform for Vanilla Roster Geometry (DIRECTION 6.5) ----
  const ms::CssRoster roster = ms::css_roster(g);
  const float tw = roster.tw;
  const float tg = roster.tg;
  const float th = roster.th;
  const float row_inset = roster.row_inset;
  const float roster_x0 = roster.x0;
  const float roster_x1 = roster.x1;
  const float roster_y0 = g.uy(140.0f);
  const float roster_y1 = roster_y0 + 3.0f * th + 2.0f * 10.0f * u;  // y 544u

  float wx_min = 1e9f, wx_max = -1e9f, wy_min = 1e9f, wy_max = -1e9f;
  bool use_published_rects = false;
  if (snap.snapshot_version >= 7u && snap.css_rects_valid != 0) {
    int valid_cnt = 0;
    for (int ic = 0; ic < 26; ++ic) {
      const float l = snap.css_icon_rect[ic][0], r = snap.css_icon_rect[ic][1];
      const float top_w = snap.css_icon_rect[ic][2], bot_w = snap.css_icon_rect[ic][3];
      if (r > l + 0.1f && top_w > bot_w + 0.1f) {
        wx_min = std::min(wx_min, l);
        wx_max = std::max(wx_max, r);
        wy_min = std::min(wy_min, bot_w);
        wy_max = std::max(wy_max, top_w);
        ++valid_cnt;
      }
    }
    use_published_rects = (valid_cnt >= 20 && wx_max > wx_min + 1.0f && wy_max > wy_min + 1.0f);
  }

  auto css_world_to_px = [&](float wx, float wy) -> ImVec2 {
    if (use_published_rects) {
      const float nx = (wx - wx_min) / (wx_max - wx_min);
      const float ny = (wy_max - wy) / (wy_max - wy_min);
      return ImVec2(roster_x0 + nx * (roster_x1 - roster_x0),
                    roster_y0 + ny * (roster_y1 - roster_y0));
    }
    const float nx = std::clamp(mu_rui_css_world_to_nx(wx), 0.0f, 1.0f);
    const float ny = std::clamp(mu_rui_css_world_to_ny(wy), 0.0f, 1.0f);
    return g.pt(nx, ny);
  };

  // Compute all 26 tile screen rects (vanilla 9 / 9 / 7+Random).
  ImVec2 tile_a[26], tile_b[26];
  for (int ic = 0; ic < 26; ++ic) {
    if (use_published_rects) {
      const float l = snap.css_icon_rect[ic][0], r = snap.css_icon_rect[ic][1];
      const float top_w = snap.css_icon_rect[ic][2], bot_w = snap.css_icon_rect[ic][3];
      if (r > l + 0.1f && top_w > bot_w + 0.1f) {
        const ImVec2 pa = css_world_to_px(l, top_w);
        const ImVec2 pb = css_world_to_px(r, bot_w);
        // Subtle 1.5u half-gap inset keeps crisp slanted separation while staying <= 2u of hit rect.
        const float pad_x = std::min(2.0f * u, (pb.x - pa.x) * 0.03f);
        const float pad_y = std::min(2.0f * u, (pb.y - pa.y) * 0.03f);
        tile_a[ic] = ImVec2(pa.x + pad_x, pa.y + pad_y);
        tile_b[ic] = ImVec2(pb.x - pad_x, pb.y - pad_y);
        continue;
      }
    }
    // Canonical vanilla 9 / 9 / 7 + Random layout (DIRECTION 6.5 & _select.css)
    const int row = (ic < 9) ? 0 : ((ic < 18) ? 1 : 2);
    const int col = (row == 0) ? ic : ((row == 1) ? (ic - 9) : (ic - 18));
    const float tx0 = roster_x0 + (row == 2 ? row_inset : 0.0f) + (float)col * (tw + tg);
    const float ty0 = roster_y0 + (float)row * (th + 10.0f * u);
    tile_a[ic] = ImVec2(tx0, ty0);
    tile_b[ic] = ImVec2(tx0 + tw, ty0 + th);
  }

  // ---- LAYER 1: Header Bar (y 40..116, three vanilla zones: Mode | Rules | Back) ----
  {
    const float hy0 = g.uy(40.0f), hy1 = g.uy(116.0f), hmid = (hy0 + hy1) * 0.5f;
    const float hgap = 16.0f * u;
    const bool show_vs_tabs = !snap.css_is_online && !snap.is_online &&
                              (snap.css_mode_kind == MU_RUI_CSS_MODE_VS) &&
                              !snap.is_training && (snap.css_match_type != 1);

    // 1. Mode segment (SINGLES | TEAMS or Mode Name blade)
    float hx = x_left + (hy1 - hy0) * 0.5f * theme::kTanSlant;
    theme::Type seg_t = theme::role(fonts, theme::Role::Title, u, 28.0f);
    seg_t.tracking = 0.04f * seg_t.em;
    theme::TextOpts seg_o; seg_o.tracking = seg_t.tracking; seg_o.upper = true;
    const float seg_cap = theme::cap_height(seg_t.font, seg_t.px);

    if (show_vs_tabs) {
      const char* tabs[2] = {"SINGLES", "TEAMS"};
      const float pad_x = (g.is_narrow ? 20.0f : 26.0f) * u;
      const bool is_teams = (snap.css_is_teams != 0);
      for (int k = 0; k < 2; ++k) {
        const bool on = (k == (is_teams ? 1 : 0));
        const float sw = ms::measure_type(seg_t, tabs[k], seg_o) + 2.0f * pad_x;
        if (on) {
          theme::blade(dl, ImVec2(hx, hy0), ImVec2(hx + sw, hy1), tok::paper(), hmid);
        } else {
          theme::blade(dl, ImVec2(hx, hy0), ImVec2(hx + sw, hy1), tok::ink800(0.92f), hmid);
          theme::blade_outline(dl, ImVec2(hx, hy0), ImVec2(hx + sw, hy1),
                               snap.css_hover_header == MU_RUI_CSS_HDR_TEAMS ? tok::signal() : tok::ink500(),
                               g.stroke(snap.css_hover_header == MU_RUI_CSS_HDR_TEAMS ? 2.0f : 1.0f), hmid);
        }
        theme::draw_text(dl, seg_t, ImVec2(std::round(hx + pad_x), std::round(hmid + seg_cap * 0.5f)),
                         on ? tok::void_() : tok::haze(), tabs[k], seg_o);
        hx += sw;
      }
    } else {
      char mtitle[48];
      ms::format_css_mode_title(snap, mtitle, sizeof mtitle);
      theme::Type mt_t = theme::role(fonts, theme::Role::Heading, u, g.is_narrow ? 34.0f : 44.0f);
      const float mw = ms::measure_type(mt_t, mtitle) + 48.0f * u;
      theme::blade(dl, ImVec2(hx, hy0), ImVec2(hx + mw, hy1), tok::paper(), hmid);
      const float mcap = theme::cap_height(mt_t.font, mt_t.px);
      theme::draw_text(dl, mt_t, ImVec2(std::round(hx + 24.0f * u), std::round(hmid + mcap * 0.5f)),
                       tok::void_(), mtitle);
      hx += mw;
    }

    // 3. Back blade (right-aligned, 170u / 150u on 4:3)
    const float back_w = (g.is_narrow ? 150.0f : 170.0f) * u;
    const float back_x1 = x_right - (hy1 - hy0) * 0.5f * theme::kTanSlant;
    const float back_x0 = back_x1 - back_w;
    const bool hov_back = (snap.css_hover_header == MU_RUI_CSS_HDR_BACK);
    theme::blade(dl, ImVec2(back_x0, hy0), ImVec2(back_x1, hy1),
                 hov_back ? tok::danger(0.28f) : tok::ink800(0.92f), hmid);
    // Hold B to leave: the blade fills from the left as the game counts the hold (it leaves after 30
    // frames). A short tap (taking a coin back) shows nothing: the fill starts after 4 frames.
    const int back_hold = (int)snap.css_back_hold;
    const bool back_filling = back_hold >= 4;
    if (back_filling) {
      const float p = std::clamp((float)back_hold / 31.0f, 0.0f, 1.0f);
      theme::blade(dl, ImVec2(back_x0, hy0), ImVec2(back_x0 + p * (back_x1 - back_x0), hy1), tok::danger(0.9f), hmid);
    }
    theme::blade_outline(dl, ImVec2(back_x0, hy0), ImVec2(back_x1, hy1),
                         (hov_back || back_filling) ? tok::danger() : tok::ink500(),
                         g.stroke((hov_back || back_filling) ? 2.0f : 1.0f), hmid);
    {
      const float gw = theme::glyph_width(fonts, theme::Glyph::B, u);
      const float bw = ms::measure_type(seg_t, "BACK", seg_o);
      const float bx = back_x0 + (back_w - (gw + 12.0f * u + bw)) * 0.5f;
      theme::draw_glyph(dl, fonts, theme::Glyph::B, ImVec2(bx, hmid), u);
      theme::draw_text(dl, seg_t, ImVec2(std::round(bx + gw + 12.0f * u), std::round(hmid + seg_cap * 0.5f)),
                       (hov_back || back_filling) ? tok::paper() : tok::mist(), "BACK", seg_o);
    }

    // 2. Rules blade (middle flex area between Mode & Back)
    const float rx0 = hx + hgap;
    const float rx1 = back_x0 - hgap;
    if (rx1 > rx0 + 80.0f * u) {
      const bool hov_rules = (snap.css_hover_header == MU_RUI_CSS_HDR_RULES);
      theme::blade(dl, ImVec2(rx0, hy0), ImVec2(rx1, hy1), tok::ink800(0.92f), hmid);
      theme::blade_outline(dl, ImVec2(rx0, hy0), ImVec2(rx1, hy1),
                           hov_rules ? tok::signal() : tok::ink500(),
                           g.stroke(hov_rules ? 2.0f : 1.0f), hmid);

      const float rpad = (g.is_narrow ? 20.0f : 30.0f) * u;
      const float rgap = (g.is_narrow ? 16.0f : 24.0f) * u;
      float cx = rx0 + rpad;

      // No L/R prompt: L and R do not change the rules on this screen (owner, 2026-12-05). The values
      // run to the blade's right padding.
      const theme::Type adj_t = theme::role(fonts, theme::Role::Label, u, 14.0f);
      theme::TextOpts adj_o; adj_o.tracking = adj_t.tracking; adj_o.upper = true;
      const float adj_x0 = rx1 - rpad + 16.0f * u;

      // "RULES" eyebrow
      const float lcap = theme::cap_height(adj_t.font, adj_t.px);
      cx += theme::draw_text(dl, adj_t, ImVec2(std::round(cx), std::round(hmid + lcap * 0.5f)),
                             tok::haze(), "RULES", adj_o) + rgap;

      // Rule segments separated by 1u vertical ink-500 dividers
      char segs[4][28] = {};
      ImU32 scols[4] = {tok::paper(), tok::paper(), tok::paper(), tok::haze()};
      int n_segs = 0;
      if (snap.css_mode_kind == MU_RUI_CSS_MODE_1P_CLASSIC ||
          snap.css_mode_kind == MU_RUI_CSS_MODE_1P_ADVENTURE ||
          snap.css_mode_kind == MU_RUI_CSS_MODE_1P_ALLSTAR) {
        const unsigned st = snap.css_1p_stocks ? snap.css_1p_stocks : (snap.css_stocks ? snap.css_stocks : 3u);
        std::snprintf(segs[n_segs++], 28, "%u STOCK", st);
        std::snprintf(segs[n_segs++], 28, "%s", ms::difficulty_name(snap.css_1p_difficulty));
      } else if (snap.css_mode_kind == MU_RUI_CSS_MODE_TRAINING || snap.is_training || snap.css_match_type == 1) {
        std::snprintf(segs[n_segs++], 28, "FREE PRACTICE");
      } else {
        if (snap.css_mode == 0) {
          std::snprintf(segs[n_segs++], 28, "TIME");
        } else if (snap.css_mode == 2) {
          std::snprintf(segs[n_segs++], 28, "COIN");
        } else if (snap.css_mode == 3) {
          std::snprintf(segs[n_segs++], 28, "BONUS");
        } else {
          const unsigned st = snap.css_stocks ? snap.css_stocks : 4u;
          std::snprintf(segs[n_segs++], 28, "%u STOCK", st);
        }
        if (snap.css_time_minutes > 0) {
          std::snprintf(segs[n_segs++], 28, "%u:00", (unsigned)snap.css_time_minutes);
        } else {
          std::snprintf(segs[n_segs++], 28, "NO TIME");
        }
        std::snprintf(segs[n_segs++], 28, "%s", (snap.snapshot_version >= 7u && snap.css_items_enabled) ? "ITEMS ON" : "ITEMS OFF");
        if (snap.snapshot_version >= 7u && snap.css_build_tag[0]) {
          ms::upper_ascii(segs[n_segs++], 28, snap.css_build_tag);
        } else {
          std::snprintf(segs[n_segs++], 28, "UCF");
        }
      }

      const theme::Type vt = theme::role(fonts, theme::Role::Title, u, g.is_narrow ? 28.0f : 34.0f);
      const float vcap = theme::cap_height(vt.font, vt.px);
      const float max_x = adj_x0 - 16.0f * u;
      for (int i = 0; i < n_segs; ++i) {
        const float vw = ms::measure_type(vt, segs[i]);
        if (cx + vw > max_x) break;
        if (i > 0) {
          const float sx = cx - rgap * 0.5f;
          dl->AddRectFilled(ImVec2(sx, hmid - 15.0f * u), ImVec2(sx + g.stroke(1.0f), hmid + 15.0f * u),
                            tok::ink500());
        }
        cx += theme::draw_text(dl, vt, ImVec2(std::round(cx), std::round(hmid + vcap * 0.5f)),
                               scols[i], segs[i]) + rgap;
      }
    }
  }

  // ---- LAYER 2: Vanilla 9/9/7+Random Slanted Roster Tiles (y 140..544) ----
  const float roster_alpha = is_ready ? 0.70f : 1.0f;   // READY TO FIGHT: a light dim, fighters stay readable
  // Determine hovered & locked ports for every icon (supporting multi-port split borders per 6.5!)
  int hov_ports[26][4];
  int hov_cnt[26] = {};
  int lock_ports[26][4];
  int lock_cnt[26] = {};
  for (int p = 0; p < doors; ++p) {
    const auto& cp = snap.css_ports[p];
    if (cp.kind == 3) continue;
    const int icon = (snap.snapshot_version >= 7u && cp.hover_icon < 26 && !cp.locked)
                         ? (int)cp.hover_icon
                         : ((cp.sel_icon < 26) ? (int)cp.sel_icon : -1);
    if (icon >= 0 && icon < 26) {
      if (cp.locked || is_ready) {
        lock_ports[icon][lock_cnt[icon]++] = p;
      } else {
        hov_ports[icon][hov_cnt[icon]++] = p;
      }
    }
  }
  // A cursor resting on a fighter for kHoverPrefetchSec prefetches that fighter's other costumes
  // (door stills and busts, normal priority) so X/Y cycling after the lock-in is instant; a cursor
  // sweeping across the roster queues nothing.
  {
    constexpr float kHoverPrefetchSec = 0.25f;
    static int hover_ck[4] = {-1, -1, -1, -1};
    static float hover_since[4] = {};
    for (int p = 0; p < 4; ++p) {
      const auto& cp = snap.css_ports[p];
      const int ck = (p < doors && cp.kind != 3 && !cp.locked && snap.snapshot_version >= 7u && cp.hover_icon < 25)
                         ? theme::css_icon_to_ckind(cp.hover_icon)
                         : -1;
      if (ck != hover_ck[p] || t < hover_since[p]) {
        hover_ck[p] = ck;
        hover_since[p] = t;
      } else if (ck >= 0 && ck < 26 && t - hover_since[p] >= kHoverPrefetchSec) {
        bank.prefetch_fighter_costumes(ck);   // once per fighter (the bank remembers)
      }
    }
  }

  auto port_col_for = [&](int p, float a) -> ImU32 {
    const auto& cp = snap.css_ports[p];
    const bool is_cpu = (cp.kind == 1);
    const int team = snap.css_is_teams ? (int)cp.team : -1;
    return theme::port_bright(p, team, is_cpu, a);
  };

  auto draw_roster_tile = [&](int ic) {
    const int row = (ic < 9) ? 0 : ((ic < 18) ? 1 : 2);
    const mo::Entrance te = mo::enter(anim.css_enter_age, mo::kBase, mo::kSnap, mo::stagger(row));
    const float ta = (mo::full() ? te.alpha : 1.0f) * roster_alpha;
    if (ta <= 0.01f) return;

    const bool is_hov = (!is_ready && hov_cnt[ic] > 0);
    const bool is_taken = (lock_cnt[ic] > 0);
    const bool unlocked = (ic == 25) || (snap.css_unlocked_mask == 0u) || (((snap.css_unlocked_mask >> ic) & 1u) != 0u);
    const float slide_y = 14.0f * u * te.travel - (is_hov ? 6.0f * u : 0.0f);

    const ImVec2 a(tile_a[ic].x, tile_a[ic].y + slide_y);
    const ImVec2 b(tile_b[ic].x, tile_b[ic].y + slide_y);
    const float mid_y = (a.y + b.y) * 0.5f;
    const float bar_h = 30.0f * u;
    const float bar_y0 = b.y - bar_h;

    if (is_hov) {
      theme::blade(dl, ImVec2(a.x + 8.0f * u, a.y + 8.0f * u), ImVec2(b.x + 8.0f * u, b.y + 8.0f * u),
                   tok::void_(0.55f * ta), mid_y + 8.0f * u);
    }
    theme::blade(dl, a, b, tok::ink800(ta), mid_y);

    // Clip interior art + name bar strictly to the slanted blade!
    const theme::Plane tclip[4] = {
      theme::keep_below(a.y), theme::keep_above(b.y),
      theme::keep_right_of_slant(a.x, mid_y), theme::keep_left_of_slant(b.x, mid_y),
    };
    {
      theme::ClipScope sc(tclip, 4);
      const float sh_pad = (b.y - a.y) * 0.5f * theme::kTanSlant + 4.0f * u;
      if (!unlocked) {
        theme::hatch(dl, a, b, 2.0f * u, 14.0f * u, tok::ink500(0.45f * ta), mid_y);
      } else if (ic == 25) {
        // Random tile: hatch stripes + display 76u "?"
        theme::blade(dl, a, ImVec2(b.x, bar_y0), theme::hex(0x141840, ta), mid_y);
        theme::hatch(dl, a, ImVec2(b.x, bar_y0), 12.0f * u, 24.0f * u, theme::hex(0x1B2050, ta), mid_y);
        theme::Type qt = theme::role(fonts, theme::Role::DisplayXXL, u, 74.0f);
        const float qw = ms::measure_type(qt, "?");
        const float qcap = theme::cap_height(qt.font, qt.px);
        theme::draw_text(dl, qt, ImVec2(std::round((a.x + b.x - qw) * 0.5f), std::round((a.y + bar_y0 + qcap) * 0.5f)),
                         tok::haze(ta), "?");
      } else {
        // Unslanted HD 3D bust icon full-bleed inside the slanted tile art zone
        const int ckind = theme::css_icon_to_ckind(ic);
        ImTextureData* ctex = bank.css_icon(ckind);
        const ImVec2 art_a(a.x - sh_pad, a.y);
        const ImVec2 art_b(b.x + sh_pad, bar_y0);
        auto tile_art = [&](ImTextureData* t, float k) {
          const bool disc_64x56 = (t->Width * 56 == t->Height * 64 && t->Width <= 256);
          const ImU32 tint = IM_COL32(255, 255, 255, (int)std::lround(255.0f * ta * k));
          if (disc_64x56) {
            ms::draw_image_clipped_cover(dl, t, art_a, art_b, tint, 0.35f, 0.03f, 0.65f);
          } else {
            ms::draw_image_clipped_cover(dl, t, art_a, art_b, tint, 0.25f);
          }
        };
        auto tile_stand_in = [&](float k) {
          // Neutral stand-in bust when no disc is mounted (matches mockups/renders/css-ready.jpg)
          const float cx = (a.x + b.x) * 0.5f;
          const float r = (bar_y0 - a.y) * 0.25f;
          dl->AddCircleFilled(ImVec2(cx, a.y + (bar_y0 - a.y) * 0.42f), r, tok::paper(0.14f * ta * k), 20);
          dl->AddCircleFilled(ImVec2(cx, bar_y0 + r * 0.35f), r * 1.6f, tok::paper(0.11f * ta * k), 24);
        };
        if (ctex) {
          // Art that just became ready cross-fades in over the disc icon or stand-in shown before
          ImTextureData* from = nullptr;
          const float fade = assets::art_fade(ctex, &from);
          if (fade < 1.0f) {
            if (from) tile_art(from, 1.0f - fade);
            else tile_stand_in(1.0f - fade);
          }
          tile_art(ctex, fade);
        } else {
          tile_stand_in(1.0f);
        }
      }

      // Bottom 30u name bar (inverts to port colour on hover!)
      if (unlocked) {
        const ImU32 bar_bg = is_hov ? port_col_for(hov_ports[ic][0], ta) : tok::void_(0.82f * ta);
        theme::blade(dl, ImVec2(a.x, bar_y0), b, bar_bg, mid_y);
        const int ckind = (ic == 25) ? -1 : theme::css_icon_to_ckind(ic);
        const char* label = (ic == 25) ? "RANDOM" : theme::fighter_info(ckind).upper_name;
        // Short clean roster labels matching mockups/character-select.html
        if (ckind == 0) label = "C. FALCON";
        else if (ckind == 1) label = "DK";

        theme::Type nt = theme::role(fonts, theme::Role::Title, u, 19.0f);
        nt.tracking = 0.05f * nt.em;
        const float pad_l = (g.is_narrow ? 9.0f : 12.0f) * u;
        const float max_w = std::max(40.0f * u, (b.x - a.x) - 2.0f * pad_l);
        char fitted[28];
        theme::Type nf = nt;
        nf.px = theme::fit_text(nt, label, theme::TextOpts{nt.tracking}, max_w, fitted, sizeof fitted);
        const float ncap = theme::cap_height(nf.font, nf.px);
        const ImU32 ncol = is_hov ? tok::void_(ta) : (is_taken ? tok::paper(ta) : tok::mist(ta));
        const float bx_left = a.x - (bar_y0 + bar_h * 0.5f - mid_y) * theme::kTanSlant + pad_l;
        theme::draw_text(dl, nf, ImVec2(std::round(bx_left), std::round((bar_y0 + b.y + ncap) * 0.5f)),
                         ncol, fitted, theme::TextOpts{nt.tracking}, theme::Affine{}, nullptr, true, false);
      }
    }

    // Tile border: 4u port inner border on hover (split if multi-port!), 3u port on taken, 1u ink-500 idle
    if (is_hov) {
      const float bw = g.stroke(4.0f);
      if (hov_cnt[ic] >= 2) {
        const float mx = (a.x + b.x) * 0.5f;
        const theme::Plane pl = theme::keep_left_of_slant(mx, mid_y);
        const theme::Plane pr = theme::keep_right_of_slant(mx, mid_y);
        { theme::ClipScope sl(&pl, 1); theme::blade_outline(dl, a, b, port_col_for(hov_ports[ic][0], ta), bw, mid_y); }
        { theme::ClipScope sr(&pr, 1); theme::blade_outline(dl, a, b, port_col_for(hov_ports[ic][1], ta), bw, mid_y); }
      } else {
        theme::blade_outline(dl, a, b, port_col_for(hov_ports[ic][0], ta), bw, mid_y);
      }
    } else if (is_taken) {
      const float bw = g.stroke(3.0f);
      if (lock_cnt[ic] >= 2) {
        const float mx = (a.x + b.x) * 0.5f;
        const theme::Plane pl = theme::keep_left_of_slant(mx, mid_y);
        const theme::Plane pr = theme::keep_right_of_slant(mx, mid_y);
        { theme::ClipScope sl(&pl, 1); theme::blade_outline(dl, a, b, port_col_for(lock_ports[ic][0], ta), bw, mid_y); }
        { theme::ClipScope sr(&pr, 1); theme::blade_outline(dl, a, b, port_col_for(lock_ports[ic][1], ta), bw, mid_y); }
      } else {
        theme::blade_outline(dl, a, b, port_col_for(lock_ports[ic][0], ta), bw, mid_y);
      }
    } else {
      theme::blade_outline(dl, a, b, tok::ink500(ta), g.stroke(1.0f), mid_y);
    }
  };

  // Pass 0: idle & locked tiles; Pass 1: hovered tiles lifted on top
  for (int ic = 0; ic < 26; ++ic) {
    if (is_ready || hov_cnt[ic] == 0) draw_roster_tile(ic);
  }
  if (!is_ready) {
    for (int ic = 0; ic < 26; ++ic) {
      if (hov_cnt[ic] > 0) draw_roster_tile(ic);
    }
  }

  // ---- LAYER 3: Seam Status Line OR Signal Yellow READY TO FIGHT Band (y 544..600) ----
  int first_waiting = -1, open_cnt = 0;
  for (int p = 0; p < doors; ++p) {
    if (snap.css_ports[p].kind == 3) { ++open_cnt; continue; }
    if (!snap.css_ports[p].locked && first_waiting < 0) first_waiting = p;
  }

  if (is_ready) {
    // 6.5: 50u signal blade (y 544..594) + (0, 6)u signal-deep shadow filling the 56u seam cleanly!
    const mo::Entrance rtf_e = mo::enter_value(anim.css_ready_age, mo::kBase, mo::kSnap);
    const float reveal = mo::full() ? rtf_e.t : 1.0f;
    const float ry0 = g.uy(544.0f), ry1 = g.uy(594.0f), rmid = (ry0 + ry1) * 0.5f;
    const float rx0 = pic_min.x - 60.0f * u, rx1 = pic_max.x + 60.0f * u;
    const float lean = (ry1 - ry0) * 0.5f * theme::kTanSlant + 4.0f * u;
    const float wipe_x = (pic_min.x - lean) + ((pic_max.x + lean) - (pic_min.x - lean)) * reveal;
    const theme::Plane wpl = theme::keep_left_of_slant(wipe_x, rmid);
    theme::ClipScope sc(&wpl, reveal < 0.999f ? 1 : 0);

    theme::blade_shadowed(dl, ImVec2(rx0, ry0), ImVec2(rx1, ry1),
                          tok::signal(), ImVec2(0.0f, 6.0f * u), tok::signal_deep(), rmid);

    // Left ribbon of 26u stripes in each locked port's colour
    float sx = x_left;
    for (int p = 0; p < doors; ++p) {
      if (snap.css_ports[p].kind == 3) continue;
      theme::blade(dl, ImVec2(sx, ry0), ImVec2(sx + 20.0f * u, ry1), port_col_for(p, 1.0f), rmid);
      theme::blade(dl, ImVec2(sx + 20.0f * u, ry0), ImVec2(sx + 26.0f * u, ry1), tok::signal_ink(), rmid);
      sx += 26.0f * u;
    }
    sx += 22.0f * u;

    // "READY TO FIGHT" in BC 900 54u signal-ink
    theme::Type wt = theme::role(fonts, theme::Role::DisplayXXL, u, 54.0f);
    wt.tracking = 0.04f * wt.em;
    const float wcap = theme::cap_height(wt.font, wt.px);
    theme::draw_text(dl, wt, ImVec2(std::round(sx), std::round(rmid + wcap * 0.5f)),
                     tok::signal_ink(), "READY TO FIGHT", theme::TextOpts{wt.tracking});

    // Right: "PRESS [START]" in signal-ink
    const float st_w = theme::glyph_width(fonts, theme::Glyph::Start, u);
    theme::Type pt = theme::role(fonts, theme::Role::LabelL, u, 20.0f);
    pt.font = theme::pick_font(fonts.b700);
    pt.tracking = 0.16f * pt.em;
    const float pw = ms::measure_type(pt, "PRESS", theme::TextOpts{pt.tracking});
    const float px = x_right - st_w - 14.0f * u - pw;
    const float pcap = theme::cap_height(pt.font, pt.px);
    theme::draw_text(dl, pt, ImVec2(std::round(px), std::round(rmid + pcap * 0.5f)),
                     tok::signal_ink(), "PRESS", theme::TextOpts{pt.tracking});
    theme::draw_glyph(dl, fonts, theme::Glyph::Start, ImVec2(x_right - st_w, rmid), u, 1.0f,
                      nullptr, tok::signal_ink());
  } else {
    // Seam status line at y 562..582 (6.5): one status on a hairline, right-aligned. No counter.
    // A player still choosing; else, when the match cannot start for want of players, how to add one;
    // else nothing and the hairline runs the full width.
    const float smid = g.uy(572.0f);
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true; mo_o.tabular = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    char rmsg[48] = {};
    if (first_waiting >= 0) std::snprintf(rmsg, sizeof rmsg, "WAITING FOR P%d", first_waiting + 1);
    else if (open_cnt > 0 && !snap.css_is_online) std::snprintf(rmsg, sizeof rmsg, "SELECT N/A TO ADD A PLAYER OR A CPU");
    const float rx = rmsg[0] ? x_right - ms::measure_type(mt, rmsg, mo_o) : x_right + 18.0f * u;
    if (rx - 18.0f * u > x_left + 20.0f * u) {
      dl->AddRectFilled(ImVec2(x_left, std::round(smid)), ImVec2(rx - 18.0f * u, std::round(smid + g.stroke(1.0f))),
                        tok::paper(0.14f));
    }
    if (rmsg[0]) theme::draw_text(dl, mt, ImVec2(std::round(rx), std::round(smid + mcap * 0.5f)), tok::haze(), rmsg, mo_o);
  }

  // ---- LAYER 4: Production Port Doors + Online CSS Console / 1-P Panel (y 600..1004) ----
  live_door_debug() = LiveDoorDebug{};
  const float dy0 = g.uy(600.0f);
  const float dy1 = g.uy(1004.0f);
  const float dgap = (g.is_narrow ? 16.0f : 20.0f) * u;
  const float door_w = (cw - 3.0f * dgap) * 0.25f;

  const int show_doors = (snap.css_is_online || doors < 4) ? doors : 4;
  float doors_right_x = x_left;
  for (int i = 0; i < show_doors; ++i) {
    const mo::Entrance de = mo::enter(anim.css_enter_age, mo::kSlow, mo::kSnap, mo::stagger(i));
    const float da = mo::full() ? de.alpha : 1.0f;
    const float slide_y = 36.0f * u * de.travel;
    const float dx0 = x_left + (float)i * (door_w + dgap);
    const float dx1 = dx0 + door_w;
    doors_right_x = dx1;
    const float flash = (anim.css_lock_flash_age[i] < mo::kMicro)
                            ? (1.0f - anim.css_lock_flash_age[i] / mo::kMicro)
                            : 0.0f;
    ms::draw_port_door(dl, fonts, bank, g, snap, i, snap.css_ports[i],
                       ImVec2(dx0, dy0 + slide_y), ImVec2(dx1, dy1 + slide_y),
                       flash, da);
  }

  // Player-type list (sourceport/game/include/mu_vs_cpu_picker.inc): A on a door's HMN/CPU toggle
  // opens it over that door; the owner's stick moves the highlight, A picks, B closes. Without it the
  // list was open but unseen: the hand seemed stuck, and the next A picked a row nobody saw.
  if (!snap.css_is_online && snap.css_type_menu_door >= 0 && snap.css_type_menu_door < show_doors &&
      snap.css_type_menu_count > 0) {
    const int door = snap.css_type_menu_door;
    const int cnt = std::min<int>(snap.css_type_menu_count, 8);
    const int owner = std::clamp<int>(snap.css_type_menu_owner, 0, 3);
    const float row_h = 32.0f * u;
    const float hdr_h = 30.0f * u;
    const float lx0 = x_left + (float)door * (door_w + dgap);
    const float lw = std::max(door_w * 0.72f, std::min(door_w, 260.0f * u));
    const ImVec2 pa(lx0, dy0 + 46.0f * u);
    const ImVec2 pb(lx0 + lw, pa.y + hdr_h + (float)cnt * row_h + 8.0f * u);
    theme::plate(dl, ImVec2(pa.x + 8.0f * u, pa.y + 8.0f * u), ImVec2(pb.x + 8.0f * u, pb.y + 8.0f * u),
                 tok::void_(tok::kHardShadow));
    theme::plate(dl, pa, pb, tok::ink900(0.97f));
    dl->AddRect(pa, pb, tok::ink500(), 0.0f, 0, g.stroke(1.0f));
    const ImU32 own = theme::port_bright(owner, -1, false, 1.0f);
    dl->AddRectFilled(pa, ImVec2(pb.x, pa.y + g.stroke(3.0f)), own);
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o;
    mo_o.tracking = mt.tracking;
    char hdr[32];
    std::snprintf(hdr, sizeof hdr, "P%d PLAYER TYPE", door + 1);
    theme::draw_text(dl, mt, ImVec2(std::round(pa.x + 14.0f * u), std::round(pa.y + 21.0f * u)), tok::haze(),
                     hdr, mo_o);
    dl->AddRectFilled(ImVec2(pa.x, pa.y + hdr_h), ImVec2(pb.x, pa.y + hdr_h + g.stroke(1.0f)), tok::paper(0.14f));
    const theme::Type rt = theme::role(fonts, theme::Role::Title, u, 24.0f);
    const float rcap = theme::cap_height(rt.font, rt.px);
    const int sel = std::clamp<int>(snap.css_type_menu_choice, 0, cnt - 1);
    for (int r = 0; r < cnt; ++r) {
      const float ry0 = pa.y + hdr_h + 4.0f * u + (float)r * row_h;
      const float ry1 = ry0 + row_h;
      const bool on = (r == sel);
      if (on) theme::plate(dl, ImVec2(pa.x + 4.0f * u, ry0), ImVec2(pb.x - 4.0f * u, ry1), own);
      const char* row = snap.css_type_menu_rows[r][0] ? snap.css_type_menu_rows[r] : "---";
      theme::TextOpts ro;
      ro.upper = true;
      theme::draw_text(dl, rt, ImVec2(std::round(pa.x + 14.0f * u), std::round((ry0 + ry1) * 0.5f + rcap * 0.5f)),
                       on ? tok::void_() : tok::paper(), row, ro, theme::Affine{}, nullptr, true, false);
    }
  }

  // Online CSS Right Console (DIRECTION 6.6) when css_is_online & doors <= 2
  if (snap.css_is_online && show_doors <= 2) {
    const float ox0 = doors_right_x + dgap;
    const float ox1 = x_right;
    if (ox1 > ox0 + 260.0f * u) {
      const float ow = ox1 - ox0;
      // Top strip: Mode title (Display 48u) + Rating Roll (700ms) + Warm-Up prompt
      char mode_str[48];
      ms::format_css_mode_title(snap, mode_str, sizeof mode_str);
      const theme::Type mt_head = theme::role(fonts, theme::Role::Heading, u, g.is_narrow ? 36.0f : 48.0f);
      const float mbase = std::round(dy0 + 8.0f * u + theme::cap_height(mt_head.font, mt_head.px));
      theme::draw_text(dl, mt_head, ImVec2(std::round(ox0), mbase), tok::paper(), mode_str);

      // Rating roll (700ms tabular cells when rating updates on returning from a set)
      if (snap.css_online_rank[0] != '\0') {
        const theme::Type rt = theme::role(fonts, theme::Role::Title, u, 28.0f);
        theme::TextOpts rto; rto.tabular = true;
        // Parse numeric rating if present for smooth roll
        float parsed_r = -1.0f;
        for (const char* p = snap.css_online_rank; *p; ++p) {
          if (*p >= '0' && *p <= '9') {
            parsed_r = (float)std::atof(p);
            break;
          }
        }
        if (parsed_r > 0.0f) {
          if (!anim.css_rating_init) {
            anim.css_rating_from = anim.css_rating_to = parsed_r;
            anim.css_rating_init = true;
          } else if (std::fabs(parsed_r - anim.css_rating_to) > 0.05f) {
            anim.css_rating_from = anim.css_rating_to;
            anim.css_rating_to = parsed_r;
            anim.css_rating_roll_age = 0.0f;
          }
          if (anim.css_rating_roll_age < mo::kSignature) anim.css_rating_roll_age += safe_dt;
          const float rp = mo::full() ? mo::swift(mo::clamp01(anim.css_rating_roll_age / mo::kSignature)) : 1.0f;
          const float cur_r = anim.css_rating_from + (anim.css_rating_to - anim.css_rating_from) * rp;
          char rbuf[48];
          if (anim.css_rating_roll_age < mo::kSignature) {
            std::snprintf(rbuf, sizeof rbuf, "%.1f RP", cur_r);
          } else {
            ms::upper_ascii(rbuf, sizeof rbuf, snap.css_online_rank);
          }
          const float rw = ms::measure_type(rt, rbuf, rto);
          theme::draw_text(dl, rt, ImVec2(std::round(ox1 - rw), mbase - 4.0f * u), tok::signal(), rbuf, rto);
        } else {
          const float rw = ms::measure_type(rt, snap.css_online_rank, rto);
          theme::draw_text(dl, rt, ImVec2(std::round(ox1 - rw), mbase - 4.0f * u), tok::signal(), snap.css_online_rank, rto);
        }
      }

      // Warm-Up blade when css_online_can_warmup is available (6.6)
      float console_bottom = dy1;
      if (snap.css_online_can_warmup != 0) {
        const float wh = 44.0f * u;
        const float wy0 = dy1 - wh;
        const float wmid = (wy0 + dy1) * 0.5f;
        theme::plate(dl, ImVec2(ox0, wy0), ImVec2(ox1, dy1), tok::ink900(0.92f));
        dl->AddRect(ImVec2(ox0, wy0), ImVec2(ox1, dy1), tok::ink500(), 0.0f, 0, g.stroke(1.0f));
        float wx = ox0 + 18.0f * u;
        wx += theme::draw_glyph(dl, fonts, theme::Glyph::L, ImVec2(wx, wmid), u) + 6.0f * u;
        wx += theme::draw_glyph(dl, fonts, theme::Glyph::R, ImVec2(wx, wmid), u) + 12.0f * u;
        const theme::Type lt = theme::role(fonts, theme::Role::LabelL, u, 16.0f);
        theme::TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
        theme::draw_text(dl, lt, ImVec2(std::round(wx), std::round(wmid + theme::cap_height(lt.font, lt.px) * 0.5f)),
                         tok::signal(), "HOLD L + R: WARM UP", lo);
        console_bottom = wy0 - 12.0f * u;
      }

      // Matchmaking Console anchored at console_bottom (shared 6.4/6.6 console!)
      ms::draw_matchmaking_console_box(dl, fonts, g, anim, snap, ox0, ox1, console_bottom, t, safe_dt, 1.0f, net);

      // Chat quick-chat toasts stacking upward above the matchmaking console (DIRECTION 6.6)
      if (anim.css_chat_count > 0) {
        const float mm_h = (snap.css_online_opp_tag[0] ? 216.0f : 150.0f) * u;
        float chat_y1 = console_bottom - mm_h - 12.0f * u;
        const float ch_h = 36.0f * u;
        for (int i = 0; i < anim.css_chat_count && chat_y1 - ch_h > mbase + 10.0f * u; ++i) {
          const auto& ce = anim.css_chat_log[i];
          if (ce.age > 8.0f) continue;
          const float ca = (ce.age > 7.5f) ? mo::clamp01((8.0f - ce.age) / 0.5f) : 1.0f;
          const float cy0 = chat_y1 - ch_h;
          const float cmid = (cy0 + chat_y1) * 0.5f;
          theme::plate(dl, ImVec2(ox0 + 6.0f * u, cy0 + 6.0f * u), ImVec2(ox1 + 6.0f * u, chat_y1 + 6.0f * u),
                       tok::void_(tok::kHardShadow * ca));
          theme::plate(dl, ImVec2(ox0, cy0), ImVec2(ox1, chat_y1), tok::ink800(0.95f * ca));
          theme::plate(dl, ImVec2(ox0, cy0), ImVec2(ox0 + 6.0f * u, chat_y1), theme::port_bright(ce.port, -1, false, ca));
          float tx = ox0 + 16.0f * u;
          tx += theme::draw_chip(dl, fonts, ce.port == 0 ? "P1" : "P2", ImVec2(tx, cmid + 11.0f * u), u,
                                 theme::port_bright(ce.port, -1, false, ca), tok::void_(ca), 22.0f, 15.0f) + 12.0f * u;
          const theme::Type bt = theme::role(fonts, theme::Role::BodyS, u);
          theme::draw_text(dl, bt, ImVec2(std::round(tx), std::round(cmid + theme::cap_height(bt.font, bt.px) * 0.5f)),
                           tok::paper(ca), ce.text);
          chat_y1 = cy0 - 8.0f * u;
        }
      }
      (void)ow;
    }
  } else if (!snap.css_is_online && show_doors <= 2) {
    // Offline 1-P / Training right-side Rules & Difficulty plate (DIRECTION 6.5)
    const float px0 = doors_right_x + dgap;
    const float px1 = x_right;
    if (px1 > px0 + 220.0f * u) {
      theme::plate(dl, ImVec2(px0 + 8.0f * u, dy0 + 8.0f * u), ImVec2(px1 + 8.0f * u, dy1 + 8.0f * u),
                   tok::void_(tok::kHardShadow));
      theme::plate(dl, ImVec2(px0, dy0), ImVec2(px1, dy1), tok::ink800(0.92f));
      dl->AddRect(ImVec2(px0, dy0), ImVec2(px1, dy1), tok::ink500(), 0.0f, 0, g.stroke(1.0f));
      const float ix = px0 + 28.0f * u;
      char mtitle[48];
      ms::format_css_mode_title(snap, mtitle, sizeof mtitle);
      const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
      const theme::Type ht = theme::role(fonts, theme::Role::Heading, u, 44.0f);
      theme::draw_text(dl, mt, ImVec2(std::round(ix), std::round(dy0 + 38.0f * u)), tok::haze(), "MODE CONFIGURATION");
      theme::draw_text(dl, ht, ImVec2(std::round(ix), std::round(dy0 + 90.0f * u)), tok::paper(), mtitle);
      dl->AddRectFilled(ImVec2(ix, dy0 + 114.0f * u), ImVec2(px1 - 28.0f * u, dy0 + 116.0f * u), tok::paper(0.14f));
      if (snap.css_mode_kind == MU_RUI_CSS_MODE_1P_CLASSIC ||
          snap.css_mode_kind == MU_RUI_CSS_MODE_1P_ADVENTURE ||
          snap.css_mode_kind == MU_RUI_CSS_MODE_1P_ALLSTAR) {
        const theme::Type vt = theme::role(fonts, theme::Role::Title, u, 34.0f);
        theme::draw_text(dl, mt, ImVec2(std::round(ix), std::round(dy0 + 150.0f * u)), tok::haze(), "DIFFICULTY");
        theme::draw_text(dl, vt, ImVec2(std::round(ix), std::round(dy0 + 190.0f * u)), tok::signal(),
                         ms::difficulty_name(snap.css_1p_difficulty));
        char sb[24];
        std::snprintf(sb, sizeof sb, "%u STOCKS", (unsigned)(snap.css_1p_stocks ? snap.css_1p_stocks : 3u));
        theme::draw_text(dl, mt, ImVec2(std::round(ix), std::round(dy0 + 244.0f * u)), tok::haze(), "LIVES");
        theme::draw_text(dl, vt, ImVec2(std::round(ix), std::round(dy0 + 284.0f * u)), tok::paper(), sb);
      } else {
        ms::draw_wrapped_text(dl, theme::role(fonts, theme::Role::Body, u),
                              ImVec2(ix, dy0 + 142.0f * u), (px1 - px0) - 56.0f * u, 28.0f * u, 4,
                              tok::mist(), "Select your fighter and press START to begin.");
      }
    }
  }

  // The hand and its coin below the roster go through the door map (ms::css_door_warp_px).
  ms::CssDoorWarp door_warp;
  if (use_published_rects && !snap.css_is_online && show_doors == 4) {
    door_warp.valid = true;
    door_warp.n = show_doors;
    door_warp.dy0 = dy0;
    door_warp.dy1 = dy1;
    for (int i = 0; i < show_doors; ++i) {
      door_warp.dx0[i] = x_left + (float)i * (door_w + dgap);
      door_warp.dx1[i] = door_warp.dx0[i] + door_w;
      door_warp.z[i] = snap.css_door_zones[i];
      const auto& d = door_warp.z[i].door;
      if (!(d[1] > d[0] + 1.0f && d[2] > d[3] + 1.0f)) door_warp.valid = false;
      if (i > 0 && !(d[0] > door_warp.z[i - 1].door[1])) door_warp.valid = false;
    }
  }
  // (hx, hy) is a hand; the result is where its arrow tip (and a held coin) is drawn.
  auto css_tip_px = [&](float hx, float hy) -> ImVec2 {
    return ms::css_door_warp_px(door_warp, hx, hy,
                                css_world_to_px(hx + MU_RUI_CSS_HAND_TO_TIP_X, hy + MU_RUI_CSS_HAND_TO_TIP_Y));
  };

  // ---- LAYER 5: Coins (52u discs) & Original Vector Arrow Cursors (DIRECTION 6.5) ----
  for (int i = 0; i < doors; ++i) {
    const auto& cp = snap.css_ports[i];
    // An N/A door has no coin, but a plugged-in pad's hand still shows (the vanilla select draws it),
    // so a second player can see their hand before they join.
    const bool open_door = (cp.kind == 3);
    if (open_door && !cp.connected) continue;
    const bool is_cpu = (cp.kind == 1);
    const ImU32 pcol = port_col_for(i, 1.0f);
    char tok_lbl[8];
    if (is_cpu) std::snprintf(tok_lbl, sizeof tok_lbl, "CPU");
    else std::snprintf(tok_lbl, sizeof tok_lbl, "P%d", i + 1);

    // A CPU coin with no fighter yet rests at the game's no-icon placeholder (3.4, -3.0), under the
    // roster; the vanilla select does not show it there, so neither do we.
    const bool parked = !cp.holding_puck && cp.char_kind >= 26 &&
                        cp.puck_y < ms::kCssRosterBottomWy;
    if (!open_door && !parked) {
      // Coin (52u diameter, 4u void ring, 3u inner paper 55% ring, (6,6) void 45% shadow)
      const ImVec2 ppos = css_tip_px(cp.puck_x - MU_RUI_CSS_HAND_TO_TIP_X, cp.puck_y - MU_RUI_CSS_HAND_TO_TIP_Y);
      const float cr = 26.0f * u;
      dl->AddCircleFilled(ImVec2(ppos.x + 6.0f * u, ppos.y + 6.0f * u), cr + 4.0f * u, tok::void_(0.45f), 32);
      dl->AddCircleFilled(ppos, cr + 4.0f * u, tok::void_(), 32);
      dl->AddCircleFilled(ppos, cr, pcol, 32);
      dl->AddCircle(ppos, cr - 1.5f * u, tok::paper(0.55f), 32, std::max(1.5f, 3.0f * u));
      theme::Type ct = theme::role(fonts, theme::Role::Title, u, is_cpu ? 20.0f : 24.0f);
      ct.font = theme::pick_font(fonts.bc800);
      const float cw_t = ms::measure_type(ct, tok_lbl);
      const float ccap = theme::cap_height(ct.font, ct.px);
      theme::draw_text(dl, ct, ImVec2(std::round(ppos.x - cw_t * 0.5f), std::round(ppos.y + ccap * 0.5f)),
                       tok::void_(), tok_lbl, theme::TextOpts{}, theme::Affine{}, nullptr, true, false);
    }

    // Original Vector Arrow Cursor (replaces glove; tip at hotspot, port chip parked at +(40, 32)u).
    // The hand that owns an open player-type list cannot move; its arrow would cover the list's header.
    const bool owns_type_list = snap.css_type_menu_door >= 0 && (int)snap.css_type_menu_owner == i;
    if (!is_cpu && !owns_type_list) {
      const ImVec2 tip = css_tip_px(cp.hand_x, cp.hand_y);
      // Outer void silhouette (56x68u shifted -5,-6) + inner paper arrow (44x54u)
      auto draw_arrow = [&](ImVec2 o, float aw, float ah, ImU32 col) {
        const ImVec2 tri1[3] = {o, ImVec2(o.x + aw, o.y + ah * 0.62f), ImVec2(o.x + aw * 0.36f, o.y + ah * 0.72f)};
        const ImVec2 tri2[3] = {o, ImVec2(o.x + aw * 0.36f, o.y + ah * 0.72f), ImVec2(o.x, o.y + ah)};
        const ImVec2 tail[4] = {
          ImVec2(o.x + aw * 0.36f, o.y + ah * 0.68f),
          ImVec2(o.x + aw * 0.54f, o.y + ah * 0.65f),
          ImVec2(o.x + aw * 0.76f, o.y + ah),
          ImVec2(o.x + aw * 0.58f, o.y + ah),
        };
        dl->AddTriangleFilled(tri1[0], tri1[1], tri1[2], col);
        dl->AddTriangleFilled(tri2[0], tri2[1], tri2[2], col);
        dl->AddConvexPolyFilled(tail, 4, col);
      };
      // Hand style: G Polygon (7) by default (owner, 2026-12-05). Preview switch MELEE_RUI_CSS_HAND:
      // 0 arrow, 1 glove, 2 line, 3 facet, 4 port, 5 contour, 6 pinch, 7 polygon, 8 band, 9 slim contour.
      static const int hand_style = [] {
        const char* v = host::test_env::getenv("MELEE_RUI_CSS_HAND");
        return (v && *v >= '0' && *v <= '9') ? (*v - '0') : 7;
      }();
      ImVec2 chip_lb(tip.x + 40.0f * u, tip.y + 58.0f * u);
      if (hand_style == 0) {
        draw_arrow(ImVec2(tip.x - 5.0f * u, tip.y - 6.0f * u), 54.0f * u, 66.0f * u, tok::void_());
        draw_arrow(tip, 44.0f * u, 54.0f * u, tok::paper());
      } else {
        const int team = snap.css_is_teams ? (int)cp.team : -1;
        const ImU32 pdeep = theme::port_deep(i, team, false);
        if (hand_style >= 5) {
          chip_lb = ms::draw_css_hand_r3(dl, hand_style, tip, u, cp.holding_puck != 0, pcol, pdeep);
        } else {
          ms::draw_css_hand(dl, hand_style, tip, u, cp.holding_puck != 0, pcol, pdeep);
          chip_lb = ms::css_hand_chip_lb(tip, u, cp.holding_puck != 0);
        }
      }

      // Port chip beside the tail so it NEVER covers tile name bars (DIRECTION 6.5)
      theme::Type pt_c = theme::role(fonts, theme::Role::Title, u, 20.0f);
      pt_c.font = theme::pick_font(fonts.bc800);
      const float ptw = ms::measure_type(pt_c, tok_lbl) + 18.0f * u;
      theme::blade_outlined(dl, ImVec2(chip_lb.x, chip_lb.y - 26.0f * u), ImVec2(chip_lb.x + ptw, chip_lb.y),
                            pcol, 3.0f * u, chip_lb.y);
      const float pcap = theme::cap_height(pt_c.font, pt_c.px);
      theme::draw_text(dl, pt_c, ImVec2(std::round(chip_lb.x + 9.0f * u), std::round(chip_lb.y - (26.0f * u - pcap) * 0.5f)),
                       tok::void_(), tok_lbl, theme::TextOpts{}, theme::Affine::shear_about(chip_lb.y), nullptr, true, false);
    }
  }

  // ---- LAYER 6: Footer Bar (y 1028, aligned to select_margin) ----
  {
    const float cy = std::round(g.uy(1042.0f));
    const theme::Type lt = theme::role(fonts, theme::Role::Label, u, 16.0f);
    theme::TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
    const float lcap = theme::cap_height(lt.font, lt.px);
    float fx = x_left;
    auto hint = [&](theme::Glyph g1, bool has_g2, theme::Glyph g2, const char* lbl) {
      fx += theme::draw_glyph(dl, fonts, g1, ImVec2(fx, cy), u);
      if (has_g2) {
        fx += 6.0f * u;
        fx += theme::draw_glyph(dl, fonts, g2, ImVec2(fx, cy), u);
      }
      fx += 10.0f * u;
      fx += theme::draw_text(dl, lt, ImVec2(std::round(fx), std::round(cy + lcap * 0.5f)),
                             tok::mist(), lbl, lo) + 26.0f * u;
    };
    hint(theme::Glyph::A, false, theme::Glyph::A, "PICK UP / PLACE");
    hint(theme::Glyph::B, false, theme::Glyph::A, "TAKE BACK");
    hint(theme::Glyph::X, true, theme::Glyph::Y, "COSTUME");
    // Nothing on the right: the seam and the READY TO FIGHT band carry the status (6.5).
  }

  // Test matte hook (MELEE_TEST_RUI_LIVE3D_MATTE=1)
  static const bool matte = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_LIVE3D_MATTE"); return v && *v == '1'; }();
  const auto& live_dbg = live_door_debug();
  if (matte && live_dbg.shown && live_dbg.texture) {
    const float fb = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
    const ImVec2 la(live_dbg.x0 / fb, live_dbg.y0 / fb), lb(live_dbg.x1 / fb, live_dbg.y1 / fb);
    dl->PushClipRect(la, lb, false);
    dl->AddRectFilled(la, lb, IM_COL32_WHITE);
    dl->AddImage(ImTextureRef((ImTextureID)live_dbg.texture), la, lb, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0, 0, 0, 255));
    dl->PopClipRect();
  }
}

// ============================================================================================
// 4. MAIN STAGE STAGE SELECT & SEAMLESS LOADING BAND (DIRECTION 6.7 & 6.1)
// Full-brightness 1280x720 HD 3D stage picture on clear upper-right + two-axis void grade +
// left 168u hero block + 2x2 facts + 700ms draw-on blueprint schematic (auto-parsed 29 stages
// with hand-verified legal fallbacks) + 7 slanted legal blades + muted 23-stage grid +
// seamless y 440 200u LOADING STAGE band!
// ============================================================================================
inline void draw_sss(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                     MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                     ImVec2 pic_min, ImVec2 pic_max, float u_legacy, float t, float dt) {
  (void)u_legacy;
  // 6.7: MEX builds fall back to vanilla whole screen.
  if (snap.sss_is_mex != 0) {
    anim.sss_active = false;
    return;
  }

  namespace mo = gx::redesigned::motion;
  namespace tok = theme::tok;
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float safe_dt = mo::clamp_dt(dt);

  const bool hover_valid = ((snap.sss_hover_valid != 0) ||
                            (snap.snapshot_version < 2u && snap.sss_hovered_index < 30)) &&
                           (snap.sss_hovered_index < 30);
  const int hovered = hover_valid ? (int)snap.sss_hovered_index : -1;
  const bool is_loading = (snap.sss_confirmed != 0 || snap.sss_loading != 0);

  if (!anim.sss_active) {
    anim.sss_active = true;
    anim.sss_enter_age = 0.0f;
    anim.sss_last_hovered = hovered;
    anim.sss_schem_age = 0.0f;
    anim.sss_random_cycle_age = 0.0f;
    anim.sss_last_struck_mask = snap.sss_struck_mask;
    for (int i = 0; i < 30; ++i) {
      anim.sss_strike_age[i] = (((snap.sss_struck_mask >> i) & 1u) != 0u) ? 10.0f : 0.0f;
    }
    anim.sss_was_loading = is_loading;
    anim.sss_confirm_age = is_loading ? 0.0f : 10.0f;
    anim.sss_confirmed_icon = (hovered >= 0) ? hovered : ((snap.sss_hovered_index < 30) ? (int)snap.sss_hovered_index : -1);
  }
  anim.sss_enter_age += safe_dt;

  if (hovered != anim.sss_last_hovered) {
    anim.sss_last_hovered = hovered;
    anim.sss_schem_age = 0.0f;
  } else {
    anim.sss_schem_age += safe_dt;
  }
  if (hovered == 29) anim.sss_random_cycle_age += safe_dt;

  // Strike draw-on timers
  for (int i = 0; i < 30; ++i) {
    const bool struck = (((snap.sss_struck_mask >> i) & 1u) != 0u);
    const bool was = (((anim.sss_last_struck_mask >> i) & 1u) != 0u);
    if (struck && !was) anim.sss_strike_age[i] = 0.0f;
    if (struck) anim.sss_strike_age[i] = std::min(10.0f, anim.sss_strike_age[i] + safe_dt);
    else anim.sss_strike_age[i] = 0.0f;
  }
  anim.sss_last_struck_mask = snap.sss_struck_mask;

  if (is_loading && !anim.sss_was_loading) {
    anim.sss_confirm_age = 0.0f;
    if (hovered >= 0 && hovered < 29) anim.sss_confirmed_icon = hovered;
    else if (snap.sss_hovered_index < 29) anim.sss_confirmed_icon = (int)snap.sss_hovered_index;
    else {
      const int by_kind = ms::stage_icon_from_stkind(snap.sss_hovered_stkind);
      if (by_kind >= 0) anim.sss_confirmed_icon = by_kind;
    }
  }
  anim.sss_was_loading = is_loading;
  if (is_loading) anim.sss_confirm_age += safe_dt;

  // Once confirmed for > 80ms (or immediately in Reduced/Off), hand cleanly to the 6.1 Loading Band!
  if (is_loading && (anim.sss_confirm_age >= mo::kMicro || !mo::full())) {
    const int load_icon = (anim.sss_confirmed_icon >= 0) ? anim.sss_confirmed_icon
                          : (snap.sss_hovered_index < 29 ? (int)snap.sss_hovered_index : ms::stage_icon_from_stkind(snap.sss_hovered_stkind));
    const float band_age = mo::full() ? std::max(0.0f, anim.sss_confirm_age - mo::kMicro) : 10.0f;
    ms::draw_loading_band_screen(dl, fonts, bank, snap, load_icon, band_age, t, pic_min, pic_max);
    return;
  }

  const float ui_alpha = is_loading ? mo::clamp01(1.0f - anim.sss_confirm_age / mo::kMicro) : 1.0f;
  const int display_icon = (hovered >= 0 && hovered < 29) ? hovered
                           : (snap.sss_hovered_index < 29 ? (int)snap.sss_hovered_index : -1);

  // ---- LAYER 0: Full-Brightness HD 3D Stage Picture (clear upper-right!) + Two-Axis Void Grade ----
  dl->AddRectFilled(pic_min, pic_max, tok::ink900());
  if (display_icon >= 0 && display_icon < 29) {
    ImTextureData* stex = bank.stage_preview(display_icon);
    const float breathe = (mo::full() && !is_loading) ? (1.0f + 0.02f * (1.0f - std::cos(t * 2.0f * ms::kPi / 9.0f))) : 1.0f;
    const float cx = g.safe_x0 + g.safe_w * 0.69f;
    const float cy = pic_min.y + g.H * 0.30f;
    const ImVec2 a(cx - (cx - pic_min.x) * breathe, cy - (cy - pic_min.y) * breathe);
    const ImVec2 b(cx + (pic_max.x - cx) * breathe, cy + (pic_max.y - cy) * breathe);
    if (stex) {
      assets::draw_image_cover(dl, stex, a, b, IM_COL32_WHITE, 0.44f);
    } else {
      assets::draw_stage_card_art(dl, a, b, display_icon, nullptr, 0.90f, true);
    }
  } else {
    ms::draw_radial_backdrop(dl, pic_min, pic_max,
                             ImVec2(g.safe_x0 + g.safe_w * 0.69f, pic_min.y + g.H * 0.30f),
                             g.W * 0.60f, g.H * 0.65f,
                             theme::hex(0x1C2268), theme::hex(0x0E1236), tok::ink900());
  }

  // Two-axis void grade (DIRECTION 6.7): left column + lower half dark, upper right 100% clear!
  const float hx_mid = g.safe_x0 + (g.is_narrow ? 432.0f : 576.0f) * u;
  const float hx_end = g.safe_x0 + (g.is_narrow ? 800.0f : 1075.0f) * u;
  dl->AddRectFilledMultiColor(pic_min, ImVec2(hx_mid, pic_max.y),
                              tok::void_(0.94f), tok::void_(0.80f), tok::void_(0.80f), tok::void_(0.94f));
  dl->AddRectFilledMultiColor(ImVec2(hx_mid, pic_min.y), ImVec2(hx_end, pic_max.y),
                              tok::void_(0.80f), tok::void_(0.0f), tok::void_(0.0f), tok::void_(0.80f));
  const float vy_start = g.uy(454.0f);
  const float vy_mid = g.uy(605.0f);
  dl->AddRectFilledMultiColor(ImVec2(pic_min.x, vy_start), ImVec2(pic_max.x, vy_mid),
                              tok::void_(0.0f), tok::void_(0.0f), tok::void_(0.90f), tok::void_(0.90f));
  dl->AddRectFilledMultiColor(ImVec2(pic_min.x, vy_mid), pic_max,
                              tok::void_(0.90f), tok::void_(0.90f), tok::void_(0.97f), tok::void_(0.97f));

  // Blueprint grid (35%) drawn ONLY in the graded left + lower zones (never over the clear picture!)
  theme::blueprint_grid(dl, pic_min, ImVec2(hx_mid, vy_mid), pic_min, u, 0.35f * ui_alpha);
  theme::blueprint_grid(dl, ImVec2(pic_min.x, vy_mid), pic_max, pic_min, u, 0.35f * ui_alpha);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, ui_alpha);

  const float M = g.select_margin;
  const float x_left = g.safe_x0 + M;
  const float x_right = g.safe_x1 - M;

  // ---- LAYER 1: Top Breadcrumb Left + Tool Blades Right (6.7) ----
  {
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float by = std::round(g.uy(44.0f) + mcap);
    const float mid_y = std::round(by - mcap * 0.5f);
    float bx = x_left;
    const char* root = snap.sss_is_online ? "ONLINE PLAY" : "VS. MODE";
    bx += theme::draw_text(dl, mt, ImVec2(std::round(bx), by), tok::paper(ui_alpha), root, mo_o) + 14.0f * u;
    dl->AddRectFilled(ImVec2(bx, mid_y), ImVec2(bx + 18.0f * u, mid_y + g.stroke(1.0f)), tok::ink500(ui_alpha));
    bx += 32.0f * u;
    bx += theme::draw_text(dl, mt, ImVec2(std::round(bx), by), tok::haze(ui_alpha), "MELEE", mo_o) + 14.0f * u;
    dl->AddRectFilled(ImVec2(bx, mid_y), ImVec2(bx + 18.0f * u, mid_y + g.stroke(1.0f)), tok::ink500(ui_alpha));
    bx += 32.0f * u;
    theme::draw_text(dl, mt, ImVec2(std::round(bx), by), tok::haze(ui_alpha), "STAGE SELECT", mo_o);

    // Top-right tool blades: (X) STRIKE, (Y) FROZEN STADIUM · ON/OFF
    const float ty0 = g.uy(38.0f), th_tool = 44.0f * u, ty1 = ty0 + th_tool, tmid = (ty0 + ty1) * 0.5f;
    theme::Type tt = theme::role(fonts, theme::Role::Title, u, 22.0f);
    tt.tracking = 0.06f * tt.em;
    theme::TextOpts to; to.tracking = tt.tracking; to.upper = true;
    const float tcap = theme::cap_height(tt.font, tt.px);
    float rx = x_right - th_tool * 0.5f * theme::kTanSlant;
    auto draw_tool = [&](theme::Glyph glyph, const char* txt, bool frost_on) {
      const float gw = theme::glyph_width(fonts, glyph, u);
      const float tw = ms::measure_type(tt, txt, to);
      const float bw = 18.0f * u + gw + 10.0f * u + tw + 18.0f * u;
      rx -= bw;
      theme::blade(dl, ImVec2(rx, ty0), ImVec2(rx + bw, ty1), tok::ink800(0.92f * ui_alpha), tmid);
      theme::blade_outline(dl, ImVec2(rx, ty0), ImVec2(rx + bw, ty1),
                           frost_on ? tok::frost(ui_alpha) : tok::ink500(ui_alpha),
                           g.stroke(frost_on ? 2.0f : 1.0f), tmid);
      theme::draw_glyph(dl, fonts, glyph, ImVec2(rx + 18.0f * u, tmid), u, ui_alpha);
      theme::draw_text(dl, tt, ImVec2(std::round(rx + 18.0f * u + gw + 10.0f * u), std::round(tmid + tcap * 0.5f)),
                       frost_on ? tok::frost(ui_alpha) : tok::mist(ui_alpha), txt, to);
      rx -= 12.0f * u;
    };
    if (snap.sss_frozen_toggle_enabled) {
      draw_tool(theme::Glyph::Y, snap.sss_frozen_stadium ? "FROZEN STADIUM · ON" : "FROZEN STADIUM · OFF",
                snap.sss_frozen_stadium != 0);
    }
    if (snap.sss_strike_enabled) {
      draw_tool(theme::Glyph::X, "STRIKE", false);
    }

    // Online picker & countdown chip under tools (DIRECTION 6.7)
    if (snap.snapshot_version >= 7u && snap.sss_is_online && snap.sss_picker_port >= 0) {
      char pbuf[48];
      if (snap.sss_pick_seconds_left >= 0) {
        std::snprintf(pbuf, sizeof pbuf, "P%d PICKS · %dS", (int)snap.sss_picker_port + 1, (int)snap.sss_pick_seconds_left);
      } else {
        std::snprintf(pbuf, sizeof pbuf, "P%d PICKS", (int)snap.sss_picker_port + 1);
      }
      const ImU32 pcol = theme::port_bright((int)snap.sss_picker_port, -1, false, ui_alpha);
      const float py = ty1 + 38.0f * u;
      theme::Type pt = theme::role(fonts, theme::Role::Title, u, 20.0f);
      const float pw = ms::measure_type(pt, pbuf) + 28.0f * u;
      theme::draw_chip(dl, fonts, pbuf, ImVec2(x_right - pw, py), u, pcol, tok::void_(ui_alpha), 28.0f, 18.0f);
    }
  }

  // ---- LAYER 2: Left Hero Block + 2x2 Facts + Animated Blueprint Schematic (DIRECTION 6.7) ----
  {
    const mo::Entrance he = mo::enter(anim.sss_enter_age, mo::kSlow, mo::kSnap);
    const float ha = (mo::full() ? he.alpha : 1.0f) * ui_alpha;
    const float hdx = -30.0f * u * he.travel;
    const float hx = x_left + hdx;
    const float hy = g.uy(150.0f);

    const ms::LegalStageFacts* lf = (hover_valid && hovered >= 0 && hovered < 29) ? ms::legal_stage_facts(hovered) : nullptr;
    const host::hsd_render::StageSchematic* auto_s =
        (hover_valid && hovered >= 0 && hovered < 29) ? bank.stage_schematic(hovered) : nullptr;

    // 1. Legality chip + mono count
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    if (hover_valid) {
      const char* chip_txt = (hovered == 29) ? "RANDOM" : (lf ? lf->legality : "CASUAL");
      const ImU32 chip_bg = (hovered == 29) ? tok::ink700(ha)
                          : (lf && std::strcmp(lf->legality, "STARTER") == 0) ? tok::signal(ha)
                          : (lf ? tok::paper(ha) : tok::ink800(ha));
      const ImU32 chip_fg = (hovered == 29 || !lf) ? tok::mist(ha) : tok::signal_ink(ha);
      const float cw_c = theme::draw_chip(dl, fonts, chip_txt, ImVec2(hx, hy + 28.0f * u), u, chip_bg, chip_fg, 28.0f, 18.0f);
      const char* sub = (hovered == 29) ? "LEGAL POOL ONLY" : (lf ? lf->legal_sub : "CASUAL STAGE");
      theme::draw_text(dl, mt, ImVec2(std::round(hx + cw_c + 14.0f * u), std::round(hy + 14.0f * u + mcap * 0.5f)),
                       tok::mist(ha), sub, mo_o);
    }

    // 2. Stage Name (168u on 16:9, 120u on 4:3, DisplayXL paper + (8,8) void 55% shadow)
    const char* sname = !hover_valid ? "SELECT A STAGE"
                      : (hovered == 29 ? "RANDOM" : theme::stage_info_by_icon(hovered).name);
    theme::Type st_t = theme::role(fonts, theme::Role::DisplayXL, u, g.is_narrow ? 120.0f : 168.0f);
    char sfit[48];
    theme::Type sf = st_t;
    theme::TextOpts so; so.kern = true;
    const float smax = (g.is_narrow ? 760.0f : 920.0f) * u;
    // Shrink rather than cut: the longest names ("PRINCESS PEACH'S CASTLE") need about 0.7x on 4:3.
    sf.px = theme::fit_text(st_t, sname, so, smax, sfit, sizeof sfit, 0.4f);
    const float scap = theme::cap_height(sf.font, sf.px);
    const float sbase = std::round(hy + 44.0f * u + scap);
    theme::draw_text(dl, sf, ImVec2(hx + 8.0f * u, sbase + 8.0f * u), tok::void_(0.55f * ha), sfit, so);
    theme::draw_text(dl, sf, ImVec2(hx, sbase), tok::paper(ha), sfit, so);

    // 3 to 5 only while a stage is hovered (6.7): at no hover the block is "SELECT A STAGE" alone,
    // not an origin line, four "--" and an empty box.
    if (hover_valid) {
      // 3. Signal rule + origin line
      const float orig_y = sbase + 22.0f * u;
      const theme::Type ot = theme::role(fonts, theme::Role::LabelL, u);
      theme::TextOpts oo; oo.tracking = ot.tracking; oo.upper = true;
      const float ocap = theme::cap_height(ot.font, ot.px);
      dl->AddRectFilled(ImVec2(hx, orig_y + ocap * 0.5f - g.stroke(1.0f)),
                        ImVec2(hx + 44.0f * u, orig_y + ocap * 0.5f + g.stroke(1.0f)), tok::signal(ha));
      // Yoshi's Island N64 and Kongo Jungle N64 are Past Stages from the first game, like Dream Land.
      const bool past_stage = (hovered == 27 || hovered == 28);
      const char* og = lf ? lf->origin_game : (past_stage ? "SUPER SMASH BROS." : "SUPER SMASH BROS. MELEE");
      const char* os = lf ? lf->origin_sub : (hovered == 29 ? "RANDOM LEGAL" : (past_stage ? "PAST STAGES" : "EXTRA STAGES"));
      float ox = hx + 60.0f * u;
      ox += theme::draw_text(dl, ot, ImVec2(std::round(ox), std::round(orig_y + ocap)), tok::mist(ha), og, oo) + 16.0f * u;
      theme::draw_text(dl, ot, ImVec2(std::round(ox), std::round(orig_y + ocap)), tok::haze(ha), os, oo);

      // 4. 2x2 Facts at (M, 392) / (60, 356) on 4:3
      const float fy0 = g.uy(g.is_narrow ? 356.0f : 392.0f);
      char fvals[4][24] = {"--", "--", "--", "--"};
      if (lf) {
        std::snprintf(fvals[0], 24, "%.1f", lf->ledge_to_ledge);
        std::snprintf(fvals[1], 24, "%d", lf->platforms);
        std::snprintf(fvals[2], 24, "%.1f", lf->ceiling);
        std::snprintf(fvals[3], 24, "\xC2\xB1%.1f", lf->side_blast);
      } else if (auto_s && auto_s->valid) {
        const float span = std::fabs(auto_s->main_right_x - auto_s->main_left_x);
        if (span > 1.0f && !ms::scrolling_stage(hovered)) std::snprintf(fvals[0], 24, "%.1f", span);
        // A scrolling stage's whole climb (Icicle Mountain) is not a platform count anyone can use.
        if (auto_s->platform_count <= 12 && !ms::scrolling_stage(hovered)) std::snprintf(fvals[1], 24, "%d", auto_s->platform_count);
        if (auto_s->has_blast_zones) {
          std::snprintf(fvals[2], 24, "%.1f", auto_s->blast_top);
          // Uneven sides (Yoshi's Island N64 -213 / +316) print both instead of a misleading +-.
          if (std::fabs(std::fabs(auto_s->blast_left) - std::fabs(auto_s->blast_right)) < 1.0f) {
            std::snprintf(fvals[3], 24, "\xC2\xB1%.1f", std::fabs(auto_s->blast_right));
          } else {
            std::snprintf(fvals[3], 24, "%.0f/+%.0f", auto_s->blast_left, auto_s->blast_right);
          }
        }
      }
      const char* fkeys[4] = {"LEDGE TO LEDGE", "PLATFORMS", "CEILING", "SIDE BLAST"};
      const float fcol_w = (g.is_narrow ? 142.0f : 150.0f) * u;
      const float fcol_g = (g.is_narrow ? 20.0f : 28.0f) * u;
      const float frow_h = (g.is_narrow ? 72.0f : 78.0f) * u;
      const theme::Type fvt = theme::role(fonts, theme::Role::Heading, u, g.is_narrow ? 30.0f : 34.0f);
      theme::TextOpts fvo; fvo.tabular = true;
      for (int i = 0; i < 4; ++i) {
        const int col = i % 2, row = i / 2;
        const float fx = hx + (float)col * (fcol_w + fcol_g);
        const float fy = fy0 + (float)row * frow_h;
        dl->AddRectFilled(ImVec2(fx, fy), ImVec2(fx + fcol_w, fy + g.stroke(1.0f)), tok::paper(0.22f * ha));
        theme::draw_text(dl, mt, ImVec2(std::round(fx), std::round(fy + 10.0f * u + mcap)), tok::haze(ha), fkeys[i], mo_o);
        theme::draw_text(dl, fvt, ImVec2(std::round(fx), std::round(fy + 30.0f * u + theme::cap_height(fvt.font, fvt.px))),
                         tok::paper(ha), fvals[i], fvo);
      }

      // 5. Blueprint Section Schematic (532x156u at (478, 392) on 16:9; 420x140u at (400, 356) on 4:3)
      const ImVec2 sc0(g.safe_x0 + (g.is_narrow ? 400.0f : 478.0f) * u + hdx * 0.5f, fy0);
      const ImVec2 sc1(sc0.x + (g.is_narrow ? 420.0f : 532.0f) * u, sc0.y + (g.is_narrow ? 140.0f : 156.0f) * u);
      ms::draw_stage_schematic(dl, fonts, bank, g, sc0, sc1, hovered, anim.sss_schem_age, anim.sss_random_cycle_age,
                               hover_valid, ha);
    }
  }

  // ---- LAYER 3: Legal Strip Group Headers & 7 Slanted Legal Cards (mu_rui_sss_primary_rect_norm) ----
  auto draw_group_hdr = [&](int s_start, int s_end, const char* title, const char* count_s) {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
    mu_rui_sss_primary_rect_norm(s_start, &x0, &y0, &x1, &y1);
    mu_rui_sss_primary_rect_norm(s_end, &ex0, &ey0, &ex1, &ey1);
    const float gx0 = g.x(x0), gx1 = g.x(ex1);
    const float gy = g.y(y0) - 18.0f * u;
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float tw = theme::draw_text(dl, mt, ImVec2(std::round(gx0), std::round(gy + mcap * 0.5f)),
                                      tok::paper(ui_alpha), title, mo_o);
    float rx = gx1;
    if (count_s && *count_s) {
      const float cw_c = ms::measure_type(mt, count_s, mo_o);
      rx -= cw_c;
      theme::draw_text(dl, mt, ImVec2(std::round(rx), std::round(gy + mcap * 0.5f)), tok::haze(ui_alpha), count_s, mo_o);
      rx -= 12.0f * u;
    }
    if (rx > gx0 + tw + 20.0f * u) {
      dl->AddRectFilled(ImVec2(gx0 + tw + 12.0f * u, std::round(gy)),
                        ImVec2(rx, std::round(gy + g.stroke(1.0f))), tok::paper(0.22f * ui_alpha));
    }
  };
  draw_group_hdr(0, 0, "RANDOM", nullptr);
  draw_group_hdr(1, 5, "STARTERS", "05");
  draw_group_hdr(6, 6, "COUNTERPICK", nullptr);

  auto draw_legal_card = [&](int slot) {
    const int icon = (int)mu_rui_sss_primary_icon(slot);
    const bool is_hov = (hover_valid && icon == hovered);
    const bool unlocked = (icon == 29) || (snap.sss_unlocked_mask == 0u) || (((snap.sss_unlocked_mask >> icon) & 1u) != 0u);
    const bool struck = (((snap.sss_struck_mask >> icon) & 1u) != 0u);

    const mo::Entrance ce = mo::enter(anim.sss_enter_age, mo::kBase, mo::kSnap, mo::stagger(slot));
    const float ca = (mo::full() ? ce.alpha : 1.0f) * ui_alpha;
    if (ca <= 0.01f) return;

    float nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
    mu_rui_sss_primary_rect_norm(slot, &nx0, &ny0, &nx1, &ny1);
    const float lift = (is_hov ? -10.0f : 0.0f) * u + 20.0f * u * ce.travel;
    const ImVec2 a(g.x(nx0), g.y(ny0) + lift);
    const ImVec2 b(g.x(nx1), g.y(ny1) + lift);
    const float mid_y = (a.y + b.y) * 0.5f;
    const float bar_h = 40.0f * u;
    const float bar_y0 = b.y - bar_h;

    if (is_hov) {
      theme::blade(dl, ImVec2(a.x + 10.0f * u, a.y + 10.0f * u), ImVec2(b.x + 10.0f * u, b.y + 10.0f * u),
                   tok::void_(0.60f * ca), mid_y + 10.0f * u);
    }
    theme::blade(dl, a, b, tok::ink800(ca), mid_y);

    const theme::Plane cclip[4] = {
      theme::keep_below(a.y), theme::keep_above(b.y),
      theme::keep_right_of_slant(a.x, mid_y), theme::keep_left_of_slant(b.x, mid_y),
    };
    {
      theme::ClipScope sc(cclip, 4);
      const float sh_pad = (b.y - a.y) * 0.5f * theme::kTanSlant + 4.0f * u;
      if (!unlocked) {
        theme::hatch(dl, a, b, 2.0f * u, 14.0f * u, tok::ink500(0.45f * ca), mid_y);
      } else if (icon == 29) {
        theme::blade(dl, a, ImVec2(b.x, bar_y0), theme::hex(0x141840, ca), mid_y);
        theme::hatch(dl, a, ImVec2(b.x, bar_y0), 14.0f * u, 28.0f * u, theme::hex(0x1B2050, ca), mid_y);
        theme::Type qt = theme::role(fonts, theme::Role::DisplayXXL, u, 96.0f);
        const float qw = ms::measure_type(qt, "?");
        const float qcap = theme::cap_height(qt.font, qt.px);
        theme::draw_text(dl, qt, ImVec2(std::round((a.x + b.x - qw) * 0.5f), std::round((a.y + bar_y0 + qcap) * 0.5f)),
                         tok::haze(ca), "?");
      } else {
        ImTextureData* stex = bank.stage_preview(icon);
        const ImVec2 art_a(a.x - sh_pad, a.y), art_b(b.x + sh_pad, bar_y0);
        const uint8_t lum = struck ? (uint8_t)115 : (uint8_t)255;
        const ImU32 tint = IM_COL32(lum, lum, lum, (int)std::lround(255.0f * ca));
        if (stex) {
          ms::draw_image_clipped_cover(dl, stex, art_a, art_b, tint, 0.45f);
        } else {
          assets::draw_stage_card_art(dl, art_a, art_b, icon, nullptr, (struck ? 0.45f : 1.0f) * ca, false);
        }
        if (struck) {
          theme::blade(dl, a, ImVec2(b.x, bar_y0), tok::void_(0.48f * ca), mid_y);
        }
      }

      // Name bar (40u; inverts to signal yellow on hover with (A) badge!)
      theme::blade(dl, ImVec2(a.x, bar_y0), b, is_hov ? tok::signal(ca) : tok::void_(0.90f * ca), mid_y);
      const char* lbl = (icon == 29) ? "RANDOM" : theme::stage_info_by_icon(icon).short_name;
      if (icon == 25) lbl = "FINAL DESTINATION";
      else if (icon == 8) lbl = "FOUNTAIN OF DREAMS";
      theme::Type nt = theme::role(fonts, theme::Role::Title, u, 24.0f);
      nt.tracking = 0.03f * nt.em;
      const float bx_l = a.x - (bar_y0 + bar_h * 0.5f - mid_y) * theme::kTanSlant + 14.0f * u;
      const float bx_r = b.x - (bar_y0 + bar_h * 0.5f - mid_y) * theme::kTanSlant - 14.0f * u;
      const float right_res = is_hov ? 34.0f * u : (icon == 29 ? 76.0f * u : 0.0f);
      char fitted[32];
      theme::Type nf = nt;
      nf.px = theme::fit_text(nt, lbl, theme::TextOpts{nt.tracking}, std::max(40.0f * u, (bx_r - bx_l) - right_res),
                              fitted, sizeof fitted);
      const float ncap = theme::cap_height(nf.font, nf.px);
      const float nmid = (bar_y0 + b.y) * 0.5f;
      const ImU32 ncol = is_hov ? tok::signal_ink(ca) : (struck ? tok::haze(ca) : tok::mist(ca));
      const float nw = theme::draw_text(dl, nf, ImVec2(std::round(bx_l), std::round(nmid + ncap * 0.5f)),
                                        ncol, fitted, theme::TextOpts{nt.tracking}, theme::Affine{}, nullptr, true, false);
      if (struck) {
        dl->AddLine(ImVec2(bx_l, nmid), ImVec2(bx_l + nw, nmid), tok::haze(ca), g.stroke(2.0f));
      }
      if (is_hov) {
        const float ar = 12.0f * u;
        const ImVec2 ac(bx_r - ar, nmid);
        dl->AddCircleFilled(ac, ar, tok::signal_ink(ca), 24);
        theme::Type at = theme::role(fonts, theme::Role::Label, u, 13.0f);
        at.font = theme::pick_font(fonts.b700);
        const float aw = ms::measure_type(at, "A");
        theme::draw_text(dl, at, ImVec2(std::round(ac.x - aw * 0.5f), std::round(ac.y + theme::cap_height(at.font, at.px) * 0.5f)),
                         tok::signal(ca), "A");
      } else if (icon == 29) {
        const theme::Type mt = theme::role(fonts, theme::Role::Mono, u, 11.0f);
        const char* sub_tag = "LEGAL ONLY";
        float rw = ms::measure_type(mt, sub_tag);
        if (bx_r - rw < bx_l + nw + 10.0f * u) {
          sub_tag = "LEGAL";
          rw = ms::measure_type(mt, sub_tag);
        }
        if (bx_r - rw >= bx_l + nw + 8.0f * u) {
          theme::draw_text(dl, mt, ImVec2(std::round(bx_r - rw), std::round(nmid + theme::cap_height(mt.font, mt.px) * 0.5f)),
                           tok::haze(ca), sub_tag);
        }
      }

      // Badges (STRUCK / FROZEN) + animated -32deg danger slash (DIRECTION 6.7)
      const float bx_top = a.x + (mid_y - a.y) * theme::kTanSlant + 10.0f * u;
      if (struck) {
        const float prog = mo::full() ? mo::snap(mo::clamp01(anim.sss_strike_age[icon] / mo::kFast)) : 1.0f;
        const ImVec2 s_a(a.x - 10.0f * u, b.y - 44.0f * u);
        const ImVec2 s_b(s_a.x + (b.x - a.x + 28.0f * u) * prog, s_a.y + (a.y - b.y + 52.0f * u) * prog);
        ms::draw_line_clipped(dl, s_a, s_b, tok::void_(ca), g.stroke(14.0f));
        ms::draw_line_clipped(dl, s_a, s_b, tok::danger(ca), g.stroke(8.0f));
        theme::draw_chip(dl, fonts, "STRUCK", ImVec2(bx_top, a.y + 34.0f * u), u,
                         tok::danger(ca), tok::void_(ca), 24.0f, 15.0f);
      } else if (icon == 18 && snap.sss_frozen_stadium != 0) {
        theme::draw_chip(dl, fonts, "FROZEN", ImVec2(bx_top, a.y + 34.0f * u), u,
                         tok::frost(ca), tok::void_(ca), 24.0f, 15.0f);
      }
      // 80ms micro paper confirm flash
      if (is_loading && icon == anim.sss_confirmed_icon) {
        theme::blade(dl, a, b, tok::paper(0.70f * ui_alpha), mid_y);
      }
    }

    theme::blade_outline(dl, a, b, is_hov ? tok::signal(ca) : tok::ink500(ca),
                         g.stroke(is_hov ? 4.0f : 1.0f), mid_y);
  };

  for (int slot = 0; slot < MU_RUI_SSS_PRIMARY_COUNT; ++slot) {
    if (!hover_valid || (int)mu_rui_sss_primary_icon(slot) != hovered) draw_legal_card(slot);
  }
  for (int slot = 0; slot < MU_RUI_SSS_PRIMARY_COUNT; ++slot) {
    if (hover_valid && (int)mu_rui_sss_primary_icon(slot) == hovered) draw_legal_card(slot);
  }

  // ---- LAYER 4: Muted 23-Stage Secondary Grid (mu_rui_sss_extra_rect_norm) ----
  {
    float nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
    mu_rui_sss_extra_rect_norm(0, &nx0, &ny0, &nx1, &ny1);
    const float gy = g.y(ny0) - 18.0f * u;
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float mcap = theme::cap_height(mt.font, mt.px);
    const float tw = theme::draw_text(dl, mt, ImVec2(std::round(x_left), std::round(gy + mcap * 0.5f)),
                                      tok::paper(ui_alpha), "ALL STAGES", mo_o);
    const float cw_c = ms::measure_type(mt, "23", mo_o);
    theme::draw_text(dl, mt, ImVec2(std::round(x_right - cw_c), std::round(gy + mcap * 0.5f)),
                     tok::haze(ui_alpha), "23", mo_o);
    dl->AddRectFilled(ImVec2(x_left + tw + 12.0f * u, std::round(gy)),
                      ImVec2(x_right - cw_c - 12.0f * u, std::round(gy + g.stroke(1.0f))), tok::paper(0.22f * ui_alpha));
  }

  auto draw_extra_card = [&](int idx) {
    const int icon = (int)mu_rui_sss_extra_icon(idx);
    const bool is_hov = (hover_valid && icon == hovered);
    const bool unlocked = (snap.sss_unlocked_mask == 0u) || (((snap.sss_unlocked_mask >> icon) & 1u) != 0u);
    const bool struck = (((snap.sss_struck_mask >> icon) & 1u) != 0u);

    float nx0 = 0, ny0 = 0, nx1 = 0, ny1 = 0;
    mu_rui_sss_extra_rect_norm(idx, &nx0, &ny0, &nx1, &ny1);
    const float lift = is_hov ? -6.0f * u : 0.0f;
    const ImVec2 a(g.x(nx0), g.y(ny0) + lift);
    const ImVec2 b(g.x(nx1), g.y(ny1) + lift);
    const float mid_y = (a.y + b.y) * 0.5f;

    if (is_hov) {
      theme::blade(dl, ImVec2(a.x + 6.0f * u, a.y + 6.0f * u), ImVec2(b.x + 6.0f * u, b.y + 6.0f * u),
                   tok::void_(0.55f * ui_alpha), mid_y + 6.0f * u);
    }
    theme::blade(dl, a, b, tok::ink800(ui_alpha), mid_y);
    const theme::Plane eclip[4] = {
      theme::keep_below(a.y), theme::keep_above(b.y),
      theme::keep_right_of_slant(a.x, mid_y), theme::keep_left_of_slant(b.x, mid_y),
    };
    {
      theme::ClipScope sc(eclip, 4);
      const float sh_pad = (b.y - a.y) * 0.5f * theme::kTanSlant + 4.0f * u;
      if (!unlocked) {
        theme::hatch(dl, a, b, 2.0f * u, 10.0f * u, tok::ink500(0.50f * ui_alpha), mid_y);
      } else {
        ImTextureData* stex = bank.stage_preview(icon);
        const ImVec2 art_a(a.x - sh_pad, a.y), art_b(b.x + sh_pad, b.y);
        // 6.7: muted at 60% brightness so the legal strip is the only bright row; 100% on hover!
        const uint8_t lum = is_hov ? (uint8_t)255 : (struck ? (uint8_t)96 : (uint8_t)153);
        const ImU32 tint = IM_COL32(lum, lum, lum, (int)std::lround(255.0f * ui_alpha));
        if (stex) {
          ms::draw_image_clipped_cover(dl, stex, art_a, art_b, tint, 0.45f);
        } else {
          assets::draw_stage_card_art(dl, art_a, art_b, icon, nullptr, (is_hov ? 1.0f : 0.60f) * ui_alpha, false);
        }
        if (struck) {
          ms::draw_line_clipped(dl, ImVec2(a.x, b.y), ImVec2(b.x, a.y), tok::void_(ui_alpha), g.stroke(7.0f));
          ms::draw_line_clipped(dl, ImVec2(a.x, b.y), ImVec2(b.x, a.y), tok::danger(ui_alpha), g.stroke(4.0f));
        }
      }
    }
    theme::blade_outline(dl, a, b, is_hov ? tok::signal(ui_alpha) : tok::ink500(ui_alpha),
                         g.stroke(is_hov ? 3.0f : 1.0f), mid_y);
  };

  for (int idx = 0; idx < MU_RUI_SSS_EXTRA_COUNT; ++idx) {
    if (!hover_valid || (int)mu_rui_sss_extra_icon(idx) != hovered) draw_extra_card(idx);
  }
  for (int idx = 0; idx < MU_RUI_SSS_EXTRA_COUNT; ++idx) {
    if (hover_valid && (int)mu_rui_sss_extra_icon(idx) == hovered) draw_extra_card(idx);
  }

  // ---- LAYER 5: Footer Bar ----
  {
    const float cy = std::round(g.uy(1042.0f));
    const theme::Type lt = theme::role(fonts, theme::Role::Label, u, 16.0f);
    theme::TextOpts lo; lo.tracking = lt.tracking; lo.upper = true;
    const float lcap = theme::cap_height(lt.font, lt.px);
    float fx = x_left;
    auto hint = [&](theme::Glyph glyph, const char* lbl) {
      fx += theme::draw_glyph(dl, fonts, glyph, ImVec2(fx, cy), u, ui_alpha) + 10.0f * u;
      fx += theme::draw_text(dl, lt, ImVec2(std::round(fx), std::round(cy + lcap * 0.5f)),
                             tok::mist(ui_alpha), lbl, lo) + 26.0f * u;
    };
    hint(theme::Glyph::A, "SELECT");
    hint(theme::Glyph::B, "BACK");
    if (snap.sss_strike_enabled) hint(theme::Glyph::X, "STRIKE");
    if (snap.sss_frozen_toggle_enabled) hint(theme::Glyph::Y, "FREEZE STADIUM");

    // Right mono summary of rules and fighters
    char rbuf[96];
    const unsigned st = snap.css_stocks ? snap.css_stocks : 4u;
    const unsigned tm = snap.css_time_minutes ? snap.css_time_minutes : 8u;
    if (snap.css_ports[0].kind != 3 && snap.css_ports[0].char_kind < 26 &&
        snap.css_ports[1].kind != 3 && snap.css_ports[1].char_kind < 26) {
      std::snprintf(rbuf, sizeof rbuf, "%u STOCK · %u:00 · P1 %s VS P2 %s",
                    st, tm,
                    theme::fighter_info(snap.css_ports[0].char_kind).upper_name,
                    theme::fighter_info(snap.css_ports[1].char_kind).upper_name);
    } else {
      std::snprintf(rbuf, sizeof rbuf, "%u STOCK · %u:00", st, tm);
    }
    const theme::Type mt = theme::role(fonts, theme::Role::Mono, u);
    theme::TextOpts mo_o; mo_o.tracking = mt.tracking; mo_o.upper = true;
    const float rw = ms::measure_type(mt, rbuf, mo_o);
    theme::draw_text(dl, mt, ImVec2(std::round(x_right - rw), std::round(cy + theme::cap_height(mt.font, mt.px) * 0.5f)),
                     tok::haze(ui_alpha), rbuf, mo_o);
  }

  // ---- LAYER 6: Main Stage 56u Reticle Cursor (paper cross + signal ring, void outlined) ----
  if (!is_loading) {
    const ImVec2 cpos = g.pt(std::clamp(mu_rui_sss_world_to_nx(snap.sss_cursor_x), 0.0f, 1.0f),
                             std::clamp(mu_rui_sss_world_to_ny(snap.sss_cursor_y), 0.0f, 1.0f));
    const float half = 28.0f * u;
    const float r = 18.0f * u;
    const float cross_w = std::max(2.0f, 3.0f * u);
    const float out_w = cross_w + 4.0f * u;
    // Crosshair (void outline then paper)
    dl->AddLine(ImVec2(cpos.x, cpos.y - half), ImVec2(cpos.x, cpos.y + half), tok::void_(), out_w);
    dl->AddLine(ImVec2(cpos.x - half, cpos.y), ImVec2(cpos.x + half, cpos.y), tok::void_(), out_w);
    dl->AddLine(ImVec2(cpos.x, cpos.y - half), ImVec2(cpos.x, cpos.y + half), tok::paper(), cross_w);
    dl->AddLine(ImVec2(cpos.x - half, cpos.y), ImVec2(cpos.x + half, cpos.y), tok::paper(), cross_w);
    // Signal ring (void outline then signal yellow)
    dl->AddCircle(cpos, r, tok::void_(), 36, g.stroke(7.0f));
    dl->AddCircle(cpos, r, tok::signal(), 36, g.stroke(3.0f));
  }
}

// ============================================================================================
// 5. STANDALONE LOADING SCREEN (MU_RUI_SCREEN_LOADING, DIRECTION 6.1)
// ============================================================================================
inline void draw_loading(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                         MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                         ImVec2 pic_min, ImVec2 pic_max, float t, float dt) {
  if (!anim.loading_active) {
    anim.loading_active = true;
    anim.loading_age = 0.0f;
  }
  anim.loading_age += motion::clamp_dt(dt);
  int icon = (snap.sss_hovered_index < 29) ? (int)snap.sss_hovered_index : -1;
  if (icon < 0) icon = ms::stage_icon_from_stkind(snap.sss_hovered_stkind);
  if (icon < 0) icon = ms::stage_icon_from_stkind(snap.stage_kind);
  if (icon < 0) icon = 24;  // Battlefield fallback
  ms::draw_loading_band_screen(dl, fonts, bank, snap, icon, anim.loading_age, t, pic_min, pic_max);
}

}  // namespace gx::redesigned::menus
