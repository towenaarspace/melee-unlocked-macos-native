// The Windows window and drawing names the YouGame lobby file (port/app/launcher_yglobby.cpp) uses, for the Linux
// launcher core only. That file holds the lobby's data (YouGame's players, rooms, queues, the sign-in by code, direct
// messages, public chat) beside its GDI page; Linux compiles it unchanged for the data and draws the page in Qt. So
// every window, paint and GDI+ call here is a no-op that is never reached on Linux: init(HWND), open() and paint() are
// not called. What the data half does need is real: the worker's wake-up (PostMessageW to the view the Qt launcher
// attaches, kLinuxView), the per-user folder (SHGetKnownFolderPath, kept owner-only), and the stored sign-in
// (CryptProtectData: the bytes as they are, in that owner-only folder; Linux has no per-user encryption to call).
// Not part of compat/: the game never sees these names.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "windows.h"
#include <cstdlib>
#include <cstring>
#include <cwchar>
#ifdef __APPLE__
#include <filesystem>
#endif
#include <string>
#include <sys/stat.h>

typedef void* HDC;
typedef void* HFONT;
typedef void* HBRUSH;
typedef void* HBITMAP;
typedef void* HGDIOBJ;
typedef void* HICON;
typedef void* HCURSOR;
typedef void* HMONITOR;
typedef void* PVOID;
typedef DWORD COLORREF;
#ifndef RGB
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#endif
#define GetRValue(c) ((BYTE)(c))
#define GetGValue(c) ((BYTE)(((WORD)(c)) >> 8))
#define GetBValue(c) ((BYTE)((c) >> 16))

// The Qt launcher's lobby view: the lobby worker posts WM_APP + 1 to it, which wakes the core's tick.
inline HWND const kLinuxView = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x4C56));   // "LV"
namespace core { void wake(); }

#ifndef WM_APP
#define WM_APP 0x8000
#endif
enum : UINT {
  WM_SIZE = 0x0005, WM_ACTIVATE = 0x0006, WM_SETFOCUS_ = 0x0007, WM_PAINT = 0x000F, WM_ERASEBKGND = 0x0014,
  WM_SETCURSOR = 0x0020, WM_SETFONT = 0x0030, WM_GETDLGCODE = 0x0087, WM_KEYDOWN = 0x0100, WM_CHAR = 0x0102,
  WM_TIMER = 0x0113, WM_CTLCOLOREDIT = 0x0133, WM_MOUSEMOVE = 0x0200, WM_LBUTTONDOWN = 0x0201, WM_MOUSEWHEEL = 0x020A,
  WM_DROPFILES = 0x0233, WM_MOUSELEAVE = 0x02A3, WM_PRINT = 0x0317, WM_PRINTCLIENT = 0x0318, WM_QUIT = 0x0012,
  WA_INACTIVE = 0, HTCLIENT = 1, SW_SHOWNA = 8, SW_HIDE_ = 0, SRCCOPY = 0x00CC0020, TRANSPARENT = 1,
  DT_LEFT = 0, DT_CENTER = 1, DT_RIGHT = 2, DT_VCENTER = 4, DT_SINGLELINE = 0x20, DT_NOPREFIX = 0x800,
  DT_END_ELLIPSIS = 0x8000, DT_CALCRECT = 0x400, DT_WORDBREAK = 0x10,
  FW_NORMAL = 400, FW_SEMIBOLD = 600, FW_BOLD = 700, PRF_CLIENT = 4, PRF_ERASEBKGND = 8,
  EM_LIMITTEXT = 0x00C5, EM_SETCUEBANNER = 0x1501, ES_AUTOHSCROLL = 0x80, CS_DROPSHADOW = 0x20000,
  GA_ROOT = 2, MONITOR_DEFAULTTONEAREST = 2, TME_LEAVE = 2, WHEEL_DELTA = 120, MK_LBUTTON = 1,
  DLGC_WANTALLKEYS = 4, VK_RETURN_ = 0x0D, CRYPTPROTECT_UI_FORBIDDEN = 1, BI_RGB = 0, DIB_RGB_COLORS = 0,
};
#define WS_POPUP 0x80000000u
#define WS_CHILD 0x40000000u
#define WS_VISIBLE 0x10000000u
#define WS_CLIPCHILDREN 0x02000000u
#define WS_BORDER 0x00800000u
#define WS_EX_TOPMOST 0x8u
#define WS_EX_ACCEPTFILES 0x10u
#define WS_EX_TOOLWINDOW 0x80u
#define IDC_ARROW ((LPCWSTR)32512)
#define IDC_HAND ((LPCWSTR)32649)
#define GET_WHEEL_DELTA_WPARAM(w) ((short)(((WPARAM)(w) >> 16) & 0xFFFF))
#define GET_X_LPARAM(l) ((int)(short)((l) & 0xFFFF))
#define GET_Y_LPARAM(l) ((int)(short)(((l) >> 16) & 0xFFFF))
#ifndef MAKEINTRESOURCEW
#define MAKEINTRESOURCEW(i) ((LPCWSTR)(uintptr_t)(i))
#endif

typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef LRESULT (*SUBCLASSPROC)(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
struct WNDCLASSW { UINT style = 0; WNDPROC lpfnWndProc = nullptr; int cbClsExtra = 0, cbWndExtra = 0; HINSTANCE hInstance = nullptr;
                   HICON hIcon = nullptr; HCURSOR hCursor = nullptr; HBRUSH hbrBackground = nullptr; LPCWSTR lpszMenuName = nullptr, lpszClassName = nullptr; };
struct PAINTSTRUCT { HDC hdc = nullptr; BOOL fErase = 0; RECT rcPaint{}; };
struct MSG { HWND hwnd = nullptr; UINT message = 0; WPARAM wParam = 0; LPARAM lParam = 0; DWORD time = 0; POINT pt{}; };
struct TRACKMOUSEEVENT { DWORD cbSize = 0, dwFlags = 0; HWND hwndTrack = nullptr; DWORD dwHoverTime = 0; };
struct MONITORINFO { DWORD cbSize = 0; RECT rcMonitor{}, rcWork{}; DWORD dwFlags = 0; };
struct BITMAPINFO { BITMAPINFOHEADER bmiHeader; DWORD bmiColors[1]; };
struct DATA_BLOB { DWORD cbData; BYTE* pbData; };
struct IStream { void Release() { delete this; } std::string bytes; };

// ---- windows, messages, painting: never reached on Linux

inline unsigned short RegisterClassW(const WNDCLASSW*) { return 1; }
inline HWND CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, void*, HINSTANCE, void*) { return nullptr; }
inline BOOL DestroyWindow(HWND) { return TRUE; }
inline LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM) { return 0; }
inline LRESULT DefSubclassProc(HWND, UINT, WPARAM, LPARAM) { return 0; }
inline BOOL SetWindowSubclass(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR) { return TRUE; }
inline BOOL ShowWindow(HWND, int) { return TRUE; }
inline BOOL MoveWindow(HWND, int, int, int, int, BOOL) { return TRUE; }
inline BOOL IsWindow(HWND w) { return w == kLinuxView; }
inline BOOL IsWindowVisible(HWND w) { return w == kLinuxView; }
inline BOOL IsIconic(HWND) { return FALSE; }
inline HWND GetParent(HWND) { return nullptr; }
inline HWND GetAncestor(HWND, UINT) { return nullptr; }
inline HWND SetFocus(HWND) { return nullptr; }
inline BOOL SetForegroundWindow(HWND) { return TRUE; }
inline BOOL GetClientRect(HWND, RECT* r) { *r = RECT{0, 0, 0, 0}; return TRUE; }
inline BOOL GetWindowRect(HWND, RECT* r) { *r = RECT{0, 0, 0, 0}; return TRUE; }
inline int GetWindowTextW(HWND, LPWSTR s, int n) { if (n > 0) s[0] = 0; return 0; }
inline int MapWindowPoints(HWND, HWND, POINT*, UINT) { return 0; }
inline BOOL ScreenToClient(HWND, POINT*) { return TRUE; }
inline BOOL GetCursorPos(POINT* p) { *p = POINT{0, 0}; return TRUE; }
inline UINT GetDpiForWindow(HWND) { return 96; }
inline HMONITOR MonitorFromPoint(POINT, DWORD) { return nullptr; }
inline BOOL GetMonitorInfoW(HMONITOR, MONITORINFO* m) { m->rcWork = m->rcMonitor = RECT{0, 0, 1920, 1080}; return TRUE; }
inline BOOL InvalidateRect(HWND w, const RECT*, BOOL) { if (w == kLinuxView) core::wake(); return TRUE; }
inline BOOL PostMessageW(HWND w, UINT, WPARAM, LPARAM) { if (w == kLinuxView) core::wake(); return TRUE; }
inline LRESULT SendMessageW(HWND, UINT, WPARAM, LPARAM) { return 0; }
inline BOOL GetMessageW(MSG*, HWND, UINT, UINT) { return FALSE; }
inline BOOL TranslateMessage(const MSG*) { return TRUE; }
inline LRESULT DispatchMessageW(const MSG*) { return 0; }
inline void PostQuitMessage(int) {}
inline UINT_PTR SetTimer(HWND, UINT_PTR id, UINT, void*) { return id; }
inline BOOL KillTimer(HWND, UINT_PTR) { return TRUE; }
inline BOOL TrackMouseEvent(TRACKMOUSEEVENT*) { return TRUE; }
inline HCURSOR LoadCursorW(HINSTANCE, LPCWSTR) { return nullptr; }
#define LoadCursor LoadCursorW
inline HCURSOR SetCursor(HCURSOR) { return nullptr; }
inline HDC BeginPaint(HWND, PAINTSTRUCT* ps) { ps->hdc = nullptr; return nullptr; }
inline BOOL EndPaint(HWND, const PAINTSTRUCT*) { return TRUE; }
inline HDC GetDC(HWND) { return nullptr; }
inline int ReleaseDC(HWND, HDC) { return 1; }
inline HDC CreateCompatibleDC(HDC) { return nullptr; }
inline HBITMAP CreateCompatibleBitmap(HDC, int, int) { return nullptr; }
inline HBITMAP CreateDIBSection(HDC, const BITMAPINFO*, UINT, void** bits, HANDLE, DWORD) { if (bits) *bits = nullptr; return nullptr; }
inline BOOL DeleteDC(HDC) { return TRUE; }
inline BOOL DeleteObject(HGDIOBJ) { return TRUE; }
inline HGDIOBJ SelectObject(HDC, HGDIOBJ) { return nullptr; }
inline BOOL BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD) { return TRUE; }
inline BOOL GdiFlush() { return TRUE; }
inline int SaveDC(HDC) { return 1; }
inline BOOL RestoreDC(HDC, int) { return TRUE; }
inline BOOL GetViewportOrgEx(HDC, POINT* p) { if (p) *p = POINT{0, 0}; return TRUE; }
inline BOOL SetViewportOrgEx(HDC, int, int, POINT* p) { if (p) *p = POINT{0, 0}; return TRUE; }
inline COLORREF SetTextColor(HDC, COLORREF c) { return c; }
inline COLORREF SetBkColor(HDC, COLORREF c) { return c; }
inline int SetBkMode(HDC, int m) { return m; }
inline HFONT CreateFontW(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR) { return nullptr; }
inline HBRUSH CreateSolidBrush(COLORREF) { return nullptr; }
inline int FillRect(HDC, const RECT*, HBRUSH) { return 1; }
inline int DrawTextW(HDC, LPCWSTR, int, RECT*, UINT) { return 0; }
struct SIZE { LONG cx, cy; };
inline BOOL GetTextExtentPoint32W(HDC, LPCWSTR, int n, SIZE* s) { s->cx = n * 7; s->cy = 14; return TRUE; }
inline BOOL DrawIconEx(HDC, int, int, HICON, int, int, UINT, HBRUSH, UINT) { return TRUE; }
inline BOOL DestroyIcon(HICON) { return TRUE; }
inline BOOL PtInRect(const RECT* r, POINT p) { return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom; }
inline BOOL EqualRect(const RECT* a, const RECT* b) { return std::memcmp(a, b, sizeof(RECT)) == 0; }
inline int MulDiv(int a, int b, int c) { return c ? int((long long)a * b / c) : -1; }

