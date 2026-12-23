// "Beta: new lobby system" (launcher_beta.h, owner 12-04): the Brawl Online look's Play page and rail as the owner's
// picks RS7 (rooms with open seats and coloured settings, a chat column with join cards) and PF2 (your party on top
// of the rail, friends then everyone, a right-click menu on a player). Included by launcher_skin.cpp inside its
// namespace; nothing here runs unless the beta is on. Data is the same lobby feed as the stable page: rooms, players
// and your game's room (User/lobby-now.json). Public chat needs YouGame (not live yet): the typing line says so.
// SPDX-License-Identifier: GPL-2.0-or-later

// g_beta, g_chat_times and the player menu's g_pmenu are declared at the top of launcher_skin.cpp.
// The chat's join cards: each public room the first time this launcher saw it open, in that order.
struct SeenRoom { std::wstring code; SYSTEMTIME at{}; int64_t time_ms = 0; bool announce = false; };
std::vector<SeenRoom> g_seen_rooms;
bool g_seen_room_directory = false;

// LR5: every setting as a coloured word, each once (mode purple, seats and format cyan, 20XX orange, items green,
// tap jump blue, stocks pink).
const COLORREF kWordSeats = RGB(0x6C, 0xD6, 0xEA), kWord20xx = RGB(0xF2, 0xA6, 0x5A),
               kWordItems = RGB(0x7F, 0xDB, 0x8B), kWordTap = RGB(0x8F, 0xB4, 0xFF), kWordStocks = RGB(0xFF, 0x93, 0xCB);
