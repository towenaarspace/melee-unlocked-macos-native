// SPDX-License-Identifier: GPL-2.0-or-later
// Widget dispatch and painted hit regions only. Deliberately link no launcher
// entry point, game, updater, accounts or network implementation.
#include "../../launcher/qt_room.h"
#include "../../launcher/qt_lobby.h"
#include "../../launcher/room_action.h"
#include "SkinCanvas.h"
#include "LobbyPaint.h"
#include "Theme.h"
#include "pages/GamePage.h"
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QTemporaryDir>
#include <cassert>
#include <cstdio>
#include <map>
#include <set>

namespace {
std::map<std::string, std::string> strings;
int actions = 0, layouts = 0, regions = 0, checks = 0;
QString language;

void expect(bool ok, const char* what) {
  ++checks;
  if (!ok) { std::fprintf(stderr, "FAIL %s %s\n", qPrintable(language), what); std::abort(); }
}

void load(const QString& directory, const QString& code) {
  language = code;
  strings.clear();
  if (code == "en") return;
  QFile file(directory + "/" + code + ".txt");
  expect(file.open(QIODevice::ReadOnly), "language file");
  while (!file.atEnd()) {
    auto line = QString::fromUtf8(file.readLine()).trimmed();
    auto equal = line.indexOf('=');
    if (!line.startsWith('@') || equal < 2) continue;
    auto key = line.sliced(1, equal - 1).trimmed();
    auto text = line.sliced(equal + 1).trimmed().replace("\\n", "\n");
    if (!text.isEmpty()) strings[key.toStdString()] = text.toStdString();
  }
  expect(!strings.empty(), "translation table");
}
}  // namespace

namespace core::lang {
std::string tx(const std::string& key) {
  const auto at = strings.find(key);
  return at == strings.end() ? key : at->second;
}
}
namespace core::look {
std::shared_ptr<const MeleeArt> melee_art() {
  static auto art = std::make_shared<MeleeArt>();
  return art;
}
}
namespace core::yglobby {
int tier_of_rating(int) { return 2; }
const char* tier_name(int) { return "Gold"; }
const char* build_name(int) { return ""; }
std::string status_line(const std::string& what) { return what; }
}
namespace pages {
QImage stock_icon(int, int, int) { return {}; }
}
namespace core::settings {
std::string split;
const std::string& dir() { static const auto path = QDir::homePath().toStdString(); return path; }
std::string ini_value(const std::string& key) { return key == "roomsplit" ? split : ""; }
void set_ini_value(const std::string& key, const std::string& value) {
  expect(key == "roomsplit", "only the split may change");
  split = value;
}
}
namespace swift_chat {
QWidget* panel(QWidget* parent, bool) { return new QWidget(parent); }
}