// TaskDialogIndirect (the "which player" chooser): never shown on Linux; the first choice is not taken (-1).
struct TASKDIALOG_BUTTON { int nButtonID; LPCWSTR pszButtonText; };
struct TASKDIALOGCONFIG { UINT cbSize; HWND hwndParent; HINSTANCE hInstance; DWORD dwFlags, dwCommonButtons; LPCWSTR pszWindowTitle;
                          LPCWSTR pszMainIcon; LPCWSTR pszMainInstruction, pszContent; UINT cButtons; const TASKDIALOG_BUTTON* pButtons;
                          int nDefaultButton; };
enum : DWORD { TDF_ALLOW_DIALOG_CANCELLATION = 8, TDF_POSITION_RELATIVE_TO_WINDOW = 0x1000, TDCBF_CANCEL_BUTTON = 8 };
#define TD_INFORMATION_ICON ((LPCWSTR)(uintptr_t)0xFFFD)
inline HRESULT TaskDialogIndirect(const TASKDIALOGCONFIG*, int* button, int*, BOOL*) { if (button) *button = 0; return E_FAIL; }

// The room password box (1.0.72, launcher_yglobby.cpp ask_room_password): Windows builds a dialog in memory and runs it
// with DialogBoxIndirectParamW, whose LPARAM is the std::string the password goes into. Here that call asks the Qt
// launcher's own box instead (core::yglobby::set_password_prompt), and only for a dialog titled "Room password":
// any other dialog the Windows file might add later answers Cancel until Linux draws it. The dialog's procedure is
// never run, so the other names are no-ops.
#pragma pack(push, 2)
struct DLGTEMPLATE { DWORD style, dwExtendedStyle; WORD cdit; short x, y, cx, cy; };
struct DLGITEMTEMPLATE { DWORD style, dwExtendedStyle; short x, y, cx, cy; WORD id; };
#pragma pack(pop)
typedef INT_PTR (*DLGPROC)(HWND, UINT, WPARAM, LPARAM);
enum : UINT { WM_INITDIALOG = 0x0110, WM_COMMAND = 0x0111, SWP_NOSIZE = 1, SWP_NOZORDER = 4 };
enum : DWORD { DS_SETFONT = 0x40, DS_MODALFRAME = 0x80, WS_CAPTION = 0x00C00000u, WS_SYSMENU = 0x00080000u, WS_TABSTOP = 0x00010000u,
               SS_LEFT = 0, ES_PASSWORD = 0x20, BS_PUSHBUTTON = 0, BS_DEFPUSHBUTTON = 1 };
