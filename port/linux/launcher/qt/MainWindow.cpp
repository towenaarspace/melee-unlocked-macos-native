// SPDX-License-Identifier: GPL-2.0-or-later
#include "MainWindow.h"
#include "SwiftChat.h"
#include "ChatWindows.h"
#include "ColorWheel.h"
#include "EggOverlay.h"
#include "PadInput.h"
#include "Dialogs.h"
#include "MeleeText.h"
#include "SkinCanvas.h"
#include "Theme.h"
#include "launcher_beta.h"
#include "launcher_core.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "pages/GamePage.h"
#include "pages/ReplaysPage.h"
#include "pages/ModsPage.h"
#include "pages/LeaderboardPage.h"

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QMenu>
#include <QFile>
#include <QMessageBox>
#include <QImageReader>
#include <QFileDialog>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QCoreApplication>
#ifdef __APPLE__
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QShortcut>
#include <QVBoxLayout>
#endif
#include <unistd.h>

using theme::L10;
using theme::L10a;

namespace {
#ifdef __APPLE__
bool ready_to_play(QWidget* parent) {
  if (core::game::playing()) return false;
  std::string why;
  if (!core::settings::verify_iso(core::settings::iso(), &why)) dialogs::browse(parent);
  return core::settings::verify_iso(core::settings::iso(), &why);
}

void mac_settings(QWidget* parent, SkinCanvas* canvas) {
  if (!swift_chat::available()) { core::game::open_settings(); return; }
  const auto color = core::look::skin_color();
  QDialog dialog(parent);
  dialog.setWindowTitle(L10(QStringLiteral("Settings")));
  auto* stack = new QVBoxLayout(&dialog);
  auto* pane = swift_chat::settings(&dialog);
  pane->setMinimumSize(720, 562);
  stack->addWidget(pane);
  auto* close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  QObject::connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  stack->addWidget(close);
  dialog.resize(860, 660);
  dialog.exec();
  if (core::look::skin_color() != color) {
    theme::set_skin_color(QRgb(core::look::skin_color()));
    theme::apply_app_style();
    canvas->restyle();
    for (QWidget* widget : parent->findChildren<QWidget*>()) widget->update();
  }
}
#endif
constexpr int kTickBusyMs = 100;   // game running, scan, download, live watch (00-architecture.md rule 3)
constexpr int kTickIdleMs = 500;

// A launcher page beside the compact sidebar, until its phase ports it: its title, as Windows draws page titles.
class PlaceholderPage : public QWidget {
 public:
  explicit PlaceholderPage(QString title) : title_(std::move(title)) { setAccessibleName(title_); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    melee_text::draw(p, title_, 28, 24.1, 46, Qt::white, 0, 12);
    theme::tx(p, L10(QStringLiteral("This page is coming to the Linux launcher in a later update.")), 30, 90,
              theme::font(theme::Face::F13), theme::pal().dim);
  }
 private:
  QString title_;
};
// A page in a scroll area that lets the frame's page background show through, so a small window still works.
QWidget* scrolled(QWidget* page) {
  auto* area = new QScrollArea;
  area->setFrameShape(QFrame::NoFrame);
  area->setWidgetResizable(true);
  area->setWidget(page);
  area->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"));
  area->viewport()->setAutoFillBackground(false);
  page->setAutoFillBackground(false);
  return area;
}
}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle(L10(QStringLiteral("Melee Unlocked Launcher")));
  setMinimumSize(720, 420);
  setAcceptDrops(true);
  const auto size = core::look::skin_size();
  resize(size.w, size.h);
  theme::set_skin_color(QRgb(core::look::skin_color()));
  theme::apply_app_style();

  canvas_ = new SkinCanvas(this);
  chats_ = new ChatWindows(canvas_);
  canvas_->set_on_chat([](const QString& text) { core::yglobby::public_chat_send(text.toStdString()); });
  swift_chat::on_toast([this](const std::string& text) { toast(QString::fromStdString(text)); });
  game_ = new pages::GamePage;
  // Tests only (MELEE_LAUNCHER_TEST=1 and MELEE_LAUNCHER_TEST_PLAY=1): Play is pressed once; a dialog it opens is named on
  // stderr and closed, then the launcher quits (Play with no disc chosen must open the disc picker).
  if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_PLAY")) {
    QTimer::singleShot(2500, this, [this] {
      for (int k = 1; k <= 4; ++k)   // each dialog open in turn (a first run's What's new may be first), named and closed
        QTimer::singleShot(1200 * k, this, [k] {
          QWidget* m = QApplication::activeModalWidget();
          std::fprintf(stderr, "launcher test: after Play (%d), %s\n", k, m ? ("a dialog: " + m->windowTitle().toStdString()).c_str() : "no dialog");
          if (m) m->close();
        });
      std::fprintf(stderr, "launcher test: Play pressed, disc %s\n", core::settings::iso().empty() ? "not chosen" : "chosen");
      page_act(pages::G_PLAY, 0);
      std::fprintf(stderr, "launcher test: status \"%s\"\n", core::status::text().c_str());
      QTimer::singleShot(6000, qApp, &QApplication::quit);
    });
  }
  build_ = new pages::BuildPage;
  game_->set_on_act([this](int a, int arg) { page_act(a, arg); });
  build_->set_on_act([this](int a, int arg) { page_act(a, arg); });
  canvas_->pages()->addWidget(scrolled(game_));
  replays_ = new pages::ReplaysPage;
  canvas_->pages()->addWidget(replays_);
  mods_ = new pages::ModsPage;
  canvas_->pages()->addWidget(mods_);
  canvas_->pages()->addWidget(scrolled(build_));
  leaderboard_ = new pages::LeaderboardPage;
  canvas_->pages()->addWidget(scrolled(leaderboard_));   // nav 6, the sidebar's Leaderboard
  canvas_->set_on_act([this](int a, int arg) { act(a, arg); });
  setCentralWidget(canvas_);
