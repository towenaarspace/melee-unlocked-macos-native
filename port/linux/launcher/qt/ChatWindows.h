// The Beta lobby's chat windows (launcher_skin_beta.inl beta_dms, the docked style): one per open conversation along
// the bottom of the page, newest on the right, each with its messages, a typing box, minimise and close. A party invite
// in a message gets a Join link, as Windows' Join card does.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "launcher_core.h"

#include <QObject>
#include <QPointF>
#include <QRect>
#include <QString>

#include <map>
#include <vector>

class QWidget;
class QFrame;
class QLabel;
class QTextBrowser;
class QLineEdit;
class QToolButton;

class ChatWindows : public QObject {
  Q_OBJECT
 public:
  explicit ChatWindows(QWidget* host);
  // chats: core::yglobby::dm_chats(); right/bottom: the page's lower right corner in host pixels; shown: on a lobby page
  void update(const std::vector<core::yglobby::DmChat>& chats, int right, int bottom, bool shown);

 private:
  struct Box {
    QFrame* frame = nullptr;
    QLabel* title = nullptr;
    QToolButton* fold = nullptr;
    QToolButton* close = nullptr;
    QTextBrowser* view = nullptr;
    QLineEdit* edit = nullptr;
    QToolButton* pick = nullptr;   // the emoji and fighter picker
    QString shown;   // the HTML last set, so it is set again only when it changes
  };
  Box& box_for(const core::yglobby::DmChat& chat);
  void update_swift(const std::vector<core::yglobby::DmChat>& chats, int right, int bottom, bool shown);
  void place_swift(const std::string& user);
  QWidget* host_;
  std::map<std::string, Box> boxes_;
  // The Mac app (SwiftChat.h): each conversation is the SwiftUI window or tab; a dragged window keeps its offset
  // from its place along the bottom while the launcher runs (Windows: g_dm_off).
  struct SwiftBox { QWidget* view = nullptr; QRect base; bool open = false; };
  std::map<std::string, SwiftBox> swift_;
  std::map<std::string, QPointF> offsets_;
};