COLORREF rs7_colour(int rgb) {
  const int selected = (GetRValue(g_theme) << 16) | (GetGValue(g_theme) << 8) | GetBValue(g_theme);
  const int tint = room_theme::tint(rgb, selected);
  return RGB((tint >> 16) & 255, (tint >> 8) & 255, tint & 255);
}
COLORREF word_colour(const std::wstring& w0) {
  std::wstring w = w0; for (auto& c : w) c = (wchar_t)towlower(c);
  if (w.find(L"20xx") != std::wstring::npos) return kWord20xx;
  if (w.find(L"item") != std::wstring::npos) return kWordItems;
  if (w.find(L"tap jump") != std::wstring::npos) return kWordTap;
  if (w.find(L"wavedash") != std::wstring::npos || w.find(L"wall jump") != std::wstring::npos ||
      w.find(L"buffer") != std::wstring::npos || w.find(L"stick") != std::wstring::npos)
    return rs7_colour(0xC4AFF9);
  if (w.find(L"stock") != std::wstring::npos) return kWordStocks;
  if (w.find(L"seat") != std::wstring::npos || w.find(L"bo") == 0 || w.find(L"ft") == 0 || w.find(L"v") == 1) return kWordSeats;
  return kWordSeats;
}
std::wstring mode_word(const launcher::yglobby::Room& r) {
  if (r.native_mode == L"squad") return L"Squad Strike";
  if (r.native_mode == L"triples" || r.size == 6) return r.mode == 1 ? L"3v3" : L"FFA";
  return r.mode == 1 ? L"Teams" : r.mode == 2 ? L"FFA" : L"1v1";
}
// The room's rules, split into words ("Items off, Tap jump off" -> two), "Standard" dropped (it says nothing).
std::vector<std::wstring> rule_words(const std::wstring& rules) {
  std::vector<std::wstring> out; std::wstring cur;
  auto push = [&] { while (!cur.empty() && cur.front() == L' ') cur.erase(0, 1); while (!cur.empty() && cur.back() == L' ') cur.pop_back();
                    if (!cur.empty() && cur != L"Standard") out.push_back(cur); cur.clear(); };
  for (wchar_t c : rules) { if (c == L',' || c == L';' || c == L'·' || c == L'|') push(); else cur += c; }
  push(); return out;
}
using RoomWords = std::vector<std::pair<std::wstring, COLORREF>>;
RoomWords published_words(const launcher::yglobby::Room& room) {
  RoomWords words{{mode_word(room), rs7_colour(0xA09AFF)}};
  auto add = [&](const std::wstring& text) {
    if (std::none_of(words.begin(), words.end(), [&](const auto& word) { return _wcsicmp(word.first.c_str(), text.c_str()) == 0; }))
      words.push_back({text, word_colour(text)});
  };
  for (const auto& w : rule_words(room.rules)) add(w);
  for (const auto& w : room_attributes::labels(room.attributes)) add(std::wstring(w.begin(), w.end()));
  return words;
}
// One line of coloured words after `x`, each once; cut where the room ends. Returns the end.
double words_line(HDC dc, const std::vector<std::pair<std::wstring, COLORREF>>& words, double x, double y, double right) {
  for (size_t i = 0; i < words.size(); ++i) {
    const double w = text_w(dc, g_f12, words[i].first) * 96.0 / dpi();
    // 12-06 (the M8 / M10 divider narrows the rows): a setting that does not fit whole is left out, never cut
    if (i) { const double dw = text_w(dc, g_f12, kDot) * 96.0 / dpi(); if (x + dw + w > right) break; x += tx(dc, kDot, x, y, g_f12, P.dim) * 96.0 / dpi(); }
    if (x + w > right) { tx(dc, words[i].first, x, y, g_f12, words[i].second, std::max(8.0, right - x)); return right; }
    x += tx(dc, words[i].first, x, y, g_f12, words[i].second) * 96.0 / dpi();
  }
  return x;
}
std::vector<RoomWords> wrap_room_words(HDC dc, const RoomWords& words, double first_width, double width) {
  std::vector<RoomWords> rows(1);
  const double dot_width = text_w(dc, g_f12, kDot) * 96.0 / dpi();
  double available = first_width;
  for (const auto& word : words) {
    const double w = text_w(dc, g_f12, word.first) * 96.0 / dpi();
    if ((!rows.back().empty() && w + dot_width > available) ||
        (rows.size() == 1 && rows.back().empty() && w > available && width > available)) {
      rows.emplace_back();
      available = width;
    }
    if (!rows.back().empty()) available -= dot_width;
    rows.back().push_back(word);
    available -= w;
  }
  return rows;
}
// An open seat: a dashed ring (RS6), in mockup coordinates.
void open_seat(HDC dc, double x, double y, double d) {
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  const double k = dpi() / 96.0; Gdiplus::Pen pen(gc(P.dim, 200), (float)(1.2 * k)); pen.SetDashStyle(Gdiplus::DashStyleDash);
  g.DrawEllipse(&pen, (float)((x + 0.6) * k), (float)((y + 0.6) * k), (float)((d - 1.2) * k), (float)((d - 1.2) * k));
}
// Who is in, then a ring per open seat; "vs" between the sides of a team room. As many seats as the room has, up to
// the 8 a launcher party room holds (12-21 owner screenshot: "3/8", "8 seats" and six rings, a "vs" in an FFA room).
constexpr int kMostSeatsShown = 8;
double seats(HDC dc, const launcher::yglobby::Room& r, double x, double y, double px, double right, bool paint = true) {
  const int size = std::clamp(r.size, 1, kMostSeatsShown), in = std::clamp(r.players, 0, size);
  const int half = r.mode == 1 || size == 6 ? size / 2 : 0;
  for (int k = 0; k < size && x + px <= right; ++k) {
    if (half && k == half) {
      x += 3;
      x += (paint ? tx(dc, L"vs", x, y + (px - 15) / 2, g_f12, P.dim) : text_w(dc, g_f12, L"vs")) * 96.0 / dpi() + 3;
    }
    if (k < in) {
      int main = k < (int)r.members.size() ? r.members[k] : -1;
      // Owner 12-14 ("why can't I see their character icons"): a seat the room does not say, from that player's own main.
      if (main < 0 && k < (int)r.member_names.size()) main = launcher::yglobby::main_of_user(r.member_names[k]);
      if (paint) avatar(dc, main, x, y, px, std::string(), main < 0 && k == 0 ? (r.host.empty() ? r.name : r.host) : std::wstring());
    } else if (paint) open_seat(dc, x, y, px);
    x += px + 3;
  }
  return x;
}
// A chat time (owner 12-09: "chat doesn't show date and am/pm"): "2:30 PM" today, "Yesterday 2:30 PM", else "Dec 8 2:30 PM".
std::wstring chat_stamp(std::time_t secs) {
  std::tm t{}, now{};
  const std::time_t now_s = std::time(nullptr);
  if (secs <= 0 || localtime_s(&t, &secs) != 0 || localtime_s(&now, &now_s) != 0) return {};
  wchar_t b[40]{};
  const int h = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
  const wchar_t* ap = t.tm_hour < 12 ? L"AM" : L"PM";
  std::tm y = now; y.tm_mday -= 1; y.tm_hour = 12; std::mktime(&y);
  static const wchar_t* kMon[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
  if (t.tm_year == now.tm_year && t.tm_yday == now.tm_yday) swprintf_s(b, L"%d:%02d %s", h, t.tm_min, ap);
  else if (t.tm_year == y.tm_year && t.tm_yday == y.tm_yday) swprintf_s(b, L"Yesterday %d:%02d %s", h, t.tm_min, ap);
  else swprintf_s(b, L"%s %d %d:%02d %s", kMon[t.tm_mon % 12], t.tm_mday, h, t.tm_min, ap);
  return b;
}
std::wstring clock_text(const SYSTEMTIME& st) {
  std::tm t{}; t.tm_year = st.wYear - 1900; t.tm_mon = st.wMonth - 1; t.tm_mday = st.wDay;
  t.tm_hour = st.wHour; t.tm_min = st.wMinute; t.tm_sec = st.wSecond; t.tm_isdst = -1;
  return chat_stamp(std::mktime(&t));
}
void note_rooms(const launcher::yglobby::Data& d) {
  if (!d.known) return;
  const bool first_directory = !std::exchange(g_seen_room_directory, true);
  bool featured = false;
  for (const auto& r : d.rooms) {
    if (r.code.empty() || std::any_of(g_seen_rooms.begin(), g_seen_rooms.end(), [&](const SeenRoom& s) { return s.code == r.code; })) continue;
    SeenRoom s;
    s.code = r.code;
    GetLocalTime(&s.at);
    s.time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    // The first directory refresh is one featured room, not a burst of old announces.
    // Newly opened rooms then enter the conversation at their observed time.
    if (!r.in_game && r.players < r.size && (!first_directory || !featured)) s.announce = featured = true;
    g_seen_rooms.push_back(std::move(s));
  }
  if (g_seen_rooms.size() > 60) g_seen_rooms.erase(g_seen_rooms.begin(), g_seen_rooms.begin() + (g_seen_rooms.size() - 60));
}
const launcher::yglobby::Room* room_by_code(const launcher::yglobby::Data& d, const std::wstring& code, int* index = nullptr) {
  for (size_t i = 0; i < d.rooms.size(); ++i) if (d.rooms[i].code == code) { if (index) *index = (int)i; return &d.rooms[i]; }
  return nullptr;
}
void rs7_join_button(HDC dc, double x, double y, double w, double h, int index) {
  hit(R(x, y, w, h), A_ROOM, index);
  const bool hot = is_hot(A_ROOM, index);
  const double k = dpi() / 96.0;
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::GraphicsPath path;
  round_path(path, (x + .5) * k, (y + .5) * k, (w - 1) * k, (h - 1) * k, 5.5 * k);
  const Gdiplus::RectF bounds((float)(x*k), (float)(y*k), (float)(w*k), (float)(h*k));
  Gdiplus::LinearGradientBrush edge(bounds, gc(rs7_colour(0xA26AFF)), gc(rs7_colour(0x9256F3)), 90.0f);
  if (hot) {
    Gdiplus::LinearGradientBrush hover(bounds, gc(rs7_colour(0x6A4CB4), 150), gc(rs7_colour(0x443072), 150), 45.0f);
    g.FillPath(&hover, &path);
  }
  Gdiplus::Pen rim(&edge, (float)k);
  g.DrawPath(&rim, &path);
  tx(dc, L"Join", x, y + (h - 17) / 2, g_f13, rs7_colour(hot ? 0xEEE1FF : 0xAD7DFF), w, DT_CENTER);
}
// The row's Join / Watch / Full, as the stable page decides it.
void room_button(HDC dc, const launcher::yglobby::Room& r, int i, double x, double y, double w, double h) {
  if (r.in_game) return;   // owner 12-05 (FINAL-PICKS): no Watch until YouGame has watching; hidden, never shown broken
  else if (r.players >= r.size) { line_box(dc, x, y, w, h, 6, P.line_strong); tx(dc, L"Full", x, y + (h - 17) / 2, g_f13, P.dim, w, DT_CENTER); }
  else rs7_join_button(dc, x, y, w, h, i);
}

// ---------------------------------------------------------------- RS7: rooms (left) and chat (right)
// M8 / M10 (owner's picks): a divider between the two panels drags sideways; rooms 360 to 478 wide (chat 230 at least),
// 425 by default (RS7's). The panels span 244..964 with a 12 px gap.
bool beta_create_showing();   // the Create room dialog is open (below)
double kRoomsL = 244, kRoomsW = 425, kChatL = 681, kChatW = 283;
double g_split = 425;
bool g_split_drag = false;
void picker_button(HDC dc, double x, double y, bool pub = false);
// The open chat windows where the last paint drew them (beta_dms): the page's text boxes are windows of their own and
// showed through them (owner 12-08), so a box under one hides.
std::vector<RECT> g_dm_rects;
std::vector<std::wstring> g_spaced_names;   // spaced names an @mention may name (keep_mentions_whole, below)
bool under_dm_window(const RECT& r) { for (const auto& w : g_dm_rects) { RECT x; if (IntersectRect(&x, &w, &r)) return true; } return false; }
void split_to(double pointer_x) {
  g_split = std::clamp(pointer_x - 6 - kRoomsL, 360.0, 478.0);
}
void split_layout() { kRoomsW = g_split; kChatL = kRoomsL + kRoomsW + 12; kChatW = page_right() - kChatL; }   // the chat takes a wider window
void beta_rooms(HDC dc, const launcher::yglobby::Data& d, double rt, double rb) {
  line_box(dc, kRoomsL, rt, kRoomsW, rb - rt, 10, P.line_strong);
  mt(dc, L"Public rooms", 261, rt + 21, 23, RGB(255, 255, 255));
  // in a room: one held or still opening; a room that failed to open (offline, refused) is not one (12-13 offline test)
  const bool in_room = [] { const auto r = launcher::room::current(); return !r.code.empty() && (r.connected || r.error.empty()); }();
  // owner 12-06: "Leave room" beside "No public rooms" read as nonsense. A private party room has its own Leave on
  // the party card: no button here then; Leave room only when your room is one of the listed public rooms.
  bool listed = false;
  if (in_room) { const std::string c = launcher::room::current().code; for (const auto& r : d.rooms) if (r.code == std::wstring(c.begin(), c.end())) listed = true; }
  (void)listed;
  if (in_room && launcher::room::current().hosting() && !launcher::room::current().started) {
    // Your room (Create room, or your party): Start opens everyone's game into one Friends room (owner 12-13); dark until
    // a friend is in and every game can open. Leave room beside it.
    const auto party = launcher::room::current();
    const double cw = mw(dc, L"Start", 21) * 96.0 / dpi() + 40, cx = kRoomsL + kRoomsW - 18 - cw;
    frame_button(dc, cx, rt + 14, cw, 32, L"Start", 21, A_PARTY_START, 0, !party.can_start());
    if (!party.can_start()) hit(R(cx, rt + 14, cw, 32), A_PARTY_START, 0);   // dark still says why
    const double lw = mw(dc, L"Leave room", 17) * 96.0 / dpi() + 24;
    outline_button(dc, cx - 10 - lw, rt + 15, lw, 30, L"Leave room", false, false, A_LEAVE_ROOM, 0);
  } else {
    const wchar_t* room_label = in_room ? L"Leave room" : L"Create room";
    const double cw = mw(dc, room_label, 21) * 96.0 / dpi() + 30, cx = kRoomsL + kRoomsW - 18 - cw;
    frame_button(dc, cx, rt + 14, cw, 32, room_label, 21, in_room ? A_LEAVE_ROOM : A_CREATE);
  }
  hline(dc, kRoomsL + 1, rt + 59, kRoomsW - 2, P.soft_page);
  // Join belongs to the room directory, not to the public conversation.
  const double jy = rt + 69, jx = kRoomsL + kRoomsW - 77;
  box(dc, kRoomsL + 15, jy, kRoomsW - 30, 32, 7, &P.page, &P.line_strong);
  // The same Melee plate as Create room (owner 12-08: the outlined Join did not match the other buttons).
  frame_button(dc, jx, jy + 3, 57, 26, L"Join", 15, A_JOIN_CODE);
  if (g_code) {
    // While the divider is dragged the box hides and its words are drawn (owner 12-08: the moving box left trails by
    // Join), as a dragged chat window's box does; it comes back where the drag ends.
    if (beta_create_showing() || g_split_drag || under_dm_window(R(kRoomsL + 15, jy, kRoomsW - 30, 32))) {
      if (IsWindowVisible(g_code)) ShowWindow(g_code, SW_HIDE);
      if (g_split_drag) { wchar_t typed[256] = {}; GetWindowTextW(g_code, typed, 255);
        tx(dc, typed[0] ? std::wstring(typed) : L10(L"Name, code or invite link"), kRoomsL + 25, jy + 8, g_f13, typed[0] ? P.text : P.dim, jx - 7 - kRoomsL - 25); }
    }
    else place_edit(g_code, RECT{X(kRoomsL + 25), X(jy + 8), X(jx - 7), X(jy + 8) + X(17)});
    SendMessageW(g_code, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Name, code or invite link").c_str());
  }
  double y = rt + 110;
  if (!d.known || d.rooms.empty()) {
    RECT r = R(kRoomsL + 20, y + 30, kRoomsW - 40, 60); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring s = d.known ? L10(L"No public rooms right now. Create one!") : status_line(L"public rooms");
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
    return;
  }
  Scroll& s = g_list_scroll; s.area = R(kRoomsL, y, kRoomsW, rb - y); s.total = (int)d.rooms.size(); s.skip = std::clamp(s.skip, 0, std::max(0, s.total - 1)); s.fit = 0;
  const double right = kRoomsL + kRoomsW;
  for (int i = s.skip; i < (int)d.rooms.size(); ++i) {
    const auto& r = d.rooms[i];
    // the name and the seats stop 8 px short of the count (owner 12-04: "Luna's Friends room" ran over "4/6"); a
    // six-seat room keeps all its rings (they stopped at x 400)
    // LR5 (12-06): the count, then a status word (Waiting green, In game amber, Full dim), then the button
    const std::wstring status = r.in_game ? L"In game" : r.players >= r.size ? L"Full" : L"Waiting";
    const double stw = text_w(dc, g_f13, status) * 96.0 / dpi(), st_x = right - 75 - stw, cnt_r = st_x - 8;
    const double info_r = cnt_r - 34 - 8;
    const double sx = seats(dc, r, 261, y + 30, 18, info_r - 6, false) + 5;
    RoomWords words;
    words.push_back({r.host.empty() ? r.code : r.host, P.dim});
    if (r.build > 0 && r.build < 4) words.push_back({kBuild[r.build], kBuildCol[r.build]});
    const auto rules = published_words(r);
    words.insert(words.end(), rules.begin(), rules.end());
    if (r.size > 2 && r.size != 4 && r.mode != 1) words.push_back({std::to_wstring(r.size) + L" seats", kWordSeats});
    const auto lines = wrap_room_words(dc, words, info_r - sx, info_r - 261);
    const double row_h = 57.5 + 16 * (lines.size() - 1);
    if (y + row_h > rb - 2) break;
    ++s.fit;
    if (i > s.skip) hline(dc, kRoomsL + 1, y - 1, kRoomsW - 2, P.soft_page);
    mt(dc, r.name, 261, y + 11, 19, RGB(240, 240, 240), info_r - 261);
    seats(dc, r, 261, y + 30, 18, info_r - 6);
    for (size_t line = 0; line < lines.size(); ++line)
      words_line(dc, lines[line], line ? 261 : sx, y + 31 + 16 * line, info_r);
    // owner 12-05: the count, its dot and the button on the row's own middle (y + 28.75), measured on captures (the count
    // sat 2.5 px under the button's middle)
    tx(dc, std::to_wstring(r.players) + L"/" + std::to_wstring(r.size), cnt_r - 34, y + 18.75, g_f13, P.text2, 34, DT_RIGHT);
    tx(dc, status, st_x, y + 18.75, g_f13, r.in_game ? kAmber : r.players >= r.size ? P.dim : kOk);
    room_button(dc, r, i, right - 67, y + row_h / 2 - 13, 52, 26);
    y += row_h;
  }
  scrollbar(dc, s, right - 7, rt + 114, rb - rt - 120);
}
constexpr double kJoinCardH = 98, kJoinCardGap = 8;
double join_card_height(HDC dc, const launcher::yglobby::Data& d, const SeenRoom& seen) {
  const auto* room = room_by_code(d, seen.code);
  if (!room) return 0;
  const double width = kChatW - 38;
  return kJoinCardH + 16 * (wrap_room_words(dc, published_words(*room), width, width).size() - 1);
}
// RS7's sampled diagonal violet fill, fine rim and short shadow. Separate from the flat panel fill.
void rs7_join_face(HDC dc, double x, double y, double w, double h) {
  const COLORREF top = rs7_colour(0x4A3A8C), bottom = rs7_colour(0x2C2452), edge = rs7_colour(0x7B6FE0);
  const double k = dpi() / 96.0;
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  for (int spread = 4; spread >= 0; --spread) {
    Gdiplus::GraphicsPath shadow;
    round_path(shadow, (x - spread) * k, (y + 3 - spread) * k,
               (w + 2 * spread) * k, (h + 2 * spread) * k, (7 + spread) * k);
    Gdiplus::SolidBrush ink(Gdiplus::Color(12, 0, 0, 0));
    g.FillPath(&ink, &shadow);
  }
  Gdiplus::GraphicsPath face;
  round_path(face, (x + .5) * k, (y + .5) * k, (w - 1) * k, (h - 1) * k, 6.5 * k);
  Gdiplus::LinearGradientBrush fill(Gdiplus::RectF((float)(x*k), (float)(y*k), (float)(w*k), (float)(h*k)),
                                   gc(top), gc(bottom), 45.0f);
  Gdiplus::Pen pen(gc(edge), (float)k);
  g.FillPath(&fill, &face);
  g.DrawPath(&pen, &face);
}
// One join card (OM11 / RS7): when, who hosts, the room, its settings, its seats and Join.
double join_card(HDC dc, const launcher::yglobby::Data& d, const SeenRoom& seen, double y) {
  int index = -1; const auto* r = room_by_code(d, seen.code, &index); if (!r) return y;
  const double x = kChatL + 9, w = kChatW - 18;
  const auto rows = wrap_room_words(dc, published_words(*r), w - 20, w - 20);
  const double extra = 16 * (rows.size() - 1);
  rs7_join_face(dc, x, y, w, kJoinCardH + extra);
  double hx = x + 10;
  if (g_chat_times) hx += tx(dc, clock_text(seen.at), hx, y + 8, g_f12, P.dim) * 96.0 / dpi() + 6;
  if (r->host.empty()) tx(dc, L10(L"Public room open"), hx, y + 8, g_f13b, RGB(255, 255, 255), x + w - 10 - hx);   // YouGame names no host
  else {
    hx += tx(dc, r->host, hx, y + 8, g_f13b, RGB(255, 255, 255), x + w - 10 - hx) * 96.0 / dpi();
    tx(dc, L" is hosting", hx, y + 8, g_f13, P.text2, std::max(1.0, x + w - 10 - hx));
  }
  tx(dc, r->name, x + 10, y + 26, g_f13b, RGB(255, 255, 255), w - 20);
  for (size_t i = 0; i < rows.size(); ++i) words_line(dc, rows[i], x + 10, y + 45 + 16 * i, x + w - 10);
  double dx = x + 12;
  for (int k = 0; k < std::clamp(r->size, 1, kMostSeatsShown); ++k, dx += 10) dot(dc, dx, y + 77 + extra, 6, k < r->players ? kOk : P.line_strong);
  tx(dc, std::to_wstring(r->players) + L"/" + std::to_wstring(r->size), dx + 4, y + 69 + extra, g_f12, P.text2);
  room_button(dc, *r, index, x + w - 118, y + 67 + extra, 107, 22);
  return y + kJoinCardH + extra + kJoinCardGap;
}
const launcher::yglobby::Player* public_chat_player(const launcher::yglobby::PublicLine& line, const launcher::yglobby::Data& d) {
  if (line.mine && d.me_known) return &d.me;
  const launcher::yglobby::Player* match = nullptr;
  bool ambiguous = false;
  for (const auto& p : d.players) {
    if (!line.sender.empty() && _wcsicmp(line.sender.c_str(), p.code.c_str()) == 0) return &p;
    if (_wcsicmp(p.name.c_str(), line.name.c_str()) == 0) { ambiguous |= match != nullptr; match = &p; }
  }
  return ambiguous ? nullptr : match;
}
// A public line's body as the DMs draw theirs (agent test 12-08: :walter:, :fox: and emoji showed as plain text): icons
// for the codes, colour emoji; on the name's line when it fits, else wrapped under it. Defined after ctext.
double public_body_height(const std::wstring& body, double x, double body_x, double right, bool* inline_body);
// The Chat panel's channel (owner 12-08: "press Tab to switch between friend, party and public"): All (public), Party
// while in one, or one friend's conversation. Tab in its box goes to the next; the panel shows that channel and Enter
// sends there. Defined below the party and message drawing they reuse.
std::wstring pub_chan_label();
bool pub_chan_feed(HDC dc, double x, double top, double w, double bottom);   // false: All, the public feed
void pub_chan_next();
bool pub_chan_send(const std::wstring& text);   // false: All (the caller sends it to public chat)
void public_body_draw(HDC dc, const std::wstring& body, double x, double body_x, double right, double y, bool inline_body);
double chat_body_h(const std::wstring& body, double w);          // a chat message's text, wrapped to w (owner 12-12 look)
void chat_body_draw(HDC dc, const std::wstring& body, double x, double y, double w);
// Each @name in a chat message as laid out by chat_body_draw: the name (no @) and its box in page units (owner 12-13).
struct ChatMention { std::wstring name; double x, y, w, h; };
// Reactions (owner 12-13): the react buttons and chips drawn this paint, what the picker reacts to when opened from one.
std::vector<std::string> g_react_line_ids;                            // A_REACT_LINE / A_REACT_ADD arg -> message id
std::vector<std::pair<std::string, std::string>> g_react_chip_hits;   // A_REACT_CHIP arg -> (message id, emoji)
std::string g_pick_react_id;
// Owner 12-18 ("I can't highlight text in the chat in the launcher, need to be able to highlight and copy paste"): a drag
// over the public chat's messages selects them (whole messages), Ctrl+C copies them oldest first, a click clears it.
std::string g_sel_a, g_sel_b;                 // the messages the drag started and ended on (ids)
bool g_sel_drag = false, g_sel_moved = false;
POINT g_sel_from{};
struct SelRow { std::string id; double y0, y1; };
std::vector<SelRow> g_sel_rows;               // the messages drawn this paint (DIP), for the drag
std::wstring g_sel_copy;                      // the selection's text, made each paint
std::string sel_row_at(double y) {
  for (const auto& r : g_sel_rows) if (y >= r.y0 && y < r.y1) return r.id;
  if (!g_sel_rows.empty()) {   // past the first or last message drawn: the nearest one
    const auto lo = std::min_element(g_sel_rows.begin(), g_sel_rows.end(), [](auto& a, auto& b) { return a.y0 < b.y0; });
    const auto hi = std::max_element(g_sel_rows.begin(), g_sel_rows.end(), [](auto& a, auto& b) { return a.y1 < b.y1; });
    if (y < lo->y0) return lo->id;
    if (y >= hi->y1) return hi->id;
  }
  return {};
}
void sel_clear() { g_sel_a.clear(); g_sel_b.clear(); g_sel_copy.clear(); }
bool sel_copy_to_clipboard(HWND w) {
  if (g_sel_copy.empty() || !OpenClipboard(w)) return false;
  EmptyClipboard();
  const size_t bytes = (g_sel_copy.size() + 1) * sizeof(wchar_t);
  bool ok = false;
  if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    std::memcpy(GlobalLock(h), g_sel_copy.c_str(), bytes); GlobalUnlock(h);
    ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
    if (!ok) GlobalFree(h);
  }
  CloseClipboard();
  return ok;
}
bool g_pick_open = false;
double g_pick_x = 0, g_pick_y = 0;   // the button the panel opens over (mockup units)                                          // the picker adds a reaction to this message
void beta_react_action(int a, int arg);
struct ReactTip { std::wstring text; double x = 0, y = 0, w = 0; };
ReactTip g_react_tip;
// Defined after ctext (below): text with emoji and fighter codes, drawn the way chat draws it.
std::wstring wide_of8(const std::string& utf8);
void emoji_text_draw(HDC dc, const std::string& utf8, double x, double y, double size);
std::vector<ChatMention> chat_mentions(const std::wstring& body, double x, double y, double w);
namespace ctext { void batch_begin(RECT clip_dev); void batch_flush(HDC dc); void batch_end(HDC dc); }
void toast(const std::wstring& s);
// What the message bar and menu act on (the line as shown: edited, translated), by the same index as g_react_line_ids.
namespace ctext { void draw_emote(HDC dc, int which, int x, int y, int px); }   // defined with the chat text below
// Walter's YouGame account (owner 12-14: Walter in the lobby chat, BOT tag, his picture). Only this exact username gets
// the tag, so a player named "walter" cannot pass as him. Empty until the account exists (bugwatch/walter/lobby_walter.py).
const wchar_t* const kWalterUsernames[] = {L"retrokoala-6530"};
bool is_walter_account(const std::wstring& username) {
  if (username.empty()) return false;
  for (const wchar_t* w : kWalterUsernames) if (*w && _wcsicmp(w, username.c_str()) == 0) return true;
  return false;
}
// YouGame's own helper bot (username ygbot, unique on YouGame; owner 12-16: "rename YG Bot to YouGame Bot, give it the
// YouGame controller icon, add the Bot tag"). A display name of "YG Bot" alone is never taken for it.
bool is_yougame_bot(const std::wstring& username) { return !username.empty() && _wcsicmp(username.c_str(), L"ygbot") == 0; }
// YouGame's icon (yougame.co/icon.svg): a red rounded square, a white controller, a red plus and two red buttons.
void yougame_icon(HDC dc, double x, double y, double px) {
  const double k = px / 28.0;
  const COLORREF red = RGB(0xFF, 0x00, 0x00), white = RGB(0xFF, 0xFF, 0xFF);
  fill_box(dc, x, y, px, px, 7 * k, red);
  fill_box(dc, x + 5 * k, y + 9.5 * k, 18 * k, 9 * k, 4.5 * k, white);
  fill_box(dc, x + 9.25 * k, y + 11.5 * k, 1.5 * k, 5 * k, 0.6 * k, red);
  fill_box(dc, x + 7.5 * k, y + 13.25 * k, 5 * k, 1.5 * k, 0.6 * k, red);
  dot(dc, x + 17.4 * k, y + 12.7 * k, 2.2 * k, red);
  dot(dc, x + 19.8 * k, y + 15.3 * k, 2.2 * k, red);
}
struct MsgLine { std::string id; std::wstring body, name, sender; bool mine; long long at; };
std::vector<MsgLine> g_msg_lines;
// Translate (owner 12-14, with the Perfect Pivot mod installed): the game's offline translator, Mods/Plugins/PerfectPivot.
// Into this PC's language (Spanish when Windows is in Spanish, else English); asked once per line, shown until toggled off.
namespace pivot {
std::mutex mx;
std::map<std::string, std::pair<std::wstring, std::wstring>> done;   // id -> (original, translation)
std::set<std::string> asked, shown;
void (*translate_fn)(const char*, int, void (*)(void*, const char*), void*) = nullptr;
bool load() {
  static int state = 0;   // 0 not tried, 1 ready, 2 missing
  if (state) return state == 1;
  state = 2;
  wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring dir = exe; dir.resize(dir.find_last_of(L"\\/")); dir += L"\\Mods\\Plugins\\PerfectPivot";
  const std::wstring dll = dir + L"\\perfect_pivot.dll";
  if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
  HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (!m) return false;
  const auto* api = (const uint32_t*)GetProcAddress(m, "pp_api_version");
  const auto init = (int (*)(const wchar_t*, void (*)(const char*)))(void*)GetProcAddress(m, "pp_init");
  translate_fn = (decltype(translate_fn))(void*)GetProcAddress(m, "pp_translate");
  if (!api || *api != 1 || !init || !translate_fn || !init(dir.c_str(), [](const char*) {})) { translate_fn = nullptr; return false; }
  state = 1;
  return true;
}
struct Ask { std::string id; std::wstring original; };
void got(void* ctx, const char* text) {
  std::unique_ptr<Ask> a((Ask*)ctx);
  if (!text || !*text) return;
  const std::wstring t = wide_of8(text);
  { std::lock_guard<std::mutex> lock(mx); done[a->id] = {a->original, t}; }
  if (g_window) PostMessageW(g_window, WM_APP + 1, 0, 0);
}
}  // namespace pivot
bool chat_translation(const std::string& id, const std::wstring& body, std::wstring* out) {
  std::lock_guard<std::mutex> lock(pivot::mx);
  if (!pivot::shown.count(id)) return false;
  const auto it = pivot::done.find(id);
  if (it == pivot::done.end() || it->second.first != body || it->second.second == body) return false;   // an edit since: asked again
  *out = it->second.second;
  return true;
}
void translate_toggle(const MsgLine& l) {
  {
    std::lock_guard<std::mutex> lock(pivot::mx);
    if (pivot::shown.erase(l.id)) return;   // showing the translation: back to the words as written
    pivot::shown.insert(l.id);
    const auto it = pivot::done.find(l.id);
    if (it != pivot::done.end() && it->second.first == l.body) {
      if (it->second.second == l.body) toast(L"This message is already in your language.");
      return;
    }
  }
  if (!pivot::load()) { std::lock_guard<std::mutex> lock(pivot::mx); pivot::shown.erase(l.id); toast(L"Translate uses the Perfect Pivot mod: install it from Mods."); return; }
  const int to = (GetUserDefaultUILanguage() & 0x3FF) == 0x0A ? 2 : 1;
  std::string u8; { const int n = WideCharToMultiByte(CP_UTF8, 0, l.body.c_str(), (int)l.body.size(), nullptr, 0, nullptr, nullptr);
    u8.resize(n > 0 ? n : 0); if (n > 0) WideCharToMultiByte(CP_UTF8, 0, l.body.c_str(), (int)l.body.size(), u8.data(), n, nullptr, nullptr); }
  pivot::translate_fn(u8.c_str(), to, pivot::got, new pivot::Ask{l.id, l.body});
}
void g_react_pick_reset();
void beta_react_action(int a, int arg);
// The bar's buttons and the message menu (right click, or the bar's More), as Discord's.
void beta_msg_action(int a, int arg) {
  if (a == A_MSG_CANCEL) { if (!g_edit_id.empty() && g_pub_edit) SetWindowTextW(g_pub_edit, L""); g_edit_id.clear(); g_reply_to.clear(); g_reply_name.clear(); return; }
  const int line = a == A_REACT_QUICK ? arg / 3 : arg;
  if (line < 0 || line >= (int)g_msg_lines.size()) return;
  const MsgLine l = g_msg_lines[line];
  auto reply = [&] { g_edit_id.clear(); g_reply_to = l.id; g_reply_name = l.name; if (g_pub_edit) SetFocus(g_pub_edit); };
  auto edit = [&] {
    g_reply_to.clear(); g_reply_name.clear(); g_edit_id = l.id;
    if (g_pub_edit) { SetWindowTextW(g_pub_edit, l.body.c_str()); SetFocus(g_pub_edit); const int n = GetWindowTextLengthW(g_pub_edit); SendMessageW(g_pub_edit, EM_SETSEL, n, n); }
  };
  if (a == A_REACT_QUICK) { static const char* kQuick[3] = {"\xF0\x9F\x94\xA5", "\xE2\x9D\xA4\xEF\xB8\x8F", "\xF0\x9F\x98\xAD"};
                            launcher::yglobby::toggle_reaction(l.id, kQuick[arg % 3]); return; }
  if (a == A_MSG_TRANSLATE) { translate_toggle(l); return; }
  if (a == A_MSG_REPLY) { reply(); return; }
  // A_MSG_MORE: the message's menu
  const long long sent_ms = l.at <= 0 ? 0 : l.at < 100000000000LL ? l.at * 1000 : l.at;
  const bool can_delete = l.mine && sent_ms > 0 && (long long)time(nullptr) * 1000 - sent_ms < 60000;
  bool showing_translation; { std::lock_guard<std::mutex> lock(pivot::mx); showing_translation = pivot::shown.count(l.id) > 0; }
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, 1, L"Add Reaction");
  if (l.mine) AppendMenuW(m, MF_STRING, 2, L"Edit Message");
  AppendMenuW(m, MF_STRING, 3, L"Reply");
  AppendMenuW(m, MF_STRING, 4, showing_translation ? L"Show Original" : L"Translate");
  AppendMenuW(m, MF_STRING, 5, L"Copy Text");
  if (can_delete) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, MF_STRING, 6, L"Delete Message"); }
  POINT pt; GetCursorPos(&pt);
  const UINT pick = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_window, nullptr);
  DestroyMenu(m);
  if (pick == 1) beta_react_action(A_REACT_ADD, line);
  else if (pick == 2) edit();
  else if (pick == 3) reply();
  else if (pick == 4) translate_toggle(l);
  else if (pick == 5 && OpenClipboard(g_window)) {
    EmptyClipboard();
    const size_t bytes = (l.body.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) { std::memcpy(GlobalLock(h), l.body.c_str(), bytes); GlobalUnlock(h); if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h); }
    CloseClipboard();
  } else if (pick == 6) launcher::yglobby::public_chat_delete(l.id);
}
std::pair<double, double> chat_body_end(const std::wstring& body, double w);
void beta_chat(HDC dc, const launcher::yglobby::Data& d, double rt, double rb) {
  g_chat_panel = R(kChatL - 2, rt - 2, kChatW + 4, rb - rt + 4);
  line_box(dc, kChatL, rt, kChatW, rb - rt, 10, P.line_strong);
  mt(dc, L"Chat", kChatL + 16, rt + 21, 23, RGB(255, 255, 255));   // follows the divider (M8 / M10)
  if (d.known) {
    const double x = kChatL + 16 + mw(dc, L"Chat", 23) * 96.0 / dpi() + 10;
    tx(dc, fill(L"{} online", std::to_wstring(d.online)), x, rt + 23, g_f12, P.dim, kChatL + kChatW - 14 - x);
  }
  hline(dc, kChatL + 1, rt + 59, kChatW - 2, P.soft_page);
  // Owner 12-06: public chat (YouGame's #general for the game, gameChat in the SDK), the same look as the rest; the
  // Typing stays at the bottom. Join cards and messages share a timestamp-ordered feed.
  if(hide_public) {
    g_chat_hit_codes.clear();g_chat_hit_names.clear();
    tx(dc,L"Public chat hidden",kChatL+18,rt+84,g_f13,P.text2);
    outline_button(dc,kChatL+18,rt+112,138,31,L"Notifications",false,false,A_TOOL,4);
    return;
  }
  auto pc = launcher::yglobby::public_chat();
  if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_PUBLIC_TIMES")) {
    pc.loaded = true;
    pc.lines = {{"test-1", L"Kirbo", L"Ready for doubles", 1796640180000LL, false, {}, {}, 4},
                {"test-2", L"Sandy", L"Room is open", 1796640240LL, false, {}, {}, 15}};
  }
  // Owner 12-14 (as Discord): each line's edit (by its author), reply link and translation, before anything is laid out.
  std::set<std::string> edited_ids, translated_ids;
  std::map<std::string, std::string> parent_of;
  for (auto& l : pc.lines) {
    if (l.id.empty()) continue;
    std::wstring b;
    if (launcher::yglobby::edited_body(l.id, l.sender, &b)) { l.body = b; edited_ids.insert(l.id); }
    if (std::string par = launcher::yglobby::reply_parent(l.id, l.sender); !par.empty()) parent_of[l.id] = par;
  }
  // Test runs: MELEE_LAUNCHER_TEST_MARKS="r:<id>=<parent id>;e:<id>=<new body>" (the fake service keeps no world keys).
  if (std::getenv("MELEE_LAUNCHER_TEST")) if (const char* m = std::getenv("MELEE_LAUNCHER_TEST_MARKS")) {
    std::string all = m; size_t at = 0;
    while (at < all.size()) {
      size_t end = all.find(';', at); if (end == std::string::npos) end = all.size();
      const std::string one = all.substr(at, end - at); at = end + 1;
      const size_t eq = one.find('='); if (one.size() < 3 || eq == std::string::npos) continue;
      const std::string id = one.substr(2, eq - 2), v = one.substr(eq + 1);
      if (one[0] == 'r') parent_of[id] = v;
      else if (one[0] == 'e') for (auto& l : pc.lines) if (l.id == id) { l.body = wide_of8(v); edited_ids.insert(id); }
    }
  }
  for (auto& l : pc.lines) {
    if (const auto p = parent_of.find(l.id); p != parent_of.end())   // the reply's "@Name " is the header now
      for (const auto& q : pc.lines) if (q.id == p->second) {
        const std::wstring lead = L"@" + q.name + L" ";
        if (l.body.size() > lead.size() && _wcsnicmp(l.body.c_str(), lead.c_str(), lead.size()) == 0) l.body.erase(0, lead.size());
        break;
      }
    if (std::wstring t; chat_translation(l.id, l.body, &t)) { l.body = t; translated_ids.insert(l.id); }
  }
  g_msg_lines.clear();
  const double iy = rb - 8, line_h = 34;
  box(dc, kChatL + 11, iy - line_h, kChatW - 22, line_h - 2, (line_h - 2) / 2, &P.page, &P.line_strong);   // a rounded pill (owner 12-12 look)
  const double editor_x = kChatL + 21;
  const std::wstring chan = pub_chan_label();
  const double channel_w = text_w(dc, g_f13b, chan) * 96.0 / dpi() + 8;
  if (pc.signed_in) tx(dc, chan, editor_x, iy - line_h + 8, g_f13b, chan == L"[All]" ? P.text : P.accent);
  if (g_pub_edit) {
    // A docked chat window over this box hides it: the box is a window of its own and showed through (owner 12-08).
    const bool covered = under_dm_window(R(editor_x, iy - line_h, kChatL + kChatW - 21 - editor_x, line_h));
    // A player menu open over the chat hides the box too (owner 12-12: the box showed through the menu).
    if (beta_create_showing() || !pc.signed_in || covered || g_split_drag || g_pmenu >= 0) { if (IsWindowVisible(g_pub_edit)) ShowWindow(g_pub_edit, SW_HIDE); }
    else {
      double count_w = 0;
      if (const int lim = chat_limit(); lim > 0 && lim - GetWindowTextLengthW(g_pub_edit) <= 100)
        count_w = text_w(dc, g_f12, std::to_wstring(lim - GetWindowTextLengthW(g_pub_edit))) * 96.0 / dpi() + 8;
      place_edit(g_pub_edit, RECT{X(editor_x + channel_w), X(iy - line_h + 8), X(kChatL + kChatW - 21 - 28 - count_w), X(iy - line_h + 8) + X(17)}); g_pub_drawn = true;
           picker_button(dc, kChatL + kChatW - 11 - 28, iy - line_h + 3, true);
           // The count, as Discord: shown when 100 or fewer are left, red and negative when over (Enter waits).
           if (const int lim = chat_limit(); lim > 0) {
             const int left = lim - GetWindowTextLengthW(g_pub_edit);
             if (left <= 100) {
               const std::wstring n = std::to_wstring(left);
               const double cw = text_w(dc, g_f12, n) * 96.0 / dpi() + 4;
               tx(dc, n, kChatL + kChatW - 11 - 32 - cw, iy - line_h + 9, g_f12, left < 0 ? RGB(0xF2, 0x3F, 0x43) : P.dim, cw);
             }
           } }
  }
  if (!pc.signed_in) tx(dc, L10(L"Sign in to YouGame to chat with everyone."), kChatL + 21, iy - line_h + 8, g_f13, P.dim, kChatW - 42);
  // @ suggestions (owner 12-12): the players online, then everyone who wrote in the chat, never yourself.
  g_mention_pool.clear();
  for (const auto& p : d.players) if (!p.name.empty() && _wcsicmp(p.name.c_str(), d.me.name.c_str()) != 0) g_mention_pool.push_back(p.name);
  for (auto it = pc.lines.rbegin(); it != pc.lines.rend(); ++it)
    if (!it->mine && !it->name.empty() && _wcsicmp(it->name.c_str(), d.me.name.c_str()) != 0) g_mention_pool.push_back(it->name);
  mention_refresh();
  // Drawn last, over the messages and the Newest button (owner 12-14 screenshot: the lines showed through the list).
  auto draw_mentions = [&, line_h, iy] {
  if (pc.signed_in && g_pub_drawn && !g_mention_hits.empty()) {
    const double row = 26, n = (double)g_mention_hits.size(), bw = kChatW - 22, bx = kChatL + 11, by = iy - line_h - 6 - n * row - 8;
    box(dc, bx, by, bw, n * row + 8, 8, &P.raised, &P.line_strong);
    for (size_t i = 0; i < g_mention_hits.size(); ++i) {
      const double ry = by + 4 + row * i;
      const bool sel = (int)i == g_mention_sel;
      if (sel || is_hot(A_MENTION, (int)i)) fill_box(dc, bx + 4, ry, bw - 8, row, 6, P.soft_page);
      tx(dc, L"@" + g_mention_hits[i], bx + 14, ry + 5, g_f13b, P.text, bw - 90);
      if (sel) tx(dc, L"Enter", bx + bw - 52, ry + 6, g_f11, P.dim, 44);
      hit(R(bx + 4, ry, bw - 8, row), A_MENTION, (int)i);
    }
  }
  };
  struct Last { std::function<void()> f; ~Last() { f(); } } mentions_last{draw_mentions};
  double msg_bottom = iy - line_h - 6;
  if (pc.signed_in && (!g_reply_to.empty() || !g_edit_id.empty())) {   // the strip above the box: what Enter does
    const double sy = iy - line_h - 30;
    fill_box(dc, kChatL + 11, sy, kChatW - 22, 26, 8, P.raised);
    if (!g_edit_id.empty()) tx(dc, L"Editing message  \u00B7  Esc to cancel  \u00B7  Enter to save", kChatL + 22, sy + 5, g_f12, P.text2, kChatW - 70);
    else { tx(dc, L"Replying to ", kChatL + 22, sy + 5, g_f12, P.text2, 90);
           tx(dc, g_reply_name, kChatL + 22 + text_w(dc, g_f12, L"Replying to ") * 96.0 / dpi(), sy + 5, g_f13b, P.text, kChatW - 150); }
    const bool hot = is_hot(A_MSG_CANCEL, 0);
    tx(dc, L"\u2715", kChatL + kChatW - 40, sy + 4, g_f12, hot ? P.text : P.dim, 18, DT_CENTER);
    hit(R(kChatL + kChatW - 44, sy, 26, 26), A_MSG_CANCEL, 0);
    msg_bottom -= 30;
  }
  if (!pc.note.empty()) { tx(dc, pc.note, kChatL + 18, msg_bottom - 18, g_f12, kAmber, kChatW - 36); msg_bottom -= 22; }
  // Only a room that can still be joined is an invitation in the chat feed.
  note_rooms(d);
  const double top = rt + 68;
  if (pub_chan_feed(dc, kChatL, top, kChatW, msg_bottom)) return;   // Party or a friend's conversation (Tab)
  std::vector<const SeenRoom*> live;
  for (const auto& s : g_seen_rooms)
    if (const auto* room = s.announce ? room_by_code(d, s.code) : nullptr;
        room && !room->in_game && room->players < room->size) live.push_back(&s);
  if (live.size() > 2) live.erase(live.begin(), live.end() - 2);
  const bool quiet = pc.lines.empty();
  if (quiet) {
    double card_y = top;
    for (const auto* room : live) {
      if (card_y + join_card_height(dc, d, *room) > msg_bottom) break;
      card_y = join_card(dc, d, *room, card_y);
    }
  }
  const auto ascent = [&](HFONT font) {
    TEXTMETRICW tm{};
    const auto old = SelectObject(dc, font);
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return (double)tm.tmAscent * 96.0 / dpi();
  };
  const double body_ascent = ascent(g_f13), name_offset = body_ascent - ascent(g_chat_name);
  const double time_offset = body_ascent - ascent(g_f11), time_w = text_w(dc, g_f11, L"88:88") * 96.0 / dpi();
  // Owner 12-11: scroll back through all of it; names and @mentions open the player's menu; a line that names you shows.
  g_pub_area = R(kChatL, top, kChatW, msg_bottom - top);
  g_chat_hit_codes.clear(); g_chat_hit_names.clear();
  g_react_line_ids.clear(); g_react_chip_hits.clear(); g_react_tip = {};
  const std::wstring my_name = d.me.name, my_code = d.me.code;
  g_spaced_names.clear();
  for (const auto& l : pc.lines) if (l.name.find(L' ') != std::wstring::npos && g_spaced_names.size() < 400 &&
                                     std::find(g_spaced_names.begin(), g_spaced_names.end(), l.name) == g_spaced_names.end()) g_spaced_names.push_back(l.name);
  for (const auto& pl : d.players) if (pl.name.find(L' ') != std::wstring::npos && g_spaced_names.size() < 400 &&
                                       std::find(g_spaced_names.begin(), g_spaced_names.end(), pl.name) == g_spaced_names.end()) g_spaced_names.push_back(pl.name);
  auto names_me = [&](const std::wstring& body) {
    for (const std::wstring& n : {my_name, my_code}) {
      if (n.empty()) continue;
      for (size_t at = body.find(L'@'); at != std::wstring::npos; at = body.find(L'@', at + 1))
        if (_wcsnicmp(body.c_str() + at + 1, n.c_str(), n.size()) == 0) return true;
    }
    return false;
  };
  auto clickable = [&](const std::wstring& code, const std::wstring& name, RECT r) {
    if (code.empty() || r.bottom <= X(top) || r.top >= X(msg_bottom)) return;
    g_chat_hit_codes.push_back(code); g_chat_hit_names.push_back(name);
    hit(r, A_PLAYER_MENU, kChatHitBase + (int)g_chat_hit_codes.size() - 1);
  };
  double y = msg_bottom + g_pub_scroll;
  bool reached_oldest = true;
  auto card = live.rbegin();
  const auto draw_newer_rooms = [&](int64_t cutoff) {
    while (card != live.rend() && (*card)->time_ms > cutoff) {
      const double height = join_card_height(dc, d, **card);
      if (y - height - kJoinCardGap < top) return false;
      y -= height + kJoinCardGap;
      join_card(dc, d, **card, y);
      ++card;
    }
    return true;
  };
  // Owner 12-12 ("make the chat 10x prettier"): Discord-like. A run of lines from one person within 5 minutes is one
  // group (avatar, their own name colour and the time once, the lines under it); each day starts with a centred label.
  static const COLORREF kNameCols[] = {RGB(0x7C, 0xB7, 0xFF), RGB(0xFF, 0x9F, 0x6E), RGB(0x8F, 0xE3, 0x88), RGB(0xE7, 0x8C, 0xFF),
                                       RGB(0xFF, 0xD1, 0x5C), RGB(0x6F, 0xE0, 0xD8), RGB(0xFF, 0x7E, 0x9D), RGB(0xB3, 0xA4, 0xFF)};
  auto name_col = [&](const std::wstring& n) { uint32_t h = 2166136261u; for (wchar_t c : n) h = (h ^ (uint32_t)towlower(c)) * 16777619u; return kNameCols[h % 8]; };
  auto ms_of = [](const launcher::yglobby::PublicLine& l) -> int64_t { return l.at >= 100000000000LL ? l.at : l.at * 1000; };
  auto day_of = [](int64_t ms) { std::time_t t = (std::time_t)(ms / 1000); std::tm tm{}; localtime_s(&tm, &t); return tm.tm_year * 400 + tm.tm_yday; };
  auto day_label = [&](int64_t ms) -> std::wstring {
    const int64_t now = (int64_t)std::time(nullptr) * 1000;
    if (day_of(ms) == day_of(now)) return L"Today";
    if (day_of(ms) == day_of(now - 86400000LL)) return L"Yesterday";
    std::time_t t = (std::time_t)(ms / 1000); std::tm tm{}; localtime_s(&tm, &t);
    wchar_t buf[40]; wcsftime(buf, 40, L"%A, %B %d", &tm); return buf;
  };
  auto clock_of = [](int64_t ms) -> std::wstring {
    std::time_t t = (std::time_t)(ms / 1000); std::tm tm{}; localtime_s(&tm, &t);
    wchar_t buf[16]; std::swprintf(buf, 16, L"%d:%02d %s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min, tm.tm_hour < 12 ? L"AM" : L"PM");
    return buf;
  };
  const double x = kChatL + 14, right = kChatL + kChatW - 16, content_x = x + 36, content_w = right - content_x;
  { RECT clip = R(x - 6, top, right - x + 14, msg_bottom - top); POINT org{}; GetViewportOrgEx(dc, &org); OffsetRect(&clip, org.x, org.y); ctext::batch_begin(clip); }
  // The selection (g_sel_a..g_sel_b): its range in the lines and its text, oldest first, names when it spans messages.
  g_sel_rows.clear(); g_sel_copy.clear();
  long long sel_lo = -1, sel_hi = -1;
  if (!g_sel_a.empty()) {
    long long ia = -1, ib = -1;
    for (size_t k = 0; k < pc.lines.size(); ++k) { if (pc.lines[k].id == g_sel_a) ia = (long long)k; if (pc.lines[k].id == g_sel_b) ib = (long long)k; }
    if (ia >= 0 && ib >= 0) {
      sel_lo = std::min(ia, ib); sel_hi = std::max(ia, ib);
      for (long long k = sel_lo; k <= sel_hi; ++k) {
        const auto& l = pc.lines[(size_t)k];
        if (sel_hi > sel_lo) g_sel_copy += l.name + L": ";
        g_sel_copy += l.body;
        if (k < sel_hi) g_sel_copy += L"\r\n";
      }
    }
  }
  struct { int line = -1; std::string id; double y = 0; } hover_bar;   // the message under the pointer, or the one being reacted to
  for (auto it = pc.lines.rbegin(); it != pc.lines.rend(); ++it) {
    const int64_t line_ms = ms_of(*it);
    if (g_pub_scroll <= 0 && !draw_newer_rooms(line_ms)) break;   // the join cards ride with the newest lines only
    const auto older = std::next(it);
    const bool has_older = older != pc.lines.rend();
    const int64_t older_ms = has_older ? ms_of(*older) : 0;
    const bool new_day = !has_older || (line_ms > 0 && older_ms > 0 && day_of(line_ms) != day_of(older_ms));
    const double ry = parent_of.count(it->id) ? 20 : 0;   // a reply: the line it answers, above the name
    const bool grouped = ry == 0 && has_older && !new_day && older->name == it->name && older->mine == it->mine &&
                         line_ms > 0 && older_ms > 0 && line_ms - older_ms < 5 * 60 * 1000;
    const auto* sender = public_chat_player(*it, d);
    const int main = it->main >= 0 ? it->main : sender && sender->main >= 0 ? sender->main : it->mine && d.me.main >= 0 ? d.me.main : launcher::yglobby::main_of_user(it->sender);
    // "(translated)" / "(edited)" after the last word, or on a line of its own when that line is full (it was drawn over
    // the words, 12-22).
    const bool was_edited = edited_ids.count(it->id) != 0, was_translated = translated_ids.count(it->id) != 0;
    const std::wstring note = was_translated ? (was_edited ? L"(edited, translated)" : L"(translated)") : was_edited ? L"(edited)" : L"";
    const double note_w = note.empty() ? 0 : text_w(dc, g_f11, note) * 96.0 / dpi() + 2;
    const std::pair<double, double> body_end = note.empty() ? std::pair<double, double>{} : chat_body_end(it->body, content_w);
    const bool note_wraps = !note.empty() && body_end.first + 5 + note_w > content_w;
    const double text_h = chat_body_h(it->body, content_w), body_h = text_h + (note_wraps ? 15 : 0);
    const auto reacts = launcher::yglobby::reactions(it->id);
    const double chips_h = reacts.empty() ? 0 : 28;   // a row of reaction chips under the message
    const double head_h = grouped ? 0 : 21 + ry, h = head_h + body_h + (grouped ? 2 : 9) + chips_h;
    y -= h;
    if (y + h <= top) { reached_oldest = false; break; }   // above the panel: older lines are still there
    if (y < msg_bottom) {
      const int saved = SaveDC(dc);
      IntersectClipRect(dc, X(x - 6), X(top), X(right + 8), X(msg_bottom));
      {   // the selection's highlight under the message, and where it is for the drag
        const long long k_ix = (long long)(pc.lines.rend() - it) - 1;
        if (sel_lo >= 0 && k_ix >= sel_lo && k_ix <= sel_hi) fill_box(dc, x - 6, y + 1, right - x + 12, h - 2, 4, RGB(0x2D, 0x45, 0x78));
        g_sel_rows.push_back({it->id, y, y + h});
      }
      const bool me_named = !it->mine && names_me(it->body);
      if (!grouped && is_hot(A_PLAYER_MENU,kChatHitBase+(int)g_chat_hit_codes.size()) && !it->mine && !me_named) {
        fill_box(dc,x-6,y+3,right-x+12,h-5,7,P.raised);
        // Owner 12-15: the hovered name underlined, as Discord does, never boxed
        fill_box(dc,content_x,y+4+ry+21,std::min(right-content_x,text_w(dc,g_chat_name,it->name)*96./dpi()),1.5,0,P.text);
      }
      if (me_named) {   // someone named you: the message on gold, a bar at its left
        fill_box(dc, x - 6, y + (grouped ? 0 : 3), right - x + 12, h - (grouped ? 0 : 5), 6, RGB(0x3A, 0x30, 0x14));
        fill_box(dc, x - 6, y + (grouped ? 0 : 3), 3, h - (grouped ? 0 : 5), 1, kAmber);
      }
      const double by = y + (grouped ? 0 : 7) + head_h;
      if (!grouped) {
        if (ry > 0) {   // the reply's header: a bent line from the avatar, the parent's small avatar, name and words
          fill_box(dc, x + 13, y + 11, 2, 11, 1, P.line_strong);
          fill_box(dc, x + 13, y + 10, content_x - x - 17, 2, 1, P.line_strong);
          const launcher::yglobby::PublicLine* par = nullptr;
          for (const auto& l : pc.lines) if (l.id == parent_of[it->id]) { par = &l; break; }
          if (par) {
            if (is_walter_account(par->sender)) ctext::draw_emote(dc, 0, (int)X(content_x), (int)X(y + 3), (int)X(14));
            else avatar(dc, par->main >= 0 ? par->main : launcher::yglobby::main_of_user(par->sender), content_x, y + 3, 14, std::string(), par->name);
            const std::wstring pn = L"@" + par->name;
            const double pw = std::min(content_w * 0.4, text_w(dc, g_f13b, pn) * 96.0 / dpi());
            tx(dc, pn, content_x + 18, y + 3, g_f13b, name_col(par->name), pw + 2);
            std::wstring snip = par->body; for (auto& ch : snip) if (ch == L'\n' || ch == L'\r') ch = L' ';
            tx(dc, snip, content_x + 24 + pw, y + 3, g_f12, P.text2, std::max(0.0, content_w - pw - 26));
          } else tx(dc, L"Original message was not loaded", content_x, y + 3, g_f12, P.dim, content_w);
        }
        // Owner 12-14: Walter in the lobby chat, with his own picture and a BOT tag (as Discord's APP).
        const bool walter = is_walter_account(it->sender), yg_bot = is_yougame_bot(it->sender);
        if (walter) ctext::draw_emote(dc, 0, (int)X(x), (int)X(y + 7 + ry), (int)X(28));
        else if (yg_bot) yougame_icon(dc, x, y + 7 + ry, 28);
        else avatar(dc, main, x, y + 7 + ry, 28, sender ? sender->avatar : std::string(), it->name);
        launcher::yglobby::Player who;
        if (sender) who = *sender; else if (it->mine) who = d.me; else { who.code = it->sender; who.name = it->name; }
        if (it->mine) who.you = true;
        // Owner 12-14 ("colour of name as rank colour"): a sender who is not online takes their rating from the
        // leaderboard, by username, so their name still shows their rank's colour.
        if (who.rating < 0)
          for (const auto& st : d.leaders)
            if ((!st.user.empty() && _wcsicmp(st.user.c_str(), it->sender.c_str()) == 0) || _wcsicmp(st.name.c_str(), it->name.c_str()) == 0) { who.rating = st.rating; break; }
        const COLORREF nc = launcher::yglobby::chat_name_colour(who, it->mine ? kOk : name_col(it->name));
        const std::wstring shown_name = yg_bot ? std::wstring(L"YouGame Bot") : it->name;
        const double nw = std::min(content_w - 70, text_w(dc, g_chat_name, shown_name) * 96.0 / dpi());
        tx(dc, shown_name, content_x, y + 6 + ry, g_chat_name, nc, nw + 2);
        // Owner 12-14 ("my DEV tag is not popping up in chat"): the same tag as the player list, after the name.
        double after = content_x + nw + 8;
        if (walter || yg_bot) {
          const double bw = text_w(dc, g_f11b, L"BOT") * 96.0 / dpi() + 10;
          fill_box(dc, after - 2, y + 9 + ry, bw, 15, 4, RGB(0x58, 0x65, 0xF2));
          tx(dc, L"BOT", after - 2, y + 10 + ry, g_f11b, RGB(255, 255, 255), bw, DT_CENTER);
          after += bw + 4;
        } else {
          if (const launcher::yglobby::NameTag* tag = launcher::yglobby::tag_of(who)) {
            const double tw = text_w(dc, g_f11b, tag->word) * 96.0 / dpi() + 10 + launcher::yglobby::tag_lead(*tag, 14);
            anim_tag(dc, R(after - 2, y + 9 + ry, tw, 14), *tag, g_f11b, P.shell);   // moves with the timer too (owner 12-15)
            after += tw + 4;
          }
        }
        if (line_ms > 0) tx(dc, clock_of(line_ms), after, y + 9 + ry, g_f11, P.dim, 70);
      }
      // Hovering the message shows its react button (Discord's): registered under the names and tags, which win.
      const int line_i = (int)g_react_line_ids.size(); g_react_line_ids.push_back(it->id);
      if (!it->id.empty()) {   // inside the chat's visible part only (a line half scrolled off never covers the header)
        const double t0 = std::max(y + 2, top), t1 = std::min(y + h - 1, msg_bottom);
        if (t1 > t0) hit(R(x - 6, t0, right - x + 12, t1 - t0), A_REACT_LINE, line_i);
      }
      chat_body_draw(dc, it->body, content_x, by, content_w);
      if (!note.empty())   // as Discord: small and dim
        tx(dc, note, note_wraps ? content_x : content_x + body_end.first + 5, note_wraps ? by + text_h : by + body_end.second + 2, g_f11, P.dim, note_w);
      if (!reacts.empty()) {   // the chips: emoji and count, yours outlined; click toggles yours, hover names who reacted
        double cx = content_x; const double cy = by + body_h + 3;
        for (const auto& rx : reacts) {
          const std::wstring count = std::to_wstring(rx.users.size());
          const std::wstring em = wide_of8(rx.emoji);
          const double cw = 26 + text_w(dc, g_f12, count) * 96.0 / dpi() + 12;
          if (cx + cw > right) break;
          const int chip = (int)g_react_chip_hits.size(); g_react_chip_hits.push_back({it->id, rx.emoji});
          const bool hot = is_hot(A_REACT_CHIP, chip);
          box(dc, cx, cy, cw, 22, 11, rx.mine ? &P.raised : &P.page, rx.mine ? &P.accent : (hot ? &P.line_strong : &P.soft_page));
          emoji_text_draw(dc, rx.emoji, cx + 7, cy + 2, 13);
          tx(dc, count, cx + 26, cy + 3, g_f12, rx.mine ? P.accent : P.text2, cw - 26);
          hit(R(cx, cy, cw, 22), A_REACT_CHIP, chip);
          if (hot) {   // who reacted, as Discord's tooltip
            std::wstring who; size_t n = 0;
            size_t shown_users = 0;
            for (const auto& u : rx.users) { if (u.empty()) continue; if (n == 8) break; who += (n ? L", " : L"") + wide_of8(u); ++n; ++shown_users; }
            const size_t named = (size_t)std::count_if(rx.users.begin(), rx.users.end(), [](const std::string& u) { return !u.empty(); });
            if (named > shown_users) who += L" and " + std::to_wstring(named - shown_users) + L" more";
            if (who.empty()) who = rx.mine ? L"you" : L"someone";
            (void)em;
            const std::wstring tip = L"Reacted by " + who;
            const double tw = std::min(right - x, text_w(dc, g_f12, tip) * 96.0 / dpi() + 18);
            const double tx0 = std::min(cx, right - tw);
            g_react_tip = {tip, tx0, cy - 30, tw};
          }
          cx += cw + 6;
        }
      }
      g_msg_lines.push_back({it->id, it->body, it->name, it->sender, it->mine, it->at});
      auto bar_hot = [&] { for (int k = 0; k < 3; ++k) if (is_hot(A_REACT_QUICK, line_i * 3 + k)) return true;
                           return is_hot(A_REACT_LINE, line_i) || is_hot(A_REACT_ADD, line_i) || is_hot(A_MSG_TRANSLATE, line_i) ||
                                  is_hot(A_MSG_REPLY, line_i) || is_hot(A_MSG_MORE, line_i); };
      if (!it->id.empty() && (bar_hot() || (g_pick_open && g_pick_react_id == it->id))) {
        hover_bar = {line_i, it->id, y};   // drawn once every message is down (below)
      }
      if (saved) RestoreDC(dc, saved);
      if (!it->mine && !grouped)
        clickable(!it->sender.empty() ? it->sender : sender ? sender->code : std::wstring(), it->name,
                  R(x, y + 5 + ry, content_x - x + std::min(content_w, text_w(dc, g_chat_name, it->name) * 96.0 / dpi()) + 4, 26));
      // Every @name, on any line of the message (owner 12-13: click a tag, get that player's menu, as their name does).
      for (const auto& m : chat_mentions(it->body, content_x, by, content_w)) {
        const launcher::yglobby::Player* who = nullptr;
        for (const auto* list : {&d.players, &d.offline_friends})
          for (const auto& pl : *list)
            if (!who && (_wcsicmp(pl.name.c_str(), m.name.c_str()) == 0 || _wcsicmp(pl.code.c_str(), m.name.c_str()) == 0)) who = &pl;
        if (who && who->you) continue;
        clickable(who ? who->code : m.name, who ? who->name : m.name, R(m.x, m.y, m.w, m.h));   // not listed: by the name typed
      }
    }
    if (new_day && line_ms > 0) {   // the day's label above its first message
      y -= 26;
      if (y + 26 > top && y < msg_bottom) {
        const std::wstring lab = day_label(line_ms);
        const double lw = text_w(dc, g_f11, lab) * 96.0 / dpi() + 18, cx = (x + right) / 2;
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, X(x - 6), X(top), X(right + 8), X(msg_bottom));
        hline(dc, x, y + 13, cx - lw / 2 - 6 - x, P.line_strong);
        hline(dc, cx + lw / 2 + 6, y + 13, right - (cx + lw / 2 + 6), P.line_strong);
        box(dc, cx - lw / 2, y + 4, lw, 18, 9, &P.raised, nullptr);
        tx(dc, lab, cx - lw / 2, y + 5, g_f11, P.text2, lw, DT_CENTER);
        if (saved) RestoreDC(dc, saved);
      }
    }
  }
  ctext::batch_end(dc);
  if (hover_bar.line >= 0) {
    // Owner 12-14 (Discord's bar): three quick reactions, Translate, React, Reply, More (the right-click menu).
    // Owner 12-20 ("make where Discord's would appear"): at the message's top right, half of it over the message's top edge, so
    // the name, the time and the words stay readable. Last, over the message above it, whose own hover it must not lose to.
    const int line_i = hover_bar.line;
    // In a narrow chat the three quick reactions are left out (React has them all): the whole bar would hide the message above.
    const bool quick = right - x >= 380;
    const double cell = 26, bw = quick ? cell * 7 + 12 : cell * 4 + 6, bx0 = right - bw, byy = std::clamp(hover_bar.y - 15, top + 2, std::max(top + 2, msg_bottom - 28));
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, X(x - 6), X(top), X(right + 8), X(msg_bottom));
    box(dc, bx0, byy, bw, 26, 7, &P.raised, &P.line_strong);
    hit(R(bx0, byy, bw, 26), A_REACT_LINE, line_i);   // between its buttons the pointer is still on this message
    static const char* kQuick[3] = {"\xF0\x9F\x94\xA5", "\xE2\x9D\xA4\xEF\xB8\x8F", "\xF0\x9F\x98\xAD"};   // fire, heart, crying
    double cx = bx0 + 3;
    auto cell_bg = [&](int act, int arg) { if (is_hot(act, arg)) fill_box(dc, cx, byy + 2, cell - 2, 22, 5, P.soft_page); };
    for (int k = 0; quick && k < 3; ++k) {
      cell_bg(A_REACT_QUICK, line_i * 3 + k);
      emoji_text_draw(dc, kQuick[k], cx + 5, byy + 5, 14);
      hit(R(cx, byy + 2, cell - 2, 22), A_REACT_QUICK, line_i * 3 + k); cx += cell;
    }
    if (quick) { fill_box(dc, cx + 1, byy + 6, 1, 14, 0, P.line_strong); cx += 6; }
    cell_bg(A_MSG_TRANSLATE, line_i); tx(dc, L"\u6587A", cx, byy + 5, g_f12, translated_ids.count(hover_bar.id) ? P.accent : P.text2, cell - 2, DT_CENTER);
    hit(R(cx, byy + 2, cell - 2, 22), A_MSG_TRANSLATE, line_i); cx += cell;
    cell_bg(A_REACT_ADD, line_i); emoji_text_draw(dc, "\xF0\x9F\x99\x82", cx + 4, byy + 5, 14);
    hit(R(cx, byy + 2, cell - 2, 22), A_REACT_ADD, line_i);
    if (g_pick_react_id == hover_bar.id) { g_pick_x = cx; g_pick_y = byy + 28; }
    cx += cell;
    cell_bg(A_MSG_REPLY, line_i); tx(dc, L"\u21A9", cx, byy + 3, g_f13b, P.text2, cell - 2, DT_CENTER);
    hit(R(cx, byy + 2, cell - 2, 22), A_MSG_REPLY, line_i); cx += cell;
    cell_bg(A_MSG_MORE, line_i); tx(dc, L"\u22EF", cx, byy + 3, g_f13b, P.text2, cell - 2, DT_CENTER);
    hit(R(cx, byy + 2, cell - 2, 22), A_MSG_MORE, line_i);
    if (saved) RestoreDC(dc, saved);
  }
  if (reached_oldest) {   // the oldest line is on screen: scroll no further than its top; ask YouGame for the page before
    g_pub_scroll_max = std::max(0.0, g_pub_scroll - (y - top));
    if (g_pub_scroll > g_pub_scroll_max) g_pub_scroll = g_pub_scroll_max;
    if (pc.more) launcher::yglobby::public_chat_more();
  } else g_pub_scroll_max = g_pub_scroll + 100000;
  if (g_pub_scroll > 0 && g_mention_hits.empty()) {   // scrolled up: a button back to the newest lines
    const double bw = 86, bx = kChatL + kChatW / 2 - bw / 2, by = msg_bottom - 30;
    box(dc, bx, by, bw, 24, 12, &P.raised, &P.accent);
    tx(dc, L"\u2193 Newest", bx, by + 4, g_f12, P.text, bw, DT_CENTER);
    hit(R(bx, by, bw, 24), A_CHAT_NEWEST);
  }
  if (!quiet && g_pub_scroll <= 0) draw_newer_rooms(0);
  if (pc.lines.empty() && live.empty()) {
    RECT r = R(kChatL + 18, top + 20, kChatW - 36, 120); HGDIOBJ o = SelectObject(dc, g_f13); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, P.dim);
    const std::wstring s = L10(pc.loaded ? L"No messages yet. Say hi to everyone playing Melee Unlocked." : L"Loading the chat...");
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX); SelectObject(dc, o);
  }
}
void beta_play_page(HDC dc, const launcher::yglobby::Data& d, double bottom) {
  // The heading, Play Melee, the queues and your rank are the stable page's (RS7 keeps them as they are).
  const double rt = 226, rb = bottom - (g_cb.status ? 50 : 18);
  split_layout();
  beta_rooms(dc, d, rt, rb);
  { LARGE_INTEGER t = now_qpc(); beta_chat(dc, d, rt, rb); g_paint_ms[3] = ms_since(t); }
  // the divider: the gap between the panels; a grip shows on hover and while dragged
  hit(R(kRoomsL + kRoomsW, rt, 12, rb - rt), A_SPLIT, 0);
  if (g_split_drag || is_hot(A_SPLIT, 0)) fill_box(dc, kRoomsL + kRoomsW + 4, (rt + rb) / 2 - 22, 4, 44, 2, P.accent);
}