#ifdef __APPLE__
  auto* preferences = new QShortcut(QKeySequence(QKeySequence::Preferences), this);
  connect(preferences, &QShortcut::activated, this, [this] { act(skin::A_TOOL, 0); });
#endif

  // Core polling plus wake-up (00-architecture.md rule 3). The wake callback runs on a worker thread: it only
  // queues a call onto this window's thread, and does nothing once the window is gone.
  timer_ = new QTimer(this);
  connect(timer_, &QTimer::timeout, this, &MainWindow::tick);
  timer_->start(kTickIdleMs);
  QPointer<MainWindow> self(this);
  core::set_wake([self] {
    if (self) QMetaObject::invokeMethod(self.data(), [self] { if (self) self->wake(); }, Qt::QueuedConnection);
  });
  // Room passwords (1.0.72): a join or a party's Join card asks here before the game starts.
  core::yglobby::set_password_prompt([self](std::string* out) { return self && dialogs::room_password(self.data(), out); });
  // The easter egg, and the controller (its hand above the faces; its buttons also type the code).
  egg_ = new EggOverlay(this);
  pad_ = new PadInput(this);
  pad_->set_on_buttons([egg = egg_](uint16_t b) { egg->feed_pad(b); });
  refresh_state(true);
}

MainWindow::~MainWindow() { core::set_wake(nullptr); core::yglobby::set_password_prompt(nullptr); }

void MainWindow::closeEvent(QCloseEvent* e) {
  core::look::set_skin_size(width(), height());   // skinsize=, as Windows remembers it
  QMainWindow::closeEvent(e);
}

