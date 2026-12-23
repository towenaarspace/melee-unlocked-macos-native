// The "Brawl Online by sarahkittyy" look (launcher_skin.h). Layout, sizes and colours are the owner's pick B4
// (HANDOFF-YOUGAME-LOBBIES.md 9.6), measured from that mockup element by element: sidebar 216 px, the page, rail
// 272 px; the palette from the theme colour by the same OKLCH rules. Melee text is drawn at 0.78 of the mockup's
// nominal size (its cell), as the mockup does; page titles lean 12 degrees.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "launcher_skin.h"
#include "launcher_emoji.h"
#include "../runtime/hle/room_attributes.h"
#include "../runtime/hle/room_theme.h"
#include "launcher_pad.h"
#include <unordered_map>
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include "launcher_melee_look.h"
#include "launcher_yglobby.h"
#include "launcher_friend_reply.h"
#include "launcher_yougame.h"
#include <shellapi.h>
#include "launcher_room.h"
#include "../runtime/hle/lobby_code.h"
#include "../runtime/hle/chat_wire.h"   // the chats' :fox: fighter codes
#include <d2d1.h>
#include <dwrite.h>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <cstdio>
#include <ctime>
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#include "launcher_lang.h"

#include <algorithm>
#include <memory>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "gdiplus.lib")

