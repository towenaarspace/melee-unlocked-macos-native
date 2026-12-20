// The Replays page (Windows launcher_replays.inl): the toolbar, the replay cards with their stock icons, the queue,
// live watching, and the stats view with the network and timing graph. Painted in Windows' layout units, the content
// column at window x 212 of a window whose first 190 px are the sidebar; the list and the stats grow with the window.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../core/launcher_core.h"

#include <QAbstractScrollArea>
#include <QImage>
#include <QRectF>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>
#include <vector>

class QLineEdit;

namespace pages {

// A character's stock icon (Slippi external id), square at `px`: User/StockIcons/<character>-<costume>.rgba when the
// game wrote one, else the launcher's own (port/app/stock_icons). Null for an unknown character.
QImage stock_icon(int character, int costume, int px);

// The cards (replay_list_proc, draw_replay_card).
class ReplayList : public QAbstractScrollArea {
  Q_OBJECT
 public:
  explicit ReplayList(QWidget* parent = nullptr);
  void set_rows(std::vector<core::replays::Row> rows, int select_index);
  const std::vector<core::replays::Row>& rows() const { return rows_; }
  int selected() const { return selected_; }   // a row number, -1 for none
  void select(int row);
  // Watch, Stats (the card), the context menu.
  std::function<void(int row)> on_watch, on_stats, on_changed;
  std::function<void(int row, QPoint global)> on_menu;

 protected:
  void paintEvent(QPaintEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void resizeEvent(QResizeEvent*) override;

 private:
  enum Zone { Z_CARD = 0, Z_STATS = 1, Z_WATCH = 2, Z_QUEUE = 3, Z_DELETE = 4 };
  struct Zones { QRectF card, watch, stats, queue, del; };
  Zones zones(int row) const;
  void at(const QPoint& pos, int* row, int* zone) const;
  void update_range();
  void ensure_visible(int row);
  std::vector<core::replays::Row> rows_;
  std::vector<std::string> queue_;
  int selected_ = -1, hot_row_ = -1, hot_zone_ = -1, armed_ = -1;
};

// The stats view (draw_stats, draw_trace_overview).
class StatsPanel : public QAbstractScrollArea {
  Q_OBJECT
 public:
  explicit StatsPanel(QWidget* parent = nullptr);
  void set_stats(const core::replays::Stats& s);
  std::function<void()> on_back, on_prev, on_next;

 protected:
  void paintEvent(QPaintEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void resizeEvent(QResizeEvent*) override;

 private:
  double draw(QPainter& p, double width);   // the content from y 0; returns its height
  double draw_trace(QPainter& p, double x, double w, double y);
  core::replays::Stats st_;
  double height_ = 0;
  QRectF plot_;        // the graph's hover area, in content coordinates
  int hover_bin_ = -1;
};

class ReplaysPage : public QWidget {
  Q_OBJECT
 public:
  explicit ReplaysPage(QWidget* parent = nullptr);
  void refresh();   // from the window's tick: the list, the status line, the stats once they are read
  void shown();     // the page was opened: scan when nothing is listed yet

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;

 private:
  enum Act { R_FOLDER, R_SORT, R_HIDE_SHORT, R_BROWSE, R_REFRESH, R_SAVE, R_LIVE, R_WATCH, R_AS_PLAYED, R_CLEAR_QUEUE,
             R_WATCH_QUEUE, R_BACK, R_PREV, R_NEXT, R_LUNAR };
  struct Hit { QRectF r; int act; bool enabled; };
  void rebuild(bool keep_selection = true);
  void count_status();
  void open_stats(int row);
  void close_stats();
  void step(int delta);
  void act(int a);
  void folder_menu();
  void sort_menu();
  void context_menu(int row, QPoint global);
  void watch(int row);
  void place_children();
  double right() const;    // window x of the content's right edge (Windows: 960)
  double bottom() const;   // window y of the page's bottom (Windows: 700)
  const core::replays::Row* current() const;
  void tick_box(QPainter& p, const QRectF& r, const QString& label, bool on, bool enabled, int act);
  void push(QPainter& p, const QRectF& r, const QString& label, bool enabled, int act);
  const Hit* hit_at(const QPointF& window_pos) const;

  QLineEdit* search_ = nullptr;
  ReplayList* list_ = nullptr;
  StatsPanel* stats_ = nullptr;
  QVector<Hit> hits_;
  int hot_ = -1, pressed_ = -1;
  bool in_stats_ = false;
  std::string stats_path_;
  int stats_row_ = -1;
  QString status_, last_core_status_;
  bool status_is_count_ = true;
  bool was_scanning_ = false, was_batch_ = false, was_stats_loading_ = false;
  size_t last_total_ = size_t(-1);
};

}  // namespace pages