void MainWindow::refresh_state(bool status) {
  skin::State s = canvas_->state();
  s.beta_switch = launcher::beta::kShips;
  s.beta = core::settings::options().lobby_beta;
  s.sb_downloads = core::settings::options().sb_downloads;
  s.busy = core::game::playing();
  const auto yg = core::yougame::state();
  s.me.signed_in = yg.signed_in;
  s.me.busy = yg.busy;
  s.me.name = QString::fromStdString(yg.name);
  s.me.code = QString::fromStdString(yg.code);
  s.me.message = QString::fromStdString(yg.message);
  // The lobby: polled while its pages are on screen (the worker asks YouGame only then, as on Windows).
  const bool view = (s.nav == 0 || s.nav == 1 || s.nav == 6) && isVisible() && !isMinimized();   // 6: the ladder
  if (view != lobby_view_) { lobby_view_ = view; core::yglobby::set_view(view); }
  s.lobby = core::yglobby::current();
#ifdef __APPLE__
  if (s.nav == 1) canvas_->filter_matches(s.lobby);
#endif
  s.elo = core::yglobby::elo();
  if (s.beta) {
    s.party = core::yglobby::party();
    s.chat = core::yglobby::public_chat();
    if (std::getenv("MELEE_LAUNCHER_TEST") && std::getenv("MELEE_LAUNCHER_TEST_PUBLIC_CHAT") && s.chat.lines.empty()) {
      // test runs only: a chat long enough to scroll, with emoji, :walter: and fighter codes (Windows' PUBLIC_TIMES)
      s.chat.loaded = s.chat.signed_in = true;
      for (int i = 0; i < 30; ++i)
        s.chat.lines.push_back({std::to_string(i), i % 2 ? "Kirbo" : "Sandy",
                                i % 3 == 0 ? "gg :fox: vs :falco: was close \xF0\x9F\x94\xA5 :walter:"
                                           : "line " + std::to_string(i) + " of a long chat that wraps onto a second row of text here",
                                "", 0, false, i % 2 ? 4 : 15});
    }
    // The Mac app: the SwiftUI chat (SwiftChat.h); the chats as tabs in the rail (dmstyle=1, Windows' Look menu "Chat
    // tabs in the rail") or as windows docked along the bottom (the default).
    s.chat_embedded = swift_chat::available();
    const bool rail_tabs = swift_chat::available() && core::settings::ini_value("dmstyle") == "1";
    s.rail_chat_h = rail_tabs ? 260 : 0;
    const double f = std::min({1.0, canvas_->width() / 1264.0, canvas_->height() / 560.0});
    chats_->update(core::yglobby::dm_chats(), int(canvas_->page_right_px()), canvas_->height() - int(50 * f), s.nav <= 1 && !rail_tabs);
    swift_chat::refresh();
  } else {
    chats_->update({}, 0, 0, false);   // the first lobby has no chat windows
#ifdef __APPLE__
    swift_chat::refresh();   // Settings stays current if play starts or ends.
#endif
  }
  if (const std::string said = core::yglobby::take_feedback(); !said.empty()) toast(QString::fromStdString(said));
  s.toast = QDateTime::currentMSecsSinceEpoch() < toast_until_ ? toast_ : QString();
  if (status) {   // the parts that read files: every few ticks
    const auto slippi = core::slippi::account();
    s.status.slippi_ok = slippi.ok;
    s.status.slippi = slippi.ok ? QString::fromStdString(slippi.code.empty() ? slippi.name : slippi.code) : L10(QStringLiteral("Sign in"));
    s.status.yougame_ok = yg.signed_in;
    s.status.yougame = yg.signed_in ? QString::fromStdString(yg.code.empty() ? yg.name : yg.code) : L10(QStringLiteral("Connect"));
    {   // "Mods (2) active: Akaneia, 20XX TE" -> the names
      const QString summary = QString::fromStdString(core::mods::summary());
      const int colon = summary.indexOf(QLatin1Char(':'));
      s.status.mods_on = summary != L10(QStringLiteral("Mods: none active"));
      s.status.mods = s.status.mods_on && colon >= 0 ? summary.mid(colon + 1).trimmed() : QStringLiteral("none");
    }
    s.status.version = QString::fromStdString(core::updates::current_version());
    const std::string latest = core::updates::latest_version();
    const auto row = core::updates::row();
    // Only when the updater found a newer release: "1.0.89.2" (a Mac revision) is not newer than itself just
    // because it differs from the game's "1.0.89".
    s.status.update = !latest.empty() && core::updates::available() ? L10a(QStringLiteral("Update to %1")).arg(QString::fromStdString(latest))
                      : !row.button.empty() ? QString::fromStdString(row.button) : L10(QStringLiteral("Check for updates"));
    for (const auto& l : core::lang::languages())
      if (l.code == core::lang::current()) s.status.language = QString::fromStdString(l.native);
    s.status.extension = core::settings::options().yg_extension;
  }
  canvas_->set_state(s);
  if (s.nav == 6) leaderboard_->set_data(s.lobby);
  if (status) refresh_pages();
}