namespace launcher::skin {
namespace {
#include "launcher_skin_icons.inc"

HWND g_main = nullptr, g_window = nullptr, g_code = nullptr, g_live_search = nullptr, g_search = nullptr, g_dm_edit = nullptr, g_pub_edit = nullptr;
// Owner 12-12 ("I still can't @ players"): typing @ in the public chat box lists the matching players (the ones online and
// everyone in the chat, filled at each paint); Tab or a click puts in the whole name.
std::vector<std::wstring> g_mention_pool, g_mention_hits;
// Owner 12-14 (as Discord): Enter picks the highlighted name instead of sending half a tag; Up and Down move the highlight.
int g_mention_sel = 0;
// Owner 12-14 (as Discord): the chat box replies to a message or edits your own (a strip above the box says which).
std::string g_reply_to, g_edit_id; std::wstring g_reply_name;
// Owner 12-14 ("make it so I can paste the whole message ... show the limit like Discord, red -321"): a pasted line break
// shows as this mark in the one-line box and goes out as a real one. Everyone has kChatLimit characters a message;
// a DEV tag holder has none (a long one goes as several messages, YouGame takes at most 2000 bytes each).
constexpr wchar_t kLineMark = L'\u21B5';
constexpr int kChatLimit = 1000;
bool chat_unlimited() { const auto d = launcher::yglobby::current(); return launcher::yglobby::is_dev(d.me); }
int chat_limit() { return chat_unlimited() ? 0 : kChatLimit; }
std::wstring box_text(HWND e) {
  std::wstring t(GetWindowTextLengthW(e) + 1, L'\0');
  t.resize(GetWindowTextW(e, t.data(), (int)t.size()));
  for (auto& c : t) if (c == kLineMark) c = L'\n';
  return t;
}
// Pieces of at most ~1800 UTF-8 bytes, cut at a line break, else a space, else anywhere.
std::vector<std::wstring> chat_pieces(const std::wstring& t) {
  std::vector<std::wstring> out; size_t at = 0;
  auto bytes = [](const std::wstring& s) { return WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr); };
  while (at < t.size()) {
    size_t n = std::min(t.size() - at, (size_t)1800);
    while (n > 1 && bytes(t.substr(at, n)) > 1800) n = n * 9 / 10;
    if (at + n < t.size()) {
      size_t cut = t.rfind(L'\n', at + n); if (cut == std::wstring::npos || cut <= at) cut = t.rfind(L' ', at + n);
      if (cut != std::wstring::npos && cut > at + n / 2) n = cut - at;
    }
    std::wstring piece = t.substr(at, n);
    while (!piece.empty() && (piece.back() == L'\n' || piece.back() == L' ')) piece.pop_back();
    if (!piece.empty()) out.push_back(piece);
    at += n; while (at < t.size() && (t[at] == L'\n' || t[at] == L' ')) ++at;
  }
  return out;
}
// The "@word" right before the caret: its '@' index into *text, or -1.
int mention_at(std::wstring* text, std::wstring* prefix, DWORD* caret) {
  if (!g_pub_edit) return -1;
  const int n = GetWindowTextLengthW(g_pub_edit);
  text->assign(n, L'\0'); if (n > 0) GetWindowTextW(g_pub_edit, text->data(), n + 1);
  DWORD a = 0, b = 0; SendMessageW(g_pub_edit, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
  if (a != b || b > (DWORD)n) return -1;
  *caret = b;
  int i = (int)b - 1;
  while (i >= 0 && (*text)[i] != L'@' && !iswspace((*text)[i])) --i;
  if (i < 0 || (*text)[i] != L'@' || (i > 0 && !iswspace((*text)[i - 1]))) return -1;
  *prefix = text->substr(i + 1, b - i - 1);
  return i;
}
void mention_refresh() {
  const std::wstring was_sel = g_mention_sel >= 0 && g_mention_sel < (int)g_mention_hits.size() ? g_mention_hits[g_mention_sel] : std::wstring();
  struct KeepSel { const std::wstring& was; ~KeepSel() {   // the highlight stays on its name while the list changes under it
    g_mention_sel = 0;
    for (int i = 0; i < (int)g_mention_hits.size(); ++i) if (g_mention_hits[i] == was) g_mention_sel = i;
  } } keep{was_sel};
  g_mention_hits.clear();
  std::wstring text, prefix; DWORD caret = 0;
  if (!g_pub_edit || !IsWindowVisible(g_pub_edit) || mention_at(&text, &prefix, &caret) < 0) return;
  for (const auto& name : g_mention_pool)
    if (name.size() >= prefix.size() && _wcsnicmp(name.c_str(), prefix.c_str(), prefix.size()) == 0 &&
        std::find_if(g_mention_hits.begin(), g_mention_hits.end(), [&](const std::wstring& h) { return _wcsicmp(h.c_str(), name.c_str()) == 0; }) == g_mention_hits.end()) {
      g_mention_hits.push_back(name);
      if (g_mention_hits.size() == 5) break;
    }
}
bool mention_complete(int i) {
  mention_refresh();
  if (i < 0 || i >= (int)g_mention_hits.size()) return false;
  std::wstring text, prefix; DWORD caret = 0;
  const int at = mention_at(&text, &prefix, &caret);
  if (at < 0) return false;
  const std::wstring put = L"@" + g_mention_hits[i] + L" ";
  text.replace(at, caret - at, put);
  SetWindowTextW(g_pub_edit, text.c_str());
  const DWORD end = (DWORD)(at + put.size());
  SendMessageW(g_pub_edit, EM_SETSEL, end, end);
  SetFocus(g_pub_edit);
  g_mention_hits.clear();
  if (g_window) InvalidateRect(g_window, nullptr, FALSE);
  return true;
}   // g_pub_edit: the public chat line   // g_dm_edit: the beta's Message box
std::vector<HWND> g_hidden;   // the Classic controls the skin hid, shown again when it goes
Callbacks g_cb;
std::vector<std::wstring> g_party_codes;   // this paint's "Ask to join" buttons: each one's party (host code)
std::vector<std::wstring> g_watch_codes;   // the painted Watch hit keeps its room even when the feed refreshes
// Test captures only (MELEE_LAUNCHER_TEST + MELEE_LAUNCHER_TEST_BUSY=1): the Play buttons as while a game starts.
bool launcher_test_busy() { static const bool on = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_BUSY"); return on; }
COLORREF g_theme = RGB(0x4C, 0x5F, 0xD5);   // Melee blue
int g_page = 0;      // 0 Play, 1 Spectate
bool g_compact = false; int g_compact_nav = 2;   // only the sidebar, beside a launcher page
int g_rail_tab = 0;  // 0 Online, 1 Friends
// The status line's type, being chosen (A label in the page's font with the value in Melee's, B the page's font, C Melee's font); test runs pick it.
int g_status_style = [] { const char* v = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_STATUS_STYLE") : nullptr; return v ? std::atoi(v) : 0; }();
HBITMAP g_art = nullptr; int g_art_w = 0, g_art_h = 0;   // Bailey (the launcher's bitmap, not ours to free)
// A list the wheel scrolls by whole rows: the players in the rail, and the page's rooms or live games.
struct Scroll { int skip = 0, total = 0, fit = 0; RECT area{}; };
Scroll g_rail_scroll, g_list_scroll;
bool g_elo = false;
int g_hot = -1; int g_hot_act = -1, g_hot_arg = 0;   // the hovered item (index in the last paint's list, and which item it is)
bool g_tracking = false;
std::wstring g_toast; ULONGLONG g_toast_until = 0;
ULONG_PTR g_gdiplus = 0;

enum Act { A_BUILD_MENU, A_PLAY_MENU, A_PLAYER_MENU, A_ADD_TYPED, A_SIGN_IN, A_STATUS, A_RAIL_ART, A_WATCH_PLAYER, A_NAV, A_PLAY_OFFLINE, A_QUEUE, A_JOIN_CODE, A_CREATE, A_ROOM, A_WATCH, A_RAIL_TAB, A_ELO, A_TOOL, A_ME, A_MY_MAIN, A_LEAVE_ROOM, A_PLAY_LISTED, A_JOIN_PARTY, A_COPY_ROOM, A_PARTY_INVITE, A_PARTY_START,
           A_CHAT_TIMES, A_PMENU_CLOSE, A_PMENU_KEEP, A_PMENU_ITEM,
           A_DM_TAB, A_DM_FOCUS, A_DM_CLOSE, A_DM_STYLE, A_DM_ADD, A_DM_SEND, A_DM_JOIN, A_CHAT_PARTY, A_CHAT_RAIL_KEEP,
           A_DM_PICK, A_DM_PICK_ITEM, A_DM_PICK_KEEP, A_DM_DRAG, A_SPLIT,
           A_CR_KEEP, A_CR_STEP, A_CR_CANCEL, A_CR_GO, A_INV_ACCEPT, A_INV_DECLINE, A_CHAT_NEWEST, A_BETA, A_SB_DOWNLOADS, A_MENTION, A_REACT_LINE, A_REACT_ADD, A_REACT_CHIP, A_CHAT_DELETE, A_REACT_QUICK, A_MSG_TRANSLATE, A_MSG_REPLY, A_MSG_MORE, A_MSG_CANCEL };   // A_CR_*: the Create room dialog (launcher_skin_beta.inl)   // the last four: the lobby beta (launcher_skin_beta.inl)
// The lobby beta (set_beta, launcher_beta.h): the RS7 Play page and the PF2 rail. Off: this look exactly as before.
bool g_beta = false;
bool g_sb_downloads = false;               // Stage Builder: "Opponent stages" (launcher.cpp toggle_sb_downloads)
std::function<void()> g_sb_downloads_toggle;
std::function<void()> g_beta_toggle;   // set_beta_switch: the sidebar's beta button (launcher.cpp toggle_lobby_beta)
bool g_gpu_accel = false;
bool g_chat_times = true;                              // the beta chat's Times switch
int g_pmenu = -1; double g_pmenu_x = 0, g_pmenu_y = 0;
// Paint timing (Seimy 12-13: "the launcher runs at 1 FPS"): parts of a repaint in ms, and a slow one written down.
double g_paint_ms[6] = {};   // 0 data, 1 sidebar, 2 page, 3 chat, 4 rail, 5 whole
double ms_since(LARGE_INTEGER t0) { LARGE_INTEGER t1, f; QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&f); return (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart; }
LARGE_INTEGER now_qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t; }
// The Play page's right edge in page units: 964 in the 1264 px window, and up to the right rail (its 28 px gap) in a
// wider one, so the page fills a maximized window and the chat grows with it (owner 12-12).
double page_right();
std::wstring g_pmenu_user;
std::vector<std::wstring> g_player_hit_codes;
// Owner 12-11 chat asks: the public chat scrolls back as far as there is history (g_pub_scroll: units up from the newest
// line; the wheel over g_pub_area moves it), and a sender's name in it opens the same player menu as the rail
// (A_PLAYER_MENU with kChatHitBase + an index into g_chat_hit_codes, refilled each paint).
double g_pub_scroll = 0, g_pub_scroll_max = 0;
RECT g_pub_area{};
// Owner 12-14 ("scrolling, hovering and typing in the chat is really slow"): the chat panel's pixels, so a wheel notch,
// a hover on a message and a key in its box repaint only the panel (the rest of the window stays as it was drawn).
RECT g_chat_panel{};
void invalidate_chat(HWND w) { if (IsRectEmpty(&g_chat_panel)) InvalidateRect(w, nullptr, FALSE); else InvalidateRect(w, &g_chat_panel, FALSE); }
std::vector<std::wstring> g_chat_hit_codes, g_chat_hit_names;
launcher::yglobby::Player g_pmenu_stub;   // a chat sender who is not online now: the menu still opens for them
constexpr int kChatHitBase = 100000;
POINT g_click{};   // the last click in this window (client pixels): the beta's menu opens there
std::function<std::wstring(const std::string&)> g_play_listed;   // set_play_listed
struct Hit { RECT r; int act, arg; };
std::vector<Hit> g_hits;

// The skin's scale: the window's DPI, made smaller when the window is smaller than the mockup (a small laptop
// screen shrinks it), so the page is never covered by the rail. Set at the start of each paint.
int g_fit_dpi = 0;
int dpi() { return g_fit_dpi ? g_fit_dpi : g_window ? GetDpiForWindow(g_window) : 96; }
double page_right() {
  RECT c{}; if (!g_window || !GetClientRect(g_window, &c)) return 964;
  return std::max(964.0, c.right * 96.0 / dpi() - 300);
}
int S(int n) { return MulDiv(n, dpi(), 96); }
int X(double v) { return (int)std::lround(v * dpi() / 96.0); }   // a mockup coordinate in this window's pixels
RECT rc(int x, int y, int w, int h) { return RECT{x, y, x + w, y + h}; }
RECT R(double x, double y, double w, double h) { return RECT{X(x), X(y), X(x + w), X(y + h)}; }

// ---------------------------------------------------------------- the palette (OKLCH, as the mockups)
struct Pal { COLORREF page, page_top, shell, raised, line_strong, accent, accent_hi, accent2, rim, soft_shell, soft_page,
             text = RGB(233, 233, 233), text2 = RGB(180, 180, 180), dim = RGB(147, 147, 147); } P;
void oklch_of(COLORREF c, double& L, double& C, double& H) {
  auto lin = [](double v) { v /= 255.0; return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
  const double r = lin(GetRValue(c)), g = lin(GetGValue(c)), b = lin(GetBValue(c));
  const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b), m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b), s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
  L = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
  const double A = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, B = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
  C = std::hypot(A, B); H = std::atan2(B, A);
}
COLORREF from_oklch(double L, double C, double H) {
  const double A = C * std::cos(H), B = C * std::sin(H);
  const double l = std::pow(L + 0.3963377774 * A + 0.2158037573 * B, 3), m = std::pow(L - 0.1055613458 * A - 0.0638541728 * B, 3), s = std::pow(L - 0.0894841775 * A - 1.2914855480 * B, 3);
  auto gam = [](double v) { v = std::clamp(v, 0.0, 1.0); return (int)std::lround(255.0 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055)); };
  return RGB(gam(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s), gam(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s), gam(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s));
}
COLORREF mix(COLORREF a, COLORREF b, double t) {
  return RGB((int)std::lround(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t), (int)std::lround(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t), (int)std::lround(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
void palette() {
  double L, C, H; oklch_of(g_theme, L, C, H);
  const double pc = std::min(C * 0.38, 0.05), La = std::max(L, 0.62);
  P.page = from_oklch(0.277, pc, H); P.page_top = from_oklch(0.32, pc * 1.2, H); P.shell = from_oklch(0.245, pc, H);
  P.raised = from_oklch(0.325, pc + 0.006, H); P.line_strong = from_oklch(0.42, pc + 0.01, H);
  P.accent = from_oklch(La, C, H); P.accent_hi = from_oklch(std::min(La + 0.06, 0.8), C, H);
  P.accent2 = from_oklch(std::max(L - 0.15, 0.3), C * 0.77, H); P.rim = from_oklch(std::min(La + 0.12, 0.86), C * 0.8, H);
  if (edition == 1 && g_theme == RGB(186,88,205)) {
    P.page = P.page_top = RGB(50,32,53); P.shell = RGB(43,27,46);
    P.raised = RGB(68,49,71); P.line_strong = RGB(89,66,92);
    P.accent = RGB(186,88,205); P.accent_hi = RGB(221,133,237);
    P.accent2 = RGB(137,61,151); P.rim = RGB(226,158,235);
  } else if (edition == 2 && g_theme == RGB(71,175,185)) {
    P.page_top = RGB(23,31,43); P.page = RGB(19,25,34); P.shell = RGB(13,18,26);
    P.raised = RGB(34,45,59); P.line_strong = RGB(57,73,91);
    P.accent = RGB(71,175,185); P.accent_hi = RGB(103,207,210);
    P.accent2 = RGB(31,96,122); P.rim = RGB(131,222,234);
  }
  P.soft_shell = mix(P.shell, RGB(255, 255, 255), 0.07); P.soft_page = mix(P.page, RGB(255, 255, 255), 0.07);   // rgba(255,255,255,.07)
}

// ---------------------------------------------------------------- drawing
HFONT g_f13 = nullptr, g_f12 = nullptr, g_f13b = nullptr, g_f15 = nullptr, g_f30 = nullptr, g_f11 = nullptr, g_f11b = nullptr; int g_font_dpi = 0;
HFONT g_chat_name = nullptr;
HFONT font(double px, int weight, const wchar_t* face = L"Segoe UI") { LOGFONTW lf{}; lf.lfHeight = -X(px); lf.lfWeight = weight; lf.lfQuality = CLEARTYPE_QUALITY; wcscpy_s(lf.lfFaceName, face); return CreateFontIndirectW(&lf); }
void fonts() {
  if (g_font_dpi == dpi()) return;
  for (HFONT f : {g_f13, g_f12, g_f13b, g_f15, g_f30, g_f11, g_f11b, g_chat_name}) if (f) DeleteObject(f);
  g_font_dpi = dpi();
  g_f13 = font(13, FW_NORMAL); g_f12 = font(12, FW_NORMAL); g_f13b = font(13, FW_SEMIBOLD); g_f15 = font(15, FW_NORMAL);
  g_f30 = font(30, FW_NORMAL); g_f11 = font(11.5, FW_NORMAL); g_f11b = font(11, FW_SEMIBOLD);
  g_chat_name = font(13, FW_BOLD, L"Georgia");
  for (HWND e : {g_code, g_search, g_live_search, g_dm_edit, g_pub_edit}) if (e) SendMessageW(e, WM_SETFONT, (WPARAM)g_f13, FALSE);   // never a deleted font
}
Gdiplus::Color gc(COLORREF c, int a = 255) { return Gdiplus::Color((BYTE)a, GetRValue(c), GetGValue(c), GetBValue(c)); }
void round_path(Gdiplus::GraphicsPath& p, double x, double y, double w, double h, double r) {
  const float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h, d = (float)std::min({r * 2, w, h});
  if (d <= 0) { p.AddRectangle(Gdiplus::RectF(fx, fy, fw, fh)); return; }
  p.AddArc(fx, fy, d, d, 180, 90); p.AddArc(fx + fw - d, fy, d, d, 270, 90);
  p.AddArc(fx + fw - d, fy + fh - d, d, d, 0, 90); p.AddArc(fx, fy + fh - d, d, d, 90, 90); p.CloseFigure();
}
// A rounded box in mockup coordinates: filled, outlined (1 px inside its edge, as a CSS border), or both.
void box(HDC dc, double x, double y, double w, double h, double r, const COLORREF* fillc, const COLORREF* border) {
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  const double k = dpi() / 96.0;
  if (fillc) { Gdiplus::GraphicsPath p; round_path(p, x * k, y * k, w * k, h * k, r * k); Gdiplus::SolidBrush b(gc(*fillc)); g.FillPath(&b, &p); }
  if (border) { Gdiplus::GraphicsPath p; const double t = k; round_path(p, x * k + t / 2, y * k + t / 2, w * k - t, h * k - t, std::max(0.0, r * k - t / 2));
    Gdiplus::Pen pen(gc(*border), (float)t); g.DrawPath(&pen, &p); }
}
void fill_box(HDC dc, double x, double y, double w, double h, double r, COLORREF c) { box(dc, x, y, w, h, r, &c, nullptr); }
void line_box(HDC dc, double x, double y, double w, double h, double r, COLORREF c) { box(dc, x, y, w, h, r, nullptr, &c); }
void hline(HDC dc, double x, double y, double w, COLORREF c) { RECT r = RECT{X(x), X(y), X(x + w), X(y) + std::max(1, X(1))}; HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
void dot(HDC dc, double cx, double cy, double d, COLORREF c) {
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  const double k = dpi() / 96.0; Gdiplus::SolidBrush b(gc(c)); g.FillEllipse(&b, (float)((cx - d / 2) * k), (float)((cy - d / 2) * k), (float)(d * k), (float)(d * k));
}
// The mockup's filled icons (24x24 outlines) at a size, in mockup coordinates.
void icon(HDC dc, int id, double x, double y, double px, COLORREF c) {
  if (id < 0 || id >= I_COUNT) return;
  const float* v = kIcons[id]; const double k = dpi() / 96.0, s = px * k / 24.0, ox = x * k, oy = y * k;
  Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);
  int i = 0; const int subs = (int)v[i++];
  for (int n = 0; n < subs; ++n) {
    const int segs = (int)v[i++]; Gdiplus::PointF at((float)(ox + v[i] * s), (float)(oy + v[i + 1] * s)); i += 2;
    path.StartFigure();
    for (int q = 0; q < segs; ++q, i += 6) {
      const Gdiplus::PointF c1((float)(ox + v[i] * s), (float)(oy + v[i + 1] * s)), c2((float)(ox + v[i + 2] * s), (float)(oy + v[i + 3] * s)), to((float)(ox + v[i + 4] * s), (float)(oy + v[i + 5] * s));
      path.AddBezier(at, c1, c2, to); at = to;
    }
    path.CloseFigure();
  }
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::SolidBrush b(gc(c)); g.FillPath(&b, &path);
}
// Plain text from its top-left, as the mockup's text boxes (line height 1.33 of the size). Returns its width.
// The skin's fixed text in the player's language (player report 11-26: it stayed English). Drawing and measuring
// both translate, so layout measures the words it draws; text with no translation comes back unchanged.
std::wstring L10(const std::wstring& s) { return launcher::lang::txw(s); }
// A translated sentence with one {} filled in (a name, a count), so a language can put it where it reads right.
std::wstring fill(const wchar_t* english, const std::wstring& a) {
  std::wstring s = L10(english); const size_t p = s.find(L"{}"); if (p != std::wstring::npos) s.replace(p, 2, a); return s;
}
int text_w(HDC dc, HFONT f, const std::wstring& s0) { const std::wstring s = L10(s0); HGDIOBJ o = SelectObject(dc, f); SIZE z{}; GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z); SelectObject(dc, o); return z.cx; }
int tx(HDC dc, const std::wstring& s0, double x, double y, HFONT f, COLORREF c, double maxw = 0, UINT align = DT_LEFT) {
  const std::wstring s = L10(s0);
  const int w = text_w(dc, f, s);
  RECT r{X(x), X(y), maxw > 0 ? X(x + maxw) : X(x) + w + 2, X(y) + X(40)};
  HGDIOBJ o = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
  DrawTextW(dc, s.c_str(), -1, &r, align | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS); SelectObject(dc, o);
  return w;
}
// Melee's font at the mockup's size n (its cell is 0.78 n), from the cell's top-left; else a bold system font.
int cell_of(double n) { return std::max(6, X(n * 0.78)); }
int mw(HDC dc, const std::wstring& s0, double n) {
  const std::wstring s = L10(s0);
  const int w = launcher::melee_look::width_cell(s, cell_of(n)); if (w >= 0) return w;
  HFONT f = font(n * 0.62, FW_SEMIBOLD); const int v = text_w(dc, f, s); DeleteObject(f); return v;
}
void mt(HDC dc, const std::wstring& s0, double x, double y, double n, COLORREF c, double maxw = 0, double skew = 0, UINT align = DT_LEFT) {
  const std::wstring s = L10(s0);
  // Too long for its room: the text gets smaller (down to 60%, centred where it was) before it is ever cut short.
  if (maxw > 0 && mw(dc, s, n) > X(maxw)) {
    double k = n; const double floor_n = n * 0.6;
    while (k - 0.5 >= floor_n && mw(dc, s, k) > X(maxw)) k -= 0.5;
    y += (n - k) * 0.78 / 2; n = k;
  }
  const int cell = cell_of(n);
  RECT r{X(x), X(y), maxw > 0 ? X(x + maxw) : X(x) + mw(dc, s, n) + X(2), X(y) + cell};
  if (launcher::melee_look::text_cell(dc, s, r, cell, c, align | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS, skew)) return;
  HFONT f = font(n * 0.62, FW_SEMIBOLD); HGDIOBJ o = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
  DrawTextW(dc, s.c_str(), -1, &r, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS); SelectObject(dc, o); DeleteObject(f);
}
void hit(RECT r, int act, int arg = 0) { g_hits.push_back({r, act, arg}); }
bool is_hot(int act, int arg) { return g_hot >= 0 && g_hot_act == act && g_hot_arg == arg; }   // any order: the list is rebuilt while painting
// The press (owner 11-30: every button goes down when pressed, lifelike): the pressed item's pixels sink and
// darken in 60 ms, stay down while the button is held, and spring back in 140 ms after it is let go.
constexpr UINT_PTR kPressTimer = 8;
bool g_press_script = false;   // a test script's held press (no real button is down)
int g_press_act = -1, g_press_arg = 0; bool g_press_held = false;
ULONGLONG g_press_t0 = 0, g_release_t0 = 0; double g_release_from = 0;
double press_depth() {
  if (g_press_act < 0) return 0;
  const ULONGLONG now = GetTickCount64();
  if (g_press_held) return std::min(1.0, (now - g_press_t0) / 60.0);
  const double k = (now - g_release_t0) / 140.0;
  if (k >= 1) return 0;
  const double e = 1 - (1 - k) * (1 - k);   // ease out
  return g_release_from * (1 - e);
}
void press_release() {
  if (g_press_act < 0 || !g_press_held) return;
  g_release_from = std::min(1.0, (GetTickCount64() - g_press_t0) / 60.0);
  if (g_release_from < 0.6) g_release_from = 0.6;   // a quick click still shows
  g_press_held = false; g_release_t0 = GetTickCount64();
}
// Applied last, on the finished frame: the item's own rectangle moves down and darkens.
void press_effect(HDC dc) {
  const double d = press_depth();
  if (d <= 0) { if (g_press_act >= 0 && !g_press_held) g_press_act = -1; return; }
  SetTimer(g_window, kPressTimer, 15, nullptr);
  const Hit* h = nullptr;
  for (const auto& x : g_hits) if (x.act == g_press_act && x.arg == g_press_arg) h = &x;
  if (!h) return;
  // Areas, not buttons (owner 12-04: the whole window flashed black and shook when a click closed the player menu):
  // the menu's click-anywhere, the chat windows and their headers never press down.
  if (h->act == A_PMENU_CLOSE || h->act == A_PMENU_KEEP || h->act == A_DM_FOCUS || h->act == A_DM_DRAG || h->act == A_SPLIT || h->act == A_CR_KEEP || h->act == A_DM_PICK_KEEP || h->act == A_CHAT_RAIL_KEEP ||
      h->act == A_PLAYER_MENU) return;   // a player's row (owner 12-04: its background flashed black) opens a menu, never presses
  const RECT r = h->r; const int w = r.right - r.left, ht = r.bottom - r.top;
  // Owner 12-14 ("whenever I click onto the launcher it flashes black and looks glitchy"): only button-sized things press;
  // a panel, a list or the chat feed under a click never darkens and shifts.
  if (w <= 0 || ht <= 2 || w > X(420) || ht > X(110)) return;
  const int s = std::max(0, (int)std::lround(2.0 * d * g_fit_dpi / 96));
  if (s > 0) {
    BitBlt(dc, r.left, r.top + s, w, ht - s, dc, r.left, r.top, SRCCOPY);
    if (r.top > 0) StretchBlt(dc, r.left, r.top, w, s, dc, r.left, r.top - 1, w, 1, SRCCOPY);
  }
  // Owner 12-14 ("clicking Online and Friends still has an extremely ugly black ground"): no dark overlay, only the sink.
}
// The framed accent button (Melee's frame, the accent gradient), label centered in Melee's font.
COLORREF darker(COLORREF c, double k) { return RGB((int)(GetRValue(c) * k), (int)(GetGValue(c) * k), (int)(GetBValue(c) * k)); }
// dark: a game is starting or running (as the Game page's PLAY greys out): drawn dim and not clickable.
ULONGLONG glow_start = 0;
constexpr UINT_PTR kGlowTimer = 0x47C;
RECT g_glow_rect{};   // the glow's pixels: its timer repaints only them
void room_glow(HDC dc,double x,double y,double w,double h) {
  { RECT r = R(x - 24, y - 24, w + 48, h + 48); if (IsRectEmpty(&g_glow_rect)) g_glow_rect = r; else UnionRect(&g_glow_rect, &g_glow_rect, &r); }
  if (!glow_start) {
    BOOL motion = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&motion,0);
    glow_start = motion ? GetTickCount64() : 1;
    if (motion) SetTimer(g_window,kGlowTimer,33,nullptr);
  }
  // Brawl Online public_rooms.module.css createGlow, 3.6 s with two peaks.
  double t = std::min(4., (GetTickCount64()-glow_start)/900.);
  double q = (1-std::cos(3.14159265*t))*.5;
  double strength = t<3 ? .25+.30*q : .45+.10*q;
  double radius = t<3 ? 5+13*q : 12+6*q;
  double k = dpi()/96.;
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  for(int i=(int)radius;i>=1;--i) {
    double a = 1-i/radius;
    Gdiplus::GraphicsPath path;
    round_path(path,(x-i)*k,(y-i)*k,(w+2*i)*k,(h+2*i)*k,(9+i)*k);
    Gdiplus::Pen pen(Gdiplus::Color((BYTE)(255*(i==1 ? (t<3?.55+.35*q:.90) : strength*a*a)),255,214,64),
       (float)(k*(i==1 ? (t<3?1+q:2) : 1.25)));
    g.DrawPath(&pen,&path);
  }
}
void frame_button(HDC dc, double x, double y, double w, double h, const std::wstring& label, double n, int act, int arg = 0, bool dark = false) {
  const RECT r = R(x, y, w, h); if (!dark) hit(r, act, arg); const bool hot = !dark && is_hot(act, arg);
  // Create room is the same blue button as every other (owner 12-12: its gold glow looked off).
  const COLORREF top = dark ? darker(P.accent, 0.45) : hot ? P.accent_hi : P.accent, bot = dark ? darker(P.accent2, 0.45) : P.accent2;
  if (!launcher::melee_look::button(dc, r, top, bot, dark ? darker(P.rim, 0.6) : P.rim, true, true)) fill_box(dc, x, y, w, h, 6, top);
  mt(dc, label, x, y + (h - n * 0.78) / 2, n, dark ? RGB(150, 150, 160) : RGB(255, 255, 255), w, 0, DT_CENTER);
}
// The outlined small button (.obtn): Join in the accent, Watch with an eye.
void outline_button(HDC dc, double x, double y, double w, double h, const std::wstring& label, bool accent, bool eye, int act, int arg) {
  const RECT r = R(x, y, w, h); hit(r, act, arg);
  if (is_hot(act, arg)) fill_box(dc, x, y, w, h, 6, P.raised);
  line_box(dc, x, y, w, h, 6, accent ? P.accent : P.line_strong);
  const COLORREF c = accent ? P.accent : P.text; const double tw = text_w(dc, g_f13, label) * 96.0 / dpi();
  const double cw = (eye ? 14 + 5 : 0) + tw, cx = x + (w - cw) / 2;
  if (eye) icon(dc, I_EYE, cx, y + (h - 14) / 2, 14, c);
  tx(dc, label, cx + (eye ? 19 : 0), y + (h - 17) / 2, g_f13, c);
}
// A player's picture: their main's stock icon, else their profile picture, else a plain avatar.
void avatar(HDC dc, int main, double x, double y, double px, const std::string& pic = std::string(), const std::wstring& name = std::wstring()) {
  if (main >= 0) { launcher::yglobby::draw_stock(dc, main, X(x), X(y), X(px)); return; }
  if (launcher::yglobby::draw_avatar(dc, pic, X(x), X(y), X(px))) return;
  if (!name.empty()) { launcher::yglobby::draw_stock(dc, -1, X(x), X(y), X(px), name); return; }   // the name's letter (owner 11-30)
  dot(dc, x + px / 2, y + px / 2, px, P.raised);
  icon(dc, I_PERSON, x + px * 0.2, y + px * 0.2, px * 0.6, P.dim);
}
const COLORREF kOk = RGB(0x74, 0xC2, 0x7A), kAmber = RGB(0xD9, 0xA4, 0x41), kLiveRed = RGB(0xE5, 0x53, 0x4B);
const COLORREF kTier[6] = {RGB(0xD9, 0x90, 0x63), RGB(0xC9, 0xD2, 0xDC), RGB(0xF0, 0xC2, 0x4A), RGB(0x5F, 0xD8, 0xC8), RGB(0x77, 0xBA, 0xF2), RGB(0xFF, 0xC8, 0x57)};
const wchar_t* kTierName[6] = {L"Bronze", L"Silver", L"Gold", L"Platinum", L"Diamond", L"Challenger"};
const wchar_t* kBuild[4] = {L"", L"Akaneia 1.0.1", L"ACE 2.0.1", L"20XX Melee 1.03"};
const COLORREF kBuildCol[4] = {0, RGB(255, 179, 168), RGB(168, 212, 255), RGB(214, 190, 255)};
const wchar_t kDot[] = L" \u00B7 ";

// ---------------------------------------------------------------- the sidebar (216 px)
void toast(const std::wstring& s);
void sidebar(HDC dc, const launcher::yglobby::Data& d, int H, double sw = 216) {
  const double o = sw - 216;   // narrower beside a launcher page
  { RECT r{0, 0, X(sw), H}; HBRUSH b = CreateSolidBrush(P.shell); FillRect(dc, &r, b); DeleteObject(b);
    RECT e{X(sw - 1), 0, X(sw), H}; b = CreateSolidBrush(P.soft_shell); FillRect(dc, &e, b); DeleteObject(b); }
  mt(dc, L"Melee Unlocked", 22, 17, 25, RGB(242, 242, 242));
  const double height = H * 96.0 / dpi();
  const double start = height < 530 ? 43 : 52.5;
  // The Beta switch and Stage Builder's "Opponent stages" switch sit under the pages, 42 each.
  const double beta_h = (g_beta_toggle ? 42 : 0) + (g_sb_downloads_toggle ? 42 : 0);
  // Reserve the account and footer first. The four secondary rows use 90% spacing.
  const double step = std::min(40., (height - 94 - start - beta_h - 10) / 9.6);
  const int icons[6] = {I_PLAY, I_EYE, I_RULES, I_FILM, I_MODS, I_BUILD};
  const wchar_t* names[6] = {L"Play", L"Spectate", L"Game", L"Replays", L"Mods", L"Build"};
  for (int i = 0; i < 6; ++i) {
    const double y = start + step * i; const RECT r = R(12, y, 191 + o, step);
    const bool sel = g_compact ? i == g_compact_nav : (i == 0 && g_page == 0) || (i == 1 && g_page == 1);
    if (sel) { fill_box(dc, 12, y, 191 + o, step, 7, P.raised); launcher::melee_look::button(dc, r, P.raised, P.raised, P.accent, true); }
    else if (is_hot(A_NAV, i)) fill_box(dc, 12, y, 191 + o, step, 7, P.raised);
    hit(r, A_NAV, i);
    icon(dc, icons[i], 24, y + step/2 - 10, 20, sel ? RGB(255, 255, 255) : P.text2);
    mt(dc, names[i], 56, y + step/2 - 8.2, 21, sel ? RGB(255, 255, 255) : RGB(201, 201, 201), 120 + o);
    if (i == 1 && d.known && !d.live.empty()) tx(dc, std::to_wstring(d.live.size()), 150 + o, y + step/2 - 8, g_f12, P.dim, 41, DT_RIGHT);
  }
  // Owner 12-13: the pages, then Leaderboard and Friends, then the lobby Beta and Opponent stages switches under them.
  const double after_pages = start + step * 6;
  const double tools_y = after_pages;   // owner 12-15: one list with the pages, no gap that set them apart
  const double row = step;   // owner 12-14: Leaderboard and Friends the same size and look as the pages above them
  // Match history moved to the Replays page (owner 12-12: one place for what you played).
  // Rulesets is hidden until it is finished (owner 12-12: it only opened Create room).
  const wchar_t* links[]={L"Leaderboard",L"Friends"};
  const int acts[]={10,7}, art[]={I_PERSON,I_FRIEND};
  for(int i=0;i<2;i++) {
    const double y=tools_y+row*i;
    if(is_hot(A_TOOL,acts[i])) fill_box(dc,12,y,191+o,row,7,P.raised);
    icon(dc,art[i],24,y+row/2-10,20,P.text2);
    mt(dc,links[i],56,y+row/2-8.2,21,RGB(201,201,201),120+o);
    hit(R(12,y,191+o,row),A_TOOL,acts[i]);
    if (i == 1) {   // Owner 12-14: a red bubble with the friend requests and unread messages waiting (as Discord)
      int waiting = 0;
      for (const auto* list : {&d.players, &d.offline_friends}) for (const auto& q : *list) waiting += q.link == launcher::friend_reply::Incoming;
      for (const auto& c : launcher::yglobby::dm_chats()) waiting += c.unread;
      if (waiting > 0) {
        const std::wstring n = waiting > 99 ? L"99+" : std::to_wstring(waiting);
        const double bw = std::max(20.0, text_w(dc, g_f11b, n) * 96.0 / dpi() + 12), bx = 12 + 191 + o - bw - 10, by = y + row / 2 - 10;
        fill_box(dc, bx, by, bw, 20, 10, RGB(0xF2, 0x3F, 0x43));
        tx(dc, n, bx, by + 3, g_f11b, RGB(255, 255, 255), bw, DT_CENTER);
      }
    }
  }
  {   // A new friend request or message: said once, at the bottom of the window; a new message opens its chat window
    static std::set<std::wstring> seen_requests; static std::map<std::string, int> seen_unread; static bool primed = false;
    std::vector<std::wstring> fresh;
    for (const auto* list : {&d.players, &d.offline_friends}) for (const auto& q : *list)
      if (q.link == launcher::friend_reply::Incoming && seen_requests.insert(q.code).second && primed) fresh.push_back(L"New friend request from " + q.name);
    for (const auto& c : launcher::yglobby::dm_chats()) {
      int& was = seen_unread[c.user];
      if (c.unread > was && primed) {
        fresh.push_back(L"New message from " + (c.name.empty() ? std::wstring(c.user.begin(), c.user.end()) : c.name));
        if (!c.expanded && !launcher::yglobby::game_running()) launcher::yglobby::dm_toggle(c.user);
      }
      was = c.unread;
    }
    if (d.known) primed = true;   // the requests already waiting at start are counted by the bubble, not announced
    if (!fresh.empty()) toast(fresh.size() == 1 ? fresh[0] : fresh[0] + L" (+" + std::to_wstring(fresh.size() - 1) + L" more)");
  }
  const double switches_y = tools_y + row * 2 + 10;   // under Leaderboard and Friends
  if (g_beta_toggle) frame_button(dc, 12, switches_y, 191 + o, 34, g_beta ? L"Leave the lobby Beta" : L"Try the lobby Beta", 16, A_BETA);
  if (g_sb_downloads_toggle)   // Stage Builder's "Opponent stages" switch, under the Beta's
    frame_button(dc, 12, switches_y + (g_beta_toggle ? 42 : 0), 191 + o, 34,
                 g_sb_downloads ? L"Opponent stages: On" : L"Opponent stages: Off", 16, A_SB_DOWNLOADS);
  // you, then the tools row
  const double my = (H * 96.0 / dpi()) - 88.5;   // 622.5 in a 711 px window
  // Bailey between the pages and your card, whole, centred in that space (as on the Classic rail)
  if (g_art && g_art_w > 0 && g_art_h > 0) {
    const double top = tools_y + 4 * row, bottom = my - 10, bw = 191 + o - 16, bh = bottom - 14 - top;   // she fits between the pages and the card
    if (bh >= 56) {   // too little room (a short page): no Bailey rather than over the pages
      const double k = std::min(bw / g_art_w, bh / g_art_h) * dpi() / 96.0, k2 = std::min(k, 1.0);   // never larger than the picture as loaded (it would blur)
      const int dw = (int)std::lround(g_art_w * k2), dh = (int)std::lround(g_art_h * k2);
      const int dx = X(12 + (191 + o) / 2) - dw / 2, dy = X(bottom - 14) - dh;   // low, just above the card, as on the Classic rail
      // Smoothly scaled (bicubic): AlphaBlend scales by nearest pixels, which made her blocky when smaller.
      DIBSECTION ds{};
      if (GetObjectW(g_art, sizeof ds, &ds) == sizeof ds && ds.dsBm.bmBits && ds.dsBm.bmBitsPixel == 32) {
        BYTE* scan0 = (BYTE*)ds.dsBm.bmBits; INT stride = ds.dsBm.bmWidthBytes;
        // the launcher makes her bitmap top row first
        Gdiplus::Bitmap pic(g_art_w, g_art_h, stride, PixelFormat32bppPARGB, scan0);
        Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(&pic, Gdiplus::Rect(dx, dy, dw, dh), 0, 0, g_art_w, g_art_h, Gdiplus::UnitPixel);
      } else {
        HDC md = CreateCompatibleDC(dc); HGDIOBJ old = SelectObject(md, g_art);
        const BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA}; AlphaBlend(dc, dx, dy, dw, dh, md, 0, 0, g_art_w, g_art_h, bf);
        SelectObject(md, old); DeleteDC(md);
      }
      hit(RECT{dx, dy, dx + dw, dy + dh}, A_RAIL_ART);
    }
  }
  fill_box(dc, 12, my, 191 + o, 50.5, 9, P.raised);
  if (!d.me_known && launcher::yglobby::me_pending()) {
    icon(dc, I_PEOPLE, 22, my + 12, 26, P.dim);
    mt(dc, L"Loading...", 61, my + 10.9, 19, RGB(255, 255, 255), 96 + o);
    tx(dc, L"your YouGame account", 61, my + 26.5, g_f12, P.dim, 110 + o);
  } else if (d.me_known) {
    hit(R(12, my, 191 + o, 50.5), A_ME);   // the card: your YouGame page; the picture on it: your mains
    avatar(dc, d.me.main, 22, my + 10.2, 30, d.me.avatar, d.me.name); hit(R(22, my + 10.2, 30, 30), A_MY_MAIN);
    mt(dc, d.me.name, 61, d.me.code.empty() ? my + (50.5 - 20 * 0.78) / 2 : my + 10.9, 20, RGB(255, 255, 255), 96 + o);
    tx(dc, d.me.code, 61, my + 26.5, g_f12, P.dim, 96 + o);
    launcher::yglobby::draw_tier_badge(dc, launcher::yglobby::my_tier(d), X(163 + o), X(my + 10.2), X(30));
  } else {   // signed out: sign in by code (the code shows here while YouGame waits for it)
    std::wstring text; const auto cs = launcher::yglobby::code_sign_in(&text);
    icon(dc, I_PEOPLE, 22, my + 12, 26, P.dim);
    if (cs == launcher::yglobby::CodeSignIn::kWaiting && !text.empty()) {
      mt(dc, text, 61, my + 10.9, 19, RGB(255, 255, 255), 120 + o);
      tx(dc, L"at yougame.co/link", 61, my + 26.5, g_f12, P.dim, 130 + o);
    } else if (cs == launcher::yglobby::CodeSignIn::kStarting) {
      mt(dc, L"Sign in", 61, my + 10.9, 19, RGB(255, 255, 255), 120 + o);
      tx(dc, L"Getting a code...", 61, my + 26.5, g_f12, P.dim, 130 + o);
    } else {
      mt(dc, L"Sign in", 61, my + 10.9, 19, RGB(255, 255, 255), 120 + o);
      tx(dc, cs == launcher::yglobby::CodeSignIn::kFailed && !text.empty() ? text : std::wstring(L"with a YouGame code"), 61, my + 26.5, g_f12, cs == launcher::yglobby::CodeSignIn::kFailed ? kAmber : P.dim, 130 + o);
    }
    hit(R(12, my, 191 + o, 50.5), A_SIGN_IN);
  }
  const int tools[5] = {I_GEAR, I_PALETTE, I_BUG, I_DISCORD, I_GEAR}; double tx_[5];   // the language is in the Look menu (owner 11-30)
  for (int i = 0; i < 5; ++i) tx_[i] = 12 + (i + 0.5) * (191 + o) / 5 - 9;   // spaced around, as the mockup's row
  for (int i = 0; i < 5; ++i) {
    const double ty = my + 60.5;
    if (is_hot(A_TOOL, i)) fill_box(dc, tx_[i] - 7, ty - 5, 32, 28, 6, P.raised);
    if(i==4) {
      Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.TranslateTransform((float)X(tx_[i]),(float)X(ty)); g.ScaleTransform(dpi()/96.f,dpi()/96.f);
      Gdiplus::Pen pen(gc(mute_chat?P.accent:P.text2),1.6f);
      g.DrawArc(&pen,4,3,10,11,180,180); g.DrawLine(&pen,4,8,2,14); g.DrawLine(&pen,14,8,16,14);
      g.DrawLine(&pen,2,14,16,14); g.DrawLine(&pen,8,16,10,16); g.DrawLine(&pen,9,1,9,3);
      if(mute_chat) g.DrawLine(&pen,1,1,17,17);
      else for(const auto& c:launcher::yglobby::dm_chats()) if(c.unread>0) {
        Gdiplus::SolidBrush alert(gc(kLiveRed)); g.FillEllipse(&alert,12,0,6,6); break;
      }
    } else icon(dc, tools[i], tx_[i], ty, 18, P.dim); hit(R(tx_[i] - 7, ty - 5, 32, 28), A_TOOL, i);
  }
}

bool g_pub_drawn = false;   // the public chat line was placed this paint
RECT g_card_rect{}, g_card_prev{};   // the player card shown on a name in the chat (owner 12-13)
void place_edit(HWND e, RECT r) {
  if (!e) return;
  if (RECT hit{}; (e == g_pub_edit || e == g_dm_edit) && IntersectRect(&hit, &g_card_prev, &r)) { if (IsWindowVisible(e)) ShowWindow(e, SW_HIDE); return; }
  RECT cur{}; GetWindowRect(e, &cur); MapWindowPoints(nullptr, g_window, (POINT*)&cur, 2);
  // Moved without an erase (owner 12-08: the rail's buttons flashed a black box): the box paints itself once where it lands.
  if (!EqualRect(&cur, &r)) { SetWindowPos(e, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS); InvalidateRect(e, nullptr, FALSE); }
  if (!IsWindowVisible(e)) ShowWindow(e, SW_SHOWNA);
}
std::wstring status_line(const wchar_t* what) {
  switch (launcher::yglobby::source_state()) {
    case 0: return fill(L"Loading {} from YouGame...", L10(what));
    case 3: return L10(L"Can't reach YouGame right now. Trying again shortly.");
    default: return fill(L"YouGame hasn't opened {} to the launcher yet. This fills in by itself once it does.", L10(what));
  }
}
// A thin thumb at a list's right edge, only when the list has more rows than fit.
void scrollbar(HDC dc, const Scroll& s, double x, double top, double h) {
  if (s.total <= s.fit || s.total <= 0 || h < 20) return;
  const double th = std::max(24.0, h * s.fit / s.total), ty = top + (h - th) * s.skip / std::max(1, s.total - s.fit);
  fill_box(dc, x, top, 4, h, 2, P.soft_shell);
  fill_box(dc, x, std::min(ty, top + h - th), 4, th, 2, P.dim);
}
// The wheel over a list: three rows a notch, never past its last row.
bool picker_wheel(POINT p, int delta);   // launcher_skin_beta.inl: the emoji picker scrolls
bool wheel(POINT p, int delta) {
  if (picker_wheel(p, delta)) return true;
  if (PtInRect(&g_pub_area, p)) {   // the public chat: 48 units a notch, never past the oldest line or below the newest
    const double before = g_pub_scroll;
    g_pub_scroll = std::clamp(g_pub_scroll + delta * 48.0 / WHEEL_DELTA, 0.0, std::max(0.0, g_pub_scroll_max));
    return g_pub_scroll != before;
  }
  for (Scroll* s : {&g_rail_scroll, &g_list_scroll}) if (PtInRect(&s->area, p)) {
    static int acc = 0; acc += delta;   // touchpads send small steps
    const int rows = acc * 3 / WHEEL_DELTA; acc -= rows * WHEEL_DELTA / 3;
    const int before = s->skip;
    s->skip = std::clamp(s->skip - rows, 0, std::max(0, s->total - s->fit));
    return s->skip != before;
  }
  return false;
}
void sparkline(HDC dc, const std::vector<int>& v, double x, double y, double w, double h, COLORREF c) {
  if (v.size() < 2) return;
  const int lo = *std::min_element(v.begin(), v.end()), hi = *std::max_element(v.begin(), v.end());
  const double k = dpi() / 96.0; std::vector<Gdiplus::PointF> pts;
  for (size_t i = 0; i < v.size(); ++i)
    pts.push_back(Gdiplus::PointF((float)((x + (double)i / (v.size() - 1) * w) * k), (float)((y + h - 2 - (double)(v[i] - lo) / std::max(1, hi - lo) * (h - 4)) * k)));
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::Pen pen(gc(c), (float)(1.6 * k)); pen.SetLineJoin(Gdiplus::LineJoinRound); g.DrawLines(&pen, pts.data(), (INT)pts.size());
}

std::function<bool()> g_play_has; std::function<std::wstring()> g_play_name; std::function<void(POINT)> g_play_open;   // set_play_menu
void beta_play_page(HDC dc, const launcher::yglobby::Data& d, double bottom);   // launcher_skin_beta.inl
double beta_party(HDC dc, const launcher::yglobby::Data& d, double x0, double y);
double beta_rail_chat_height();
// ---------------------------------------------------------------- the Play page (the page column starts at 216)
void play_page(HDC dc, const launcher::yglobby::Data& d, double bottom) {
  const bool busy = (g_cb.busy && g_cb.busy()) || launcher_test_busy();
  mt(dc, L"Play", 244, 24.1, 46, RGB(255, 255, 255), 0, 12);
  if (d.known) {
    const double tx0 = 244 + mw(dc, L"Play", 46) * 96.0 / dpi() + 14;
    dot(dc, tx0 + 3.5, 45, 7, kOk); tx(dc, fill(d.online == 1 ? L"{} player in-game" : L"{} players in-game", std::to_wstring(d.online)), tx0 + 13, 36.5, g_f13, P.text2);
  }
  // The main way in: Melee itself (every mode, online too, from its own menus), as big as the page's heading.
  // With a mod disc installed an arrow beside it picks what it starts, and the button says so ("Play Akaneia").
  {
    const bool arrow = g_play_has && g_play_has();
    const std::wstring disc = arrow && g_play_name ? g_play_name() : std::wstring();
    std::wstring name = disc, label = disc.empty() ? std::wstring(L"Play Melee") : fill(L"Play {}", name);
    const double most = 300;
    while (name.size() > 4 && mw(dc, label.c_str(), 26) * 96.0 / dpi() + 48 > most) { name.pop_back(); while (!name.empty() && name.back() == L' ') name.pop_back(); label = fill(L"Play {}", name + L"..."); }
    const double w = std::max(190.0, mw(dc, label.c_str(), 26) * 96.0 / dpi() + 48), side = arrow ? 40 : 0;
    frame_button(dc, page_right() - side - w, 20, w, 44, label, 26, A_PLAY_OFFLINE, 0, busy);
    if (arrow) {
      frame_button(dc, page_right() - 36, 20, 36, 44, L"", 26, A_PLAY_MENU, 0, busy);
      const double k = dpi() / 96.0, cx = (page_right() - 18) * k, cy = 42 * k;
      const Gdiplus::PointF tip[3] = {{(float)(cx - 6 * k), (float)(cy - 3 * k)}, {(float)(cx + 6 * k), (float)(cy - 3 * k)}, {(float)cx, (float)(cy + 4 * k)}};
      Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      Gdiplus::SolidBrush brush(gc(busy ? RGB(150, 150, 160) : RGB(255, 255, 255))); g.FillPolygon(&brush, tip, 3);
    }
  }
  // the queues and your rank
  fill_box(dc, 244, 80, page_right() - 244, 130, 10, P.raised);
  const wchar_t* q[3] = {L"Play unranked", L"Play ranked", L"Play 2v2"};
  // YouGame has not listed this release yet (it refuses its modes until it does): the way to the one it lists, in
  // place of the queue counts, which are not this release's (owner 11-29: "make the message clearer ... and a
  // rollback to previous version button").
  const launcher::yougame::Allowed listed = g_play_listed ? launcher::yougame::listed_older() : launcher::yougame::Allowed{};
  for (int i = 0; i < 3; ++i) {
    const double y = 92 + 37 * i;
    frame_button(dc, 264, y, 190, 32, q[i], 21, A_QUEUE, i, busy);
    if (d.known && listed.version.empty()) { icon(dc, i == 2 ? I_FRIEND : I_PEOPLE, 468, y + 8.5, 15, P.text2); tx(dc, fill(L"{} in queue", std::to_wstring(d.waiting[i])), 488, y + 7.5, g_f13, P.text2); }
  }
  if (!listed.version.empty()) {
    const std::wstring older(listed.version.begin(), listed.version.end());
    std::wstring ours; for (const char* c = MELEE_PORT_VERSION; *c; ++c) ours += (wchar_t)*c;
    tx(dc, fill(L"YouGame has not added {} yet.", ours), 468, 95, g_f13b, P.text, 250);
    tx(dc, fill(L"Its modes play on {} until it does.", older), 468, 115, g_f12, P.dim, 250);
    const std::wstring label = fill(L"Play YouGame on {}", older);
    const double bw = text_w(dc, g_f13, label) * 96.0 / dpi() + 28;
    outline_button(dc, 468, 145, bw, 32, label, true, false, A_PLAY_LISTED, 0);
  }
  {
    const int t = d.me_known ? launcher::yglobby::my_tier(d) : -1;
    std::wstring l1, l3; COLORREF c1 = P.text2; bool big = false;
    if (!d.me_known) { l1 = L"Not signed in"; l3 = L"Sign in on YouGame to see your rank"; }
    else if (t >= 0) {
      // YouGame's own label with its division ("Silver II") when it names this tier, as the YouGame page shows it.
      l1 = d.me_label.rfind(kTierName[t], 0) == 0 ? d.me_label : std::wstring(kTierName[t]); c1 = kTier[t]; big = true;
      if (d.me_matches >= 0) l3 = fill(d.me_matches == 1 ? L"{} ranked match" : L"{} ranked matches", std::to_wstring(d.me_matches));
      if (d.me_wins >= 0 && d.me_losses >= 0) l3 = fill(L"{} ranked sets", std::to_wstring(d.me_matches)) + kDot + std::to_wstring(d.me_wins) + L"W-" + std::to_wstring(d.me_losses) + L"L";
    } else { l1 = L"Unranked"; l3 = d.me_label.empty() ? L"Play ranked to place" : d.me_label; }
    const bool spark = big && d.me_history.size() >= 2;
    const double tw = std::max({140.0, text_w(dc, g_f15, l1) * 96.0 / dpi(), text_w(dc, g_f12, l3) * 96.0 / dpi()});
    const double h = big ? (spark ? 101.5 : 72) : 40, top = 80 + (130 - std::max(76.0, h)) / 2 + std::max(0.0, (76 - h) / 2);
    // Owner 12-14 ("big empty space to the right of the rank"): at the card's own right edge, which follows the window.
    const double bx = page_right() - 16 - tw - 16 - 76, by = 80 + (130 - 76) / 2.0;
    launcher::yglobby::draw_tier_badge(dc, t, X(bx), X(by), X(76));
    const double x = bx + 92;
    tx(dc, l1, x, top, g_f15, c1);
    if (big) { tx(dc, std::to_wstring(d.me.rating), x, top + 17, g_f30, P.text); if (!l3.empty()) tx(dc, l3, x, top + 54.5, g_f12, P.dim, tw); }
    else tx(dc, l3, x, top + 24, g_f12, P.dim, tw);
    if (spark) sparkline(dc, d.me_history, x, top + 76.5, 140, 22, c1);
  }
  if (g_beta) { beta_play_page(dc, d, bottom); return; }   // the lobby beta: RS7's rooms and chat
  // Public rooms
  const double rt = 226, rb = bottom - (g_cb.status ? 50 : 18);   // room for the status line
  line_box(dc, 244, rt, 720, rb - rt, 10, P.line_strong);
  mt(dc, L"Public rooms", 261, 247, 23, RGB(255, 255, 255));
  // In a room (made here or joined): the button leaves it, so a host can always close their room (owner 11-27: a
  // friend's room stayed listed with no way out of it short of closing the launcher).
  // in a room: one held or still opening; a room that failed to open (offline, refused) is not one (12-13 offline test)
  const bool in_room = [] { const auto r = launcher::room::current(); return !r.code.empty() && (r.connected || r.error.empty()); }();
  const wchar_t* room_label = in_room ? L"Leave room" : L"Create room";
  const double cw = mw(dc, room_label, 20) * 96.0 / dpi() + 32, cx = 947 - cw;
  frame_button(dc, cx, 239, cw, 34, room_label, 20, in_room ? A_LEAVE_ROOM : A_CREATE);
  const double kx = cx - 10 - 200;
  line_box(dc, kx, 239, 200, 34, 7, P.line_strong);
  { const double jw = text_w(dc, g_f13b, L"Join") * 96.0 / dpi() + 20, jx = kx + 200 - 5 - jw; const RECT j = R(jx, 243, jw, 26); hit(j, A_JOIN_CODE);
    if (is_hot(A_JOIN_CODE, 0)) fill_box(dc, jx, 243, jw, 26, 5, P.raised);
    tx(dc, L"Join", jx + 10, 247.5, g_f13b, P.accent);
    place_edit(g_code, RECT{X(kx + 11), X(248), X(jx - 4), X(248) + X(17)}); }
  { const double sw = text_w(dc, g_f13, L"Standard") * 96.0 / dpi(), sx = kx - 10 - sw;
    tx(dc, L"Standard", sx, 247.5, g_f13, P.text2); icon(dc, I_RULES, sx - 5 - 17, 247.5, 17, P.text2); }
  hline(dc, 245, 285, 718, P.soft_page);
  double y = 286;
  // Your room in the game, on top (owner 12-01: "the same lobby in the launcher with them invited, the same info
  // both places"), drawn as a room row like every public one (owner 12-03: the three lines of small text "look so
  // much worse and not native like the public room"): who is in, name, host, mode and rules, count, state, Share.
  const auto lobby = launcher::yglobby::game_lobby();
  std::wstring own_code;
  if (lobby.active) {
    auto w = [](const std::string& v) {
      if (v.empty()) return std::wstring();
      const int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), nullptr, 0);
      if (n <= 0) return std::wstring(v.begin(), v.end());
      std::wstring out((size_t)n, L'\0');
      MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), out.data(), n);
      return out;
    };
    own_code = w(lobby.code);
    fill_box(dc, 246, y + 1, 716, 52, 6, P.raised);
    double ix = 261;
    for (const auto& m : lobby.members) { if (ix > 340) break; avatar(dc, -1, ix, y + 15.5, 22, std::string(), w(m.name)); ix += 24; }
    if (lobby.members.empty()) avatar(dc, -1, ix, y + 15.5, 22);
    mt(dc, lobby.name.empty() ? std::wstring(L"Your room") : w(lobby.name), 365, y + 10.8, 19, RGB(240, 240, 240), 380);
    double sx = 365; const double sy = y + 29.6;
    const std::wstring host = lobby.host.empty() ? own_code : w(lobby.host);
    sx += tx(dc, host, sx, sy, g_f12, P.dim) * 96.0 / dpi();
    sx += tx(dc, std::wstring(kDot) + L"Friends", sx, sy, g_f12, kOk) * 96.0 / dpi();
    const std::wstring mode = lobby.native_mode == "squad" || lobby.mode == "squad" ? L"Squad Strike"
                            : lobby.mode == "teams" ? L"Teams" : lobby.native_mode == "ffa" ? L"FFA" : L"1v1";
    sx += tx(dc, std::wstring(kDot) + mode, sx, sy, g_f12, P.dim) * 96.0 / dpi();
    std::wstring rules_text;
    const nlohmann::json rules = nlohmann::json::parse(lobby.rules, nullptr, false);
    if (rules.is_object()) {
      if (rules.value("mode", std::string()) == "time") rules_text = std::to_wstring(rules.value("minutes", 0)) + L" min";
      else if (rules.count("stocks")) rules_text = std::to_wstring(rules.value("stocks", 0)) + L" stocks";
      if (lobby.mode == "teams") rules_text += rules.value("friendlyFire", false) ? L", friendly fire" : L", no friendly fire";
    }
    if (!rules_text.empty()) { sx += tx(dc, kDot, sx, sy, g_f12, P.dim) * 96.0 / dpi(); icon(dc, I_RULES, sx, sy + 2, 11, P.dim); sx += 11 + tx(dc, L" " + rules_text, sx + 11, sy, g_f12, P.dim) * 96.0 / dpi(); }
    if (!lobby.inviting.empty()) tx(dc, std::wstring(kDot) + L"Inviting " + w(lobby.inviting), sx, sy, g_f12, P.dim, std::max(1.0, 740 - sx));
    const int players = (int)lobby.members.size();
    if (lobby.capacity > 0) tx(dc, std::to_wstring(players) + L"/" + std::to_wstring(lobby.capacity), 759, y + 18, g_f13, P.text2, 32, DT_RIGHT);
    tx(dc, lobby.in_match ? L"In game" : L"Waiting", 803, y + 18, g_f13, lobby.in_match ? kAmber : kOk);
    if (!own_code.empty()) outline_button(dc, 883, y + 11.5, 64, 30, L"Share", true, false, A_COPY_ROOM, 0);
    y += 54;
    hline(dc, 245, y - 1, 718, P.soft_page);
  }
  if (!d.known || d.rooms.empty()) {
    RECT r = R(264, y + 30, 680, 60); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring s = d.known ? L10(L"No public rooms right now. Create one!") : status_line(L"public rooms");
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
    return;
  }
  Scroll& s = g_list_scroll; s.area = R(244, 286, 720, rb - 286); s.total = (int)d.rooms.size(); s.skip = std::clamp(s.skip, 0, std::max(0, s.total - 1)); s.fit = 0;
  for (int i = s.skip; i < (int)d.rooms.size(); ++i) {
    const auto& r = d.rooms[i]; if (y + 54 > rb - 2) break;
    if (!own_code.empty() && r.code == own_code) { ++s.fit; continue; }   // your room is the row above
    ++s.fit;
    if (i > s.skip) hline(dc, 245, y - 1, 718, P.soft_page);
    double ix = 261; for (int m : r.members) { if (ix > 340) break; avatar(dc, m, ix, y + 15.5, 22); ix += 24; }
    if (r.members.empty())   // YouGame sent no member list: one person icon per player, the host's letter first
      for (int k = 0; k < std::max(1, r.players) && ix <= 340; ++k, ix += 24)
        avatar(dc, -1, ix, y + 15.5, 22, std::string(), k == 0 ? (r.host.empty() ? r.name : r.host) : std::wstring());
    mt(dc, r.name, 365, y + 10.8, 19, RGB(240, 240, 240), 380);
    // host \u00B7 build \u00B7 mode \u00B7 [rules] rules
    double sx = 365; const double sy = y + 29.6;
    sx += text_w(dc, g_f12, (r.host.empty() ? r.code : r.host)) * 96.0 / dpi(); tx(dc, r.host.empty() ? r.code : r.host, 365, sy, g_f12, P.dim);
    if (r.build > 0 && r.build < 4) { sx += tx(dc, kDot, sx, sy, g_f12, P.dim) * 96.0 / dpi(); sx += tx(dc, kBuild[r.build], sx, sy, g_f12, kBuildCol[r.build]) * 96.0 / dpi(); }
    sx += tx(dc, std::wstring(kDot) + (r.native_mode == L"squad" ? L"Squad Strike" : r.mode == 1 ? L"Teams" : r.mode == 2 ? L"FFA" : L"1v1"), sx, sy, g_f12, P.dim) * 96.0 / dpi();
    if (!r.rules.empty()) { sx += tx(dc, kDot, sx, sy, g_f12, P.dim) * 96.0 / dpi(); icon(dc, I_RULES, sx, sy + 2, 11, P.dim); tx(dc, L" " + r.rules, sx + 11, sy, g_f12, P.dim); }
    tx(dc, std::to_wstring(r.players) + L"/" + std::to_wstring(r.size), 759, y + 18, g_f13, P.text2, 32, DT_RIGHT);
    tx(dc, r.in_game ? L"In game" : L"Waiting", 803, y + 18, g_f13, r.in_game ? kAmber : kOk);
    if (r.in_game) outline_button(dc, 883, y + 11.5, 64, 30, L"Watch", false, true, A_ROOM, i);
    else if (r.players >= r.size) { line_box(dc, 883, y + 11.5, 64, 30, 6, P.line_strong); tx(dc, L"Full", 883, y + 18, g_f13, P.dim, 64, DT_CENTER); }
    else outline_button(dc, 883, y + 11.5, 64, 30, L"Join", true, false, A_ROOM, i);
    y += 54;
  }
  scrollbar(dc, s, 957, 290, rb - 290 - 6);
}

