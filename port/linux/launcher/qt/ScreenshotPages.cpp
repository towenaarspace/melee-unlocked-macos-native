// SPDX-License-Identifier: GPL-2.0-or-later
#include "ScreenshotPages.h"
#include "SkinCanvas.h"
#include "launcher_core.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QTimer>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>

namespace screenshot_pages {

QString requested(int argc, char** argv) {
  const char* test = std::getenv("MELEE_LAUNCHER_TEST");
  if (!test || std::strcmp(test, "1") != 0) return {};
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--screenshot-pages") == 0) return QString::fromLocal8Bit(argv[i + 1]);
  return {};
}

namespace {
// How many distinct colours a render has: a blank or half-drawn page has very few.
int colours(const QImage& im) {
  QSet<QRgb> seen;
  for (int y = 0; y < im.height(); y += 7)
    for (int x = 0; x < im.width(); x += 7) {
      seen.insert(im.pixel(x, y));
      if (seen.size() > 400) return int(seen.size());
    }
  return int(seen.size());
}
QImage render(QWidget* w, double scale) {
  QImage im(w->size() * scale, QImage::Format_ARGB32_Premultiplied);
  im.setDevicePixelRatio(scale);
  im.fill(Qt::black);
  w->render(&im);
  return im;
}
}  // namespace

void start(QWidget* window, const QString& dir) {
  QDir().mkpath(dir);
  struct Run {
    QWidget* w;
    QString dir;
    QJsonArray pages;
    bool ok = true;
    int index = 0;
    QElapsedTimer clock;
  };
  auto run = std::make_shared<Run>(Run{window, dir, {}, true, 0, {}});
  run->clock.start();
  struct Page { int nav; const char* name; int wait_ms; };
  static const Page kPages[] = {{0, "play", 800}, {1, "spectate", 800}, {2, "game", 500},
                                {3, "replays", 3000}, {4, "mods", 3000}, {5, "build", 500}, {6, "leaderboard", 800}};
  auto finish = [run] {
    const auto y = core::yougame::state();
    const auto lobby = core::yglobby::current();
    QJsonObject yg{{"signed_in", y.signed_in}, {"name", QString::fromStdString(y.name)},
                   {"message", QString::fromStdString(y.message)}};
    QJsonObject lb{{"known", lobby.known}, {"preview", lobby.preview}, {"online", lobby.online},
                   {"players", int(lobby.players.size())}, {"rooms", int(lobby.rooms.size())},
                   {"me_known", lobby.me_known}, {"me", QString::fromStdString(lobby.me.name)}};
    QJsonObject sum{{"platform", QGuiApplication::platformName()}, {"pages", run->pages}, {"yougame", yg}, {"lobby", lb},
                    {"ok", run->ok}};
    QFile f(run->dir + QStringLiteral("/summary.json"));
    if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(sum).toJson());
    std::printf("%s", QJsonDocument(sum).toJson().constData());
    QApplication::exit(run->ok ? 0 : 1);
  };
  auto shoot = std::make_shared<std::function<void()>>();
  *shoot = [run, shoot, finish] {
    if (run->index >= int(std::size(kPages))) { finish(); return; }
    const Page& p = kPages[run->index];
    auto* canvas = run->w->findChild<SkinCanvas*>();
    if (canvas) canvas->trigger(skin::A_NAV, p.nav);
    QTimer::singleShot(p.wait_ms, run->w, [run, shoot, p] {
      QJsonObject page{{"name", p.name}};
      for (double scale : {1.0, 2.0}) {
        const QImage im = render(run->w, scale);
        const QString file = QStringLiteral("%1/%2@%3x.png").arg(run->dir, QLatin1String(p.name)).arg(int(scale));
        const bool saved = im.save(file);
        const int c = colours(im);
        page[scale == 1.0 ? QStringLiteral("colours") : QStringLiteral("colours@2x")] = c;
        if (!saved || c < 12) run->ok = false;   // a page that did not draw
      }
      const QPixmap screen = run->w->grab();   // as the screen gets it: the window's own scale (QT_SCALE_FACTOR, the desktop's)
      screen.save(QStringLiteral("%1/%2@screen.png").arg(run->dir, QLatin1String(p.name)));
      page[QStringLiteral("screen_scale")] = screen.devicePixelRatio();
      page[QStringLiteral("colours@screen")] = colours(screen.toImage());
      if (colours(screen.toImage()) < 12) run->ok = false;
      run->pages.append(page);
      ++run->index;
      (*shoot)();
    });
  };
  auto begin = [shoot] { (*shoot)(); };
  if (std::getenv("MELEE_LAUNCHER_TEST_SIGNIN")) {   // sign in by code first, then the pages show the signed-in lobby
    core::yougame::connect_code();
    auto wait = std::make_shared<std::function<void()>>();
    *wait = [run, wait, begin] {
      if (core::yougame::state().signed_in) {
        core::yglobby::set_view(true);
        QTimer::singleShot(3000, run->w, begin);   // the lobby's lists, asked for as the Play page does
        return;
      }
      if (run->clock.elapsed() > 30000) { run->ok = false; begin(); return; }
      QTimer::singleShot(200, run->w, *wait);
    };
    QTimer::singleShot(200, run->w, *wait);
  } else {
    QTimer::singleShot(1500, run->w, begin);
  }
}

}  // namespace screenshot_pages
