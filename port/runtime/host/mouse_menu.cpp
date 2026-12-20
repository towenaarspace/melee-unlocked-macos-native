// SPDX-License-Identifier: GPL-2.0-or-later
#include "mouse_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "host.h"
#include "lobby_beta.h"
#include "test_env.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace host::mouse_menu {
namespace {

std::mutex g_mx;
float g_x = 0, g_y = 0;                 // client pixels (capture places while a test drives)
int g_client_w = 0, g_client_h = 0;
float g_rx0 = 0, g_ry0 = 0, g_rx1 = 0, g_ry1 = 0;   // the game's picture; 0 wide until the overlay says
bool g_shown = false;                   // the hand: after the mouse moved, until a controller moves
bool g_moved = false;
uint32_t g_page_at = 0;                // the retrace the YouGame page last drew on
uint32_t g_css_back_at = 0;            // one direct click on the CSS Back sign
std::vector<CardRow> g_card;          // set_door_card: the open card's rows, this frame
int g_card_row = 0;
uint32_t g_card_at = 0;
std::vector<TopButton> g_top;          // set_top_buttons: the select's Rules and Lobby buttons, this frame
uint32_t g_top_at = 0;
uint32_t g_css_at = 0;                 // the retrace the character select last asked for the pointer
bool g_covered = false;                // set_hand_covered: a PC card or text is over the select's hand this frame
uint32_t g_covered_at = 0;
int g_press_port = 0;                  // the controller port the clicks press (the first plugged one)
bool g_match = false;                   // a match is on: no hand, no presses
Events g_events;
// The presses on the first controller: each held two polls, then two polls up, so the menus see every one.
std::vector<uint32_t> g_queue;   // low 16 bits the buttons, high the polls to hold them (0: two)
int g_hold = 0, g_gap = 0;
uint16_t g_held = 0;
// MELEE_TEST_MOUSE=<frame>:<x>,<y>[,L|R|U|D];... (hidden runs): the pointer at that place of a 1440 x 1080 capture
// on that frame, with a click (L, R) or a wheel notch (U, D) there.
struct TestStep { uint32_t frame; float x, y; char act; };
std::vector<TestStep> g_test;
size_t g_test_next = 0;
bool g_test_pointer = false;

void load_test() {
  static bool done = false;
  if (done) return;
  done = true;
  const char* v = host::test_env::getenv("MELEE_TEST_MOUSE");
  if (!v || !*v) return;
  const std::string s = v;
  size_t at = 0;
  while (at < s.size()) {
    size_t end = s.find(';', at);
    if (end == std::string::npos) end = s.size();
    const std::string step = s.substr(at, end - at);
    TestStep t{};
    char act = 0;
    unsigned f = 0;
    if (std::sscanf(step.c_str(), "%u:%f,%f,%c", &f, &t.x, &t.y, &act) >= 3) { t.frame = f; t.act = act; g_test.push_back(t); }
    at = end + 1;
  }
  host::log("mouse (beta): %u test steps", (unsigned)g_test.size());
}

void queue_event(char act) {
  if (act == 'L') ++g_events.left;
  else if (act == 'R') ++g_events.right;
  else if (act == 'K') ++g_events.back;   // the Back side button
  else if (act == 'U') ++g_events.wheel;
  else if (act == 'D') --g_events.wheel;
}

bool in_match() {
  uint32_t major = 0, minor = 0, frame = 0;
  host::current_scene(&major, &minor, &frame);
  return frame > 0 || ((major == 0x02 || major == 0x08) && minor == 0x02);
}

}  // namespace

// Owner 12-15 (a player: "how can I disable controlling the hand with my mouse? I keep getting micro-inputs"): a switch
// in Controls, on by default.
std::atomic<bool> g_enabled{true};
void set_enabled(bool on) {
  g_enabled.store(on, std::memory_order_relaxed);
  if (!on) { std::lock_guard<std::mutex> lock(g_mx); g_shown = false; g_events = Events{}; }
}
bool enabled() { return g_enabled.load(std::memory_order_relaxed); }
std::atomic<uint32_t> g_room_at{0};   // set_top_buttons: a Friends room's select is up (its Rules and Lobby take clicks)
bool on() {
  if (!g_enabled.load(std::memory_order_relaxed)) return false;
  if (host::lobby_beta()) return true;
  const uint32_t at = g_room_at.load(std::memory_order_relaxed);
  return at && host::retrace_count() - at <= 4;
}