// ---------------------------------------------------------------- the status line (Play and Spectate)
// Accounts, mods, version and language, as the Classic Play page lists them: one quiet line under the page's box.
constexpr double kStatusFont = 16;   // the status line's one size (style A)
bool beta_dm_span(double* left, double* right);   // launcher_skin_beta.inl: the chat windows docked on the bottom edge
void status_line_bar(HDC dc, double bottom) {
  if (!g_cb.status) return;
  // owner 12-05 (no text cut off, nothing under the chat windows): the beta's chat windows sit on the bottom edge over
  // this row; its words stop short of them and the right-hand ones under them are left out
  double dm_l = 0, dm_r = 0;
  const bool dm = g_beta && beta_dm_span(&dm_l, &dm_r);
  const auto s = g_cb.status();
  const double y = bottom - 31, h = 24;   // centred on the side bar's tool icons (bottom - 19), owner 11-29
  const std::wstring extension = launcher::lang::txw(L"Launch with YouGame extension");
  const double language_width = (g_status_style == 0 ? mw(dc, s.language, kStatusFont) : text_w(dc, g_f12, s.language)) * 96.0 / dpi();
  // Check for updates (or Update to X) at the right edge, after the language (owner 11-29: "Ch..." cut off beside
  // the version looked terrible): it always has its room there.
  const double update_w = s.update.empty() ? 0.0 : (g_status_style == 1 ? text_w(dc, g_f13b, s.update) : mw(dc, s.update, g_status_style == 2 ? 17 : kStatusFont)) * 96.0 / dpi();
  const double language_x = 960 - language_width - (update_w > 0 ? update_w + 16 : 0);
  const double extension_width = (g_status_style == 0 ? mw(dc, extension, kStatusFont) : text_w(dc, g_f12, extension)) * 96.0 / dpi() + 20;
  const double extension_x = language_x - 34 - extension_width;
  const double content_right = dm && dm_l - 12 < extension_x - 12 ? dm_l - 12 : extension_x - 12;
  double x = 248;
  auto part = [&](int id, bool dotted, COLORREF dot_c, const std::wstring& label, const std::wstring& value, COLORREF value_c, double limit = 0.0) {
    const double x0 = x; const bool hot = is_hot(A_STATUS, id);
    const double right = limit > 0 ? std::min(content_right, x0 + limit) : content_right;
    if (right <= x0 + 12) return;
    if (dotted) { dot(dc, x + 3.5, y + h / 2, 7, dot_c); x += 12; }
    const COLORREF vc = hot ? RGB(255, 255, 255) : value_c;
    if (g_status_style == 1) {   // B: one font (the page's), the value brighter and bolder
      if (!label.empty()) x += tx(dc, label, x, y + 4, g_f12, P.dim) * 96.0 / dpi() + 4;
      const double available = std::max(1.0, right-x);
      tx(dc, value, x, y+3.5, g_f13b, vc, available);
      x += std::min(text_w(dc,g_f13b,value)*96.0/dpi(),available);
    } else if (g_status_style == 2) {   // C: Melee's font throughout
      if (!label.empty()) { mt(dc, label, x, y + 7, 15, P.dim); x += mw(dc, label, 15) * 96.0 / dpi() + 6; }
      const double available = std::max(1.0, right-x);
      mt(dc, value, x, y + 5.6, 17, vc, available);
      x += std::min(mw(dc, value, 17)*96.0/dpi(), available);
    } else {   // A: Melee's font for the label and the value alike, both centred on the row (owner 11-29: two fonts
      // placed by their tops never lined up)
      const double n = kStatusFont, top = y + (h - n * 0.78) / 2;
      if (!label.empty()) { mt(dc, label, x, top, n, P.dim); x += mw(dc, label, n) * 96.0 / dpi() + 6; }
      const double available = std::max(1.0, right-x);
      mt(dc, value, x, top, n, vc, available);
      x += std::min(mw(dc, value, n)*96.0/dpi(), available);
    }
    if (hot) hline(dc, x0 + (dotted ? 12 : 0), y + 20, x - x0 - (dotted ? 12 : 0), P.dim);
    hit(R(x0 - 4, y, x - x0 + 8, h), A_STATUS, id);
    x += 10;
  };
  part(0, true, s.slippi_ok ? kOk : P.dim, L"Slippi", s.slippi, P.text2, 126);
  part(1, true, s.yougame_ok ? kOk : P.dim, L"YouGame", s.yougame, s.yougame_ok ? P.text2 : P.accent, 134);
  std::wstring mods = s.mods;
  const size_t prefix = mods.find(L": ");
  if (prefix != std::wstring::npos) mods.erase(0,prefix+2);
  const double value_size = g_status_style == 2 ? 17 : kStatusFont;
  const double version_width = (g_status_style == 1 ? text_w(dc,g_f13b,s.version) : mw(dc,s.version,value_size))*96.0/dpi()+12;
  // Check for updates (or Update to X) always has its room: the mods' list shortens for it, never the other way.
  const double update_width = 0.0;   // drawn after the language now
  // The list never shows cut off (owner 11-29: "this looks terrible"): when it does not fit, the number of mods on.
  const double mods_limit = std::max(0.0, content_right-x-version_width-update_width);
  const auto width_of = [&](const std::wstring& w) {
    return (g_status_style == 1 ? text_w(dc, g_f13b, w) : mw(dc, w, value_size)) * 96.0 / dpi();
  };
  const double label_width = (g_status_style == 1 ? text_w(dc, g_f12, L"Mods") : mw(dc, L"Mods", g_status_style == 2 ? 15 : kStatusFont)) * 96.0 / dpi();
  const double mods_room = mods_limit - 12 - label_width - 6;
  if (width_of(mods) > mods_room) {
    const size_t count = 1 + (size_t)std::count(mods.begin(), mods.end(), L',');
    mods = s.mods_on ? std::to_wstring(count) + L" on" : std::wstring(L"0");
    if (width_of(mods) > mods_room) mods.clear();
  }
  part(2, true, s.mods_on ? kOk : P.dim, L"Mods", mods, P.text2, mods_limit);
  part(3, false, 0, L"", s.version, P.text2);
  const bool extension_hot = is_hot(A_STATUS, 6);
  const auto clear_of_dms = [&](double x0, double x1) { return !dm || x1 < dm_l - 8 || x0 > dm_r + 8; };
  if (clear_of_dms(extension_x - 4, extension_x + extension_width)) {
  line_box(dc, extension_x, y + h / 2 - 6, 12, 12, 3, extension_hot ? P.accent : P.dim);
  if (s.extension) {
    fill_box(dc, extension_x+2, y + h / 2 - 4, 8, 8, 1, P.accent);
  }
  if (g_status_style == 0) mt(dc, extension, extension_x+19, y + (h - kStatusFont * 0.78) / 2, kStatusFont, extension_hot ? RGB(255,255,255) : P.text2);
  else tx(dc, extension, extension_x+19, y+4, g_f12, extension_hot ? RGB(255,255,255) : P.text2);
  hit(R(extension_x-4,y,extension_width+8,h),A_STATUS,6);
  }
  // the language, at the right edge, with the globe
  const double lw = language_width, lx = language_x;
  if (clear_of_dms(lx - 24, lx + lw)) {
    const bool hot = is_hot(A_STATUS, 5);
    icon(dc, I_GLOBE, lx - 20, y + 4, 15, hot ? RGB(255, 255, 255) : P.dim);
    if (g_status_style == 0) mt(dc, s.language, lx, y + (h - kStatusFont * 0.78) / 2, kStatusFont, hot ? RGB(255, 255, 255) : P.text2);
    else tx(dc, s.language, lx, y + 4, g_f12, hot ? RGB(255, 255, 255) : P.text2);
    hit(R(lx - 24, y, lw + 28, h), A_STATUS, 5);
  }
  if (!s.update.empty() && clear_of_dms(lx + lw + 12, lx + lw + 16 + update_w)) {   // the update link, last on the row
    const double ux = lx + lw + 16;
    const bool hot = is_hot(A_STATUS, 4);
    const COLORREF c = hot ? RGB(255, 255, 255) : P.accent;
    if (g_status_style == 0) mt(dc, s.update, ux, y + (h - kStatusFont * 0.78) / 2, kStatusFont, c);
    else if (g_status_style == 2) mt(dc, s.update, ux, y + 5.6, 17, c);
    else tx(dc, s.update, ux, y + 3.5, g_f13b, c);
    if (hot) hline(dc, ux, y + 20, update_w, P.dim);
    hit(R(ux - 4, y, update_w + 8, h), A_STATUS, 4);
  }
}

