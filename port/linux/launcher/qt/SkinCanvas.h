// The Brawl Online frame as one widget: it paints the page background, the sidebar, the Play and Spectate pages'
// heads, the status line and the friends rail (SkinPaint.h), and holds the launcher pages (Game, Replays, Mods,
// Build) beside a compact sidebar, as Windows shows them. Smaller than 1264x560, it scales down as Windows does.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "SkinPaint.h"

#include <QImage>
#include <QWidget>

#include <functional>

class QLineEdit;
#ifdef __APPLE__
class QComboBox;
#endif
class QStackedWidget;

class SkinCanvas : public QWidget {
  Q_OBJECT
 public:
  void restyle();   // after the palette changed
  void trigger(int act, int arg) { if (on_act_) on_act_(act, arg); }   // as a click on it
  // The rail picture: rail-image.<png|jpg|jpeg|bmp|gif> beside the launcher (the Windows name), else Bailey.
  static QString rail_image_path();
  void reload_art();
  explicit SkinCanvas(QWidget* parent = nullptr);
  void set_state(const skin::State& state);
#ifdef __APPLE__
  void filter_matches(core::yglobby::Data& lobby) const;
#endif
  const skin::State& state() const { return state_; }
  void set_on_act(std::function<void(int act, int arg)> on_act) { on_act_ = std::move(on_act); }
  QStackedWidget* pages() const { return pages_; }   // Game, Replays, Mods, Build (nav 2 to 5)
  QString take_code();   // the room code box's text
  double page_right_px() const;   // the Play page's right edge (skin::page_right) in this widget's pixels
  void set_on_chat(std::function<void(const QString&)> send) { on_chat_ = std::move(send); }   // Enter in the Beta chat

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
#ifdef __APPLE__
  void mouseReleaseEvent(QMouseEvent*) override;
#endif
  void leaveEvent(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void wheelEvent(QWheelEvent*) override;

 private:
  bool compact() const { return state_.nav >= 2; }
  double scale() const;   // device-independent pixels per mockup unit
  void place_children();
  const skin::Hit* hit_at(const QPointF& pos) const;
  void open_picker();

  skin::State state_;
  QVector<skin::Hit> hits_;
  int hot_act_ = -1, hot_arg_ = 0;
  std::function<void(int, int)> on_act_;
  QStackedWidget* pages_ = nullptr;
  QLineEdit* search_ = nullptr;
#ifdef __APPLE__
  QComboBox* live_category_ = nullptr;
  QLineEdit* live_search_ = nullptr;
  bool splitting_ = false;
  bool over_split(QPointF pos) const;
#endif
  QLineEdit* code_ = nullptr;
  QRectF code_box_;   // where the Play page left room for code_ (mockup units)
  QLineEdit* chat_ = nullptr;   // the Beta lobby's chat typing box
  QWidget* chat_panel_ = nullptr;   // the Mac app: the SwiftUI chat beside the rooms (SwiftChat.h)
  QWidget* rail_panel_ = nullptr;   // and at the bottom of the rail, with the chat tabs in the rail
  QRectF chat_box_;
  std::function<void(const QString&)> on_chat_;
  QImage art_;   // Bailey
  QRectF chat_area_, pick_button_;   // the Beta's public chat as the last paint left it (mockup units)
  double chat_scroll_max_ = 0;
};