#define DWLP_USER 16
inline LONG_PTR SetWindowLongPtrW(HWND, int, LONG_PTR) { return 0; }
inline LONG_PTR GetWindowLongPtrW(HWND, int) { return 0; }
inline LRESULT SendDlgItemMessageW(HWND, int, UINT, WPARAM, LPARAM) { return 0; }
inline HWND GetDesktopWindow() { return nullptr; }
inline HWND GetDlgItem(HWND, int) { return nullptr; }
inline BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return TRUE; }
inline UINT GetDlgItemTextW(HWND, int, LPWSTR s, int n) { if (n > 0) s[0] = 0; return 0; }
inline BOOL MessageBeep(UINT) { return TRUE; }
inline BOOL EndDialog(HWND, INT_PTR) { return TRUE; }
namespace core::yglobby { bool ask_password_for_dialog(std::string* out); }
inline INT_PTR DialogBoxIndirectParamW(HINSTANCE, const DLGTEMPLATE* d, HWND, DLGPROC, LPARAM lp) {
  // The template's menu and class (one WORD each, 0), then its title as 16-bit characters.
  const WORD* w = reinterpret_cast<const WORD*>(d + 1) + 2;
  std::wstring title;
  while (*w && title.size() < 64) title += (wchar_t)*w++;
  if (title != L"Room password" || !lp) return 0;
  return core::yglobby::ask_password_for_dialog(reinterpret_cast<std::string*>(lp)) ? 1 : 0;
}