// ---------------------------------------------------------------- the Spectate page
void spectate_page(HDC dc, const launcher::yglobby::Data& d, double bottom) {
  if (g_code) ShowWindow(g_code, SW_HIDE);
  mt(dc, L"Spectate", 244, 24.1, 46, RGB(255, 255, 255), 0, 12);
  if (!d.live.empty()) { const double tx0 = 244 + mw(dc, L"Spectate", 46) * 96.0 / dpi() + 14;
    dot(dc, tx0 + 3.5, 45, 7, kLiveRed);
    tx(dc, std::to_wstring(d.live.size()) + (d.live.size() == 1 ? L" live match" : L" live matches"), tx0 + 13, 36.5, g_f13, P.text2); }
  if (!d.known || d.live.empty()) {
    RECT r = R(264, 140, 680, 60); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring s = GetWindowTextLengthW(g_live_search) ? L"No live matches for this search." : d.known ? L10(L"No friends' matches are available to watch right now.") : status_line(L"matches being played");
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
    return;
  }
  const auto& top = d.live.front();
  fill_box(dc, 244, 80, 720, 164, 10, P.raised);
  fill_box(dc, 266, 98, 47, 20, 9, RGB(0x5A, 0x1F, 0x26)); tx(dc, L"\u25CF Live", 274, 100, g_f12, RGB(0xFF, 0x8F, 0x8F));
  tx(dc, top.what + (top.game.empty() ? L"" : kDot + top.game), 323.1, 100, g_f12, P.dim, 500);
  if (top.viewers >= 0) { const std::wstring n = std::to_wstring(top.viewers); const double nw = text_w(dc, g_f13, n) * 96.0 / dpi();
    tx(dc, n, 942 - nw, 99.5, g_f13, P.text2); icon(dc, I_EYE, 942 - nw - 5 - 15, 100.5, 15, P.text2); }
  { // the two sides, centered: [stock name] ... vs ... [name stock]
    auto side_w = [&](const std::vector<launcher::yglobby::Side>& s) { double w = 0; for (const auto& q : s) w += (w ? 8 : 0) + 52 + 8 + mw(dc, q.name, 21) * 96.0 / dpi(); return w; };
    const bool two_sides = !top.a.empty() && !top.b.empty();
    const double vsw = mw(dc, L"vs", 26) * 96.0 / dpi(), total = side_w(top.a) + (two_sides ? 52 + vsw : 0) + side_w(top.b);
    double x = 604 - total / 2; const double cy = 156;
    for (const auto& q : top.a) { avatar(dc, q.main, x, cy - 26, 52); x += 60; mt(dc, q.name, x, cy - 8.2, 21, RGB(255, 255, 255)); x += mw(dc, q.name, 21) * 96.0 / dpi() + 8; }
    if (two_sides) { x += 18; mt(dc, L"vs", x, cy - 10.1, 26, P.dim); x += vsw + 26; }
    for (const auto& q : top.b) { mt(dc, q.name, x, cy - 8.2, 21, RGB(255, 255, 255)); x += mw(dc, q.name, 21) * 96.0 / dpi() + 8; avatar(dc, q.main, x, cy - 26, 52); x += 60; }
  }
  const int top_arg = (int)g_watch_codes.size(); g_watch_codes.push_back(top.code);
  frame_button(dc, 494, 194, 220, 32, L"Watch", 21, A_WATCH, top_arg);
  if (d.live.size() == 1) { g_list_scroll = {}; return; }
  const double lt = 260, lb = bottom - (g_cb.status ? 50 : 18);
  line_box(dc, 244, lt, 720, lb - lt, 10, P.line_strong);
  mt(dc, L"Live now", 261, 273, 23, RGB(255, 255, 255));
  hline(dc, 245, 302.9, 718, P.soft_page);
  double y = 303.9;
  Scroll& s = g_list_scroll; s.area = R(244, 304, 720, lb - 304); s.total = (int)d.live.size() - 1; s.skip = std::clamp(s.skip, 0, std::max(0, s.total - 1)); s.fit = 0;
  for (int i = 1 + s.skip; i < (int)d.live.size(); ++i) {
    const auto& m = d.live[i]; if (y + 54 > lb - 2) break;
    ++s.fit;
    if (i > 1 + s.skip) hline(dc, 245, y - 1, 718, P.soft_page);
    double x = 261;
    auto side = [&](const std::vector<launcher::yglobby::Side>& s) {
      for (const auto& q : s) { if (x > 600) return; avatar(dc, q.main, x, y + 15, 24, std::string(), q.name); mt(dc, q.name, x + 30, y + 19.1, 19, RGB(240, 240, 240), std::min(140.0, 630 - x)); x += 30 + mw(dc, q.name, 19) * 96.0 / dpi() + 10; }
    };
    side(m.a); if (!m.a.empty() && !m.b.empty()) x += tx(dc, L"vs", x, y + 18.5, g_f12, P.dim) * 96.0 / dpi() + 10; side(m.b);
    tx(dc, m.what + (m.game.empty() ? L"" : kDot + m.game), 645, y + 18.5, g_f12, P.dim, 170);
    if (m.viewers >= 0) { icon(dc, I_EYE, 827, y + 19.5, 14, P.text2); tx(dc, std::to_wstring(m.viewers), 846, y + 18, g_f13, P.text2); }
    const int watch_arg = (int)g_watch_codes.size(); g_watch_codes.push_back(m.code);
    outline_button(dc, 883, y + 11.5, 64, 30, L"Watch", false, true, A_WATCH, watch_arg);
    y += 54;
  }
  scrollbar(dc, s, 957, 308, lb - 308 - 6);
}

