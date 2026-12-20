// SPDX-License-Identifier: GPL-2.0-or-later
#include "SwiftChat.h"

#ifdef __APPLE__
#include "Theme.h"
#include "../../../mac/launcher/embed.h"

#include <QGuiApplication>
#include <QWidget>
#include <QWindow>

namespace swift_chat {
namespace {
std::function<void(const std::string&, double, double, bool)> g_drag;
std::function<void(const std::string&)> g_toast;
void drag_trampoline(const char* user, double dx, double dy, int, int double_click) {
  if (g_drag && user) g_drag(user, dx, dy, double_click != 0);
}
void toast_trampoline(const char* text) { if (g_toast && text) g_toast(text); }
unsigned rgb(const QColor& c) { return unsigned(c.red()) << 16 | unsigned(c.green()) << 8 | unsigned(c.blue()); }
// The SwiftUI view as a Qt widget: its NSView in a foreign window's container. The view is released with it.
QWidget* wrap(void* view, QWidget* parent) {
  QWindow* window = QWindow::fromWinId(reinterpret_cast<WId>(view));
  QWidget* container = QWidget::createWindowContainer(window, parent);
  container->setFocusPolicy(Qt::StrongFocus);
  QObject::connect(container, &QObject::destroyed, [view] { mu_embed_release(view); });
  return container;
}
}  // namespace

bool available() { return QGuiApplication::platformName() == QLatin1String("cocoa"); }
void style() {
  const auto& P = theme::pal();
  mu_embed_style(rgb(P.accent), rgb(P.page), rgb(P.raised), rgb(P.line_strong));
}
QWidget* panel(QWidget* parent, bool rail) { style(); return wrap(mu_embed_chat(rail ? 1 : 0), parent); }
QWidget* settings(QWidget* parent) { style(); return wrap(mu_embed_settings(), parent); }
QWidget* conversation(QWidget* parent, const std::string& user) { style(); return wrap(mu_embed_dm(user.c_str()), parent); }
void refresh() { mu_embed_refresh(); }
void open_channel(const std::string& user) { mu_embed_open_channel(user.c_str()); }
void on_drag(std::function<void(const std::string&, double, double, bool)> fn) {
  g_drag = std::move(fn);
  mu_embed_set_drag(&drag_trampoline);
}
void on_toast(std::function<void(const std::string&)> fn) {
  g_toast = std::move(fn);
  mu_embed_set_toast(&toast_trampoline);
}
}  // namespace swift_chat

#else
namespace swift_chat {
bool available() { return false; }
void style() {}
QWidget* panel(QWidget*, bool) { return nullptr; }
QWidget* conversation(QWidget*, const std::string&) { return nullptr; }
void refresh() {}
void open_channel(const std::string&) {}
void on_drag(std::function<void(const std::string&, double, double, bool)>) {}
void on_toast(std::function<void(const std::string&)>) {}
}  // namespace swift_chat
#endif