// ---------------------------------------------------------------- the party (owner 12-04: Invite never opens the game)
// The party is the game's room while the game holds one, else the launcher's own YouGame room (launcher_room.cpp),
// which the launcher opens with no game running. Invites wait in Your party as "Invited" until that player is in.
// The player's name without YouGame's #tag ("ShadowMango#3001" ran out of the party slot, the toast and the Join card)
std::wstring bare_name(const std::wstring& n) { const size_t h = n.find(L'#'); return h != std::wstring::npos && h > 0 ? n.substr(0, h) : n; }
struct PendingInvite { std::wstring name; std::string user; ULONGLONG at = 0; };
std::vector<PendingInvite> g_invites;
std::pair<std::string, std::string> g_party_error_shown;
std::set<std::string> g_game_room_codes;   // invites that named a game's Friends lobby room (invite_code_in)
std::string g_game_route_tried;            // the one code a refused launcher join retried through the game
std::string g_pass_retry_code;              // a room that asked for its password: asked of the player, then joined again
constexpr UINT kPassRetryMsg = WM_APP + 141;   // posted from the paint (no dialog while painting)
launcher::yglobby::GameLobby party_lobby() {
  launcher::yglobby::GameLobby lobby = launcher::yglobby::game_lobby();
  if (lobby.active) return lobby;
  const auto room = launcher::room::current();
  if (room.code.empty() || (!room.connected && !room.error.empty())) return lobby;
  lobby.active = true; lobby.capacity = 6; lobby.code = room.code; lobby.short_code = lobby_code::short_code(room.code);
  for (const auto& [id, m] : room.members) {
    launcher::yglobby::GameLobbyMember x; x.name = m.name; x.ready = m.ready; lobby.members.push_back(x);
    if (id == room.host) lobby.host = m.name;
  }
  if (lobby.members.empty()) {   // just opened: you, until YouGame's room answers
    launcher::yglobby::GameLobbyMember me; me.name = launcher::yougame::account().name; lobby.members.push_back(me); lobby.host = me.name;
  }
  return lobby;
}
// The chat line that carries a party invite; a chat window shows it as a Join card.
std::wstring invite_text(const std::string& code) {
  // A room with a password says so (12-11): the friend's launcher asks for it before their game starts.
  const auto lobby = launcher::yglobby::game_lobby();
  const bool locked = lobby.active && lobby.hosting && lobby.locked && lobby.code == code;
  // A room the game holds (its Friends lobby) says so: a launcher joining it as a launcher room was refused by YouGame
  // (12-17, Ian: "every time I accept an invite it says YouGame refused the room connection"). The friend's launcher
  // joins it through the game instead (party_join).
  const bool game_room = lobby.active && lobby.code == code;
  return L"Join my party in Melee Unlocked (party code " + std::wstring(code.begin(), code.end()) + L")" + (locked ? L" (password)" : L"") +
         (game_room ? L" (game room)" : L"");
}
std::string invite_code_in(const std::string& text) {
  const std::string key = "(party code ";
  const size_t at = text.find(key);
  if (at == std::string::npos) return {};
  const size_t end = text.find(')', at + key.size());
  if (end == std::string::npos) return {};
  const std::string code = text.substr(at + key.size(), end - at - key.size());
  if (!launcher::room::valid_code(code)) return {};
  if (text.find("(password)", end) != std::string::npos) launcher::yglobby::note_room_locked(code);   // its Join asks first
  if (text.find("(game room)", end) != std::string::npos) g_game_room_codes.insert(code);   // joined through the game
  return code;
}
void invite_to_party(const std::string& user, const std::wstring& name) {
  if (user.empty()) return;
  std::string code = launcher::yglobby::game_lobby().active ? launcher::yglobby::game_lobby().code : launcher::room::current().code;
  // No room yet: a party is invite-only (owner 12-13: others can't join a private one); whoever is invited may join.
  if (code.empty()) { launcher::room::open(std::string(), 0, false, launcher::room::kInviteOnly); code = launcher::room::current().code; }   // no game
  launcher::room::allow(user);   // by their code and by the name the room shows them under (bare, no #tag)
  { std::wstring bare = name; if (const size_t h = bare.find(L'#'); h != std::wstring::npos && h > 0) bare.resize(h);
    std::string n8; for (wchar_t c : bare) n8 += c < 128 ? (char)c : '?';
    launcher::room::allow(n8); }
  if (code.empty()) { toast(L"Couldn't open your party. Sign in to YouGame and try again."); return; }
  bool listed = false;
  for (auto& i : g_invites) if (i.user == user) { i.at = GetTickCount64(); listed = true; }
  if (!listed) g_invites.push_back({name, user, GetTickCount64()});
  launcher::yglobby::dm_send(user, invite_text(code));   // they get it in their chat, with a Join button
  toast(fill(L"Invited {}: they get a Join button in their messages.", bare_name(name)));
}