void MainWindow::refresh_pages() {
  pages::GameState g;
  g.iso = QString::fromStdString(core::settings::iso());
  g.game_missing = !QFileInfo::exists(QString::fromStdString(core::game::game_exe()));
  const auto c = core::game::choices();
  g.vanilla = c.vanilla;
  g.own_code = c.vanilla_own_code;
  // The version row: "Version X. <updater>" | "What's new", with "Playing <v> (older copy). " in front.
  const auto row = core::updates::row();
  QString words = QString::fromStdString(row.text);
  while (words.endsWith(QLatin1Char('.')) || words.endsWith(QLatin1Char(' '))) words.chop(1);
  const QString older = QString::fromStdString(core::versions::active_label());
  if (!older.isEmpty()) words = L10a(QStringLiteral("Playing %1 (older copy). ")).arg(older) + words;
  g.version_words = words;
  g.version_link = words.contains(L10(QStringLiteral("Checking for updates"))) ? QString() : L10(QStringLiteral("What's new"));
  g.version_dot = row.tone == core::Tone::Warn ? QColor(0xE5, 0xA8, 0x4A) : row.tone == core::Tone::Bad ? QColor(0xE0, 0x6B, 0x5B)
                  : row.tone == core::Tone::Ok ? QColor(0x5A, 0xC8, 0x8A) : theme::pal().dim;
  g.update_label = QString::fromStdString(row.button);
  g.update_enabled = row.button_enabled;
#ifdef __APPLE__
  g.update_enabled = g.update_enabled && !core::game::playing();
  g.auto_update = core::versions::auto_update();
#endif
  const auto slippi = core::slippi::account();
  g.slippi_ok = slippi.ok;
  g.slippi_line = QString::fromStdString(slippi.message);
  const auto yg = core::yougame::state();
  g.yg_coming_soon = yg.coming_soon;
  g.yg_signed_in = yg.signed_in;
  g.yg_busy = yg.busy;
  g.yg_name = QString::fromStdString(yg.name);
  g.yg_code = QString::fromStdString(yg.code);
  g.extension = core::settings::options().yg_extension;
  g.mods = QString::fromStdString(core::mods::summary());
  g.playing = core::game::playing();
  // The line under the buttons: a version install, a disc unpacking, YouGame's sign-in, else the launcher's status.
  if (core::versions::installing()) g.status = QString::fromStdString(core::versions::message());
  else if (core::mods::unpacking()) g.status = L10a(QStringLiteral("Unpacking the disc image... %1%")).arg(core::mods::unpack_percent());
  else if (yg.busy && !yg.message.empty()) g.status = QString::fromStdString(yg.message);
  else g.status = QString::fromStdString(core::status::text());
  g.beta_switch = launcher::beta::kShips;
  g.beta = core::settings::options().lobby_beta;
  game_->set_state(g);
  build_->set_state(g);
}

void MainWindow::page_act(int a, int arg) {
  switch (a) {
    case pages::G_BROWSE: dialogs::browse(this); break;
    case pages::G_SEGMENT:
    case pages::G_OWN_CODE: {
      auto c = core::game::choices();
      if (a == pages::G_SEGMENT) c.vanilla = arg == 1;
      else c.vanilla_own_code = !c.vanilla_own_code;
      core::game::set_choices(c);
      break;
    }
    case pages::G_PLAY:
#ifdef __APPLE__
      if (!ready_to_play(this)) break;
#else
      // Play with no disc chosen yet opens the disc picker (12-14: a new player pressed Play 7 times and only the
      // status line said "Choose your Melee NTSC 1.02 disc image first.").
      if (core::settings::iso().empty()) { dialogs::browse(this); if (core::settings::iso().empty()) break; }
#endif
      core::game::play();
      if (core::game::playing()) showMinimized();   // as Windows does; the window comes back when the game ends
      break;
    case pages::G_WHATS_NEW: dialogs::whats_new(this); break;
    case pages::G_UPDATE: core::updates::press(); break;
#ifdef __APPLE__
    case pages::G_AUTO_UPDATE: core::versions::set_auto_update(!core::versions::auto_update()); break;
#endif
    case pages::G_GET_SLIPPI: QDesktopServices::openUrl(QUrl(QStringLiteral("https://slippi.gg/downloads"))); break;
    case pages::G_YG_CONNECT: dialogs::yougame_connect(this); break;
    case pages::G_YG_OPEN: QDesktopServices::openUrl(QUrl(QString::fromStdString(core::yougame::game_page()))); break;
    case pages::G_EXTENSION: {
      auto o = core::settings::options();
      o.yg_extension = !o.yg_extension;
      core::settings::set_options(o);
      break;
    }
    case pages::G_MODS_FOLDER: {
      const QString mods = QString::fromStdString(core::settings::dir()) + QStringLiteral("/Mods");
      QDir().mkpath(mods);
      QDesktopServices::openUrl(QUrl::fromLocalFile(mods));
      break;
    }
    case pages::G_CHOOSE_VERSION: dialogs::choose_version_menu(this); break;
    case pages::G_SEND_LOGS: dialogs::send_logs(this); break;
    case pages::G_BETA: act(skin::A_BETA, 0); return;
  }
  refresh_state(true);
}