// ---- what the data half really uses
inline void CoTaskMemFree(void* p) { std::free(p); }
inline void* LocalFree(void* p) { std::free(p); return nullptr; }
struct KNOWNFOLDERID_COMPAT { int which; };
inline const KNOWNFOLDERID_COMPAT FOLDERID_LocalAppData{1};
// $XDG_DATA_HOME (else ~/.local/share). Its "Melee Unlocked" folder, where the lobby keeps the sign-in and the avatar
// cache, is made owner-only (0700) here, before anything is written to it.
inline HRESULT SHGetKnownFolderPath(const KNOWNFOLDERID_COMPAT&, DWORD, HANDLE, wchar_t** out) {
  std::string base;
#ifdef __APPLE__
  if (const char* h = std::getenv("HOME"); h && *h) base = std::string(h) + "/Library/Application Support";   // the Mac's own
  else return E_FAIL;
#else
  if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x == '/') base = x;
  else if (const char* h = std::getenv("HOME"); h && *h) base = std::string(h) + "/.local/share";
  else return E_FAIL;
#endif
  const std::string ours = base + "/Melee Unlocked";
  ::mkdir(base.c_str(), 0700);
  ::mkdir(ours.c_str(), 0700);
  ::chmod(ours.c_str(), 0700);
#ifdef __APPLE__
  // The lobby reconstructs this path from wide characters when restoring a profile.
  const auto w = std::filesystem::u8path(base).wstring();
#else
  const std::wstring w(base.begin(), base.end());
#endif
  auto* p = static_cast<wchar_t*>(std::malloc((w.size() + 1) * sizeof(wchar_t)));
  if (!p) return E_FAIL;
  std::wmemcpy(p, w.c_str(), w.size() + 1);
  *out = p;
  return S_OK;
}
inline BOOL CryptProtectData(DATA_BLOB* in, LPCWSTR, void*, void*, void*, DWORD, DATA_BLOB* out) {
  out->cbData = in->cbData;
  out->pbData = static_cast<BYTE*>(std::malloc(in->cbData ? in->cbData : 1));
  if (!out->pbData) return FALSE;
  if (in->cbData) std::memcpy(out->pbData, in->pbData, in->cbData);
  return TRUE;
}
inline BOOL CryptUnprotectData(DATA_BLOB* in, LPWSTR*, void*, void*, void*, DWORD, DATA_BLOB* out) {
  return CryptProtectData(in, nullptr, nullptr, nullptr, nullptr, 0, out);
}
inline IStream* SHCreateMemStream(const BYTE* p, UINT n) { auto* s = new IStream; s->bytes.assign((const char*)p, n); return s; }

