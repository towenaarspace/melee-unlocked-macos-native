// The Game page (Windows' Classic Play page, as Brawl Online opens it beside the compact sidebar: launcher.cpp
// play_layout, paint_play, paint_yougame_line) and the Build page (the game build pick). Both are painted in Windows'
// layout units, the content column at x 212 of a window whose first 190 px are the sidebar.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QColor>
#include <QRectF>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

namespace pages {

enum Act {
  G_BROWSE, G_SEGMENT, G_PLAY, G_OWN_CODE, G_WHATS_NEW, G_UPDATE, G_GET_SLIPPI, G_YG_CONNECT, G_YG_OPEN, G_EXTENSION,
  G_MODS_FOLDER, G_CHOOSE_VERSION, G_SEND_LOGS, G_BETA,
#ifdef __APPLE__
  G_AUTO_UPDATE,
#endif
};

// What the page shows, gathered from core by the window.
struct GameState {
  QString iso;
  bool game_missing = false;
  bool vanilla = false, own_code = false;
  QString version_words, version_link;   // "Version 1.0.67. Up to date (1.0.67)" | "What's new"
  QColor version_dot;
  QString update_label;
  bool update_enabled = true;
#ifdef __APPLE__
  bool auto_update = false;
#endif
  bool slippi_ok = false;
  QString slippi_line;
  bool yg_coming_soon = false, yg_signed_in = false, yg_busy = false;
  QString yg_name, yg_code;
  bool extension = false;
  QString mods;                          // "Mods: none active"
  bool playing = false;
  QString status;                        // the line under the buttons
  bool status_bad = false;
  bool beta_switch = false, beta = false;
};

class PaintedPage : public QWidget {
  Q_OBJECT
 public:
  explicit PaintedPage(QWidget* parent = nullptr);
  void set_state(const GameState& s) { state_ = s; update(); }
  void set_on_act(std::function<void(int act, int arg)> f) { on_act_ = std::move(f); }

 protected:
  struct Hit { QRectF r; int act, arg; };
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  bool down(int act, int arg = 0) const { return pressed_act_ == act && pressed_arg_ == arg; }
  bool hot(int act, int arg = 0) const { return hot_act_ == act && hot_arg_ == arg; }
  void hit(const QRectF& r, int act, int arg = 0) { hits_.push_back({r, act, arg}); }
  // Windows' window x of this widget's left edge: the compact sidebar.
  static constexpr double kLeft = 190;
  // The GAME BUILD segments and the own-code box, shared by both pages.
  void paint_build_row(QPainter& p, double label_y, double seg_y);
  void paint_own_code(QPainter& p, double y);

  GameState state_;
  QVector<Hit> hits_;

 private:
  const Hit* hit_at(const QPointF& pos) const;
  int hot_act_ = -1, hot_arg_ = 0, pressed_act_ = -1, pressed_arg_ = 0;
  std::function<void(int, int)> on_act_;
};

class GamePage : public PaintedPage {
  Q_OBJECT
 public:
  using PaintedPage::PaintedPage;
 protected:
  void paintEvent(QPaintEvent*) override;
};

class BuildPage : public PaintedPage {
  Q_OBJECT
 public:
  using PaintedPage::PaintedPage;
 protected:
  void paintEvent(QPaintEvent*) override;
};

// The page height Windows' layout needs, for the scroll area.
constexpr int kGamePageHeight = 480;

}  // namespace pages