void MainWindow::act(int a, int arg) {
  skin::State s = canvas_->state();
  switch (a) {
    case skin::A_NAV:
      s.nav = arg;
      canvas_->set_state(s);
      if (arg == 3) replays_->shown();
      if (arg == 4) mods_->shown();
      break;
    case skin::A_BETA: {   // a changed lobby_beta restarts the launcher (core asks; tick() quits)
      auto o = core::settings::options();
      o.lobby_beta = !o.lobby_beta;
      core::settings::set_options(o);
      break;
    }
    case skin::A_SB_DOWNLOADS: {   // Stage Builder: saved at once; the game reads it when it starts
      auto o = core::settings::options();
      o.sb_downloads = !o.sb_downloads;
      core::settings::set_options(o);
      toast(core::game::playing() ? L10(QStringLiteral("Opponent stages: applies from the next game start."))
            : o.sb_downloads ? L10(QStringLiteral("Opponent stages on: Direct opponents can send you their custom stages."))
                             : L10(QStringLiteral("Opponent stages off: custom stages are not downloaded.")));
      break;
    }
    case skin::A_ME:
      QDesktopServices::openUrl(QUrl(QString::fromStdString(core::yougame::game_page())));
      break;
    case skin::A_MY_MAIN: dialogs::pick_mains(this); break;
    case skin::A_SIGN_IN:
      core::yougame::connect_code();
      break;
    case skin::A_TOOL:
#ifdef __APPLE__
      if (arg == 0) mac_settings(this, canvas_);
#else
      if (arg == 0) core::game::open_settings();
#endif
      else if (arg == 2) dialogs::send_logs(this);
      else if (arg == 3) QDesktopServices::openUrl(QUrl(QStringLiteral("https://discord.gg/nw9h5uj4K9")));
      else if (arg == 1) look_menu();
      else if (arg == skin::kToolLeaderboard) { act(skin::A_NAV, 6); return; }
      else if (arg == skin::kToolFriends) {   // the rail's Friends list, on the Play page
        s.nav = 0;
        s.rail_tab = 1;
        canvas_->set_state(s);
      }
      break;
    case skin::A_STATUS:
      // Windows' status_click.
      if (arg == 5) { language_menu(); return; }
      if (arg == 0) { if (dialogs::slippi_menu(this)) { act(skin::A_NAV, 2); return; } }
      else if (arg == 1) { if (core::yougame::state().signed_in) dialogs::yougame_menu(this); else core::yougame::connect_code(); }
      else if (arg == 2) { act(skin::A_NAV, 4); return; }
      else if (arg == 3) dialogs::choose_version_menu(this);
      else if (arg == 4) core::updates::press();
      else if (arg == 6) {
        auto o = core::settings::options();
        o.yg_extension = !o.yg_extension;
        core::settings::set_options(o);
      }
      break;
    case skin::A_RAIL_TAB:
      s.rail_tab = arg;
      canvas_->set_state(s);
      break;
    case skin::A_PLAY_OFFLINE:
#ifdef __APPLE__
      if (!ready_to_play(this)) break;
#else
      // Play with no disc chosen yet opens the disc picker (12-14: a new player pressed Play 7 times and only the
      // status line said "Choose your Melee NTSC 1.02 disc image first.").
      if (core::settings::iso().empty()) { dialogs::browse(this); if (core::settings::iso().empty()) break; }
#endif
      core::game::play();
      break;
    case skin::A_QUEUE:
      core::yglobby::play(arg);
      if (!core::game::playing()) break;
      toast(L10(QStringLiteral("Starting the game...")));
      break;
    case skin::A_CREATE:
#ifdef __APPLE__
      dialogs::create_room(this);
#else
      if (s.beta) dialogs::create_room(this);   // the Beta: the room's settings first
      else core::yglobby::create_room(true);
#endif
      break;
    case skin::A_PARTY_INVITE: party_invite_menu(); break;
    case skin::A_LEAVE_ROOM: core::yglobby::party_leave(); break;
    case skin::A_PARTY_START: core::yglobby::party_start(); break;
    case skin::A_JOIN_CODE: {
      const QString code = canvas_->take_code();
      if (!code.isEmpty()) core::yglobby::join_text(code.toStdString());
      break;
    }
    case skin::A_ROOM:
#ifdef __APPLE__
      if (arg >= 0 && arg < int(s.lobby.rooms.size())) core::yglobby::join_room(s.lobby.rooms[size_t(arg)]);
#else
      if (arg >= 0 && arg < int(s.lobby.rooms.size())) core::yglobby::join_text(s.lobby.rooms[size_t(arg)].code);
#endif
      break;
    case skin::A_WATCH_LIVE:
      if (arg >= 0 && arg < int(s.lobby.live.size())) toast(QString::fromStdString(core::yglobby::watch(s.lobby.live[size_t(arg)].code)));
      break;
    case skin::A_WATCH_PLAYER:
      if (arg >= 0 && arg < int(s.lobby.players.size())) toast(QString::fromStdString(core::yglobby::watch(s.lobby.players[size_t(arg)].watch_room)));
      break;
    case skin::A_ELO: core::yglobby::set_elo(!core::yglobby::elo()); break;
    case skin::A_PLAYER: player_menu(arg); break;
    case skin::A_ADD_TYPED:
      if (!s.search.isEmpty()) core::yglobby::friend_action(s.search.toStdString(), false);
      break;
    case skin::A_RAIL_ART: rail_picture_menu(); break;
    default:
      break;
  }
  refresh_state(true);
}