// The party card's Invite (owner 12-08: "it opens the lobby settings, it needs to invite friends"): your friends, online
// first, in a menu; the one picked gets the party invite with a Join button, as Invite to party on a player does.
void party_invite_menu() {
  const auto d = launcher::yglobby::current();
  std::vector<const launcher::yglobby::Player*> friends;
  for (const auto& p : d.players) if (!p.you && (p.friend_ || p.link == 1) && !p.code.empty()) friends.push_back(&p);
  HMENU m = CreatePopupMenu();
  if (friends.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L10(L"No friends online yet: add one from Players").c_str());
  for (size_t i = 0; i < friends.size() && i < 40; ++i) {
    std::wstring label = bare_name(friends[i]->name);
    if (friends[i]->in_match) label += L"  (in a match)";
    AppendMenuW(m, MF_STRING, (UINT)(i + 1), label.c_str());
  }
  POINT p{}; GetCursorPos(&p);
  const int pick = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_window, nullptr);
  DestroyMenu(m);
  if (pick >= 1 && pick <= (int)friends.size()) {
    const auto& f = *friends[(size_t)pick - 1];
    invite_to_party(std::string(f.code.begin(), f.code.end()), f.name);
  }
  InvalidateRect(g_window, nullptr, FALSE);
}

// ---------------------------------------------------------------- the invite bar (owner 12-07)
// The old lobby's "Match request from X" bar, for the new launcher's invites: a friend's newest party invite in an
// open chat, from the last ten minutes, not answered here and not the party this player is in already, shows across
// the top of the page with Accept (joins their party, as the chat's Join card does) and Decline (hides it). What the
// online list knows of them goes on its second line: their main, rank and build. Their place and ping are not known
// here (nobody is connected before the match).
struct InviteBar { std::string user, code; std::wstring name; int main = -1, rating = -1, build = 0; std::string avatar, stamp; long long at = 0; };
// The same host can send another invitation to the same room after a decline.
using InviteKey = std::tuple<std::string, std::string, std::string>;
std::set<InviteKey> g_invite_answered;
InviteBar g_invite_bar;                    // the one on screen (empty code: none)
long long iso_utc_seconds(const std::string& at) {   // "2026-12-07T08:12:33.123Z" -> Unix seconds, 0 when unreadable
  std::tm t{};
  if (at.size() < 19 || std::sscanf(at.c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return 0;
  t.tm_year -= 1900; t.tm_mon -= 1;
  const long long seconds = (long long)_mkgmtime(&t);
  return seconds > 0 ? seconds : 0;
}
InviteBar find_invite(const launcher::yglobby::Data& d) {
  const launcher::room::State in_room = launcher::room::current();
  const long long now = (long long)std::time(nullptr);
  InviteBar newest;
  for (const auto& c : launcher::yglobby::dm_chats()) {
    for (size_t k = c.messages.size(); k-- > 0;) {
      const auto& m = c.messages[k];
      const std::string code = invite_code_in(m.text);
      if (code.empty() || m.mine) continue;
      const long long at = iso_utc_seconds(m.at);
      // Only consider the latest incoming invitation in this conversation. An older invitation
      // must not resurface when the latest one is answered, expired or already joined.
      if (!at || now - at > 600 || at - now > 60 || at < newest.at ||
          (at == newest.at && m.at <= newest.stamp) ||
          g_invite_answered.count(InviteKey{c.user, code, m.at}) ||
          (in_room.connected && in_room.code == code)) break;
      InviteBar out; out.user = c.user; out.code = code; out.name = bare_name(c.name); out.main = c.main; out.avatar = c.avatar; out.at = at; out.stamp = m.at;
      for (const auto& pl : d.players)
        if (!pl.code.empty() && !c.code.empty() && _wcsicmp(pl.code.c_str(), c.code.c_str()) == 0) {
          if (pl.main >= 0) out.main = pl.main;
          out.rating = pl.rating; out.build = pl.build;
          if (out.avatar.empty()) out.avatar = pl.avatar;
          break;
        }
      newest = std::move(out);
      break;
    }
  }
  return newest;
}
void beta_invite_banner(HDC dc, const launcher::yglobby::Data& d, int W) {
  g_invite_bar = find_invite(d);
  if (g_invite_bar.code.empty()) return;
  const InviteBar& b = g_invite_bar;
  const double l = 216 + 14, w = W * 96.0 / dpi() - 216 - 272 - 28, t = 10, h = 62;
  const COLORREF edge = RGB(0x8B, 0x5C, 0xF6);
  box(dc, l, t, w, h, 9, &P.raised, &edge);
  fill_box(dc, l + 1, t + 6, 4, h - 12, 2, edge);   // the bar's purple left edge, as the old one
  double x = l + 16;
  if (b.main >= 0 || !b.avatar.empty()) { avatar(dc, b.main, x, t + 13, 36, b.avatar, b.name); x += 46; }
  tx(dc, fill(L"Invite from {}", b.name), x, t + 11, g_f13b, RGB(255, 255, 255), w - (x - l) - 200);
  std::wstring detail = L10(L"Join their party");
  if (b.rating >= 0) {
    const int tier = launcher::yglobby::tier_of_rating(b.rating);
    if (tier >= 0 && tier < 6) detail += L" | " + std::wstring(kTierName[tier]);
  }
  detail += L" | " + std::wstring(b.build > 0 && b.build < 4 ? kBuild[b.build] : L"Melee Unlocked");
  tx(dc, detail, x, t + 34, g_f12, P.dim, w - (x - l) - 200);
  outline_button(dc, l + w - 170, t + 17, 74, 28, L"Accept", true, false, A_INV_ACCEPT, 0);
  outline_button(dc, l + w - 88, t + 17, 74, 28, L"Decline", false, false, A_INV_DECLINE, 0);
}
// Joining a party from an invite or a chat card: a room that needs a password (the invite said so) asks for it here
// first (owner 12-11), and keeps it for the party's game. False: Cancel.
bool party_join(const std::string& code) {
  if (launcher::yglobby::room_locked(code)) {
    std::string pass;
    if (!launcher::yglobby::ask_room_password(&pass)) { toast(L"Join cancelled."); return false; }
    launcher::yglobby::set_party_pass(code, pass);
  }
  g_party_error_shown = {};
  if (g_game_room_codes.count(code)) {   // the inviter's game holds this room: the game joins it (its own Join route)
    launcher::yglobby::join_text(std::wstring(code.begin(), code.end()), toast);
    return true;
  }
  launcher::room::open(code, 0, false, launcher::room::kPublic, launcher::yglobby::party_pass(code));   // its password, if asked
  return true;
}
void beta_invite_action(int a) {
  const InviteBar b = g_invite_bar;
  if (b.code.empty() || beta_create_showing()) return;   // the Create room dialog owns the clicks while it is open
  g_invite_answered.emplace(b.user, b.code, b.stamp);
  if (a == A_INV_ACCEPT) { if (party_join(b.code)) toast(fill(L"Joining {}'s party.", b.name)); }
  else toast(fill(L"Declined {}'s invite.", b.name));
}

// A party slot's name, whole: it steps down a size (12, 11.5, 10, 9) before it would cut, and may use the gaps either
// side of its slot (owner 12-06, fix3 joined.png and the Invited slot read "ShadowMan...").
void party_name(HDC dc, const std::wstring& nm, double mx, double y, double sw, int slot, COLORREF colour) {
  const double room = sw + (slot == 0 ? 4 : 8);
  HFONT f = g_f12, made = nullptr;
  if (text_w(dc, f, nm) * 96.0 / dpi() > room - 2) f = g_f11;
  for (double px : {10.0, 9.0})
    if (text_w(dc, f, nm) * 96.0 / dpi() > room - 2) { if (made) DeleteObject(made); made = font(px, FW_NORMAL); f = made; }
  tx(dc, nm, mx - (room - sw) / 2, y, f, colour, room, DT_CENTER);
  if (made) DeleteObject(made);
}

// ---------------------------------------------------------------- PF2: your party on top of the rail
// The party is your room in the game until YouGame's parties are live: the same members the room shows.
// PF13 samples from the selected mockup, shared by the party card and the rail chat.
void pf13_panel(HDC dc, double x, double y, double w, double h) {
  const COLORREF top = rs7_colour(0x382B64), bottom = rs7_colour(0x2A214C), edge = rs7_colour(0x6C5FC0);
  const double k = dpi() / 96.0;
  Gdiplus::Graphics g(dc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  Gdiplus::GraphicsPath path;
  round_path(path, x * k + k / 2, y * k + k / 2, (w - 1) * k, (h - 1) * k, 12 * k);
  Gdiplus::LinearGradientBrush brush(Gdiplus::RectF((float)(x*k), (float)(y*k), (float)(w*k), (float)(h*k)),
      gc(top), gc(bottom), 35.0f);
  Gdiplus::Pen pen(gc(edge), (float)k);
  g.FillPath(&brush, &path);
  g.DrawPath(&pen, &path);
}

double beta_party(HDC dc, const launcher::yglobby::Data& d, double x0, double y) {
  auto w = [](const std::string& v) { std::wstring out; const int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), nullptr, 0);
    if (n > 0) { out.resize(n); MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), out.data(), n); } return out; };
  const auto room = launcher::room::current();
  if (!room.connected && !room.error.empty()) {
    const auto error = std::make_pair(room.code, room.error);
    if (g_party_error_shown != error) {
      g_party_error_shown = error;
      // Owner 12-13: a room that wants its password asks for it now and joins again (also before the lock mark arrives).
      if (room.error == "This room needs a password." || room.error == "Wrong password.") {
        g_pass_retry_code = room.code;
        PostMessageW(g_window, kPassRetryMsg, 0, 0);
      } else if (room.error == "YouGame refused the room connection." && !room.code.empty() && g_game_route_tried != room.code) {
        // An invite from an older version names a game's room without saying so: YouGame refuses it as a launcher
        // room. Once per code, the game's own Join route is tried instead (12-17, Ian).
        g_game_route_tried = room.code;
        launcher::yglobby::join_text(w(room.code), toast);
      } else toast(w(room.error));
    }
  } else if (!room.error.empty()) {   // still in the party: why this Start did not happen, or who is not ready
    const auto error = std::make_pair(room.code, room.error);
    if (g_party_error_shown != error) { g_party_error_shown = error; toast(w(room.error)); }
  } else g_party_error_shown = {};
  const auto lobby = party_lobby();
  if (!lobby.active) {
    // Not in a party (owner 12-08: the party is always up top): you alone, and Invite, which starts one (Create room;
    // the party is your room until YouGame's parties are live).
    if (!d.me_known) return y;
    const double bx = x0, bw = 247, bh = 122, sw = 76, my = y + 44;
    pf13_panel(dc, bx, y, bw, bh);
    tx(dc, L"Your party", bx + 13, y + 15, g_f13b, kOk);
    tx(dc, L"1/6", bx + 13 + text_w(dc, g_f13b, L"Your party") * 96.0 / dpi() + 6, y + 16, g_f11, P.dim);
    double mx = bx + 10;
    avatar(dc, d.me.main, mx + (sw - 32) / 2, my, 32, d.me.avatar, d.me.name);
    party_name(dc, bare_name(d.me.name), mx, my + 36, sw, 0, P.text);
    tx(dc, L"Leader", mx, my + 52, g_f11, kOk, sw, DT_CENTER);
    mx += sw;
    open_seat(dc, mx + (sw - 32) / 2, my, 32); tx(dc, L"+", mx + (sw - 32) / 2, my + 6, g_f15, P.accent, 32, DT_CENTER);
    tx(dc, L"Invite", mx, my + 36, g_f12, P.accent, sw, DT_CENTER);
    hit(R(mx + 4, my - 2, sw - 8, 54), A_PARTY_INVITE, 0);
    return y + bh + 10;
  }
  // Invited and not in yet (ten minutes at most): a dim slot each, "Invited" under the name
  g_invites.erase(std::remove_if(g_invites.begin(), g_invites.end(), [&](const PendingInvite& i) {
    if (GetTickCount64() - i.at > 600000) return true;
    for (const auto& m : lobby.members) if (_wcsicmp(bare_name(w(m.name)).c_str(), bare_name(i.name).c_str()) == 0) return true;   // in now (names with or without #tag)
    return false; }), g_invites.end());
  // Everyone in the party shows (owner 12-13: "I can only see 3 slots when there's 6 players"): four a row, the card
  // growing a row at a time; a party of up to four entries looks as before.
  const int cap_now = lobby.capacity > 0 ? lobby.capacity : 6;
  const int entries = (int)lobby.members.size() + (int)g_invites.size() + ((int)lobby.members.size() < cap_now ? 1 : 0);
  const int per_row = 4, rows = std::max(1, (entries + per_row - 1) / per_row);
  const double bx = x0, bw = 247, bh = 122 + (rows - 1) * 70.0;
  pf13_panel(dc, bx, y, bw, bh);
  tx(dc, L"Your party", bx + 13, y + 15, g_f13b, kOk);
  const int cap = lobby.capacity > 0 ? lobby.capacity : 6;
  tx(dc, std::to_wstring(lobby.members.size()) + L"/" + std::to_wstring(cap), bx + 13 + text_w(dc, g_f13b, L"Your party") * 96.0 / dpi() + 6, y + 16, g_f11, P.dim);
  outline_button(dc, bx + bw - 76, y + 9, 64, 24, L"Leave", false, false, A_LEAVE_ROOM, 0);
  double mx = bx + 10; double my = y + 44;
  const std::string host = lobby.host.empty() ? std::string() : lobby.host;
  int shown = 0;
  // owner 12-06: names fit (they cut to "Shadow..." with room to spare): the slots share the card's width
  const int slots = std::min(per_row, entries);
  auto next_slot = [&] { if (shown % per_row == 0) { mx = bx + 10; my += 70; } };   // after ++shown: a full row starts the next
  const double sw = std::min(76.0, (bw - 20) / std::max(1, slots));
  for (const auto& m : lobby.members) {
    const std::wstring name = w(m.name);
    int main = -1; std::string pic;   // their main and picture when the online list knows them (you included)
    auto same = [&](const std::wstring& a) { return _wcsicmp(bare_name(a).c_str(), bare_name(name).c_str()) == 0; };
    if (d.me_known && (same(d.me.name) || same(d.me.code))) { main = d.me.main; pic = d.me.avatar; }
    else for (const auto& pl : d.players) if (same(pl.name) || same(pl.code)) { main = pl.main; pic = pl.avatar; break; }
    avatar(dc, main, mx + (sw - 32) / 2, my, 32, pic, name);   // the letter the online list shows when there is no picture (12-11: grey heads)
    if (!host.empty() && m.name == host) tx(dc, L"★", mx + (sw + 32) / 2 - 4, my - 6, g_f12, kTier[2]);
    party_name(dc, bare_name(name), mx, my + 36, sw, shown % per_row, P.text);
    const bool leader = !host.empty() && m.name == host;
    tx(dc, leader ? L"Leader" : lobby.in_match ? L"In a match" : m.ready ? L"Ready" : L"Waiting", mx, my + 52, g_f11, leader || m.ready ? kOk : kAmber, sw, DT_CENTER);
    mx += sw; ++shown; next_slot();
  }
  // 12-06 (owner's pick: a greyed "Invited" slot with the friend's stock icon and a timer): their icon, greyed by the
  // card's own colour over it, and the minutes left under the name
  for (const auto& inv : g_invites) {
    int main = -1; std::string pic;
    for (const auto& pl : d.players) if (_wcsicmp(pl.name.c_str(), inv.name.c_str()) == 0 || _wcsicmp(pl.code.c_str(), std::wstring(inv.user.begin(), inv.user.end()).c_str()) == 0) { main = pl.main; pic = pl.avatar; break; }
    avatar(dc, main, mx + (sw - 32) / 2, my, 32, pic, inv.name);
    {
      static HDC tint = nullptr;
      if (!tint) { tint = CreateCompatibleDC(nullptr); HBITMAP bm = CreateCompatibleBitmap(GetDC(nullptr), 1, 1); SelectObject(tint, bm); }
      const RECT one{0, 0, 1, 1}; HBRUSH br = CreateSolidBrush(P.raised); FillRect(tint, &one, br); DeleteObject(br);
      const RECT r = R(mx + (sw - 36) / 2, my - 2, 36, 36);
      const BLENDFUNCTION bf{AC_SRC_OVER, 0, 150, 0};
      AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, tint, 0, 0, 1, 1, bf);
    }
    party_name(dc, bare_name(inv.name), mx, my + 36, sw, shown % per_row, P.dim);
    const ULONGLONG left_ms = 600000 - std::min<ULONGLONG>(600000, GetTickCount64() - inv.at);
    wchar_t t[24]; std::swprintf(t, 24, L"Invited %d:%02d", (int)(left_ms / 60000), (int)(left_ms / 1000 % 60));
    tx(dc, t, mx - 4, my + 52, g_f11, kAmber, sw + 8, DT_CENTER);   // 4 px inside the card at the fourth slot (56 apart)
    mx += sw; ++shown; next_slot();
  }
  if ((int)lobby.members.size() < cap) {   // Invite: your room's code to paste to a friend (the game's invite opens there)
    open_seat(dc, mx + (sw - 32) / 2, my, 32); tx(dc, L"+", mx + (sw - 32) / 2, my + 6, g_f15, P.accent, 32, DT_CENTER);
    tx(dc, L"Invite", mx, my + 36, g_f12, P.accent, sw, DT_CENTER);
    hit(R(mx + 4, my - 2, sw - 8, 54), A_PARTY_INVITE, 0);
  }
  return y + bh + 10;
}

