// Chat text with icons (launcher_skin_beta.inl ctext): a line in pieces, its text (emoji drawn in colour by the
// system's emoji font) and the icons its codes stand for: :walter: and :bailey: (Melee Unlocked's own emotes) and the
// 26 fighters' :fox: codes (runtime/hle/chat_wire.h), as every chat draws them. Also the emoji and fighter picker
// (launcher_skin_beta.inl picker_panel), opened from the round button at the right end of each Message box.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QFont>
#include <QImage>
#include <QString>
#include <QTextBrowser>

#include <functional>
#include <string>
#include <vector>

class QPainter;
class QWidget;

namespace chat_text {

struct Piece { QString text; int fighter = -1, emote = -1; };   // emote 0 Walter, 1 Bailey
std::vector<Piece> pieces(const std::string& utf8);
// A line laid out at maxw: icons are 1.35 em squares inline, text wraps by words (a word longer than a line by letters).
struct Laid {
  struct At { Piece piece; double x = 0, y = 0; };
  std::vector<At> at;
  double w = 0, h = 0;
};
Laid lay(const std::string& utf8, const QFont& f, double maxw);
void draw(QPainter& p, const Laid& l, double x, double y, const QFont& f, const QColor& c);
QImage emote(int which, int px);   // :walter: (0), :bailey: (1)
// The picker's lists, in Windows' order: its 24 emoji, and the fighters' codes with their character.
const std::vector<QString>& picker_emoji();
struct Fighter { QString code; int character; };
const std::vector<Fighter>& picker_fighters();

// The picker: a panel above `anchor` (global position of the button's top right). A pick calls insert with its text
// (an emoji, ":walter:", ":fox:") and the panel stays open for more, as Windows' does; a click elsewhere closes it.
void open_picker(QWidget* parent, const QPoint& anchor, std::function<void(const QString&)> insert);

// A direct message window's view: messages are HTML, with their codes as <img src="mu:..."> served here.
class ChatView : public QTextBrowser {
  Q_OBJECT
 public:
  using QTextBrowser::QTextBrowser;
  static QString html(const std::string& utf8);   // escaped text, icons for the codes
 protected:
  QVariant loadResource(int type, const QUrl& name) override;
};

}  // namespace chat_text