namespace {
QString dropped_file(const QMimeData* m) {
  if (!m || !m->hasUrls() || m->urls().size() != 1 || !m->urls()[0].isLocalFile()) return {};
  const QString f = m->urls()[0].toLocalFile();
  for (const char* ext : {".iso", ".gcm", ".rvz", ".wia", ".zip", ".7z", ".xdelta", ".gci"})
    if (f.endsWith(QLatin1String(ext), Qt::CaseInsensitive)) return f;
  return {};
}
// A mod download or save (Windows mod_manager::is_mod_file): it goes to the Mods page, never to the game disc.
bool mod_file(const QString& f) {
  for (const char* ext : {".zip", ".7z", ".xdelta", ".gci"})
    if (f.endsWith(QLatin1String(ext), Qt::CaseInsensitive)) return true;
  return false;
}
}  // namespace
void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
  if (!dropped_file(e->mimeData()).isEmpty()) e->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent* e) {
  const QString f = dropped_file(e->mimeData());
  if (f.isEmpty()) return;
  e->acceptProposedAction();
  // On the Mods page every file is a mod (a disc there is a modded disc); elsewhere only mod downloads are.
  if (mod_file(f) || canvas_->state().nav == 4) {
    core::mods::install_file(f.toStdString());
    if (canvas_->state().nav != 4) act(skin::A_NAV, 4);
  } else {
    dialogs::use_disc(this, f);
  }
  refresh_state(true);
}

void MainWindow::tick() {
  if (core::tick().game_ended) {
    // The game closed: bring the launcher back.
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
  }
  if (core::exit_requested()) {   // the updater handed over to update.sh, or the beta switch changed
    QApplication::quit();
    return;
  }
  if (core::settings::take_iso_changed()) melee_text::refresh();   // a new disc: Melee's art from it
  refresh_state(++ticks_ % 4 == 0);
  if (canvas_->state().nav == 3) replays_->refresh();
  if (canvas_->state().nav == 4 && ticks_ % 2 == 0) mods_->refresh();
  dialogs::prompts(this);
  const int interval = core::busy() ? kTickBusyMs : kTickIdleMs;
  if (timer_->interval() != interval) timer_->setInterval(interval);
}

void MainWindow::wake() { tick(); }

void MainWindow::toast(const QString& text) {
  toast_ = text;
  toast_until_ = QDateTime::currentMSecsSinceEpoch() + 4000;
  QTimer::singleShot(4100, this, [this] { refresh_state(false); });
}

// A player in the rail (launcher_skin_beta.inl pmenu_items): message, watch, profile, friend request.
void MainWindow::player_menu(int index) {
  const auto d = canvas_->state().lobby;
  if (index < 0 || index >= int(d.players.size()) || d.players[size_t(index)].you) return;
  const auto pl = d.players[size_t(index)];
  QMenu menu(this);
  const bool beta = canvas_->state().beta;
  QAction* invite = beta ? menu.addAction(L10(QStringLiteral("Invite to party"))) : nullptr;
  QAction* message = menu.addAction(L10(QStringLiteral("Message")));
  message->setEnabled(!pl.code.empty());
  QAction* join = nullptr;
  if (beta) {
    join = menu.addAction(pl.party.empty() ? L10(QStringLiteral("Join their party (not in one)")) : L10(QStringLiteral("Join their party")));
    join->setEnabled(!pl.party.empty());
  }
  QAction* watch = !pl.watch_room.empty() ? menu.addAction(L10(QStringLiteral("Watch match"))) : nullptr;
  QAction* challenge = beta ? nullptr : menu.addAction(L10(QStringLiteral("Challenge")));
  QAction* profile = menu.addAction(L10(QStringLiteral("View profile")));
  profile->setEnabled(!pl.code.empty());
  QAction* add = nullptr;
  if (pl.link == 3) add = menu.addAction(L10(QStringLiteral("Accept friend request")));
  else if (pl.link == 0 && !pl.friend_) { add = menu.addAction(L10(QStringLiteral("Add friend"))); add->setEnabled(!pl.code.empty()); }
  else if (pl.link == 2) menu.addAction(L10(QStringLiteral("Friend request sent")))->setEnabled(false);
  QAction* picked = menu.exec(QCursor::pos());
  if (!picked) return;
  if (picked == invite) core::yglobby::party_invite(pl);
  else if (picked == join) core::yglobby::party_join(pl);
  else if (picked == message) { core::yglobby::dm_open(pl); swift_chat::open_channel(pl.code); }
  else if (picked == watch) toast(QString::fromStdString(core::yglobby::watch(pl.watch_room)));
  else if (picked == challenge) core::yglobby::challenge(pl.code);
  else if (picked == profile) QDesktopServices::openUrl(QUrl(QStringLiteral("https://yougame.co/u/") + QString::fromStdString(pl.code)));
  else if (picked == add) core::yglobby::friend_action(pl.code, pl.link == 3);
  refresh_state(false);
}