// ---------------------------------------------------------------- Create room (owner 12-05: a full dialog in the launcher)
// "Create room opens a full dialog in the launcher (all lobby options), then launches into the room": the room's own
// settings as LS2 shows them in the game (Privacy, Mode, Stocks, Items), each with arrows; Create room starts the game
// into that room and the host's select takes them as its own (MuHostApi.launch_room_rules). Room limit is the room's
// (4 doors, 6 when seats 5-6 fill), so it is not a choice here.
// Owner 12-08: privacy Public / Friends / Private (YouGame's public: true / its default / public: false), the room's
// size (2 to 6 players; the rest of the seats are closed) and an optional password (YouGame's lobby code).
struct CreateDialog { bool open = false; int privacy = 0, size = 6, mode = 0, stocks = 4, items = 0; } g_create;   // items: 0 off, 1-5
HWND g_cr_pass = nullptr;   // the Password row's box
const wchar_t* const kCrItems[6] = {L"Off", L"Very low", L"Low", L"Medium", L"High", L"Very high"};
void beta_create_open() {
  g_create={true,saved_privacy,saved_size,saved_mode,saved_stocks,saved_items}; if (g_cr_pass) SetWindowTextW(g_cr_pass, L""); }
bool beta_create_showing() { return g_create.open; }
void beta_create_step(int row, int dir) {
  if (row == 0) g_create.privacy = (g_create.privacy + dir + 3) % 3;
  else if (row == 1) g_create.size = std::clamp(g_create.size + dir, 2, 6);
  else if (row == 3) g_create.mode ^= 1;
  else if (row == 4) g_create.stocks = std::clamp(g_create.stocks + dir, 1, 99);
  else if (row == 5) g_create.items = (g_create.items + dir + 6) % 6;
  InvalidateRect(g_window, nullptr, FALSE);
}
void beta_create_go() {
  if (launcher::yglobby::repeat_press()) return;
  g_create.open = false;
  launcher::yglobby::set_room_rules_want(g_create.mode, g_create.stocks, g_create.items == 0 ? 0xFF : g_create.items - 1);
  wchar_t pass[32] = {}; if (g_cr_pass) GetWindowTextW(g_cr_pass, pass, 25);
  if (g_cr_pass) ShowWindow(g_cr_pass, SW_HIDE);
  std::string p8; for (const wchar_t* c = pass; *c; ++c) if (*c >= 32 && *c < 127) p8 += (char)*c;
  // Owner 12-13 ("hold the room and play without even opening the game"): the room is held by this launcher and listed
  // (Public, no password) with nobody's game open. Friends join it here; Start opens everyone's game into one Friends
  // room with these rules (WM_APP_ROOM_LAUNCH). A password keeps the room off the list: it is joined by invite.
  // The game's room needs no password then: only the room's members are given its code.
  // Owner 12-13: Public is listed (with a lock when it has a password); Friends only lets in the host's friends, Private
  // only invited players; the password is asked of anyone joining. The game room at Start gets the same rules.
  launcher::yglobby::set_room_settings_want(g_create.privacy, g_create.size, p8);
  launcher::room::open(std::string(), 0, g_create.privacy == 0, g_create.privacy, p8);
  launcher::yglobby::bind_room_options(launcher::room::current().code);
  toast(g_create.privacy == 0 ? L"Public room created. Press Start when everyone is in."
                               : g_create.privacy == 1 ? L"Friends-only room created. Invite friends, then press Start."
                                                       : L"Private room created. Invite players, then press Start.");
}
void beta_create_dialog(HDC dc, int W, int H) {
  if (!g_create.open) { if (g_cr_pass && IsWindowVisible(g_cr_pass)) ShowWindow(g_cr_pass, SW_HIDE); return; }
  const double right = W * 96.0 / dpi(), bottom = H * 96.0 / dpi();
  hit(R(0, 0, right, bottom), A_CR_KEEP);   // the page under it takes no clicks while it is open
  const double w = 440, rh = 40, h = 74 + 6 * (rh + 8) + 64, x = 216 + (right - 216 - 300 - w) / 2, y = (bottom - h) / 2;   // the page's middle (sidebar 216, rail 300)
  box(dc, x + 3, y + 4, w, h, 12, &P.shell, nullptr);
  box(dc, x, y, w, h, 12, &P.shell, &P.line_strong);
  hit(R(x, y, w, h), A_CR_KEEP);
  mt(dc, L"Create room", x + 22, y + 18, 23, RGB(255, 255, 255));
  // Rulesets button hidden until that page is finished (owner 12-12).
  hline(dc, x + 1, y + 60, w - 2, P.line_strong);
  const wchar_t* names[6] = {L"Privacy", L"Room size", L"Password", L"Mode", L"Stocks", L"Items"};
  const wchar_t* privacy[3] = {L"Public", L"Friends", L"Private"};
  const std::wstring vals[6] = {privacy[g_create.privacy], std::to_wstring(g_create.size) + L" players", L"",
                                g_create.mode ? L"Teams" : L"Free-for-all", std::to_wstring(g_create.stocks), kCrItems[g_create.items]};
  for (int r = 0; r < 6; ++r) {
    const double ry = y + 74 + r * (rh + 8);
    box(dc, x + 18, ry, w - 36, rh, 8, &P.page, &P.line_strong);
    tx(dc, names[r], x + 34, ry + (rh - 17) / 2, g_f13b, P.text);
    // the value between its arrows, on the row's right; each arrow is its own button
    const double vx = x + w - 18 - 200;
    if (r == 2) {   // Password: a box, empty for none (YouGame asks anyone joining by link for it)
      box(dc, vx, ry + 6, 188, rh - 12, 6, &P.shell, &P.line_strong);
      if (g_cr_pass) { place_edit(g_cr_pass, RECT{X(vx + 8), X(ry + 11), X(vx + 180), X(ry + 11) + X(17)});
        SendMessageW(g_cr_pass, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"None").c_str()); }
      continue;
    }
    for (int dir = 0; dir < 2; ++dir) {
      const double ax = dir ? x + w - 18 - 40 : vx, ay = ry + 4;
      if (is_hot(A_CR_STEP, r * 2 + dir)) fill_box(dc, ax, ay, 32, rh - 8, 6, P.soft_page);
      mt(dc, dir ? L">" : L"<", ax, ay + (rh - 8 - 22) / 2, 22, P.accent, 32, 0, DT_CENTER);
      hit(R(ax, ay, 32, rh - 8), A_CR_STEP, r * 2 + dir);
    }
    tx(dc, vals[r], vx + 32, ry + (rh - 17) / 2, g_f13b, kTier[2], 200 - 32 - 40, DT_CENTER);
  }
  const double by = y + h - 50;
  frame_button(dc, x + w - 18 - 150 - 12 - 96, by, 96, 32, L"Cancel", 16, A_CR_CANCEL, 0);   // the blue buttons (owner 12-12)
  frame_button(dc, x + w - 18 - 150, by, 150, 32, L"Create room", 19, A_CR_GO);
}

