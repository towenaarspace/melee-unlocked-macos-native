// Melee Unlocked Launcher for Linux, Qt 6 Widgets front end.
//
// Only launcher_core.h from the launcher: no compat/windows.h here (00-architecture.md rule 1). Qt 6.4 API only.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "DesktopEntry.h"
#include "MainWindow.h"
#include "ScreenshotPages.h"
#include "Theme.h"
#include "launcher_core.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <unistd.h>

namespace {
// QT_QPA_PLATFORM when the player did not set one. Under Wayland (Steam Game Mode's gamescope included) try the
// Wayland plugin first and fall back to XWayland; elsewhere Qt's own default (xcb) is right.
void choose_platform() {
  if (std::getenv("QT_QPA_PLATFORM")) return;
  const char* wayland = std::getenv("WAYLAND_DISPLAY");
  if (wayland && *wayland) setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
}
// One launcher per player and launcher folder: a second start (a desktop click, or a meleeunlocked:// link the
// browser opened) hands its link, or just "show", to the launcher already open and quits. Windows opens a second
// launcher instead; on Linux the plan asks for this so a link never shows two windows.
QString instance_name() {
  const QByteArray dir = QByteArray::fromStdString(core::settings::exe_dir());
  return QStringLiteral("melee-unlocked-%1-%2").arg(getuid())
      .arg(QString::fromLatin1(QCryptographicHash::hash(dir, QCryptographicHash::Sha1).toHex().left(12)));
}
bool hand_to_open_launcher(const QString& name, const QByteArray& message) {
  QLocalSocket s;
  s.connectToServer(name);
  if (!s.waitForConnected(500)) return false;
  s.write(message + '\n');
  s.flush();
  s.waitForBytesWritten(1000);
  s.disconnectFromServer();
  return true;
}
QByteArray link_arg(int argc, char** argv) {
  for (int i = 1; i < argc; ++i)
    if (strncasecmp(argv[i], "meleeunlocked:", 14) == 0) return QByteArray(argv[i]);   // case-blind, as on Windows
  return {};
}
}  // namespace

int main(int argc, char** argv) {
#ifdef __APPLE__
  // Run after dylib initializers but before opening a window, reading settings or checking for updates.
  if (argc == 3 && std::strcmp(argv[1], "--check-mac-package") == 0) {
    if (std::strcmp(argv[2], "native") == 0) return 0;
    for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
      const char* path = _dyld_get_image_name(i);
      if (path && std::strstr(path, "/Contents/Frameworks/libSDL3.dylib")) return 0;
    }
    std::fprintf(stderr, "sdl2-compat did not load the bundled SDL3 library\n");
    return 1;
  }
#endif
  // --update, --play: before QApplication, so they never need a display.
  if (const auto code = core::run_cli(argc, argv)) return *code;

  choose_platform();
  QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
  QApplication app(argc, argv);
  QApplication::setApplicationName(QStringLiteral("Melee Unlocked"));
  QApplication::setOrganizationName(QStringLiteral("Melee Unlocked"));
  QApplication::setApplicationVersion(QString::fromUtf8(core::version()));
  QApplication::setDesktopFileName(QStringLiteral("MeleeUnlocked"));
  QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/melee-unlocked.ico")));
  theme::load_fonts();
  QApplication::setFont(theme::font(theme::Face::F13));

  const QByteArray link = link_arg(argc, argv);
  const QString shots = screenshot_pages::requested(argc, argv);   // the smoke test: no single launcher, no hand-off
  // The smoke test never reaches the real YouGame: without a stand-in site, a closed local port (the lobby's
  // public counts are fetched even signed out).
  if (!shots.isEmpty() && !std::getenv("MELEE_YOUGAME_SITE")) setenv("MELEE_YOUGAME_SITE", "http://127.0.0.1:9", 1);
  const QString name = instance_name();
  if (shots.isEmpty() && hand_to_open_launcher(name, link.isEmpty() ? QByteArray("show") : link)) return 0;
  QLocalServer server;
  server.setSocketOptions(QLocalServer::UserAccessOption);   // only this player can talk to it
  if (shots.isEmpty() && !server.listen(name)) {   // a launcher that crashed left its socket behind
    QLocalServer::removeServer(name);
    server.listen(name);
  }

  core::init(argc, argv);
  QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { core::shutdown(); });

  int code = 0;
  {
    MainWindow window;
    auto handle = [&window](const QByteArray& message) {
      std::fprintf(stderr, "launcher: a second start handed over \"%s\"\n", message.left(80).constData());
      if (message.toLower().startsWith("meleeunlocked:") && core::links::open(message.toStdString())) {
        window.showMinimized();   // the game starts on that mode; the launcher waits behind it, as Play leaves it
        return;
      }
      if (window.isMinimized()) window.showNormal();
      window.raise();
      window.activateWindow();
    };
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server, handle] {
      while (QLocalSocket* c = server.nextPendingConnection()) {
        QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
        QObject::connect(c, &QLocalSocket::readyRead, c, [c, handle] {
          while (c->canReadLine()) handle(c->readLine(4096).trimmed());
        });
      }
    });
    if (!shots.isEmpty()) {
      window.show();
      screenshot_pages::start(&window, shots);
    } else if (!link.isEmpty() && !core::links::play_mode(link.toStdString()).empty()) {
      window.showMinimized();
      QTimer::singleShot(0, &window, [link] { core::links::open(link.toStdString()); });
    } else {
      window.show();
    }
#ifndef __APPLE__
    desktop_entry::refresh();   // Linux: the .desktop file and the meleeunlocked: handler (the Mac app's are in its Info.plist)
#endif
    code = app.exec();
  }
  // The beta switch: start this launcher again once the window is gone.
  server.close();   // before the new launcher starts, or it would hand itself to this one
  if (core::restart_requested()) core::restart_self(argv);
  return code;
}