void on_move(int x, int y) {
  if (!on()) return;
  std::lock_guard<std::mutex> lock(g_mx);
  if (g_shown && !g_test_pointer && std::abs(x - g_x) < 1 && std::abs(y - g_y) < 1) return;   // sent when nothing moved too
  // Hidden by the controller: a mouse that only shakes a little (a light touch, a desk bump) does not bring the hand
  // back over the menu (the same report); it takes a real move of 6 px from where the hand was.
  if (!g_shown && !g_test_pointer && std::abs(x - g_x) < 6 && std::abs(y - g_y) < 6) return;
  g_x = (float)x; g_y = (float)y; g_shown = true; g_moved = true; g_test_pointer = false;
}
void on_button(int which) {
  if (!on()) return;
  std::lock_guard<std::mutex> lock(g_mx);
  g_shown = true;
  if (which == 0) ++g_events.left; else if (which == 2) ++g_events.back; else ++g_events.right;
}
void on_wheel(int notches) {
  if (!on() || !notches) return;
  std::lock_guard<std::mutex> lock(g_mx);
  g_shown = true;
  g_events.wheel += notches;
}
void on_client_size(int w, int h) { std::lock_guard<std::mutex> lock(g_mx); g_client_w = w; g_client_h = h; }
void set_game_rect(float x0, float y0, float x1, float y1) {
  std::lock_guard<std::mutex> lock(g_mx);
  g_rx0 = x0; g_ry0 = y0; g_rx1 = x1; g_ry1 = y1;
}

bool pointer(float* cx, float* cy) {
  std::lock_guard<std::mutex> lock(g_mx);
  if (!g_shown) return false;
  if (g_test_pointer) { *cx = g_x; *cy = g_y; return true; }
  float x0 = g_rx0, y0 = g_ry0, x1 = g_rx1, y1 = g_ry1;
  if (x1 - x0 < 16 || y1 - y0 < 16) { x0 = 0; x1 = (float)g_client_w; y0 = 0; y1 = (float)g_client_h; }
  const float h = y1 - y0;
  if (h < 16) return false;
  *cx = 720.0f + (g_x - (x0 + x1) / 2) / h * 1080.0f;
  *cy = (g_y - y0) / h * 1080.0f;
  return true;
}

bool moved() { std::lock_guard<std::mutex> lock(g_mx); const bool m = g_moved; g_moved = false; return m; }
bool covered_locked() { return g_covered && host::retrace_count() - g_covered_at <= 4; }
bool hand_shown() {
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(g_mx);
  const bool css = g_css_at != 0 && host::retrace_count() - g_css_at <= 4;   // the game's own hand is the pointer there
  return g_shown && !g_match && (!css || covered_locked());   // over a PC card the window's hand is the one (owner 12-08)
}
bool css_hand() {   // the character select's own hand is the pointer now (owner 12-05: never a second one)
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(g_mx);
  return g_css_at != 0 && host::retrace_count() - g_css_at <= 4 && !g_match && !covered_locked();
}
bool hand_covered() {
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(g_mx);
  return g_shown && !g_match && covered_locked();
}
void set_hand_covered(bool covered) {
  if (!on()) return;
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(g_mx);
    const bool was = covered_locked();
    g_covered = covered;
    g_covered_at = host::retrace_count();
    changed = was != covered;
  }
  if (changed) {
    host::log("mouse (beta): %s", covered ? "a PC card is over the select's hand: the window's hand is on top" : "the select's own hand again");
    host::refresh_pointer();   // the window's pointer changes now, not at the next mouse move
  }
}
void css_polled() { std::lock_guard<std::mutex> lock(g_mx); g_css_at = host::retrace_count(); }
bool take_css_back() {
  std::lock_guard<std::mutex> lock(g_mx);
  const auto at = g_css_back_at;
  g_css_back_at = 0;
  return at && host::retrace_count() - at <= 4;
}
int press_port() { std::lock_guard<std::mutex> lock(g_mx); return g_press_port; }
Events take() { std::lock_guard<std::mutex> lock(g_mx); const Events e = g_events; g_events = {}; return e; }
void page_polled() { std::lock_guard<std::mutex> lock(g_mx); g_page_at = host::retrace_count(); }

void set_door_card(const std::vector<CardRow>& rows, int current) {
  std::lock_guard<std::mutex> lock(g_mx);
  g_card = rows; g_card_row = current; g_card_at = host::retrace_count();
}

void set_top_buttons(const std::vector<TopButton>& buttons) {
  std::lock_guard<std::mutex> lock(g_mx);
  g_top = buttons; g_top_at = host::retrace_count();
  g_room_at.store(std::max<uint32_t>(1, g_top_at), std::memory_order_relaxed);
}