// ---------------------------------------------------------------- the rail (272 px)
RECT g_tag_rect{};   // where an animated tag was drawn this paint (the list it is in), else empty
constexpr UINT_PTR kTagTimer = 7;
// Owner 12-15 ("the DEV tag freezes in chat and it looks laggier"): the chat's tags never moved (only the rail's were on
// the timer), and the timer repainted the rail's whole column 20 times a second. Now each animated tag keeps the pixels
// under it and what the paint left on top of it; the timer draws only the tags, each in its own box, without a paint.
// A tag something was drawn over afterwards (a menu, a card, the toast) waits for the next paint.
struct TagShot {
  RECT r{}; launcher::yglobby::NameTag tag{}; HFONT font = nullptr; COLORREF bg = 0;
  HBITMAP under = nullptr, after = nullptr; void* after_bits = nullptr; bool clear = false;
};
std::vector<TagShot> g_tag_shots;
HBITMAP dib(int w, int h, void** bits) {
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
  void* b = nullptr; HBITMAP h_ = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &b, nullptr, 0);
  if (bits) *bits = b;
  return h_;
}
void drop_shot(TagShot& t) { if (t.under) DeleteObject(t.under); if (t.after) DeleteObject(t.after); t.under = t.after = nullptr; }
// A tag in rect r of the paint's dc: drawn, and kept for the timer when the dc shows all of it.
void anim_tag(HDC dc, RECT r, const launcher::yglobby::NameTag& tag, HFONT font, COLORREF bg) {
  RECT clip{}, both{};
  const bool whole = GetClipBox(dc, &clip) != ERROR && IntersectRect(&both, &clip, &r) && EqualRect(&both, &r);
  const int w = r.right - r.left, h = r.bottom - r.top;
  TagShot t; t.r = r; t.tag = tag; t.font = font; t.bg = bg;
  if (whole && w > 0 && h > 0 && g_tag_shots.size() < 32) {
    t.under = dib(w, h, nullptr);
    if (HDC m = CreateCompatibleDC(dc)) { HGDIOBJ o = SelectObject(m, t.under); BitBlt(m, 0, 0, w, h, dc, r.left, r.top, SRCCOPY); SelectObject(m, o); DeleteDC(m); }
  }
  launcher::yglobby::draw_tag(dc, r, tag, font, bg);
  if (!t.under) return;
  t.after = dib(w, h, &t.after_bits);
  if (HDC m = CreateCompatibleDC(dc)) { HGDIOBJ o = SelectObject(m, t.after); BitBlt(m, 0, 0, w, h, dc, r.left, r.top, SRCCOPY); SelectObject(m, o); DeleteDC(m); }
  for (auto it = g_tag_shots.begin(); it != g_tag_shots.end(); ++it)   // the same place drawn again: the newer one
    if (EqualRect(&it->r, &r)) { drop_shot(*it); g_tag_shots.erase(it); break; }
  g_tag_shots.push_back(t);
}
// The end of a paint: a kept tag whose box no longer shows what it drew was covered; it is left to the next paint.
void check_tag_shots(HDC dc) {
  for (auto& t : g_tag_shots) {
    if (t.clear) continue;
    const int w = t.r.right - t.r.left, h = t.r.bottom - t.r.top;
    void* bits = nullptr; HBITMAP now = dib(w, h, &bits);
    bool same = false;
    if (now && bits && t.after_bits) {
      if (HDC m = CreateCompatibleDC(dc)) { HGDIOBJ o = SelectObject(m, now); BitBlt(m, 0, 0, w, h, dc, t.r.left, t.r.top, SRCCOPY); SelectObject(m, o); DeleteDC(m); }
      GdiFlush();
      same = std::memcmp(bits, t.after_bits, (size_t)w * h * 4) == 0;
    }
    if (now) DeleteObject(now);
    t.clear = true;
    if (!same) { drop_shot(t); }
  }
  g_tag_shots.erase(std::remove_if(g_tag_shots.begin(), g_tag_shots.end(), [](const TagShot& t) { return !t.under; }), g_tag_shots.end());
}
// The timer: every kept tag drawn again over its own pixels, straight to the window.
void move_tags(HWND w) {
  HDC wdc = GetDCEx(w, nullptr, DCX_CACHE | DCX_CLIPCHILDREN | DCX_CLIPSIBLINGS);
  if (!wdc) return;
  for (const auto& t : g_tag_shots) {
    const int tw = t.r.right - t.r.left, th = t.r.bottom - t.r.top;
    HDC m = CreateCompatibleDC(wdc), u = CreateCompatibleDC(wdc);
    HBITMAP frame = dib(tw, th, nullptr);
    HGDIOBJ om = SelectObject(m, frame), ou = SelectObject(u, t.under);
    BitBlt(m, 0, 0, tw, th, u, 0, 0, SRCCOPY);
    launcher::yglobby::draw_tag(m, RECT{0, 0, tw, th}, t.tag, t.font, t.bg);
    BitBlt(wdc, t.r.left, t.r.top, tw, th, m, 0, 0, SRCCOPY);
    SelectObject(u, ou); SelectObject(m, om); DeleteObject(frame); DeleteDC(u); DeleteDC(m);
  }
  ReleaseDC(w, wdc);
  if (std::getenv("MELEE_LAUNCHER_TEST")) {   // test runs: how often the timer moved the tags, and how many, without a paint
    static int n = 0;
    if (++n % 30 == 0) if (FILE* f = std::fopen("launcher-script.log", "ab")) { std::fprintf(f, "  tags: %d timer moves, %zu tags kept\n", n, g_tag_shots.size()); std::fclose(f); }
  }
}
constexpr UINT_PTR kNativePartyTimer = 9;
bool tag_should_move() {
  // Moving whenever the launcher is on screen, focused or not (owner 11-30: it stuck after tabbing out and was slow to
  // start again); stopped only while minimized or hidden.
  return g_window && IsWindowVisible(g_window) && !IsIconic(GetAncestor(g_window, GA_ROOT));
}
bool beta_create_showing();
void rail(HDC dc, const launcher::yglobby::Data& d, int W, int H) {
  const double L0 = W * 96.0 / dpi() - 272;   // 992 in a 1264 px window
  { RECT r{X(L0), 0, W, H}; HBRUSH b = CreateSolidBrush(P.shell); FillRect(dc, &r, b); DeleteObject(b);
    RECT e{X(L0), 0, X(L0 + 1), H}; b = CreateSolidBrush(P.soft_shell); FillRect(dc, &e, b); DeleteObject(b); }
  const double x0 = L0 + 13;   // 1005, the rail's content edge
  using namespace launcher::friend_reply;
  g_player_hit_codes.clear();
  int friends = 0, inbox = 0;
  for (const auto& q : d.players) { friends += q.friend_; inbox += q.link == Incoming; g_player_hit_codes.push_back(q.code); }
  const std::wstring tabs[2] = {L10(L"Online") + (d.known ? L" " + std::to_wstring(d.online) : L""), L10(L"Friends") + (d.known ? L" " + std::to_wstring(friends) : L"") + (g_beta && inbox ? L" +" + std::to_wstring(inbox) : L"")};
  double x = x0 + 6;
  for (int i = 0; i < 2; ++i) {
    const double w = text_w(dc, g_f13, tabs[i]) * 96.0 / dpi();
    tx(dc, tabs[i], x, 16, g_f13, g_rail_tab == i ? RGB(255, 255, 255) : P.dim);
    if (g_rail_tab == i) hline(dc, x, 37, w, P.accent), hline(dc, x, 38, w, P.accent);
    hit(R(x - 4, 12, w + 8, 30), A_RAIL_TAB, i); x += w + 18;
  }
  { const double sx = x0 + 247 - 6 - 28; fill_box(dc, sx, 19.5, 28, 16, 8, g_elo ? P.accent : P.raised);
    dot(dc, sx + (g_elo ? 14 : 2) + 6, 27.5, 12, RGB(255, 255, 255));
    const double ew = text_w(dc, g_f11, L"Elo") * 96.0 / dpi(); tx(dc, L"Elo", sx - 6 - ew, 20, g_f11, g_elo ? RGB(255, 255, 255) : P.dim);
    hit(R(sx - 12 - ew, 14, ew + 40, 28), A_ELO); }
  hline(dc, x0, 49, 247, P.soft_shell);
  const double sy = g_beta ? beta_party(dc,d,x0,57) : 57;
  const double top = sy+41;
  if (!g_beta || !beta_create_showing()) {
    box(dc,x0+4,sy+3,239,32,7,&P.page,&P.soft_shell);
    icon(dc,I_SEARCH,x0+14,sy+11,16,P.dim);
    place_edit(g_search,R(x0+38,sy+11,198,17));
  } else ShowWindow(g_search,SW_HIDE);
  double y = top;
  const double bottom = H * 96.0 / dpi() - (g_beta ? beta_rail_chat_height() : 0);
  if (!d.known || d.players.empty()) {
    RECT r = R(x0 + 8, y + 60, 231, 80); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring s = !d.known ? status_line(L"who's online") : !d.players_known ? L10(L"Sign in to see who's online.") : L10(L"Nobody else is online right now.");
    if (d.known && !d.players_known) hit(r, A_SIGN_IN);   // that line signs in too
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
    return;
  }
  wchar_t q[40] = {}; if (g_search) GetWindowTextW(g_search, q, 39);
  std::wstring filter = q; for (auto& c : filter) c = (wchar_t)towlower(c);
  auto matches = [&](const launcher::yglobby::Player& pl) { if (filter.empty()) return true; std::wstring n = pl.name + L" " + pl.code; for (auto& c : n) c = (wchar_t)towlower(c); return n.find(filter) != std::wstring::npos; };
  auto section = [&](const wchar_t* name) { tx(dc, name, x0 + 6, y + 8, g_f12, P.dim); y += 26; };
  auto row = [&](const launcher::yglobby::Player& pl) {
    const bool build = pl.build > 0 && pl.build < 4;
    const double block = 13.26 + 3 + 16 + (build ? 16 : 0), content = std::max({33.0, block, g_elo ? 40.0 : 0.0}), h = content + 12;
    if (y + h > bottom - 4) return false;
    if (!pl.you) hit(R(x0, y, 247, h), A_PLAYER_MENU, (int)(&pl - &d.players[0]));   // the player: friend menu (the eye, added later, wins)
    if (is_hot(A_PLAYER_MENU, (int)(&pl - &d.players[0]))) fill_box(dc, x0, y + 1, 247, h - 2, 7, P.raised);
    const double ay = y + (h - 33) / 2;
    avatar(dc, pl.main, x0 + 6, ay, 30, pl.avatar, pl.name);
    if (!pl.hidden) { dot(dc, x0 + 33, ay + 30, 10, P.shell); dot(dc, x0 + 33, ay + 30, 6, pl.in_match ? kAmber : kOk); }
    const double ty = y + 6 + (content - block) / 2;
    double nx = x0 + 42;
    if (g_beta && (pl.link == Incoming || pl.link == Requested)) {
      mt(dc, pl.name, nx, ty, 17, P.text, 177);
      tx(dc, pl.link == Incoming ? L"Incoming friend request" : L"Friend request sent", nx, ty + 17,
         g_f12, pl.link == Incoming ? P.accent : P.dim, 195);
      y += h; return true;
    }
    if (pl.friend_ && !g_beta) { icon(dc, I_FRIEND, nx, ty + 0.6, 12, P.accent); nx += 18; }   // PF13: the heading says who is a friend
    {
      const std::wstring shown = pl.you ? pl.name + L" (you)" : pl.name;
      const launcher::yglobby::NameTag* tag = launcher::yglobby::tag_of(pl);
      const double tw = tag ? text_w(dc, g_f11b, tag->word) * 96.0 / dpi() + 10 + launcher::yglobby::tag_lead(*tag, 14) : 0;
      const bool by_badge = tag && launcher::yglobby::tag_beside_badge();
      const double tag_right = (pl.in_match && !pl.you) ? x0 + 180 : x0 + 213;
      const double room = by_badge ? tag_right - 12 - tw - nx : x0 + 177 - nx - (tag ? tw + 5 : 0);
      // The whole name, never "..." (owner 12-12): a long one is drawn smaller until it fits.
      double ns = 17;
      while (ns > 11 && mw(dc, shown, ns) * 96.0 / dpi() > room) ns -= 0.5;
      mt(dc, shown, nx, ty + (17 - ns) * 0.39, ns, tag && tag->name ? tag->name : RGB(240, 240, 240), room);
      if (by_badge) {   // beside the badge, on the row's centre like it (owner 11-29 option)
        const double ph = 14;
        anim_tag(dc, R(tag_right - 6 - tw, y + (h - ph) / 2, tw, ph), *tag, g_f11b, P.shell);
        g_tag_rect = R(L0, 98, 272, bottom - 98);
      } else if (tag) {   // the tag after the name (owner 11-29), centred on the name's own cell (owner 11-29: it floated)
        const double px = nx + std::min(mw(dc, shown, ns) * 96.0 / dpi(), room) + 5, ph = 14, py = ty + (17 * 0.78 - ph) / 2;
        anim_tag(dc, R(px, py, tw, ph), *tag, g_f11b, P.shell);
        g_tag_rect = R(L0, 98, 272, bottom - 98);
      }
    }
    const int t = launcher::yglobby::tier_of_rating(pl.rating);
    double sx = x0 + 42; const double sy = ty + 16.26;
    // owner 12-06: YouGame counts the launcher's party room as a match; a player who is in your party and no game is
    // "In your party", not "In match"
    bool party_mate = false;
    if (pl.in_match && !pl.you && !launcher::yglobby::game_lobby().active) {
      for (const auto& [id, m] : launcher::room::current().members) {
        std::wstring n(m.name.begin(), m.name.end()); if (const size_t h = n.find(L'#'); h != std::wstring::npos && h > 0) n.resize(h);
        if (_wcsicmp(n.c_str(), pl.name.c_str()) == 0) party_mate = true;
      }
    }
    const bool watchable = !pl.watch_room.empty() && !pl.you;
    // Your own row always says where you are (owner 12-11: blank under his name while YouGame's roster had not listed him).
    if (!pl.hidden || pl.you) sx += tx(dc, watchable ? L"In match" : party_mate ? L"In your party" : !pl.party.empty() ? (launcher::yglobby::room_locked(std::string(pl.party.begin(), pl.party.end())) ? L"In a party (password)" : L"In a party") : pl.in_match ? L"In match" : !pl.searching.empty() ? L"Searching " + pl.searching : L"Online", sx, sy, g_f12,
             watchable ? kAmber : party_mate || !pl.party.empty() ? kOk : pl.in_match ? kAmber : !pl.searching.empty() ? kOk : P.dim) * 96.0 / dpi();
    if (!g_elo || t < 0) { if (!pl.hidden || pl.you) sx += tx(dc, kDot, sx, sy, g_f12, P.dim) * 96.0 / dpi(); tx(dc, t >= 0 ? kTierName[t] : L"No rank yet", sx, sy, g_f12, t >= 0 ? kTier[t] : P.dim); }   // no rating: "No rank yet" (owner 11-27: "Unranked" beside "In match" read as the queue), Elo on or off
    if (build) tx(dc, kBuild[pl.build], x0 + 42, sy + 16, g_f12, kBuildCol[pl.build], 135);
    if (!watchable && !pl.party.empty() && !pl.you) {   // their party: ask to join (it opens their lobby in the game)
      const int i = (int)g_party_codes.size(); g_party_codes.push_back(pl.party);
      outline_button(dc, x0 + 128, y + (h - 22) / 2, 80, 22, L"Ask to join", true, false, A_JOIN_PARTY, i);
    } else if (watchable) {
      const int watch_arg = (int)g_watch_codes.size(); g_watch_codes.push_back(pl.watch_room);
      const bool hot = is_hot(A_WATCH_PLAYER, watch_arg);
      if (hot) fill_box(dc, x0 + 178, y + (h - 26) / 2, 28, 26, 5, P.soft_page);
      icon(dc, I_EYE, x0 + 184, y + (h - 16) / 2, 16, hot ? P.text : P.accent);
      hit(R(x0 + 178, y + (h - 26) / 2, 28, 26), A_WATCH_PLAYER, watch_arg);
    }
    const double by = g_elo ? y + 6 + (content - 40) / 2 : y + (h - 22) / 2;
    if (!g_beta || g_elo) launcher::yglobby::draw_badge(dc, pl.rating, X(x0 + 213), X(by), X(22));   // PF13: no badge column; Elo on brings it back
    if (g_elo && pl.rating >= 0) tx(dc, std::to_wstring(pl.rating), x0 + 207, by + 23, g_f11b, t >= 0 ? kTier[t] : P.dim, 34, DT_CENTER);
    y += h; return true;
  };
  int shown_friends = 0, shown_others = 0, shown_requests = 0, shown_online_others = 0;
  auto request = [&](const launcher::yglobby::Player& pl) { return g_beta && (pl.link == Incoming || pl.link == Requested); };
  for (const auto& pl : d.players) if (matches(pl)) {
    (request(pl) ? shown_requests : pl.friend_ ? shown_friends : shown_others)++;
    if (!request(pl) && !pl.friend_ && !pl.hidden) ++shown_online_others;
  }
  if (g_rail_tab == 1) shown_others = 0;
  g_rail_scroll.area = R(L0, top, 272, bottom - top);
  if (!shown_friends && !shown_others && !shown_requests) {
    RECT r = R(x0 + 8, y + 40, 231, 60); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring msg = !filter.empty() ? fill(L"No one here matches \u201C{}\u201D.", q) : g_rail_tab == 1 ? L10(L"None of your friends are online.") : L10(L"Nobody else is online right now.");
    if (!filter.empty()) {   // add that name as a friend
      const std::wstring add = fill(L"Add \u201C{}\u201D as a friend", q);
      const bool hot = is_hot(A_ADD_TYPED, 0);
      tx(dc, add, x0 + 8, y + 100, g_f13, hot ? RGB(255, 255, 255) : P.accent, 231, DT_CENTER);
      hit(R(x0 + 8, y + 96, 231, 24), A_ADD_TYPED, 0);
    }
    DrawTextW(dc, msg.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
    return;
  }
  // Friends first, then everyone; the wheel skips whole rows (each section's heading stays with its first row shown).
  std::vector<const launcher::yglobby::Player*> list;
  for (const auto& pl : d.players) if (request(pl) && pl.link == Incoming && matches(pl)) list.push_back(&pl);
  for (const auto& pl : d.players) if (request(pl) && pl.link == Requested && matches(pl)) list.push_back(&pl);
  for (const auto& pl : d.players) if (!request(pl) && pl.friend_ && matches(pl) && shown_friends) list.push_back(&pl);
  for (const auto& pl : d.players) if (!request(pl) && !pl.friend_ && matches(pl) && shown_others) list.push_back(&pl);
  Scroll& s = g_rail_scroll; s.total = (int)list.size(); s.skip = std::clamp(s.skip, 0, std::max(0, s.total - 1));
  int last = -1; s.fit = 0;
  for (int k = s.skip; k < s.total; ++k) {
    const int sec = request(*list[k]) ? 2 : list[k]->friend_ ? 0 : 1;
    if (sec != last) {
      if (y + 26 + 45 > bottom - 4) break;
      if (g_beta) {   // PF2: "Friends online \u00B7 4", "Everyone online \u00B7 128"
        const std::wstring head = sec == 2 ? fill(L"Friend requests {}", std::wstring(kDot + 1) + std::to_wstring(shown_requests))
                                           : sec == 0 ? fill(L"Friends online {}", std::wstring(kDot + 1) + std::to_wstring(shown_friends))
                                           : fill(L"Everyone online {}", std::wstring(kDot + 1) + std::to_wstring(d.known ? std::max(d.online, shown_online_others) : shown_online_others));
        // PF13 (owner 12-04): the headings in gold capitals, no box around a section
        std::wstring caps = L10(head); for (auto& ch : caps) ch = (wchar_t)towupper(ch);
        tx(dc, caps, x0 + 6, y + 8, g_f11b, RGB(240, 194, 74)); y += 26;
      } else section(sec == 0 ? L"Friends" : L"Everyone");
      last = sec;
    }
    if (!row(*list[k])) break;
    ++s.fit;
  }
  scrollbar(dc, s, L0 + 265, top + 4, bottom - top - 8);
}

// The page's faint grain (white, 5%), as the mockup lays over it.
void grain(HDC dc, RECT r) {
  static HDC tile = nullptr; static int side = 0;
  if (!tile) {
    side = 64; BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = side; bi.bmiHeader.biHeight = -side;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; void* bits = nullptr;
    HBITMAP bm = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); if (!bm) return;
    uint32_t seed = 0x9E3779B9u; uint32_t* px = (uint32_t*)bits;
    for (int i = 0; i < side * side; ++i) {
      seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
      const uint32_t a = (seed & 1) ? ((seed >> 8) % 70) * 5 / 100 : 0;   // the texture's alpha (mean ~28) at 5%
      px[i] = a << 24 | a << 16 | a << 8 | a;
    }
    tile = CreateCompatibleDC(nullptr); SelectObject(tile, bm);
  }
  const BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  for (int y = r.top; y < r.bottom; y += side) for (int x = r.left; x < r.right; x += side)
    AlphaBlend(dc, x, y, std::min(side, (int)(r.right - x)), std::min(side, (int)(r.bottom - y)), tile, 0, 0, std::min(side, (int)(r.right - x)), std::min(side, (int)(r.bottom - y)), bf);
}

