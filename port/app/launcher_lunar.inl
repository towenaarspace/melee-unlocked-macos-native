// Lunar Melee (lunarmelee.com) uploads for the Windows launcher: the shared uploader (lunar_upload.h) on this
// game's replays. Auto-upload starts off (the player turns it on: launcher.ini lunarupload=1, g_lunar_upload); then
// each match finished from then on goes up after it ends. Earlier replays go up only when the player picks one. The Replays page has its
// tick box (ID_REPLAY_LUNAR), the right-click item and a mark on each card (launcher_replays.inl).
// Included by launcher.cpp after launcher_replays.inl, inside its anonymous namespace: lunar_upload_http.h is
// included at the top of launcher.cpp.
// SPDX-License-Identifier: GPL-2.0-or-later

std::unique_ptr<lunar::Uploader> g_lunar;
std::atomic<bool> g_lunar_changed{false};   // the worker changed something the page shows
std::string g_lunar_roots;                  // the folders last given to the uploader, joined
bool g_lunar_game = false;                  // the game was running at the last tick
std::string g_lunar_said;                   // the last line put on the Replays page's status
// The player's own upload key (made on their lunarmelee.com Account page, Uploads): its own file, never logged.
std::string lunar_key_path() { return g_dir + "\\User\\lunar-upload-key.txt"; }