void apply(PadState out[4]) {
  if (!on()) return;
  load_test();
  const bool match = in_match();
  std::lock_guard<std::mutex> lock(g_mx);
  const uint32_t now = host::retrace_count();
  g_match = match;
  const bool page = g_page_at != 0 && now - g_page_at <= 4;
  while (g_test_next < g_test.size() && g_test[g_test_next].frame <= now) {
    const TestStep& t = g_test[g_test_next++];
    g_x = t.x; g_y = t.y; g_shown = true; g_moved = true; g_test_pointer = true;
    if (t.act) queue_event(t.act);
    host::log("mouse (beta): test step at (%.0f, %.0f) %c", t.x, t.y, t.act ? t.act : '-');
  }
  // a controller moved: the hand goes until the mouse moves again (our own presses are added below, after this)
  for (int p = 0; p < 4; ++p) {
    if (out[p].err != 0) continue;
    const bool sticks = std::abs(out[p].stick_x) > 40 || std::abs(out[p].stick_y) > 40 || std::abs(out[p].sub_x) > 40 ||
                        std::abs(out[p].sub_y) > 40;
    if ((out[p].button & 0x1F7F) || sticks) {
      if (g_shown && !g_test_pointer) g_shown = false;
      break;
    }
  }
  if (match) { g_events = {}; g_queue.clear(); g_hold = g_gap = 0; return; }   // the mouse never plays
  if (!page) {   // every other menu: the clicks and notches as a controller's presses
    {   // A click on the CSS Back sign is a navigation action, not a coin drop or squad undo.
      const bool css = g_css_at != 0 && now - g_css_at <= 4;
      float px = 0, py = 0;
      bool on_back = false;
      if (css && g_shown) {
        float x0 = g_rx0, y0 = g_ry0, x1 = g_rx1, y1 = g_ry1;
        if (x1 - x0 < 16 || y1 - y0 < 16) { x0 = 0; x1 = (float)g_client_w; y0 = 0; y1 = (float)g_client_h; }
        const float h = y1 - y0;
        if (g_test_pointer) { px = g_x; py = g_y; }
        else if (h >= 16) { px = 720.0f + (g_x - (x0 + x1) / 2) / h * 1080.0f; py = (g_y - y0) / h * 1080.0f; }
        on_back = px >= 1120 && px < 1440 && py >= 32 && py < 166;
      }
      if (on_back && g_events.left > 0) {
        g_css_back_at = now;
        g_events.left = 0;  // do not drop a coin or undo a Squad pick
      }
      // The door card open (drawn in the last few frames): a click on a row goes there and presses A; a click off
      // the card closes it first, so the click reaches what is under it (another door's N/A, the Back sign).
      if (!g_top.empty() && now - g_top_at <= 4 && g_shown && !g_test_pointer && g_events.left > 0)
        for (const auto& b : g_top)
          if (g_x >= b.x0 && g_x < b.x1 && g_y >= b.y0 && g_y < b.y1) {
            g_events.left = 0; g_queue.push_back(b.press);
            host::log("mouse (beta): the select's %s button clicked", b.press == 0x0040 ? "Rules" : "Lobby");
            break;
          }
      const bool card = !g_card.empty() && now - g_card_at <= 4 && g_shown && !g_test_pointer;
      if (card && g_events.left > 0) {
        const CardRow* hit = nullptr;
        float cx0 = 1e9f, cy0 = 1e9f, cx1 = -1e9f, cy1 = -1e9f;
        for (const auto& r : g_card) {
          cx0 = std::min(cx0, r.x0); cy0 = std::min(cy0, r.y0); cx1 = std::max(cx1, r.x1); cy1 = std::max(cy1, r.y1);
          if (g_x >= r.x0 && g_x < r.x1 && g_y >= r.y0 && g_y < r.y1) hit = &r;
        }
        g_events.left = 0;
        if (hit) {
          const int d = hit->row - g_card_row;
          for (int i = 0; i < std::abs(d); ++i) g_queue.push_back(d > 0 ? 0x0004u : 0x0008u);   // D-pad Down / Up
          g_queue.push_back(0x0100u);   // A
          host::log("mouse (beta): door card row %d clicked (from %d)", hit->row, g_card_row);
        } else if (!(g_x >= cx0 && g_x < cx1 && g_y >= cy0 && g_y < cy1)) {
          g_queue.push_back(0x0200u);   // B: the card closes
          g_queue.push_back(0x0100u);   // then the click, where the hand is
          host::log("mouse (beta): click off the door card: closed, then clicked");
        }
        g_card.clear();
      }
      for (; g_events.left > 0; --g_events.left) g_queue.push_back(0x0100u);
    }
    for (; g_events.right > 0; --g_events.right) g_queue.push_back(0x0200);  // B
    for (; g_events.back > 0; --g_events.back) g_queue.push_back(0x0200u | (45u << 16));   // Back: B held
    for (; g_events.wheel > 0; --g_events.wheel) g_queue.push_back(0x0008);  // D-pad Up
    for (; g_events.wheel < 0; ++g_events.wheel) g_queue.push_back(0x0004);  // D-pad Down
    if (g_queue.size() > 8) g_queue.erase(g_queue.begin(), g_queue.end() - 8);
  }
  if (g_hold == 0 && g_gap == 0 && !g_queue.empty()) {
    const uint32_t q = g_queue.front();
    g_queue.erase(g_queue.begin());
    g_held = (uint16_t)q; g_hold = (q >> 16) ? (int)(q >> 16) : 2;
  }
  if (g_hold > 0) {
    int port = 0;
    for (int p = 0; p < 4; ++p) if (out[p].err == 0) { port = p; break; }
    g_press_port = port;
    if (out[port].err != 0) { out[port] = PadState{}; out[port].err = 0; }
    out[port].button |= g_held;
    if (--g_hold == 0) g_gap = 2;
  } else if (g_gap > 0) {
    --g_gap;
  }
}