// The party card's Invite (launcher_skin_beta.inl party_invite_menu): your friends, online first; the one picked gets
// the party invite with a Join button.
void MainWindow::party_invite_menu() {
  const auto d = canvas_->state().lobby;
  std::vector<core::yglobby::Player> friends;
  for (const auto& p : d.players) if (!p.you && (p.friend_ || p.link == 1) && !p.code.empty()) friends.push_back(p);
  QMenu menu(this);
  if (friends.empty()) menu.addAction(L10(QStringLiteral("No friends online yet: add one from Players")))->setEnabled(false);
  std::vector<QAction*> picks;
  for (size_t i = 0; i < friends.size() && i < 40; ++i) {
    QString label = QString::fromStdString(friends[i].name);
    if (const int h = label.indexOf(QLatin1Char('#')); h > 0) label.truncate(h);
    if (friends[i].in_match) label += QStringLiteral("  (in a match)");
    picks.push_back(menu.addAction(label));
  }
  QAction* picked = menu.exec(QCursor::pos());
  for (size_t i = 0; i < picks.size(); ++i) if (picked == picks[i]) core::yglobby::party_invite(friends[i]);
  refresh_state(false);
}

// The language list (Windows pick_language): each language in its own name, the current one checked. A pick saves
// language= and starts the launcher again, so every page is built in it.
namespace {
// Each language named in itself, the current one checked; a pick saves language= and restarts (core::lang::set).
void add_languages(QMenu* menu) {
  for (const auto& l : core::lang::languages()) {
    QAction* a = menu->addAction(QString::fromStdString(l.native));
    a->setCheckable(true);
    a->setChecked(l.code == core::lang::current());
    const std::string code = l.code;
    QObject::connect(a, &QAction::triggered, menu, [code] { core::lang::set(code); });
  }
}
}  // namespace

void MainWindow::language_menu() {
  QMenu menu(this);
  add_languages(&menu);
  menu.exec(QCursor::pos() - QPoint(0, menu.sizeHint().height() + 10));
}