void toast(const std::wstring& s);
#include "launcher_skin_beta.inl"

void paint_note() {
  const bool test = std::getenv("MELEE_LAUNCHER_TEST") != nullptr;
  static ULONGLONG last = 0;
  if (!test && (g_paint_ms[5] < 50 || GetTickCount64() - last < 10000)) return;
  last = GetTickCount64();
  if (FILE* f = std::fopen(test ? "launcher-script.log" : "launcher-paint.log", "ab")) {
    std::fprintf(f, "  paint %.1f ms (data %.1f, sidebar %.1f, page %.1f, chat %.1f, rail %.1f)\n", g_paint_ms[5], g_paint_ms[0],
                 g_paint_ms[1], g_paint_ms[2], g_paint_ms[3], g_paint_ms[4]);
    std::fclose(f);
  }
}
void paint(HDC target) {
  g_tag_rect = RECT{};
  struct TagTimer { ~TagTimer() {   // an animated tag on screen: its list repaints (only in front, never behind a game)
    if (!g_tag_shots.empty() && launcher::yglobby::tag_animating() && tag_should_move()) SetTimer(g_window, kTagTimer, 33, nullptr);
  } } tag_timer;
  RECT client{}; GetClientRect(g_window, &client); const int W = client.right, H = client.bottom;
  { const int real = GetDpiForWindow(g_window);
    const double f = g_compact ? 1.0 : std::min({1.0, W / (1264.0 * real / 96), H / (560.0 * real / 96)});
    g_fit_dpi = std::max(48, (int)std::floor(real * f)); }
  HDC dc = CreateCompatibleDC(target); HBITMAP bm = CreateCompatibleBitmap(target, W, H); HGDIOBJ old = SelectObject(dc, bm);
  // Only the part that changed is drawn (every hit is still placed: the code runs, the clipped drawing costs nothing).
  const RECT whole{0, 0, W, H};
  RECT dirty = whole;
  if (const int kind = GetClipBox(target, &dirty); kind == ERROR || kind == NULLREGION || !IntersectRect(&dirty, &dirty, &whole)) dirty = whole;
  IntersectClipRect(dc, dirty.left, dirty.top, dirty.right, dirty.bottom);
  for (auto& t : g_tag_shots) { RECT hit{}; if (IntersectRect(&hit, &t.r, &dirty)) drop_shot(t); }   // drawn again below if still there
  g_tag_shots.erase(std::remove_if(g_tag_shots.begin(), g_tag_shots.end(), [](const TagShot& t) { return !t.under; }), g_tag_shots.end());
  for (auto& t : g_tag_shots) t.clear = true;   // kept from an earlier paint: already checked
  ctext::trim_cache(); g_chat_panel = RECT{};   // set again by beta_chat when the chat is drawn (else a chat-only repaint would hit stale pixels)
  fonts(); palette(); g_hits.clear(); g_party_codes.clear(); g_watch_codes.clear(); g_elo = launcher::yglobby::elo();
  LARGE_INTEGER t_data = now_qpc();
  const auto d = launcher::yglobby::current();
  g_paint_ms[0] = ms_since(t_data);
  if (g_compact) {
    sidebar(dc, d, H, W * 96.0 / dpi());
    press_effect(dc);
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, dc, dirty.left, dirty.top, SRCCOPY);
    SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc); return;
  }
  g_card_prev = g_card_rect; g_card_rect = RECT{};   // last paint's player card: place_edit keeps a box under it hidden
  const RECT page = RECT{X(216), 0, W - X(272), H};
  TRIVERTEX v[2] = {{page.left, 0, (COLOR16)(GetRValue(P.page_top) << 8), (COLOR16)(GetGValue(P.page_top) << 8), (COLOR16)(GetBValue(P.page_top) << 8), 0},
                    {page.right, std::min(H, X(320)), (COLOR16)(GetRValue(P.page) << 8), (COLOR16)(GetGValue(P.page) << 8), (COLOR16)(GetBValue(P.page) << 8), 0}};
  GRADIENT_RECT g{0, 1}; GradientFill(dc, v, 2, &g, 1, GRADIENT_FILL_RECT_V);
  { RECT rest{page.left, std::min(H, X(320)), page.right, H}; HBRUSH b = CreateSolidBrush(P.page); FillRect(dc, &rest, b); DeleteObject(b); }
  grain(dc, page);
  { LARGE_INTEGER t = now_qpc(); sidebar(dc, d, H); g_paint_ms[1] = ms_since(t); }
  const double bottom = H * 96.0 / dpi();
  g_pub_drawn = false;
  if (g_page == 0) { ShowWindow(g_live_search,SW_HIDE); LARGE_INTEGER t = now_qpc(); play_page(dc,d,bottom); g_paint_ms[2] = ms_since(t); }
  else {
    box(dc,732,28,232,33,7,&P.shell,&P.line_strong);
    place_edit(g_live_search,R(744,35,210,18));
    wchar_t query[65]={}; GetWindowTextW(g_live_search,query,65);
    if (!*query) spectate_page(dc,d,bottom);
    else {
      auto filtered=d;
      auto& live=filtered.live;
      live.erase(std::remove_if(live.begin(),live.end(),[&](const auto& match) {
        for(auto team:{&match.a,&match.b}) for(const auto& player:*team)
          {
            if(FindStringOrdinal(FIND_FROMSTART,player.name.c_str(),-1,query,-1,TRUE)>=0)return false;
            for(const auto& person:d.players)if(person.name==player.name &&
              FindStringOrdinal(FIND_FROMSTART,person.code.c_str(),-1,query,-1,TRUE)>=0)return false;
          }
        return true;
      }),live.end());
      spectate_page(dc,filtered,bottom);
    }
  }
  if (!g_pub_drawn && g_pub_edit && IsWindowVisible(g_pub_edit)) ShowWindow(g_pub_edit, SW_HIDE);
  status_line_bar(dc, bottom);
  { LARGE_INTEGER t = now_qpc(); rail(dc, d, W, H); g_paint_ms[4] = ms_since(t); }
  if (g_beta) beta_dms(dc, d, W, H);          // the chat windows (owner 12-04), over the page, under the menu
  // Owner 12-15 ("the UI is bad, when mousing over it overlaps"): no card on hover; a click opens the player menu.
  if (false && g_beta && g_pmenu<0 && !beta_create_showing() && g_hot_act==A_PLAYER_MENU && g_hot_arg>=kChatHitBase) {
    const size_t n=g_hot_arg-kChatHitBase;
    if(n<g_chat_hit_codes.size()) {
      const auto& code=g_chat_hit_codes[n];
      const auto it=std::find_if(d.players.begin(),d.players.end(),[&](const auto& pl){return _wcsicmp(pl.code.c_str(),code.c_str())==0;});
      POINT pt{};
      if(g_hot>=0 && g_hot<(int)g_hits.size()) {
        auto anchor=g_hits[g_hot].r;
        pt={anchor.left+20,anchor.bottom-9};
      }
      double x=std::clamp(pt.x*96./dpi()-25,10.,W*96./dpi()-220), y=pt.y*96./dpi()+20;
      if(y+92>bottom) y-=130;
      // The chat boxes are windows of their own and showed through the card (owner 12-13): the card goes above the
      // name when it would cover one, and a box it still covers stays hidden while the card is up.
      auto over_box=[&](double cy){ RECT c=R(x,cy,206,86), hit{};
        for(HWND e:{g_pub_edit,g_dm_edit}) if(e && IsWindowVisible(e)) { RECT er{}; GetWindowRect(e,&er); MapWindowPoints(nullptr,g_window,(POINT*)&er,2); if(IntersectRect(&hit,&c,&er)) return true; }
        return false; };
      if(over_box(y) && pt.y*96./dpi()-86-22>=4) y=pt.y*96./dpi()-86-22;
      g_card_rect=R(x,y,206,86);
      for(HWND e:{g_pub_edit,g_dm_edit}) if(e && IsWindowVisible(e)) { RECT er{}, hit{}; GetWindowRect(e,&er); MapWindowPoints(nullptr,g_window,(POINT*)&er,2); if(IntersectRect(&hit,&g_card_rect,&er)) ShowWindow(e,SW_HIDE); }
      box(dc,x+2,y+4,206,86,9,&P.shell,nullptr);
      box(dc,x,y,206,86,9,&P.shell,&P.line_strong);
      avatar(dc,it==d.players.end()?-1:it->main,x+12,y+13,32,it==d.players.end()?std::string():it->avatar,g_chat_hit_names[n]);
      tx(dc,g_chat_hit_names[n],x+53,y+12,g_f13b,P.text,142);
      tx(dc,code.rfind(L"u-",0)==0?L"YouGame":code,x+53,y+31,g_f12,P.dim,142);
      hline(dc,x+12,y+52,182,P.line_strong);
      tx(dc,it!=d.players.end() && it->rating>=0 ? L"Rating  "+std::to_wstring(it->rating):L"Player options",x+13,y+61,g_f12,P.text2,180);
    }
  }
  if (g_beta) beta_player_menu(dc, d, W, H);   // over everything, under the toast
  if (!g_react_tip.text.empty()) {   // who reacted (a reaction chip under the pointer), over the chat
    box(dc, g_react_tip.x, g_react_tip.y, g_react_tip.w, 26, 6, &P.shell, &P.line_strong);
    tx(dc, g_react_tip.text, g_react_tip.x + 9, g_react_tip.y + 5, g_f12, P.text, g_react_tip.w - 14);
  }
  beta_create_dialog(dc, W, H);   // Create room's dialog in every look (owner 12-12: it opened the game instead)
  if (g_beta && !mute_invites) beta_invite_banner(dc, d, W);   // owner 12-07: a friend's invite as the old lobby's match request bar
  if (!g_toast.empty() && GetTickCount64() < g_toast_until) {
    const double tw = text_w(dc, g_f13, g_toast) * 96.0 / dpi() + 28, tl = 216 + (W * 96.0 / dpi() - 488 - tw) / 2, tt = 12;   // owner 12-05: at the top, never over the chats docked on the bottom edge
    box(dc, tl, tt, tw, 34, 8, &P.raised, &P.line_strong); tx(dc, g_toast, tl, tt + 8.5, g_f13, P.text, tw, DT_CENTER);
  }
  if (IsRectEmpty(&g_card_rect) && !IsRectEmpty(&g_card_prev)) InvalidateRect(g_window, nullptr, FALSE);   // the card went: one more paint brings the box back
  press_effect(dc);
  check_tag_shots(dc);
  BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, dc, dirty.left, dirty.top, SRCCOPY);
  SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc);
}

void toast(const std::wstring& s) { g_toast = L10(s); g_toast_until = GetTickCount64() + 4000; SetTimer(g_window, 1, 4100, nullptr); InvalidateRect(g_window, nullptr, FALSE); }
}  // namespace
void set_play_listed(std::function<std::wstring(const std::string&)> handler) { g_play_listed = std::move(handler); }
void toast_text(const std::wstring& s) { if (g_window) toast(s); }
int room_split() { return (int)std::lround(g_split); }
void set_room_split(int w) { g_split = std::clamp((double)w, 360.0, 478.0); }
void invite_from_game(const std::string& user, const std::string& name) {
  if (!g_window) return;
  auto* job = new std::pair<std::string, std::wstring>(user, std::wstring(name.begin(), name.end()));
  PostMessageW(g_window, WM_APP + 91, 0, (LPARAM)job);   // on the window's thread: the party and the toast are its own
}
// The game's chat card Join on a launcher-held room (owner 12-17: "it says join through the launcher"): joined here,
// on the window's thread, as the launcher's own room list does.
void join_from_game(const std::string& code) {
  if (!g_window || code.empty()) return;
  PostMessageW(g_window, WM_APP + 92, 0, (LPARAM)new std::string(code));
}
std::vector<Invited> invited_now() {
  std::vector<Invited> out;
  const ULONGLONG now = GetTickCount64();
  for (const auto& i : g_invites) {
    if (now - i.at > 600000) continue;
    Invited x; x.name.assign(i.name.begin(), i.name.end()); x.left = (int)((600000 - (now - i.at)) / 1000); out.push_back(x);
  }
  return out;
}
namespace {

void act(int a, int arg) {
  const auto d = launcher::yglobby::current();
  switch (a) {
    case A_NAV:
      if (arg <= 1) { if (g_page != arg) g_list_scroll.skip = 0; g_page = arg; if (g_compact && g_cb.open_page) { g_cb.open_page(-1); return; } break; }
      if (g_cb.open_page) g_cb.open_page(arg - 2); return;
    case A_PLAY_OFFLINE: if (launcher::yglobby::repeat_press()) return; if (g_cb.play_offline) g_cb.play_offline(); return;
    case A_QUEUE: if (launcher::yglobby::repeat_press()) return; launcher::yglobby::play(arg); toast(L"Starting the game..."); return;
    case A_CREATE: { beta_create_open(); InvalidateRect(g_window, nullptr, FALSE); return; }   // the Create room dialog first, in every look (owner 12-12)
    case A_LEAVE_ROOM: launcher::room::leave(); toast(L"You left the room."); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_PARTY_INVITE: if (g_beta) party_invite_menu(); return;
    case A_PARTY_START: {   // the party's Create room: everyone's game opens into one room
      const auto party = launcher::room::current();
      if (party.can_start()) { launcher::room::start(); toast(party.members.size() < 2 ? L"Starting: your game opens the room. Anyone who joins comes straight in." : L"Starting: everyone's game opens into the room."); }
      else if (party.started || party.launching) toast(L"Your party's room is already starting.");
      else toast(L"Waiting for everyone in your party: each needs Melee set up in the launcher.");
      return;
    }
    case A_COPY_ROOM: {   // your game room's code, to paste to a friend (they type it in Join)
      const auto lobby = launcher::yglobby::game_lobby();
      const std::string& code = lobby.short_code.empty() ? lobby.code : lobby.short_code;
      if (!lobby.active || code.empty()) { toast(L"Your room has no code yet."); return; }
      const std::wstring text(code.begin(), code.end());
      bool copied = false;
      if (OpenClipboard(g_window)) {
        EmptyClipboard();
        if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
          std::memcpy(GlobalLock(mem), text.c_str(), (text.size() + 1) * sizeof(wchar_t)); GlobalUnlock(mem);
          copied = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
          if (!copied) GlobalFree(mem);
        }
        CloseClipboard();
      }
      toast(copied ? L"Room code copied. Your friend types it in Join." : L"Could not copy the room code.");
      return;
    }
    case A_JOIN_CODE: {
      wchar_t field[513]{};
      if (g_code) GetWindowTextW(g_code, field, (int)std::size(field));
      launcher::yglobby::join_text(field, toast);
      return;
    }
    case A_ROOM:
      if (arg < 0 || arg >= (int)d.rooms.size()) return;
      if (d.rooms[arg].native_mode == L"mu-launcher") {   // a launcher-held room: joined here, no game until its Start
        const std::wstring& c = d.rooms[arg].code; party_join(std::string(c.begin(), c.end()));
        toast(L"You joined the room. The host's Start opens everyone's game.");
        InvalidateRect(g_window, nullptr, FALSE); return;
      }
      launcher::yglobby::join_text(d.rooms[arg].code, toast); return;
    case A_WATCH: case A_WATCH_PLAYER:
      if (arg >= 0 && arg < (int)g_watch_codes.size() && !launcher::yglobby::repeat_press())
        toast(launcher::yglobby::watch(g_watch_codes[arg]));
      return;
    case A_RAIL_TAB: g_rail_tab = arg; g_rail_scroll.skip = 0; break;
    case A_ELO: g_elo = !g_elo; launcher::yglobby::set_elo(g_elo); launcher::yglobby::settings_changed(); break;
    case A_ME: launcher::yglobby::open_yougame_page(); return;
    case A_RAIL_ART: if (g_cb.rail_picture) g_cb.rail_picture(); return;
    case A_BETA: if (g_beta_toggle) g_beta_toggle(); return;
    case A_SB_DOWNLOADS: if (g_sb_downloads_toggle) g_sb_downloads_toggle(); return;
    case A_STATUS:
      if (g_cb.status_click) g_cb.status_click(arg);
      InvalidateRect(g_window, nullptr, FALSE);
      return;
    case A_BUILD_MENU: if (g_cb.build_menu) g_cb.build_menu(); break;
    case A_PLAY_MENU: if (g_play_open) { const RECT r = R(page_right() - 36, 20, 36, 44); POINT at{r.right, r.bottom + 2}; ClientToScreen(g_window, &at); g_play_open(at); } return;
    case A_CHAT_TIMES: g_chat_times = !g_chat_times; break;
    case A_PMENU_CLOSE: g_pmenu = -1; break;
    case A_PMENU_KEEP: return;
    case A_PMENU_ITEM: beta_player_action(arg); break;
    case A_INV_ACCEPT: case A_INV_DECLINE: beta_invite_action(a); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_DM_TAB: case A_DM_FOCUS: case A_DM_CLOSE: case A_DM_STYLE: case A_DM_ADD: case A_DM_SEND: case A_DM_JOIN: case A_CHAT_PARTY: case A_CHAT_RAIL_KEEP:
    case A_DM_PICK: case A_DM_PICK_ITEM: case A_DM_PICK_KEEP: case A_DM_DRAG: case A_SPLIT:
    case A_CR_KEEP: case A_CR_STEP: case A_CR_CANCEL: case A_CR_GO:
      beta_dm_action(a, arg); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_MENTION: mention_complete(arg); return;
    case A_REACT_LINE: return;   // hovering a message (its react button shows); a click on the line itself does nothing
    case A_REACT_QUICK: case A_MSG_TRANSLATE: case A_MSG_REPLY: case A_MSG_MORE: case A_MSG_CANCEL: beta_msg_action(a, arg); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_CHAT_DELETE: if (arg >= 0 && arg < (int)g_react_line_ids.size()) launcher::yglobby::public_chat_delete(g_react_line_ids[arg]); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_REACT_ADD: case A_REACT_CHIP: beta_react_action(a, arg); InvalidateRect(g_window, nullptr, FALSE); return;
    case A_CHAT_NEWEST: g_pub_scroll = 0; break;   // the chat's "Newest" button: back to the latest lines
    case A_PLAYER_MENU: if (g_beta && ((arg >= kChatHitBase && arg - kChatHitBase < (int)g_chat_hit_codes.size()) ||
                                       (arg >= 0 && arg < (int)g_player_hit_codes.size()))) {   // PF2: pin the displayed identity, not a live list index
        const std::wstring code = arg >= kChatHitBase ? g_chat_hit_codes[arg - kChatHitBase] : g_player_hit_codes[arg];
        if (arg >= kChatHitBase) { g_pmenu_stub = {}; g_pmenu_stub.code = code; g_pmenu_stub.name = g_chat_hit_names[arg - kChatHitBase]; g_pmenu_stub.main = launcher::yglobby::main_of_user(code); }
        if (code.empty()) return;
        g_pmenu_user = code;
        const POINT p = g_click;
        g_pmenu = arg; g_pmenu_x = p.x * 96.0 / dpi() - 190; g_pmenu_y = p.y * 96.0 / dpi() - 8;
        break;
      }
      if (arg >= 0 && arg < (int)d.players.size()) {
        const auto& pl = d.players[arg]; const std::string user(pl.code.begin(), pl.code.end());
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 3, L10(L"Challenge in a YouGame room").c_str());
        // A message through YouGame itself (owner 11-29: anyone can message anyone from the launcher): their YouGame
        // page, whose Message button opens YouGame's own chat with them. Only a real username (a YouGame handle).
        const bool can_message = !user.empty() && user.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") == std::string::npos;
        if (can_message) AppendMenuW(m, MF_STRING, 4, fill(L"Message {} on YouGame", pl.name).c_str());
        if (pl.link == 1) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, fill(L"You and {} are friends", pl.name).c_str());
        else if (pl.link == 2) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L10(L"Friend request sent").c_str());
        else if (pl.link == 3) AppendMenuW(m, MF_STRING, 2, fill(L"Accept {}'s friend request", pl.name).c_str());
        else AppendMenuW(m, MF_STRING, 1, fill(L"Add {} as a friend", pl.name).c_str());
        POINT p{}; GetCursorPos(&p);
        const int pick = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_window, nullptr); DestroyMenu(m);
        if (pick == 4 && can_message) {
          const std::wstring url = L"https://yougame.co/u/" + std::wstring(user.begin(), user.end());
          ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          toast(fill(L"Opening {}'s YouGame page: press Message there.", pl.name));
        }
        if (pick == 3 && !launcher::yglobby::repeat_press()) {
          // Your lobby in the game with this player invited (owner 12-01), the same lobby the list shows on top.
          std::wstring say;
          launcher::yglobby::challenge(user, &say);
          toast(say);
        }
        if ((pick == 1 || pick == 2) && !user.empty())
          launcher::yglobby::friend_action(user, pick == 2, [](const std::wstring& say) { if (g_window) PostMessageW(g_window, WM_APP + 3, 0, (LPARAM)new std::wstring(say)); });
      } return;
    case A_ADD_TYPED: { wchar_t b[40] = {}; if (g_search) GetWindowTextW(g_search, b, 39); std::string user; for (wchar_t c : std::wstring(b)) if (c > 32 && c < 127) user += (char)std::tolower(c);
      if (!user.empty()) launcher::yglobby::friend_action(user, false, [](const std::wstring& say) { if (g_window) PostMessageW(g_window, WM_APP + 3, 0, (LPARAM)new std::wstring(say)); });
      return; }
    case A_SIGN_IN:   // the launcher's own sign-in window, as the status line's YouGame does (player report 11-29: the
                      // card's browser code link said it worked in the browser and the launcher never heard of it)
      if (g_cb.status_click) g_cb.status_click(1);
      break;
    case A_JOIN_PARTY:
      if (arg >= 0 && arg < (int)g_party_codes.size()) launcher::yglobby::join(g_party_codes[arg], 0, toast);
      return;
    case A_PLAY_LISTED: {
      const launcher::yougame::Allowed listed = launcher::yougame::listed_older();
      if (!listed.version.empty() && g_play_listed) toast(g_play_listed(listed.version));
      InvalidateRect(g_window, nullptr, FALSE);
      return;
    }
    case A_MY_MAIN: { POINT p{}; GetCursorPos(&p); launcher::yglobby::pick_main(g_window, p); break; }
    case A_TOOL:
      if(arg>=4) { PostMessageW(g_main,WM_APP+184,arg==4?9:arg,0); return; }
      if (arg == 0 && g_cb.settings) g_cb.settings();
      if (arg == 1 && g_cb.look_menu) g_cb.look_menu();
      if (arg == 2 && g_cb.send_logs) g_cb.send_logs();
      // The community Discord (owner 11-30, as the Brawl Online look has it, without its bell).
      if (arg == 3) ShellExecuteW(nullptr, L"open", L"https://discord.gg/nw9h5uj4K9", nullptr, nullptr, SW_SHOWNORMAL);
      return;
  }
  InvalidateRect(g_window, nullptr, FALSE);
}

LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case kPassRetryMsg: {   // a room asked for its password (beta_party): ask, then join it again with it
      const std::string code = std::exchange(g_pass_retry_code, std::string());
      if (code.empty()) return 0;
      std::string pass;
      if (!launcher::yglobby::ask_room_password(&pass)) { toast(L"Join cancelled."); return 0; }
      launcher::yglobby::set_party_pass(code, pass);
      launcher::yglobby::note_room_locked(code);
      g_party_error_shown = {};
      launcher::room::open(code, 0, false, launcher::room::kPublic, pass);
      InvalidateRect(w, nullptr, FALSE);
      return 0;
    }
    case WM_DROPFILES: return SendMessageW(GetParent(w), WM_DROPFILES, wp, lp);   // the launcher's own handler
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps); LARGE_INTEGER t = now_qpc(); paint(dc); g_paint_ms[5] = ms_since(t); EndPaint(w, &ps); paint_note(); return 0; }
    case WM_PRINT: case WM_PRINTCLIENT: paint((HDC)wp);
      for (HWND e : {g_code, g_search, g_live_search, g_dm_edit}) if (m == WM_PRINT && e && IsWindowVisible(e)) {
        RECT r{}; GetWindowRect(e, &r); MapWindowPoints(nullptr, w, (POINT*)&r, 2); const int s = SaveDC((HDC)wp);
        POINT o{}; GetViewportOrgEx((HDC)wp, &o); SetViewportOrgEx((HDC)wp, o.x + r.left, o.y + r.top, nullptr);
        SendMessageW(e, WM_PRINT, wp, PRF_CLIENT | PRF_ERASEBKGND); RestoreDC((HDC)wp, s); }
      return 0;
    case WM_ACTIVATEAPP: case WM_SHOWWINDOW:   // back on screen: the tag moves again at once
      if (!IsRectEmpty(&g_tag_rect) && launcher::yglobby::tag_animating() && tag_should_move()) { SetTimer(w, kTagTimer, 33, nullptr); InvalidateRect(w, &g_tag_rect, FALSE); }
      break;
    case WM_TIMER:
      if (wp == kGlowTimer) {
        if (GetTickCount64()-glow_start>=3600 || !IsWindowVisible(w)) KillTimer(w,wp);
        if (IsRectEmpty(&g_glow_rect)) InvalidateRect(w,nullptr,FALSE); else InvalidateRect(w,&g_glow_rect,FALSE);
        return 0;
      }
      if (wp == kPressTimer) {
        if (g_press_held && !g_press_script && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) press_release();
        if (!g_press_held && press_depth() <= 0) KillTimer(w, wp);
        // Only the pressed button's pixels (Phoenix's rule: an animation never repaints the whole window).
        RECT pr{};
        for (const auto& x : g_hits) if (x.act == g_press_act && x.arg == g_press_arg) pr = x.r;
        if (IsRectEmpty(&pr)) InvalidateRect(w, nullptr, FALSE);
        else { InflateRect(&pr, X(4), X(4)); InvalidateRect(w, &pr, FALSE); }
        return 0;
      }
      if (wp == kTagTimer) { if (tag_should_move() && !g_tag_shots.empty()) move_tags(w); else KillTimer(w, wp); return 0; }
      if (wp == kNativePartyTimer) {
        static bool had_party = false;
        const bool active = g_beta && launcher::yglobby::dm_style() == 1 && launcher::yglobby::game_lobby().active;
        if (active || had_party) InvalidateRect(w, nullptr, FALSE);
        had_party = active;
        return 0;
      }
      KillTimer(w, wp); InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_APP + 1: InvalidateRect(w, nullptr, FALSE); return 0;   // the lobby's worker learned something
    case WM_APP + 91: { std::unique_ptr<std::pair<std::string, std::wstring>> job((std::pair<std::string, std::wstring>*)lp);
      invite_to_party(job->first, job->second); InvalidateRect(w, nullptr, FALSE); return 0; }
    case WM_APP + 92: { std::unique_ptr<std::string> code((std::string*)lp);
      if (party_join(*code)) toast(L"You joined the room. The host's Start opens everyone's game.");
      InvalidateRect(w, nullptr, FALSE); return 0; }
    case WM_APP + 3: { std::unique_ptr<std::wstring> say((std::wstring*)lp); toast(*say); return 0; }   // a friend request's answer
    case WM_COMMAND: if ((HWND)lp==g_live_search && HIWORD(wp)==EN_CHANGE) {g_list_scroll.skip=0; InvalidateRect(w,nullptr,FALSE);return 0;}
      if ((HWND)lp == g_search && HIWORD(wp) == EN_CHANGE) { g_rail_scroll.skip = 0; InvalidateRect(w, nullptr, FALSE); } return 0;
    case WM_MOUSEWHEEL: {
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)}; ScreenToClient(w, &p);
      if (const bool in_chat = PtInRect(&g_pub_area, p); wheel(p, GET_WHEEL_DELTA_WPARAM(wp))) { if (in_chat) invalidate_chat(w); else InvalidateRect(w, nullptr, FALSE); }
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (g_sel_drag) {   // a drag over the chat's messages: the selection follows the pointer (owner 12-18)
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) g_sel_drag = false;
        else {
          const POINT q{(short)LOWORD(lp), (short)HIWORD(lp)};
          if (std::abs(q.x - g_sel_from.x) + std::abs(q.y - g_sel_from.y) > 4) g_sel_moved = true;
          const std::string id = sel_row_at(q.y * 96.0 / dpi());
          if (!id.empty() && id != g_sel_b) g_sel_b = id;
          invalidate_chat(w);
          return 0;
        }
      }
      if (g_split_drag) {   // M8 / M10: the divider between the rooms and the chat follows the pointer while held
        const bool held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (g_press_script && g_press_held);
        if (!held) { g_split_drag = false; if (GetCapture() == w) ReleaseCapture(); InvalidateRect(w, nullptr, FALSE); }
        else { split_to((short)LOWORD(lp) * 96.0 / dpi()); InvalidateRect(w, nullptr, FALSE); return 0; }
      }
      if (!g_dm_drag.empty()) {   // a chat window follows the pointer while its header is held
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) { g_dm_drag.clear(); if (GetCapture() == w) ReleaseCapture(); InvalidateRect(w, nullptr, FALSE); }
        else {
          POINT now{}; GetCursorPos(&now);
          auto& off = g_dm_off[g_dm_drag];
          off.first += (now.x - g_dm_drag_at.x) * 96.0 / dpi(); off.second += (now.y - g_dm_drag_at.y) * 96.0 / dpi();
          g_dm_drag_at = now; InvalidateRect(w, nullptr, FALSE); return 0;
        }
      }
      // Scripted hidden test runs: only the script's moves (marked 0x4000) count; the hidden desktop's own pointer
      // sends moves of its own that would clear the hover the script set.
      if (static const bool script_run = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT"); script_run && !(wp & 0x4000)) return 0;
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)}; int hot = -1;
      for (int i = 0; i < (int)g_hits.size(); ++i) if (PtInRect(&g_hits[i].r, p)) hot = i;
      if (hot != g_hot) {
        // A hover that only changes the chat (a message's react button, a chip, an @ suggestion) repaints the chat only.
        auto chat_only = [](int act) { return act == -1 || act == A_REACT_LINE || act == A_REACT_ADD || act == A_REACT_CHIP || act == A_MENTION || act == A_CHAT_DELETE ||
                                     act == A_REACT_QUICK || act == A_MSG_TRANSLATE || act == A_MSG_REPLY || act == A_MSG_MORE; };
        const int new_act = hot >= 0 ? g_hits[hot].act : -1;
        const bool local = chat_only(g_hot_act) && chat_only(new_act) && PtInRect(&g_chat_panel, p) && g_pmenu < 0 && !g_pick_open;
        g_hot = hot; g_hot_act = new_act; g_hot_arg = hot >= 0 ? g_hits[hot].arg : 0;
        if (local) invalidate_chat(w); else InvalidateRect(w, nullptr, FALSE);
      }
      // Scripted hidden test runs have no real pointer over the window (leave would come at once): hover stays.
      static const bool scripted = std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_SCRIPT");
      if (!g_tracking && !scripted) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0}; TrackMouseEvent(&t); g_tracking = true; }
      return 0;
    }
    case WM_KEYDOWN:   // Ctrl+C copies the chat messages selected with a drag; Esc lets the selection go
      if (wp == 'C' && (GetKeyState(VK_CONTROL) & 0x8000) && !g_sel_copy.empty()) { if (sel_copy_to_clipboard(w)) toast(L"Copied"); return 0; }
      if (wp == VK_ESCAPE && !g_sel_a.empty()) { sel_clear(); invalidate_chat(w); return 0; }
      break;
    case WM_MOUSELEAVE: g_tracking = false; if (g_hot >= 0) { g_hot = -1; g_hot_act = -1; InvalidateRect(w, nullptr, FALSE); } return 0;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        const HCURSOR h = launcher::melee_look::hand_now(g_hot >= 0, HIWORD(lp));
        if (launcher::pad::hand_shown()) { SetCursor(nullptr); return TRUE; }   // one hand: the controller's
        if (h) { SetCursor(h); return TRUE; }
        if (g_hot >= 0) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
      }
      break;
    case WM_LBUTTONDOWN: {
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
      g_click = p;
      // A press on a message in the public chat (not on a name, button or chip) starts a selection (owner 12-18).
      if (g_beta && PtInRect(&g_pub_area, p) && !(wp & 0x4000)) {
        int top_act = -1;
        for (int i = (int)g_hits.size() - 1; i >= 0; --i) if (PtInRect(&g_hits[i].r, p)) { top_act = g_hits[i].act; break; }
        if (top_act == -1 || top_act == A_REACT_LINE) {
          const std::string id = sel_row_at(p.y * 96.0 / dpi());
          if (!id.empty()) {
            g_sel_a = g_sel_b = id; g_sel_drag = true; g_sel_moved = false; g_sel_from = p;
            SetCapture(w); SetFocus(w); invalidate_chat(w);
            return 0;
          }
        }
      }
      if (!g_sel_a.empty()) { sel_clear(); invalidate_chat(w); }
      if (g_pick_open) {
        const auto hover = std::find_if(g_hits.rbegin(), g_hits.rend(), [&](const auto& h) { return PtInRect(&h.r, p); });
        if (hover == g_hits.rend() || (hover->act != A_DM_PICK && hover->act != A_DM_PICK_KEEP && hover->act != A_DM_PICK_ITEM)) {
          g_pick_open = false;
          InvalidateRect(w, nullptr, FALSE);
        }
      }
      if (std::getenv("MELEE_LAUNCHER_TEST")) {   // test runs: which button a click reached (launcher-script.log)
        int found = -1; for (int i = (int)g_hits.size() - 1; i >= 0; --i) if (PtInRect(&g_hits[i].r, p)) { found = i; break; }
        if (FILE* f = std::fopen("launcher-script.log", "ab")) {
          std::fprintf(f, "  skin click %ld,%ld: %d hits, act %d arg %d, dialog %d\n", p.x, p.y, (int)g_hits.size(),
                       found >= 0 ? g_hits[found].act : -1, found >= 0 ? g_hits[found].arg : -1, beta_create_showing() ? 1 : 0);
          std::fclose(f);
        }
      }
      for (int i = (int)g_hits.size() - 1; i >= 0; --i) if (PtInRect(&g_hits[i].r, p)) {
        const int pa = g_hits[i].act, pg = g_hits[i].arg;
        g_press_act = pa; g_press_arg = pg; g_press_held = true; g_press_t0 = GetTickCount64();
        // No mouse capture (player report 11-30: Create room did nothing): a menu the button opens needs the mouse.
        // The press lets go on the button-up, or on its timer once the button is no longer down.
        g_press_script = (wp & 0x4000) != 0;
        SetTimer(w, kPressTimer, 15, nullptr);
        InvalidateRect(w, nullptr, FALSE); UpdateWindow(w);   // it shows going down before what it opens
        act(pa, pg);
        if (!(wp & 0x4000) && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) { press_release(); if (GetCapture() == w) ReleaseCapture(); }   // a menu took the release
        InvalidateRect(w, nullptr, FALSE);
        break;
      }
      return 0;
    }
    case WM_LBUTTONUP:
      if (std::exchange(g_sel_drag, false)) {   // a click without a drag selects nothing
        if (!g_sel_moved) sel_clear();
        if (GetCapture() == w) ReleaseCapture();
        invalidate_chat(w);
        return 0;
      }
      g_dm_drag.clear(); if (std::exchange(g_split_drag, false) && g_main) SetTimer(g_main, 0x5A1E, 300, nullptr);   // the divider saved (launcher.ini roomsplit)
      press_release(); if (GetCapture() == w) ReleaseCapture(); InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_RBUTTONDOWN: {   // the lobby beta: a right click on a player opens their menu (PF2)
      if (!g_beta) break;
      POINT p{(short)LOWORD(lp), (short)HIWORD(lp)};
      g_click = p;
      for (int i = (int)g_hits.size() - 1; i >= 0; --i) if (PtInRect(&g_hits[i].r, p)) {
        if (g_hits[i].act == A_PLAYER_MENU) act(A_PLAYER_MENU, g_hits[i].arg);
        else if (g_hits[i].act == A_REACT_LINE || g_hits[i].act == A_REACT_QUICK || g_hits[i].act == A_MSG_MORE) beta_msg_action(A_MSG_MORE, g_hits[i].act == A_REACT_QUICK ? g_hits[i].arg / 3 : g_hits[i].arg);
        else if (g_pmenu >= 0) { g_pmenu = -1; InvalidateRect(w, nullptr, FALSE); }
        break;
      }
      return 0;
    }
    case WM_CAPTURECHANGED: press_release(); InvalidateRect(w, nullptr, FALSE); return 0;
    case WM_CTLCOLOREDIT: { HDC dc = (HDC)wp; SetTextColor(dc, P.text); SetBkColor(dc, P.page); static HBRUSH b1 = nullptr; static COLORREF c1 = 0;
      if (!b1 || c1 != P.page) { if (b1) DeleteObject(b1); b1 = CreateSolidBrush(P.page); c1 = P.page; }
      return (LRESULT)b1; }
    case WM_SIZE: InvalidateRect(w, nullptr, FALSE); return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}
}  // namespace