namespace {
// MnSlChr.usd's hand poses (1.02: data + 0x51a0 / 0x87a0 / 0xbda0, IA8 72 x 96), the launcher's own source.
struct Pose { int w = 0, h = 0; std::vector<uint32_t> px; };   // alpha << 24 | intensity
Pose g_poses[3];
bool g_poses_tried = false;
std::mutex g_pose_mx;
void load_poses() {
  if (g_poses_tried) return;
  g_poses_tried = true;
  uint32_t off = 0, size = 0;
  if (!host::disc_find_file("MnSlChr.usd", &off, &size) || size < 0x10000 || size > (16u << 20)) return;
  std::vector<uint8_t> file(size);
  if (!host::disc_read(off, file.data(), size)) return;
  const uint8_t* data = file.data() + 0x20;
  const size_t len = size - 0x20;
  const size_t at[3] = {0x51a0, 0x87a0, 0xbda0};
  for (int i = 0; i < 3; ++i) {
    const int w = 72, h = 96;
    if (at[i] + (size_t)(w / 4) * (h / 4) * 32 > len) continue;
    Pose p; p.w = w; p.h = h; p.px.assign((size_t)w * h, 0);
    size_t o = at[i];
    int inked = 0;
    for (int by = 0; by < h / 4; ++by)
      for (int bx = 0; bx < w / 4; ++bx, o += 32)
        for (int y = 0; y < 4; ++y)
          for (int x = 0; x < 4; ++x) {
            const uint32_t a = data[o + (y * 4 + x) * 2], v = data[o + (y * 4 + x) * 2 + 1];
            p.px[(size_t)(by * 4 + y) * w + bx * 4 + x] = a << 24 | v;
            inked += a > 128;
          }
    if (inked > 200) g_poses[i] = std::move(p);   // a mod disc can keep other data there: then the arrow
  }
}
}  // namespace

int hand_height() {
  std::lock_guard<std::mutex> lock(g_mx);
  // the character select hand's size on screen (owner 12-04: the menus' pointer the same as the select's): measured on
  // captures, about a seventh of the picture's height
  return std::clamp(g_client_h / 7, 48, 220);
}