// ---------------------------------------------------------------- PF2: the player menu
enum { PMI_INVITE = 1, PMI_MESSAGE, PMI_JOIN, PMI_WATCH, PMI_PROFILE, PMI_REMOVE, PMI_ADD, PMI_ACCEPT };
void select_dm(const std::string& user);
void open_docked_dm(const std::string& user);
struct PItem { int id; const wchar_t* label; bool on; bool red; };
std::vector<PItem> pmenu_items(const launcher::yglobby::Player& pl) {
  std::vector<PItem> v;
  v.push_back({PMI_INVITE, L"Invite to party", true, false});
  v.push_back({PMI_MESSAGE, L"Message", !pl.code.empty(), false});
  v.push_back({PMI_JOIN, pl.party.empty() ? L"Join their party (not in one)" : L"Join their party", !pl.party.empty(), false});
  if (!pl.watch_room.empty() && !pl.you) v.push_back({PMI_WATCH, L"Watch match", true, false});
  v.push_back({PMI_PROFILE, L"View profile", !pl.code.empty(), false});
  if (pl.link == 1 || (pl.friend_ && pl.link == 0)) v.push_back({PMI_REMOVE,   // 12-06: a listed friend is never offered "Add friend"
    L"Remove friend", !pl.code.empty(), true});
  else if (pl.link == 3) v.push_back({PMI_ACCEPT, L"Accept friend request", true, false});
  else if (pl.link == 0) v.push_back({PMI_ADD, L"Add friend", !pl.code.empty(), false});
  return v;
}
void beta_player_menu(HDC dc, const launcher::yglobby::Data& d, int W, int H) {
  if (g_pmenu < 0) return;
  const auto who = std::find_if(d.players.begin(), d.players.end(), [&](const auto& p) { return _wcsicmp(p.code.c_str(), g_pmenu_user.c_str()) == 0; });
  const bool stub = who == d.players.end() && !g_pmenu_stub.code.empty() && _wcsicmp(g_pmenu_stub.code.c_str(), g_pmenu_user.c_str()) == 0;
  if ((who == d.players.end() && !stub) || (!stub && who->you)) { g_pmenu = -1; return; }
  const auto& pl = stub ? g_pmenu_stub : *who;
  const auto items = pmenu_items(pl);
  const double mw_ = 184, ih = 31, hh = 50, mh = hh + ih * items.size() + 8;
  const double right = W * 96.0 / dpi(), bottom = H * 96.0 / dpi();
  const double x = std::clamp(g_pmenu_x, 8.0, right - mw_ - 8), y = std::clamp(g_pmenu_y, 8.0, bottom - mh - 8);
  hit(R(0, 0, right, bottom), A_PMENU_CLOSE);   // a click anywhere else closes it (hits later in the list win)
  box(dc, x + 2, y + 3, mw_, mh, 9, &P.shell, nullptr);   // its shadow
  box(dc, x, y, mw_, mh, 9, &P.shell, &P.line_strong);
  hit(R(x, y, mw_, mh), A_PMENU_KEEP);
  avatar(dc, pl.main, x + 11, y + 11, 26, pl.avatar, pl.name);
  tx(dc, pl.name, x + 44, y + 9, g_f13b, RGB(255, 255, 255), mw_ - 52);
  tx(dc, !pl.party.empty() ? (launcher::yglobby::room_locked(std::string(pl.party.begin(), pl.party.end())) ? L"In a room (password)" : L"In a room") : pl.in_match ? L"In a match" : L"In menus", x + 44, y + 26, g_f12, pl.in_match ? kAmber : kOk);
  hline(dc, x + 1, y + hh - 4, mw_ - 2, P.line_strong);
  double iy = y + hh;
  for (const auto& it : items) {
    if (it.on && is_hot(A_PMENU_ITEM, it.id)) fill_box(dc, x + 4, iy, mw_ - 8, ih, 5, P.soft_page);
    tx(dc, it.label, x + 13, iy + 7, g_f13, !it.on ? P.dim : it.red ? RGB(0xFF, 0x6B, 0x6B) : P.text);
    if (it.on) hit(R(x + 4, iy, mw_ - 8, ih), A_PMENU_ITEM, it.id);
    iy += ih;
  }
}
void beta_player_action(int id) {
  const auto d = launcher::yglobby::current();
  if (g_pmenu < 0) return;
  g_pmenu = -1;
  const auto who = std::find_if(d.players.begin(), d.players.end(), [&](const auto& p) { return _wcsicmp(p.code.c_str(), g_pmenu_user.c_str()) == 0; });
  const bool stub = who == d.players.end() && !g_pmenu_stub.code.empty() && _wcsicmp(g_pmenu_stub.code.c_str(), g_pmenu_user.c_str()) == 0;
  if ((who == d.players.end() && !stub) || (!stub && who->you)) return;
  const auto& pl = stub ? g_pmenu_stub : *who;
  const auto items = pmenu_items(pl);
  if (std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.id == id && item.on; })) return;
  const std::string user(pl.code.begin(), pl.code.end());
  const std::wstring page = L"https://yougame.co/u/" + std::wstring(user.begin(), user.end());
  switch (id) {
    case PMI_INVITE: invite_to_party(user, pl.name); InvalidateRect(g_window, nullptr, FALSE); return;   // owner 12-04: never opens the game
    case PMI_MESSAGE:
      launcher::yglobby::dm_open(user, pl.name, pl.code, pl.main, pl.avatar);
      if (launcher::yglobby::dm_style() == 0) open_docked_dm(user); else select_dm(user);
      InvalidateRect(g_window, nullptr, FALSE); return;
    case PMI_PROFILE: ShellExecuteW(nullptr, L"open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return;
    case PMI_REMOVE: ShellExecuteW(nullptr, L"open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL); toast(fill(L"Remove {} on their YouGame page.", pl.name)); return;
    case PMI_JOIN: if (!pl.party.empty()) launcher::yglobby::join(pl.party, 0, toast); return;
    case PMI_WATCH:
      if (!launcher::yglobby::repeat_press())
        toast(launcher::yglobby::watch(pl.watch_room));
      return;
    case PMI_ADD: case PMI_ACCEPT:
      launcher::yglobby::friend_action(user, id == PMI_ACCEPT, [](const std::wstring& say) { if (g_window) PostMessageW(g_window, WM_APP + 3, 0, (LPARAM)new std::wstring(say)); });
      return;
  }
}


// ---------------------------------------------------------------- colour text (owner 12-04: emoji in every chat)
// GDI draws emoji in black and white; DirectWrite through a Direct2D target bound to the page's DC draws them in
// colour (the system's emoji font, as the game's chat does). Text runs and :fox: fighter codes are laid out here.
namespace ctext {
// :walter: and :bailey: (launcher.rc 301, 302), decoded once by GDI+ and drawn with their transparency.
Gdiplus::Bitmap* emote_bitmap(int which) {
  static Gdiplus::Bitmap* cache[2] = {nullptr, nullptr};
  static bool tried[2] = {false, false};
  if (which < 0 || which > 1) return nullptr;
  if (!tried[which]) {
    tried[which] = true;
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(301 + which), MAKEINTRESOURCEW(10));
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    const void* data = g ? LockResource(g) : nullptr;
    if (data) if (IStream* st = SHCreateMemStream((const BYTE*)data, SizeofResource(nullptr, r))) {
      cache[which] = Gdiplus::Bitmap::FromStream(st); st->Release();
      if (cache[which] && cache[which]->GetLastStatus() != Gdiplus::Ok) { delete cache[which]; cache[which] = nullptr; }
    }
  }
  return cache[which];
}
void draw_emote(HDC dc, int which, int x, int y, int px) {
  Gdiplus::Bitmap* b = emote_bitmap(which);
  if (!b) return;
  Gdiplus::Graphics g(dc);
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.DrawImage(b, x, y, px, px);
}
ID2D1Factory* g_d2d = nullptr;
IDWriteFactory* g_dw = nullptr;
ID2D1DCRenderTarget* g_rt = nullptr;
bool ready() {
  static bool tried = false;
  if (tried) return g_rt != nullptr;
  tried = true;
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d))) return false;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_dw)))) return false;
  const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(g_gpu_accel ? D2D1_RENDER_TARGET_TYPE_DEFAULT : D2D1_RENDER_TARGET_TYPE_SOFTWARE,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
  if (FAILED(g_d2d->CreateDCRenderTarget(&props, &g_rt))) g_rt = nullptr;
  return g_rt != nullptr;
}
// Owner 12-14 ("everything in the chat feels too slow, 100x faster"): a repaint with a full chat took 50 to 300 ms
// (launcher-paint.log). Each word made a new text format and layout, and bound the Direct2D target to the WHOLE window's
// bitmap, so every word copied the full window in and out. Now formats and layouts are kept, a draw binds only the
// pixels its text covers (nothing at all when they are outside the clip), and a chat line's words share one pass.
struct Cached { IDWriteTextLayout* l = nullptr; float w = 0, h = 0, left = 0; };
IDWriteTextFormat* format(float px, bool bold) {
  static std::unordered_map<int, IDWriteTextFormat*> formats;
  const int key = (int)(px * 16) * 2 + (bold ? 1 : 0);
  if (const auto it = formats.find(key); it != formats.end()) return it->second;
  IDWriteTextFormat* fmt = nullptr;
  if (FAILED(g_dw->CreateTextFormat(L"Segoe UI", nullptr, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"", &fmt))) fmt = nullptr;
  return formats[key] = fmt;
}
std::unordered_map<std::wstring, Cached>& layout_cache() { static std::unordered_map<std::wstring, Cached> c; return c; }
// Called at the start of a paint only: a chat line holds pointers into the cache until its one pass is drawn.
void trim_cache() {
  auto& cache = layout_cache();
  if (cache.size() < 4000) return;
  for (auto& [k, v] : cache) v.l->Release();
  cache.clear();
}
const Cached* layout(const std::wstring& s, float px, float maxw, bool bold) {
  if (!ready()) return nullptr;
  auto& cache = layout_cache();
  std::wstring key; key.reserve(s.size() + 24);
  key.append(std::to_wstring((int)(px * 16))).push_back(bold ? L'b' : L'|');
  key.append(std::to_wstring((int)maxw)).push_back(L'|');
  key.append(s);
  if (const auto it = cache.find(key); it != cache.end()) return &it->second;
  IDWriteTextFormat* fmt = format(px, bold);
  if (!fmt) return nullptr;
  IDWriteTextLayout* l = nullptr;
  if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, maxw, 10000.0f, &l)) || !l) return nullptr;
  DWRITE_TEXT_METRICS m{}; l->GetMetrics(&m);
  return &(cache[std::move(key)] = Cached{l, m.widthIncludingTrailingWhitespace, m.height, m.left});
}
// Pixel size of s (px: the font's em in pixels), wrapped at maxw pixels.
bool measure(const std::wstring& s, float px, float maxw, float* w, float* h) {
  const Cached* c = layout(s, px, maxw, false);
  if (!c) return false;
  *w = c->w; *h = c->h;
  return true;
}
// Several text runs drawn in one Direct2D pass over the pixels they cover.
struct Run { const Cached* c; float x, y; COLORREF col; };
// The chat's text in ONE pass per paint (owner 12-14 "the whole launcher is laggy"): each pass copies its pixels in and
// out of Direct2D, and one per message was most of a paint. Between batch_begin and batch_flush, runs wait in g_pending.
bool g_batching = false; std::vector<Run> g_pending; RECT g_batch_clip{};
bool draw_runs(HDC dc, const std::vector<Run>& runs, const RECT* only = nullptr);
void batch_begin(RECT clip_dev) { g_batching = true; g_pending.clear(); g_batch_clip = clip_dev; }
void batch_flush(HDC dc) {
  if (!g_batching) return;
  g_batching = false;
  std::vector<Run> runs; runs.swap(g_pending);
  draw_runs(dc, runs, &g_batch_clip);
  g_batching = true;
}
void batch_end(HDC dc) { batch_flush(dc); g_batching = false; }
bool draw_runs(HDC dc, const std::vector<Run>& runs, const RECT* only) {
  if (runs.empty()) return true;
  if (g_batching) { g_pending.insert(g_pending.end(), runs.begin(), runs.end()); return true; }
  RECT box{LONG_MAX, LONG_MAX, LONG_MIN, LONG_MIN};
  for (const auto& r : runs) {
    const float pad = 4 + r.c->h * 0.25f;   // emoji and italics draw a little past their metrics
    box.left = std::min(box.left, (LONG)std::floor(r.x + r.c->left - pad)); box.top = std::min(box.top, (LONG)std::floor(r.y - pad));
    box.right = std::max(box.right, (LONG)std::ceil(r.x + r.c->left + r.c->w + pad)); box.bottom = std::max(box.bottom, (LONG)std::ceil(r.y + r.c->h + pad));
  }
  RECT whole{0, 0, GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES)};
  BITMAP bmp{};
  if (HGDIOBJ cur = GetCurrentObject(dc, OBJ_BITMAP); cur && GetObject(cur, sizeof bmp, &bmp)) whole = RECT{0, 0, bmp.bmWidth, bmp.bmHeight};
  RECT bind{}; if (!IntersectRect(&bind, &box, &whole)) return true;
  if (only && !IntersectRect(&bind, &bind, only)) return true;
  RECT clip{}; const int kind = GetClipBox(dc, &clip);   // the clip box is in logical units: the viewport origin moves it
  POINT org{}; GetViewportOrgEx(dc, &org);
  if (kind == NULLREGION) return true;
  if (kind != ERROR) { OffsetRect(&clip, org.x, org.y); RECT in{}; if (!IntersectRect(&in, &bind, &clip)) return true; }
  RECT dev = bind; OffsetRect(&dev, org.x, org.y);   // BindDC takes device pixels; the runs are in logical ones
  if (FAILED(g_rt->BindDC(dc, &dev))) return false;
  g_rt->BeginDraw();
  ID2D1SolidColorBrush* b = nullptr;
  g_rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &b);
  if (b) for (const auto& r : runs) {
    b->SetColor(D2D1::ColorF(GetRValue(r.col) / 255.0f, GetGValue(r.col) / 255.0f, GetBValue(r.col) / 255.0f));
    g_rt->DrawTextLayout(D2D1::Point2F(r.x - bind.left, r.y - bind.top), r.c->l, b, D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  }
  if (b) b->Release();
  return SUCCEEDED(g_rt->EndDraw());
}
// s at (x, y) pixels in c, emoji in their own colours.
bool draw(HDC dc, const std::wstring& s, float x, float y, float px, float maxw, COLORREF c, bool bold = false) {
  const Cached* l = layout(s, px, maxw, bold);
  if (!l) return false;
  return draw_runs(dc, {Run{l, x, y, c}});
}
std::wstring wide8(const std::string& v) {
  std::wstring out; const int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), nullptr, 0);
  if (n > 0) { out.resize(n); MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), out.data(), n); }
  return out;
}
// A chat line in pieces: text (with emoji) and fighter icons (:fox:, the game's codes, chat_wire.h).
struct Piece { std::wstring text; int fighter = -1; int emote = -1; float w = 0, h = 0; };   // emote 0 Walter, 1 Bailey
std::vector<Piece> pieces(const std::string& utf8) {
  std::vector<Piece> out;
  std::string run;
  for (size_t i = 0; i < utf8.size();) {
    if (utf8.compare(i, 8, ":walter:") == 0 || utf8.compare(i, 8, ":bailey:") == 0) {
      if (!run.empty()) { Piece p; p.text = wide8(run); out.push_back(p); run.clear(); }
      Piece p; p.emote = utf8.compare(i, 8, ":walter:") == 0 ? 0 : 1; out.push_back(p); i += 8; continue;
    }
    size_t len = 0;
    const int f = chat::wire::icon_at(utf8, i, &len);
    if (f >= 0) {
      if (!run.empty()) { Piece p; p.text = wide8(run); out.push_back(p); run.clear(); }
      Piece p; p.fighter = f; out.push_back(p); i += len; continue;
    }
    run += utf8[i++];
  }
  if (!run.empty()) { Piece p; p.text = wide8(run); out.push_back(p); }
  return out;
}
// Size of a line laid out at maxw (icons are 1.35 em squares inline; text wraps by words).
struct Laid { float w = 0, h = 0; std::vector<std::pair<Piece, std::pair<float, float>>> at; };
Laid lay_uncached(const std::string& utf8, float px, float maxw);
// Seimy 12-13 ("the launcher runs at 1 FPS"): each chat line was laid out word by word with DirectWrite on every repaint,
// two or three times a line (about 100 ms a repaint with a full chat). A line's layout depends only on its text, size and
// width, so it is kept and reused; the cache starts over once it holds 2000 layouts.
Laid lay(const std::string& utf8, float px, float maxw) {
  static std::unordered_map<std::string, Laid> cache;
  std::string key; key.reserve(utf8.size() + 24);
  key.append(std::to_string((int)(px * 10))).push_back('|');
  key.append(std::to_string((int)maxw)).push_back('|');
  key.append(utf8);
  if (const auto it = cache.find(key); it != cache.end()) return it->second;
  if (cache.size() >= 2000) cache.clear();
  return cache.emplace(std::move(key), lay_uncached(utf8, px, maxw)).first->second;
}
Laid lay_uncached(const std::string& utf8, float px, float maxw) {
  Laid out;
  const float icon = px * 1.35f, line_h = px * 1.45f;
  float x = 0, y = 0, row_h = line_h;
  auto place = [&](const Piece& p, float w, float h) {
    if (x > 0 && x + w > maxw) { y += row_h; x = 0; row_h = line_h; }
    out.at.push_back({p, {x, y}}); x += w; row_h = std::max(row_h, h); out.w = std::max(out.w, x);
  };
  for (const Piece& p : pieces(utf8)) {
    if (p.fighter >= 0 || p.emote >= 0) { place(p, icon + 2, icon); continue; }
    // words, so a long line wraps
    size_t a = 0;
    while (a < p.text.size()) {
      if (p.text[a] == L'\n' || p.text[a] == L'\r') {   // a line break in the message (owner 12-14: pasted lines)
        if (p.text[a] == L'\r' && a + 1 < p.text.size() && p.text[a + 1] == L'\n') ++a;
        y += row_h; x = 0; row_h = line_h; ++a; continue;
      }
      size_t b = p.text.find_first_of(L" \n\r", a);
      b = b == std::wstring::npos ? p.text.size() : p.text[b] == L' ' ? b + 1 : b;
      Piece w; w.text = p.text.substr(a, b - a);
      float ww = 0, hh = 0;
      if (!measure(w.text, px, 10000.0f, &ww, &hh)) { ww = px * 0.55f * (float)w.text.size(); hh = line_h; }
      if (ww > maxw) {   // a very long word: its own wrapped block
        float bw = 0, bh = 0; measure(w.text, px, maxw, &bw, &bh);
        if (x > 0) { y += row_h; x = 0; row_h = line_h; }
        w.w = maxw; out.at.push_back({w, {0, y}}); y += bh; out.w = std::max(out.w, bw); x = 0; row_h = line_h; a = b; continue;
      }
      place(w, ww, hh);
      a = b;
    }
  }
  out.h = y + row_h;
  return out;
}
void draw_laid(HDC dc, const Laid& l, float x0, float y0, float px, COLORREF c) {
  const float icon = px * 1.35f;
  std::vector<Run> runs;   // the text goes in one pass after the icons and the @name pills (which sit under it)
  auto text = [&](const std::wstring& s, float x, float y, float maxw, COLORREF col) {
    if (const Cached* k = layout(s, px, maxw, false)) runs.push_back({k, x, y, col});
  };
  for (const auto& [p, xy] : l.at) {
    if (p.emote >= 0) draw_emote(dc, p.emote, (int)(x0 + xy.first), (int)(y0 + xy.second - px * 0.1f), (int)icon);
    else if (p.fighter >= 0) launcher::yglobby::draw_stock(dc, p.fighter, (int)(x0 + xy.first), (int)(y0 + xy.second - px * 0.1f), (int)icon);
    else if (p.text.size() > 1 && p.text[0] == L'@' && !iswspace(p.text[1])) {   // an @name: a pill, as Discord shows it (owner 12-12)
      std::wstring word = p.text; while (!word.empty() && iswspace(word.back())) word.pop_back();
      float ww = 0, hh = 0;
      if (!measure(word, px, 10000.0f, &ww, &hh)) { ww = px * 0.55f * (float)word.size(); hh = px * 1.3f; }
      const int l = (int)(x0 + xy.first - 2), t = (int)(y0 + xy.second), r = (int)(x0 + xy.first + ww + 2), b = (int)(y0 + xy.second + px * 1.3f);
      HBRUSH brush = CreateSolidBrush(RGB(0x3D, 0x42, 0x7E)); HPEN pen = (HPEN)GetStockObject(NULL_PEN);
      HGDIOBJ ob = SelectObject(dc, brush), op = SelectObject(dc, pen);
      RoundRect(dc, l, t, r, b, (int)(px * 0.5f), (int)(px * 0.5f));
      SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(brush);
      text(p.text, x0 + xy.first, y0 + xy.second, p.w > 0 ? p.w : 10000.0f, RGB(0xC9, 0xCD, 0xFF));
    }
    else text(p.text, x0 + xy.first, y0 + xy.second, p.w > 0 ? p.w : 10000.0f, c);
  }
  draw_runs(dc, runs);
}
}  // namespace ctext
std::wstring wide_of8(const std::string& utf8) { return ctext::wide8(utf8); }
void emoji_text_draw(HDC dc, const std::string& utf8, double x, double y, double size) {
  const float px = (float)X(size);
  ctext::draw_laid(dc, ctext::lay(utf8, px, 1000.0f), (float)X(x), (float)X(y), px, P.text);
}