// Clicking Bailey (Windows choose_rail_image): Choose a picture..., and Bring back Bailey once one was chosen. The
// picture is copied beside the launcher as rail-image.<ext>, so it stays when the original moves.
void MainWindow::rail_picture_menu() {
  static const char* kExts[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif"};
  const QString dir = QString::fromStdString(core::settings::dir());
  auto remove_all = [&] { for (const char* e : kExts) QFile::remove(dir + QStringLiteral("/rail-image") + QLatin1String(e)); };
  QMenu menu(this);
  QAction* choose = menu.addAction(L10(QStringLiteral("Choose a picture...")));
  QAction* bailey = SkinCanvas::rail_image_path().isEmpty() ? nullptr : menu.addAction(L10(QStringLiteral("Bring back Bailey")));
  QAction* picked = menu.exec(QCursor::pos());
  if (!picked) return;
  if (picked == bailey) {
    remove_all();
  } else if (picked == choose) {
    const QString file = QFileDialog::getOpenFileName(this, L10(QStringLiteral("Choose a picture for the launcher")), QString(),
                                                      L10(QStringLiteral("Pictures")) + QStringLiteral(" (*.png *.jpg *.jpeg *.bmp *.gif)"));
    if (file.isEmpty()) return;
    const QString ext = QStringLiteral(".") + QFileInfo(file).suffix().toLower();
    bool known = false;
    for (const char* e : kExts) known |= ext == QLatin1String(e);
    if (!known || QImageReader(file).read().isNull()) {
      QMessageBox::warning(this, L10(QStringLiteral("Melee Unlocked Launcher")), L10(QStringLiteral("That picture could not be opened.")));
      return;
    }
    remove_all();
    QFile::copy(file, dir + QStringLiteral("/rail-image") + ext);
  }
  canvas_->reload_art();
}

// The palette tool: Windows' show_look_menu. The Linux launcher has the Brawl Online look only so far, so the two
// Classic looks are shown and greyed, and the pointer choices (the Melee hand comes with the Classic looks' disc art)
// are left out. Launcher color opens the wheel; in Brawl Online it sets skincolor=.
void MainWindow::look_menu() {
  QMenu menu(this);
  auto header = [&](const QString& t) { menu.addAction(t)->setEnabled(false); };
  header(L10(QStringLiteral("Look")));
  for (const char* name : {"Classic", "Classic, Melee font", "Brawl Online by sarahkittyy"}) {
    QAction* a = menu.addAction(L10(QString::fromLatin1(name)));
    a->setCheckable(true);
    const bool brawl = std::strcmp(name, "Brawl Online by sarahkittyy") == 0;
    a->setChecked(brawl);
    a->setEnabled(brawl);
  }
#ifdef __APPLE__
  // Both native layouts live in the launcher beside this Qt executable.
  menu.addSeparator();
  header(L10(QStringLiteral("Style")));
  QAction* mac_style = menu.addAction(L10(QStringLiteral("Mac style")));
  QAction* brawl_style = menu.addAction(L10(QStringLiteral("Brawl Online style")));
  QAction* windows_style = menu.addAction(L10(QStringLiteral("Windows style (Brawl Online)")));
  windows_style->setCheckable(true); windows_style->setChecked(true); windows_style->setEnabled(false);
  if (!core::yglobby::room_share_code().empty()) {
    menu.addSeparator();
    menu.addAction(L10(QStringLiteral("Copy code")), this, [this] {
      const auto code = core::yglobby::room_share_code();
      if (code.empty()) { toast(L10(QStringLiteral("Your room has no code yet."))); return; }
      QApplication::clipboard()->setText(QString::fromStdString(code));
      toast(L10(QStringLiteral("Room code copied.")));
    });
  }
#endif
  // Windows' Look menu "Chats" (owner 12-05), with the Beta lobby's chat: windows docked along the bottom, or tabs in
  // the rail; the lines' times.
  QAction* chat_windows = nullptr; QAction* chat_tabs = nullptr; QAction* chat_times = nullptr;
  if (swift_chat::available() && canvas_->state().beta) {
    menu.addSeparator();
    header(L10(QStringLiteral("Chats")));
    const bool tabs = core::settings::ini_value("dmstyle") == "1";
    chat_windows = menu.addAction(L10(QStringLiteral("Chat windows (Messenger)")));
    chat_windows->setCheckable(true); chat_windows->setChecked(!tabs);
    chat_tabs = menu.addAction(L10(QStringLiteral("Chat tabs in the rail")));
    chat_tabs->setCheckable(true); chat_tabs->setChecked(tabs);
    chat_times = menu.addAction(L10(QStringLiteral("Show chat timestamps")));
    chat_times->setCheckable(true); chat_times->setChecked(core::settings::ini_value("chattimes") != "0");
  }
  menu.addSeparator();
  QAction* color = menu.addAction(L10(QStringLiteral("Launcher color")));
  QMenu* langs = menu.addMenu(L10(QStringLiteral("Language")));
  add_languages(langs);
  const QPoint at = QCursor::pos();
  QAction* picked = menu.exec(at - QPoint(0, menu.sizeHint().height() + 14));
#ifdef __APPLE__
  if (picked == mac_style || picked == brawl_style) {
    core::settings::set_ini_value("macstyle", picked == brawl_style ? "2" : "1");
    const QByteArray mac = (QCoreApplication::applicationDirPath() + QStringLiteral("/MeleeUnlockedLauncher")).toUtf8();
    char* args[] = {const_cast<char*>(mac.constData()), const_cast<char*>(picked == brawl_style ? "--brawl-native" : "--mac-style"), nullptr};
    core::shutdown();
    execv(mac.constData(), args);
    return;
  }
#endif
  if (picked && (picked == chat_windows || picked == chat_tabs)) {
    core::settings::set_ini_value("dmstyle", picked == chat_tabs ? "1" : "");
    refresh_state(false);
    return;
  }
  if (picked && picked == chat_times) {
    core::settings::set_ini_value("chattimes", core::settings::ini_value("chattimes") != "0" ? "0" : "");
    swift_chat::refresh();
    return;
  }
  if (picked != color) return;
  QRgb last = QRgb(core::look::skin_color());
  auto recolor = [this, &last](QRgb c) {
    last = c;
    theme::set_skin_color(c);
    theme::apply_app_style();
    canvas_->restyle();   // the boxes' style sheets take the new palette
    for (QWidget* w : findChildren<QWidget*>()) w->update();
  };
  if (color_wheel::pick(this, at, last, recolor)) core::look::set_skin_color(last & 0xFFFFFF);
}