bool hand_image(int pose, int H, HandImage* out) {
  std::lock_guard<std::mutex> lock(g_pose_mx);
  load_poses();
  pose = std::clamp(pose, 0, 2);
  const Pose& im = g_poses[pose].w ? g_poses[pose] : g_poses[0];
  if (!im.w || H <= 0) return false;
  const Pose& p0 = g_poses[0].w ? g_poses[0] : im;
  const int W = H * im.w / im.h;
  out->w = W; out->h = H; out->hot_x = W / 3; out->hot_y = 1;
  bool found = false;   // the fingertip: the pointing pose's topmost inked pixel; every pose keeps that spot
  for (int y = 0; y < p0.h && !found; ++y)
    for (int x = 0; x < p0.w; ++x)
      if ((p0.px[(size_t)y * p0.w + x] >> 24) > 128) { out->hot_x = x * W / p0.w; out->hot_y = y * H / p0.h + 1; found = true; break; }
  out->argb.assign((size_t)W * H, 0);
  if (H > im.h) {   // larger than the picture (owner 12-04: "way too pixelated"): smooth, as the select's own texture filter
    const auto at = [&](int x, int y) { x = std::clamp(x, 0, im.w - 1); y = std::clamp(y, 0, im.h - 1); return im.px[(size_t)y * im.w + x]; };
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const float fx = (x + 0.5f) * im.w / W - 0.5f, fy = (y + 0.5f) * im.h / H - 0.5f;
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const float tx = fx - x0, ty = fy - y0;
        float a = 0, va = 0;   // premultiplied, so the edge never darkens
        const uint32_t q[4] = {at(x0, y0), at(x0 + 1, y0), at(x0, y0 + 1), at(x0 + 1, y0 + 1)};
        const float wgt[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
        for (int k = 0; k < 4; ++k) { const float qa = (float)(q[k] >> 24), qv = (float)(q[k] & 255); a += qa * wgt[k]; va += qa * qv * wgt[k]; }
        const uint32_t A = (uint32_t)std::lround(std::min(255.0f, a)), V = a > 0.5f ? (uint32_t)std::lround(std::min(255.0f, va / a)) : 0;
        out->argb[(size_t)y * W + x] = A << 24 | V << 16 | V << 8 | V;
      }
    return true;
  }
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {   // a box filter down from 72 x 96: the glove keeps its soft edge and shading
      uint32_t a = 0, v = 0, n = 0;
      const int sx0 = x * im.w / W, sx1 = std::max(sx0 + 1, (x + 1) * im.w / W);
      const int sy0 = y * im.h / H, sy1 = std::max(sy0 + 1, (y + 1) * im.h / H);
      for (int sy = sy0; sy < sy1; ++sy)
        for (int sx = sx0; sx < sx1; ++sx) { const uint32_t q = im.px[(size_t)sy * im.w + sx]; a += q >> 24; v += q & 255; ++n; }
      a /= n; v /= n;
      out->argb[(size_t)y * W + x] = a << 24 | v << 16 | v << 8 | v;   // straight alpha
    }
  return true;
}

#ifdef _WIN32
void* cursor(int pose) {
  static HCURSOR made[3] = {};
  static int made_h = 0;
  pose = std::clamp(pose, 0, 2);
  const int H = hand_height();
  if (H != made_h) { for (auto& c : made) if (c) { DestroyCursor(c); c = nullptr; } made_h = H; }
  if (made[pose]) return made[pose];
  HandImage im;
  if (!hand_image(pose, H, &im)) return nullptr;
  BITMAPV5HEADER bh{};
  bh.bV5Size = sizeof bh; bh.bV5Width = im.w; bh.bV5Height = -im.h; bh.bV5Planes = 1; bh.bV5BitCount = 32; bh.bV5Compression = BI_BITFIELDS;
  bh.bV5RedMask = 0x00FF0000; bh.bV5GreenMask = 0x0000FF00; bh.bV5BlueMask = 0x000000FF; bh.bV5AlphaMask = 0xFF000000;
  HDC screen = GetDC(nullptr);
  void* bits = nullptr;
  HBITMAP color = CreateDIBSection(screen, (BITMAPINFO*)&bh, DIB_RGB_COLORS, &bits, nullptr, 0);
  ReleaseDC(nullptr, screen);
  if (!color) return nullptr;
  uint32_t* px = (uint32_t*)bits;
  for (size_t i = 0; i < im.argb.size(); ++i) {   // premultiplied for the cursor
    const uint32_t q = im.argb[i], a = q >> 24, v = (q & 255) * a / 255;
    px[i] = a << 24 | v << 16 | v << 8 | v;
  }
  HBITMAP mask = CreateBitmap(im.w, im.h, 1, 1, nullptr);
  ICONINFO ii{};
  ii.fIcon = FALSE; ii.xHotspot = (DWORD)im.hot_x; ii.yHotspot = (DWORD)im.hot_y; ii.hbmColor = color; ii.hbmMask = mask;
  made[pose] = (HCURSOR)CreateIconIndirect(&ii);
  DeleteObject(color);
  DeleteObject(mask);
  static bool said = false;
  if (!said && made[pose]) { said = true; host::log("mouse (beta): the character select hand, %dx%d", im.w, im.h); }
  return made[pose];
}
#else
void* cursor(int) { return nullptr; }   // the SDL window makes its own from hand_image (linux/window_sdl.inl)
#endif

}  // namespace host::mouse_menu