// ---------------------------------------------------------------- the emoji and fighter picker
// One round button at the right end of every Message box; a panel above it: emoji on top, the 26 fighters' stock
// icons under them (their :code:, drawn as icons in every chat, the game's included).
// Owner 12-15 ("missing some emojis like wave and crossed hands"): the whole set in launcher_emoji.h, five rows shown,
// the wheel scrolls it, the hovered one's :name: beside the heading.
constexpr int kPickEmojiBase = 1000, kPickRows = 5;
int g_pick_scroll = 0;   // rows scrolled down
RECT g_pick_emoji_area{};
bool g_pick_pub = false;   // the picker was opened from the public chat's box (owner 12-08), else a direct message's
// The names a chat line may @mention that have a space in them (the chat's senders and the players online), set each
// time the chat is drawn. An @mention of one is kept as one word (a no-break space inside), so the whole name is the
// pill and the click (12-21 owner screenshot: "@Toasted Bun" marked only "@Toasted"). g_spaced_names is near the top.
std::wstring keep_mentions_whole(const std::wstring& w) {
  if (w.find(L'@') == std::wstring::npos || g_spaced_names.empty()) return w;
  std::wstring out = w;
  for (size_t at = out.find(L'@'); at != std::wstring::npos; at = out.find(L'@', at + 1)) {
    size_t best = 0;
    for (const auto& n : g_spaced_names)
      if (n.size() > best && at + 1 + n.size() <= out.size() && _wcsnicmp(out.c_str() + at + 1, n.c_str(), n.size()) == 0 &&
          (at + 1 + n.size() == out.size() || !iswalnum(out[at + 1 + n.size()]))) best = n.size();
    for (size_t k = at + 1; k < at + 1 + best; ++k) if (out[k] == L' ') out[k] = L'\u00A0';
  }
  return out;
}
std::string public_body8(const std::wstring& w_in) {
  const std::wstring w = keep_mentions_whole(w_in);
  std::string s;
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  if (n > 0) { s.resize(n); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr); }
  return s;
}
double public_body_height(const std::wstring& body, double x, double body_x, double right, bool* inline_body) {
  const float px = (float)X(13);
  const ctext::Laid one = ctext::lay(public_body8(body), px, (float)X(right - body_x));
  *inline_body = one.h <= px * 1.6f;
  if (*inline_body) return 21;
  return 22 + ctext::lay(public_body8(body), px, (float)X(right - x)).h * 96.0 / dpi();
}
void public_body_draw(HDC dc, const std::wstring& body, double x, double body_x, double right, double y, bool inline_body) {
  const float px = (float)X(13);
  const ctext::Laid laid = ctext::lay(public_body8(body), px, (float)X(right - (inline_body ? body_x : x)));
  ctext::draw_laid(dc, laid, (float)X(inline_body ? body_x : x), (float)X(inline_body ? y + 1 : y + 18), px, P.text);
}
double chat_body_h(const std::wstring& body, double w) {
  const float px = (float)X(13);
  return std::max(18.0, (double)ctext::lay(public_body8(body), px, (float)X(w)).h * 96.0 / dpi());
}
// Where the message's last word ends (page units, from its top left): "(edited)" goes there.
std::pair<double, double> chat_body_end(const std::wstring& body, double w) {
  const float px = (float)X(13);
  const ctext::Laid laid = ctext::lay(public_body8(body), px, (float)X(w));
  double ex = 0, ey = 0;
  for (const auto& [p, xy] : laid.at) {
    float pw = p.w, ph = 0;
    if (pw <= 0 && !p.text.empty()) ctext::measure(p.text, px, 10000.0f, &pw, &ph);   // a word's piece keeps no width
    if (xy.second > ey + 0.5 || (std::abs(xy.second - ey) <= 0.5 && xy.first + pw > ex)) { ex = xy.first + pw; ey = xy.second; }
  }
  return {ex * 96.0 / dpi(), ey * 96.0 / dpi()};
}
void chat_body_draw(HDC dc, const std::wstring& body, double x, double y, double w) {
  const float px = (float)X(13);
  const ctext::Laid laid = ctext::lay(public_body8(body), px, (float)X(w));
  ctext::draw_laid(dc, laid, (float)X(x), (float)X(y), px, P.text);
}
std::vector<ChatMention> chat_mentions(const std::wstring& body, double x, double y, double w) {
  std::vector<ChatMention> out;
  if (body.find(L'@') == std::wstring::npos) return out;
  const float px = (float)X(13);
  const ctext::Laid laid = ctext::lay(public_body8(body), px, (float)X(w));
  const double k = 96.0 / dpi();
  for (const auto& [p, xy] : laid.at) {
    if (p.fighter >= 0 || p.emote >= 0 || p.text.size() < 2 || p.text[0] != L'@' || iswspace(p.text[1])) continue;
    std::wstring name = p.text.substr(1);
    while (!name.empty() && !(iswalnum(name.back()) || name.back() == L'_' || name.back() == L'#')) name.pop_back();
    if (name.empty()) continue;
    float ww = 0, hh = 0;
    if (!ctext::measure(L"@" + name, px, 10000.0f, &ww, &hh)) ww = px * 0.55f * (float)(name.size() + 1);
    for (auto& ch : name) if (ch == L'\u00A0') ch = L' ';   // a whole spaced name (keep_mentions_whole): the player's own name
    out.push_back({name, x + xy.first * k - 2, y + xy.second * k, ww * k + 4, px * 1.3 * k});
  }
  return out;
}
void picker_button(HDC dc, double x, double y, bool pub) {
  const bool hot = is_hot(A_DM_PICK, pub ? 1 : 0) || (g_pick_open && g_pick_pub == pub);
  if (hot) fill_box(dc, x, y, 24, 24, 12, P.raised);
  ctext::draw(dc, L"\U0001F642", (float)X(x + 4), (float)X(y + 3), (float)X(15), 1000.0f, P.dim);
  hit(R(x, y, 24, 24), A_DM_PICK, pub ? 1 : 0);
  if (!g_pick_open || g_pick_pub == pub) { g_pick_x = x; g_pick_y = y; }
}
void picker_panel(HDC dc) {
  if (!g_pick_open) return;
  const double cell = 30, pw = 8 * cell + 16, ph = kPickRows * cell + 4 * cell + 40 + cell + 16;
  const double x = std::max(8.0, g_pick_x + 24 - pw);
  double y = g_pick_y - ph - 8;
  box(dc, x + 2, y + 3, pw, ph, 10, &P.shell, nullptr);
  box(dc, x, y, pw, ph, 10, &P.raised, &P.accent);
  hit(R(x, y, pw, ph), A_DM_PICK_KEEP, 0);
  tx(dc, L"Melee Unlocked", x + 10, y + 6, g_f11, P.dim);   // Walter and Bailey (owner 12-04)
  for (int i = 0; i < 2; ++i) {
    const double cx = x + 8 + i * cell, cy = y + 22;
    if (is_hot(A_DM_PICK_ITEM, 200 + i)) fill_box(dc, cx, cy, cell - 2, cell - 2, 6, P.soft_page);
    ctext::draw_emote(dc, i, X(cx + 2), X(cy + 2), X(24));
    hit(R(cx, cy, cell - 2, cell - 2), A_DM_PICK_ITEM, 200 + i);
  }
  y += cell + 16;
  tx(dc, L"Emoji", x + 10, y + 6, g_f11, P.dim);
  const int rows = (launcher::emoji::kCount + 7) / 8;
  g_pick_scroll = std::clamp(g_pick_scroll, 0, std::max(0, rows - kPickRows));
  if (g_hot_act == A_DM_PICK_ITEM && g_hot_arg >= kPickEmojiBase && g_hot_arg < kPickEmojiBase + launcher::emoji::kCount) {
    const std::string n = std::string(":") + launcher::emoji::kAll[g_hot_arg - kPickEmojiBase].name + ":";
    tx(dc, std::wstring(n.begin(), n.end()), x + 60, y + 6, g_f11, P.text2, pw - 70, DT_RIGHT);
  }
  g_pick_emoji_area = R(x, y + 20, pw, kPickRows * cell + 4);
  for (int r = 0; r < kPickRows; ++r) for (int c = 0; c < 8; ++c) {
    const int i = (g_pick_scroll + r) * 8 + c;
    if (i >= launcher::emoji::kCount) break;
    const double cx = x + 8 + c * cell, cy = y + 22 + r * cell;
    if (is_hot(A_DM_PICK_ITEM, kPickEmojiBase + i)) fill_box(dc, cx, cy, cell - 2, cell - 2, 6, P.soft_page);
    ctext::draw(dc, launcher::emoji::kAll[i].glyph, (float)X(cx + 5), (float)X(cy + 4), (float)X(17), 1000.0f, RGB(255, 255, 255));
    hit(R(cx, cy, cell - 2, cell - 2), A_DM_PICK_ITEM, kPickEmojiBase + i);
  }
  if (rows > kPickRows) {   // where the shown rows sit in the whole set
    const double th = kPickRows * cell - 4, bh = std::max(18.0, th * kPickRows / rows), by = y + 22 + (th - bh) * g_pick_scroll / (rows - kPickRows);
    fill_box(dc, x + pw - 6, by, 3, bh, 1.5, P.line_strong);
  }
  const double fy = y + 22 + kPickRows * cell + 4;
  tx(dc, L"Fighters", x + 10, fy - 2, g_f11, P.dim);
  const auto& codes = chat::wire::icon_codes();
  for (int i = 0; i < (int)codes.size(); ++i) {
    const double cx = x + 8 + (i % 8) * cell, cy = fy + 14 + (i / 8) * cell;
    if (is_hot(A_DM_PICK_ITEM, 100 + i)) fill_box(dc, cx, cy, cell - 2, cell - 2, 6, P.soft_page);
    launcher::yglobby::draw_stock(dc, codes[i].character, X(cx + 3), X(cy + 3), X(22));
    hit(R(cx, cy, cell - 2, cell - 2), A_DM_PICK_ITEM, 100 + i);
  }
}
bool picker_wheel(POINT p, int delta) {
  if (!g_pick_open || !PtInRect(&g_pick_emoji_area, p) || !delta) return false;
  g_pick_scroll += delta > 0 ? -1 : 1;   // one row a notch
  return true;
}
void g_react_pick_reset() { g_pick_react_id.clear(); }   // the box's own picker types, never reacts
void beta_react_action(int a, int arg) {
  if (a == A_REACT_ADD && arg >= 0 && arg < (int)g_react_line_ids.size()) {   // the picker, reacting to this message
    g_pick_react_id = g_react_line_ids[arg];
    g_pick_open = true; g_pick_pub = true;
  } else if (a == A_REACT_CHIP && arg >= 0 && arg < (int)g_react_chip_hits.size()) {
    launcher::yglobby::toggle_reaction(g_react_chip_hits[arg].first, g_react_chip_hits[arg].second);
  }
}
void picker_insert(int item) {
  std::wstring add;
  if (item == 200) add = L":walter:";
  else if (item == 201) add = L":bailey:";
  else if (item >= kPickEmojiBase && item < kPickEmojiBase + launcher::emoji::kCount) add = launcher::emoji::kAll[item - kPickEmojiBase].glyph;
  else if (item >= 100 && item - 100 < (int)chat::wire::icon_codes().size()) {
    const std::string code = std::string(":") + chat::wire::icon_codes()[item - 100].code + ":";
    add = std::wstring(code.begin(), code.end());
  }
  if (!g_pick_react_id.empty()) {   // opened from a message's react button: the pick is a reaction
    if (!add.empty()) launcher::yglobby::toggle_reaction(g_pick_react_id, public_body8(add));
    g_pick_react_id.clear(); g_pick_open = false;
    return;
  }
  HWND box = g_pick_pub ? g_pub_edit : g_dm_edit;
  if (add.empty() || !box) return;
  SendMessageW(box, EM_REPLACESEL, TRUE, (LPARAM)add.c_str());
  SetFocus(box);
}

// ---------------------------------------------------------------- Messages (owner 12-04, Brawl Online's chat windows)
// Default: Facebook-style windows docked along the bottom of the page, one per chat, each above its tab (name, code,
// unread count, X); grey bubbles for them on the left, purple ones for you on the right, a Message box at the bottom.
// Option (owner: "the small window bottom right"): the same chats as tabs in a panel at the bottom of the rail (PF13).
// YouGame's own direct messages (launcher_yglobby dm_*); nothing is kept on disk.
std::vector<std::string> g_dm_users;   // the tab index each click names, rebuilt every paint
std::string g_dm_focus;                // last direct conversation selected
const char* const kRailAll = "*all*";   // g_dm_focus: the rail's All tab (the lobby's public chat, owner 12-08)
std::string g_party_chat_scope;        // nonempty only when the shared composer is on the Party tab
using ChatScope = std::pair<bool, std::string>;  // Party room code and a DM user id use different keys
ChatScope g_edit_scope;
std::map<ChatScope, std::wstring> g_chat_drafts;
std::vector<std::string> g_dm_join_codes;   // the party codes of the Join cards drawn, by button
std::map<std::string, std::pair<double, double>> g_dm_off;   // a dragged window's offset from its place (mockup units)
std::string g_dm_drag; POINT g_dm_drag_at{};                  // the window being dragged, the pointer when it started
constexpr COLORREF kDmThem = RGB(0x3B, 0x38, 0x46), kDmMine = RGB(0x55, 0x40, 0x7E), kDmWin = RGB(0x1E, 0x1B, 0x2A);
constexpr COLORREF kPf13PartyInk = RGB(0x8F, 0xE3, 0x9C), kPf13PartyPill = RGB(0x2F, 0x5A, 0x3E),
    kPf13PartyInput = RGB(0x1B, 0x16, 0x30), kPf13PartyEdge = RGB(0x6C, 0x5F, 0xC0),
    kPf13PartyDivider = RGB(0x5A, 0x4F, 0x9A), kPf13PartyText = RGB(0xE4, 0xE0, 0xF5);
constexpr double kPf13ChatHeight = 148;

void set_chat_scope(ChatScope scope) {
  if (scope == g_edit_scope) return;
  if (g_dm_edit && !g_edit_scope.second.empty()) {
    wchar_t text[2001] = {};
    GetWindowTextW(g_dm_edit, text, (int)std::size(text));
    if (text[0]) g_chat_drafts[g_edit_scope] = text;
    else g_chat_drafts.erase(g_edit_scope);
  }
  g_edit_scope = std::move(scope);
  const auto draft = g_chat_drafts.find(g_edit_scope);
  if (g_dm_edit) SetWindowTextW(g_dm_edit, draft == g_chat_drafts.end() ? L"" : draft->second.c_str());
}

void select_dm(const std::string& user) {
  g_party_chat_scope.clear();
  g_dm_focus = user;
  set_chat_scope({false, user});
}

std::optional<launcher::room::State> party_chat_state() {
  if (launcher::yglobby::dm_style() != 1) return std::nullopt;
  // A native Friends room replaces the rendezvous party, never shares or falls back to it.
  if (launcher::yglobby::game_lobby().active) {
    auto game = launcher::yglobby::game_party();
    if (game.connected) return game;
    return std::nullopt;
  }
  auto room = launcher::room::current();
  if (!room.connected || !launcher::room::valid_code(room.code) || room.me.empty() || !room.members.count(room.me)) return std::nullopt;
  return room;
}

double beta_rail_chat_height() {
  if (launcher::yglobby::dm_style() != 1) return 0;
  return kPf13ChatHeight;   // owner 12-08: the lobby chat bottom right too (its All tab), so always
}

void select_party_chat(const std::string& code) {
  g_party_chat_scope = code;
  set_chat_scope({true, code});
}

void open_docked_dm(const std::string& user) {
  // The dock can fit one full conversation beside Chat. Keep the others as tabs,
  // including when the player opens a conversation from the right-click menu.
  for (const auto& c : launcher::yglobby::dm_chats())
    if (c.expanded != (c.user == user)) launcher::yglobby::dm_toggle(c.user);
  select_dm(user);
}

void focus_rail_dm(const std::string& user) {
  for (const auto& chat : launcher::yglobby::dm_chats()) if (chat.user == user) {
    if (!chat.expanded) launcher::yglobby::dm_toggle(user);
    else if (chat.unread > 0) launcher::yglobby::dm_open(user, chat.name, chat.code, chat.main, chat.avatar);
    break;
  }
  select_dm(user);
}

std::vector<launcher::yglobby::DmChat> dock_order(std::vector<launcher::yglobby::DmChat> chats) {
  std::stable_partition(chats.begin(), chats.end(), [](const auto& c) { return c.expanded; });
  return chats;
}

// The bubbles of one chat from the bottom up inside (x, top)..(x + w, bottom), in mockup units.
void dm_bubbles(HDC dc, const launcher::yglobby::DmChat& c, double x, double top, double w, double bottom) {
  HGDIOBJ old = SelectObject(dc, g_f13);
  SetBkMode(dc, TRANSPARENT);
  double y = bottom;
  const double maxw = w * 0.74;
  if (!c.note.empty() || c.messages.empty()) {
    RECT r = R(x + 10, top + 14, w - 20, 80);
    SetTextColor(dc, P.dim);
    const std::wstring s = !c.note.empty() ? c.note : c.loading ? L10(L"Loading messages...") : fill(L"Say hi to {}.", c.name);
    DrawTextW(dc, s.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    r.right = X(x + w - 10);   // a long name is cut with "..." inside the window (agent test 12-08: it ran out both sides)
    DrawTextW(dc, s.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_WORD_ELLIPSIS | DT_EDITCONTROL | DT_NOPREFIX);
    if (!c.note.empty() && c.messages.empty()) { SelectObject(dc, old); return; }
    if (!c.note.empty()) top = r.bottom * 96.0 / dpi() + 6;
  }
  // Owner 12-06 (fix3 joined.png): the same invite sent again shows once (the newest); the party this player is in
  // reads Joined, an older invite (a party since left or replaced) reads Expired; only the newest one offers Join.
  std::set<std::string> cards_seen;
  bool newest_card = true;
  const launcher::room::State in_room = launcher::room::current();
  for (size_t k = c.messages.size(); k-- > 0;) {
    const auto& m = c.messages[k];
    std::wstring t;
    { const int n = MultiByteToWideChar(CP_UTF8, 0, m.text.data(), (int)m.text.size(), nullptr, 0);
      if (n > 0) { t.resize(n); MultiByteToWideChar(CP_UTF8, 0, m.text.data(), (int)m.text.size(), t.data(), n); } }
    if (const std::string code = invite_code_in(m.text); !code.empty()) {   // a party invite: a card with Join
      if (!cards_seen.insert(code).second) continue;   // a duplicate of a newer card
      const bool joined = in_room.connected && in_room.code == code;
      const bool expired = !joined && !newest_card;
      newest_card = false;
      const double ch = 58, cw = w - 16;
      y -= ch + 6;
      if (y < top) break;
      box(dc, x + 8, y, cw, ch, 9, &P.raised, &P.accent);
      tx(dc, m.mine ? L10(L"You invited them to your party") : fill(L"{} invited you to their party", bare_name(c.name)), x + 18, y + 8, g_f13b, RGB(255, 255, 255), cw - 20);
      tx(dc, L10(L"Melee Unlocked") + L" \u00B7 " + std::wstring(1, L'#') + [&] { const std::string sc = lobby_code::short_code(code); return std::wstring(sc.begin(), sc.end()); }() +
             (launcher::yglobby::room_locked(code) ? L" \u00B7 " + L10(L"Password needed") : std::wstring()), x + 18, y + 30, g_f12, P.dim, cw - 100);
      if (!m.mine && (joined || expired)) {
        tx(dc, joined ? L10(L"Joined") : L10(L"Expired"), x + 8 + cw - 76, y + 30, g_f12, joined ? P.accent : P.dim, 64);
      } else if (!m.mine) {
        g_dm_join_codes.push_back(code);
        frame_button(dc, x + 8 + cw - 76, y + 26, 64, 24, L"Join", 15, A_DM_JOIN, (int)g_dm_join_codes.size() - 1);
      }
      continue;
    }
    const float px = (float)X(13);
    const ctext::Laid laid = ctext::lay(m.text, px, (float)X(maxw - 18));
    const double tw = laid.w * 96.0 / dpi(), th = laid.h * 96.0 / dpi();
    const double bw = tw + 18, bh = th + 10;
    y -= bh + 6;
    if (y < top) break;
    const double bx = m.mine ? x + w - 8 - bw : x + 8;
    fill_box(dc, bx, y, bw, bh, 9, m.mine ? kDmMine : kDmThem);
    ctext::draw_laid(dc, laid, (float)X(bx + 9), (float)X(y + 5), px, RGB(255, 255, 255));
  }
  SelectObject(dc, old);
}

// The Message box of the focused chat (the one EDIT; Enter sends).
void dm_input(HDC dc, double x, double y, double w, bool focus) {
  box(dc, x, y, w, 30, 7, &P.page, focus ? &P.accent : &P.line_strong);
  if (focus) picker_button(dc, x + w - 27, y + 3);   // emoji and fighters (owner 12-04)
  // owner 12-05: the box froze on screen while its window was dragged: the Windows box hides during a drag (the
  // drawn placeholder shows) and comes back, repainted, where the window lands.
  if (focus && g_dm_edit && !g_dm_drag.empty()) { if (IsWindowVisible(g_dm_edit)) ShowWindow(g_dm_edit, SW_HIDE); tx(dc, L10(L"Message"), x + 10, y + 7, g_f13, P.dim); return; }
  if (focus && g_dm_edit) {
    place_edit(g_dm_edit, RECT{X(x + 10), X(y + 7), X(x + w - 32), X(y + 7) + X(17)});
    SendMessageW(g_dm_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Message").c_str());
  } else tx(dc, L10(L"Message"), x + 10, y + 7, g_f13, P.dim);
}

std::wstring pf13_chat_time(std::uint64_t at_ms) {
  if (!at_ms) return {};
  const auto seconds = static_cast<std::time_t>(at_ms / 1000);
  std::tm t{};
  if (localtime_s(&t, &seconds) != 0) return {};
  return chat_stamp(seconds);
}

std::wstring pf13_chat_name(const std::string& utf8) {
  const int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), (int)utf8.size(), nullptr, 0);
  if (len <= 0) return L10(L"Player");
  std::wstring name(len, L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), (int)utf8.size(), name.data(), len);
  return bare_name(name);
}

int g_pub_chan = 0;              // 0 All, 1 Party, 2 a friend (g_pub_chan_user)
std::string g_pub_chan_user;
void pf13_party_chat(HDC dc, const launcher::room::State& room, double x, double y, double w, double h);
std::wstring pub_chan_label() {
  if (g_pub_chan == 1 && party_chat_state()) return L10(L"[Party]");
  if (g_pub_chan == 2)
    for (const auto& c : launcher::yglobby::dm_chats()) if (c.user == g_pub_chan_user) return L"[" + c.name + L"]";
  g_pub_chan = 0;
  return L"[All]";
}
void pub_chan_next() {
  std::vector<std::pair<int, std::string>> order{{0, {}}};
  if (party_chat_state()) order.push_back({1, {}});
  for (const auto& c : launcher::yglobby::dm_chats()) order.push_back({2, c.user});
  size_t at = 0;
  for (size_t i = 0; i < order.size(); ++i) if (order[i].first == g_pub_chan && (g_pub_chan != 2 || order[i].second == g_pub_chan_user)) at = i;
  const auto& next = order[(at + 1) % order.size()];
  g_pub_chan = next.first; g_pub_chan_user = next.second;
  if (g_window) InvalidateRect(g_window, nullptr, FALSE);
}
bool pub_chan_feed(HDC dc, double x, double top, double w, double bottom) {
  if (g_pub_chan == 1) {
    const auto room = party_chat_state();
    if (!room) { g_pub_chan = 0; return false; }
    const double left = x + 12, right = x + w - 12;
    const float px = (float)X(13);
    double b = bottom;
    if (room->chat.empty()) tx(dc, L"Say hi to your party.", left, b - 20, g_f12, P.dim, right - left);
    for (auto it = room->chat.rbegin(); it != room->chat.rend() && b > top + 10; ++it) {
      const auto time = pf13_chat_time(it->at_ms);
      const double stamp_w = time.empty() ? 0.0 : text_w(dc, g_f11, time) * 96.0 / dpi() + 5;
      const auto name = pf13_chat_name(it->name);
      const double name_w = std::min(104.0, text_w(dc, g_f13b, name) * 96.0 / dpi());
      const double body_x = left + stamp_w + name_w + 6;
      const auto laid = ctext::lay(it->body, px, (float)X(right - body_x));
      const double hline = std::max(19.0, laid.h * 96.0 / dpi());
      const double line = std::max(top, b - hline);
      const int saved = SaveDC(dc);
      IntersectClipRect(dc, X(left), X(line), X(right), X(b));
      if (!time.empty()) tx(dc, time, left, line + 1, g_f11, P.dim, stamp_w);
      tx(dc, name, left + stamp_w, line, g_f13b, kPf13PartyInk, name_w);
      ctext::draw_laid(dc, laid, (float)X(body_x), (float)X(line), px, P.text);
      if (saved) RestoreDC(dc, saved);
      b = line - 3;
    }
    return true;
  }
  if (g_pub_chan == 2) {
    for (const auto& c : launcher::yglobby::dm_chats())
      if (c.user == g_pub_chan_user) { dm_bubbles(dc, c, x, top, w, bottom); return true; }
    g_pub_chan = 0;
  }
  return false;
}
bool pub_chan_send(const std::wstring& text) {
  if (g_pub_chan == 2 && !g_pub_chan_user.empty()) { launcher::yglobby::dm_send(g_pub_chan_user, text); return true; }
  if (g_pub_chan == 1) {
    const auto room = party_chat_state();
    if (!room) { toast(L"Party chat isn't connected."); return true; }
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string body(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), body.data(), n, nullptr, nullptr);
    const bool sent = room->code.rfind("game:", 0) == 0 ? launcher::yglobby::game_party_send(room->code, body)
                                                        : launcher::room::chat_send(room->code, body);
    if (!sent) toast(L"Party message wasn't sent. Shorten it or wait a moment and try again.");
    return true;
  }
  return false;
}