namespace {
void lobby_controls(int width, int height) {
  using namespace skin;
  core::settings::split.clear();
  SkinCanvas canvas;
  canvas.setAttribute(Qt::WA_DontShowOnScreen);
  canvas.resize(width, height);
  const double scale = std::min({1.0, width / 1264., height / 560.});
  QImage bitmap(canvas.size(), QImage::Format_ARGB32_Premultiplied);
  auto render = [&] {
    canvas.render(&bitmap);
    ++layouts;
    expect(!canvas.isVisible(), "canvas hidden");
  };
  auto capture = [&](QString page) {
    const QString dir = qEnvironmentVariable("MELEE_QT_CONTROL_CAPTURES");
    if (dir.isEmpty() || (language != "en" && language != "ru" && language != "de")) return;
    const auto file = language + "-" + page + "-" + QString::number(width) + ".png";
    if (!bitmap.save(QDir(dir).filePath(file))) std::abort();
  };
  auto send = [&](QEvent::Type type, double x, double y) {
    const QPointF pos(x * scale, y * scale);
    QMouseEvent e(type, pos, pos, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                  type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &e);
  };
  State state;
  state.beta = true;
  state.chat_embedded = true;
  state.lobby.known = true;
  state.lobby.online = 125;
  core::yglobby::Room room;
  room.name = "A long room name for friends";
  room.host = "Sandy"; room.code = "room01"; room.size = 4; room.players = 2;
  state.lobby.rooms.push_back(room);
  room.code = "room02"; room.in_game = true;
  state.lobby.rooms.push_back(room);
  canvas.set_state(state);
  render();
  for (int width : {360, 425, 478}) {
    send(QEvent::MouseButtonPress, 250 + canvas.state().rooms_width, 328);
    send(QEvent::MouseMove, 250 + width, 328);
    send(QEvent::MouseButtonRelease, 250 + width, 328);
    const int expected = mac_lobby::room_width(width, scale);
    expect(canvas.state().rooms_width == expected && core::settings::split == std::to_string(expected), "persist divider");
    render();
    capture("beta-" + QString::number(width));
  }
  {
    SkinCanvas next;
    expect(next.state().rooms_width == mac_lobby::room_width(478, scale) && !next.isVisible(), "reloaded divider");
  }
  state.nav = 1;
  auto game = [&](int kind, const std::string& code, int viewers, const std::string& name) {
    core::yglobby::Live live;
    live.kind = kind; live.code = code; live.viewers = viewers;
    live.a = {{-1, "Everyone"}, {-1, "A long tournament player name"}};
    live.b = {{-1, name}, {-1, "Another long tournament name"}};
    state.lobby.live.push_back(live);
  };
  game(0, "r", 2, "Kirbo"); game(1, "u", 10, "Rafaël"); game(2, "d", 2, "Sandy"); game(3, "t", 4, "Bird");
  game(0, "", 12, "Invalid"); game(0, "x", 1, "A"); game(0, "x", 2, "B");
  state.lobby.players.push_back({"Bird", "BLUEBIRD#09"});
  auto apply = [&] {
    auto shown = state;
    canvas.filter_matches(shown.lobby);
    canvas.set_state(shown);
  };
  std::string watched;
  canvas.set_on_act([&](int action, int arg) {
    if (action == A_NAV && arg == 1) { apply(); return; }
    expect(action == A_WATCH_LIVE && arg >= 0 && size_t(arg) < canvas.state().lobby.live.size(), "Watch action");
    watched = canvas.state().lobby.live[size_t(arg)].code;
    ++actions;
  });
  apply();
  auto* filter = canvas.findChild<QComboBox*>();
  auto* search = static_cast<QLineEdit*>(nullptr);
  for (auto* line : canvas.findChildren<QLineEdit*>()) if (line->isClearButtonEnabled()) search = line;
  expect(filter && filter->count() == 5 && search && !search->isHidden() && !filter->isHidden(), "live widgets");
  expect(!filter->geometry().intersects(search->geometry()) && canvas.rect().contains(search->geometry()), "filter layout");
  const std::string expected[] = {"utrd", "r", "u", "d", "t"};
  for (int i = 0; i < 5; ++i) {
    filter->setCurrentIndex(i);
    for (const auto* term : {"", "eveRy", "AËL", " bird#09 ", "absent"}) {
      search->setText(QString::fromUtf8(term));
      std::string want = expected[i], got;
      if (term == std::string("AËL")) want = i == 0 || i == 2 ? "u" : "";
      if (term == std::string(" bird#09 ")) want = i == 0 || i == 4 ? "t" : "";
      if (term == std::string("absent")) want.clear();
      for (const auto& row : canvas.state().lobby.live) got += row.code;
      expect(want == got, "filtered live codes");
      render();
      if (i == 0 && !*term) capture("spectate");
      watched.clear();
      send(QEvent::MouseButtonPress, 604, 210);
      expect(watched == want.substr(0, 1), "Watch the top result only");
      if (want.empty()) continue;
      auto moved = canvas.state();
      moved.lobby.live[0].code = "different";
      canvas.set_state(moved);
      watched.clear();
      send(QEvent::MouseButtonPress, 604, 210);
      expect(watched.empty(), "stale Watch ignored");
      apply();
    }
  }
  state.nav = 0;
  canvas.set_state(state);
  expect(search->isHidden() && filter->isHidden(), "hide filters on Play");
}

void room_actions() {
  using namespace mac_room;
  Room game, party, selected;
  game.code = "room01"; game.native_mode = "squad"; game.size = 6; game.players = 4;
  party = game; party.code = "room02"; party.native_mode = "mu-launcher";
  expect(select({party, game}, game, &selected) == Action::JoinGame && selected.code == game.code, "room after sorting");
  expect(select({game, party}, party, &selected) == Action::JoinParty && selected.code == party.code, "launcher-held room");
  expect(select({party}, game, &selected) == Action::Changed, "removed room");
  expect(select({game, game}, game, &selected) == Action::Changed, "ambiguous room");
  expect(select({game}, {}, &selected) == Action::Changed, "empty room");
  auto changed = game;
  changed.native_mode = "mu-launcher";
  expect(select({changed}, game, &selected) == Action::Changed, "mode changed");
  changed = game; changed.in_game = true;
  expect(select({changed}, game, &selected) == Action::Changed, "join became watch");
  expect(select({game}, changed, &selected) == Action::Changed, "watch became join");
  for (const auto& mode : {"singles", "ffa", "squad", "mu-launcher"}) {
    for (int size = 2; size <= 6; ++size) {
      for (int players = 0; players <= size; ++players) {
        for (int flags = 0; flags < 4; ++flags) {
          Room r;
          r.code = "room03"; r.native_mode = mode; r.size = size; r.players = players;
          r.in_game = flags & 1; r.supported = flags & 2;
          auto expected = !r.supported ? Action::Unsupported : r.in_game ? Action::Watch :
                          players == size ? Action::Full : r.native_mode == "mu-launcher" ?
                          Action::JoinParty : Action::JoinGame;
          expect(select({r}, r, &selected) == expected, "listed room action");
        }
      }
    }
  }
}

void room_rules() {
  QTemporaryDir temp;
  expect(temp.isValid(), "scratch folder");
  const auto path = temp.filePath("launcher-social.ini");
  QComboBox privacy, size, mode, items;
  QSpinBox stocks;
  stocks.setRange(1, 99);
  privacy.addItems({"Public", "Friends", "Private"});
  mode.addItems({"Free-for-all", "Teams"});
  for (int n = 2; n <= 6; ++n) size.addItem(QString::number(n), n);
  for (int n = 0; n <= 5; ++n) items.addItem(QString::number(n));
  auto verify = [&](int p, int s, int m, int k, int i) {
    mac_room::Rules::read(path).apply(&privacy, &size, &mode, &stocks, &items);
    expect(privacy.currentIndex() == p && size.currentData().toInt() == s && mode.currentIndex() == m &&
           stocks.value() == k && items.currentIndex() == i, "saved room rules");
  };
  auto write = [&](const QByteArray& data) {
    QFile file(path);
    expect(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "save fixture");
  };
  verify(1, 6, 0, 4, 0);
  write("@privacy 9\n@size -9\n@mode 99\n@stocks 123\n@items x\n@unrelated 172\n");
  verify(2, 2, 1, 99, 0);
  write("@privacy 0\n@privacy 2\n@size\t4\n@mode 1\n@stocks 4\n@items 0\n");
  verify(2, 4, 1, 4, 0);
  for (int seats = 2; seats <= 6; ++seats) {
    for (int privacy = 0; privacy <= 2; ++privacy) {
      for (int mode = 0; mode <= 1; ++mode) {
        for (int items = 0; items <= 5; ++items) {
          write(QString("@privacy %1\n@size %2\n@mode %3\n@stocks 7\n@items %4\n")
                    .arg(privacy).arg(seats).arg(mode).arg(items).toUtf8());
          verify(privacy, seats, mode, 7, items);
        }
      }
    }
  }
}

template<class Page> struct DetachedPage : Page {
  void render_and_test(const pages::GameState& state, bool build, int width, int height) {
    using namespace pages;
    this->setAttribute(Qt::WA_DontShowOnScreen);
    this->resize(width, height);
    this->set_state(state);
    QImage bitmap(this->size(), QImage::Format_ARGB32_Premultiplied);
    bitmap.fill(theme::pal().page);
    this->render(&bitmap);
    expect(!this->isVisible() && !this->hits_.empty(), "detached painted page");
    ++layouts;
    std::set<int> seen;
    int fired = -1, arg = -1;
    this->set_on_act([&](int id, int value) { fired = id; arg = value; });
    for (const auto& hit : this->hits_) {
      seen.insert(hit.act);
      const auto rect = hit.r.translated(-this->kLeft, 0);
      expect(rect.isValid() && QRectF(this->rect()).contains(rect), "visible hit region");
      ++regions;
      // No account, download or game dispatch. The only receiver records
      // this detached widget's numeric command and argument.
      if (hit.act == G_YG_CONNECT || hit.act == G_YG_OPEN) continue;
      const QPointF pos = rect.center();
      QMouseEvent down(QEvent::MouseButtonPress, pos, pos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QMouseEvent up(QEvent::MouseButtonRelease, pos, pos, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      fired = -1;
      QCoreApplication::sendEvent(this, &down);
      QCoreApplication::sendEvent(this, &up);
      expect(fired == hit.act && arg == hit.arg, "mouse dispatch");
      ++actions;
    }
    this->set_on_act({});
    expect(bool(seen.count(G_UPDATE)) == state.update_enabled, "update availability");
    expect(bool(seen.count(G_AUTO_UPDATE)) == build, "automatic update control");
    expect(seen.count(G_WHATS_NEW) && seen.count(G_CHOOSE_VERSION), "notes and version menu");
    expect(bool(seen.count(G_PLAY)) == (!build && !state.playing), "Play first run and running");
    expect(bool(seen.count(G_OWN_CODE)) == state.vanilla, "vanilla choice");
    expect(!this->isVisible(), "page stayed hidden");
  }
};

void lobby(bool beta, int width, int height, bool supported = true) {
  using namespace skin;
  State s;
  s.beta = beta;
  s.beta_switch = true;
  s.lobby.known = true;
  s.lobby.online = 128;
  core::yglobby::Room room;
  room.name = "Local room";
  room.code = "room01";
  room.size = 6;
  room.players = 2;
  room.supported = supported;
  s.lobby.rooms.push_back(room);
  room.in_game = true;
  room.code = "room02";
  s.lobby.rooms.push_back(room);
  s.chat_embedded = beta;
  const double scale = std::min({1.0, width / 1264., height / 560.});
  QImage bitmap(std::min(width, 1400), std::min(height, 800), QImage::Format_ARGB32_Premultiplied);
  bitmap.fill(theme::pal().page);
  QPainter painter(&bitmap);
  painter.scale(scale, scale);
  Paint c{painter, width / scale, height / scale};
  QRectF code, chat;
  paint_sidebar(c, s, kSidebar, false, {});
  paint_play_lobby(c, s, c.H, &code, &chat);
  const QRectF bounds(0, 0, c.W, c.H);
  expect(code.isValid() && bounds.contains(code), "join entry bounds");
  if (beta) expect(chat.isValid() && bounds.contains(chat), "embedded chat bounds");
  std::map<int, int> counts;
  for (const auto& hit : c.hits) {
    expect(hit.r.isValid() && bounds.contains(hit.r), "lobby region bounds");
    ++counts[hit.act];
    ++regions;
  }
  expect(counts[A_NAV] == 6 && counts[A_TOOL] == 4 && counts[A_SB_DOWNLOADS] == 1, "sidebar controls");
  expect(counts[A_JOIN_CODE] == 1 && counts[A_CREATE] == 1 && counts[A_QUEUE] == 3, "lobby controls");
  expect(counts[A_ROOM] == (supported ? 2 : 0), "join and watch rows");
  ++layouts;
}
}  // namespace

int main(int argc, char** argv) {
  assert(argc == 2);
  qputenv("QT_QPA_PLATFORM", "offscreen");
  char name[] = "DetachedQtControls", platform[] = "-platform", offscreen[] = "offscreen";
  char* args[] = { name, platform, offscreen, nullptr };
  int count = 3;
  QApplication app(count, args);
  expect(QGuiApplication::platformName() == "offscreen", "offscreen platform");
  theme::load_fonts();
  theme::apply_app_style();
  room_actions();
  room_rules();
  for (auto code : {"en", "es", "pt-BR", "fr", "de", "ja", "ko", "zh-Hans", "ru"}) {
    load(QString::fromLocal8Bit(argv[1]), code);
    lobby_controls(948, 420);
    lobby_controls(1264, 711);
    for (bool beta : {false, true}) {
      lobby(beta, 948, 420);
      lobby(beta, 1264, 711);
      lobby(beta, 1264, 711, false);
      lobby(beta, 8000, 5000);
    }
    for (int flags = 0; flags < 32; ++flags) {
      pages::GameState state;
      state.update_enabled = flags & 1;
      state.auto_update = flags & 2;
      state.vanilla = flags & 4;
      state.playing = flags & 8;
      state.beta_switch = true;
      state.beta = flags & 16;
      state.version_link = theme::L10(QStringLiteral("What's new"));
      state.update_label = theme::L10(QStringLiteral("Check for updates"));
      if (state.playing) state.iso = "fixture.iso";
      DetachedPage<pages::GamePage> game;
      DetachedPage<pages::BuildPage> build;
      game.render_and_test(state, false, 530, 480);
      build.render_and_test(state, true, 530, 480);
    }
    std::printf("PASS %s\n", code);
  }
  for (auto* widget : QApplication::topLevelWidgets()) expect(!widget->isVisible(), "no visible windows");
  std::printf("PASS Qt offscreen, %d layouts, %d regions, %d mouse commands, %d assertions\n",
              layouts, regions, actions, checks);
}