std::vector<std::filesystem::path> lunar_roots() {
  // This game's replays only: the replay folder, and Replays beside the launcher when the folder was changed.
  // Never Documents\Slippi (the Slippi Launcher's) nor the unsaved-replays scratch folder.
  std::vector<std::filesystem::path> roots{std::filesystem::u8path(replay_folder())};
  if (!g_replay_folder.empty()) roots.push_back(std::filesystem::u8path(g_dir + "\\Replays"));
  return roots;
}
void lunar_init() {
  if (g_lunar) return;
  lunar::Uploader::Config c;
  c.ledger_path = g_dir + "\\User\\lunar-uploads.json";
  c.user_agent = std::string("MeleeUnlocked/") + MELEE_PORT_VERSION + " (+https://github.com/Hero88go/melee-unlocked)";
  // The launcher's own tests never send a replay anywhere: no answer, the queue waits.
  if (g_launcher_test) c.transport = [](const lunar::Request&) { return lunar::Reply{}; };
  else c.transport = lunar::http_send;
  c.reader = [](const std::string& path, std::vector<uint8_t>& slp) { return slpz::read_replay(path, slp); };
  c.wake = [] { g_lunar_changed = true; };
  c.backfill = false;   // earlier replays: only the ones the player picks
  g_lunar = std::make_unique<lunar::Uploader>(c);
  g_lunar->set_roots(lunar_roots());
  g_lunar->set_enabled(g_lunar_upload);
  g_lunar->set_key(lunar::load_key(lunar_key_path()));
  g_lunar->start();
}
// From the window's 500 ms timer.
void lunar_tick() {
  if (!g_lunar) return;
  std::string joined;
  const auto roots = lunar_roots();
  for (const auto& r : roots) joined += lunar::utf8(r) + '\n';
  if (joined != g_lunar_roots) { g_lunar_roots = joined; g_lunar->set_roots(roots); g_lunar->request_scan(); }
  // While the game runs, finished matches are looked for every few seconds; once more when it closes.
  if (g_playing != g_lunar_game) { g_lunar_game = g_playing; g_lunar->set_game_running(g_lunar_game); }
  if (g_lunar_changed.exchange(false) && g_replays[0]) InvalidateRect(g_replays[0], nullptr, FALSE);
  // The page's status line hears when Lunar is closed and when a run of uploads ends, not every step.
  const std::string say = lunar::bar_line(g_lunar->status(), [](const char* english) { return launcher::lang::tx(english); });
  if (!say.empty() && say != g_lunar_said) { g_lunar_said = say; log_line("lunar: %s", say.c_str()); replay_status(say); }
}
void lunar_shutdown() {
  // Not joined: an upload on its way would hold the closing window. The record is written whole, so a request cut
  // off by the exit is only sent again next time.
  if (g_lunar) { g_lunar->request_stop(); (void)g_lunar.release(); }
}
// The upload key box: what to do, the masked key, "Get a key" (opens the account page), Save and Cancel. True when a
// key was saved, or removed on purpose (Save with the box empty). The launcher's tests never show it.
INT_PTR CALLBACK lunar_key_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_INITDIALOG) {
    (void)lp;
    SendDlgItemMessageW(dlg, 101, EM_LIMITTEXT, 256, 0);
    RECT r{}, o{}; GetWindowRect(dlg, &r); GetWindowRect(GetParent(dlg) ? GetParent(dlg) : GetDesktopWindow(), &o);
    SetWindowPos(dlg, nullptr, (o.left + o.right - (r.right - r.left)) / 2, (o.top + o.bottom - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SetFocus(GetDlgItem(dlg, 101));
    return FALSE;
  }
  if (m == WM_COMMAND && LOWORD(wp) == 102) {
    ShellExecuteW(dlg, L"open", widen(lunar::kKeyPage).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return TRUE;
  }
  if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
    if (LOWORD(wp) == IDOK) {
      wchar_t text[300] = {};
      GetDlgItemTextW(dlg, 101, text, 299);
      std::string typed;
      for (const wchar_t* c = text; *c; ++c) if (*c >= 32 && *c < 127) typed += (char)*c;
      const std::string key = lunar::clean_key(typed);
      if (!key.empty() && !lunar::key_looks_right(key)) {
        MessageBeep(MB_ICONWARNING);
        SetDlgItemTextW(dlg, 100, launcher::lang::txw(L"That is not a Lunar Melee upload key: it starts with lunar_up_.").c_str());
        return TRUE;
      }
      lunar::save_key(lunar_key_path(), key);
      if (g_lunar) g_lunar->set_key(key);
      replay_status(launcher::lang::tx(key.empty() ? "The Lunar Melee upload key was removed." : "Lunar Melee upload key saved."));
      if (g_replays[0]) InvalidateRect(g_replays[0], nullptr, FALSE);
    }
    EndDialog(dlg, LOWORD(wp) == IDOK ? 1 : 0);
    return TRUE;
  }
  return FALSE;
}
bool lunar_ask_key() {
  if (g_launcher_test) return false;
  const std::wstring title = launcher::lang::txw(L"Lunar Melee upload key");
  const std::wstring help = launcher::lang::txw(L"Make an upload key on your Lunar Melee account page (Uploads), then paste it here. Uploaded replays include both players' names and codes. Leave it empty to remove it.");
  const std::wstring get = launcher::lang::txw(L"Get a key"), save = launcher::lang::txw(L"Save"), cancel = launcher::lang::txw(L"Cancel");
  // An in-memory dialog (dialog units), as the room password box.
  std::vector<WORD> t(4096, 0);
  WORD* p = t.data();
  auto align = [&] { while ((ULONG_PTR)p % 4) ++p; };
  auto str = [&](const wchar_t* s) { while (*s) *p++ = *s++; *p++ = 0; };
  DLGTEMPLATE* d = (DLGTEMPLATE*)p;
  d->style = DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU; d->cdit = 5; d->cx = 260; d->cy = 92;
  p = (WORD*)(d + 1);
  *p++ = 0; *p++ = 0; str(title.c_str());
  *p++ = 9; str(L"Segoe UI");
  auto item = [&](DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const wchar_t* text) {
    align();
    DLGITEMTEMPLATE* it = (DLGITEMTEMPLATE*)p;
    it->style = style | WS_CHILD | WS_VISIBLE; it->x = x; it->y = y; it->cx = cx; it->cy = cy; it->id = id;
    p = (WORD*)(it + 1);
    *p++ = 0xFFFF; *p++ = cls; str(text); *p++ = 0;
  };
  item(SS_LEFT, 8, 8, 244, 28, 100, 0x0082, help.c_str());
  item(ES_PASSWORD | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 42, 244, 13, 101, 0x0081, L"");
  item(BS_PUSHBUTTON | WS_TABSTOP, 8, 66, 70, 16, 102, 0x0080, get.c_str());
  item(BS_DEFPUSHBUTTON | WS_TABSTOP, 146, 66, 50, 16, IDOK, 0x0080, save.c_str());
  item(BS_PUSHBUTTON | WS_TABSTOP, 202, 66, 50, 16, IDCANCEL, 0x0080, cancel.c_str());
  return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), d, g_main, lunar_key_proc, 0) == 1;
}
bool lunar_has_key() { return g_lunar && g_lunar->has_key(); }
void lunar_toggle() {
  g_lunar_upload = !g_lunar_upload;
  if (g_lunar) g_lunar->set_enabled(g_lunar_upload);
  if (g_replays[17]) InvalidateRect(g_replays[17], nullptr, FALSE);
  if (g_replays[0]) InvalidateRect(g_replays[0], nullptr, FALSE);
  replay_status(launcher::lang::tx(g_lunar_upload ? "Replays upload to Lunar Melee after each match from now on. They include both players' names and codes."
                                                 : "Auto-upload to Lunar Melee is off. Right-click a replay to upload it."));
  save_ini();
  // Turned on without a key: ask for it now (Cancel keeps it on; the page says a key is needed).
  if (g_lunar_upload && !lunar_has_key()) lunar_ask_key();
}
lunar::State lunar_state(const std::filesystem::path& file) {
  return g_lunar ? g_lunar->state(lunar::utf8(file)) : lunar::State::None;
}
void lunar_upload_one(const std::filesystem::path& file) {
  if (!g_lunar) return;
  if (!lunar_has_key() && !lunar_ask_key()) return;
  replay_status(g_lunar->upload_now(lunar::utf8(file))
                    ? launcher::lang::fill(launcher::lang::tx("Uploading to Lunar Melee: {file}"),
                                           launcher::lang::Args{{"file", lunar::utf8(file.filename())}})
                    : launcher::lang::tx("That replay is already in Lunar Melee or waiting to upload."));
  if (g_replays[0]) InvalidateRect(g_replays[0], nullptr, FALSE);
}
// The right-click menu's Lunar item: 0 "Upload to Lunar Melee", 1 in Lunar already (greyed), 2 waiting or uploading
// (greyed; a waiting one while Lunar paused the uploads is 0), -1 none (auto-upload sends it). `refused` gets Lunar's reason when it turned this replay down.
int lunar_menu_state(const std::filesystem::path& file, std::wstring* refused) {
  const lunar::State s = lunar_state(file);
  if (s == lunar::State::Rejected && g_lunar) *refused = widen(g_lunar->reason(lunar::utf8(file)));
  if (s == lunar::State::Sent || s == lunar::State::InLunar) return 1;
  // Lunar paused the uploads (403, 404, ...): a waiting replay can be sent by hand, which asks Lunar again now.
  if (s == lunar::State::Queued && g_lunar && g_lunar->status().paused) return 0;
  if (s == lunar::State::Queued || s == lunar::State::Uploading) return 2;
  if (!g_lunar_upload || s == lunar::State::Rejected || s == lunar::State::Failed) return 0;
  return -1;
}
// The card's mark, right of the file name: text and colour, or an empty text for none.
std::wstring lunar_mark(const std::filesystem::path& file, COLORREF* color) {
  switch (lunar_state(file)) {
    case lunar::State::Queued: *color = C_DIM; return launcher::lang::txw(L"Lunar: waiting");
    case lunar::State::Uploading: *color = C_ACC_HI; return L"\x2191 " + launcher::lang::txw(L"Lunar");
    case lunar::State::Sent:
    case lunar::State::InLunar: *color = RGB(0x5A, 0xC8, 0x8A); return L"\x2713 " + launcher::lang::txw(L"Lunar");
    case lunar::State::Rejected: *color = RGB(0xD9, 0x4A, 0x4A); return L"\x2717 " + launcher::lang::txw(L"Lunar");
    default: return {};
  }
}