void init(HWND main_window, const Callbacks& callbacks) {
  g_main = main_window; { auto busy = std::move(g_cb.busy); g_cb = callbacks; if (!g_cb.busy) g_cb.busy = std::move(busy); }   // set_busy may come first
  if (!g_gdiplus) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdiplus, &in, nullptr); }
  WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"MeleeUnlockedSkin"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassW(&wc);
  g_elo = launcher::yglobby::elo();
  if (const char* pg = std::getenv("MELEE_LAUNCHER_TEST") ? std::getenv("MELEE_LAUNCHER_TEST_SKIN_PAGE") : nullptr) g_page = std::string(pg) == "spectate" ? 1 : 0;   // test runs only
}
void show() {
  if (!g_main) return;
  g_compact = false;
  RECT client{}; GetClientRect(g_main, &client);
  if (!g_window) {
    g_window = CreateWindowExW(WS_EX_ACCEPTFILES, L"MeleeUnlockedSkin", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, client.right, client.bottom, g_main, nullptr, GetModuleHandleW(nullptr), nullptr);
    fonts();
    g_code = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    g_live_search = CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_AUTOHSCROLL,0,0,10,10,g_window,nullptr,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(g_live_search,EM_SETCUEBANNER,TRUE,(LPARAM)L"Search players");
    SendMessageW(g_live_search,EM_LIMITTEXT,64,0);
    g_search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    for (HWND e : {g_code, g_search, g_live_search, g_dm_edit}) SendMessageW(e, WM_SETFONT, (WPARAM)g_f13, FALSE);
    SendMessageW(g_code, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Room name, code or invite link").c_str()); SendMessageW(g_code, EM_LIMITTEXT, 512, 0);
    SetWindowSubclass(g_code, [](HWND e, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
      // the launcher's dialog loop keeps Enter for itself unless the box asks for it
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_RETURN) return DLGC_WANTALLKEYS;
      if (m == WM_KEYDOWN && wp == VK_RETURN) { act(A_JOIN_CODE, 0); return 0; }
      if (m == WM_CHAR && (wp == L'\r' || wp == L'\n')) return 0;   // no beep
      return DefSubclassProc(e, m, wp, lp);
    }, 1, 0);
    SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Search players").c_str()); SendMessageW(g_search, EM_LIMITTEXT, 30, 0);
    g_pub_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    g_cr_pass = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g_cr_pass, WM_SETFONT, (WPARAM)g_f13, FALSE); SendMessageW(g_cr_pass, EM_LIMITTEXT, 24, 0);   // YouGame: at most 24
    SendMessageW(g_pub_edit, WM_SETFONT, (WPARAM)g_f13, FALSE); SendMessageW(g_pub_edit, EM_LIMITTEXT, 60000, 0);   // the chat's own limit is counted (chat_limit), so a paste is never cut
    SendMessageW(g_pub_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Message everyone").c_str());
    SetWindowSubclass(g_pub_edit, [](HWND e, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
      if (m == WM_PAINT) {   // owner 12-14: a finished @name in the box shows as the same pill as in the chat (as Discord)
        const LRESULT done = DefSubclassProc(e, m, wp, lp);
        std::wstring t(GetWindowTextLengthW(e) + 1, L'\0'); t.resize(GetWindowTextW(e, t.data(), (int)t.size()));
        DWORD s0 = 0, s1 = 0; SendMessageW(e, EM_GETSEL, (WPARAM)&s0, (LPARAM)&s1);
        HDC dc = GetDC(e); HideCaret(e);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(e, WM_GETFONT, 0, 0));
        RECT client{}; GetClientRect(e, &client);
        TEXTMETRICW tm{}; GetTextMetricsW(dc, &tm);
        for (size_t i = 0; i < t.size(); ++i) {
          if (t[i] != L'@' || (i > 0 && !iswspace(t[i - 1]))) continue;
          size_t j = i + 1; while (j < t.size() && !iswspace(t[j]) && t[j] != kLineMark) ++j;
          if (j == i + 1 || j >= t.size()) { i = j; continue; }   // a name still being typed stays plain
          if (s0 != s1 && s0 < j && s1 > i) { i = j; continue; }   // selected: Windows' own highlight shows
          const LRESULT p0 = SendMessageW(e, EM_POSFROMCHAR, i, 0);
          if (p0 == -1) { i = j; continue; }
          const int x0 = (short)LOWORD(p0), y0 = (short)HIWORD(p0);
          const std::wstring word = t.substr(i, j - i);
          SIZE sz{}; GetTextExtentPoint32W(dc, word.c_str(), (int)word.size(), &sz);
          if (x0 + sz.cx < 0 || x0 > client.right) { i = j; continue; }
          HBRUSH brush = CreateSolidBrush(RGB(0x3D, 0x42, 0x7E)); HGDIOBJ ob = SelectObject(dc, brush), op = SelectObject(dc, GetStockObject(NULL_PEN));
          RoundRect(dc, x0 - 2, y0, x0 + sz.cx + 3, y0 + tm.tmHeight + 1, tm.tmHeight / 2, tm.tmHeight / 2);
          SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(brush);
          SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(0xC9, 0xCD, 0xFF));
          TextOutW(dc, x0, y0, word.c_str(), (int)word.size());
          i = j;
        }
        SelectObject(dc, of); ShowCaret(e); ReleaseDC(e, dc);
        return done;
      }
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_RETURN) return DLGC_WANTALLKEYS;
      // Ctrl+C in the box with nothing selected in it: the chat messages selected with a drag (owner 12-18)
      if (m == WM_KEYDOWN && wp == 'C' && (GetKeyState(VK_CONTROL) & 0x8000) && !g_sel_copy.empty()) {
        DWORD s0 = 0, s1 = 0; SendMessageW(e, EM_GETSEL, (WPARAM)&s0, (LPARAM)&s1);
        if (s0 == s1) { if (sel_copy_to_clipboard(GetParent(e))) toast(L"Copied"); return 0; }
      }
      // Tab: the next channel (All, Party, each friend's conversation; owner 12-08)
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_TAB) return DLGC_WANTALLKEYS;
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_ESCAPE && (!g_edit_id.empty() || !g_reply_to.empty())) return DLGC_WANTALLKEYS;
      if (m == WM_KEYDOWN && wp == VK_ESCAPE && (!g_edit_id.empty() || !g_reply_to.empty())) {   // Esc: no reply, no edit
        if (!g_edit_id.empty()) SetWindowTextW(e, L"");
        g_edit_id.clear(); g_reply_to.clear(); g_reply_name.clear(); if (g_window) InvalidateRect(g_window, nullptr, FALSE); return 0;
      }
      if (m == WM_CHAR && wp == 27) return 0;
      if (m == WM_KEYDOWN && wp == VK_TAB) { if (!mention_complete(g_mention_sel)) pub_chan_next(); return 0; }   // Tab: a name being typed after @ first
      if (m == WM_CHAR && wp == L'\t') return 0;
      if (m == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN)) {   // the @ list open: move its highlight
        mention_refresh();
        if (!g_mention_hits.empty()) {
          const int n = (int)g_mention_hits.size();
          g_mention_sel = (g_mention_sel + (wp == VK_DOWN ? 1 : n - 1)) % n;
          if (g_window) InvalidateRect(g_window, nullptr, FALSE);
          return 0;
        }
      }
      if ((m == WM_KEYUP || m == WM_CHAR) && g_window) invalidate_chat(g_window);   // the @ suggestions follow the typing (inside the chat)
      if (m == WM_KEYUP || m == WM_CHAR || m == WM_LBUTTONUP || m == WM_SETTEXT || m == EM_REPLACESEL) InvalidateRect(e, nullptr, FALSE);   // the @name pills drawn again
      if (m == WM_KEYDOWN && wp == VK_RETURN) {   // Enter sends to the channel shown: public chat (YouGame's #general), party, a friend
        if (mention_complete(g_mention_sel)) return 0;   // a name being typed after @: Enter finishes it first (as Discord)
        const std::wstring text = launcher::emoji::with_codes(box_text(e));   // ":wave:" typed is sent as the emoji (owner 12-15)
        const wchar_t* buf = text.c_str();
        if (const int lim = chat_limit(); lim > 0 && (int)text.size() > lim) { MessageBeep(MB_OK); return 0; }   // the red count says by how much
        if (!g_edit_id.empty()) {   // editing your own message: Enter saves it
          if (buf[0]) launcher::yglobby::edit_message(g_edit_id, chat_pieces(text).empty() ? text : chat_pieces(text)[0]);
          g_edit_id.clear(); SetWindowTextW(e, L""); if (g_window) InvalidateRect(g_window, nullptr, FALSE); return 0;
        }
        if (buf[0] && !g_reply_to.empty() && pub_chan_label() == L"[All]") {   // a reply: the name first, for chats without threads
          std::wstring t = buf;
          if (!g_reply_name.empty() && _wcsnicmp(t.c_str(), (L"@" + g_reply_name).c_str(), g_reply_name.size() + 1) != 0) t = L"@" + g_reply_name + L" " + t;
          launcher::yglobby::public_chat_send(t, g_reply_to);
          g_reply_to.clear(); g_reply_name.clear(); SetWindowTextW(e, L""); if (g_window) InvalidateRect(g_window, nullptr, FALSE); return 0;
        }
        if (buf[0]) {
          if (!pub_chan_send(buf)) for (const auto& piece : chat_pieces(text)) launcher::yglobby::public_chat_send(piece);
          SetWindowTextW(e, L"");
        }
        return 0;
      }
      if (m == WM_PASTE) {   // every line of a paste (a one-line box keeps only the first): breaks become the mark
        if (OpenClipboard(e)) {
          std::wstring t;
          if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (const wchar_t* p = (const wchar_t*)GlobalLock(h)) { t = p; GlobalUnlock(h); }
          CloseClipboard();
          std::wstring out; out.reserve(t.size());
          for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == L'\r') { out.push_back(kLineMark); if (i + 1 < t.size() && t[i + 1] == L'\n') ++i; }
            else if (t[i] == L'\n') out.push_back(kLineMark);
            else if (t[i] == L'\t') out.push_back(L' ');
            else out.push_back(t[i]);
          }
          while (!out.empty() && out.back() == kLineMark) out.pop_back();
          SendMessageW(e, EM_REPLACESEL, TRUE, (LPARAM)out.c_str());
          if (g_window) invalidate_chat(g_window);
        }
        return 0;
      }
      if (m == WM_CHAR && (wp == L'\r' || wp == L'\n')) return 0;
      return DefSubclassProc(e, m, wp, lp);
    }, 3, 0);
    g_dm_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g_dm_edit, WM_SETFONT, (WPARAM)g_f13, FALSE); SendMessageW(g_dm_edit, EM_LIMITTEXT, 2000, 0);
    SetWindowSubclass(g_dm_edit, [](HWND e, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
      if (m == WM_GETDLGCODE && lp && ((MSG*)lp)->message == WM_KEYDOWN && ((MSG*)lp)->wParam == VK_RETURN) return DLGC_WANTALLKEYS;
      if (m == WM_KEYDOWN && wp == VK_RETURN) { act(A_DM_SEND, 0); return 0; }   // Enter sends
      if (m == WM_CHAR && (wp == L'\r' || wp == L'\n')) return 0;
      // Owner 12-04: emoji typed or picked showed in black and white (the box's GDI). Its text is drawn here with the
      // chat's colour text (launcher_skin_beta.inl ctext); the box keeps the caret, the keys and the scrolling.
      if (m == WM_ERASEBKGND) return 1;
      auto draw_box = [e](HDC dc) {   // the box's text in colour, into dc (its painting and the hidden captures' print)
        RECT rc{}; GetClientRect(e, &rc);
        HDC mem = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
        HGDIOBJ old = SelectObject(mem, bm);
        HBRUSH bg = CreateSolidBrush(g_party_chat_scope.empty() ? P.page : kPf13PartyInput); FillRect(mem, &rc, bg); DeleteObject(bg);
        const int n = GetWindowTextLengthW(e);
        std::wstring t(n, L'\0'); if (n > 0) GetWindowTextW(e, t.data(), n + 1);
        if (t.empty()) {
          if (GetFocus() != e) { HGDIOBJ f = SelectObject(mem, g_f13); SetBkMode(mem, TRANSPARENT); SetTextColor(mem, P.dim);
            const std::wstring cue = L10(g_party_chat_scope.empty() ? L"Message" : L"Message your party...");
            TextOutW(mem, 0, 0, cue.c_str(), (int)cue.size()); SelectObject(mem, f); }
        } else {
          const LRESULT at = SendMessageW(e, EM_POSFROMCHAR, 0, 0);   // the first character's place (left of 0 when scrolled)
          const float x0 = at == -1 ? 0.0f : (float)(short)LOWORD(at);
          TEXTMETRICW tm{}; HGDIOBJ f = SelectObject(mem, g_f13); GetTextMetricsW(mem, &tm); SelectObject(mem, f);
          ctext::draw(mem, t, x0, -1.0f, (float)(tm.tmHeight - tm.tmInternalLeading), 100000.0f, P.text);
        }
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bm); DeleteDC(mem);
      };
      if (m == WM_PRINT || m == WM_PRINTCLIENT) { draw_box((HDC)wp); return 0; }
      if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(e, &ps);
        HideCaret(e); draw_box(dc); ShowCaret(e);
        EndPaint(e, &ps);
        return 0;
      }
      if (m == WM_CHAR || m == WM_KEYDOWN || m == WM_PASTE || m == WM_CUT || m == WM_UNDO || m == WM_SETTEXT ||
          m == EM_REPLACESEL || m == WM_SETFOCUS || m == WM_KILLFOCUS || (m == WM_MOUSEMOVE && (wp & MK_LBUTTON))) {
        const LRESULT r = DefSubclassProc(e, m, wp, lp);   // the box drew its own (black and white) text: over it at once
        InvalidateRect(e, nullptr, FALSE); UpdateWindow(e);
        return r;
      }
      return DefSubclassProc(e, m, wp, lp);
    }, 2, 0);
  }
  // Nothing of the Classic look may draw over the skin: its controls go hidden, and any shown again later is
  // clipped under it (the skin stays on top of its siblings).
  for (HWND c = GetWindow(g_main, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
    if (c == g_window) continue;
    SetWindowLongPtrW(c, GWL_STYLE, GetWindowLongPtrW(c, GWL_STYLE) | WS_CLIPSIBLINGS);
    if (IsWindowVisible(c)) { ShowWindow(c, SW_HIDE); g_hidden.push_back(c); }
  }
  SetWindowPos(g_window, HWND_TOP, 0, 0, client.right, client.bottom, SWP_NOACTIVATE);
  ShowWindow(g_window, SW_SHOW); InvalidateRect(g_window, nullptr, FALSE);
  SetTimer(g_window, kNativePartyTimer, 500, nullptr);
  launcher::yglobby::attach_view(g_window);
}
void hide() {
  if (g_window) { KillTimer(g_window, kNativePartyTimer); ShowWindow(g_window, SW_HIDE); }
  for (HWND c : g_hidden) if (IsWindow(c)) ShowWindow(c, SW_SHOWNA);
  g_hidden.clear();
}
bool shown() { return g_window && IsWindowVisible(g_window); }
void repaint() { if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
void set_play_menu(std::function<bool()> has, std::function<std::wstring()> name, std::function<void(POINT)> open) {
  g_play_has = std::move(has); g_play_name = std::move(name); g_play_open = std::move(open);
}
void set_busy(std::function<bool()> busy) { g_cb.busy = std::move(busy); repaint(); }
void set_beta_switch(std::function<void()> toggle) { g_beta_toggle = std::move(toggle); repaint(); }
bool dismiss_create() {
  if (!shown() || !g_beta || !beta_create_showing()) return false;
  act(A_CR_CANCEL, 0);
  SetFocus(g_window);
  return true;
}
void set_sb_downloads_switch(bool on, std::function<void()> toggle) {
  g_sb_downloads = on;
  g_sb_downloads_toggle = std::move(toggle);
  repaint();
}
void set_sb_downloads(bool on) { g_sb_downloads = on; repaint(); }
bool is_compact() { return g_compact; }
namespace {
// Draws for another window in its pixels: the skin's units at that window's own DPI while it lasts.
struct PxScope { int saved; explicit PxScope(HWND w) : saved(g_fit_dpi) { g_fit_dpi = GetDpiForWindow(w ? w : g_main); fonts(); palette(); } ~PxScope() { g_fit_dpi = saved; } };
double U(int px) { return px * 96.0 / dpi(); }
}
Look look() { palette(); return {P.page_top, P.page, P.raised, P.line_strong, P.text, P.text2, P.dim, P.accent, kOk, kAmber}; }
void page_background(HDC dc, HWND w, RECT c) {
  PxScope k(w);
  TRIVERTEX v[2] = {{c.left, c.top, (COLOR16)(GetRValue(P.page_top) << 8), (COLOR16)(GetGValue(P.page_top) << 8), (COLOR16)(GetBValue(P.page_top) << 8), 0},
                    {c.right, std::min(c.bottom, (LONG)X(320)), (COLOR16)(GetRValue(P.page) << 8), (COLOR16)(GetGValue(P.page) << 8), (COLOR16)(GetBValue(P.page) << 8), 0}};
  GRADIENT_RECT g{0, 1}; GradientFill(dc, v, 2, &g, 1, GRADIENT_FILL_RECT_V);
  if (c.bottom > X(320)) { RECT rest{c.left, X(320), c.right, c.bottom}; HBRUSH b = CreateSolidBrush(P.page); FillRect(dc, &rest, b); DeleteObject(b); }
}
void nav_icon(HDC dc,HWND window,int group,int x,int y,COLORREF color){
  PxScope scope(window);
  const int ids[]={I_PLAY,I_EYE,I_BUILD,I_DISCORD,I_RULES,I_GLOBE,I_RULES,I_FRIEND,I_FILM,I_PEOPLE,I_PERSON,I_GEAR};
  icon(dc,ids[std::clamp(group,0,11)],U(x),U(y),16,color);
}
void heading(HDC dc, HWND w, const std::wstring& s, int x, int y) { PxScope k(w); mt(dc, s, U(x), U(y), 40, RGB(255, 255, 255), 0, 12); }
void melee_text(HDC dc, HWND w, const std::wstring& s, int x, int y, double size, COLORREF c, int max_w) { PxScope k(w); mt(dc, s, U(x), U(y), size, c, max_w > 0 ? U(max_w) : 0); }
int melee_width(HDC dc, HWND w, const std::wstring& s, double size) { PxScope k(w); return mw(dc, s, size); }
void card(HDC dc, HWND w, RECT r) { PxScope k(w); fill_box(dc, U(r.left), U(r.top), U(r.right - r.left), U(r.bottom - r.top), 10, P.raised); }
void button(HDC dc, HWND w, RECT r, const std::wstring& label, bool accent, bool down, bool disabled) {
  // One kind of button: Melee's frame and font, the accent for the chosen or main action, the raised panel colour for
  // the others (as the sidebar's selected page), dim when it can't be pressed; the label keeps room on both sides.
  PxScope k(w);
  const double x = U(r.left), y = U(r.top), bw = U(r.right - r.left), bh = U(r.bottom - r.top);
  const COLORREF top = accent && !disabled ? (down ? P.accent2 : P.accent) : down ? P.page : P.raised;
  const COLORREF bot = accent && !disabled ? P.accent2 : down ? P.page : P.raised;
  const COLORREF rim = accent && !disabled ? P.rim : disabled ? P.soft_page : P.line_strong;
  if (!launcher::melee_look::button(dc, r, top, bot, rim, true, true)) { fill_box(dc, x, y, bw, bh, 6, top); if (!accent || disabled) line_box(dc, x, y, bw, bh, 6, rim); }
  const double pad = std::min(10.0, bw * 0.05), n = std::min(accent ? 36.0 : 20.0, bh * 0.68);   // small buttons: bigger label, less side room
  mt(dc, label, x + pad, y + (bh - n * 0.78) / 2, n, disabled ? P.dim : accent ? RGB(255, 255, 255) : P.text, bw - 2 * pad, 0, DT_CENTER);
}
void set_rail_art(HBITMAP bitmap, int w, int h) { g_art = bitmap; g_art_w = w; g_art_h = h; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
void fit() {   // the launcher window changed size: cover it again
  if (!shown()) return;
  RECT client{}; GetClientRect(g_main, &client);
  SetWindowPos(g_window, HWND_TOP, 0, 0, g_compact ? MulDiv(190, GetDpiForWindow(g_main), 96) : client.right, client.bottom, SWP_NOACTIVATE);
}
void compact(int nav) {
  if (!g_main) return;
  if (!g_window) show();
  const int rail = MulDiv(190, GetDpiForWindow(g_main), 96);
  // The launcher's own rail controls go back (under this sidebar); the page's own are the launcher's to show.
  for (HWND c : g_hidden) if (IsWindow(c)) { RECT r{}; GetWindowRect(c, &r); MapWindowPoints(nullptr, g_main, (POINT*)&r, 2); if (r.left < rail) ShowWindow(c, SW_SHOWNA); }
  g_hidden.clear();
  for (HWND e : {g_code, g_search, g_live_search, g_dm_edit}) if (e) ShowWindow(e, SW_HIDE);
  g_compact = true; g_compact_nav = nav;
  RECT client{}; GetClientRect(g_main, &client);
  SetWindowPos(g_window, HWND_TOP, 0, 0, rail, client.bottom, SWP_NOACTIVATE | SWP_SHOWWINDOW); InvalidateRect(g_window, nullptr, FALSE);
}
void set_color(COLORREF theme) { g_theme = theme; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
bool gpu_accel() { return g_gpu_accel; }
void set_gpu_accel(bool on) { g_gpu_accel = on; }
bool chat_times() { return g_chat_times; }
void set_chat_times(bool enabled) { g_chat_times = enabled; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
void set_beta(bool on) { g_beta = on; if (!on) g_pmenu = -1; if (g_window) InvalidateRect(g_window, nullptr, FALSE); }
bool beta() { return g_beta; }

}  // namespace launcher::skin