void pf13_party_chat(HDC dc, const launcher::room::State& room, double x, double y, double w, double h) {
  const double top = y + 38, left = x + 12, right = x + w - 12, input_y = y + h - 38;
  const float px = (float)X(13);
  double bottom = input_y - 4;
  if (room.chat.empty()) tx(dc, L"Say hi to your party.", left, bottom - 20, g_f12, P.dim, right - left);
  for (auto it = room.chat.rbegin(); it != room.chat.rend() && bottom > top + 10; ++it) {
    const auto time = pf13_chat_time(it->at_ms);
    const double stamp_w = time.empty() ? 0.0 : text_w(dc, g_f11, time) * 96.0 / dpi() + 5;
    const auto name = pf13_chat_name(it->name);
    const double name_w = std::min(78.0, text_w(dc, g_f13b, name) * 96.0 / dpi());
    const double body_x = left + stamp_w + name_w + 6;
    const auto laid = ctext::lay(it->body, px, (float)X(right - body_x));
    const double hline = std::max(17.0, laid.h * 96.0 / dpi());
    // Always show the newest message, even if its tail needs clipping in this compact panel.
    const double line = std::max(top, bottom - hline);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, X(left), X(line), X(right), X(bottom));
    if (!time.empty()) tx(dc, time, left, line + 1, g_f11, P.dim, stamp_w);
    tx(dc, name, left + stamp_w, line, g_f13b, kPf13PartyInk, name_w);
    ctext::draw_laid(dc, laid, (float)X(body_x), (float)X(line), px, kPf13PartyText);
    if (saved) RestoreDC(dc, saved);
    bottom = line - 2;
  }
  const double ix = x + 10, iw = w - 20;
  box(dc, ix, input_y, iw, 28, 7, &kPf13PartyInput, &kPf13PartyEdge);
  const std::wstring prefix = L10(L"[Party]");
  tx(dc, prefix, ix + 9, input_y + 5, g_f13b, kPf13PartyInk);
  const double input_left = ix + 9 + text_w(dc, g_f13b, prefix) * 96.0 / dpi() + 6;
  if (g_dm_edit) {
    place_edit(g_dm_edit, RECT{X(input_left), X(input_y + 5), X(ix + iw - 8), X(input_y + 5) + X(17)});
    SendMessageW(g_dm_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Message your party...").c_str());
  }
}

const launcher::yglobby::Player* dm_player(const launcher::yglobby::Data& d, const std::string& user) {
  for (const auto& p : d.players) {
    std::string u; for (wchar_t ch : p.code) u += ch < 128 ? (char)ch : '?';
    if (_stricmp(u.c_str(), user.c_str()) == 0) return &p;
  }
  return nullptr;
}

// The x span the docked chat windows and tabs cover on the bottom edge (Facebook style), as beta_dms lays them out;
// false when there are none there (none open, or the rail's panel style).
bool beta_dm_span(double* left, double* right) {
  const auto chats = dock_order(launcher::yglobby::dm_chats());
  if (chats.empty() || launcher::yglobby::dm_style() != 0) return false;
  if (std::none_of(chats.begin(), chats.end(), [](const auto& c) { return c.expanded; })) return false;   // folded tabs sit above the bar
  double right_edge = kChatL - 10, l = right_edge;
  for (const auto& c : chats) {
    double w = c.expanded ? 300 : 220;
    if (!c.expanded && right_edge - w < 236) w = right_edge - 236;   // as beta_dms: a narrower tab
    if ((!c.expanded && w < 110) || right_edge - w < 236) break;
    l = right_edge - w; right_edge = l - 10;
  }
  if (l >= kChatL - 10) return false;
  *left = l; *right = kChatL - 10;
  return true;
}

void beta_dms(HDC dc, const launcher::yglobby::Data& d, int W, int H) {
  const bool docked = launcher::yglobby::dm_style() == 0;
  const auto party = docked ? std::nullopt : party_chat_state();
  const auto chats = docked ? dock_order(launcher::yglobby::dm_chats()) : launcher::yglobby::dm_chats();
  g_dm_users.clear();
  g_dm_join_codes.clear();
  bool edit_used = false;
  // 12-08: with no DM or party open the public box's emoji button opened a panel nothing drew: it is drawn here too.
  if (docked && chats.empty() && !party) { select_dm({}); if (g_dm_edit && IsWindowVisible(g_dm_edit)) ShowWindow(g_dm_edit, SW_HIDE); if (g_pick_pub) picker_panel(dc); return; }
  const bool rail_all = !docked && (g_dm_focus == kRailAll || (chats.empty() && !party));   // the rail's All tab
  if (!g_party_chat_scope.empty() && (!party || party->code != g_party_chat_scope)) {
    // Do not leave the caret in a different recipient's editor when a party disappears.
    if (GetFocus() == g_dm_edit) SetFocus(g_window);
    select_dm(g_dm_focus);
  }
  if (chats.empty() && party && g_dm_focus != kRailAll) select_party_chat(party->code);
  // The focused chat: the one asked for, else the newest open one.
  bool focus_ok = false;
  for (const auto& c : chats) if (c.user == g_dm_focus && (c.expanded || launcher::yglobby::dm_style() == 1)) focus_ok = true;
  if (!focus_ok && g_party_chat_scope.empty() && !rail_all) {
    std::string next;
    for (const auto& c : chats) if (c.expanded) next = c.user;
    if (next.empty() && !docked && !chats.empty()) next = chats.back().user;
    select_dm(next);
  }
  const double right = W * 96.0 / dpi(), bottom = H * 96.0 / dpi();
  if (docked) {
    // ---- Facebook style (owner 12-04): each open chat a window whose bottom lines up with the Chat panel's, opening
    // right next to it (to its left, the next ones further left); a folded chat is a tab on that same bottom line.
    // A window's header drags it anywhere on the page (kept while the launcher runs).
    const double win_w = 300, win_h = 340, tab_w = 220, tab_h = 30, gap = 10;
    const double base = bottom;   // owner 12-05 (4th time): open chats sit on the launcher's very bottom edge, as Messenger's
    double right_edge = kChatL - gap;
    for (size_t i = 0; i < chats.size(); ++i) {
      const auto& c = chats[i];
      double w = c.expanded ? win_w : tab_w;
      // owner 12-05: a folded chat never goes missing beside an open window: its tab narrows to the room left (110 at least)
      if (!c.expanded && right_edge - w < 236) w = right_edge - 236;
      if ((!c.expanded && w < 110) || right_edge - w < 236) break;   // never under the sidebar
      g_dm_users.push_back(c.user);
      const int idx = (int)g_dm_users.size() - 1;
      const auto* pl = dm_player(d, c.user);
      double x = right_edge - w;
      right_edge = x - gap;
      if (!c.expanded) {
        // owner 12-06: folded chats sit just above the status bar, never over it (it cut "YouGame RETR#.." and the box)
        const double ty = bottom - tab_h - (g_cb.status ? 48 : 0);
        const double tw = w, name_room = std::min(100.0, tw - 22 - ((!mute_chat && c.unread > 0) ? 54 : 32));
        box(dc, x, ty, tw, tab_h, 7, &kDmWin, &P.line_strong);
        dot(dc, x + 12, ty + 15, 7, pl ? kOk : P.dim);
        tx(dc, c.name, x + 22, ty + 7, g_f13b, RGB(255, 255, 255), name_room);
        if (!c.code.empty() && tw >= 200) tx(dc, c.code, x + 22 + std::min(100.0, text_w(dc, g_f13b, c.name) * 96.0 / dpi()) + 6, ty + 8, g_f12, P.dim, 60);
        if ((!mute_chat && c.unread > 0)) { dot(dc, x + tw - 40, ty + 15, 17, RGB(0xE5, 0x3E, 0x3E)); tx(dc, std::to_wstring(std::min(c.unread, 9)), x + tw - 49, ty + 7, g_f12, RGB(255, 255, 255), 18, DT_CENTER); }
        tx(dc, L"×", x + tw - 22, ty + 4, g_f15, P.dim);
        hit(R(x, ty, tw - 28, tab_h), A_DM_TAB, idx);
        hit(R(x + tw - 28, ty, 28, tab_h), A_DM_CLOSE, idx);
        continue;
      }
      double wy = base - win_h;
      if (auto off = g_dm_off.find(c.user); off != g_dm_off.end()) {   // dragged
        x = std::clamp(x + off->second.first, 236.0, right - 280 - win_w);
        wy = std::clamp(wy + off->second.second, 0.0, bottom - win_h);
      }
      box(dc, x + 2, wy + 3, win_w, win_h, 10, &P.shell, nullptr);   // shadow
      g_dm_rects.push_back(R(x, wy, win_w + 2, win_h + 3));
      box(dc, x, wy, win_w, win_h, 10, &kDmWin, &P.line_strong);
      hit(R(x, wy, win_w, win_h), A_DM_FOCUS, idx);
      hit(R(x, wy, win_w, 40), A_DM_DRAG, idx);   // the header drags (its buttons, hit later, win)
      avatar(dc, pl ? pl->main : c.main, x + 10, wy + 8, 24, pl ? pl->avatar : c.avatar, c.name);
      double hx = x + win_w - 30;
      // The name, then the code, only in the room left of the header's buttons (owner 12-08: the code ran under + Add).
      const double buttons_left = x + win_w - 30 - 26 - 26 - ((pl && pl->link == 0) ? 56 : 0) - 6;
      const double name_room = std::max(40.0, buttons_left - (x + 42));
      const double name_w = std::min(name_room, text_w(dc, g_f13b, c.name) * 96.0 / dpi());
      tx(dc, c.name, x + 42, wy + 11, g_f13b, RGB(255, 255, 255), name_room);
      if (!c.code.empty() && name_room - name_w - 6 >= 44)
        tx(dc, c.code, x + 42 + name_w + 6, wy + 12, g_f12, P.dim, std::min(80.0, name_room - name_w - 6));
      tx(dc, L"×", hx + 8, wy + 7, g_f15, P.dim); hit(R(hx, wy + 4, 26, 26), A_DM_CLOSE, idx);     // close
      hx -= 26;
      tx(dc, L"−", hx + 8, wy + 8, g_f15, P.dim); hit(R(hx, wy + 4, 26, 26), A_DM_TAB, idx);       // fold
      hx -= 26;
      tx(dc, L"⇥", hx + 6, wy + 9, g_f13, P.dim); hit(R(hx, wy + 4, 26, 26), A_DM_STYLE, 1);      // to the rail's tabs
      if (pl && pl->link == 0) {
        hx -= 56;
        fill_box(dc, hx, wy + 8, 52, 22, 11, P.raised); tx(dc, L"+ Add", hx + 9, wy + 11, g_f12, RGB(255, 255, 255));
        hit(R(hx, wy + 8, 52, 22), A_DM_ADD, idx);
      }
      hline(dc, x + 1, wy + 40, win_w - 2, P.line_strong);
      const bool focus = c.user == g_dm_focus;
      dm_bubbles(dc, c, x, wy + 44, win_w, wy + win_h - 46);
      dm_input(dc, x + 8, wy + win_h - 40, win_w - 16, focus);
      if (focus) edit_used = true;
    }
  } else {
    // PF13's compact rail panel: the private Party tab is only available to current launcher-room members.
    const double L0 = right - 272, px = L0 + 13, pw = 247, ph = kPf13ChatHeight, py = bottom - ph;
    pf13_panel(dc, px, py, pw, ph);
    hit(R(px, py, pw, ph), A_CHAT_RAIL_KEEP);
    double tx0 = px + 10;
    {   // owner 12-08: the lobby's public chat bottom right too, the first tab
      const std::wstring tab = L10(L"All");
      const double w = text_w(dc, g_f13b, tab) * 96.0 / dpi() + 18;
      if (rail_all) fill_box(dc, tx0, py + 7, w, 24, 12, P.accent);
      tx(dc, tab, tx0 + 9, py + 10, g_f13b, rail_all ? RGB(255, 255, 255) : P.dim, w - 16);
      hit(R(tx0, py + 5, w, 28), A_CHAT_PARTY, 1);
      tx0 += w + 4;
    }
    if (party) {
      const std::wstring tab = L10(L"Party");
      const double w = text_w(dc, g_f13b, tab) * 96.0 / dpi() + 18;
      const bool on = !rail_all && party->code == g_party_chat_scope;
      if (on) fill_box(dc, tx0, py + 7, w, 24, 12, kPf13PartyPill);
      tx(dc, tab, tx0 + 9, py + 10, g_f13b, on ? kPf13PartyInk : P.dim, w - 16);
      hit(R(tx0, py + 5, w, 28), A_CHAT_PARTY);
      tx0 += w + 4;
    }
    for (size_t i = 0; i < chats.size(); ++i) {
      const auto& c = chats[i];
      const double w = std::min((!mute_chat && c.unread > 0) ? 104.0 : 84.0, text_w(dc, g_f13, c.name) * 96.0 / dpi() + ((!mute_chat && c.unread > 0) ? 30 : 16));
      if (tx0 + w > px + pw - 30) break;
      g_dm_users.push_back(c.user);
      const int idx = (int)g_dm_users.size() - 1;
      const bool on = !rail_all && g_party_chat_scope.empty() && c.user == g_dm_focus;
      if (on) fill_box(dc, tx0, py + 7, w, 24, 12, P.accent);
      tx(dc, c.name, tx0 + 8, py + 10, g_f13, on ? RGB(255, 255, 255) : P.dim, w - ((!mute_chat && c.unread > 0) ? 24 : 12));
      if ((!mute_chat && c.unread > 0)) { dot(dc, tx0 + w - 11, py + 19, 15, RGB(0xE5, 0x3E, 0x3E)); tx(dc, std::to_wstring(std::min(c.unread, 9)), tx0 + w - 19, py + 12, g_f11, RGB(255, 255, 255), 16, DT_CENTER); }
      hit(R(tx0, py + 5, w, 28), A_DM_FOCUS, idx);
      tx0 += w + 4;
    }
    tx(dc, L"⇱", px + pw - 24, py + 10, g_f13, P.dim); hit(R(px + pw - 30, py + 4, 28, 28), A_DM_STYLE, 0);   // back to windows
    hline(dc, px + 1, py + 37, pw - 2, party ? kPf13PartyDivider : P.line_strong);
    if (rail_all) {   // the public lines, newest at the bottom, then a Message box that sends to everyone
      const auto pc = launcher::yglobby::public_chat();
      const double left = px + 12, rgt = px + pw - 12, top = py + 42;
      double b = py + ph - 46;
      if (pc.lines.empty()) tx(dc, L10(L"No messages yet. Say hi."), left, b - 20, g_f12, P.dim, rgt - left);
      for (auto it = pc.lines.rbegin(); it != pc.lines.rend() && b > top + 10; ++it) {
        const double name_w = std::min(78.0, text_w(dc, g_f13b, it->name) * 96.0 / dpi());
        bool inl = true;
        const double hl = public_body_height(it->body, left, left + name_w + 6, rgt, &inl);
        const double line = std::max(top, b - hl);
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, X(left), X(line), X(rgt), X(b));
        tx(dc, it->name, left, line, g_f13b, it->mine ? kOk : P.accent, name_w);
        public_body_draw(dc, it->body, left, left + name_w + 6, rgt, line, inl);
        if (saved) RestoreDC(dc, saved);
        b = line - 3;
      }
      dm_input(dc, px + 8, py + ph - 38, pw - 16, true);
      if (g_dm_edit) SendMessageW(g_dm_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Message everyone").c_str());
      edit_used = true;
    } else if (party && !g_party_chat_scope.empty()) {
      pf13_party_chat(dc, *party, px, py, pw, ph);
      edit_used = true;
      g_pick_open = false;
    } else for (const auto& c : chats) if (c.user == g_dm_focus) {
      dm_bubbles(dc, c, px, py + 40, pw, py + ph - 44);
      dm_input(dc, px + 8, py + ph - 38, pw - 16, true);
      edit_used = true;
    }
  }
  if (!edit_used && g_dm_edit && IsWindowVisible(g_dm_edit)) ShowWindow(g_dm_edit, SW_HIDE);
  if (!edit_used && !g_pick_pub) g_pick_open = false;
  { static bool once = false;   // test runs only: MELEE_LAUNCHER_TEST_DM_PICK=1 shows the picker open for a capture
    if (!once && edit_used && g_party_chat_scope.empty() && std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_DM_PICK")) { once = true; g_pick_open = true; } }
  { static bool typed = false;   // test runs only: MELEE_LAUNCHER_TEST_DM_TYPED=1 puts a line with emoji in the Message box
    if (!typed && edit_used && g_party_chat_scope.empty() && g_dm_edit && std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_DM_TYPED")) { typed = true; SetWindowTextW(g_dm_edit, L"gg 😂🔥 :fox:"); } }
  picker_panel(dc);
}

void beta_dm_action(int a, int arg) {
  const std::string user = arg >= 0 && arg < (int)g_dm_users.size() ? g_dm_users[arg] : std::string();
  if (a != A_DM_PICK && a != A_DM_PICK_ITEM && a != A_DM_PICK_KEEP) g_pick_open = false;   // a click elsewhere closes it
  switch (a) {
    case A_CHAT_RAIL_KEEP: return;
    case A_CHAT_PARTY:
      if (arg == 1) { select_dm(kRailAll); if (g_dm_edit && IsWindowVisible(g_dm_edit)) SetFocus(g_dm_edit); return; }   // the rail's All tab
      if (const auto room = party_chat_state()) {
        select_party_chat(room->code);
        if (g_dm_edit && IsWindowVisible(g_dm_edit)) SetFocus(g_dm_edit);
      }
      return;
    case A_DM_PICK: g_react_pick_reset(); g_pick_open = !(g_pick_open && g_pick_pub == (arg == 1)); g_pick_pub = arg == 1; return;
    case A_DM_PICK_KEEP: return;
    case A_DM_PICK_ITEM: picker_insert(arg); return;
    case A_SPLIT: g_split_drag = true; SetCapture(g_window); return;
    case A_CR_KEEP: return;
    case A_CR_STEP: if(arg==12){g_create.open=false;ShowWindow(g_cr_pass,SW_HIDE);PostMessageW(g_main,WM_APP+184,6,0);return;} beta_create_step(arg / 2, arg % 2 ? 1 : -1); return;
    case A_CR_CANCEL: g_create.open = false; return;
    case A_CR_GO: beta_create_go(); return;
    case A_DM_DRAG:
      if (!user.empty()) { g_dm_drag = user; GetCursorPos(&g_dm_drag_at); select_dm(user); SetCapture(g_window); }
      return;
    case A_DM_JOIN:
      if (arg >= 0 && arg < (int)g_dm_join_codes.size() && party_join(g_dm_join_codes[arg])) toast(L"Joining their party.");
      return;
    case A_DM_TAB: if (!user.empty()) {
      if (g_dm_focus == user) { launcher::yglobby::dm_toggle(user); select_dm({}); }
      else open_docked_dm(user);
    } break;
    case A_DM_FOCUS: if (!user.empty()) {
      if (launcher::yglobby::dm_style() == 1) focus_rail_dm(user); else select_dm(user);
      if (g_dm_edit) SetFocus(g_dm_edit);
    } break;
    case A_DM_CLOSE: if (!user.empty()) launcher::yglobby::dm_close(user); break;
    case A_DM_STYLE:
      launcher::yglobby::set_dm_style(arg);
      if (arg == 0) {
        select_dm(g_dm_focus);
        if (!g_dm_focus.empty()) open_docked_dm(g_dm_focus);
      }
      launcher::yglobby::settings_changed(); break;
    case A_DM_ADD:
      if (!user.empty())
        launcher::yglobby::friend_action(user, false, [](const std::wstring& say) { if (g_window) PostMessageW(g_window, WM_APP + 3, 0, (LPARAM)new std::wstring(say)); });
      break;
    case A_DM_SEND: {
      if (g_dm_edit && g_dm_focus == kRailAll && g_party_chat_scope.empty()) {   // the rail's All tab: public chat
        wchar_t b[512] = {}; GetWindowTextW(g_dm_edit, b, 511);
        if (b[0]) { launcher::yglobby::public_chat_send(launcher::emoji::with_codes(b)); SetWindowTextW(g_dm_edit, L""); }
        break;
      }
      if (!g_dm_edit || g_edit_scope.second.empty()) break;
      wchar_t b[2048] = {};
      GetWindowTextW(g_dm_edit, b, 2047);
      std::wstring t = launcher::emoji::with_codes(b);
      while (!t.empty() && iswspace(t.back())) t.pop_back();
      if (t.empty()) break;
      if (g_edit_scope.first) {
        const auto room = party_chat_state();
        if (!room || room->code != g_edit_scope.second) { toast(L"Party chat isn't connected."); return; }
        const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, t.data(), (int)t.size(), nullptr, 0, nullptr, nullptr);
        if (n <= 0) { toast(L"That party message couldn't be read."); return; }
        std::string body(n, '\0');
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, t.data(), (int)t.size(), body.data(), n, nullptr, nullptr);
        const bool sent = g_edit_scope.second.rfind("game:", 0) == 0
            ? launcher::yglobby::game_party_send(g_edit_scope.second, body)
            : launcher::room::chat_send(g_edit_scope.second, body);
        if (!sent) {
          toast(L"Party message wasn't sent. Shorten it or wait a moment and try again.");
          return;
        }
      } else launcher::yglobby::dm_send(g_edit_scope.second, t);
      SetWindowTextW(g_dm_edit, L"");
      break;
    }
  }
}
