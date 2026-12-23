// The Leaderboard page (Windows launcher_hub.inl, category 10: Brawl Online's leaderboard): YouGame's public ladder for
// the game, its top 10 as a table of place, rank badge, player and code, main, rating and record. Your row is tinted
// in the accent, and pinned under the table when you are not in it. All or Friends, and a Name or code filter.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_core.h"

#include <QRectF>
#include <QWidget>

class QLineEdit;

namespace pages {

class LeaderboardPage : public QWidget {
  Q_OBJECT
 public:
  explicit LeaderboardPage(QWidget* parent = nullptr);
  void set_data(const core::yglobby::Data& d);

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;

 private:
  void place_search();
  core::yglobby::Data data_;
  QLineEdit* search_ = nullptr;
  bool friends_only_ = false;
  QRectF all_, friends_;   // the two buttons, as the last paint drew them
  int hot_ = -1;           // 0 All, 1 Friends
};

}  // namespace pages