// ---- more drawing, from launcher_theme.h and launcher_melee_look.h: never reached on Linux
typedef void* HPEN;
typedef void* HRGN;
enum : UINT { NULL_PEN = 8, NULL_BRUSH = 5, DI_NORMAL = 3, CLEARTYPE_QUALITY = 5, DEFAULT_CHARSET = 1, IMAGE_ICON = 1,
              LR_DEFAULTCOLOR = 0, LR_SHARED = 0x8000, GRADIENT_FILL_RECT_V = 1, GRADIENT_FILL_RECT_H = 0, AC_SRC_OVER = 0,
              AC_SRC_ALPHA = 1, PS_GEOMETRIC = 0x10000, PS_USERSTYLE = 7, PS_ENDCAP_FLAT = 0x200, OUT_DEFAULT_PRECIS = 0, CLIP_DEFAULT_PRECIS = 0, DEFAULT_PITCH = 0, BS_SOLID = 0, PS_SOLID = 0 };
struct LOGFONTW { LONG lfHeight = 0, lfWidth = 0, lfEscapement = 0, lfOrientation = 0, lfWeight = 0; BYTE lfItalic = 0, lfUnderline = 0,
                  lfStrikeOut = 0, lfCharSet = 0, lfOutPrecision = 0, lfClipPrecision = 0, lfQuality = 0, lfPitchAndFamily = 0;
                  WCHAR lfFaceName[32] = {}; };
struct LOGBRUSH { UINT lbStyle; COLORREF lbColor; ULONG_PTR lbHatch; };
struct TRIVERTEX { LONG x, y; USHORT Red, Green, Blue, Alpha; };
struct GRADIENT_RECT { ULONG UpperLeft, LowerRight; };
struct BLENDFUNCTION { BYTE BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat; };
inline HGDIOBJ GetStockObject(int) { return nullptr; }
inline HFONT CreateFontIndirectW(const LOGFONTW*) { return nullptr; }
inline HPEN CreatePen(int, int, COLORREF) { return nullptr; }
inline HPEN ExtCreatePen(DWORD, DWORD, const LOGBRUSH*, DWORD, const DWORD*) { return nullptr; }
typedef USHORT COLOR16;
inline HANDLE LoadImageW(HINSTANCE, LPCWSTR, UINT, int, int, UINT) { return nullptr; }
inline BOOL GradientFill(HDC, TRIVERTEX*, ULONG, void*, ULONG, ULONG) { return TRUE; }
inline BOOL AlphaBlend(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION) { return TRUE; }
inline BOOL Ellipse(HDC, int, int, int, int) { return TRUE; }
inline BOOL RoundRect(HDC, int, int, int, int, int, int) { return TRUE; }
inline BOOL Rectangle(HDC, int, int, int, int) { return TRUE; }
inline BOOL MoveToEx(HDC, int, int, POINT*) { return TRUE; }
inline BOOL LineTo(HDC, int, int) { return TRUE; }
inline BOOL Polygon(HDC, const POINT*, int) { return TRUE; }
inline int FrameRect(HDC, const RECT*, HBRUSH) { return 1; }
inline HRGN CreateRoundRectRgn(int, int, int, int, int, int) { return nullptr; }
inline HRGN CreateRectRgn(int, int, int, int) { return nullptr; }
inline int SelectClipRgn(HDC, HRGN) { return 1; }
inline BOOL TextOutW(HDC, int, int, LPCWSTR, int) { return TRUE; }
inline UINT SetTextAlign(HDC, UINT a) { return a; }
inline BOOL OffsetRect(RECT* r, int x, int y) { r->left += x; r->right += x; r->top += y; r->bottom += y; return TRUE; }
inline BOOL InflateRect(RECT* r, int x, int y) { r->left -= x; r->right += x; r->top -= y; r->bottom += y; return TRUE; }
inline BOOL SetRect(RECT* r, int a, int b, int c, int d) { *r = RECT{a, b, c, d}; return TRUE; }
inline BOOL IntersectRect(RECT* o, const RECT* a, const RECT* b) {
  o->left = a->left > b->left ? a->left : b->left; o->top = a->top > b->top ? a->top : b->top;
  o->right = a->right < b->right ? a->right : b->right; o->bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
  if (o->left >= o->right || o->top >= o->bottom) { *o = RECT{0, 0, 0, 0}; return FALSE; } return TRUE; }
