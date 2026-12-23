// The launcher's main window: the Brawl Online frame (SkinCanvas), fed from core on a timer, and what each click
// does.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QMainWindow>

class SkinCanvas;
class ChatWindows;
namespace pages { class GamePage; class BuildPage; class ReplaysPage; class ModsPage; class LeaderboardPage; }
class QTimer;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

 protected:
  void closeEvent(QCloseEvent* e) override;
  void dragEnterEvent(QDragEnterEvent* e) override;   // a disc image dropped on the window: the Browse path
  void dropEvent(QDropEvent* e) override;

 private:
  void tick();          // core::tick(), then refresh what is shown
  void wake();          // a worker thread asked for a refresh: runs on the UI thread
  void refresh_state(bool status);
  void act(int act, int arg);
  void page_act(int act, int arg);   // the Game and Build pages
  void refresh_pages();

  SkinCanvas* canvas_ = nullptr;
  pages::GamePage* game_ = nullptr;
  pages::BuildPage* build_ = nullptr;
  pages::ReplaysPage* replays_ = nullptr;
  pages::ModsPage* mods_ = nullptr;
  pages::LeaderboardPage* leaderboard_ = nullptr;
  QTimer* timer_ = nullptr;
  int ticks_ = 0;
  void toast(const QString& text);
  void player_menu(int index);
  QString toast_;
  class EggOverlay* egg_ = nullptr;
  class PadInput* pad_ = nullptr;
  qint64 toast_until_ = 0;
  bool lobby_view_ = false;
  ChatWindows* chats_ = nullptr;   // the Beta lobby's chat windows
  void party_invite_menu();
  void language_menu();
  void look_menu();   // the palette tool
  void rail_picture_menu();   // a click on Bailey
};
